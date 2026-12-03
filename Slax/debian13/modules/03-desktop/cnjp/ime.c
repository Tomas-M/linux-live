#include "engine.h"
#include <X11/XKBlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <gdk/gdkx.h>
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <xcb-imdkit/imdkit.h>

#ifndef DICTIONARIES
#define DICTIONARIES "/usr/share/slax/cnjp"
#endif

#define SERVER "slax-cnjp"

static xcb_connection_t *connection;
static xcb_im_t *server;
static xcb_im_input_context_t *active;
static xcb_im_client_t *active_client;
static GHashTable *utf8_clients;
static Display *display;
static GtkWidget *popup, *reading, *page_label, *rows[PAGE_SIZE], *picker;
static GtkStatusIcon *tray;
static enum Mode mode, last_method;
static char *preference;

static const char *const modes[]={"Direct", "Japanese", "Chinese Simplified · Pinyin",
                                  "Chinese Traditional · Pinyin", "Chinese Traditional · Zhuyin"};
static const char *const mode_ids[]={"direct", "japanese", "simplified", "traditional", "zhuyin"};

// Keep the window in the caret's monitor and place it above the anchor if needed.
static void place_popup(GtkWidget *window, int x, int above, int below)
{
   GdkDisplay *screen=gtk_widget_get_display(window);
   GdkMonitor *monitor=gdk_display_get_monitor_at_point(screen, x, above);
   GdkRectangle area;
   gdk_monitor_get_workarea(monitor, &area);
   GtkRequisition size;
   gtk_widget_get_preferred_size(window, NULL, &size);
   if (window==popup) gtk_window_resize(GTK_WINDOW(window), MAX(1, size.width), MAX(1, size.height));
   int right=area.x+MAX(0, area.width-size.width);
   int bottom=area.y+MAX(0, area.height-size.height);
   gtk_window_move(GTK_WINDOW(window), CLAMP(x, area.x, right),
                   CLAMP(below<=bottom ? below : above-size.height, area.y, bottom));
}

// XIM spot coordinates are relative to its focus window and use physical X pixels.
static gboolean place_candidates(xcb_im_input_context_t *ic)
{
   Window window=xcb_im_input_context_get_focus_window(ic);
   if (!window) window=xcb_im_input_context_get_client_window(ic);
   if (!window) return FALSE;
   const xcb_im_preedit_attr_t *attr=xcb_im_input_context_get_preedit_attr(ic);
   gboolean has_spot=xcb_im_input_context_get_preedit_attr_mask(ic)&XCB_XIM_XNSpotLocation_MASK;
   GdkDisplay *screen=gtk_widget_get_display(popup);
   XWindowAttributes attr_window;
   Window child;
   int x, y;
   gdk_x11_display_error_trap_push(screen);
   gboolean ok=XGetWindowAttributes(display, window, &attr_window);
   if (ok)
      ok=XTranslateCoordinates(display, window, attr_window.root, has_spot ? attr->spot_location.x : 0,
                               has_spot ? attr->spot_location.y : attr_window.height, &x, &y, &child);
   int error=gdk_x11_display_error_trap_pop(screen);
   if (!ok || error) return FALSE;
   int scale=gtk_widget_get_scale_factor(popup);
   place_popup(popup, x/scale, y/scale-(has_spot ? 18 : 0), y/scale+4);
   return TRUE;
}

// Reuse a single non-focusable popup for each client's preedit and its current page.
static void show_composition(void)
{
   Composition *text=active ? xcb_im_input_context_get_data(active) : NULL;
   if (!text || !text->input->len)
   {
      gtk_widget_hide(popup);
      return;
   }
   gtk_label_set_text(GTK_LABEL(reading), text->preview->str);
   guint start=text->selected/PAGE_SIZE*PAGE_SIZE;
   for (guint i=0; i<PAGE_SIZE; i++)
   {
      gboolean visible=start+i<text->count;
      gtk_widget_set_visible(rows[i], visible);
      if (!visible) continue;
      char *label=g_strdup_printf("%u  %s", i+1, text->choices[start+i].text);
      gtk_button_set_label(GTK_BUTTON(rows[i]), label);
      g_free(label);
      GtkStyleContext *style=gtk_widget_get_style_context(rows[i]);
      if (start+i==text->selected) gtk_style_context_add_class(style, "selected");
      else gtk_style_context_remove_class(style, "selected");
   }
   gtk_widget_set_visible(page_label, text->count>PAGE_SIZE);
   if (text->count>PAGE_SIZE)
   {
      char page[24];
      g_snprintf(page, sizeof(page), "%u / %u", start/PAGE_SIZE+1, (text->count+PAGE_SIZE-1)/PAGE_SIZE);
      gtk_label_set_text(GTK_LABEL(page_label), page);
   }
   if (place_candidates(active)) gtk_widget_show(popup);
   else gtk_widget_hide(popup);
}

