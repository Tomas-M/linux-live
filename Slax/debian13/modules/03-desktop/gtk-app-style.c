/* Build: cc -Os -shared -fPIC -s -o libslax-app-style.so gtk-app-style.c $(pkg-config --cflags --libs gtk+-3.0) */
#include <gtk/gtk.h>
#include <gmodule.h>

/* Let GTK paint transparent tooltip corners instead of an opaque rectangular window. */
static gboolean configure_tooltip_visual(GSignalInvocationHint *hint, guint count, const GValue *values, gpointer data)
{
    GList *windows=gtk_window_list_toplevels();
    for (GList *item=windows; item; item=item->next)
    {
        GtkWidget *widget=item->data;
        if (gtk_widget_get_realized(widget)) continue;
        if (gtk_window_get_type_hint(GTK_WINDOW(widget))!=GDK_WINDOW_TYPE_HINT_TOOLTIP) continue;
        GdkScreen *screen=gtk_widget_get_screen(widget);
        GdkVisual *visual=gdk_screen_get_rgba_visual(screen);
        if (visual && gdk_screen_is_composited(screen)) gtk_widget_set_visual(widget, visual);
    }
    g_list_free(windows);
    return TRUE;
}

/* Remove GTK's heading emphasis, including when live secondary text reapplies it. */
static void normal_message_font(GtkLabel *label, GParamSpec *property, gpointer data)
{
    if (gtk_label_get_attributes(label)) gtk_label_set_attributes(label, NULL);
}

/* Keep the inactive frame, but remove GTK's backdrop styling from the window content. */
static gboolean keep_content_colors(GtkWidget *window, GdkEventWindowState *event, gpointer data)
{
    GtkWidget *content=gtk_bin_get_child(GTK_BIN(window));
    if (content) gtk_widget_unset_state_flags(content, GTK_STATE_FLAG_BACKDROP);
    return FALSE;
}

/* Apply window styling once and refresh message dialog spacing on each show. */
static gboolean configure_window(GSignalInvocationHint *hint, guint count, const GValue *values, gpointer data)
{
    GtkWidget *widget=g_value_get_object(values);
    if (!GTK_IS_WINDOW(widget) || gtk_window_get_window_type(GTK_WINDOW(widget))!=GTK_WINDOW_TOPLEVEL) return TRUE;
    if (!g_signal_handler_find(widget, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, G_CALLBACK(keep_content_colors), NULL))
        g_signal_connect_after(widget, "window-state-event", G_CALLBACK(keep_content_colors), NULL);

    if (!GTK_IS_MESSAGE_DIALOG(widget)) return TRUE;
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    GtkWidget *actions=gtk_dialog_get_action_area(GTK_DIALOG(widget));
    G_GNUC_END_IGNORE_DEPRECATIONS
    if (gtk_button_box_get_layout(GTK_BUTTON_BOX(actions))==GTK_BUTTONBOX_EXPAND)
        gtk_button_box_set_layout(GTK_BUTTON_BOX(actions), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(actions), MAX(8, gtk_box_get_spacing(GTK_BOX(actions))));
    gtk_style_context_remove_class(gtk_widget_get_style_context(actions), "linked");
    GtkContainer *content=GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(widget)));
    gtk_container_set_border_width(content, MAX(14, gtk_container_get_border_width(content)));

    /* Only the two built-in message labels belong to the shared dialog style. */
    GList *labels=gtk_container_get_children(GTK_CONTAINER(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(widget))));
    int index=0;
    for (GList *item=labels; item && index<2; item=item->next, index++)
    {
        GtkLabel *label=GTK_LABEL(item->data);
        normal_message_font(label, NULL, NULL);
        gtk_label_set_xalign(label, 0);
        gtk_widget_set_halign(GTK_WIDGET(label), GTK_ALIGN_FILL);
        if (!index && !g_signal_handler_find(label, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, G_CALLBACK(normal_message_font), NULL))
            g_signal_connect(label, "notify::attributes", G_CALLBACK(normal_message_font), NULL);
    }
    g_list_free(labels);
    return TRUE;
}

/* Keep the ordinary pointer while GDK continues tracking the actual drop action. */
static void keep_drag_pointer(GdkDragContext *context, GdkDragAction action, gpointer data)
{
    g_signal_stop_emission_by_name(context, "action-changed");
}

/* Keep each pane's native drag preview while using the ordinary pointer. */
static void begin_file_drag(GtkWidget *widget, GdkDragContext *context, gpointer data)
{
    gdk_window_set_cursor(gtk_widget_get_window(widget), NULL);
    g_signal_connect(context, "action-changed", G_CALLBACK(keep_drag_pointer), NULL);
}

/* Suppress item hints even when a renderer updates its tooltip while hovering. */
static void disable_item_tooltips(GtkWidget *widget, GParamSpec *property, gpointer data)
{
    if (gtk_widget_get_has_tooltip(widget)) gtk_widget_set_has_tooltip(widget, FALSE);
}

