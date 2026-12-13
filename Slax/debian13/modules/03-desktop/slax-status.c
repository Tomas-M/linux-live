/* Slax's native status tray and saved-state manager. Storage operations belong to slax-statusd. */
#include <gtk/gtk.h>
#include <gtk/gtkx.h>
#include <gdk/gdkx.h>
#include <gio/gunixsocketaddress.h>
#include <glib-unix.h>
#include <json-glib/json-glib.h>
#include <X11/Xatom.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <math.h>
#include <string.h>
#include "ui-translations.h"
#include "slax-status-history.h"
#include "slax-status-crypto.h"

typedef struct { GtkWidget *window, *body; int arrow; gboolean bottom; } Bubble;
typedef struct HistoryRow { JsonObject *point; struct HistoryRow *parent; int depth; gboolean path; GtkWidget *widget, *name, *size; } HistoryRow;
typedef struct { JsonObject *request; char *op, *store, *password; gboolean mutation; GHashTable *points; } Request;
typedef struct { GtkWidget *heading, *text, *icon; } Location;
static Request *active_request; /* Borrowed from the running GTask. */
static JsonObject *state, *history;
static GHashTable *history_index; /* Keys and values belong to history. */
static Request *pending_request;
static JsonObject *history_refresh_request; /* Retain saved-state edits until refreshed history confirms them. */
static char *selected, *selected_point, *history_store, *history_signature;
static char *connection_error, *history_error, *last_warning;
static gint64 password_changed_until;
static gint64 fast_progress_until, next_full_poll;
static guint poll_source, poll_interval;
static gboolean requesting, mutating, updating, manager_dirty=TRUE, compact, stacked;
static gboolean keep_focus_hidden; /* Used only between GTK's key observer and focus-visible notification. */
static GSubprocess *restart_process;
static JsonObject *restart_request;
static char *restart_error;
static gint64 snooze_until;
static GtkWidget *tray, *tray_icon, *manager, *manager_body, *encryption_window;
static GtkWidget *history_box, *history_scroll, *history_list, *inspector, *inspector_scroll, *inspector_panel, *inspector_session, *history_layout, *main_layout, *context_box;
static Location manager_source, manager_storage, popup_source, popup_storage;
static GtkWidget *manager_space, *manager_status;
static GtkWidget *popup_title, *popup_space, *popup_meter, *popup_save;
static GtkWidget *popup_help, *popup_status, *notice_title, *notice_message, *show_removed;
static GtkWidget *popup_recovery,*popup_recovery_message,*popup_repair,*notice_repair,*notice_review,*notice_snooze;
static GtkWidget *inspector_save, *inspector_help, *manager_feedback;
static GtkSizeGroup *inspector_width;
static GtkWidget *inspector_eyebrow, *inspector_title, *inspector_saved, *inspector_current, *inspector_date, *inspector_origin, *inspector_removed;
static GtkWidget *inspector_actions, *inspector_use, *inspector_open, *inspector_rename, *inspector_delete, *inspector_create, *inspector_start;
static GtkWidget *manager_content, *intro, *intro_columns, *intro_example, *history_footer, *history_latest;
static GtkWidget *context_separator, *manager_footer;
static Bubble popup, notice;
static GtkStyleContext *bubble_style;
static GPtrArray *rows;
static GHashTable *file_browsers;
static HistoryRow *hover_row;
static gboolean removed_visible;
static gboolean reveal_current=TRUE;
static Display *display;
static Window command_window;
static Atom tray_selection, manager_atom, command_atom, check_atom, check_done_atom;

static void refresh(void);
static void update_ui(void);
static void update_encryption(JsonObject *active);
static void encryption_result(Request *request, const char *error);
static void reset_encryption(void);
static void position_bubble(Bubble *bubble);
static gboolean poll_state(gpointer data);
static void show_manager(void);
static gboolean window_key(GtkWidget *widget, GdkEventKey *event, gpointer data);
static void render_history(void);
static void render_inspector(void);
static void update_history_rows(void);
static void dock_tray(void);
static void send_request(JsonObject *request, gboolean mutation);
static void submit_request(Request *request);
static void action(GtkButton *button, gpointer data);
static void name_dialog(gboolean rename);
static void restart_done(GObject *source, GAsyncResult *result, gpointer data);
static void restart_failed(const char *detail);
static void start_restart(void);
static void repair_completed(JsonObject *result);
static void repair_failed(const char *detail);
static gboolean repair_offer(JsonObject *device);
static gboolean confirm(const char *title, const char *question, const char *text, const char *accept);
#include "slax-status-check.h"

/* Optional JSON values stay absent instead of acquiring guessed UI state. */
static const char *str(JsonObject *object, const char *key)
{
    const char *value=status_text(object,key);return value ? value : "";
}

/* The broker reports locale-neutral messages for each desktop to translate. */
static const char *service_label(const char *text)
{
    return *text ? _(text) : text;
}

/* Nested storage errors carry one message per line. */
static char *service_error(const char *text)
{
    g_auto(GStrv) lines=g_strsplit(text,"\n",-1);
    GString *result=g_string_new(NULL);
    for (char **line=lines;*line;line++)
    {
        if (line!=lines) g_string_append_c(result,'\n');
        g_string_append(result,service_label(*line));
    }
    return g_string_free(result,FALSE);
}
static gboolean flag(JsonObject *object, const char *key) { return status_value(object,key,G_TYPE_BOOLEAN) && json_object_get_boolean_member(object,key); }
static gint64 number(JsonObject *object, const char *key) { return status_value(object,key,G_TYPE_INT64) ? json_object_get_int_member(object,key) : 0; }
static JsonObject *object(JsonObject *parent, const char *key)
{
    JsonNode *node=parent ? json_object_get_member(parent, key) : NULL;
    return node && JSON_NODE_HOLDS_OBJECT(node) ? json_node_get_object(node) : NULL;
}
static JsonArray *array(JsonObject *parent, const char *key)
{
    JsonNode *node=parent ? json_object_get_member(parent, key) : NULL;
    return node && JSON_NODE_HOLDS_ARRAY(node) ? json_node_get_array(node) : NULL;
}
static guint count(JsonArray *items) { return items ? json_array_get_length(items) : 0; }

/* Storage and saved-state actions use exact opaque identities. */
static JsonObject *find(JsonArray *items, const char *key, const char *value)
{
    for (guint i=0; value && i<count(items); i++)
    {
        JsonObject *item=json_array_get_object_element(items, i);
        if (!strcmp(str(item,key),value)) return item;
    }
    return NULL;
}
static JsonObject *store(void) { return find(array(state,"stores"),"id",selected); }
static JsonObject *point(void) { return history_index && selected_point ? g_hash_table_lookup(history_index,selected_point) : NULL; }
static JsonObject *run(void) { return object(state,"run"); }

/* Identify a serialized operation, including an intent waiting behind a poll. */
static gboolean changing(const char *op)
{
    if (history_refresh_request) return !strcmp(op,str(history_refresh_request,"op"));
    if (!mutating) return FALSE;
    if (active_request && active_request->mutation && strcmp(active_request->op,op)) return FALSE;
    return !pending_request || !strcmp(pending_request->op,op);
}

static const char *point_name(JsonObject *item)
{
    if (flag(item,"initial")) return _("Initial state");
    if (flag(item,"automatic")) return _("Saved on restart");
    return str(item,"name");
}
static char *size_text(gint64 bytes) { return g_format_size_full(MAX((gint64)0,bytes),G_FORMAT_SIZE_DEFAULT); }
/* Temporary file views do not hide the engine's reported reusable capacity. */
static char *reclaimable_text(JsonObject *item)
{
    if (!item) return NULL;
    if (flag(item,"deleted") || flag(item,"protected")) return NULL;
    JsonNode *value=json_object_get_member(item,"reclaimableBytes");
    if (!value || JSON_NODE_HOLDS_NULL(value)) return NULL;
    gint64 bytes=json_node_get_int(value);
    if (!bytes) return g_strdup("0 MB");
    return bytes<1000000 ? g_strdup("<1 MB") : size_text(bytes);
}
static char *date_text(gint64 seconds)
{
    GDateTime *date=g_date_time_new_from_unix_local(seconds);
    char *text=date ? g_date_time_format(date,"%x · %H:%M") : g_strdup("");
    if (date) g_date_time_unref(date);
    return text;
}

/* Reveal hidden text only when GTK actually truncates the label. */
static gboolean label_tooltip(GtkWidget *widget, gint x, gint y, gboolean keyboard, GtkTooltip *tooltip, gpointer data)
{
    (void)x;(void)y;(void)keyboard;(void)data;
    if (!pango_layout_is_ellipsized(gtk_label_get_layout(GTK_LABEL(widget)))) return FALSE;
    const char *full=g_object_get_data(G_OBJECT(widget),"full-text");
    gtk_tooltip_set_text(tooltip,full ? full : gtk_label_get_text(GTK_LABEL(widget)));return TRUE;
}

/* Use plain GTK text, never treat saved-state names or backend errors as markup. */
static GtkWidget *label(const char *text, const char *css)
{
    GtkWidget *widget=gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(widget),0);
    gtk_label_set_ellipsize(GTK_LABEL(widget),PANGO_ELLIPSIZE_END);
    gtk_label_set_single_line_mode(GTK_LABEL(widget),TRUE);
    gtk_widget_set_has_tooltip(widget,TRUE);g_signal_connect(widget,"query-tooltip",G_CALLBACK(label_tooltip),NULL);
    if (css) gtk_style_context_add_class(gtk_widget_get_style_context(widget),css);
    return widget;
}
static void set_label(GtkWidget *widget, const char *text)
{
    if (!g_strcmp0(gtk_label_get_text(GTK_LABEL(widget)),text ? text : "")) return;
    gtk_label_set_text(GTK_LABEL(widget),text ? text : "");
}
static void clear_box(GtkWidget *widget)
{
    GList *children=gtk_container_get_children(GTK_CONTAINER(widget));
    for (GList *item=children; item; item=item->next) gtk_widget_destroy(item->data);
    g_list_free(children);
}
static GtkWidget *box(GtkOrientation orientation, int spacing) { return gtk_box_new(orientation,spacing); }
static void pack(GtkWidget *parent, GtkWidget *child, gboolean expand) { gtk_box_pack_start(GTK_BOX(parent),child,expand,expand,0); }

/* Help text wraps within the current window instead of forcing a wider layout. */
static GtkWidget *paragraph(const char *text)
{
    GtkWidget *widget=gtk_label_new(text);gtk_label_set_xalign(GTK_LABEL(widget),0);gtk_label_set_line_wrap(GTK_LABEL(widget),TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(widget),PANGO_WRAP_WORD_CHAR);gtk_label_set_max_width_chars(GTK_LABEL(widget),74);return widget;
}

/* Informational history messages are placeholders, never selectable saved-state rows. */
static void history_placeholder(const char *text)
{
    GtkWidget *message=paragraph(text);gtk_widget_set_size_request(message,-1,36);gtk_widget_set_valign(message,GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(message),"muted");
    gtk_list_box_set_placeholder(GTK_LIST_BOX(history_list),message);gtk_widget_show(message);
}

/* Hide the explicit popup; no tray bubble takes a device grab. */
static void hide_popup(void)
{
    if (popup.window) gtk_widget_hide(popup.window);
    if (tray) gtk_widget_set_has_tooltip(tray,TRUE);
}

/* Dialogs appear only after explicit actions and use the ordinary native window frame. */
static void window_message(GtkWidget *parent, const char *title, const char *text)
{
    hide_popup();
    GtkWidget *dialog=gtk_message_dialog_new(gtk_widget_get_visible(parent) ? GTK_WINDOW(parent) : NULL,
        GTK_DIALOG_DESTROY_WITH_PARENT,GTK_MESSAGE_ERROR,GTK_BUTTONS_CLOSE,"%s",title);
    gtk_window_set_titlebar(GTK_WINDOW(dialog),NULL);gtk_window_set_title(GTK_WINDOW(dialog),title);
    if (!gtk_widget_get_visible(parent)) gtk_window_set_position(GTK_WINDOW(dialog),GTK_WIN_POS_CENTER);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog),"%s",text);
    gtk_dialog_run(GTK_DIALOG(dialog));gtk_widget_destroy(dialog);
}

/* Saved-state and tray actions share the manager as their normal dialog parent. */
static void message(const char *title, const char *text) { window_message(manager,title,text); }

/* Send one complete JSON command; no shell or UI-supplied filesystem paths cross the boundary. */
static JsonObject *command(const char *op, gboolean with_store)
{
    JsonObject *request=json_object_new();
    json_object_set_string_member(request,"op",op);
    if (with_store && selected) json_object_set_string_member(request,"storeId",selected);
    return request;
}

static void request_free(gpointer data)
{
    Request *request=data;
    g_clear_pointer(&request->points,g_hash_table_unref);
    if (request->password) {explicit_bzero(request->password,strlen(request->password));g_free(request->password);}
    json_object_unref(request->request);g_free(request->op);g_free(request->store);g_free(request);
}

/* Reject incomplete replies before replacing confirmed data or walking external history. */
static gboolean valid_reply(JsonObject *reply, Request *request, GError **error)
{
    const char *op=request->op;
    if (!status_value(reply,"ok",G_TYPE_BOOLEAN)) goto invalid;
    if (!flag(reply,"ok"))
    {
        if (!status_text(object(reply,"error"),"message")) goto invalid;
        return TRUE;
    }
    JsonObject *value=object(reply,"result");
    if (!value) goto invalid;
    if (!g_strcmp0(op,"history")) return valid_history(value,&request->points,error);
    if (!g_strcmp0(op,"storage.progress"))
    {
        const char *modes[]={"plain","encrypted","encrypting","decrypting",NULL};
        if (!g_strv_contains(modes,str(value,"encryption")) || !status_value(value,"conversionPercent",G_TYPE_INT64)) goto invalid;
        gint64 percent=number(value,"conversionPercent");
        if (percent<0 || percent>100) goto invalid;
        if (json_object_has_member(value,"conversionError") && !status_value(value,"conversionError",G_TYPE_INT64)) goto invalid;
    }
    if (!g_strcmp0(op,"storage.check") || !g_strcmp0(op,"storage.repair"))
    {
        gboolean identified=status_text(value,"device") && status_text(value,"filesystem");
        gboolean capability=status_text(value,"error") && status_value(value,"canRepair",G_TYPE_BOOLEAN);
        if (!identified || !capability) goto invalid;
    }
    if (!g_strcmp0(op,"state"))
    {
        JsonArray *stores=array(value,"stores"),*drives=array(value,"drives");
        if (!object(value,"run") || !stores || !drives) goto invalid;
        const char *location_icons[]={"","memory","compact-disc","hard-drive","usb","layer-group","server",NULL};
        JsonObject *current=object(value,"run"),*recovery=object(value,"recovery");
        if (!status_text(current,"sourceIcon") || !g_strv_contains(location_icons,str(current,"sourceIcon"))) goto invalid;
        if (!status_text(current,"storageIcon") || !g_strv_contains(location_icons,str(current,"storageIcon"))) goto invalid;
        if (recovery && (!status_text(recovery,"device") || !status_text(recovery,"filesystem") || !status_text(recovery,"error") || !status_value(recovery,"canRepair",G_TYPE_BOOLEAN))) goto invalid;
        for (guint i=0;i<count(stores);i++)
            if (!JSON_NODE_HOLDS_OBJECT(json_array_get_element(stores,i))) goto invalid;
        const char *fields[]={"id","device","label","path","filesystem","icon","setupError"};
        const char *icons[]={"hard-drive","usb","layer-group","server",NULL};
        for (guint i=0;i<count(drives);i++)
        {
            JsonNode *node=json_array_get_element(drives,i);if (!JSON_NODE_HOLDS_OBJECT(node)) goto invalid;
            JsonObject *drive=json_node_get_object(node);
            for (guint j=0;j<G_N_ELEMENTS(fields);j++) if (!status_text(drive,fields[j])) goto invalid;
            if (!g_strv_contains(icons,str(drive,"icon")) || !*str(drive,"id")) goto invalid;
            if (!g_path_is_absolute(str(drive,"device"))) goto invalid;
            if (*str(drive,"path") && !g_path_is_absolute(str(drive,"path"))) goto invalid;
            if (!status_value(drive,"writable",G_TYPE_BOOLEAN) || !status_value(drive,"canSetup",G_TYPE_BOOLEAN)) goto invalid;
            if (!status_value(drive,"freeBytes",G_TYPE_INT64) || !status_value(drive,"totalBytes",G_TYPE_INT64)) goto invalid;
            if (number(drive,"freeBytes")<0 || number(drive,"totalBytes")<0 || (flag(drive,"canSetup") && !flag(drive,"writable"))) goto invalid;
        }
    }
    if (!g_strcmp0(op,"point.create") && !identity(status_text(value,"pointId"))) goto invalid;
    if (!g_strcmp0(op,"files.open") && !g_path_is_absolute(str(value,"path"))) goto invalid;
    return TRUE;
invalid:
    g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,_("The storage service returned an invalid reply."));
    return FALSE;
}