// Clear pending input on focus changes, reset and explicit cancellation.
static void cancel(xcb_im_input_context_t *ic)
{
   if (!ic) return;
   Composition *text=xcb_im_input_context_get_data(ic);
   g_string_truncate(text->input, 0);
   text->picking=FALSE;
   composition_update(text, mode);
   if (ic==active) gtk_widget_hide(popup);
}

// Send complete text with the client's negotiated encoding and preserve an uncommitted suffix.
static void commit(xcb_im_client_t *client, xcb_im_input_context_t *ic,
                   Composition *text, const char *value, guint bytes)
{
   if (g_hash_table_contains(utf8_clients, client))
      xcb_im_commit_string(server, ic, XCB_XIM_LOOKUP_CHARS, value, strlen(value), 0);
   else
   {
      XTextProperty property={0};
      char *words[]={(char *)value};
      int status=Xutf8TextListToTextProperty(display, words, 1, XCompoundTextStyle, &property);
      if (!status)
         xcb_im_commit_string(server, ic, XCB_XIM_LOOKUP_CHARS, (const char *)property.value, property.nitems, 0);
      if (property.value) XFree(property.value);
      if (status) return;
   }
   g_string_erase(text->input, 0, bytes);
   text->picking=FALSE;
   composition_update(text, mode);
   show_composition();
   xcb_flush(connection);
}

// Commit a clicked candidate to the original client without giving the popup focus.
static void pick_candidate(GtkButton *button, gpointer data)
{
   (void)button;
   if (!active) return;
   Composition *text=xcb_im_input_context_get_data(active);
   guint index=text->selected/PAGE_SIZE*PAGE_SIZE+GPOINTER_TO_UINT(data);
   if (index<text->count)
      commit(active_client, active, text, text->choices[index].text, text->choices[index].bytes);
}

// Switch the input method without touching XKB or the locale.
static void set_mode(enum Mode next, gboolean remember)
{
   cancel(active);
   gtk_widget_hide(picker);
   mode=next;
   if (mode!=DIRECT)
   {
      last_method=mode;
      if (remember)
      {
         char *dir=g_path_get_dirname(preference);
         if (!g_mkdir_with_parents(dir, 0700))
            g_file_set_contents(preference, mode_ids[mode], -1, NULL);
         g_free(dir);
      }
   }
   char *tip=g_strdup_printf("Input Method · %s\nCtrl+Alt+Space", modes[mode]);
   gtk_status_icon_set_tooltip_text(tray, tip);
   g_free(tip);
}

// The mode picker takes ordinary window focus only while it is open.
static void choose_mode(GtkButton *button, gpointer data)
{
   (void)button;
   set_mode(GPOINTER_TO_UINT(data), TRUE);
}

// Restore focus to the previous client when the picker closes.
static gboolean picker_dismiss(GtkWidget *window, GdkEvent *event, gpointer data)
{
   (void)data;
   if (event->type==GDK_KEY_PRESS && event->key.keyval!=GDK_KEY_Escape) return FALSE;
   gtk_widget_hide(window);
   return TRUE;
}

// Anchor the picker at the tray without taking an input grab.
static void toggle_picker(GtkStatusIcon *icon, gpointer data)
{
   (void)data;
   if (gtk_widget_get_visible(picker))
   {
      gtk_widget_hide(picker);
      return;
   }
   GdkRectangle anchor;
   if (!gtk_status_icon_get_geometry(icon, NULL, &anchor, NULL)) return;
   gtk_widget_show(picker);
   place_popup(picker, anchor.x, anchor.y-4, anchor.y+anchor.height+4);
   gtk_window_present(GTK_WINDOW(picker));
}

// Keep page navigation and numeric selection consistent across the input modes.
static gboolean select_key(xcb_im_client_t *client, xcb_im_input_context_t *ic,
                           Composition *text, KeySym key)
{
   if (!text->count) return FALSE;
   int move=0;
   if (key==XK_Up || key==XK_Left) move=-1;
   else if (key==XK_Down || key==XK_Right) move=1;
   else if (key==XK_Page_Up) move=-PAGE_SIZE;
   else if (key==XK_Page_Down) move=PAGE_SIZE;
   if (move)
   {
      text->picking=TRUE;
      text->selected=CLAMP((int)text->selected+move, 0, (int)text->count-1);
      show_composition();
      return TRUE;
   }
   if (key<XK_1 || key>XK_7 || (!text->picking && mode!=JAPANESE)) return FALSE;
   guint index=text->selected/PAGE_SIZE*PAGE_SIZE+(key-XK_1);
   if (index<text->count) commit(client, ic, text, text->choices[index].text, text->choices[index].bytes);
   return TRUE;
}

