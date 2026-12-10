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
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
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

#define MENU_DEFAULTS "/etc/xdg/slax/input-methods.ini"
typedef struct { char *locale, *code, *name, *native, *translated; gboolean available; GtkWidget *entry, *check; } Layout;
static GArray *layouts;
static Layout *language, *startup_layout;
static GKeyFile *menu_labels;
static Display *display;
static Atom command_atom, rules_atom;
static GtkWidget *tray, *label, *popup, *body, *items;
static GtkWidget *quick_list, *quick_scroll, *method_entries[MODE_COUNT], *method_checks[MODE_COUNT];
static GtkWidget *picker, *picker_list;
static char **menu_ids;
static const char *recent_alternate;
static GQueue input_history=G_QUEUE_INIT;
static Atom tray_selection, manager_atom, method_atom, method_selection;
static int selection_event=-1, input_opcode;
static enum Mode mode, requested_mode=MODE_COUNT, pending_mode, alternate_method;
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
            if (entry->locale && strlen(entry->locale)==length && !strncmp(entry->locale, locale, length)) return entry;
        }
    }
    return &g_array_index(layouts, Layout, 0);
}

/* A user file can override just one language, including with an empty menu. */
static gboolean load_preferences(GKeyFile *settings, const char *path, GError **error)
{
    if (g_key_file_load_from_file(settings, path, G_KEY_FILE_KEEP_COMMENTS|G_KEY_FILE_KEEP_TRANSLATIONS, error)) return TRUE;
    if (g_error_matches(*error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
    {
        g_clear_error(error);
        return TRUE;
    }
    return FALSE;
}

/* Preserve configured order and ignore extra whitespace or repeated IDs. */
static char **language_menu(GKeyFile *defaults, GKeyFile *user)
{
    GKeyFile *source=g_key_file_has_key(user, "Menus", language->locale, NULL) ? user : defaults;
    g_autofree char *value=g_key_file_get_string(source, "Menus", language->locale, NULL);
    g_auto(GStrv) fields=g_strsplit_set(value ? value : "", " \t", -1);
    GPtrArray *ids=g_ptr_array_new();
    for (char **id=fields; *id; id++)
        if (**id && !g_ptr_array_find_with_equal_func(ids, *id, g_str_equal, NULL)) g_ptr_array_add(ids, g_strdup(*id));
    g_ptr_array_add(ids, NULL);
    return (char **)g_ptr_array_free(ids, FALSE);
}

/* Merge a menu edit or selection with the latest settings from other sessions or editors. */
static GKeyFile *read_menu(const char *change, gboolean include, const char *selected, GError **error)
{
    g_autofree char *dir=g_build_filename(g_get_user_config_dir(), "slax", NULL);
    g_autofree char *path=g_build_filename(dir, "input-methods.ini", NULL);
    g_autoptr(GKeyFile) defaults=g_key_file_new(), user=g_key_file_new();
    if (!g_key_file_load_from_file(defaults, MENU_DEFAULTS, G_KEY_FILE_NONE, error)) return NULL;
    int lock=-1;
    if ((change || selected) && (g_mkdir_with_parents(dir, 0700)<0 || (lock=open(dir, O_RDONLY))<0 || flock(lock, LOCK_EX)<0))
    {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "%s: %s", dir, g_strerror(errno));
        if (lock>=0) close(lock);
        return NULL;
    }
    gboolean ok=load_preferences(user, path, error);
    gboolean save=FALSE;
    if (ok && change)
    {
        g_auto(GStrv) ids=language_menu(defaults, user);
        if (g_strv_contains((const char *const *)ids, change)!=include)
        {
            g_autoptr(GString) value=g_string_new(NULL);
            for (char **id=ids; *id; id++)
                if (strcmp(*id, change)) g_string_append_printf(value, "%s ", *id);
            if (include) g_string_append(value, change);
            g_key_file_set_string(user, "Menus", language->locale, g_strchomp(value->str));
            save=TRUE;
        }
    }
    if (ok && selected)
    {
        g_autofree char *previous=g_key_file_get_string(user, "Selected", language->locale, NULL);
        if (g_strcmp0(previous, selected))
        {
            g_key_file_set_string(user, "Selected", language->locale, selected);
            save=TRUE;
        }
    }
    if (save)
    {
        g_autofree char *contents=g_key_file_to_data(user, NULL, NULL);
        ok=g_file_set_contents_full(path, contents, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, error);
    }
    if (lock>=0) close(lock);
    if (ok)
    {
        g_strfreev(menu_ids);
        menu_ids=language_menu(defaults, user);
    }
    return ok ? g_steal_pointer(&user) : NULL;
}

/* Shared physical layouts appear only once in the full picker. */
static Layout *layout_choice(const char *code)
{
    for (guint i=0; i<layouts->len; i++)
    {
        Layout *entry=&g_array_index(layouts, Layout, i);
        if (!strcmp(code, entry->code)) return entry;
    }
    return NULL;
}

/* Return a stable catalog ID, including an explicit mode request awaiting XIM. */
static const char *active_input(void)
{
    enum Mode active=requested_mode==MODE_COUNT ? mode : requested_mode;
    if (active!=DIRECT) return input_methods[active].translation_key;
    Layout *layout=layout_choice(current_layout);
    return layout ? layout->code : NULL;
}

/* Keep the most recent use of each previously active desktop input. */
static void remember_input(const char *id)
{
    if (greeter || !id || id==g_queue_peek_head(&input_history)) return;
    g_queue_remove(&input_history, id);
    g_queue_push_head(&input_history, (gpointer)id);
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
    /* A rules file may list optional maps whose symbols are not installed. */
    xkb_context_set_log_level(context, XKB_LOG_LEVEL_CRITICAL);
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
        Layout entry={.locale=g_strdup(fields[0]), .code=g_strdup(fields[4]), .native=g_strdup(fields[2]), .available=TRUE};
        g_array_append_val(layouts, entry);
    }
#ifndef FBKEYBOARD_EMBEDDED
    /* XKB's installed rules also describe keyboards without a Slax UI translation. */
    g_autofree char *rules=NULL;
    if (!g_file_get_contents("/usr/share/X11/xkb/rules/evdev.lst", &rules, NULL, &error))
        g_error("%s", error->message);
    g_auto(GStrv) rows=g_strsplit(rules, "\n", -1);
    gboolean in_layouts=FALSE;
    for (char **row=rows; *row; row++)
    {
        char *code=g_strstrip(*row);
        if (*code=='!') { in_layouts=!strcmp(code, "! layout"); continue; }
        if (!in_layouts || !*code) continue;
        char *name=code+strcspn(code, " \t");
        if (!*name) continue;
        *name++='\0';
        Layout *existing=layout_choice(code);
        if (existing) existing->name=g_strdup(g_strstrip(name));
        else
        {
            Layout entry={.code=g_strdup(code), .name=g_strdup(g_strstrip(name)), .available=TRUE};
            g_array_append_val(layouts, entry);
        }
    }
#endif
}

