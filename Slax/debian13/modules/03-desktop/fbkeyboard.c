/* Keyboard tray and shared layout selection for the Slax desktop. */
#include <gtk/gtk.h>
#include <gtk/gtkx.h>
#include <gdk/gdkx.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XInput2.h>
#include <X11/keysym.h>
#include <fontconfig/fontconfig.h>
#include <xkbcommon/xkbcommon.h>
#include <stdio.h>
#include <string.h>

typedef struct { char *code, *name, *flag; gboolean available; } Layout;
static GArray *layouts;
static Display *display;
static Window window;
static Atom command_atom, rules_atom;
static GtkWidget *tray, *label, *popup, *pages, *body;
static Atom tray_selection, manager_atom;
static GtkStyleContext *bubble_style;
static int arrow_x;
static gboolean arrow_bottom;
static int current, preferred=-1, input_opcode;
static int startup_layout;
static guint remember_timer;
static gboolean pressed[256], chord, cancelled, super_tap;
static char *saved_path;
static GSubprocess *font_process;

/* Find the canonical XKB identifier in the shared catalog. */
static int find_layout(const char *code)
{
    for (guint i=0; i<layouts->len; i++)
        if (g_array_index(layouts, Layout, i).available && !strcmp(g_array_index(layouts, Layout, i).code, code)) return i;
    return -1;
}

/* Prefer the regional keyboard, then match the locale's language to an XKB code. */
static int layout_for_locale(const char *locale)
{
    static const char *const aliases[][2]={
        {"ar", "ara"}, {"be", "by"}, {"ca", "es"}, {"cs", "cz"}, {"da", "dk"}, {"el", "gr"},
        {"en", "us"}, {"et", "ee"}, {"fa", "ir"}, {"gl", "es"}, {"he", "il"}, {"hi", "in"},
        {"ja", "jp"}, {"ka", "ge"}, {"nb", "no"}, {"nn", "no"}, {"sl", "si"}, {"sq", "al"},
        {"sr", "rs"}, {"sv", "se"}, {"uk", "ua"}, {"vi", "vn"}
    };
    g_autofree char *language=g_ascii_strdown(locale, strcspn(locale, ".@"));
    char *region=strchr(language, '_');
    if (region) *region++=0;
    size_t length=strspn(language, "abcdefghijklmnopqrstuvwxyz");
    if ((length!=2 && length!=3) || language[length]) return 0;
    int index=region ? find_layout(region) : -1;
    if (index>=0) return index;
    if (region && !strcmp(language, "es")) return MAX(0, find_layout("latam"));
    for (guint i=0; i<G_N_ELEMENTS(aliases); i++)
        if (!strcmp(language, aliases[i][0])) return MAX(0, find_layout(aliases[i][1]));
    return MAX(0, find_layout(language));
}

/* Read the last LANG assignment without executing locale.conf. */
static int configured_layout(void)
{
    const char *session_locale=g_getenv("GDM_LANG");
    if (session_locale && *session_locale) return layout_for_locale(session_locale);
    g_autofree char *contents=NULL;
    if (!g_file_get_contents("/etc/locale.conf", &contents, NULL, NULL)) return 0;
    g_auto(GStrv) lines=g_strsplit(contents, "\n", -1);
    for (guint i=g_strv_length(lines); i>0; i--)
    {
        char *key=lines[i-1], *value=strchr(key, '=');
        if (!value) continue;
        *value++=0;
        if (strcmp(g_strstrip(key), "LANG")) continue;
        g_auto(GStrv) words=NULL;
        int count;
        if (!g_shell_parse_argv(value, &count, &words, NULL) || count!=1) return 0;
        return layout_for_locale(words[0]);
    }
    return 0;
}

/* Require font fallback for normal/Shift text; optional symbols do not hide a language. */
static gboolean layout_has_font(struct xkb_context *context, FcCharSet *coverage, const char *code)
{
    struct xkb_rule_names names={.layout=code, .variant="", .options=""};
    struct xkb_keymap *keymap=xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!keymap) return FALSE;
    gboolean supported=TRUE;
    for (xkb_keycode_t key=xkb_keymap_min_keycode(keymap); supported && key<=xkb_keymap_max_keycode(keymap); key++)
        for (xkb_level_index_t level=0; supported && level<MIN(2, xkb_keymap_num_levels_for_key(keymap, key, 0)); level++)
        {
            const xkb_keysym_t *symbols;
            int count=xkb_keymap_key_get_syms_by_level(keymap, key, 0, level, &symbols);
            for (int i=0; i<count; i++)
            {
                gunichar character=xkb_keysym_to_utf32(symbols[i]);
                gboolean text=g_unichar_isalnum(character) || g_unichar_ismark(character);
                if (text && !FcCharSetHasChar(coverage, character)) supported=FALSE;
            }
        }
    xkb_keymap_unref(keymap);
    return supported;
}