// Consume composition keys and return ordinary keystrokes to the application.
static gboolean handle_key(xcb_im_client_t *client, xcb_im_input_context_t *ic, const xcb_key_press_event_t *event)
{
   KeySym key;
   unsigned int consumed;
   if (!XkbLookupKeySym(display, event->detail, event->state, &consumed, &key)) return FALSE;
   unsigned modifiers=event->state&(ShiftMask|ControlMask|Mod1Mask|Mod4Mask);
   if (key==XK_space && modifiers==(ControlMask|Mod1Mask))
   {
      set_mode(mode==DIRECT ? last_method : DIRECT, FALSE);
      return TRUE;
   }
   if (mode==DIRECT || (modifiers&~consumed&(ControlMask|Mod1Mask|Mod4Mask))) return FALSE;
   Composition *text=xcb_im_input_context_get_data(ic);
   if (text->input->len)
   {
      if (key==XK_Escape) { cancel(ic); return TRUE; }
      if (key==XK_BackSpace)
      {
         char *prev=g_utf8_find_prev_char(text->input->str, text->input->str+text->input->len);
         g_string_truncate(text->input, prev-text->input->str);
      }
      else if (key==XK_space && mode==JAPANESE && !text->picking)
      {
         text->picking=TRUE;
         composition_update(text, mode);
         show_composition();
         return TRUE;
      }
      else if (key==XK_Return || key==XK_KP_Enter || key==XK_space)
      {
         if (text->count)
            commit(client, ic, text, text->choices[text->selected].text, text->choices[text->selected].bytes);
         else
         {
            if (mode==JAPANESE)
            {
               text->picking=TRUE;
               composition_update(text, mode);
            }
            commit(client, ic, text, text->preview->str, text->input->len);
         }
         return TRUE;
      }
      else if (select_key(client, ic, text, key)) return TRUE;
      else
      {
         gunichar value=gdk_keyval_to_unicode(key);
         if (!composition_accepts(text, mode, value)) return FALSE;
         g_string_append_unichar(text->input, value);
      }
   }
   else
   {
      gunichar value=gdk_keyval_to_unicode(key);
      if (!composition_accepts(text, mode, value)) return FALSE;
      g_string_append_unichar(text->input, value);
   }
   text->picking=FALSE;
   composition_update(text, mode);
   show_composition();
   return TRUE;
}

// Associate focus, encoding and reset messages with their original XIM context.
static void message(xcb_im_t *im, xcb_im_client_t *client, xcb_im_input_context_t *ic,
                    const xcb_im_packet_header_fr_t *header, void *frame, void *arg, void *data)
{
   (void)data;
   switch (header->major_opcode)
   {
   case XCB_XIM_ENCODING_NEGOTIATION:
      if (*(uint16_t *)arg==1) g_hash_table_add(utf8_clients, client);
      else g_hash_table_remove(utf8_clients, client);
      break;
   case XCB_XIM_DISCONNECT:
   case XCB_XIM_CLOSE:
      g_hash_table_remove(utf8_clients, client);
      break;
   case XCB_XIM_CREATE_IC:
      xcb_im_input_context_set_data(ic, composition_new(), composition_free);
      break;
   case XCB_XIM_SET_IC_FOCUS:
      if (active!=ic) cancel(active);
      active=ic;
      active_client=client;
      break;
   case XCB_XIM_UNSET_IC_FOCUS:
   case XCB_XIM_DESTROY_IC:
      cancel(ic);
      if (active==ic) { active=NULL; active_client=NULL; }
      break;
   case XCB_XIM_RESET_IC:
      cancel(ic);
      break;
   case XCB_XIM_SET_IC_VALUES:
      if (active==ic && gtk_widget_get_visible(popup)) show_composition();
      break;
   case XCB_XIM_EXTENSION:
      if (header->minor_opcode!=XCB_XIM_EXT_FORWARD_KEYEVENT) break;
      G_GNUC_FALLTHROUGH;
   case XCB_XIM_FORWARD_EVENT:
   {
      if (active!=ic)
      {
         cancel(active);
         active=ic;
         active_client=client;
      }
      xcb_key_press_event_t *key=arg;
      if ((key->response_type&0x7f)==XCB_KEY_PRESS && handle_key(client, ic, key)) break;
      if (header->major_opcode==XCB_XIM_EXTENSION)
      {
         const xcb_im_ext_forward_keyevent_fr_t *forward=frame;
         key->same_screen=TRUE;
         xcb_im_forward_event_full(im, ic, forward->sequence_number, key);
      }
      else xcb_im_forward_event(im, ic, key);
      break;
   }
   }
}