/* Use the same abbreviation in the tray and its menu. */
static char *layout_abbreviation(const char *code)
{
    return !strcmp(code, "us") ? g_strdup("EN") : g_ascii_strup(code, 2);
}

/* Mark the active choice independently of pointer hover and keyboard focus. */
static void mark_current_choice(GtkWidget *button, GtkWidget *check, gboolean active)
{
    GtkStyleContext *style=gtk_widget_get_style_context(button);
    if (active) gtk_style_context_add_class(style, "selected");
    else gtk_style_context_remove_class(style, "selected");
    gtk_widget_set_opacity(check, active);
}

/* Keep the tray text and menu selection synchronized with the active input. */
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
        mark_current_choice(entry->entry, entry->check, direct && !strcmp(current_layout, entry->code));
    }
    for (enum Mode item=JAPANESE; item<MODE_COUNT; item++)
    {
        if (!method_entries[item]) continue;
        gtk_widget_set_visible(method_entries[item], method_ready);
        mark_current_choice(method_entries[item], method_checks[item], !direct && mode==item);
    }
    if (picker) gtk_list_box_invalidate_filter(GTK_LIST_BOX(picker_list));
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
        Layout *entry=layout_choice(current_layout);
        if (entry && entry->name && entry!=language)
        {
            gtk_tooltip_set_text(tip, entry->translated);
            return TRUE;
        }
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
    if (!greeter && next!=MODE_COUNT) requested_mode=next;
    XFlush(display);
}

