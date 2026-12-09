/* Shared layout and input method selector for the tray and greeter. */
#include "fbkeyboard.h"
#include "cjk/mode.h"
#include <gtk/gtkx.h>
#include <gdk/gdkx.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/XInput2.h>
#include <X11/keysym.h>
#include <fontconfig/fontconfig.h>
#include <xkbcommon/xkbcommon.h>
#include <stdio.h>
#include <string.h>

#ifndef FBKEYBOARD_PROGRAM
#define FBKEYBOARD_PROGRAM "/usr/bin/fbkeyboard"
#endif

#ifndef FBKEYBOARD_LANGUAGES
#define FBKEYBOARD_LANGUAGES "/usr/share/slax/greeter/languages.tsv"
#endif

#ifndef FBKEYBOARD_MENU
#define FBKEYBOARD_MENU "/usr/share/slax/keyboard-menu.ini"
#endif

enum { MAX_LAYOUT_CHOICES=4 };
typedef struct { char *locale, *code; gboolean available; GtkWidget *entry, *check; } Layout;
static GArray *layouts;
static Layout *language, *startup_layout, *last_layout;
static GKeyFile *menu_labels;
static Display *display;
static Atom command_atom, rules_atom;
static GtkWidget *tray, *label, *popup, *body, *items;
static GtkWidget *methods, *method_checks[MODE_COUNT];
static Atom tray_selection, manager_atom, method_atom, method_selection;
static int selection_event=-1, input_opcode;
static enum Mode mode, pending_mode;
static gboolean method_ready, pending_language, greeter, fonts_ready, direct_indicator;
static GtkStyleContext *bubble_style;
static int arrow_x;
static gboolean arrow_bottom;
static gboolean pressed[256], chord, cancelled, super_tap;
static char *current_layout;
static GSubprocess *font_process;

/* Find a sign-in language, using the catalog's English entry as the default. */
static Layout *find_language(const char *locale)
{
    if (locale)
    {
        size_t length=strcspn(locale, ".@");
        for (guint i=0; i<layouts->len; i++)
        {
            Layout *entry=&g_array_index(layouts, Layout, i);
            if (strlen(entry->locale)==length && !strncmp(entry->locale, locale, length)) return entry;
        }
    }
    return &g_array_index(layouts, Layout, 0);
}

/* Offer the extra direct layouts in an English desktop session. */
static guint layout_choices(Layout *session, Layout *choices[MAX_LAYOUT_CHOICES])
{
    choices[0]=&g_array_index(layouts, Layout, 0);
    if (session==choices[0] && !greeter)
    {
        choices[1]=find_language("de_DE");
        choices[2]=find_language("fr_FR");
        choices[3]=find_language("es_ES");
        return MAX_LAYOUT_CHOICES;
    }
    if (session==choices[0] || locale_mode(session->locale)!=DIRECT) return 1;
    choices[1]=session;
    return 2;
}

/* Restrict explicit selections to the same layouts as the tray. */
static Layout *layout_choice(Layout *session, const char *code)
{
    Layout *choices[MAX_LAYOUT_CHOICES];
    guint count=layout_choices(session, choices);
    for (guint i=0; i<count; i++)
        if (!strcmp(code, choices[i]->code)) return choices[i];
    return NULL;
}

#ifndef FBKEYBOARD_EMBEDDED
/* Xsession exports the locale selected at sign-in to the tray and its callers. */
static const char *session_locale(void)
{
    const char *locale=g_getenv("GDM_LANG");
    return locale && *locale ? locale : g_getenv("LANG");
}
#endif

#ifndef FBKEYBOARD_EMBEDDED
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
#endif