/* Blocking socket work runs exclusively in GTask's worker, including JSON decoding. */
static void request_worker(GTask *task, gpointer source, gpointer task_data, GCancellable *cancel)
{
    (void)source;
    Request *request=task_data;
    GError *error=NULL;
    GSocketClient *client=g_socket_client_new();
    g_socket_client_set_timeout(client,!strcmp(request->op,"storage.repair") ? 0 : 120);
    GSocketAddress *address=g_unix_socket_address_new("/run/slax-status/socket");
    GSocketConnection *connection=g_socket_client_connect(client,G_SOCKET_CONNECTABLE(address),cancel,&error);
    g_object_unref(address);g_object_unref(client);
    if (!connection) {g_task_return_error(task,error);return;}
    JsonNode *node=json_node_new(JSON_NODE_OBJECT);json_node_set_object(node,request->request);
    char *json=json_to_string(node,FALSE),*line=g_strconcat(json,"\n",NULL);
    json_node_free(node);g_free(json);
    GOutputStream *output=g_io_stream_get_output_stream(G_IO_STREAM(connection));
    gboolean written=g_output_stream_write_all(output,line,strlen(line),NULL,cancel,&error);
    g_free(line);
    if (request->password)
    {
        gsize size=strlen(request->password);
        if (written) written=g_output_stream_write_all(output,request->password,size,NULL,cancel,&error);
        explicit_bzero(request->password,size);g_clear_pointer(&request->password,g_free);
    }
    JsonParser *parser=json_parser_new();
    if (written)
    {
        GDataInputStream *input=g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(connection)));
        gsize length=0;
        char *reply=g_data_input_stream_read_line_utf8(input,&length,cancel,&error);
        if (reply) json_parser_load_from_data(parser,reply,length,&error);
        else if (!error) g_set_error_literal(&error,G_IO_ERROR,G_IO_ERROR_CLOSED,_("The storage service closed the connection."));
        g_free(reply);g_object_unref(input);
    }
    g_io_stream_close(G_IO_STREAM(connection),NULL,NULL);g_object_unref(connection);
    JsonNode *root=json_parser_get_root(parser);
    if (!error && (!root || !JSON_NODE_HOLDS_OBJECT(root)))
        g_set_error_literal(&error,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,_("The storage service returned an invalid reply."));
    if (!error) valid_reply(json_node_get_object(root),request,&error);
    if (error) g_task_return_error(task,error);
    else g_task_return_pointer(task,json_object_ref(json_node_get_object(root)),(GDestroyNotify)json_object_unref);
    g_object_unref(parser);
}

/* Only tree changes require rebuilding rows; names, capacity and action state update in place. */
static void copy_history_field(JsonObject *source, const char *name, JsonNode *value, gpointer data)
{
    (void)source;
    const char *metadata[]={"reclaimableBytes","name","automatic","protected","filesOpen",NULL};
    if (!g_strv_contains(metadata,name)) json_object_set_member(data,name,json_node_copy(value));
}

/* Capacity changes update labels in place without replacing hovered or selected rows. */
static char *signature(JsonNode *node)
{
    if (!node) return g_strdup("");
    JsonObject *source=json_node_get_object(node),*copy=json_object_new();
    json_object_foreach_member(source,copy_history_field,copy);
    JsonArray *catalog=array(source,"snapshots"),*points=json_array_new();
    for (guint i=0;i<count(catalog);i++)
    {
        JsonObject *point=json_object_new();json_object_foreach_member(json_array_get_object_element(catalog,i),copy_history_field,point);
        json_array_add_object_element(points,point);
    }
    json_object_set_array_member(copy,"snapshots",points);
    JsonNode *root=json_node_new(JSON_NODE_OBJECT);json_node_take_object(root,copy);
    char *text=json_to_string(root,FALSE);json_node_free(root);return text;
}

/* Only the open RAM drive chooser needs fresh device discovery on every poll. */
static gboolean choosing_drive(JsonObject *current)
{
    return gtk_widget_get_visible(manager) && (!current || !strcmp(str(current,"kind"),"ram"));
}

/* Start the five-second burst once per conversion, including one first observed after login. */
static void schedule_poll(JsonObject *next, gboolean store_changed)
{
    const char *mode=str(next,"encryption");
    guint interval=choosing_drive(next) ? 1000 : 3000;
    if (!strcmp(mode,"encrypting") || !strcmp(mode,"decrypting"))
    {
        gint64 now=g_get_monotonic_time();
        if (!fast_progress_until || store_changed || strcmp(mode,str(run(),"encryption")))
            fast_progress_until=now+5*G_USEC_PER_SEC;
        interval=now<fast_progress_until ? 200 : 1000;
    }
    else fast_progress_until=0;
    if (interval==poll_interval) return;
    if (poll_source) g_source_remove(poll_source);
    poll_interval=interval;poll_source=g_timeout_add(interval,poll_state,NULL);
}

/* Apply confirmed results on GTK's thread and reload authoritative state after every mutation. */
static void request_done(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;(void)data;
    Request *request=g_task_get_task_data(G_TASK(result));
    GError *error=NULL;
    JsonObject *reply=g_task_propagate_pointer(G_TASK(result),&error);
    requesting=FALSE;active_request=NULL;mutating=pending_request || history_refresh_request;
    gboolean failed=error || !flag(reply,"ok");
    gboolean progress=!strcmp(request->op,"storage.progress");
    if (failed && (!strcmp(request->op,"restart.prepare") || !strcmp(request->op,"storage.prepare")))
    {
        g_autofree char *detail=service_error(error ? error->message : str(object(reply,"error"),"message"));
        restart_failed(detail);
    }
    else if (restart_error && !strcmp(request->op,"restart.cancel"))
    {
        char *text=g_strdup_printf("%s\n\n%s",restart_error,failed ? _("The restart request could not be cancelled. Do not restart until the storage problem is resolved.") : _("Slax has not restarted. The requested restore was cancelled. Your Keep changes after restart setting is unchanged."));
        g_clear_pointer(&restart_error,g_free);g_clear_pointer(&restart_request,json_object_unref);
        message(_("Cannot restart Slax"),text);g_free(text);
    }
    else if (failed)
    {
        g_autofree char *detail=service_error(error ? error->message : str(object(reply,"error"),"message"));
        if (!strcmp(request->op,"storage.repair")) repair_failed(detail);
        else if (!strcmp(request->op,"storage.check")) {repair_reply(FALSE);message(_("Cannot check filesystem"),detail);}
        else if (json_object_has_member(request->request,"passwordBytes")) encryption_result(request,detail);
        else if (request->mutation) message(_("The action could not be completed"),detail);
        else if (!strcmp(request->op,"state") || progress)
        {
            g_free(connection_error);connection_error=g_strdup(detail);schedule_poll(NULL,FALSE);
        }
        else if (!strcmp(request->op,"history") && !g_strcmp0(selected,request->store))
        {
            g_free(history_error);history_error=g_strdup(detail);
            /* Retain the confirmed tree during transient failures; retry an initial placeholder. */
            if (!history || g_strcmp0(history_store,selected)) {history_placeholder(detail);manager_dirty=TRUE;}
        }
    }
    else
    {
        JsonObject *value=object(reply,"result");
        if (!strcmp(request->op,"state"))
        {
            gboolean store_changed=g_strcmp0(selected,str(object(value,"run"),"storeId"))!=0;
            schedule_poll(object(value,"run"),store_changed);
            if (state) json_object_unref(state);
            state=json_object_ref(value);g_clear_pointer(&connection_error,g_free);
            if (store_changed)
            {
                reset_encryption();
                g_clear_pointer(&history_refresh_request,json_object_unref);mutating=pending_request!=NULL;
                g_free(selected);selected=g_strdup(str(run(),"storeId"));
                g_clear_pointer(&history_error,g_free);
                g_clear_pointer(&selected_point,g_free);manager_dirty=TRUE;reveal_current=TRUE;
                render_history();render_inspector();
            }
        }
        else if (progress && !g_strcmp0(selected,request->store))
        {
            schedule_poll(value,FALSE);copy_encryption(run(),value);
        }
        else if (!strcmp(request->op,"history") && !g_strcmp0(selected,request->store))
        {
            g_clear_pointer(&history_error,g_free);
            char *current=signature(json_object_get_member(reply,"result"));
            gboolean changed=g_strcmp0(current,history_signature) || g_strcmp0(history_store,selected);
            g_clear_pointer(&history_index,g_hash_table_unref);
            if (history) json_object_unref(history);
            history=json_object_ref(value);
            history_index=g_steal_pointer(&request->points);
            g_free(history_store);history_store=g_strdup(selected);
            g_free(history_signature);history_signature=current;
            /* Keep controls busy through slow reports and transient refresh failures. */
            if (history_refresh_request && !g_strcmp0(request->store,str(history_refresh_request,"storeId")))
            {
                JsonObject *saved=g_hash_table_lookup(history_index,str(history_refresh_request,"pointId"));
                gboolean deleting=!strcmp(str(history_refresh_request,"op"),"point.delete");
                gboolean complete;
                if (deleting) complete=!saved || flag(saved,"deleted");
                else complete=saved && !strcmp(str(saved,"name"),str(history_refresh_request,"name"));
                if (complete)
                {
                    if (deleting) {g_clear_pointer(&selected_point,g_free);manager_dirty=TRUE;}
                    g_clear_pointer(&history_refresh_request,json_object_unref);mutating=pending_request!=NULL;
                }
            }
            if (changed || manager_dirty) {render_history();render_inspector();manager_dirty=FALSE;}
            else update_history_rows();
        }
        else if (request->mutation)
        {
            if (!strcmp(request->op,"storage.check") && !repair_offer(value)) repair_reply(FALSE);
            if (!strcmp(request->op,"restart.prepare") || !strcmp(request->op,"storage.prepare"))
            {
                start_restart();
            }
            if (!strcmp(request->op,"storage.repair")) repair_completed(value);
            if (json_object_has_member(request->request,"passwordBytes")) encryption_result(request,NULL);
            if (!strcmp(request->op,"point.create")) {g_free(selected_point);selected_point=g_strdup(str(value,"pointId"));}
            if (!strcmp(request->op,"point.delete") || !strcmp(request->op,"point.rename")) {history_refresh_request=json_object_ref(request->request);mutating=TRUE;}
            if (!strcmp(request->op,"run.save")) json_object_set_boolean_member(run(),"save",flag(request->request,"save"));
            if (!strcmp(request->op,"point.create") || !strcmp(request->op,"point.delete")) manager_dirty=TRUE;
        }
    }
    g_clear_error(&error);if (reply) json_object_unref(reply);
    if (progress && !failed)
    {
        update_encryption(store());
        if (gtk_widget_get_visible(popup.window)) position_bubble(&popup);
    }
    else update_ui();
    gboolean history_missing=!history || g_strcmp0(history_store,selected);
    gboolean history_needed=gtk_widget_get_visible(manager) || history_refresh_request || history_missing;
    if (pending_request) submit_request(g_steal_pointer(&pending_request));
    else if (request->mutation || (progress && failed)) refresh();
    else if (!strcmp(request->op,"state") && store() && history_needed)
        send_request(command("history",TRUE),FALSE);
    else if (!strcmp(request->op,"history") && g_strcmp0(request->store,selected) && gtk_widget_get_visible(manager) && store())
        send_request(command("history",TRUE),FALSE);
}

/* One request at a time also prevents conflicting UI mutations and stale poll replies. */
static void submit_request(Request *request)
{
    if (requesting)
    {
        /* Keep the newest native switch intent instead of dropping rapid changes. */
        if (request->mutation && !strcmp(request->op,"run.save") && changing("run.save")) g_clear_pointer(&pending_request,request_free);
        if (request->mutation && !pending_request) {pending_request=request;mutating=TRUE;update_ui();}
        else request_free(request);
        return;
    }
    requesting=TRUE;active_request=request;mutating=request->mutation || history_refresh_request;
    if (strcmp(request->op,"storage.progress")) update_ui();
    GTask *task=g_task_new(NULL,NULL,request_done,NULL);
    g_task_set_task_data(task,request,request_free);g_task_run_in_thread(task,request_worker);g_object_unref(task);
}

/* Password bytes travel only on the authenticated socket, outside serialized JSON. */
static void queue_command(JsonObject *value, gboolean mutation, char *password)
{
    Request *request=g_new0(Request,1);
    request->request=value;request->op=g_strdup(str(value,"op"));request->store=g_strdup(str(value,"storeId"));request->mutation=mutation;
    if (password) {request->password=password;json_object_set_int_member(value,"passwordBytes",strlen(password));}
    submit_request(request);
}

/* Ordinary commands carry just their JSON header. */
static void send_request(JsonObject *value, gboolean mutation)
{
    queue_command(value,mutation,NULL);
}
/* Bypass the broker's device cache while choosing a drive for the next run. */
static void refresh(void)
{
    if (requesting || restart_request) return;
    next_full_poll=g_get_monotonic_time()+3*G_USEC_PER_SEC;
    JsonObject *request=command("state",FALSE);
    if (choosing_drive(run())) json_object_set_boolean_member(request,"refresh",TRUE);
    send_request(request,FALSE);
}

/* Keep ordinary status and history on their normal cadence between progress-only reads. */
static gboolean poll_state(gpointer data)
{
    (void)data;
    if (!requesting && !restart_request)
    {
        if (!fast_progress_until || g_get_monotonic_time()>=next_full_poll) refresh();
        else send_request(command("storage.progress",TRUE),FALSE);
    }
    return G_SOURCE_CONTINUE;
}