/* IDs passed here belong to the stable XKB or XIM catalog. */
static void remember_alternate(const char *id)
{
    /* The session's default input method can start before the menu is loaded. */
    const char *primary="us";
    if (menu_ids && *menu_ids && !g_strv_contains((const char *const *)menu_ids, primary)) primary=menu_ids[0];
    if (strcmp(id, primary)) recent_alternate=id;
}

/* Trust the published mode only while its XIM selection owner exists. */
static void read_mode(void)
{
    const char *previous=active_input();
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
    if (!method_ready || mode==requested_mode) requested_mode=MODE_COUNT;
    if (!startup_layout && previous!=active_input()) remember_input(previous);
    if (mode!=DIRECT)
    {
        alternate_method=mode;
        remember_alternate(input_methods[mode].translation_key);
    }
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

/* Save an explicit desktop choice and remember the input it replaces. */
static void record_selection(const char *id, const char *previous, gboolean save)
{
    if (greeter || !save) return;
    if (g_strcmp0(id, previous)) remember_input(previous);
    g_autoptr(GError) error=NULL;
    g_autoptr(GKeyFile) preferences=read_menu(NULL, FALSE, id, &error);
    if (!preferences) g_warning("Cannot save keyboard selection: %s", error->message);
}

/* Activate direct typing and update the remembered alternate layout. */
static gboolean select_layout(Layout *entry, gboolean save)
{
    const char *previous=active_input();
    if (!apply_layout(entry)) return FALSE;
    gboolean alternate=strcmp(entry->code, "us")!=0;
    if (alternate) alternate_method=DIRECT;
    remember_alternate(entry->code);
    startup_layout=NULL;
    request_mode(DIRECT, alternate && !greeter);
    record_selection(entry->code, previous, save);
    return TRUE;
}

/* Match a stable input method ID from a menu file. */
static enum Mode method_for_id(const char *id)
{
    for (enum Mode item=JAPANESE; item<MODE_COUNT; item++)
        if (!strcmp(id, input_methods[item].translation_key)) return item;
    return DIRECT;
}

/* CJK methods always use US key positions. */
static gboolean select_method(enum Mode next, gboolean save)
{
    const char *previous=active_input();
    if (!method_ready || !apply_layout(&g_array_index(layouts, Layout, 0))) return FALSE;
    startup_layout=NULL;
    request_mode(next, FALSE);
    record_selection(input_methods[next].translation_key, previous, save);
    return TRUE;
}

/* Activate either kind of input by its menu ID. */
static gboolean select_input(const char *id, gboolean save)
{
    Layout *entry=layout_choice(id);
    if (entry) return select_layout(entry, save);
    enum Mode method=method_for_id(id);
    return method!=DIRECT && select_method(method, save);
}

/* Restore a choice only while it belongs to the current desktop menu. */
static gboolean restore_selection(void)
{
    g_autoptr(GError) error=NULL;
    g_autoptr(GKeyFile) preferences=read_menu(NULL, FALSE, NULL, &error);
    if (!preferences) { g_warning("%s", error->message); return FALSE; }
    g_autofree char *id=g_key_file_get_string(preferences, "Selected", language->locale, NULL);
    if (!id || !g_strv_contains((const char *const *)menu_ids, id)) return FALSE;
    return select_input(id, FALSE);
}

/* Prefer English and the last alternate if both still belong to the desktop menu. */
static void toggle_layout(void)
{
    Layout *english=&g_array_index(layouts, Layout, 0);
    if (!greeter && menu_ids)
    {
        const char *primary=NULL, *alternate=NULL;
        const char *recent=recent_alternate ? recent_alternate : language->code;
        const char *active=active_input();
        gboolean has_english=g_strv_contains((const char *const *)menu_ids, "us");
        for (char **id=menu_ids; *id; id++)
        {
            Layout *layout=layout_choice(*id);
            if (layout && (!layout->available || (layout!=english && !fonts_ready))) continue;
            if (!layout && (!method_ready || !method_for_id(*id))) continue;
            if (has_english ? !strcmp(*id, "us") : !primary) primary=*id;
            else if (!alternate || !strcmp(*id, recent)) alternate=*id;
        }
        const char *next=primary;
        if (primary && !g_strcmp0(active, primary)) next=alternate;
        if (next && g_strcmp0(next, active)) select_input(next, TRUE);
        return;
    }
    if (alternate_method!=DIRECT)
    {
        if (method_ready && apply_layout(english)) request_mode(MODE_COUNT, FALSE);
    }
    else
    {
        Layout *alternate=language;
        Layout *next=!strcmp(current_layout, "us") ? alternate : english;
        if (strcmp(current_layout, next->code)) select_layout(next, TRUE);
    }
}

/* Apply the input defaults of a language explicitly chosen in the greeter. */
void fbkeyboard_set_locale(const char *locale)
{
    if (!display) return;
    language=find_language(locale);
    alternate_method=locale_mode(language->locale);
    request_mode(alternate_method, TRUE);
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
            const char *previous=startup_layout ? NULL : active_input();
            startup_layout=NULL;
            show_layout(groups[state.group]);
            if (previous!=active_input()) remember_input(previous);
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
            Layout *entry=code ? layout_choice(code) : NULL;
            if (entry) select_layout(entry, TRUE);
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
    if (select_layout(data, TRUE)) close_popup();
}

/* Start the chosen CJK method with the standard US key positions. */
static void method_select(GtkButton *button, gpointer data)
{
    (void)button;
    if (select_method(GPOINTER_TO_INT(data), TRUE)) close_popup();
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
    int above=y-area.y, below=area.y+area.height-y-anchor.height;
    GtkRequisition menu;
    gtk_widget_get_preferred_size(gtk_widget_get_parent(quick_scroll), NULL, &menu);
    GtkRequisition old_list;
    gtk_widget_get_preferred_size(quick_scroll, NULL, &old_list);
    int limit=MAX(48, MAX(above, below)-36-(menu.height-old_list.height));
    GtkRequisition list;
    gtk_widget_get_preferred_size(quick_list, NULL, &list);
    /* Reserve the visible rows even on the first map, when GTK uses the minimum. */
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(quick_scroll), MIN(list.height, limit));
    GtkRequisition natural;
    gtk_widget_get_preferred_size(items, NULL, &natural);
    int width=natural.width+24, height=natural.height+36;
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
        if (startup_layout)
        {
            Layout *fallback=startup_layout;
            if ((greeter || !restore_selection()) && strcmp(current_layout, fallback->code)) apply_layout(fallback);
        }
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

/* Give the native RGBA window a transparent background before its first map. */
static void bubble_realized(GtkWidget *widget, gpointer data)
{
    (void)data;
    GdkWindow *window=gtk_widget_get_window(widget);
    if (GDK_IS_X11_WINDOW(window) && gdk_visual_get_depth(gdk_window_get_visual(window))==32)
        XSetWindowBackground(GDK_WINDOW_XDISPLAY(window), GDK_WINDOW_XID(window), 0);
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

static void refresh_quick_menu(void);

/* Open the panel's keyboard selector on either mouse button. */
static gboolean popup_menu(GtkWidget *widget, GdkEventButton *event, gpointer data)
{
    (void)widget; (void)data;
    if (event->type!=GDK_BUTTON_PRESS || (event->button!=1 && event->button!=3)) return FALSE;
    if (gtk_widget_get_visible(popup)) { close_popup(); return TRUE; }
    refresh_quick_menu();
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
    if (picker) gtk_widget_destroy(picker);
    if (popup) gtk_widget_destroy(popup);
    g_clear_object(&bubble_style);
    tray=label=popup=body=items=quick_list=quick_scroll=NULL;
    for (guint i=0; i<layouts->len; i++)
    {
        Layout *entry=&g_array_index(layouts, Layout, i);
        entry->entry=entry->check=NULL;
    }
    memset(method_checks, 0, sizeof(method_checks));
    memset(method_entries, 0, sizeof(method_entries));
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
static GtkWidget *choice_button(const char *code, const char *name, GtkWidget **check)
{
    GtkWidget *button=gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
    GtkWidget *row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_autofree char *text=g_strdup_printf("%s - %s", code, name);
    GtkWidget *caption=gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    *check=gtk_label_new("✓");
    gtk_box_pack_start(GTK_BOX(row), caption, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(row), *check, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(button), row);
    return button;
}

/* Match localized names, original XKB names, native language names and codes. */
static gboolean filter_choice(GtkListBoxRow *row, gpointer search)
{
    GObject *item=G_OBJECT(row);
    Layout *layout=g_object_get_data(item, "layout");
    GtkToggleButton *check=g_object_get_data(item, "check");
    if (layout && !gtk_toggle_button_get_active(check) && layout!=&g_array_index(layouts, Layout, 0) &&
        (!fonts_ready || !layout->available)) return FALSE;
    const char *query=gtk_entry_get_text(GTK_ENTRY(search));
    return !*query || g_str_match_string(query, g_object_get_data(item, "keywords"), TRUE);
}

/* Restore the most recent available choice, then the sign-in language's input. */
static void select_previous_input(void)
{
    for (GList *item=input_history.head; item; item=item->next)
        if (g_strv_contains((const char *const *)menu_ids, item->data) && select_input(item->data, TRUE)) return;
    enum Mode fallback=locale_mode(language->locale);
    if (fallback!=DIRECT && select_method(fallback, TRUE)) return;
    if (select_layout(language, TRUE)) return;
    select_layout(&g_array_index(layouts, Layout, 0), TRUE);
}

/* Apply menu edits, switching input when the active choice is removed or a new one is added. */
static void edit_choice(GtkToggleButton *button, gpointer data)
{
    const char *id=data;
    gboolean include=gtk_toggle_button_get_active(button);
    g_autoptr(GError) error=NULL;
    g_autoptr(GKeyFile) preferences=read_menu(id, include, NULL, &error);
    if (preferences)
    {
        if (include) select_input(id, TRUE);
        else if (!g_strcmp0(id, active_input())) select_previous_input();
        return;
    }
    g_signal_handlers_block_by_func(button, edit_choice, data);
    gtk_toggle_button_set_active(button, !include);
    g_signal_handlers_unblock_by_func(button, edit_choice, data);
    GtkWidget *message=gtk_message_dialog_new(GTK_WINDOW(picker), GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,
                                              GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", error->message);
    gtk_dialog_run(GTK_DIALOG(message));
    gtk_widget_destroy(message);
}

/* Each row can be activated by touch, mouse or keyboard. */
static void add_picker_row(Layout *layout, enum Mode method)
{
    g_autofree char *code=layout ? layout_abbreviation(layout->code) : g_strdup(input_methods[method].label);
    g_autofree char *name=layout ? g_strdup(layout->translated) :
                                   menu_text(input_methods[method].translation_key);
    GtkWidget *row=gtk_list_box_row_new(), *box=gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 7);
    GtkWidget *badge=gtk_label_new(code), *caption=gtk_label_new(name), *check=gtk_check_button_new();
    const char *id=layout ? layout->code : input_methods[method].translation_key;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), menu_ids && g_strv_contains((const char *const *)menu_ids, id));
    atk_object_set_name(gtk_widget_get_accessible(check), name);
    gtk_label_set_width_chars(GTK_LABEL(badge), 4);
    gtk_style_context_add_class(gtk_widget_get_style_context(badge), GTK_STYLE_CLASS_DIM_LABEL);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    gtk_label_set_ellipsize(GTK_LABEL(caption), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(box), badge, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), caption, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(check), box);
    gtk_container_add(GTK_CONTAINER(row), check);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    g_signal_connect(check, "toggled", G_CALLBACK(edit_choice), (gpointer)id);
    g_object_set_data(G_OBJECT(row), "layout", layout);
    g_object_set_data(G_OBJECT(row), "method", GINT_TO_POINTER(method));
    g_object_set_data(G_OBJECT(row), "check", check);
    char *keywords=g_strjoin(" ", code, name, layout ? layout->code : input_methods[method].translation_key,
                             layout ? layout->name : "", layout && layout->native ? layout->native : "", NULL);
    g_object_set_data_full(G_OBJECT(row), "keywords", keywords, g_free);
    gtk_container_add(GTK_CONTAINER(picker_list), row);
}