/* Share the sign-in language list and its direct keyboard mappings. */
static void load_layouts(void)
{
    layouts=g_array_new(FALSE, FALSE, sizeof(Layout));
    g_autofree char *contents=NULL;
    g_autoptr(GError) error=NULL;
    if (!g_file_get_contents(FBKEYBOARD_LANGUAGES, &contents, NULL, &error))
        g_error("%s", error->message);
    g_auto(GStrv) lines=g_strsplit(contents, "\n", -1);
    for (char **line=lines; *line; line++)
    {
        if (!**line || **line=='#') continue;
        g_auto(GStrv) fields=g_strsplit(*line, "\t", -1);
        if (g_strv_length(fields)!=6) g_error("Invalid sign-in language catalog.");
        Layout entry={.locale=g_strdup(fields[0]), .code=g_strdup(fields[4]), .available=TRUE};
        g_array_append_val(layouts, entry);
    }
}

/* Use the same abbreviation in the tray and its menu. */
static char *layout_abbreviation(const char *code)
{
    return !strcmp(code, "us") ? g_strdup("EN") : g_ascii_strup(code, 2);
}

/* Keep the tray text and checkmarks synchronized with the active input. */
static void draw_label(void)
{
    if (!label) return;
    gboolean direct=mode==DIRECT || direct_indicator;
    g_autofree char *code=layout_abbreviation(current_layout);
    gtk_label_set_text(GTK_LABEL(label), direct ? code : input_methods[mode].label);
    for (guint i=0; i<layouts->len; i++)
    {
        Layout *entry=&g_array_index(layouts, Layout, i);
        if (!entry->entry) continue;
        gboolean visible=i==0 || (fonts_ready && entry->available);
        gtk_widget_set_no_show_all(entry->entry, !visible);
        gtk_widget_set_visible(entry->entry, visible);
        gtk_widget_set_opacity(entry->check, direct && !strcmp(current_layout, entry->code));
    }
    if (methods)
    {
        gtk_widget_set_no_show_all(methods, !method_ready);
        gtk_widget_set_visible(methods, method_ready);
        for (enum Mode item=JAPANESE; item<MODE_COUNT; item++)
            gtk_widget_set_opacity(method_checks[item], mode==item);
    }
}

/* Report the physical map while a masked field has focus. */
void fbkeyboard_show_direct(gboolean direct)
{
    direct_indicator=direct;
    draw_label();
}

/* Keep menu text in the sign-in language when the active keyboard changes. */
static char *menu_text(const char *key)
{
    char *text=g_key_file_get_string(menu_labels, language->locale, key, NULL);
    return text ? text : g_key_file_get_string(menu_labels, "en_US", key, NULL);
}

/* Name the local keyboard in the session language and the English choices by code. */
static const char *layout_menu_key(const Layout *entry)
{
    if (!strcmp(entry->code, "us")) return "english";
    return entry==language ? "keyboard" : entry->code;
}

/* Keep the indicator's tooltip clear of its open menu. */
static gboolean keyboard_tooltip(GtkWidget *widget, int x, int y, gboolean keyboard, GtkTooltip *tip, gpointer data)
{
    (void)widget; (void)x; (void)y; (void)keyboard; (void)data;
    if (popup && gtk_widget_get_visible(popup)) return FALSE;
    const char *key=NULL;
    if (mode!=DIRECT) key=input_methods[mode].translation_key;
    else
    {
        Layout *entry=layout_choice(language, current_layout);
        if (entry) key=layout_menu_key(entry);
    }
    g_autofree char *name=key ? menu_text(key) : NULL;
    gtk_tooltip_set_text(tip, name ? name : current_layout);
    return TRUE;
}

/* Change the local XIM mode or toggle the last method with MODE_COUNT. */
static void request_mode(enum Mode next, gboolean locale_changed)
{
    if (!method_ready)
    {
        if (locale_changed) { pending_mode=next; pending_language=TRUE; }
        return;
    }
    XEvent event={0};
    event.xclient.type=ClientMessage;
    event.xclient.window=DefaultRootWindow(display);
    event.xclient.message_type=method_atom;
    event.xclient.format=32;
    event.xclient.data.l[0]=next;
    event.xclient.data.l[1]=locale_changed;
    XSendEvent(display, event.xclient.window, False, PropertyChangeMask, &event);
    XFlush(display);
}