/* Give controls the same native relief and separate accessible labels as the mockup. */
static GtkWidget *button(const char *text, const char *icon, const char *op)
{
    GtkWidget *widget=icon ? gtk_button_new_from_icon_name(icon,GTK_ICON_SIZE_BUTTON) : gtk_button_new_with_label(text);
    if (icon) {atk_object_set_name(gtk_widget_get_accessible(widget),text);gtk_style_context_add_class(gtk_widget_get_style_context(widget),"icon-button");}
    if (op) g_signal_connect(widget,"clicked",G_CALLBACK(action),(gpointer)op);
    return widget;
}
/* Change the child only at operation transitions so GTK never restarts a running animation. */
static void button_activity(GtkWidget *widget, const char *text, gboolean working)
{
    if (!strcmp(gtk_button_get_label(GTK_BUTTON(widget)),text)) return;
    gtk_button_set_label(GTK_BUTTON(widget),text);
    GtkWidget *spinner=gtk_button_get_image(GTK_BUTTON(widget));
    if (!spinner)
    {
        spinner=gtk_spinner_new();gtk_widget_set_no_show_all(spinner,TRUE);
        gtk_button_set_image(GTK_BUTTON(widget),spinner);gtk_button_set_always_show_image(GTK_BUTTON(widget),TRUE);
    }
    if (working) gtk_spinner_start(GTK_SPINNER(spinner));else gtk_spinner_stop(GTK_SPINNER(spinner));
    gtk_widget_set_visible(spinner,working);
}

/* Give link-style controls a pointer only inside their own input window. */
static void link_realized(GtkWidget *widget, gpointer data)
{
    (void)data;GdkCursor *cursor=gdk_cursor_new_from_name(gtk_widget_get_display(widget),"pointer");
    gdk_window_set_cursor(gtk_button_get_event_window(GTK_BUTTON(widget)),cursor);g_object_unref(cursor);
}
static GtkWidget *link_button(const char *text, const char *op)
{
    GtkWidget *widget=button(text,NULL,op);
    gtk_style_context_add_class(gtk_widget_get_style_context(widget),"link");
    g_signal_connect(widget,"realize",G_CALLBACK(link_realized),NULL);
    return widget;
}
static GtkWidget *primary_button(const char *text, const char *op)
{
    GtkWidget *widget=button(text,NULL,op);
    gtk_style_context_add_class(gtk_widget_get_style_context(widget),"primary-action");
    return widget;
}

/* Wrap localized headings while keeping device descriptions on one line. */
static GtkWidget *location_row(const char *heading, Location *value)
{
    GtkWidget *row=box(GTK_ORIENTATION_HORIZONTAL,12);value->heading=paragraph(heading);
    gtk_style_context_add_class(gtk_widget_get_style_context(value->heading),"muted");
    gtk_widget_set_size_request(value->heading,98,-1);gtk_label_set_max_width_chars(GTK_LABEL(value->heading),12);
    pack(row,value->heading,FALSE);
    GtkWidget *content=box(GTK_ORIENTATION_HORIZONTAL,6);
    value->icon=gtk_image_new_from_icon_name("slax-status-memory-symbolic",GTK_ICON_SIZE_MENU);gtk_image_set_pixel_size(GTK_IMAGE(value->icon),16);gtk_widget_set_no_show_all(value->icon,TRUE);
    pack(content,value->icon,FALSE);value->text=label(_("Loading…"),NULL);pack(content,value->text,TRUE);pack(row,content,TRUE);return row;
}

/* Source and changes locations share the same device artwork in both views. */
static void set_location(Location *location, const char *text, const char *icon)
{
    set_label(location->text,text);
    char *name=g_strdup_printf("slax-status-%s-symbolic",icon);
    const char *current=NULL;gtk_image_get_icon_name(GTK_IMAGE(location->icon),&current,NULL);
    if (g_strcmp0(current,name)) gtk_image_set_from_icon_name(GTK_IMAGE(location->icon),name,GTK_ICON_SIZE_MENU);
    gtk_widget_set_visible(location->icon,*icon!=0);g_free(name);
}

/* Let GTK's requested position wait for the asynchronous, durable policy update. */
static gboolean save_changed(GtkSwitch *widget, gboolean save, gpointer data)
{
    (void)widget;(void)data;
    if (updating) return FALSE;
    if ((mutating && !changing("run.save")) || restart_request || !flag(run(),"canSetSave")) return TRUE;
    JsonObject *request=command("run.save",FALSE);
    json_object_set_boolean_member(request,"save",save);
    send_request(request,TRUE);
    return TRUE;
}
/* Share the switch layout while callers choose live or confirmation-only behavior. */
static GtkWidget *save_control(GtkWidget **toggle, GtkWidget **help)
{
    GtkWidget *outer=box(GTK_ORIENTATION_VERTICAL,8),*row=box(GTK_ORIENTATION_HORIZONTAL,10);
    GtkWidget *heading=paragraph(_("Keep changes after restart"));
    pack(row,heading,TRUE);
    *toggle=gtk_switch_new();gtk_widget_set_valign(*toggle,GTK_ALIGN_CENTER);pack(row,*toggle,FALSE);
    atk_object_set_name(gtk_widget_get_accessible(*toggle),_("Keep changes after restart"));
    pack(outer,row,FALSE);*help=paragraph("");gtk_style_context_add_class(gtk_widget_get_style_context(*help),"muted");pack(outer,*help,FALSE);
    return outer;
}
static void update_save(GtkWidget *toggle, GtkWidget *help)
{
    gboolean save=flag(run(),"save");
    /* Describe the latest intent while acknowledgements catch up with the native thumb. */
    if (changing("run.save")) save=flag((pending_request ? pending_request : active_request)->request,"save");
    if (!mutating)
    {
        /* Setting an unchanged active value cancels GTK's animation and can strand its slider. */
        updating=TRUE;
        if (gtk_switch_get_active(GTK_SWITCH(toggle))!=save) gtk_switch_set_active(GTK_SWITCH(toggle),save);
        gtk_switch_set_state(GTK_SWITCH(toggle),save);updating=FALSE;
    }
    gtk_widget_set_sensitive(toggle,flag(run(),"canSetSave") && (!mutating || changing("run.save")) && !restart_request);
    const char *text=save
        ? _("Next time Slax starts, it will pick up where you left off, with the changes made in Slax since this startup.")
        : _("Next time Slax starts, it will return to the state it started from at the beginning of this session.");
    if (!strcmp(str(run(),"kind"),"ram")) text=_("Changes stay in RAM until shutdown.");
    else if (!flag(run(),"canSetSave")) text=_("This run cannot change its save setting.");
    set_label(help,text);
}

/* Match the keyboard applet's continuous themed outline around the popover tail. */
static gboolean bubble_draw(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    Bubble *bubble=data;
    int width=gtk_widget_get_allocated_width(widget),height=gtk_widget_get_allocated_height(widget);
    int top=bubble->bottom ? 0 : 12,edge=bubble->bottom ? height-12 : 12,tip=bubble->bottom ? height-1 : 1;
    cairo_save(cr);cairo_set_operator(cr,CAIRO_OPERATOR_SOURCE);cairo_set_source_rgba(cr,0,0,0,0);cairo_paint(cr);
    if (width<24 || height<12) {cairo_restore(cr);return FALSE;}
    int arrow=CLAMP(bubble->arrow,12,width-12);
    cairo_set_operator(cr,CAIRO_OPERATOR_OVER);
    gtk_render_background(bubble_style,cr,0,top,width,height-12);
    gtk_render_frame_gap(bubble_style,cr,0,top,width,height-12,bubble->bottom ? GTK_POS_BOTTOM : GTK_POS_TOP,arrow-10,arrow+10);
    GdkRGBA background,border;
    gtk_style_context_get_background_color(bubble_style,GTK_STATE_FLAG_NORMAL,&background);
    gtk_style_context_get_border_color(bubble_style,GTK_STATE_FLAG_NORMAL,&border);
    cairo_move_to(cr,arrow-10,edge);cairo_line_to(cr,arrow,tip);cairo_line_to(cr,arrow+10,edge);cairo_close_path(cr);
    gdk_cairo_set_source_rgba(cr,&background);cairo_fill(cr);
    cairo_move_to(cr,arrow-10,edge);cairo_line_to(cr,arrow,tip);cairo_line_to(cr,arrow+10,edge);
    gdk_cairo_set_source_rgba(cr,&border);cairo_set_line_width(cr,1);cairo_stroke(cr);cairo_restore(cr);return FALSE;
}

/* Re-anchor the actual window size after GTK and the window manager finish placing it. */
static void anchor_bubble(Bubble *bubble, int width, int height)
{
    if (!tray || !gtk_widget_get_realized(tray)) return;
    int x,y;GtkAllocation anchor;gtk_widget_get_allocation(tray,&anchor);
    gdk_window_get_origin(gtk_widget_get_window(tray),&x,&y);
    GdkMonitor *monitor=gdk_display_get_monitor_at_window(gtk_widget_get_display(tray),gtk_widget_get_window(tray));
    if (!monitor) return;
    GdkRectangle area;gdk_monitor_get_geometry(monitor,&area);
    int left=CLAMP(x+anchor.width/2-width+32,area.x+10,MAX(area.x+10,area.x+area.width-width-10));
    int top=bubble->bottom ? y-height : y+anchor.height;
    bubble->arrow=CLAMP(x+anchor.width/2-left,20,width-20);
    int current_x,current_y;gtk_window_get_position(GTK_WINDOW(bubble->window),&current_x,&current_y);
    top=CLAMP(top,area.y,MAX(area.y,area.y+area.height-height));
    if (current_x!=left || current_y!=top) gtk_window_move(GTK_WINDOW(bubble->window),left,top);
    gtk_widget_queue_draw(bubble->window);
}
/* Window-manager remapping must not retain an earlier size or position. */
static gboolean bubble_configure(GtkWidget *widget, GdkEventConfigure *event, gpointer data)
{
    if (gtk_widget_get_visible(widget)) anchor_bubble(data,event->width,event->height);
    return FALSE;
}

/* Measure the body without its tail, then choose the side of the tray with enough room. */
static void position_bubble(Bubble *bubble)
{
    if (!tray || !gtk_widget_get_realized(tray)) return;
    GdkWindow *window=gtk_widget_get_window(tray);int x,y;gdk_window_get_origin(window,&x,&y);
    GdkMonitor *monitor=gdk_display_get_monitor_at_window(gtk_widget_get_display(tray),window);
    if (!monitor) return;
    GdkRectangle area;gdk_monitor_get_geometry(monitor,&area);
    int width=MIN(480,area.width-20);
    if (bubble==&popup)
    {
        int natural=0;GList *children=gtk_container_get_children(GTK_CONTAINER(bubble->body));
        for (GList *item=children;item;item=item->next)
        {
            int child_width;if (!gtk_widget_get_visible(item->data)) continue;
            gtk_widget_get_preferred_width(item->data,NULL,&child_width);natural=MAX(natural,child_width);
        }
        g_list_free(children);width=MIN(CLAMP(natural+40,350,600),area.width-20);
    }
    gtk_widget_set_size_request(bubble->body,MAX(1,width-40),-1);
    /* Include content padding and the tail without temporarily changing live margins. */
    int height;gtk_widget_get_preferred_height_for_width(bubble->body,width,NULL,&height);
    height+=44-gtk_widget_get_margin_top(bubble->body)-gtk_widget_get_margin_bottom(bubble->body);
    bubble->bottom=y-area.y>=height;
    gtk_widget_set_margin_top(bubble->body,bubble->bottom ? 16 : 28);
    gtk_widget_set_margin_bottom(bubble->body,bubble->bottom ? 28 : 16);
    int current_width,current_height;gtk_window_get_size(GTK_WINDOW(bubble->window),&current_width,&current_height);
    if (current_width!=width || current_height!=height) gtk_window_resize(GTK_WINDOW(bubble->window),width,height);
    anchor_bubble(bubble,width,height);
}
/* Ordinary window focus dismisses the interactive bubble without intercepting outside input. */
static gboolean popup_focus_out(GtkWidget *widget, GdkEventFocus *event, gpointer data)
{
    (void)event;(void)data;gtk_widget_hide(widget);return FALSE;
}
static gboolean popup_key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
    (void)widget;(void)data;if (event->keyval!=GDK_KEY_Escape) return FALSE;hide_popup();return TRUE;
}

/* Give X11 a transparent background before mapping the bubble. */
static void bubble_realized(GtkWidget *widget, gpointer data)
{
    (void)data;
    GdkWindow *window=gtk_widget_get_window(widget);
    if (GDK_IS_X11_WINDOW(window) && gdk_visual_get_depth(gdk_window_get_visual(window))==32)
        XSetWindowBackground(GDK_WINDOW_XDISPLAY(window),GDK_WINDOW_XID(window),0);
}