/* Enter in the search field toggles the first matching checkbox. */
static void activate_match(GtkEntry *search, gpointer data)
{
    (void)search; (void)data;
    GtkListBoxRow *row;
    for (int i=0; (row=gtk_list_box_get_row_at_index(GTK_LIST_BOX(picker_list), i)); i++)
        if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
        {
            gtk_button_clicked(GTK_BUTTON(g_object_get_data(G_OBJECT(row), "check")));
            break;
        }
}

/* Keep input methods together and alphabetize keyboard names in the desktop language. */
static gint compare_choices(GtkListBoxRow *a, GtkListBoxRow *b, gpointer data)
{
    (void)data;
    Layout *first=g_object_get_data(G_OBJECT(a), "layout"), *second=g_object_get_data(G_OBJECT(b), "layout");
    if (first && second) return g_utf8_collate(first->translated, second->translated);
    if (first || second) return first ? 1 : -1;
    return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a), "method"))-GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "method"));
}

/* Label the first visible row of each group, including in filtered results. */
static void group_choices(GtkListBoxRow *row, GtkListBoxRow *previous, gpointer data)
{
    (void)data;
    gboolean keyboard=g_object_get_data(G_OBJECT(row), "layout")!=NULL;
    if (previous && keyboard==(g_object_get_data(G_OBJECT(previous), "layout")!=NULL))
    {
        gtk_list_box_row_set_header(row, NULL);
        return;
    }
    if (gtk_list_box_row_get_header(row)) return;
    g_autofree char *text=menu_text(keyboard ? "keyboards" : "methods");
    GtkWidget *heading=gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    gtk_widget_set_margin_start(heading, 12);
    gtk_widget_set_margin_top(heading, 8);
    gtk_widget_set_margin_bottom(heading, 4);
    gtk_style_context_add_class(gtk_widget_get_style_context(heading), GTK_STYLE_CLASS_DIM_LABEL);
    gtk_list_box_row_set_header(row, heading);
    gtk_widget_show(heading);
}