/* Scope item hints and drag styling to file-manager panes, preserving control tooltips. */
static gboolean configure_file_drag(GSignalInvocationHint *hint, guint count, const GValue *values, gpointer data)
{
    GtkWidget *widget=g_value_get_object(values);
    gboolean places=g_strcmp0(G_OBJECT_TYPE_NAME(widget), "FmPlacesView")==0;
    if (places) gtk_style_context_add_class(gtk_widget_get_style_context(widget), "slax-places");
    gboolean icon_view=g_strcmp0(G_OBJECT_TYPE_NAME(widget), "ExoIconView")==0;
    if (!places && !icon_view && !GTK_IS_TREE_VIEW(widget)) return TRUE;
    GtkWidget *parent=widget;
    while (parent && g_strcmp0(G_OBJECT_TYPE_NAME(parent), "FmStandardView")) parent=gtk_widget_get_parent(parent);
    gboolean directory_tree=g_strcmp0(G_OBJECT_TYPE_NAME(widget), "FmDirTreeView")==0;
    if (!places && !directory_tree && !parent) return TRUE;
    if (!places)
    {
        disable_item_tooltips(widget, NULL, NULL);
        if (!g_signal_handler_find(widget, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, G_CALLBACK(disable_item_tooltips), NULL))
            g_signal_connect(widget, "notify::has-tooltip", G_CALLBACK(disable_item_tooltips), NULL);
    }
    if (directory_tree) return TRUE;
    if (!g_signal_handler_find(widget, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, G_CALLBACK(begin_file_drag), NULL))
        g_signal_connect_after(widget, "drag-begin", G_CALLBACK(begin_file_drag), NULL);
    return TRUE;
}

/* Hide only PCManFM's root indicator and its separator before the toolbar is mapped. */
static gboolean hide_root_warning(GSignalInvocationHint *hint, guint count, const GValue *values, gpointer data)
{
    GtkWidget *widget=g_value_get_object(values);
    if (!GTK_IS_TOOLBAR(widget)) return TRUE;
    if (g_strcmp0(G_OBJECT_TYPE_NAME(gtk_widget_get_toplevel(widget)), "FmMainWin")) return TRUE;

    GtkToolItem *warning=gtk_toolbar_get_nth_item(GTK_TOOLBAR(widget), 0);
    GtkToolItem *separator=gtk_toolbar_get_nth_item(GTK_TOOLBAR(widget), 1);
    if (!warning || !GTK_IS_SEPARATOR_TOOL_ITEM(separator)) return TRUE;
    GtkWidget *image=gtk_bin_get_child(GTK_BIN(warning));
    if (!GTK_IS_IMAGE(image)) return TRUE;

    char *stock=NULL;
    g_object_get(image, "stock", &stock, NULL);
    gboolean root_warning=g_strcmp0(stock, "gtk-dialog-warning")==0;
    g_free(stock);
    if (root_warning)
    {
        gtk_widget_set_no_show_all(GTK_WIDGET(warning), TRUE);
        gtk_widget_set_no_show_all(GTK_WIDGET(separator), TRUE);
        gtk_widget_hide(GTK_WIDGET(warning));
        gtk_widget_hide(GTK_WIDGET(separator));
    }
    return TRUE;
}

/* Signal hooks remain registered after a host releases its GTK module handle. */
G_MODULE_EXPORT const gchar *g_module_check_init(GModule *module)
{
    g_module_make_resident(module);
    return NULL;
}

/* Apply shared message-dialog spacing and optional application styles. */
G_MODULE_EXPORT void gtk_module_init(int *argc, char ***argv)
{
    /* GTK may load modules before GtkWidget has registered its signals. */
    gpointer widget_class=g_type_class_ref(GTK_TYPE_WIDGET);
    g_signal_add_emission_hook(g_signal_lookup("show", GTK_TYPE_WIDGET), 0, configure_window, NULL, NULL);
    g_signal_add_emission_hook(g_signal_lookup("query-tooltip", GTK_TYPE_WIDGET), 0, configure_tooltip_visual, NULL, NULL);
    if (g_strcmp0(g_get_prgname(), "pcmanfm")==0)
    {
        g_signal_add_emission_hook(g_signal_lookup("realize", GTK_TYPE_WIDGET), 0, hide_root_warning, NULL, NULL);
        g_signal_add_emission_hook(g_signal_lookup("realize", GTK_TYPE_WIDGET), 0, configure_file_drag, NULL, NULL);
    }
    g_type_class_unref(widget_class);

    /* Keep the panel battery artwork local to cbatticon's icon lookups. */
    if (g_strcmp0(g_get_prgname(), "cbatticon")==0)
        g_object_set(gtk_settings_get_default(), "gtk-icon-theme-name", "SlaxBattery", NULL);

    char *path=g_strdup_printf("/usr/share/slax/gtk-3.0/apps/%s.css", g_get_prgname());
    if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
    {
        GtkCssProvider *style=gtk_css_provider_new();
        gtk_css_provider_load_from_path(style, path, NULL);
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(style), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(style);
    }
    g_free(path);
}