/* Keep passive notifications separate: never activate, focus or grab the user's applications. */
static void make_bubble(Bubble *bubble, const char *role)
{
    bubble->window=gtk_window_new(bubble==&notice ? GTK_WINDOW_POPUP : GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(bubble->window),_("Slax Status"));gtk_window_set_role(GTK_WINDOW(bubble->window),role);
    gtk_window_set_accept_focus(GTK_WINDOW(bubble->window),bubble==&popup);gtk_window_set_focus_on_map(GTK_WINDOW(bubble->window),bubble==&popup);
    gtk_window_set_decorated(GTK_WINDOW(bubble->window),FALSE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(bubble->window),TRUE);gtk_window_set_skip_pager_hint(GTK_WINDOW(bubble->window),TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(bubble->window),TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(bubble->window),bubble==&notice ? GDK_WINDOW_TYPE_HINT_NOTIFICATION : GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_widget_set_app_paintable(bubble->window,TRUE);gtk_widget_set_name(bubble->window,"slax-status-bubble");
    GdkVisual *visual=gdk_screen_get_rgba_visual(gtk_widget_get_screen(bubble->window));
    if (visual) gtk_widget_set_visual(bubble->window,visual);
    bubble->body=box(GTK_ORIENTATION_VERTICAL,12);
    gtk_widget_set_margin_start(bubble->body,20);gtk_widget_set_margin_end(bubble->body,20);
    gtk_container_add(GTK_CONTAINER(bubble->window),bubble->body);
    g_signal_connect_after(bubble->window,"realize",G_CALLBACK(bubble_realized),NULL);
    g_signal_connect(bubble->window,"draw",G_CALLBACK(bubble_draw),bubble);
    g_signal_connect(bubble->window,"configure-event",G_CALLBACK(bubble_configure),bubble);
}

#include "slax-status-encryption.h"

/* The fixed status layout shares its fields with the manager instead of duplicating backend policy. */
static void make_popups(void)
{
    GtkWidgetPath *path=gtk_widget_path_new();gtk_widget_path_append_type(path,GTK_TYPE_POPOVER);
    gtk_widget_path_iter_set_object_name(path,-1,"popover");bubble_style=gtk_style_context_new();gtk_style_context_set_path(bubble_style,path);
    gtk_style_context_add_class(bubble_style,GTK_STYLE_CLASS_BACKGROUND);gtk_widget_path_unref(path);
    make_bubble(&popup,"slax-status-popup");
    GtkWidget *header=box(GTK_ORIENTATION_HORIZONTAL,12),*titles=box(GTK_ORIENTATION_VERTICAL,2);
    pack(header,gtk_image_new_from_icon_name("slax-status",GTK_ICON_SIZE_LARGE_TOOLBAR),FALSE);
    popup_title=label(_("Slax Status"),"title");pack(titles,popup_title,FALSE);
    pack(header,titles,TRUE);pack(header,button(_("Close popup"),"window-close-symbolic","close-popup"),FALSE);pack(popup.body,header,FALSE);
    pack(popup.body,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),FALSE);
    GtkWidget *locations=box(GTK_ORIENTATION_VERTICAL,6);pack(locations,location_row(_("Running from"),&popup_source),FALSE);
    pack(locations,location_row(_("Changes on"),&popup_storage),FALSE);pack(popup.body,locations,FALSE);
    popup_crypto_row=location_row(_("Encryption"),&popup_crypto);pack(locations,popup_crypto_row,FALSE);
    gtk_widget_set_margin_top(popup_source.icon,1);gtk_widget_set_margin_top(popup_storage.icon,1);gtk_widget_set_margin_top(popup_crypto.icon,1);
    popup_recovery=box(GTK_ORIENTATION_VERTICAL,8);popup_recovery_message=paragraph("");pack(popup_recovery,popup_recovery_message,FALSE);
    popup_repair=button(_("Check and repair…"),NULL,"repair");pack(popup_recovery,popup_repair,FALSE);pack(popup.body,popup_recovery,FALSE);
    pack(popup.body,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),FALSE);
    GtkWidget *capacity=box(GTK_ORIENTATION_HORIZONTAL,8);gtk_widget_set_halign(capacity,GTK_ALIGN_END);
    /* TRANSLATORS: Label before the amount of available RAM or disk space. */
    GtkWidget *available_label=label(_("available"),NULL);gtk_widget_set_valign(available_label,GTK_ALIGN_END);gtk_widget_set_margin_bottom(available_label,4);pack(capacity,available_label,FALSE);
    popup_space=label(_("Loading…"),"metric");pack(capacity,popup_space,FALSE);
    GtkWidget *storage=box(GTK_ORIENTATION_VERTICAL,8);pack(storage,capacity,FALSE);
    popup_meter=gtk_progress_bar_new();gtk_widget_set_tooltip_text(popup_meter,_("Space used"));pack(storage,popup_meter,FALSE);pack(popup.body,storage,FALSE);
    pack(popup.body,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),FALSE);
    pack(popup.body,save_control(&popup_save,&popup_help),FALSE);
    gtk_label_set_max_width_chars(GTK_LABEL(popup_help),35);
    gtk_widget_set_halign(popup_help,GTK_ALIGN_START);
    g_signal_connect(popup_save,"state-set",G_CALLBACK(save_changed),NULL);
    pack(popup.body,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),FALSE);
    GtkWidget *footer=box(GTK_ORIENTATION_HORIZONTAL,10);popup_status=label("","muted");pack(footer,popup_status,TRUE);
    pack(footer,button(_("Saved states"),NULL,"manager"),FALSE);pack(footer,button(_("Encryption"),NULL,"encryption"),FALSE);pack(popup.body,footer,FALSE);
    g_signal_connect(popup.window,"focus-out-event",G_CALLBACK(popup_focus_out),NULL);
    g_signal_connect(popup.window,"key-press-event",G_CALLBACK(popup_key),NULL);
    gtk_widget_add_events(popup.window,GDK_BUTTON_PRESS_MASK|GDK_KEY_PRESS_MASK);
    make_bubble(&notice,"slax-status-notification");
    header=box(GTK_ORIENTATION_HORIZONTAL,10);pack(header,gtk_image_new_from_icon_name("dialog-warning-symbolic",GTK_ICON_SIZE_BUTTON),FALSE);
    notice_title=label(_("Space is running low"),"notice-title");pack(header,notice_title,TRUE);pack(header,button(_("Dismiss notification"),"window-close-symbolic","dismiss"),FALSE);pack(notice.body,header,FALSE);
    notice_message=gtk_label_new("");gtk_label_set_xalign(GTK_LABEL(notice_message),0);gtk_label_set_line_wrap(GTK_LABEL(notice_message),TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(notice_message),PANGO_WRAP_WORD_CHAR);gtk_label_set_lines(GTK_LABEL(notice_message),3);
    gtk_label_set_ellipsize(GTK_LABEL(notice_message),PANGO_ELLIPSIZE_END);gtk_widget_set_size_request(notice_message,400,42);pack(notice.body,notice_message,FALSE);
    footer=box(GTK_ORIENTATION_HORIZONTAL,10);
    notice_repair=button(_("Check and repair…"),NULL,"repair");pack(footer,notice_repair,FALSE);
    notice_review=button(_("Review storage"),NULL,"review");pack(footer,notice_review,FALSE);
    notice_snooze=button(_("Remind in 15 min"),NULL,"snooze");pack(footer,notice_snooze,FALSE);pack(notice.body,footer,FALSE);
    gtk_widget_show_all(popup.body);gtk_widget_show_all(notice.body);
}

#include "slax-status-repair-ui.h"

/* Group side subtrees before the green continuation, with timestamp/ID ordering among siblings. */
static gint compare_points(gconstpointer first, gconstpointer second, gpointer data)
{
    JsonObject *a=*(JsonObject **)first,*b=*(JsonObject **)second;GHashTable *path=data;
    gboolean pa=g_hash_table_contains(path,str(a,"id")),pb=g_hash_table_contains(path,str(b,"id"));
    if (pa!=pb) return pa-pb;
    gint64 first_time=number(a,"created"),second_time=number(b,"created");
    return first_time!=second_time ? (first_time<second_time ? -1 : 1) : strcmp(str(a,"id"),str(b,"id"));
}
static void row_free(gpointer data) { HistoryRow *row=data;json_object_unref(row->point);g_free(row); }

/* Internal lifecycle guards are not user history: collapse their ancestry before assigning lanes. */
static const char *graph_parent(JsonObject *point, GHashTable *collapsed)
{
    const char *first=str(point,"parent"),*parent=first;
    while (*parent)
    {
        const char *known=g_hash_table_lookup(collapsed,parent);
        if (known) {parent=known;break;}
        JsonObject *ancestor=g_hash_table_lookup(history_index,parent);
        if (!flag(ancestor,"hidden")) break;
        parent=str(ancestor,"parent");
    }
    /* Branches can share a long chain of internal guards. Resolve each guard once. */
    while (strcmp(first,parent) && !g_hash_table_contains(collapsed,first))
    {
        g_hash_table_insert(collapsed,(gpointer)first,(gpointer)parent);
        first=str(g_hash_table_lookup(history_index,first),"parent");
    }
    return parent;
}

/* Traverse iteratively so long, valid histories cannot exhaust the process stack. */
static void append_history(GPtrArray *points, GHashTable *path, const char *parent, int depth)
{
    GHashTable *branches=g_hash_table_new_full(g_str_hash,g_str_equal,NULL,(GDestroyNotify)g_ptr_array_unref);
    g_autoptr(GHashTable) collapsed=g_hash_table_new(g_str_hash,g_str_equal);
    for (guint i=0;i<points->len;i++)
    {
        JsonObject *point=g_ptr_array_index(points,i);
        const char *ancestor=graph_parent(point,collapsed);
        GPtrArray *children=g_hash_table_lookup(branches,ancestor);
        if (!children) {children=g_ptr_array_new();g_hash_table_insert(branches,(gpointer)ancestor,children);}
        g_ptr_array_add(children,point);
    }
    GHashTableIter iter;gpointer children;
    g_hash_table_iter_init(&iter,branches);
    while (g_hash_table_iter_next(&iter,NULL,&children)) g_ptr_array_sort_with_data(children,compare_points,path);
    HistoryRow root={.depth=depth};GQueue pending=G_QUEUE_INIT;g_queue_push_head(&pending,&root);
    while (!g_queue_is_empty(&pending))
    {
        HistoryRow *current=g_queue_pop_head(&pending);
        const char *id=current==&root ? parent : str(current->point,"id");
        if (current!=&root) g_ptr_array_add(rows,current);
        GPtrArray *siblings=g_hash_table_lookup(branches,id);
        for (guint i=siblings ? siblings->len : 0;i>0;i--)
        {
            JsonObject *point=g_ptr_array_index(siblings,i-1);
            HistoryRow *row=g_new0(HistoryRow,1);row->point=json_object_ref(point);
            if (current!=&root) row->parent=current;
            row->path=g_hash_table_contains(path,str(point,"id"));
            gboolean fork=g_hash_table_contains(path,id) || siblings->len>1;
            gboolean branch=*id && !row->path && fork;
            row->depth=current->depth+branch;g_queue_push_head(&pending,row);
        }
    }
    g_hash_table_unref(branches);
}

/* Draw exact parent-column elbows. Node hover/focus belongs to each real selectable GTK row. */
static gboolean draw_history(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    (void)widget;(void)data;
    if (!rows) return FALSE;
    cairo_set_line_join(cr,CAIRO_LINE_JOIN_MITER);cairo_set_line_cap(cr,CAIRO_LINE_CAP_BUTT);
    for (guint i=0;i<rows->len;i++)
    {
        HistoryRow *row=g_ptr_array_index(rows,i),*parent=row->parent;
        if (!row->widget || !parent) continue;
        GtkAllocation a,b;gtk_widget_get_allocation(row->widget,&a);gtk_widget_get_allocation(parent->widget,&b);
        double x=18+row->depth*22,px=18+parent->depth*22,y=a.y+a.height/2.,py=b.y+b.height/2.;
        cairo_set_source_rgb(cr,row->path ? .34 : .73,row->path ? .56 : .77,row->path ? .27 : .70);
        cairo_set_line_width(cr,row->path ? 2.5 : 2);
        cairo_move_to(cr,px,py);cairo_line_to(cr,px,y);cairo_line_to(cr,x,y);cairo_stroke(cr);
    }
    for (guint i=0;i<rows->len;i++)
    {
        HistoryRow *row=g_ptr_array_index(rows,i);if (!row->widget) continue;
        gboolean current=!strcmp(str(row->point,"id"),"current");
        gboolean chosen=current ? !selected_point : !g_strcmp0(selected_point,str(row->point,"id"));
        gboolean highlighted=chosen || hover_row==row || gtk_widget_is_focus(row->widget) || (gtk_widget_get_state_flags(row->widget)&GTK_STATE_FLAG_PRELIGHT);
        GtkAllocation a;gtk_widget_get_allocation(row->widget,&a);double x=18+row->depth*22,y=a.y+a.height/2.;
        double red=.34,green=.56,blue=.27;
        if (!row->path && !highlighted) {red=.53;green=.60;blue=.49;}
        if (highlighted) {cairo_set_source_rgba(cr,red,green,blue,.22);cairo_arc(cr,x,y,10,0,2*G_PI);cairo_fill(cr);}
        cairo_arc(cr,x,y,current ? 6 : 4,0,2*G_PI);
        if (current || highlighted) cairo_set_source_rgb(cr,red,green,blue);else cairo_set_source_rgb(cr,.97,.98,.96);
        cairo_fill_preserve(cr);cairo_set_source_rgb(cr,red,green,blue);cairo_set_line_width(cr,highlighted ? 3 : 2);
        if (flag(row->point,"deleted")) {double dash[]={2,2};cairo_set_dash(cr,dash,2,0);}
        cairo_stroke(cr);cairo_set_dash(cr,NULL,0,0);
    }
    return FALSE;
}
static gboolean history_hover(GtkWidget *widget, GdkEventCrossing *event, gpointer data)
{
    (void)widget;if (event->detail==GDK_NOTIFY_INFERIOR) return FALSE;
    hover_row=event->type==GDK_ENTER_NOTIFY ? data : NULL;gtk_widget_queue_draw(history_list);return FALSE;
}
static void history_state_changed(GtkWidget *widget, GtkStateFlags previous, gpointer data)
{
    (void)widget;(void)previous;(void)data;gtk_widget_queue_draw(history_list);
}

/* ScrolledWindow finishes child allocation and adjustment ranges before revealing the row. */
static void reveal_history(GtkWidget *widget, GtkAllocation *size, gpointer data)
{
    (void)widget;(void)size;(void)data;if (!reveal_current || updating) return;
    GtkListBoxRow *row=gtk_list_box_get_selected_row(GTK_LIST_BOX(history_list));if (!row) return;
    GtkAllocation allocation;gtk_widget_get_allocation(GTK_WIDGET(row),&allocation);
    GtkAdjustment *adjustment=gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(history_scroll));
    double position=gtk_adjustment_get_value(adjustment),page=gtk_adjustment_get_page_size(adjustment);
    if (allocation.height<=1 || page<=0 || gtk_adjustment_get_upper(adjustment)<allocation.y+allocation.height) return;
    if (allocation.y<position) gtk_adjustment_set_value(adjustment,allocation.y);
    else if (allocation.y+allocation.height>position+page) gtk_adjustment_set_value(adjustment,allocation.y+allocation.height-page);
    reveal_current=FALSE;
}
static void history_selected(GtkListBox *list, GtkListBoxRow *widget, gpointer data)
{
    (void)list;(void)data;if (updating || !widget) return;
    const char *id=g_object_get_data(G_OBJECT(widget),"point-id");
    g_free(selected_point);selected_point=strcmp(id,"current") ? g_strdup(id) : NULL;
    render_inspector();gtk_widget_queue_draw(history_list);
}
static void removed_changed(GtkToggleButton *toggle, gpointer data)
{
    (void)data;removed_visible=gtk_toggle_button_get_active(toggle);render_history();render_inspector();
}

/* A brief highlight confirms the jump even when the current state is already visible. */
static gboolean jump_feedback_done(gpointer widget)
{
    gtk_style_context_remove_class(gtk_widget_get_style_context(widget),"jump-target");return G_SOURCE_REMOVE;
}

/* Refresh metadata without replacing rows, focus targets or inspector controls. */
static void update_history_rows(void)
{
    for (guint i=0;rows && i<rows->len;i++)
    {
        HistoryRow *row=g_ptr_array_index(rows,i);
        JsonObject *saved=g_hash_table_lookup(history_index,str(row->point,"id"));
        if (saved) {json_object_unref(row->point);row->point=json_object_ref(saved);}
        if (!row->size) continue;
        if (g_strcmp0(gtk_label_get_text(GTK_LABEL(row->name)),point_name(row->point)))
            gtk_label_set_text(GTK_LABEL(row->name),point_name(row->point));
        char *size=reclaimable_text(row->point);
        char *text=size ? g_strconcat(size," ·",NULL) : NULL;g_free(size);
        if (g_strcmp0(gtk_label_get_text(GTK_LABEL(row->size)),text ? text : "")) gtk_label_set_text(GTK_LABEL(row->size),text ? text : "");
        g_free(text);
    }
}