/* Inspect font fallback only in the background worker or an explicit CLI request. */
static void check_layout_fonts(void)
{
    FcPattern *pattern=FcPatternCreate();
    FcObjectSet *objects=FcObjectSetBuild(FC_CHARSET, NULL);
    FcFontSet *fonts=FcFontList(NULL, pattern, objects);
    FcCharSet *coverage=FcCharSetCreate();
    for (int i=0; i<fonts->nfont; i++)
    {
        FcCharSet *characters;
        if (FcPatternGetCharSet(fonts->fonts[i], FC_CHARSET, 0, &characters)==FcResultMatch)
            FcCharSetMerge(coverage, characters, NULL);
    }
    FcFontSetDestroy(fonts);
    FcObjectSetDestroy(objects);
    FcPatternDestroy(pattern);
    struct xkb_context *context=xkb_context_new(XKB_CONTEXT_NO_ENVIRONMENT_NAMES);
    for (guint i=0; i<layouts->len; i++)
    {
        Layout *layout=&g_array_index(layouts, Layout, i);
        layout->available=layout_has_font(context, coverage, layout->code);
    }
    xkb_context_unref(context);
    FcCharSetDestroy(coverage);
}

/* Load the lightweight catalog first; font analysis must not delay docking. */
static void load_layouts(void)
{
    layouts=g_array_new(FALSE, FALSE, sizeof(Layout));
    char *contents=NULL;
    GError *error=NULL;
    if (!g_file_get_contents("/usr/share/slax/keyboard-layouts.tsv", &contents, NULL, &error))
        g_error("%s", error->message);
    char **lines=g_strsplit(contents, "\n", -1);
    for (char **line=lines; *line; line++)
    {
        if (!**line) continue;
        char **fields=g_strsplit(*line, "\t", 3);
        Layout layout={g_strdup(fields[0]), g_strdup(fields[1]), g_strdup(fields[2]), TRUE};
        g_array_append_val(layouts, layout);
        g_strfreev(fields);
    }
    g_strfreev(lines);
    g_free(contents);
    if (!g_file_get_contents("/usr/share/X11/xkb/rules/base.lst", &contents, NULL, &error))
        g_error("%s", error->message);
    lines=g_strsplit(contents, "\n", -1);
    gboolean section=FALSE;
    for (char **line=lines; *line; line++)
    {
        char *text=g_strstrip(*line);
        if (*text=='!') { section=!strcmp(g_strstrip(text+1), "layout"); continue; }
        if (!section || !*text) continue;
        char *name=text+strcspn(text, " \t");
        if (!*name) continue;
        *name++=0;
        if (find_layout(text)>=0) continue;
        Layout layout={g_strdup(text), g_strdup(g_strstrip(name)), g_strdup(""), TRUE};
        g_array_append_val(layouts, layout);
    }
    g_strfreev(lines);
    g_free(contents);
    /* Exclude missing symbols and IME placeholders that only provide Latin keys. */
    for (guint i=0; i<layouts->len;)
    {
        Layout *layout=&g_array_index(layouts, Layout, i);
        char *path=g_build_filename("/usr/share/X11/xkb/symbols", layout->code, NULL);
        gboolean available=g_file_test(path, G_FILE_TEST_IS_REGULAR);
        gboolean needs_input_method=!strcmp(layout->code, "cn") || !strcmp(layout->code, "kr");
        g_free(path);
        if (available && !needs_input_method) { i++; continue; }
        g_free(layout->code);
        g_free(layout->name);
        g_free(layout->flag);
        g_array_remove_index(layouts, i);
    }
}

/* Let GTK render text directly at the panel's native resolution. */
static void draw_label(void)
{
    if (!label) return;
    Layout *layout=&g_array_index(layouts, Layout, current);
    char text[3]={g_ascii_toupper(layout->code[0]), g_ascii_toupper(layout->code[1]), 0};
    if (!strcmp(layout->code, "us")) strcpy(text, "EN");
    gtk_label_set_text(GTK_LABEL(label), text);
    gtk_widget_set_tooltip_text(tray, layout->name);
}

/* Store the active layout and optional alternate as two lines of XKB identifiers. */
static void save_layout(void)
{
    char *contents=g_strdup_printf("%s\n%s\n", g_array_index(layouts, Layout, current).code,
                                   preferred<0 ? "" : g_array_index(layouts, Layout, preferred).code);
    GError *error=NULL;
    if (!g_file_set_contents(saved_path, contents, -1, &error))
        g_warning("%s", error->message);
    g_clear_error(&error);
    g_free(contents);
}