/* Keep the tray compact and open the searchable catalog in its own window. */
static void open_picker(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    close_popup();
    if (picker) { gtk_window_present(GTK_WINDOW(picker)); return; }
    g_autofree char *action=menu_text("edit");
    g_autofree char *title=g_strdup_printf("%s · %s", action, language->native);
    picker=gtk_dialog_new_with_buttons(title, NULL, 0, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_icon_name(GTK_WINDOW(picker), "input-keyboard");
    gtk_window_set_position(GTK_WINDOW(picker), GTK_WIN_POS_CENTER);
    gtk_window_set_default_size(GTK_WINDOW(picker), 420, 400);
    g_signal_connect(picker, "destroy", G_CALLBACK(gtk_widget_destroyed), &picker);
    g_signal_connect(picker, "response", G_CALLBACK(gtk_widget_destroy), NULL);
    GtkWidget *box=gtk_dialog_get_content_area(GTK_DIALOG(picker));
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_set_spacing(GTK_BOX(box), 8);
    GtkWidget *search=gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(search), g_dgettext("gtk30", "Search"));
    gtk_box_pack_start(GTK_BOX(box), search, FALSE, FALSE, 0);
    GtkWidget *scroll=gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
    picker_list=gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(picker_list), GTK_SELECTION_NONE);
    GtkWidget *empty=gtk_label_new(g_dgettext("gtk30", "No Results Found"));
    gtk_widget_show(empty);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(picker_list), empty);
    gtk_container_add(GTK_CONTAINER(scroll), picker_list);
    for (enum Mode method=JAPANESE; method<MODE_COUNT; method++) add_picker_row(NULL, method);
    for (guint i=0; i<layouts->len; i++)
    {
        Layout *entry=&g_array_index(layouts, Layout, i);
        if (entry->name) add_picker_row(entry, DIRECT);
    }
    gtk_list_box_set_sort_func(GTK_LIST_BOX(picker_list), compare_choices, NULL, NULL);
    gtk_list_box_set_filter_func(GTK_LIST_BOX(picker_list), filter_choice, search, NULL);
    gtk_list_box_set_header_func(GTK_LIST_BOX(picker_list), group_choices, NULL, NULL);
    g_signal_connect_swapped(search, "changed", G_CALLBACK(gtk_list_box_invalidate_filter), picker_list);
    g_signal_connect(search, "activate", G_CALLBACK(activate_match), NULL);
    g_signal_connect_swapped(search, "stop-search", G_CALLBACK(gtk_widget_destroy), picker);
    gtk_widget_show_all(picker);
    gtk_widget_grab_focus(search);
}