/* Rebuild changed history only, preserving its scroll position and exact selected identity. */
static void render_history(void)
{
    GtkAdjustment *adjustment=gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(history_scroll));
    double scroll=gtk_adjustment_get_value(adjustment);updating=TRUE;hover_row=NULL;
    gtk_list_box_set_placeholder(GTK_LIST_BOX(history_list),NULL);
    clear_box(history_list);if (rows) g_ptr_array_unref(rows);rows=g_ptr_array_new_with_free_func(row_free);
    gtk_widget_hide(show_removed);gtk_widget_hide(history_footer);
    gtk_button_set_label(GTK_BUTTON(history_latest),_("Go to now ↑"));
    const char *placeholder=NULL;
    if (!store()) placeholder=state ? _("Saved states are available when changes are saved on a drive.") : _("Loading storage…");
    else if (!history || g_strcmp0(history_store,selected)) placeholder=_("Loading saved states…");
    if (placeholder)
    {
        history_placeholder(placeholder);updating=FALSE;return;
    }
    JsonObject *saved=point();
    if (selected_point && (!saved || (flag(saved,"deleted") && !removed_visible))) g_clear_pointer(&selected_point,g_free);
    GPtrArray *points=g_ptr_array_new();JsonArray *catalog=array(history,"snapshots");
    for (guint i=0;i<count(catalog);i++)
    {
        JsonObject *point=json_array_get_object_element(catalog,i);
        if (!flag(point,"hidden")) g_ptr_array_add(points,point);
    }
    gboolean has_removed=FALSE;
    for (guint i=0;i<points->len;i++) if (flag(g_ptr_array_index(points,i),"deleted")) has_removed=TRUE;
    gtk_widget_set_visible(show_removed,has_removed);
    JsonObject *current=json_object_new();gtk_widget_show(history_footer);json_object_set_string_member(current,"id","current");
    json_object_set_string_member(current,"parent",str(history,"currentParent"));g_ptr_array_add(points,current);
    GHashTable *path=g_hash_table_new(g_str_hash,g_str_equal);g_hash_table_add(path,"current");
    const char *parent=str(history,"currentParent");
    while (*parent && !g_hash_table_contains(path,parent))
    {
        g_hash_table_add(path,(gpointer)parent);parent=str(g_hash_table_lookup(history_index,parent),"parent");
    }
    append_history(points,path,"",0);
    for (guint i=0;i<rows->len;i++)
    {
        HistoryRow *row=g_ptr_array_index(rows,i);const char *id=str(row->point,"id");
        /* Parents precede children, so skipped rows already point to their visible ancestor. */
        if (row->parent && !row->parent->widget) row->parent=row->parent->parent;
        /* Keep full ancestry for branch lanes; the checkbox controls deleted rows, not their records. */
        if (flag(row->point,"hidden") || (flag(row->point,"deleted") && !removed_visible)) continue;
        gboolean live=!strcmp(id,"current");
        row->widget=gtk_list_box_row_new();gtk_widget_set_size_request(row->widget,-1,36);
        GtkWidget *line=box(GTK_ORIENTATION_HORIZONTAL,8);gtk_widget_set_margin_start(line,36+row->depth*22);gtk_widget_set_margin_end(line,8);
        GtkWidget *name=label(live ? _("Current session") : point_name(row->point),live ? "strong" : NULL);row->name=name;pack(line,name,TRUE);
        const char *badge=flag(row->point,"deleted") ? _("Removed") : !strcmp(id,str(history,"currentParent")) ? _("Latest saved state") : "";
        if (live) badge=_("You are here");
        if (*badge)
        {
            GtkWidget *status=label(badge,flag(row->point,"deleted") ? "muted" : "badge");
            pack(line,status,FALSE);
        }
        if (flag(row->point,"deleted")) gtk_style_context_add_class(gtk_widget_get_style_context(name),"muted");
        if (!live)
        {
            row->size=label("","muted");gtk_label_set_xalign(GTK_LABEL(row->size),1);gtk_widget_set_size_request(row->size,76,-1);pack(line,row->size,FALSE);
        }
        if (!live) {char *date=date_text(number(row->point,"created"));GtkWidget *time=label(date,"muted");gtk_widget_set_size_request(time,100,-1);pack(line,time,FALSE);g_free(date);}
        gtk_container_add(GTK_CONTAINER(row->widget),line);gtk_container_add(GTK_CONTAINER(history_list),row->widget);
        g_object_set_data_full(G_OBJECT(row->widget),"point-id",g_strdup(id),g_free);
        g_signal_connect(row->widget,"enter-notify-event",G_CALLBACK(history_hover),row);g_signal_connect(row->widget,"leave-notify-event",G_CALLBACK(history_hover),row);
        g_signal_connect(row->widget,"state-flags-changed",G_CALLBACK(history_state_changed),NULL);
        gtk_widget_add_events(row->widget,GDK_ENTER_NOTIFY_MASK|GDK_LEAVE_NOTIFY_MASK);
        if (live ? !selected_point : !g_strcmp0(selected_point,id)) gtk_list_box_select_row(GTK_LIST_BOX(history_list),GTK_LIST_BOX_ROW(row->widget));
    }
    g_hash_table_unref(path);g_ptr_array_unref(points);json_object_unref(current);
    gtk_widget_show_all(history_list);gtk_adjustment_set_value(adjustment,scroll);updating=FALSE;
    update_history_rows();
    gtk_widget_queue_resize(history_scroll);
}

/* Build controls once so reports never replace a switch, focus target or text widget. */
static void make_inspector(void)
{
    inspector_eyebrow=label("","eyebrow");pack(inspector,inspector_eyebrow,FALSE);
    inspector_title=paragraph("");gtk_label_set_max_width_chars(GTK_LABEL(inspector_title),22);
    gtk_style_context_add_class(gtk_widget_get_style_context(inspector_title),"title");pack(inspector,inspector_title,FALSE);
    inspector_saved=box(GTK_ORIENTATION_VERTICAL,12);pack(inspector,inspector_saved,FALSE);
    inspector_date=label("","muted");pack(inspector_saved,inspector_date,FALSE);
    inspector_origin=paragraph("");pack(inspector_saved,inspector_origin,FALSE);
    inspector_removed=paragraph(_("This saved state can no longer be used to start Slax or browse saved files. It stays in the tree to show where later saved states came from."));pack(inspector_saved,inspector_removed,FALSE);
    inspector_actions=box(GTK_ORIENTATION_VERTICAL,12);pack(inspector_saved,inspector_actions,FALSE);
    inspector_use=primary_button(_("Restore"),"use-point");pack(inspector_actions,inspector_use,FALSE);
    inspector_rename=button(_("Rename"),NULL,"rename-point");pack(inspector_actions,inspector_rename,FALSE);
    inspector_delete=button(_("Delete"),NULL,"delete-point");pack(inspector_actions,inspector_delete,FALSE);
    inspector_open=button(_("Open files"),NULL,"open-files");pack(inspector_actions,inspector_open,FALSE);
    inspector_current=box(GTK_ORIENTATION_VERTICAL,24);pack(inspector,inspector_current,FALSE);
    GtkWidget *named=box(GTK_ORIENTATION_VERTICAL,8);pack(inspector_current,named,FALSE);
    inspector_create=primary_button(_("Save a named state…"),"create-point");pack(named,inspector_create,FALSE);
    GtkWidget *help=paragraph(_("Return to this state later, even after making more changes."));
    gtk_style_context_add_class(gtk_widget_get_style_context(help),"muted");pack(named,help,FALSE);
    /* Session policy stays separate from whichever saved state is selected above. */
    inspector_start=paragraph(_("Started from a removed saved state."));pack(inspector_current,inspector_start,FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(inspector_start),"muted");
    GtkWidget *session=box(GTK_ORIENTATION_VERTICAL,12);inspector_session=session;
    gtk_style_context_add_class(gtk_widget_get_style_context(session),"session-policy");
    pack(session,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),FALSE);
    pack(session,label(_("Current session"),"title"),FALSE);
    pack(session,save_control(&inspector_save,&inspector_help),FALSE);
    gtk_label_set_max_width_chars(GTK_LABEL(inspector_help),26);
    g_signal_connect(inspector_save,"state-set",G_CALLBACK(save_changed),NULL);
}

/* Refresh only changed properties; busy actions must not fade the inspector's text. */
static void render_inspector(void)
{
    JsonObject *item=store(),*saved=point();if (!item) return;
    gboolean deleting=changing("point.delete");
    gboolean renaming=changing("point.rename");
    gboolean metadata_update=changing("run.save");
    gboolean busy=(mutating && !metadata_update) || restart_request;
    gboolean writable=flag(item,"writable") && !busy;
    gboolean initial=flag(saved,"initial"),removed=flag(saved,"deleted");
    gboolean files_open=flag(saved,"filesOpen") || g_hash_table_contains(file_browsers,str(saved,"id"));
    const char *eyebrow=_("You are here");
    if (saved) eyebrow=removed ? _("Removed") : _("Saved state");
    gtk_widget_set_visible(inspector_eyebrow,saved!=NULL);
    g_autofree char *badge=g_utf8_strup(eyebrow,-1);
    set_label(inspector_eyebrow,badge);set_label(inspector_title,saved ? point_name(saved) : _("Current changes"));
    gtk_widget_set_visible(inspector_saved,saved!=NULL);gtk_widget_set_visible(inspector_current,saved==NULL);
    gtk_widget_set_visible(inspector_start,history_index && flag(g_hash_table_lookup(history_index,str(history,"currentParent")),"deleted"));
    char *date=date_text(number(saved,"created"));set_label(inspector_date,date);g_free(date);
    const char *origin=_("Kept until you delete it");
    if (initial) origin=_("Start with Slax’s original apps, settings and files. Other saved states stay available.");
    else if (flag(saved,"automatic")) origin=_("Saved automatically");
    set_label(inspector_origin,origin);
    GtkStyleContext *origin_style=gtk_widget_get_style_context(inspector_origin);
    if (initial) gtk_style_context_remove_class(origin_style,"muted");else gtk_style_context_add_class(origin_style,"muted");
    gtk_widget_set_visible(inspector_removed,removed);gtk_widget_set_visible(inspector_actions,!removed);
    gtk_widget_set_sensitive(inspector_use,writable && flag(run(),"canSetSave"));gtk_widget_set_sensitive(inspector_open,!busy && !files_open);
    gtk_widget_set_visible(inspector_rename,!initial);gtk_widget_set_sensitive(inspector_rename,writable);
    gtk_widget_set_visible(inspector_delete,!initial);gtk_widget_set_sensitive(inspector_delete,writable && !flag(saved,"protected") && !files_open);
    /* Keep the edited state selected until its refreshed result is visible. */
    gtk_widget_set_sensitive(history_list,!deleting && !renaming);
    gtk_widget_set_sensitive(history_latest,!deleting && !renaming);gtk_widget_set_sensitive(show_removed,!deleting && !renaming);
    button_activity(inspector_delete,deleting ? _("Deleting…") : _("Delete"),deleting);
    button_activity(inspector_rename,renaming ? _("Renaming…") : _("Rename"),renaming);
    update_save(inspector_save,inspector_help);gtk_widget_set_sensitive(inspector_create,writable);
}

/* Keep content styling steady without changing native window or keyboard focus. */
static gboolean manager_state(GtkWidget *widget, GdkEventWindowState *event, gpointer data)
{
    (void)event;(void)data;gtk_widget_unset_state_flags(widget,GTK_STATE_FLAG_BACKDROP);return FALSE;
}

/* Observe keys before GTK changes focus styling; never consume or redirect input. */
static gint manager_key_mode(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
    (void)data;gboolean to_manager=widget && gtk_widget_get_toplevel(widget)==manager;
    gboolean passive=event->type==GDK_KEY_RELEASE || event->is_modifier || (event->state&GDK_MOD1_MASK);
    keep_focus_hidden=to_manager && passive && !gtk_window_get_focus_visible(GTK_WINDOW(manager));return FALSE;
}

/* Modifier-only app switching preserves mouse styling; actual navigation still reveals focus. */
static void manager_focus_visible(GtkWindow *window, GParamSpec *property, gpointer data)
{
    (void)property;(void)data;
    if (keep_focus_hidden && gtk_window_get_focus_visible(window))
    {keep_focus_hidden=FALSE;gtk_window_set_focus_visible(window,FALSE);}
    gtk_widget_queue_draw(GTK_WIDGET(window));
}

/* Paint keyboard focus from GTK's remembered target, including while another window is active. */
static gboolean manager_focus_outline(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    (void)data;if (!gtk_widget_is_focus(widget) || !gtk_window_get_focus_visible(GTK_WINDOW(manager))) return FALSE;
    GtkStyleContext *style=gtk_widget_get_style_context(widget);gtk_style_context_save(style);gtk_style_context_add_class(style,"focus-outline");
    gtk_render_focus(style,cr,0,0,gtk_widget_get_allocated_width(widget),gtk_widget_get_allocated_height(widget));gtk_style_context_restore(style);return FALSE;
}

/* Include dynamically created rows without changing any control's real focus state. */
static gboolean manager_focus_control(GSignalInvocationHint *hint, guint count, const GValue *values, gpointer data)
{
    (void)hint;(void)count;(void)data;GtkWidget *widget=g_value_get_object(values);
    if (gtk_widget_get_toplevel(widget)!=manager || !gtk_widget_get_can_focus(widget)) return TRUE;
    gtk_style_context_add_class(gtk_widget_get_style_context(widget),"focus-control");g_signal_connect_after(widget,"draw",G_CALLBACK(manager_focus_outline),NULL);return TRUE;
}