/* Trust the published mode only while its XIM selection owner exists. */
static void read_mode(void)
{
    Atom type;
    int format;
    unsigned long count, remaining;
    unsigned char *data=NULL;
    Window owner=XGetSelectionOwner(display, method_selection);
    int status=XGetWindowProperty(display, DefaultRootWindow(display), method_atom, 0, 2, False,
                                  XA_CARDINAL, &type, &format, &count, &remaining, &data);
    unsigned long *value=(unsigned long *)data;
    gboolean published=status==Success && type==XA_CARDINAL && format==32 && count==2;
    method_ready=owner && published && !remaining && value[0]==owner && value[1]<MODE_COUNT;
    mode=method_ready ? value[1] : DIRECT;
    if (data) XFree(data);
    if (method_ready && pending_language)
    {
        pending_language=FALSE;
        request_mode(pending_mode, TRUE);
    }
    draw_label();
}

/* Remember the map on this display while the session is running. */
static void show_layout(const char *code)
{
    g_free(current_layout);
    current_layout=g_strdup(code);
    draw_label();
}

/* Apply a catalog entry without shell quoting or resetting unrelated XKB options. */
static gboolean apply_layout(Layout *entry)
{
    if (!entry->available) return FALSE;
    char *argv[]={"setxkbmap", "-layout", entry->code, "-variant", "", NULL};
    int status;
    g_autoptr(GError) error=NULL;
    gboolean ok=g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &status, &error);
    if (ok) ok=g_spawn_check_wait_status(status, &error);
    if (!ok) { g_warning("Cannot select %s: %s", entry->code, error->message); return FALSE; }
    show_layout(entry->code);
    return TRUE;
}

/* Remember the last direct layout selected in the session. */
static gboolean select_layout(Layout *entry)
{
    if (!apply_layout(entry)) return FALSE;
    if (strcmp(entry->code, "us")) last_layout=entry;
    startup_layout=NULL;
    request_mode(DIRECT, FALSE);
    return TRUE;
}

/* Switch between English and the sign-in language or its current CJK method. */
static void toggle_layout(void)
{
    Layout *english=&g_array_index(layouts, Layout, 0);
    if (locale_mode(language->locale)!=DIRECT)
    {
        if (method_ready && apply_layout(english)) request_mode(MODE_COUNT, FALSE);
    }
    else
    {
        Layout *alternate=language;
        if (language==english && last_layout && !greeter) alternate=last_layout;
        Layout *next=!strcmp(current_layout, "us") ? alternate : english;
        if (strcmp(current_layout, next->code)) select_layout(next);
    }
}

/* Apply the input defaults of a language explicitly chosen in the greeter. */
void fbkeyboard_set_locale(const char *locale)
{
    if (!display) return;
    language=find_language(locale);
    request_mode(locale_mode(language->locale), TRUE);
    Layout *entry=language;
    if (!entry->available || !fonts_ready) entry=&g_array_index(layouts, Layout, 0);
    if (strcmp(current_layout, entry->code)) apply_layout(entry);
    startup_layout=fonts_ready ? NULL : language;
}