/* Re-read text edits on opening and retain the configured order of layouts and methods. */
static void refresh_quick_menu(void)
{
    g_autoptr(GError) error=NULL;
    g_autoptr(GKeyFile) preferences=read_menu(NULL, FALSE, NULL, &error);
    if (!preferences) g_warning("%s", error->message);
    g_autoptr(GList) rows=gtk_container_get_children(GTK_CONTAINER(quick_list));
    for (GList *row=rows; row; row=row->next) gtk_widget_destroy(row->data);
    for (guint i=0; i<layouts->len; i++) g_array_index(layouts, Layout, i).entry=NULL;
    memset(method_entries, 0, sizeof(method_entries));
    for (char **id=menu_ids; id && *id; id++)
    {
        Layout *entry=layout_choice(*id);
        if (entry)
        {
            g_autofree char *code=layout_abbreviation(entry->code);
            const char *key=layout_menu_key(entry);
            if (!strcmp(language->code, entry->code) && strcmp(entry->code, "us")) key="keyboard";
            g_autofree char *name=g_key_file_get_string(menu_labels, language->locale, key, NULL);
            entry->entry=choice_button(code, name ? name : entry->translated, &entry->check);
            g_signal_connect(entry->entry, "clicked", G_CALLBACK(menu_select), entry);
            gtk_box_pack_start(GTK_BOX(quick_list), entry->entry, FALSE, FALSE, 0);
            continue;
        }
        enum Mode item=method_for_id(*id);
        if (item)
        {
            const InputMethod *method=&input_methods[item];
            g_autofree char *name=menu_text(*id);
            method_entries[item]=choice_button(method->label, name, &method_checks[item]);
            g_signal_connect(method_entries[item], "clicked", G_CALLBACK(method_select), GINT_TO_POINTER(item));
            gtk_box_pack_start(GTK_BOX(quick_list), method_entries[item], FALSE, FALSE, 0);
        }
    }
    gtk_widget_show_all(quick_list);
    draw_label();
}