/* An uninterrupted thirty seconds on a non-English layout ends exploration. */
static gboolean remember_timeout(gpointer data)
{
    (void)data;
    remember_timer=0;
    if (current && g_array_index(layouts, Layout, current).available)
    {
        preferred=current;
        save_layout();
    }
    return G_SOURCE_REMOVE;
}

/* Update the indicator and restart dwell timing only when the actual layout changes. */
static void show_layout(int index)
{
    startup_layout=0;
    current=index;
    if (remember_timer) g_source_remove(remember_timer);
    remember_timer=0;
    if (preferred<0 && current) remember_timer=g_timeout_add_seconds(30, remember_timeout, NULL);
    draw_label();
    save_layout();
}

/* Apply a catalog entry without shell quoting or resetting unrelated XKB options. */
static gboolean apply_layout(int index)
{
    Layout *layout=&g_array_index(layouts, Layout, index);
    if (!layout->available) return FALSE;
    char *argv[]={"setxkbmap", "-layout", layout->code, "-variant", "", NULL};
    int status;
    GError *error=NULL;
    gboolean ok=g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, &error);
    if (ok) ok=g_spawn_check_wait_status(status, &error);
    if (!ok)
    {
        g_warning("Cannot select %s: %s", layout->code, error->message);
        g_clear_error(&error);
        return FALSE;
    }
    return TRUE;
}

/* Save an explicit layout change and remember a non-English menu choice. */
static gboolean select_layout(int index, gboolean remember)
{
    if (!apply_layout(index)) return FALSE;
    if (remember && index) preferred=index;
    show_layout(index);
    return TRUE;
}

/* Follow XKB changes made outside this applet, including the active group. */
static void read_layout(void)
{
    Atom type;
    int format;
    unsigned long count, remaining;
    unsigned char *data=NULL;
    if (XGetWindowProperty(display, DefaultRootWindow(display), rules_atom, 0, 1024, False,
                           XA_STRING, &type, &format, &count, &remaining, &data)!=Success || !data) return;
    char *field=(char *)data, *end=field+count;
    for (int i=0; i<2 && field<end; i++) field+=strnlen(field, end-field)+1;
    if (field<end && memchr(field, 0, end-field))
    {
        char **groups=g_strsplit(field, ",", -1);
        XkbStateRec state;
        if (XkbGetState(display, XkbUseCoreKbd, &state)==Success && state.group<g_strv_length(groups))
        {
            int index=find_layout(groups[state.group]);
            if (index>=0 && index!=current) show_layout(index);
        }
        g_strfreev(groups);
    }
    XFree(data);
}

/* Recognize complete layout chords without stealing extended application shortcuts. */
static void key_event(XIRawEvent *event)
{
    if (event->detail<8 || event->detail>=256) return;
    const unsigned int space_key=1u<<8;
    gboolean press=event->evtype==XI_RawKeyPress, other=FALSE;
    pressed[event->detail]=press;
    unsigned int held=0;
    for (int key=8; key<256; key++)
    {
        if (!pressed[key]) continue;
        KeySym symbol=XkbKeycodeToKeysym(display, key, 0, 0);
        if (symbol==XK_Control_L || symbol==XK_Control_R) held|=ControlMask;
        else if (symbol==XK_Shift_L || symbol==XK_Shift_R) held|=ShiftMask;
        /* AltGr remains a character modifier, not an Alt+Shift shortcut. */
        else if (symbol==XK_Alt_L || symbol==XK_Alt_R) held|=Mod1Mask;
        else if (symbol==XK_Super_L || symbol==XK_Super_R) held|=Mod4Mask;
        else if (symbol==XK_space) held|=space_key;
        else other=TRUE;
    }
    gboolean switch_keys=held==(ControlMask|ShiftMask) || held==(Mod1Mask|ShiftMask) || held==(Mod4Mask|space_key);
    gboolean single_key=(held&(held-1))==0;
    if (other || (!single_key && !switch_keys)) cancelled=TRUE;
    if (switch_keys && !cancelled) chord=TRUE;
    if (press)
    {
        KeySym symbol=XkbKeycodeToKeysym(display, event->detail, 0, 0);
        /* A lone Super press on either side can become a launcher tap. */
        gboolean lone_super=(symbol==XK_Super_L || symbol==XK_Super_R) && held==Mod4Mask;
        super_tap=lone_super && !other && !chord;
    }
    if (!held)
    {
        if (chord && !cancelled)
        {
            int next=(current+1)%layouts->len;
            if (preferred>=0) next=current ? 0 : preferred;
            else
            {
                /* Explore only the flagged layouts from the main menu. */
                while (!g_array_index(layouts, Layout, next).available || !*g_array_index(layouts, Layout, next).flag)
                    next=(next+1)%layouts->len;
            }
            select_layout(next, FALSE);
        }
        else if (super_tap && !cancelled)
            g_spawn_command_line_async("fbappselect", NULL);
        chord=super_tap=FALSE;
        cancelled=other;
    }
}