/* Stack locations only when their full contents no longer fit side by side. */
static void layout_locations(int width)
{
    int required=2*gtk_container_get_border_width(GTK_CONTAINER(context_box))+gtk_box_get_spacing(GTK_BOX(context_box));
    GList *children=gtk_container_get_children(GTK_CONTAINER(context_box));
    for (GList *item=children;item;item=item->next)
    {
        int natural;gtk_widget_get_preferred_width(item->data,NULL,&natural);required+=natural;
    }
    g_list_free(children);
    gtk_orientable_set_orientation(GTK_ORIENTABLE(context_box),width<required ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
}

/* Choose the layout before GTK allocates children; changing orientation during allocation is too late. */
static gboolean manager_configure(GtkWidget *widget, GdkEventConfigure *event, gpointer data)
{
    (void)widget;(void)data;gboolean narrow=event->width<900,vertical=event->width<650;
    layout_locations(event->width);
    if (narrow!=compact)
    {
        compact=narrow;
        gtk_orientable_set_orientation(GTK_ORIENTABLE(intro_columns),compact ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_box_set_spacing(GTK_BOX(intro_columns),compact ? 18 : 32);
        gtk_widget_set_size_request(intro_example,compact ? -1 : 420,-1);
        GtkStyleContext *style=gtk_widget_get_style_context(intro_example);
        if (compact) gtk_style_context_add_class(style,"stacked");else gtk_style_context_remove_class(style,"stacked");
    }
    if (vertical!=stacked)
    {
        stacked=vertical;gtk_orientable_set_orientation(GTK_ORIENTABLE(history_layout),stacked ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
        gtk_size_group_set_mode(inspector_width,stacked ? GTK_SIZE_GROUP_NONE : GTK_SIZE_GROUP_HORIZONTAL);
        GtkStyleContext *style=gtk_widget_get_style_context(inspector_panel);
        if (stacked) gtk_style_context_add_class(style,"stacked");else gtk_style_context_remove_class(style,"stacked");
        gtk_box_set_spacing(GTK_BOX(history_layout),stacked ? 8 : 18);
        gtk_widget_set_size_request(inspector_scroll,stacked ? -1 : 264,stacked ? 220 : -1);
    }
    return FALSE;
}
static gboolean manager_close(GtkWidget *widget, GdkEvent *event, gpointer data)
{
    (void)event;(void)data;gtk_widget_hide(widget);return TRUE;
}
/* Escape closes the focused tool window without affecting the other window or the tray. */
static gboolean window_key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
    (void)data;if (event->keyval!=GDK_KEY_Escape) return FALSE;gtk_widget_hide(widget);return TRUE;
}

#include "slax-status-ram.h"

/* Ordinary GTK windows get the system's decoration; only the tray surfaces paint their own outline. */
static void make_manager(void)
{
    manager=gtk_window_new(GTK_WINDOW_TOPLEVEL);gtk_window_set_title(GTK_WINDOW(manager),_("Saved states"));
    gtk_widget_set_name(manager,"slax-status-manager");
    g_signal_connect_after(manager,"window-state-event",G_CALLBACK(manager_state),NULL);
    g_signal_connect(manager,"notify::focus-visible",G_CALLBACK(manager_focus_visible),NULL);
    gtk_key_snooper_install(manager_key_mode,NULL);
    g_signal_add_emission_hook(g_signal_lookup("realize",GTK_TYPE_WIDGET),0,manager_focus_control,NULL,NULL);
    gtk_window_set_wmclass(GTK_WINDOW(manager),"slax-status","slax-status");gtk_window_set_icon_name(GTK_WINDOW(manager),"slax-status");
    gtk_window_set_default_size(GTK_WINDOW(manager),910,640);gtk_window_set_position(GTK_WINDOW(manager),GTK_WIN_POS_CENTER);
    gtk_widget_set_size_request(manager,540,440);
    g_signal_connect(manager,"delete-event",G_CALLBACK(manager_close),NULL);g_signal_connect(manager,"key-press-event",G_CALLBACK(window_key),NULL);
    manager_body=box(GTK_ORIENTATION_VERTICAL,0);gtk_container_add(GTK_CONTAINER(manager),manager_body);
    context_box=box(GTK_ORIENTATION_HORIZONTAL,12);gtk_container_set_border_width(GTK_CONTAINER(context_box),16);
    pack(context_box,location_row(_("Running from"),&manager_source),TRUE);pack(context_box,location_row(_("Changes on"),&manager_storage),TRUE);pack(manager_body,context_box,FALSE);
    context_separator=gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);pack(manager_body,context_separator,FALSE);
    manager_content=gtk_stack_new();gtk_stack_set_homogeneous(GTK_STACK(manager_content),FALSE);pack(manager_body,manager_content,TRUE);
    gtk_stack_add_named(GTK_STACK(manager_content),make_ram_intro(),"intro");
    main_layout=box(GTK_ORIENTATION_VERTICAL,12);gtk_stack_add_named(GTK_STACK(manager_content),main_layout,"stores");
    gtk_style_context_add_class(gtk_widget_get_style_context(main_layout),"storage-detail");
    history_layout=box(GTK_ORIENTATION_HORIZONTAL,18);pack(main_layout,history_layout,TRUE);
    history_box=box(GTK_ORIENTATION_VERTICAL,10);pack(history_layout,history_box,TRUE);
    pack(history_box,label(_("Saved states"),"heading"),FALSE);
    history_scroll=gtk_scrolled_window_new(NULL,NULL);gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(history_scroll),GTK_POLICY_AUTOMATIC,GTK_POLICY_AUTOMATIC);pack(history_box,history_scroll,TRUE);
    g_signal_connect_after(history_scroll,"size-allocate",G_CALLBACK(reveal_history),NULL);
    history_list=gtk_list_box_new();gtk_list_box_set_selection_mode(GTK_LIST_BOX(history_list),GTK_SELECTION_SINGLE);
    gtk_style_context_add_class(gtk_widget_get_style_context(history_list),"history-list");gtk_container_add(GTK_CONTAINER(history_scroll),history_list);
    g_signal_connect(history_list,"row-selected",G_CALLBACK(history_selected),NULL);g_signal_connect_after(history_list,"draw",G_CALLBACK(draw_history),NULL);
    history_footer=box(GTK_ORIENTATION_HORIZONTAL,12);
    show_removed=gtk_check_button_new_with_label(_("Show removed states"));gtk_widget_set_halign(show_removed,GTK_ALIGN_START);gtk_widget_set_valign(show_removed,GTK_ALIGN_CENTER);
    gtk_widget_set_valign(gtk_bin_get_child(GTK_BIN(show_removed)),GTK_ALIGN_CENTER);
    g_signal_connect(show_removed,"toggled",G_CALLBACK(removed_changed),NULL);
    history_latest=link_button(_("Go to now ↑"),"current");gtk_style_context_add_class(gtk_widget_get_style_context(history_latest),"history-jump");
    pack(history_footer,show_removed,FALSE);gtk_box_pack_end(GTK_BOX(history_footer),history_latest,FALSE,FALSE,0);
    inspector=box(GTK_ORIENTATION_VERTICAL,12);gtk_style_context_add_class(gtk_widget_get_style_context(inspector),"inspector");
    make_inspector();
    inspector_scroll=gtk_scrolled_window_new(NULL,NULL);gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(inspector_scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    inspector_panel=box(GTK_ORIENTATION_VERTICAL,0);
    gtk_style_context_add_class(gtk_widget_get_style_context(inspector_panel),"inspector-panel");
    gtk_widget_set_size_request(inspector_scroll,264,-1);gtk_container_add(GTK_CONTAINER(inspector_scroll),inspector);pack(inspector_panel,inspector_scroll,TRUE);
    pack(inspector_panel,inspector_session,FALSE);pack(history_layout,inspector_panel,FALSE);
    manager_footer=box(GTK_ORIENTATION_VERTICAL,0);pack(manager_footer,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),FALSE);
    GtkWidget *footer=box(GTK_ORIENTATION_HORIZONTAL,18);gtk_style_context_add_class(gtk_widget_get_style_context(footer),"storage-footer");
    pack(footer,history_footer,TRUE);
    /* Capacity and operation feedback share one fixed footer slot, without moving the history. */
    manager_feedback=gtk_stack_new();manager_space=label("","muted");manager_status=label("","muted");
    gtk_stack_add_named(GTK_STACK(manager_feedback),manager_space,"capacity");gtk_stack_add_named(GTK_STACK(manager_feedback),manager_status,"status");
    gtk_label_set_xalign(GTK_LABEL(manager_space),1);gtk_label_set_xalign(GTK_LABEL(manager_status),1);
    /* Share the inspector column width so the footer link ends at the tree's right edge. */
    inspector_width=gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
    gtk_size_group_add_widget(inspector_width,inspector_panel);gtk_size_group_add_widget(inspector_width,manager_feedback);
    gtk_widget_set_halign(manager_feedback,GTK_ALIGN_END);gtk_box_pack_end(GTK_BOX(footer),manager_feedback,FALSE,FALSE,0);
    pack(manager_footer,footer,FALSE);pack(manager_body,manager_footer,FALSE);
    g_signal_connect(manager,"configure-event",G_CALLBACK(manager_configure),NULL);
    gtk_widget_show_all(manager_body);
}

/* A manual manager request may focus its normal window; passive alerts never call this. */
static void show_manager(void)
{
    hide_popup();gtk_widget_hide(notice.window);
    /* Set the visible page and footer before GTK measures the first mapped window. */
    if (manager_dirty) {render_history();manager_dirty=FALSE;}
    render_inspector();update_ui();
    /* Focusing the first list row on map would implicitly choose a destination. */
    if (!store() && !setup_selected()) gtk_widget_grab_focus(gtk_stack_get_child_by_name(GTK_STACK(manager_content),"intro"));
    gtk_widget_show(manager);gtk_window_present(GTK_WINDOW(manager));refresh();
}

/* Hysteresis avoids warning flicker while allocations cross the low-space boundary. */
static const char *warning_kind(void)
{
    if (connection_error) return "service";
    if (object(state,"recovery")) return "unclean";
    if (*str(run(),"error")) return "error";
    JsonObject *active=find(array(state,"stores"),"id",str(run(),"storeId"));
    if (active && !flag(active,"writable")) return "readonly";
    gint64 available=number(run(),"freeBytes")+number(run(),"reusableBytes");
    gboolean already_low=last_warning && (!strcmp(last_warning,"ram") || !strcmp(last_warning,"disk"));
    if (state && available<(already_low ? 650 : 500)*G_GINT64_CONSTANT(1000000))
        return !strcmp(str(run(),"kind"),"ram") ? "ram" : "disk";
    return "";
}

/* Update live counters in place; catalogue rows are rebuilt only when their data or selection changes. */
static void update_ui(void)
{
    if (!manager || !popup.window) return;
    JsonObject *active=find(array(state,"stores"),"id",str(run(),"storeId"));
    update_encryption(active);
    const char *mode=state ? _("Temporary run") : _("Slax Status");
    if (active) mode=flag(run(),"save") ? _("Saving changes") : _("Changes will be discarded");
    set_label(popup_storage.heading,!strcmp(str(run(),"kind"),"ram") ? _("Changes in") : _("Changes on"));
    const char *source_text=service_label(str(run(),"source"));
    set_label(popup_title,_("Slax Status"));set_location(&popup_source,source_text,str(run(),"sourceIcon"));set_location(&popup_storage,str(run(),"storage"),str(run(),"storageIcon"));
    set_location(&manager_source,source_text,str(run(),"sourceIcon"));set_location(&manager_storage,str(run(),"storage"),str(run(),"storageIcon"));
    JsonObject *recovery=object(state,"recovery");
    const char *issue=str(recovery,"issue"),*recovery_title=_("The previous run ended unexpectedly"),*recovery_detail=_("Saved changes were not closed properly");
    if (!strcmp(issue,"mount")) {recovery_title=_("A drive could not be mounted");recovery_detail=_("Slax could not mount the filesystem");}
    else if (!strcmp(issue,"dirty")) {recovery_title=_("A filesystem needs checking");recovery_detail=_("The filesystem reports pending recovery or errors");}
    set_label(popup_recovery_message,recovery_detail);
    gtk_widget_set_visible(popup_recovery,recovery!=NULL);
    char *repair_caption=g_strdup_printf("%s %s…",flag(recovery,"canRepair") ? _("Check and repair") : _("How to check"),str(recovery,"device"));
    gtk_button_set_label(GTK_BUTTON(popup_repair),repair_caption);g_free(repair_caption);
    gtk_button_set_label(GTK_BUTTON(notice_repair),flag(recovery,"canRepair") ? _("Check and repair…") : _("How to check…"));
    gtk_widget_set_sensitive(popup_repair,recovery && !mutating && !restart_request);
    gtk_widget_set_sensitive(notice_repair,recovery && !mutating && !restart_request);
    gint64 available=number(run(),"freeBytes")+number(run(),"reusableBytes");
    char *size=size_text(available);
    set_label(popup_space,state ? size : _("Loading…"));
    double total=number(run(),"totalBytes");gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(popup_meter),total>0 ? CLAMP(1-available/total,0,1) : 0);
    update_save(popup_save,popup_help);
    render_inspector();
    JsonObject *item=store();
    gtk_widget_set_visible(context_box,item!=NULL);gtk_widget_set_visible(context_separator,item!=NULL);
    if (item) layout_locations(gtk_widget_get_allocated_width(manager));
    gtk_widget_set_visible(manager_footer,item!=NULL);
    if (!item) render_setup_drives();
    gtk_stack_set_visible_child_name(GTK_STACK(manager_content),item ? "stores" : "intro");
    if (item)
    {
        char *free=size_text(number(item,"freeBytes")+number(item,"reusableBytes"));
        char *text=g_strdup_printf(_("%s available"),free);set_label(manager_space,text);g_free(free);g_free(text);
    }
    else set_label(manager_space,"");
    const char *warning=warning_kind();
    GtkStyleContext *meter_style=gtk_widget_get_style_context(popup_meter);
    gtk_style_context_remove_class(meter_style,"capacity-warning");gtk_style_context_remove_class(meter_style,"capacity-temporary");
    if (*warning) gtk_style_context_add_class(meter_style,"capacity-warning");
    else if (!flag(run(),"save")) gtk_style_context_add_class(meter_style,"capacity-temporary");
    const char *status=mutating ? _("Working…") : connection_error ? _("Storage service unavailable") : !strcmp(warning,"readonly") ? _("Storage is read-only") : *warning ? _("Storage needs attention") : snooze_until>g_get_monotonic_time() ? _("Alerts snoozed · 15 min") : "";
    if (changing("storage.repair")) status=_("Checking filesystem…");
    const char *operation="";
    if (mutating && !changing("point.delete")) operation=changing("storage.repair") ? _("Checking filesystem…") : _("Working…");
    if (restart_request) operation=mutating ? _("Preparing restart…") : _("Restarting…");
    const char *feedback=connection_error;
    if (!feedback) feedback=*operation ? operation : history_error;
    set_label(popup_status,status);set_label(manager_status,feedback);
    gtk_stack_set_visible_child(GTK_STACK(manager_feedback),feedback ? manager_status : manager_space);
    /* Prepare hidden popups too, so mapping never exposes their previous size. */
    position_bubble(&popup);
    char *tooltip=g_strdup_printf(_("Slax Status · %s · %s available"),mode,size);
    if (tray) {gtk_widget_set_tooltip_text(tray,tooltip);gtk_widget_set_has_tooltip(tray,!gtk_widget_get_visible(popup.window));}
    g_free(tooltip);g_free(size);if (tray_icon) gtk_widget_queue_draw(tray_icon);
    if (!item && manager_dirty) {render_history();render_inspector();manager_dirty=FALSE;}
    gboolean anchored=tray && gtk_plug_get_embedded(GTK_PLUG(tray));
    if (anchored && *warning && g_strcmp0(warning,last_warning) && snooze_until<=g_get_monotonic_time() && !gtk_widget_get_visible(popup.window))
    {
        char *free=size_text(available),*text=NULL;const char *title=_("Space is running low");
        if (!strcmp(warning,"unclean"))
        {
            title=recovery_title;
            const char *label=str(recovery,"label");
            g_autofree char *detail=service_error(str(recovery,"error"));
            text=g_strdup_printf(_("%s (%s%s%s). Changes are in RAM. %s"),recovery_detail,str(recovery,"device"),*label ? " · " : "",label,*detail ? detail : _("Check and repair the filesystem before restarting."));
        }
        else if (!strcmp(warning,"ram")) {title=_("Available memory is low");text=g_strdup_printf(_("About %s of RAM is available. Save important files to a drive and close unused applications."),free);}
        else if (!strcmp(warning,"readonly")) {title=_("Changes cannot be saved");text=g_strdup(_("The changes drive became read-only. Save important files to another writable drive and check the storage device."));}
        else if (!strcmp(warning,"service")) {title=_("Storage status is unavailable");text=g_strdup(_("The storage service could not be reached. Open Slax Status to review the error."));}
        else if (!strcmp(warning,"error")) {title=_("Storage needs attention");text=service_error(str(run(),"error"));}
        else text=g_strdup_printf(_("About %s is available for changes. Free drive space or remove unneeded saved states."),free);
        /* Pango limits lines per paragraph, so flatten separators in the preview, retaining the full tooltip. */
        GString *preview=g_string_new(NULL);
        for (const char *cursor=text;*cursor;cursor=g_utf8_next_char(cursor))
        {
            gunichar character=g_utf8_get_char(cursor);g_string_append_unichar(preview,g_unichar_isspace(character) ? ' ' : character);
        }
        set_label(notice_title,title);gtk_label_set_text(GTK_LABEL(notice_message),preview->str);g_object_set_data_full(G_OBJECT(notice_message),"full-text",g_strdup(text),g_free);
        gtk_widget_set_visible(notice_repair,!strcmp(warning,"unclean"));
        gtk_widget_set_visible(notice_review,strcmp(warning,"unclean")!=0);gtk_widget_set_visible(notice_snooze,strcmp(warning,"unclean")!=0);
        g_string_free(preview,TRUE);g_free(text);g_free(free);
        gtk_widget_show(notice.window);position_bubble(&notice);
    }
    if (!*warning) gtk_widget_hide(notice.window);
    if (snooze_until<=g_get_monotonic_time() && (anchored || !*warning)) {g_free(last_warning);last_warning=g_strdup(warning);}
}