/* Follow external XKB changes, including changes to the active group. */
static void read_layout(void)
{
    Atom type;
    int format;
    unsigned long count, remaining;
    unsigned char *data=NULL;
    if (XGetWindowProperty(display, DefaultRootWindow(display), rules_atom, 0, 1024, False,
                           XA_STRING, &type, &format, &count, &remaining, &data)!=Success || !data) return;
    char *field=(char *)data, *end=field+count;
    for (int i=0; i<2 && field<end; i++)
    {
        char *separator=memchr(field, 0, end-field);
        field=separator ? separator+1 : end;
    }
    if (field<end && memchr(field, 0, end-field))
    {
        g_auto(GStrv) groups=g_strsplit(field, ",", -1);
        XkbStateRec state;
        if (XkbGetState(display, XkbUseCoreKbd, &state)==Success && state.group<g_strv_length(groups) &&
            strcmp(current_layout, groups[state.group]))
        {
            startup_layout=NULL;
            show_layout(groups[state.group]);
        }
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
    gboolean switch_keys=held==(ControlMask|ShiftMask) || held==(Mod1Mask|ShiftMask);
    if (!greeter && held==(Mod4Mask|space_key)) switch_keys=TRUE;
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
        if (chord && !cancelled) toggle_layout();
        else if (!greeter && super_tap && !cancelled)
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
        if (event.type==PropertyNotify && event.xproperty.atom==method_atom) read_mode();
        else if (event.type==selection_event) read_mode();
        else if (event.type==ClientMessage && event.xclient.message_type==command_atom)
        {
            char *code=XGetAtomName(display, event.xclient.data.l[0]);
            Layout *entry=code ? layout_choice(language, code) : NULL;
            if (entry) select_layout(entry);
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

/* A layout choice returns to direct typing and dismisses the bubble. */
static void menu_select(GtkButton *button, gpointer data)
{
    (void)button;
    if (select_layout(data)) close_popup();
}

/* Start the chosen CJK method with the standard US key positions. */
static void method_select(GtkButton *button, gpointer data)
{
    (void)button;
    if (!method_ready || !apply_layout(&g_array_index(layouts, Layout, 0))) return;
    request_mode(GPOINTER_TO_INT(data), FALSE);
    close_popup();
}

/* Fit the menu to the tray's monitor and keep the arrow over its text. */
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
    gtk_widget_get_preferred_size(items, NULL, &natural);
    int width=natural.width+24, height=natural.height+36;
    int above=y-area.y, below=area.y+area.height-y-anchor.height;
    arrow_bottom=above>=height || above>=below;
    gtk_widget_set_margin_top(body, arrow_bottom ? 12 : 24);
    gtk_widget_set_margin_bottom(body, arrow_bottom ? 24 : 12);
    int left=CLAMP(x+anchor.width/2-width/2, area.x, MAX(area.x, area.x+area.width-width));
    int top=CLAMP(arrow_bottom ? y-height : y+anchor.height, area.y, MAX(area.y, area.y+area.height-height));
    arrow_x=CLAMP(x+anchor.width/2-left, 20, width-20);
    gtk_window_resize(GTK_WINDOW(popup), width, height);
    gtk_window_move(GTK_WINDOW(popup), left, top);
    gtk_widget_queue_draw(popup);
}

/* Apply the font results on GTK's thread and finish any pending startup selection. */
static void fonts_checked(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)data;
    g_autofree char *output=NULL;
    g_autoptr(GError) error=NULL;
    gboolean ok=g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result, &output, NULL, &error);
    fonts_ready=TRUE;
    if (ok && g_subprocess_get_successful(G_SUBPROCESS(source)))
    {
        if (startup_layout) read_layout();
        g_auto(GStrv) codes=g_strsplit(output, "\n", -1);
        for (guint i=0; i<layouts->len; i++)
        {
            Layout *entry=&g_array_index(layouts, Layout, i);
            entry->available=i==0 || g_strv_contains((const char *const *)codes, entry->code);
        }
        if (startup_layout && strcmp(current_layout, startup_layout->code)) apply_layout(startup_layout);
    }
    else g_warning("Cannot check keyboard fonts: %s", error ? error->message : "worker failed");
    startup_layout=NULL;
    draw_label();
    if (popup && gtk_widget_get_visible(popup)) position_popup();
    g_clear_object(&font_process);
}

/* Start after initial GTK events; nice and idle I/O keep font work out of startup's way. */
static gboolean start_font_filter(gpointer data)
{
    (void)data;
    char *executable=greeter ? g_strdup(FBKEYBOARD_PROGRAM) : g_file_read_link("/proc/self/exe", NULL);
    GError *error=NULL;
    font_process=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error,
                                  "nice", "-n", "19", "ionice", "-c", "3", executable, "--font-layouts", NULL);
    g_free(executable);
    if (font_process) g_subprocess_communicate_utf8_async(font_process, NULL, NULL, fonts_checked, NULL);
    else { g_warning("Cannot start keyboard font check: %s", error->message); g_clear_error(&error); }
    return G_SOURCE_REMOVE;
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