static void dock_tray(void);

/* Process selection requests, real layout changes and global modifier events without grabs. */
static gboolean x_events(GIOChannel *channel, GIOCondition condition, gpointer data)
{
    (void)channel; (void)data;
    if (condition&(G_IO_HUP|G_IO_ERR)) { gtk_main_quit(); return G_SOURCE_REMOVE; }
    while (XPending(display))
    {
        XEvent event;
        XNextEvent(display, &event);
        if (event.type==ClientMessage && event.xclient.message_type==command_atom)
        {
            char *code=XGetAtomName(display, event.xclient.data.l[0]);
            int index=find_layout(code);
            if (index>=0) select_layout(index, TRUE);
            XFree(code);
        }
        else if (event.type==ClientMessage && event.xclient.message_type==manager_atom &&
                 (Atom)event.xclient.data.l[1]==tray_selection) dock_tray();
        else if (event.type==PropertyNotify && event.xproperty.atom==rules_atom) read_layout();
        else if (event.type==GenericEvent && event.xcookie.extension==input_opcode)
        {
            if (XGetEventData(display, &event.xcookie))
            {
                if (event.xcookie.evtype==XI_RawKeyPress || event.xcookie.evtype==XI_RawKeyRelease)
                    key_event(event.xcookie.data);
                XFreeEventData(display, &event.xcookie);
            }
        }
        else if (event.type==SelectionClear) gtk_main_quit();
        else read_layout();
    }
    return G_SOURCE_CONTINUE;
}

/* Ordinary window input keeps desktop shortcuts available while the bubble is open. */
static void close_popup(void)
{
    gtk_widget_hide(popup);
}

/* A bubble selection immediately fixes the alternate and dismisses the popup. */
static void menu_select(GtkButton *button, gpointer data)
{
    (void)button;
    if (select_layout(GPOINTER_TO_INT(data), TRUE)) close_popup();
}

/* Share button padding between the flagged shortcuts and the complete layout list. */
static GtkWidget *layout_button(guint index, gboolean show_flag)
{
    Layout *layout=&g_array_index(layouts, Layout, index);
    GtkWidget *entry=gtk_button_new();
    g_object_set_data(G_OBJECT(entry), "layout-index", GUINT_TO_POINTER(index+1));
    gtk_widget_set_no_show_all(entry, !layout->available);
    gtk_button_set_relief(GTK_BUTTON(entry), GTK_RELIEF_NONE);
    GtkWidget *row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_container_add(GTK_CONTAINER(entry), row);
    if (show_flag)
        gtk_box_pack_start(GTK_BOX(row), gtk_image_new_from_file(layout->flag), FALSE, FALSE, 0);
    GtkWidget *name=gtk_label_new(layout->name);
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_pack_start(GTK_BOX(row), name, TRUE, TRUE, 0);
    g_signal_connect(entry, "clicked", G_CALLBACK(menu_select), GINT_TO_POINTER(index));
    return entry;
}

/* Sort only the complete menu, preserving the shortcut cycle and saved layout indexes. */
static gint compare_layout_names(gconstpointer first, gconstpointer second)
{
    return g_utf8_collate(g_array_index(layouts, Layout, GPOINTER_TO_UINT(first)).name,
                         g_array_index(layouts, Layout, GPOINTER_TO_UINT(second)).name);
}

/* Open every available layout without dismissing the tray popup. */
static void show_all_layouts(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    gtk_stack_set_visible_child_name(GTK_STACK(pages), "all");
}

/* Fit each menu page to the tray's monitor and keep the arrow over its text. */
static void position_popup(void)
{
    int x, y;
    GtkAllocation anchor;
    gtk_widget_get_allocation(tray, &anchor);
    gdk_window_get_origin(gtk_widget_get_window(tray), &x, &y);
    GdkMonitor *monitor=gdk_display_get_monitor_at_window(gtk_widget_get_display(tray), gtk_widget_get_window(tray));
    GdkRectangle area;
    gdk_monitor_get_geometry(monitor, &area);
    GtkRequisition natural;
    gtk_widget_get_preferred_size(pages, NULL, &natural);
    int width=natural.width+24, height=natural.height+36;
    arrow_bottom=y-area.y>=height;
    gtk_widget_set_margin_top(body, arrow_bottom ? 12 : 24);
    gtk_widget_set_margin_bottom(body, arrow_bottom ? 24 : 12);
    int left=CLAMP(x+anchor.width/2-width/2, area.x, MAX(area.x, area.x+area.width-width));
    int top=arrow_bottom ? y-height : y+anchor.height;
    arrow_x=CLAMP(x+anchor.width/2-left, 20, width-20);
    gtk_window_resize(GTK_WINDOW(popup), width, height);
    gtk_window_move(GTK_WINDOW(popup), left, top);
    gtk_widget_queue_draw(popup);
}