/* Build the persistent tray controls once when docking. */
static void build_keyboard_menu(void)
{
    if (!menu_labels)
    {
        g_autoptr(GError) error=NULL;
        menu_labels=g_key_file_new();
        if (!g_key_file_load_from_file(menu_labels, FBKEYBOARD_MENU, G_KEY_FILE_NONE, &error))
            g_error("%s", error->message);
        for (guint i=0; i<layouts->len; i++)
        {
            Layout *entry=&g_array_index(layouts, Layout, i);
            if (!entry->name) continue;
            g_autofree char *key=g_strconcat("layout.", entry->code, NULL);
            entry->translated=g_key_file_get_string(menu_labels, language->locale, key, NULL);
            if (!entry->translated) entry->translated=g_strdup(g_dgettext("xkeyboard-config", entry->name));
        }
    }
    gtk_widget_set_has_tooltip(tray, TRUE);
    g_signal_connect(tray, "query-tooltip", G_CALLBACK(keyboard_tooltip), NULL);
    body=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start(body, 12);
    gtk_widget_set_margin_end(body, 12);
    gtk_container_add(GTK_CONTAINER(popup), body);
    items=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(body), items);
    g_autofree char *edit=menu_text("edit");
    GtkWidget *browse=gtk_button_new(), *row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_button_set_relief(GTK_BUTTON(browse), GTK_RELIEF_NONE);
    GtkWidget *caption=gtk_label_new(edit);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    gtk_widget_set_direction(row, GTK_TEXT_DIR_LTR);
    gtk_box_pack_start(GTK_BOX(row), caption, TRUE, TRUE, 0);
    GtkWidget *arrow=gtk_image_new_from_icon_name("slax-go-next-symbolic", GTK_ICON_SIZE_MENU);
    gtk_box_pack_end(GTK_BOX(row), arrow, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(browse), row);
    atk_object_set_name(gtk_widget_get_accessible(browse), edit);
    g_signal_connect(browse, "clicked", G_CALLBACK(open_picker), NULL);
    gtk_box_pack_start(GTK_BOX(items), browse, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(items), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 4);
    quick_scroll=gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(quick_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    quick_list=gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(quick_scroll), quick_list);
    gtk_box_pack_start(GTK_BOX(items), quick_scroll, TRUE, TRUE, 0);
    gtk_widget_show_all(body);
    refresh_quick_menu();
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
        static GtkCssProvider *css;
        if (!css)
        {
            css=gtk_css_provider_new();
            gtk_css_provider_load_from_data(css,
                "#slax-keyboard-tray, #slax-keyboard-popup { background: transparent; border: 0; box-shadow: none; padding: 0; }"
                "#slax-keyboard-label { color: white; font: 14px Sans; padding: 0; margin: 0; }"
                "#slax-keyboard-popup button.selected { background: @theme_selected_bg_color; color: @theme_selected_fg_color; }",
                -1, NULL);
            gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_USER+1);
        }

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
        GtkWidgetPath *path=gtk_widget_path_new();
        gtk_widget_path_append_type(path, GTK_TYPE_POPOVER);
        gtk_widget_path_iter_set_object_name(path, -1, "popover");
        bubble_style=gtk_style_context_new();
        gtk_style_context_set_path(bubble_style, path);
        gtk_style_context_set_screen(bubble_style, screen);
        gtk_style_context_add_class(bubble_style, GTK_STYLE_CLASS_BACKGROUND);
        gtk_widget_path_unref(path);
        g_signal_connect_after(popup, "realize", G_CALLBACK(bubble_realized), NULL);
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
        Layout *entry=layout_choice(argv[2]);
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
