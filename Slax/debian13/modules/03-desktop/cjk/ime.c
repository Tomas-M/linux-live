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
#include <sys/prctl.h>
#include <unistd.h>
#include <xcb-imdkit/imdkit.h>

#ifndef DICTIONARIES
#define DICTIONARIES "/usr/share/slax/cjk"
#endif

static xcb_connection_t *connection;
static xcb_im_t *server;
static xcb_window_t root, server_window;
static xcb_atom_t mode_atom;
static xcb_im_input_context_t *active;
static xcb_im_client_t *active_client;
static GHashTable *utf8_clients;
static Display *display;
static GtkWidget *popup, *reading, *page_label, *rows[PAGE_SIZE];
static enum Mode mode, language_mode, last_method;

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
   if (!text || !(mode==KOREAN ? text->preview->len : text->input->len))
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
   if (text->hangul) hangul_ic_reset(text->hangul);
   g_string_truncate(text->input, 0);
   text->picking=FALSE;
   composition_update(text, mode);
   if (ic==active) gtk_widget_hide(popup);
}

// Deliver a commit with the client's negotiated encoding.
static gboolean send_text(xcb_im_client_t *client, xcb_im_input_context_t *ic, const char *value)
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
      if (status) return FALSE;
   }
   return TRUE;
}