/* Hide unsupported entries without replacing widgets or invalidating callback indexes. */
static void update_font_buttons(GtkWidget *widget, gpointer data)
{
    (void)data;
    guint index=GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(widget), "layout-index"));
    if (index)
    {
        gboolean available=g_array_index(layouts, Layout, index-1).available;
        gtk_widget_set_no_show_all(widget, !available);
        gtk_widget_set_visible(widget, available);
    }
    if (GTK_IS_CONTAINER(widget)) gtk_container_foreach(GTK_CONTAINER(widget), update_font_buttons, NULL);
}

/* Apply font results on GTK's thread and finish any pending startup selection. */
static void fonts_checked(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)data;
    char *output=NULL;
    GError *error=NULL;
    gboolean ok=g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result, &output, NULL, &error);
    if (ok && g_subprocess_get_successful(G_SUBPROCESS(source)))
    {
        if (startup_layout) read_layout();
        char **codes=g_strsplit(output, "\n", -1);
        for (guint i=0; i<layouts->len; i++)
        {
            Layout *layout=&g_array_index(layouts, Layout, i);
            layout->available=g_strv_contains((const char *const *)codes, layout->code);
        }
        g_strfreev(codes);
        if (startup_layout && apply_layout(startup_layout))
        {
            current=startup_layout;
            draw_label();
        }
        if (preferred>=0 && !g_array_index(layouts, Layout, preferred).available)
        {
            preferred=-1;
            save_layout();
        }
        if (popup)
        {
            update_font_buttons(popup, NULL);
            if (gtk_widget_get_visible(popup)) position_popup();
        }
    }
    else g_warning("Cannot check keyboard fonts: %s", error ? error->message : "worker failed");
    startup_layout=0;
    g_clear_error(&error);
    g_free(output);
    g_clear_object(&font_process);
}

/* Start after initial GTK events; nice and idle I/O keep font work out of startup's way. */
static gboolean start_font_filter(gpointer data)
{
    (void)data;
    char *executable=g_file_read_link("/proc/self/exe", NULL);
    GError *error=NULL;
    font_process=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error,
                                  "nice", "-n", "19", "ionice", "-c", "3", executable, "--font-layouts", NULL);
    g_free(executable);
    if (font_process) g_subprocess_communicate_utf8_async(font_process, NULL, NULL, fonts_checked, NULL);
    else { g_warning("Cannot start keyboard font check: %s", error->message); g_clear_error(&error); }
    return G_SOURCE_REMOVE;
}

/* Model-button navigation can change the bubble's natural width and height. */
static void page_changed(GObject *object, GParamSpec *spec, gpointer data)
{
    (void)object; (void)spec; (void)data;
    if (gtk_widget_get_visible(popup)) position_popup();
}

/* Render the theme's rounded popover body and a matching triangular tail. */
static gboolean bubble_draw(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    (void)data;
    int width=gtk_widget_get_allocated_width(widget), height=gtk_widget_get_allocated_height(widget);
    int top=arrow_bottom ? 0 : 12, edge=arrow_bottom ? height-12 : 12;
    int tip=arrow_bottom ? height-1 : 1;
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    gtk_render_background(bubble_style, cr, 0, top, width, height-12);
    /* Leave the body outline open where the tail joins it. */
    gtk_render_frame_gap(bubble_style, cr, 0, top, width, height-12,
                         arrow_bottom ? GTK_POS_BOTTOM : GTK_POS_TOP, arrow_x-10, arrow_x+10);
    GdkRGBA background, border;
    gtk_style_context_get_background_color(bubble_style, GTK_STATE_FLAG_NORMAL, &background);
    gtk_style_context_get_border_color(bubble_style, GTK_STATE_FLAG_NORMAL, &border);
    cairo_move_to(cr, arrow_x-10, edge);
    cairo_line_to(cr, arrow_x, tip);
    cairo_line_to(cr, arrow_x+10, edge);
    cairo_close_path(cr);
    gdk_cairo_set_source_rgba(cr, &background);
    cairo_fill(cr);
    cairo_move_to(cr, arrow_x-10, edge);
    cairo_line_to(cr, arrow_x, tip);
    cairo_line_to(cr, arrow_x+10, edge);
    gdk_cairo_set_source_rgba(cr, &border);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    cairo_restore(cr);
    return FALSE;
}

/* A click into another window dismisses the bubble without consuming that click. */
static gboolean popup_focus_out(GtkWidget *widget, GdkEventFocus *event, gpointer data)
{
    (void)event; (void)data;
    gtk_widget_hide(widget);
    return FALSE;
}