/* Use the normal window-manager frame; destructive confirmations keep Cancel on the right as default. */
static gboolean confirm(const char *title, const char *question, const char *text, const char *accept)
{
    hide_popup();GtkWidget *dialog=gtk_message_dialog_new(gtk_widget_get_visible(manager) ? GTK_WINDOW(manager) : NULL,
        GTK_DIALOG_DESTROY_WITH_PARENT,GTK_MESSAGE_QUESTION,GTK_BUTTONS_NONE,"%s",question);
    gtk_window_set_titlebar(GTK_WINDOW(dialog),NULL);gtk_window_set_title(GTK_WINDOW(dialog),title);
    if (!gtk_widget_get_visible(manager)) gtk_window_set_position(GTK_WINDOW(dialog),GTK_WIN_POS_CENTER);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog),"%s",text);
    GtkWidget *area=gtk_widget_get_parent(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dialog)));
    gtk_widget_set_margin_start(area,0);gtk_widget_set_margin_end(area,0);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog),accept,GTK_RESPONSE_ACCEPT,_("Cancel"),GTK_RESPONSE_CANCEL,NULL);gtk_dialog_set_default_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);
    gboolean accepted=gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_ACCEPT;gtk_widget_destroy(dialog);return accepted;
}

/* Explain the staged choice without writing policy while the confirmation is open. */
static void restore_save_changed(GtkSwitch *toggle, GParamSpec *property, gpointer data)
{
    (void)property;gboolean save=gtk_switch_get_active(toggle);
    set_label(data,save
        ? _("Save this run’s changes as another saved state before restarting. You can restore them later.")
        : _("Discard this run’s changes when restarting. Previously saved states will remain available."));
}

/* Restore requires a restart; Cancel leaves both startup selection and save policy untouched. */
static gboolean restore_dialog(const char *name, gboolean initial, gboolean *save)
{
    hide_popup();char *question=initial ? g_strdup(_("Start fresh?")) : g_strdup_printf(_("Restore “%s”?"),name);
    GtkWidget *dialog=gtk_message_dialog_new(GTK_WINDOW(manager),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,GTK_MESSAGE_QUESTION,GTK_BUTTONS_NONE,"%s",question);g_free(question);
    gtk_window_set_titlebar(GTK_WINDOW(dialog),NULL);gtk_window_set_title(GTK_WINDOW(dialog),initial ? _("Start fresh") : _("Restore saved state"));
    const char *effect=initial ? _("Slax will restart with its original programs, settings and files. Existing saved states will stay available.")
        : _("Slax will restart with the installed programs, settings and files from this saved state.");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog),_("%s\n\nSave your documents first. Saved states do not remember open windows or unsaved work."),effect);
    GtkWidget *area=gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dialog)),*parent=gtk_widget_get_parent(area);
    gtk_widget_set_margin_start(parent,0);gtk_widget_set_margin_end(parent,0);gtk_box_set_spacing(GTK_BOX(area),12);
    pack(area,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),FALSE);
    GtkWidget *toggle,*help;
    pack(area,save_control(&toggle,&help),FALSE);
    gtk_label_set_max_width_chars(GTK_LABEL(help),58);
    gtk_style_context_remove_class(gtk_widget_get_style_context(help),"muted");
    gtk_switch_set_active(GTK_SWITCH(toggle),*save);
    g_signal_connect(toggle,"notify::active",G_CALLBACK(restore_save_changed),help);restore_save_changed(GTK_SWITCH(toggle),NULL,help);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog),initial ? _("Start fresh and restart") : _("Restore and restart"),GTK_RESPONSE_ACCEPT,_("Cancel"),GTK_RESPONSE_CANCEL,NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);gtk_widget_show_all(area);
    gboolean accepted=gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_ACCEPT;
    if (accepted) *save=gtk_switch_get_active(GTK_SWITCH(toggle));
    gtk_widget_destroy(dialog);return accepted;
}

/* A refused restart must not silently turn an immediate restore into a scheduled one. */
static void restart_failed(const char *detail)
{
    if (restart_request && *str(restart_request,"pointId"))
    {
        g_free(restart_error);restart_error=g_strdup(detail);
        JsonObject *request=command("restart.cancel",FALSE);json_object_set_string_member(request,"requestId",str(restart_request,"requestId"));send_request(request,TRUE);
    }
    else
    {
        gboolean repaired=!strcmp(str(restart_request,"op"),"storage.repair");
        g_clear_pointer(&restart_request,json_object_unref);update_ui();
        if (repaired) {repair_restart_choice(detail);return;}
        char *text=g_strdup_printf(_("%s\n\nThis run is still in RAM and will not be transferred. Any completed drive setup will take effect at the next start."),detail);
        message(_("Cannot restart Slax"),text);g_free(text);
    }
}

/* Report a refused normal reboot without blocking GTK or bypassing logind authorization. */
static void restart_done(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)data;GError *error=NULL;char *details=NULL;
    gboolean completed=g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source),result,NULL,&details,&error);
    gboolean successful=completed && g_subprocess_get_successful(G_SUBPROCESS(source));
    g_clear_object(&restart_process);update_ui();
    if (!completed) restart_failed(error->message);
    else if (!successful) restart_failed(details && *details ? details : _("Save your open documents and try Restart from the desktop menu."));
    g_clear_error(&error);g_free(details);
}

/* Use the logged-in user's ordinary reboot authorization for every confirmed restart. */
static void start_restart(void)
{
    GError *error=NULL;
    restart_process=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_PIPE,&error,"systemctl","reboot",NULL);
    if (restart_process) g_subprocess_communicate_utf8_async(restart_process,NULL,NULL,restart_done,NULL);
    else {restart_failed(error->message);g_clear_error(&error);}
}

/* Reflect DynFileFS's UTF-8 name rules before making an expensive freeze/create request. */
static const char *name_error(const char *name, const char *renamed)
{
    if (!*name) return _("Enter a name for this saved state.");
    if (strlen(name)>250) return _("Use a shorter name (at most 250 UTF-8 bytes).");
    if (g_str_has_prefix(name,"auto-") || g_str_has_prefix(name,"live-start-") || g_str_has_prefix(name,"live-end-")) return _("This prefix is reserved for Slax’s automatically saved states.");
    if (name[strlen(name)-1]==' ' || name[strlen(name)-1]=='.') return _("Do not end the name with a dot or space.");
    for (const char *cursor=name;*cursor;cursor=g_utf8_next_char(cursor))
    {
        gunichar character=g_utf8_get_char(cursor);
        if (g_unichar_iscntrl(character) || (character<128 && strchr("<>:\"/\\|?*",character))) return _("Do not use control characters, path separators or < > : \" | ? *.");
    }
    JsonArray *points=array(history,"snapshots");
    for (guint i=0;i<count(points);i++) {JsonObject *item=json_array_get_object_element(points,i);if (!flag(item,"deleted") && g_strcmp0(str(item,"id"),renamed) && !strcmp(str(item,"name"),name)) return _("A saved state with this name already exists.");}
    return NULL;
}

/* Capture stable identities before a modal dialog while background reports keep refreshing. */
static void name_dialog(gboolean rename)
{
    hide_popup();g_autofree char *target=g_strdup(selected);
    g_autofree char *id=rename ? g_strdup(selected_point) : NULL,*original=rename ? g_strdup(point_name(point())) : NULL;
    const char *title=rename ? _("Rename saved state") : _("Save a named state");
    GtkWidget *dialog=gtk_dialog_new_with_buttons(title,GTK_WINDOW(manager),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,
        title,GTK_RESPONSE_ACCEPT,_("Cancel"),GTK_RESPONSE_CANCEL,NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog),480,-1);gtk_dialog_set_default_response(GTK_DIALOG(dialog),GTK_RESPONSE_ACCEPT);
    GtkWidget *content=gtk_dialog_get_content_area(GTK_DIALOG(dialog));gtk_container_set_border_width(GTK_CONTAINER(content),18);gtk_box_set_spacing(GTK_BOX(content),12);
    const char *note=_("Save your installed programs, settings and saved files so you can restore them later. Open windows and unsaved work are not included.");
    if (flag(store(),"active") && !flag(run(),"save")) note=_("Save your installed programs, settings and saved files. Open windows and unsaved work are not included. This named state will be kept even though Keep changes after restart is off.");
    if (rename) note=_("Give this saved state a name you will recognize.");
    if (rename && flag(point(),"automatic")) note=_("Give this automatically saved state a name to keep it until you choose to delete it.");
    pack(content,paragraph(note),FALSE);pack(content,label(_("Name"),NULL),FALSE);
    GtkWidget *entry=gtk_entry_new();gtk_entry_set_activates_default(GTK_ENTRY(entry),TRUE);gtk_entry_set_placeholder_text(GTK_ENTRY(entry),_("e.g. Before upgrade"));pack(content,entry,FALSE);
    if (rename) {gtk_entry_set_text(GTK_ENTRY(entry),original);gtk_editable_select_region(GTK_EDITABLE(entry),0,-1);}
    GtkWidget *error=label("","error");pack(content,error,FALSE);gtk_widget_show_all(content);gtk_widget_grab_focus(entry);
    while (gtk_dialog_run(GTK_DIALOG(dialog))==GTK_RESPONSE_ACCEPT)
    {
        const char *name=gtk_entry_get_text(GTK_ENTRY(entry));
        if (rename && !strcmp(name,original)) break;
        const char *invalid=name_error(name,id);
        if (invalid) {set_label(error,invalid);continue;}
        JsonObject *request=command(rename ? "point.rename" : "point.create",FALSE);json_object_set_string_member(request,"name",name);json_object_set_string_member(request,"storeId",target);
        if (rename) json_object_set_string_member(request,"pointId",id);
        gtk_widget_destroy(dialog);send_request(request,TRUE);return;
    }
    gtk_widget_destroy(dialog);
}

/* Focus only a user-requested bubble; normal window input leaves global shortcuts available. */
static void show_popup(void)
{
    gtk_widget_hide(notice.window);update_ui();gtk_widget_show(popup.window);
    gtk_widget_set_has_tooltip(tray,FALSE);
    gtk_window_present(GTK_WINDOW(popup.window));gtk_widget_child_focus(popup.body,GTK_DIR_TAB_FORWARD);
    refresh();
}

/* The independent helper keeps the browser and its authenticated mount owner on one PID. */
static int browse_files(const char *store_id, const char *point_id)
{
    JsonObject *value=command("files.open",FALSE);json_object_set_string_member(value,"storeId",store_id);json_object_set_string_member(value,"pointId",point_id);
    Request request={.request=value,.op="files.open"};GTask *task=g_task_new(NULL,NULL,NULL,NULL);g_task_set_task_data(task,&request,NULL);
    g_task_run_in_thread_sync(task,request_worker);GError *error=NULL;JsonObject *reply=g_task_propagate_pointer(task,&error);g_object_unref(task);json_object_unref(value);
    if (!reply || !flag(reply,"ok"))
    {
        g_autofree char *detail=service_error(error ? error->message : str(object(reply,"error"),"message"));
        g_printerr("%s\n",detail);g_clear_error(&error);
        if (reply) json_object_unref(reply);
        return 1;
    }
    char *path=g_strdup(str(object(reply,"result"),"path"));json_object_unref(reply);
    /* Browser diagnostics must not retain a pipe to a tray process that may exit. */
    int output=open("/dev/null",O_WRONLY|O_CLOEXEC);
    if (output<0 || dup2(output,STDERR_FILENO)<0) {g_printerr("%s\n",g_strerror(errno));g_free(path);if (output>=0) close(output);return 1;}
    close(output);
    execlp("pcmanfm","pcmanfm","--standalone","--new-win",path,NULL);
    g_printerr(_("Cannot start the file manager: %s\n"),g_strerror(errno));g_free(path);return 1;
}

/* Closing the browser is ordinary success; launch failures remain visible in its parent UI. */
static void files_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    g_hash_table_remove(file_browsers,data);GError *error=NULL;char *err=NULL;
    gboolean ok=g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source),result,NULL,&err,&error);
    gboolean closed=ok && g_subprocess_get_if_signaled(G_SUBPROCESS(source)) && g_subprocess_get_term_sig(G_SUBPROCESS(source))==SIGTERM;
    if (!restart_request && !closed && (!ok || !g_subprocess_get_successful(G_SUBPROCESS(source))))
    {
        const char *detail=error ? error->message : _("The file manager stopped unexpectedly.");
        if (!error && err && *err) detail=err;
        message(_("Cannot open saved state files"),detail);
    }
    g_clear_error(&error);g_free(err);refresh();
}

/* Map visible actions directly to the backend contract; confirmation never mutates storage. */
static void action(GtkButton *button_widget, gpointer data)
{
    const char *op=data;
    if (!strcmp(op,"close-popup")) {hide_popup();return;}
    if (!strcmp(op,"manager"))
    {
        if (GTK_WIDGET(button_widget)==crypto_setup) gtk_widget_hide(encryption_window);
        show_manager();return;
    }
    if (!strcmp(op,"encryption"))
    {
        hide_popup();gtk_widget_hide(notice.window);show_encryption();refresh();return;
    }
    if (!strcmp(op,"dismiss")) {gtk_widget_hide(notice.window);return;}
    if (!strcmp(op,"snooze")) {snooze_until=g_get_monotonic_time()+15*60*G_USEC_PER_SEC;g_clear_pointer(&last_warning,g_free);gtk_widget_hide(notice.window);update_ui();return;}
    if (!strcmp(op,"review")) {show_popup();return;}
    if (!strcmp(op,"current"))
    {
        g_clear_pointer(&selected_point,g_free);reveal_current=TRUE;render_history();render_inspector();
        GtkListBoxRow *row=gtk_list_box_get_selected_row(GTK_LIST_BOX(history_list));
        if (row) {gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(row)),"jump-target");g_timeout_add_full(G_PRIORITY_DEFAULT,600,jump_feedback_done,g_object_ref(row),g_object_unref);}
        return;
    }
    if (mutating || restart_request) return;
    if (!state) return;
    if (!strcmp(op,"repair"))
    {
        if (repair_client) {if (repair_window) gtk_window_present(GTK_WINDOW(repair_window));return;}
        repair_offer(object(state,"recovery"));
        return;
    }
    if (!strcmp(op,"storage.setup")) {setup_restart();return;}
    JsonObject *item=store(),*saved=point();if (!item) return;
    g_autofree char *target=g_strdup(selected);
    if (!strcmp(op,"create-point")) {name_dialog(FALSE);return;}
    if (!saved) return;
    if (!strcmp(op,"rename-point")) {name_dialog(TRUE);return;}
    g_autofree char *saved_id=g_strdup(str(saved,"id"));
    if (!strcmp(op,"use-point"))
    {
        gboolean save=flag(run(),"save");
        gboolean accepted=restore_dialog(point_name(saved),flag(saved,"initial"),&save);
        if (accepted && !mutating && !restart_request)
        {
            JsonObject *request=command("restart.prepare",FALSE);json_object_set_string_member(request,"storeId",target);json_object_set_string_member(request,"pointId",saved_id);json_object_set_boolean_member(request,"save",save);
            char *id=g_uuid_string_random();json_object_set_string_member(request,"requestId",id);g_free(id);
            restart_request=json_object_ref(request);send_request(request,TRUE);
        }
        return;
    }
    if (!strcmp(op,"delete-point"))
    {
        char *question=g_strdup_printf(_("Delete “%s”?"),point_name(saved));
        const char *text=_("You will no longer be able to start Slax from this saved state or open files saved in this saved state. Your installed programs, settings, saved files and all other saved states will be kept.");
        gboolean accepted=confirm(_("Delete saved state"),question,text,_("Delete saved state"));g_free(question);
        if (accepted) {JsonObject *request=command("point.delete",TRUE);json_object_set_string_member(request,"storeId",target);json_object_set_string_member(request,"pointId",saved_id);send_request(request,TRUE);}return;
    }
    if (!strcmp(op,"open-files"))
    {
        if (flag(saved,"filesOpen") || g_hash_table_contains(file_browsers,saved_id)) return;
        GError *error=NULL;
        GSubprocess *process=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_PIPE,&error,
            "/usr/bin/slax-status","--open-files",selected,str(saved,"id"),NULL);
        if (process)
        {
            char *id=g_strdup(saved_id);g_hash_table_insert(file_browsers,id,process);
            g_subprocess_communicate_utf8_async(process,NULL,NULL,files_finished,id);render_inspector();
        }
        else {message(_("Cannot open saved state files"),error->message);g_clear_error(&error);}
    }
}