// Keep any uncommitted Chinese or Japanese reading after sending a candidate.
static void commit(xcb_im_client_t *client, xcb_im_input_context_t *ic,
                   Composition *text, const char *value, guint bytes)
{
   if (!send_text(client, ic, value)) return;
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
static void set_mode(enum Mode next)
{
   /* Direct and Korean input can start without reading the conversion tables. */
   static gboolean dictionaries_ready;
   if (!dictionaries_ready && next!=DIRECT && next!=KOREAN)
   {
      if (!dictionary_load(DICTIONARIES)) g_error("Could not load the Slax input dictionaries.");
      dictionaries_ready=TRUE;
   }
   cancel(active);
   mode=next;
   if (mode!=DIRECT) last_method=mode;
   uint32_t selection[]={server_window, mode};
   xcb_change_property(connection, XCB_PROP_MODE_REPLACE, root, mode_atom, XCB_ATOM_CARDINAL, 32, 2, selection);
   xcb_flush(connection);
}

// Compose Dubeolsik syllables and forward punctuation and shortcuts after a commit.
static gboolean hangul_key(xcb_im_client_t *client, xcb_im_input_context_t *ic, Composition *text, KeySym key)
{
   gboolean letter=key<128 && g_ascii_isalpha(key);
   if (letter && !text->hangul) text->hangul=hangul_ic_new("2");
   if (!text->hangul) return FALSE;
   gboolean handled=TRUE;
   const ucschar *value=NULL;
   if (letter)
   {
      handled=hangul_ic_process(text->hangul, key);
      value=hangul_ic_get_commit_string(text->hangul);
   }
   else if (key==XK_BackSpace) handled=hangul_ic_backspace(text->hangul);
   else if (key==XK_Escape && !hangul_ic_is_empty(text->hangul)) hangul_ic_reset(text->hangul);
   else
   {
      handled=!hangul_ic_is_empty(text->hangul) && (key==XK_Return || key==XK_KP_Enter);
      value=hangul_ic_flush(text->hangul);
   }
   if (value && *value)
   {
      g_autofree char *commit=g_ucs4_to_utf8(value, -1, NULL, NULL, NULL);
      send_text(client, ic, commit);
   }
   g_autofree char *preview=g_ucs4_to_utf8(hangul_ic_get_preedit_string(text->hangul), -1, NULL, NULL, NULL);
   g_string_assign(text->preview, preview);
   show_composition();
   return handled;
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
   unsigned state=mode==KOREAN ? event->state&~LockMask : event->state;
   if (!XkbLookupKeySym(display, event->detail, state, &consumed, &key)) return FALSE;
   unsigned modifiers=event->state&(ShiftMask|ControlMask|Mod1Mask|Mod4Mask);
   gboolean toggle=key==XK_space && modifiers==(ControlMask|Mod1Mask);
   Composition *text=xcb_im_input_context_get_data(ic);
   if (language_mode!=DIRECT && (toggle || key==XK_Hangul))
   {
      if (mode==KOREAN) hangul_key(client, ic, text, NoSymbol);
      enum Mode next=mode==DIRECT ? last_method : DIRECT;
      if (key==XK_Hangul) next=mode==KOREAN ? DIRECT : KOREAN;
      set_mode(next);
      return TRUE;
   }
   gboolean shortcut=modifiers&~consumed&(ControlMask|Mod1Mask|Mod4Mask);
   if (mode==KOREAN) return hangul_key(client, ic, text, shortcut ? NoSymbol : key);
   if (mode==DIRECT || shortcut) return FALSE;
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
   gboolean greeter=GPOINTER_TO_INT(data);
   if (condition&(G_IO_ERR|G_IO_HUP) || xcb_connection_has_error(connection))
   {
      gtk_main_quit();
      return G_SOURCE_REMOVE;
   }
   xcb_generic_event_t *event;
   while ((event=xcb_poll_for_event(connection)))
   {
      xcb_client_message_event_t *request=(xcb_client_message_event_t *)event;
      if ((event->response_type&0x7f)==XCB_CLIENT_MESSAGE && request->type==mode_atom &&
          request->window==root && request->format==32 && request->data.data32[0]<=MODE_COUNT)
      {
         enum Mode next=request->data.data32[0];
         /* A desktop can opt into composition in any UI language. */
         if (next!=MODE_COUNT && (request->data.data32[1] || (!greeter && next!=DIRECT))) language_mode=next;
         if (next==MODE_COUNT) next=mode==DIRECT ? last_method : DIRECT;
         if (next==DIRECT || language_mode!=DIRECT) set_mode(next);
      }
      else xcb_im_filter_event(server, event);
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

// Build the native non-focusable candidate window.
static void build_widgets(void)
{
   GtkCssProvider *css=gtk_css_provider_new();
   gtk_css_provider_load_from_data(css,
      "#slax-cjk-candidates button.selected { background: @theme_selected_bg_color; color: @theme_selected_fg_color; }",
      -1, NULL);
   gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
   g_object_unref(css);
   popup=gtk_window_new(GTK_WINDOW_POPUP);
   gtk_widget_set_name(popup, "slax-cjk-candidates");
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

   // The popup has its own X window even when LightDM runs without a window manager.
   gtk_widget_realize(popup);
   GdkWindow *window=gtk_widget_get_window(popup);
   g_autoptr(GdkCursor) arrow=gdk_cursor_new_from_name(gdk_window_get_display(window), "left_ptr");
   gdk_window_set_cursor(window, arrow);
}

// Announce readiness only after the X server confirms the selection owner.
int main(int argc, char **argv)
{
   gboolean greeter=argc==3 && !strcmp(argv[1], "--greeter");
   if (greeter)
   {
      // The greeter can disappear while LightDM starts the user's session.
      pid_t parent=getppid();
      if (parent==1 || prctl(PR_SET_PDEATHSIG, SIGTERM)<0 || getppid()!=parent) return 1;
   }
   if ((!greeter && argc!=2) || !gtk_init_check(&argc, &argv) || !GDK_IS_X11_DISPLAY(gdk_display_get_default()))
      return 1;
   display=GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
   int screen_number;
   connection=xcb_connect(NULL, &screen_number);
   if (xcb_connection_has_error(connection)) return 1;
   xcb_screen_iterator_t screen=xcb_setup_roots_iterator(xcb_get_setup(connection));
   for (int i=0; i<screen_number; i++) xcb_screen_next(&screen);
   root=screen.data->root;
   server_window=xcb_generate_id(connection);
   xcb_create_window(connection, XCB_COPY_FROM_PARENT, server_window, root, 0, 0, 1, 1, 0,
                     XCB_WINDOW_CLASS_INPUT_OUTPUT, screen.data->root_visual, 0, NULL);
   uint32_t events=XCB_EVENT_MASK_PROPERTY_CHANGE;
   xcb_change_window_attributes(connection, root, XCB_CW_EVENT_MASK, &events);
   const char *property=greeter ? SLAX_GREETER_IM_MODE : SLAX_IM_MODE;
   xcb_intern_atom_reply_t *atom=xcb_intern_atom_reply(connection,
      xcb_intern_atom(connection, FALSE, strlen(property), property), NULL);
   if (!atom) return 1;
   mode_atom=atom->atom;
   free(atom);
   uint32_t values[]={XCB_IM_PreeditPosition|XCB_IM_StatusNothing, XCB_IM_PreeditPosition|XCB_IM_StatusNone,
                      XCB_IM_PreeditNothing|XCB_IM_StatusNothing, XCB_IM_PreeditNothing|XCB_IM_StatusNone};
   xcb_im_styles_t styles={G_N_ELEMENTS(values), values};
   // Xlib advertises locale encodings too, but its XIM lookups decode Compound Text.
   char *names[]={"COMPOUND_TEXT", "UTF8_STRING"};
   xcb_im_encodings_t encodings={G_N_ELEMENTS(names), names};
   utf8_clients=g_hash_table_new(g_direct_hash, g_direct_equal);
   const char *name=greeter ? SLAX_GREETER_IME : SLAX_IME;
   server=xcb_im_create(connection, screen_number, server_window, name, XCB_IM_ALL_LOCALES,
                        &styles, NULL, NULL, &encodings, 0, message, NULL);
   if (!server || !xcb_im_open_im(server)) return 1;
   g_autofree char *selection=g_strconcat("@server=", name, NULL);
   atom=xcb_intern_atom_reply(connection, xcb_intern_atom(connection, FALSE, strlen(selection), selection), NULL);
   if (!atom) return 1;
   xcb_get_selection_owner_reply_t *owner=xcb_get_selection_owner_reply(connection,
      xcb_get_selection_owner(connection, atom->atom), NULL);
   free(atom);
   gboolean registered=owner && owner->owner==server_window;
   free(owner);
   if (!registered) return 1;
   build_widgets();
   language_mode=locale_mode(greeter ? argv[2] : g_getenv("LANG"));
   set_mode(language_mode);
   g_unix_fd_add(xcb_get_file_descriptor(connection), G_IO_IN|G_IO_HUP|G_IO_ERR, dispatch_xim, GINT_TO_POINTER(greeter));
   g_unix_signal_add(SIGTERM, stop, NULL);
   g_unix_signal_add(SIGINT, stop, NULL);
   if (!greeter && !g_file_set_contents(argv[1], "", 0, NULL)) return 1;
   gtk_main();
   xcb_im_close_im(server);
   xcb_im_destroy(server);
   xcb_disconnect(connection);
   g_hash_table_unref(utf8_clients);
   return 0;
}