/* Escape dismisses the bubble without changing the selected keyboard. */
static gboolean popup_key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
    (void)widget; (void)data;
    if (event->keyval!=GDK_KEY_Escape) return FALSE;
    close_popup();
    return TRUE;
}

/* Anchor the bubble above or below the native tray widget on either mouse button. */
static gboolean popup_menu(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    (void)widget; (void)data;
    if (event->type!=GDK_BUTTON_PRESS || (event->button!=1 && event->button!=3)) return FALSE;
    if (gtk_widget_get_visible(popup)) {close_popup();return TRUE;}
    gtk_stack_set_visible_child_name(GTK_STACK(pages), "main");
    gtk_widget_show(popup);
    /* GTK restores a reused popup's old position on show; anchor it afterward. */
    position_popup();
    gtk_window_present(GTK_WINDOW(popup));
    gtk_widget_child_focus(pages, GTK_DIR_TAB_FORWARD);
    return TRUE;
}

/* Recreate the embedded widget when the panel's tray manager is replaced. */
static void tray_destroyed(GtkWidget *widget, gpointer data)
{
    (void)widget; (void)data;
    if (popup) { close_popup(); gtk_widget_destroy(popup); }
    g_clear_object(&bubble_style);
    tray=label=popup=pages=body=NULL;
}

/* Clear the RGBA plug, leaving the panel's real background visible. */
static gboolean tray_draw(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    (void)widget; (void)data;
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    return FALSE;
}