/* The icon is drawn at native tray resolution with a separate, legible state dot. */
static gboolean draw_tray(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    (void)data;double width=gtk_widget_get_allocated_width(widget),height=gtk_widget_get_allocated_height(widget);
    cairo_save(cr);cairo_set_operator(cr,CAIRO_OPERATOR_SOURCE);cairo_set_source_rgba(cr,0,0,0,0);cairo_paint(cr);cairo_set_operator(cr,CAIRO_OPERATOR_OVER);
    /* Integral filled bars stay crisp at GTK's device scale; only the round status dot is antialiased. */
    cairo_translate(cr,floor((width-22)/2),floor((height-22)/2));cairo_set_source_rgb(cr,.95,.96,.95);
    cairo_set_antialias(cr,CAIRO_ANTIALIAS_NONE);
    for (int y=3;y<=12;y+=9)
    {
        cairo_rectangle(cr,3,y,15,1);cairo_rectangle(cr,3,y+5,15,1);
        cairo_rectangle(cr,3,y+1,1,4);cairo_rectangle(cr,17,y+1,1,4);
        cairo_rectangle(cr,6,y+2,2,2);cairo_rectangle(cr,10,y+3,y==3 ? 5 : 4,1);
    }
    cairo_fill(cr);cairo_set_antialias(cr,CAIRO_ANTIALIAS_DEFAULT);
    const char *warning=warning_kind();
    if (*warning) cairo_set_source_rgb(cr,1,.38,.34);
    else if (flag(run(),"save")) cairo_set_source_rgb(cr,.49,.80,.38);
    else cairo_set_source_rgb(cr,.30,.67,.97);
    cairo_arc(cr,18,18,3.5,0,2*G_PI);cairo_fill_preserve(cr);cairo_set_source_rgb(cr,.17,.19,.17);cairo_set_line_width(cr,1.4);cairo_stroke(cr);cairo_restore(cr);return FALSE;
}
static gboolean tray_press(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    (void)widget;(void)data;if (event->type!=GDK_BUTTON_PRESS || (event->button!=1 && event->button!=3)) return FALSE;
    if (gtk_widget_get_visible(popup.window)) hide_popup();else show_popup();return TRUE;
}
static void tray_destroyed(GtkWidget *widget, gpointer data)
{
    (void)widget;(void)data;hide_popup();gtk_widget_hide(notice.window);tray=tray_icon=NULL;
}

/* Use the standard XEmbed tray protocol and reconnect when the panel replaces its tray manager. */
static void dock_tray(void)
{
    Window owner=XGetSelectionOwner(display,tray_selection);if (!owner) return;
    if (!tray)
    {
        tray=gtk_plug_new(0);gtk_window_set_title(GTK_WINDOW(tray),_("Slax Status"));gtk_window_set_wmclass(GTK_WINDOW(tray),"slax-status","slax-status");
        gtk_widget_set_name(tray,"slax-status-tray");gtk_widget_set_app_paintable(tray,TRUE);gtk_widget_set_size_request(tray,24,24);
        GdkScreen *screen=gtk_widget_get_screen(tray);GdkVisual *visual=gdk_screen_get_rgba_visual(screen);
        Atom type;int format;unsigned long count,remaining;unsigned char *property=NULL;
        XGetWindowProperty(display,owner,XInternAtom(display,"_NET_SYSTEM_TRAY_VISUAL",False),0,1,False,AnyPropertyType,&type,&format,&count,&remaining,&property);
        if (property && format==32 && count==1) visual=gdk_x11_screen_lookup_visual(screen,*(unsigned long *)property);
        if (property) XFree(property);
        if (visual) gtk_widget_set_visual(tray,visual);
        tray_icon=gtk_drawing_area_new();gtk_widget_set_size_request(tray_icon,24,24);gtk_container_add(GTK_CONTAINER(tray),tray_icon);
        gtk_widget_add_events(tray_icon,GDK_BUTTON_PRESS_MASK);g_signal_connect(tray_icon,"draw",G_CALLBACK(draw_tray),NULL);
        g_signal_connect(tray_icon,"button-press-event",G_CALLBACK(tray_press),NULL);g_signal_connect(tray,"destroy",G_CALLBACK(tray_destroyed),NULL);gtk_widget_show_all(tray);
    }
    XEvent event={0};event.xclient.type=ClientMessage;event.xclient.window=owner;
    event.xclient.message_type=XInternAtom(display,"_NET_SYSTEM_TRAY_OPCODE",False);event.xclient.format=32;
    event.xclient.data.l[0]=CurrentTime;event.xclient.data.l[1]=0;event.xclient.data.l[2]=gdk_x11_window_get_xid(gtk_widget_get_window(tray));
    XSendEvent(display,owner,False,NoEventMask,&event);XFlush(display);
}

/* A second --manage invocation asks this user's existing tray to show its manager. */
static gboolean x_events(gint fd, GIOCondition condition, gpointer data)
{
    (void)fd;(void)condition;(void)data;
    while (XPending(display))
    {
        XEvent event;XNextEvent(display,&event);
        if (event.type==ClientMessage && event.xclient.message_type==manager_atom && (Atom)event.xclient.data.l[1]==tray_selection) dock_tray();
        else if (event.type==ClientMessage && event.xclient.message_type==command_atom) show_manager();
        else if (event.type==ClientMessage && event.xclient.message_type==check_atom)
        {
            char *id=XGetAtomName(display,event.xclient.data.l[0]);
            if (id) {if (!repair_select(id,event.xclient.data.l[1])) check_reply(event.xclient.data.l[1],FALSE);XFree(id);}
        }
        else if (event.type==SelectionClear && event.xselectionclear.window==command_window) gtk_main_quit();
    }
    return G_SOURCE_CONTINUE;
}

/* Keep styling local to this application; native controls and the desktop's font settings remain intact. */
static void load_style(void)
{
    GtkCssProvider *css=gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        "#slax-status-tray, #slax-status-bubble { background: transparent; border: 0; box-shadow: none; }"
        "window { font-size: 14px; } .muted { color: #65705f; font-size: 13px; }"
        "#slax-status-encryption { background: #f7f6f5; color: #28312d; font-family: Selawik, sans-serif; }"
        "#slax-status-encryption .crypto-body { padding: 14px 14px 12px; }"
        "#slax-status-encryption .scope { color: #364037; } #slax-status-encryption .detail-heading { color: #58665d; }"
        "#slax-status-encryption .hint, #slax-status-encryption .notice, #slax-status-encryption .error { font-size: 13px; }"
        "#slax-status-encryption .hint { color: #4d5a50; } #slax-status-encryption .notice { color: #315d39; }"
        "#slax-status-encryption .error { color: #99382e; }"
        "#slax-status-encryption separator { min-height: 1px; border: 0; background: #d3d9d3; }"
        "#slax-status-encryption button { min-width: 0; min-height: 18px; padding: 6px 10px; border: 1px solid #b6bcb5; border-radius: 5px;"
        " background: linear-gradient(#fff,#eaece8); color: #26302b; font-weight: normal; box-shadow: none; text-shadow: none; }"
        "#slax-status-encryption button:hover { background: #e6ece3; border-color: #879888; }"
        "#slax-status-encryption button.primary-action { background: #367a37; color: #fff; border-color: #2f6d2f; }"
        "#slax-status-encryption button.primary-action:hover:not(.chosen):not(:disabled) { background: #2b652c; }"
        "#slax-status-encryption button.chosen { background: #e4ede3; color: #244b2c; border-color: #648468; font-weight: 600; }"
        "#slax-status-encryption button:disabled { background: #efefed; color: #727971; border-color: #d6d8d4; opacity: 1; }"
        "#slax-status-encryption entry { min-height: 22px; padding: 3px 7px; border: 1px solid #aeb8ad; border-radius: 4px; background: #fff; color: #28312d; box-shadow: none; }"
        "#slax-status-encryption entry:focus { border-color: #43864b; }"
        "#slax-status-encryption progressbar trough, #slax-status-encryption progressbar progress { min-height: 7px; border: 0; border-radius: 5px; }"
        "#slax-status-encryption progressbar trough { background: #d8dfd8; } #slax-status-encryption progressbar progress { background: #538951; }"
        "switch slider { min-width: 18px; min-height: 18px; }"
        "#slax-status-manager * { transition: none; }"
        "#slax-status-manager .focus-control, #slax-status-manager .focus-control * { outline-style: none; }"
        "#slax-status-manager .focus-control.focus-outline { outline-style: dashed; }"
        ".title { font-size: 20px; font-weight: 600; } .heading { font-size: 24px; font-weight: 400; } .metric { font-size: 32px; }"
        ".notice-title { font-size: 16px; font-weight: 600; }"
        ".ram-setup { padding-left: 32px; } .ram-setup.stacked { padding: 18px 0 0; }"
        ".ram-loss { background: #f6f0e5; border: 1px solid #e5d9c3; border-radius: 7px; padding: 11px 14px; color: #756142; }"
        ".setup-icon { padding: 8px; background: #edf3e7; border-radius: 7px; color: #6b8c58; }"
        ".ram-setup button.primary-action:disabled { background: #e5e9e2; color: #899184; border-color: #d8ddd3; box-shadow: none; }"
        ".setup-drives { background: transparent; } .setup-drives row { background: transparent; border: 1px solid transparent; border-radius: 4px; padding: 10px; margin-bottom: 8px; }"
        ".setup-drives row:selected { background: #e7eee0; border-color: #c3d4b7; color: #303738; }"
        ".strong { font-weight: 600; } .eyebrow { font-size: 13px; color: #65705f; }"
        ".running { color: #397b35; } .error { color: #ba3932; }"
        ".storage-detail { padding: 18px 18px 0; } .storage-footer { padding: 14px 18px; } .history-list { background: transparent; }"
        ".history-list row { min-height: 34px; padding: 0; border: 1px solid transparent; border-radius: 4px; color: #292d29; box-shadow: none; background-image: none; }"
        ".history-list row:active { box-shadow: none; background-image: none; }"
        ".history-list row:selected { background: #e7eee0; border-color: #c3d4b7; } .history-list row:hover { background: #eef2e9; }"
        ".history-list row.jump-target { background: #d7e8c8; border-color: #579044; }"
        ".badge { color: #507343; font-size: 13px; } .inspector-panel { border-left: 1px solid #d8ddd3; } .inspector { padding: 4px 0 18px 18px; }"
        ".session-policy { padding: 12px 0 18px 18px; }"
        ".inspector-panel.stacked { border-left: 0; border-top: 1px solid #d8ddd3; } .inspector-panel.stacked .inspector { padding: 12px 0; }"
        "button.link { background: transparent; box-shadow: none; border: 0; color: #306c99; padding: 5px 0; }"
        "button.link.history-jump { padding: 5px 8px; }"
        "button.link:hover { color: #20537a; } button.link:active { background: #dce8f2; }"
        "button.icon-button { min-width: 24px; min-height: 24px; padding: 0; border: 0; background: transparent; box-shadow: none; }"
        "button.icon-button:hover { background: #e2e8dc; }"
        "button.primary-action { background: linear-gradient(#43863e,#397b35); color: white; border-color: #2e642a; border-bottom-color: #245320; box-shadow: inset 0 1px rgba(255,255,255,.2), 0 1px 2px rgba(0,0,0,.07); }"
        "button.primary-action:hover:not(:disabled) { background: linear-gradient(#367632,#2c6729); }"
        "button.primary-action:active:not(:disabled) { background: linear-gradient(#2b6027,#326e2e); border-bottom-color: #2e642a; box-shadow: inset 0 1px 2px rgba(0,0,0,.2); }"
        "progressbar progress { background: #579044; border: 0; min-height: 6px; } progressbar trough { min-height: 6px; }"
        "progressbar.capacity-warning progress { background: #ce413a; } progressbar.capacity-temporary progress { background: #2784d8; }",
        -1,NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);g_object_unref(css);
}

/* One tray per X display, screen and login UID; root and guest use the same unprivileged frontend. */
int main(int argc, char **argv)
{
    slax_ui_translations("slax-status");
    if (argc==4 && !strcmp(argv[1],"--open-files")) return browse_files(argv[2],argv[3]);
    gboolean manage=argc==2 && !strcmp(argv[1],"--manage");
    char *check=argc==3 && !strcmp(argv[1],"--check") ? g_strdup(argv[2]) : NULL;
    if (argc>1 && !manage && !check) {g_printerr(_("Usage: slax-status [--manage | --check PLACE_ID]\n"));return 1;}
    gtk_init(&argc,&argv);display=XOpenDisplay(NULL);if (!display) return 1;
    previous_command_error=XSetErrorHandler(command_error);
    char *name=g_strdup_printf("_SLAX_STATUS_%lu_S%d",(unsigned long)getuid(),DefaultScreen(display));Atom selection=XInternAtom(display,name,False);g_free(name);
    name=g_strdup_printf("_SLAX_STATUS_CHECK_S%d",DefaultScreen(display));Atom checks=XInternAtom(display,name,False);g_free(name);
    command_atom=XInternAtom(display,"_SLAX_STATUS_MANAGE",False);check_atom=XInternAtom(display,"_SLAX_STATUS_CHECK",False);
    check_done_atom=XInternAtom(display,"_SLAX_STATUS_CHECK_DONE",False);
    if (check) {int result=check_request(check,checks);g_free(check);return result;}
    XGrabServer(display);Window owner=XGetSelectionOwner(display,selection);
    if (owner)
    {
        XUngrabServer(display);
        if (manage)
        {
            XEvent event={0};event.xclient.type=ClientMessage;event.xclient.window=owner;event.xclient.message_type=command_atom;event.xclient.format=32;
            XSendEvent(display,owner,False,NoEventMask,&event);XSync(display,False);
        }
        g_free(check);XCloseDisplay(display);return 0;
    }
    command_window=XCreateSimpleWindow(display,DefaultRootWindow(display),0,0,1,1,0,0,0);XSetSelectionOwner(display,selection,command_window,CurrentTime);XSetSelectionOwner(display,checks,command_window,CurrentTime);XUngrabServer(display);
    name=g_strdup_printf("_NET_SYSTEM_TRAY_S%d",DefaultScreen(display));tray_selection=XInternAtom(display,name,False);g_free(name);
    manager_atom=XInternAtom(display,"MANAGER",False);XSelectInput(display,DefaultRootWindow(display),StructureNotifyMask);XFlush(display);
    g_unix_fd_add(ConnectionNumber(display),G_IO_IN|G_IO_HUP,x_events,NULL);
    file_browsers=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,g_object_unref);
    load_style();make_manager();make_encryption_window();make_popups();dock_tray();update_ui();schedule_poll(NULL,FALSE);refresh();
    if (manage) show_manager();
    gtk_main();XDestroyWindow(display,command_window);XCloseDisplay(display);return 0;
}