// Drain XIM messages without blocking GTK's event loop.
static gboolean dispatch_xim(gint fd, GIOCondition condition, gpointer data)
{
   (void)fd;
   (void)data;
   if (condition&(G_IO_ERR|G_IO_HUP) || xcb_connection_has_error(connection))
   {
      gtk_main_quit();
      return G_SOURCE_REMOVE;
   }
   xcb_generic_event_t *event;
   while ((event=xcb_poll_for_event(connection)))
   {
      xcb_im_filter_event(server, event);
      free(event);
   }
   xcb_flush(connection);
   return G_SOURCE_CONTINUE;
}

// Stop cleanly when the session wrapper exits.
static gboolean stop(gpointer data)
{
   (void)data;
   gtk_main_quit();
   return G_SOURCE_REMOVE;
}

// Build the native candidate window and the small tray mode picker.
static void build_widgets(void)
{
   GtkCssProvider *css=gtk_css_provider_new();
   gtk_css_provider_load_from_data(css,
      "#slax-cnjp-candidates button.selected { background: @theme_selected_bg_color; color: @theme_selected_fg_color; }",
      -1, NULL);
   gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
   g_object_unref(css);
   popup=gtk_window_new(GTK_WINDOW_POPUP);
   gtk_widget_set_name(popup, "slax-cnjp-candidates");
   gtk_window_set_title(GTK_WINDOW(popup), "Input Candidates");
   gtk_window_set_accept_focus(GTK_WINDOW(popup), FALSE);
   gtk_window_set_resizable(GTK_WINDOW(popup), FALSE);
   GtkWidget *frame=gtk_frame_new(NULL);
   GtkWidget *box=gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
   gtk_container_set_border_width(GTK_CONTAINER(box), 5);
   gtk_container_add(GTK_CONTAINER(popup), frame);
   gtk_container_add(GTK_CONTAINER(frame), box);
   reading=gtk_label_new(NULL);
   gtk_label_set_xalign(GTK_LABEL(reading), 0);
   gtk_label_set_ellipsize(GTK_LABEL(reading), PANGO_ELLIPSIZE_START);
   gtk_label_set_max_width_chars(GTK_LABEL(reading), 24);
   gtk_box_pack_start(GTK_BOX(box), reading, FALSE, FALSE, 2);
   for (guint i=0; i<PAGE_SIZE; i++)
   {
      rows[i]=gtk_button_new_with_label("");
      gtk_widget_set_can_focus(rows[i], FALSE);
      gtk_button_set_relief(GTK_BUTTON(rows[i]), GTK_RELIEF_NONE);
      gtk_label_set_xalign(GTK_LABEL(gtk_bin_get_child(GTK_BIN(rows[i]))), 0);
      g_signal_connect(rows[i], "clicked", G_CALLBACK(pick_candidate), GUINT_TO_POINTER(i));
      gtk_box_pack_start(GTK_BOX(box), rows[i], FALSE, FALSE, 0);
   }
   page_label=gtk_label_new(NULL);
   gtk_label_set_xalign(GTK_LABEL(page_label), 1);
   gtk_box_pack_start(GTK_BOX(box), page_label, FALSE, FALSE, 0);
   gtk_widget_show_all(frame);

   picker=gtk_window_new(GTK_WINDOW_TOPLEVEL);
   gtk_window_set_title(GTK_WINDOW(picker), "Input Method");
   gtk_window_set_decorated(GTK_WINDOW(picker), FALSE);
   gtk_window_set_resizable(GTK_WINDOW(picker), FALSE);
   gtk_window_set_type_hint(GTK_WINDOW(picker), GDK_WINDOW_TYPE_HINT_UTILITY);
   gtk_window_set_skip_taskbar_hint(GTK_WINDOW(picker), TRUE);
   gtk_window_set_skip_pager_hint(GTK_WINDOW(picker), TRUE);
   g_signal_connect(picker, "focus-out-event", G_CALLBACK(picker_dismiss), NULL);
   g_signal_connect(picker, "key-press-event", G_CALLBACK(picker_dismiss), NULL);
   g_signal_connect(picker, "delete-event", G_CALLBACK(picker_dismiss), NULL);
   box=gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
   gtk_container_set_border_width(GTK_CONTAINER(box), 5);
   gtk_container_add(GTK_CONTAINER(picker), box);
   for (enum Mode item=DIRECT; item<MODE_COUNT; item++)
   {
      GtkWidget *button=gtk_button_new_with_label(modes[item]);
      gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
      gtk_label_set_xalign(GTK_LABEL(gtk_bin_get_child(GTK_BIN(button))), 0);
      g_signal_connect(button, "clicked", G_CALLBACK(choose_mode), GUINT_TO_POINTER(item));
      gtk_box_pack_start(GTK_BOX(box), button, FALSE, FALSE, 0);
   }
   gtk_widget_show_all(box);
   tray=gtk_status_icon_new_from_icon_name("input-keyboard-symbolic");
   gtk_status_icon_set_title(tray, "Input Method");
   g_signal_connect(tray, "activate", G_CALLBACK(toggle_picker), NULL);
}