/* Embed a real GTK label using the standard X11 tray protocol, never a scaled icon. */
static void dock_tray(void)
{
    Window manager=XGetSelectionOwner(display, tray_selection);
    if (!manager) return;
    if (!tray)
    {
        tray=gtk_plug_new(0);
        gtk_window_set_title(GTK_WINDOW(tray), "Keyboard layout");
        gtk_window_set_wmclass(GTK_WINDOW(tray), "fbkeyboard", "fbkeyboard");
        gtk_widget_set_name(tray, "slax-keyboard-tray");
        gtk_widget_set_app_paintable(tray, TRUE);
        gtk_widget_set_size_request(tray, 22, 22);
        GdkScreen *screen=gtk_widget_get_screen(tray);
        GdkVisual *visual=gdk_screen_get_rgba_visual(screen);
        Atom type;
        int format;
        unsigned long count, remaining;
        unsigned char *data=NULL;
        XGetWindowProperty(display, manager, XInternAtom(display, "_NET_SYSTEM_TRAY_VISUAL", False),
                           0, 1, False, AnyPropertyType, &type, &format, &count, &remaining, &data);
        if (data && format==32 && count==1)
            visual=gdk_x11_screen_lookup_visual(screen, *(unsigned long *)data);
        if (data) XFree(data);
        if (visual) gtk_widget_set_visual(tray, visual);
        GtkWidget *anchor=gtk_event_box_new();
        gtk_event_box_set_visible_window(GTK_EVENT_BOX(anchor), FALSE);
        gtk_widget_add_events(anchor, GDK_BUTTON_PRESS_MASK);
        label=gtk_label_new("");
        gtk_widget_set_name(label, "slax-keyboard-label");
        gtk_container_add(GTK_CONTAINER(anchor), label);
        gtk_container_add(GTK_CONTAINER(tray), anchor);
        GtkCssProvider *css=gtk_css_provider_new();
        gtk_css_provider_load_from_data(css,
            "#slax-keyboard-tray, #slax-keyboard-popup { background: transparent; border: 0; box-shadow: none; padding: 0; }"
            "#slax-keyboard-label { color: white; font: 14px Sans; padding: 0; margin: 0; }", -1, NULL);
        gtk_style_context_add_provider(gtk_widget_get_style_context(tray), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_USER+1);
        gtk_style_context_add_provider(gtk_widget_get_style_context(label), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_USER+1);

        g_signal_connect(tray, "draw", G_CALLBACK(tray_draw), NULL);
        g_signal_connect(tray, "destroy", G_CALLBACK(tray_destroyed), NULL);
        g_signal_connect(anchor, "button-press-event", G_CALLBACK(popup_menu), NULL);
        popup=gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_title(GTK_WINDOW(popup), "Keyboard layouts");
        gtk_window_set_role(GTK_WINDOW(popup), "slax-keyboard-popup");
        gtk_window_set_decorated(GTK_WINDOW(popup), FALSE);
        gtk_window_set_skip_taskbar_hint(GTK_WINDOW(popup), TRUE);
        gtk_window_set_skip_pager_hint(GTK_WINDOW(popup), TRUE);
        gtk_window_set_keep_above(GTK_WINDOW(popup), TRUE);
        gtk_window_set_type_hint(GTK_WINDOW(popup), GDK_WINDOW_TYPE_HINT_UTILITY);
        gtk_widget_set_name(popup, "slax-keyboard-popup");
        gtk_widget_set_app_paintable(popup, TRUE);
        GdkVisual *rgba=gdk_screen_get_rgba_visual(screen);
        if (rgba) gtk_widget_set_visual(popup, rgba);
        gtk_style_context_add_provider(gtk_widget_get_style_context(popup), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_USER+1);
        g_object_unref(css);
        GtkWidgetPath *path=gtk_widget_path_new();
        gtk_widget_path_append_type(path, GTK_TYPE_POPOVER);
        gtk_widget_path_iter_set_object_name(path, -1, "popover");
        bubble_style=gtk_style_context_new();
        gtk_style_context_set_path(bubble_style, path);
        gtk_style_context_set_screen(bubble_style, screen);
        gtk_style_context_add_class(bubble_style, GTK_STYLE_CLASS_BACKGROUND);
        gtk_widget_path_unref(path);
        g_signal_connect(popup, "draw", G_CALLBACK(bubble_draw), NULL);
        g_signal_connect(popup, "focus-out-event", G_CALLBACK(popup_focus_out), NULL);
        g_signal_connect(popup, "key-press-event", G_CALLBACK(popup_key), NULL);
        gtk_widget_add_events(popup, GDK_BUTTON_PRESS_MASK|GDK_KEY_PRESS_MASK);
        body=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_margin_start(body, 12);
        gtk_widget_set_margin_end(body, 12);
        gtk_container_add(GTK_CONTAINER(popup), body);
        pages=gtk_stack_new();
        gtk_stack_set_homogeneous(GTK_STACK(pages), FALSE);
        GtkWidget *main=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *all=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *all_page=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *scroll=gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 420);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
        gtk_container_add(GTK_CONTAINER(scroll), all);
        gtk_stack_add_named(GTK_STACK(pages), main, "main");
        gtk_stack_add_named(GTK_STACK(pages), all_page, "all");
        gtk_container_add(GTK_CONTAINER(body), pages);
        g_signal_connect(pages, "notify::visible-child", G_CALLBACK(page_changed), NULL);
        GtkWidget *back=gtk_model_button_new();
        g_object_set(back, "text", "Keyboard layout", "menu-name", "main", "inverted", TRUE, NULL);
        gtk_box_pack_start(GTK_BOX(all_page), back, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(all_page), scroll, TRUE, TRUE, 0);
        GList *sorted=NULL;
        for (guint i=0; i<layouts->len; i++)
        {
            Layout *layout=&g_array_index(layouts, Layout, i);
            if (*layout->flag)
                gtk_box_pack_start(GTK_BOX(main), layout_button(i, TRUE), FALSE, FALSE, 0);
            sorted=g_list_prepend(sorted, GUINT_TO_POINTER(i));
        }
        sorted=g_list_sort(sorted, compare_layout_names);
        for (GList *item=sorted; item; item=item->next)
            gtk_box_pack_start(GTK_BOX(all), layout_button(GPOINTER_TO_UINT(item->data), FALSE), FALSE, FALSE, 0);
        g_list_free(sorted);
        GtkWidget *more=gtk_button_new();
        gtk_button_set_relief(GTK_BUTTON(more), GTK_RELIEF_NONE);
        GtkWidget *more_row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *more_label=gtk_label_new("Show all");
        gtk_label_set_xalign(GTK_LABEL(more_label), 0);
        gtk_box_pack_start(GTK_BOX(more_row), more_label, TRUE, TRUE, 0);
        gtk_box_pack_end(GTK_BOX(more_row), gtk_image_new_from_icon_name("go-next-symbolic", GTK_ICON_SIZE_MENU), FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(more), more_row);
        g_signal_connect(more, "clicked", G_CALLBACK(show_all_layouts), NULL);
        gtk_box_pack_start(GTK_BOX(main), more, FALSE, FALSE, 0);
        gtk_widget_show_all(body);
        draw_label();
        gtk_widget_show_all(tray);
    }
    XEvent event={0};
    event.xclient.type=ClientMessage;
    event.xclient.window=manager;
    event.xclient.message_type=XInternAtom(display, "_NET_SYSTEM_TRAY_OPCODE", False);
    event.xclient.format=32;
    event.xclient.data.l[0]=CurrentTime;
    event.xclient.data.l[1]=0;
    event.xclient.data.l[2]=gdk_x11_window_get_xid(gtk_widget_get_window(tray));
    XSendEvent(display, manager, False, NoEventMask, &event);
    XFlush(display);
}