/* Open the panel's keyboard selector on either mouse button. */
static gboolean popup_menu(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    (void)widget; (void)data;
    if (event->type!=GDK_BUTTON_PRESS || (event->button!=1 && event->button!=3)) return FALSE;
    if (gtk_widget_get_visible(popup)) { close_popup(); return TRUE; }
    read_mode();
    gtk_widget_show(popup);
    /* GTK restores a reused popup's old position on show; anchor it afterward. */
    position_popup();
    gtk_window_present(GTK_WINDOW(popup));
    gtk_widget_child_focus(items, GTK_DIR_TAB_FORWARD);
    return TRUE;
}

/* Recreate the embedded widget when the panel's tray manager is replaced. */
static void tray_destroyed(GtkWidget *widget, gpointer data)
{
    (void)widget; (void)data;
    if (popup) gtk_widget_destroy(popup);
    g_clear_object(&bubble_style);
    tray=label=popup=body=items=methods=NULL;
    for (guint i=0; i<layouts->len; i++)
    {
        Layout *entry=&g_array_index(layouts, Layout, i);
        entry->entry=entry->check=NULL;
    }
    memset(method_checks, 0, sizeof(method_checks));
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

/* Reserve a checkmark column so the labels stay aligned. */
static GtkWidget *choice_button(const char *code, const char *key, GtkWidget **check)
{
    GtkWidget *button=gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
    GtkWidget *row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_autofree char *name=menu_text(key);
    g_autofree char *text=g_strdup_printf("%s - %s", code, name);
    GtkWidget *caption=gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    *check=gtk_label_new("✓");
    gtk_box_pack_start(GTK_BOX(row), caption, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(row), *check, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(button), row);
    return button;
}

/* Offer the sign-in language and English, with the related CJK methods together. */
static void build_keyboard_menu(void)
{
    if (!menu_labels)
    {
        g_autoptr(GError) error=NULL;
        menu_labels=g_key_file_new();
        if (!g_key_file_load_from_file(menu_labels, FBKEYBOARD_MENU, G_KEY_FILE_NONE, &error))
            g_error("%s", error->message);
    }
    gtk_widget_set_has_tooltip(tray, TRUE);
    g_signal_connect(tray, "query-tooltip", G_CALLBACK(keyboard_tooltip), NULL);
    body=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start(body, 12);
    gtk_widget_set_margin_end(body, 12);
    gtk_container_add(GTK_CONTAINER(popup), body);
    items=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(body), items);
    Layout *choices[MAX_LAYOUT_CHOICES];
    guint count=layout_choices(language, choices);
    for (guint i=0; i<count; i++)
    {
        Layout *entry=choices[i];
        g_autofree char *code=layout_abbreviation(entry->code);
        entry->entry=choice_button(code, layout_menu_key(entry), &entry->check);
        g_signal_connect(entry->entry, "clicked", G_CALLBACK(menu_select), entry);
        gtk_box_pack_start(GTK_BOX(items), entry->entry, FALSE, FALSE, 0);
    }
    if (locale_mode(language->locale)!=DIRECT)
    {
        methods=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        for (enum Mode item=JAPANESE; item<MODE_COUNT; item++)
        {
            const InputMethod *method=&input_methods[item];
            GtkWidget *entry=choice_button(method->label, method->translation_key, &method_checks[item]);
            g_signal_connect(entry, "clicked", G_CALLBACK(method_select), GINT_TO_POINTER(item));
            gtk_box_pack_start(GTK_BOX(methods), entry, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(items), methods, FALSE, FALSE, 0);
    }
    gtk_widget_show_all(body);
    draw_label();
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
        gtk_window_set_title(GTK_WINDOW(popup), "Keyboard and input methods");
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
        build_keyboard_menu();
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

/* Start the selection logic on the display before docking or opening a popover. */
static gboolean start_keyboard(GtkWidget *anchor, const char *locale)
{
    greeter=anchor!=NULL;
    language=find_language(locale);
    startup_layout=language;
    if (!apply_layout(&g_array_index(layouts, Layout, 0))) return FALSE;
    Window root=DefaultRootWindow(display);
    rules_atom=XInternAtom(display, "_XKB_RULES_NAMES", False);
    XSelectInput(display, root, PropertyChangeMask|StructureNotifyMask);
    g_autofree char *tray_name=g_strdup_printf("_NET_SYSTEM_TRAY_S%d", DefaultScreen(display));
    if (!greeter) tray_selection=XInternAtom(display, tray_name, False);
    manager_atom=XInternAtom(display, "MANAGER", False);
    method_atom=XInternAtom(display, greeter ? SLAX_GREETER_IM_MODE : SLAX_IM_MODE, False);
    method_selection=XInternAtom(display, greeter ? "@server=" SLAX_GREETER_IME : "@server=" SLAX_IME, False);
    int event, error;
    if (XFixesQueryExtension(display, &event, &error))
    {
        selection_event=event+XFixesSelectionNotify;
        XFixesSelectSelectionInput(display, root, method_selection, XFixesSetSelectionOwnerNotifyMask|
                                   XFixesSelectionWindowDestroyNotifyMask|XFixesSelectionClientCloseNotifyMask);
    }
    read_mode();
    if (greeter)
    {
        tray=anchor;
        label=gtk_bin_get_child(GTK_BIN(tray));
        draw_label();
    }
    else dock_tray();
    XkbSelectEventDetails(display, XkbUseCoreKbd, XkbStateNotify, XkbGroupStateMask, XkbGroupStateMask);
    /* XI 2.1 keeps modifier events flowing while a popup owns the keyboard. */
    int major=2, minor=1;
    if (XQueryExtension(display, "XInputExtension", &input_opcode, &event, &error) &&
        XIQueryVersion(display, &major, &minor)==Success)
    {
        unsigned char mask[XIMaskLen(XI_RawKeyRelease)]={0};
        XISetMask(mask, XI_RawKeyPress);
        XISetMask(mask, XI_RawKeyRelease);
        XIEventMask events={XIAllMasterDevices, sizeof(mask), mask};
        XISelectEvents(display, root, &events, 1);
        char keys[32];
        XQueryKeymap(display, keys);
        for (int key=0; key<256; key++) pressed[key]=(keys[key/8]&(1<<(key%8)))!=0;
    }
    g_autoptr(GIOChannel) channel=g_io_channel_unix_new(ConnectionNumber(display));
    g_io_add_watch(channel, G_IO_IN|G_IO_HUP|G_IO_ERR, x_events, NULL);
    x_events(channel, G_IO_IN, NULL);
    g_idle_add(start_font_filter, NULL);
    return TRUE;
}

/* Attach the selector to the LightDM button without starting a tray manager. */
void fbkeyboard_start(GtkWidget *anchor, const char *locale)
{
    display=XOpenDisplay(NULL);
    if (!display) return;
    load_layouts();
    if (!start_keyboard(anchor, locale))
    {
        XCloseDisplay(display);
        display=NULL;
    }
}

#ifndef FBKEYBOARD_EMBEDDED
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
    g_autofree char *selection_name=g_strdup_printf("_SLAX_KEYBOARD_S%d", DefaultScreen(display));
    Atom selection=XInternAtom(display, selection_name, False);
    command_atom=XInternAtom(display, "_SLAX_KEYBOARD_SELECT", False);
    Window owner=XGetSelectionOwner(display, selection);
    if (argc==3 && !strcmp(argv[1], "--select"))
    {
        check_layout_fonts();
        Layout *entry=layout_choice(find_language(session_locale()), argv[2]);
        if (!entry || !entry->available || !owner) { g_printerr("This layout is unavailable in the current session.\n"); return 1; }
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
    Window window=XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 1, 1, 0, 0, 0);
    XSetSelectionOwner(display, selection, window, CurrentTime);
    if (!start_keyboard(NULL, session_locale())) return 1;
    gtk_main();
    if (font_process) { g_subprocess_force_exit(font_process); g_clear_object(&font_process); }
    g_clear_pointer(&menu_labels, g_key_file_unref);
    XCloseDisplay(display);
    return 0;
}
#endif