// Announce readiness only after the X server confirms the selection owner.
int main(int argc, char **argv)
{
   if (argc!=2 || !gtk_init_check(&argc, &argv) || !GDK_IS_X11_DISPLAY(gdk_display_get_default()))
      return 1;
   if (!dictionary_load(DICTIONARIES)) return 1;
   display=GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
   preference=g_build_filename(g_get_user_config_dir(), "slax", "input-method", NULL);
   char *saved=NULL;
   last_method=JAPANESE;
   if (g_file_get_contents(preference, &saved, NULL, NULL))
   {
      g_strstrip(saved);
      for (enum Mode item=JAPANESE; item<MODE_COUNT; item++)
         if (!strcmp(saved, mode_ids[item])) last_method=item;
      g_free(saved);
   }
   int screen_number;
   connection=xcb_connect(NULL, &screen_number);
   if (xcb_connection_has_error(connection)) return 1;
   xcb_screen_iterator_t screen=xcb_setup_roots_iterator(xcb_get_setup(connection));
   for (int i=0; i<screen_number; i++) xcb_screen_next(&screen);
   xcb_window_t window=xcb_generate_id(connection);
   xcb_create_window(connection, XCB_COPY_FROM_PARENT, window, screen.data->root, 0, 0, 1, 1, 0,
                     XCB_WINDOW_CLASS_INPUT_OUTPUT, screen.data->root_visual, 0, NULL);
   uint32_t values[]={XCB_IM_PreeditPosition|XCB_IM_StatusNothing, XCB_IM_PreeditPosition|XCB_IM_StatusNone,
                      XCB_IM_PreeditNothing|XCB_IM_StatusNothing, XCB_IM_PreeditNothing|XCB_IM_StatusNone};
   xcb_im_styles_t styles={G_N_ELEMENTS(values), values};
   // Xlib advertises locale encodings too, but its XIM lookups decode Compound Text.
   char *names[]={"COMPOUND_TEXT", "UTF8_STRING"};
   xcb_im_encodings_t encodings={G_N_ELEMENTS(names), names};
   utf8_clients=g_hash_table_new(g_direct_hash, g_direct_equal);
   server=xcb_im_create(connection, screen_number, window, SERVER, XCB_IM_ALL_LOCALES,
                        &styles, NULL, NULL, &encodings, 0, message, NULL);
   if (!server || !xcb_im_open_im(server)) return 1;
   xcb_intern_atom_reply_t *atom=xcb_intern_atom_reply(connection,
      xcb_intern_atom(connection, FALSE, sizeof("@server=" SERVER)-1, "@server=" SERVER), NULL);
   if (!atom) return 1;
   xcb_get_selection_owner_reply_t *owner=xcb_get_selection_owner_reply(connection,
      xcb_get_selection_owner(connection, atom->atom), NULL);
   free(atom);
   gboolean registered=owner && owner->owner==window;
   free(owner);
   if (!registered) return 1;
   build_widgets();
   set_mode(locale_mode(g_getenv("LANG")), FALSE);
   g_unix_fd_add(xcb_get_file_descriptor(connection), G_IO_IN|G_IO_HUP|G_IO_ERR, dispatch_xim, NULL);
   g_unix_signal_add(SIGTERM, stop, NULL);
   g_unix_signal_add(SIGINT, stop, NULL);
   if (!g_file_set_contents(argv[1], "", 0, NULL)) return 1;
   gtk_main();
   xcb_im_close_im(server);
   xcb_im_destroy(server);
   xcb_disconnect(connection);
   g_hash_table_unref(utf8_clients);
   g_free(preference);
   return 0;
}