/* Run one tray per X screen, or send a canonical selection to that tray. */
int main(int argc, char **argv)
{
    load_layouts();
    if (argc==2 && !strcmp(argv[1], "--font-layouts"))
    {
        check_layout_fonts();
        for (guint i=0; i<layouts->len; i++)
            if (g_array_index(layouts, Layout, i).available) puts(g_array_index(layouts, Layout, i).code);
        return 0;
    }
    display=XOpenDisplay(NULL);
    if (!display) { g_printerr("Cannot open X display.\n"); return 1; }
    char *selection_name=g_strdup_printf("_SLAX_KEYBOARD_S%d", DefaultScreen(display));
    Atom selection=XInternAtom(display, selection_name, False);
    g_free(selection_name);
    command_atom=XInternAtom(display, "_SLAX_KEYBOARD_SELECT", False);
    Window owner=XGetSelectionOwner(display, selection);
    if (argc==3 && !strcmp(argv[1], "--select"))
    {
        check_layout_fonts();
        if (find_layout(argv[2])<0 || !owner) { g_printerr("Unknown layout or keyboard tray is not running.\n"); return 1; }
        XEvent event={0};
        event.xclient.type=ClientMessage;
        event.xclient.window=owner;
        event.xclient.message_type=command_atom;
        event.xclient.format=32;
        event.xclient.data.l[0]=XInternAtom(display, argv[2], False);
        XSendEvent(display, owner, False, NoEventMask, &event);
        XSync(display, False);
        XCloseDisplay(display);
        return 0;
    }
    if (argc!=1) { g_printerr("Usage: fbkeyboard [--select LAYOUT]\n"); return 1; }
    if (owner) return 0;
    gtk_init(&argc, &argv);
    window=XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 1, 1, 0, 0, 0);
    XSetSelectionOwner(display, selection, window, CurrentTime);
    char *config_dir=g_build_filename(g_get_user_config_dir(), "slax", NULL);
    g_mkdir_with_parents(config_dir, 0700);
    saved_path=g_build_filename(config_dir, "keyboard", NULL);
    g_free(config_dir);
    char *saved=NULL;
    int saved_layout=-1;
    if (g_file_get_contents(saved_path, &saved, NULL, NULL))
    {
        char **codes=g_strsplit(saved, "\n", 3);
        if (codes[0]) saved_layout=find_layout(codes[0]);
        if (codes[0] && codes[1]) preferred=find_layout(codes[1]);
        if (!preferred) preferred=-1;
        g_strfreev(codes);
        g_free(saved);
    }
    /* A saved US layout alone is the automatic default. */
    if (saved_layout==0 && preferred<0) saved_layout=-1;
    if (saved_layout<0) saved_layout=preferred;
    if (saved_layout>=0)
    {
        if (!select_layout(saved_layout, FALSE)) return 1;
    }
    else
    {
        startup_layout=configured_layout();
        if (!apply_layout(0)) return 1;
    }
    rules_atom=XInternAtom(display, "_XKB_RULES_NAMES", False);
    XSelectInput(display, DefaultRootWindow(display), PropertyChangeMask|StructureNotifyMask);
    char *tray_name=g_strdup_printf("_NET_SYSTEM_TRAY_S%d", DefaultScreen(display));
    tray_selection=XInternAtom(display, tray_name, False);
    g_free(tray_name);
    manager_atom=XInternAtom(display, "MANAGER", False);
    dock_tray();
    XkbSelectEventDetails(display, XkbUseCoreKbd, XkbStateNotify, XkbGroupStateMask, XkbGroupStateMask);
    /* XI 2.1 keeps modifier events flowing while a popup owns the keyboard. */
    int event, error, major=2, minor=1;
    if (!XQueryExtension(display, "XInputExtension", &input_opcode, &event, &error) ||
        XIQueryVersion(display, &major, &minor)!=Success) return 1;
    unsigned char mask[XIMaskLen(XI_RawKeyRelease)]={0};
    XISetMask(mask, XI_RawKeyPress);
    XISetMask(mask, XI_RawKeyRelease);
    XIEventMask events={XIAllMasterDevices, sizeof(mask), mask};
    XISelectEvents(display, DefaultRootWindow(display), &events, 1);
    char keys[32];
    XQueryKeymap(display, keys);
    for (int key=0; key<256; key++) pressed[key]=(keys[key/8]&(1<<(key%8)))!=0;
    GIOChannel *channel=g_io_channel_unix_new(ConnectionNumber(display));
    g_io_add_watch(channel, G_IO_IN|G_IO_HUP|G_IO_ERR, x_events, NULL);
    x_events(channel, G_IO_IN, NULL);
    g_idle_add(start_font_filter, NULL);
    gtk_main();
    if (font_process) { g_subprocess_force_exit(font_process); g_clear_object(&font_process); }
    XCloseDisplay(display);
    return 0;
}
