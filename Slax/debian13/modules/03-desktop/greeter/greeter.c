#include "greeter.h"
#include "../fbkeyboard.h"
#include "../cjk/mode.h"
#include <gdk/gdkx.h>
#include <lightdm.h>
#include <math.h>
#include <string.h>
#include <sys/stat.h>

#ifndef SLAX_CJK_PROGRAM
#define SLAX_CJK_PROGRAM "/usr/libexec/slax-cjk"
#endif

enum Attempt { IDLE, AWAITING_PASSWORD, PASSWORD_SENT, REJECTING, STARTING_SESSION };
enum { FADE_OUT_US=170000, FADE_PAUSE_US=65000, FADE_IN_US=220000 };
enum { PICKER_INTRO_MS=500 };

static Scene scene={.activating=-1,.opacity=1};
static LightDMGreeter *manager;
static GtkCssProvider *style;
static GdkCursor *pointer;
static enum Attempt attempt;
static int shortcut=-1;
static guint tick_id;
static gint64 handoff_start;
static gulong picker_intro_draw;
static guint picker_intro_timer;
static gboolean waiting_for_picker_input;
static struct {
   gint64 start;
   enum Page next;
   unsigned language;
   int focus;
   const char *username;
   gboolean swapped;
} transition;

/* Use ordinary Linux accounts for the two shortcuts. */
static const char *const accounts[]={"root","guest"};
static const char *const default_passwords[]={"toor","guest"};

/* Reveal exactly the controls of the current view and keep keyboard access local. */
static void update_controls(void)
{
   gboolean ready=attempt==IDLE && !transition.start;
   /* Keep sign-in progress in place during the transition to the password form. */
   gboolean progress=!ready && scene.status && !scene.error;
   for (int i=ROOT; i<=BACK; i++) {
      GtkWidget *widget=scene.buttons[i].widget;
      gboolean visible=scene.page==ACCOUNTS ? i<USERNAME || i==BACK : scene.page==CREDENTIALS && i>=USERNAME;
      gtk_widget_set_visible(widget,visible && !(i==OTHER && progress));
      gtk_widget_set_sensitive(widget,ready);
   }
   for (unsigned i=0; i<scene.languages->len; i++) {
      GtkWidget *widget=language_at(&scene,i)->control.widget;
      gtk_widget_set_visible(widget,scene.page==LANGUAGES);
      gtk_widget_set_sensitive(widget,ready);
   }
   gtk_widget_set_visible(scene.buttons[RESTART].widget,scene.power);
   gtk_widget_set_visible(scene.buttons[SHUT_DOWN].widget,scene.power);
   gtk_widget_set_visible(scene.buttons[KEYBOARD].widget,scene.page!=LANGUAGES);
   gtk_widget_set_sensitive(scene.buttons[KEYBOARD].widget,ready);
   gtk_widget_set_sensitive(scene.buttons[POWER].widget,ready);
   gtk_widget_queue_draw(scene.canvas);
}

/* Update sign-in or power feedback and the controls around it. */
static void feedback(const char *text, gboolean error)
{
   scene.status=text;
   scene.error=error;
   update_controls();
}

/* Set a settled heading independently of pointer or keyboard focus. */
static void set_picker_title(unsigned index)
{
   scene.title=index;
   scene.title_start=0;
   for (unsigned i=0; i<scene.languages->len; i++) language_at(&scene,i)->heading=(Hover){.hot=i==index};
}

/* Use candidate input for the password only while the user reveals it. */
static void show_password(gboolean visible)
{
   GtkEntry *field=GTK_ENTRY(scene.buttons[PASSWORD].widget);
   gtk_entry_reset_im_context(field);
   g_object_set(field,"im-module",visible ? SLAX_IME : "gtk-im-context-simple",NULL);
   gtk_entry_set_visibility(field,visible);
   fbkeyboard_show_direct(!visible && gtk_widget_has_focus(GTK_WIDGET(field)));
   atk_object_set_name(gtk_widget_get_accessible(scene.buttons[EYE].widget),copy(&scene,visible ? HIDE_PASSWORD : SHOW_PASSWORD));
   gtk_widget_queue_draw(scene.canvas);
}

/* Indicate the layout applied to the focused field. */
static void focus_changed(GtkWindow *window, GtkWidget *focused, gpointer data)
{
   (void)window;
   (void)data;
   GtkWidget *password=scene.buttons[PASSWORD].widget;
   fbkeyboard_show_direct(focused==password && !gtk_entry_get_visibility(GTK_ENTRY(password)));
}

/* Install the next localized view while the outgoing controls are transparent. */
static void swap_page(void)
{
   GtkWidget *user=scene.buttons[USERNAME].widget, *password=scene.buttons[PASSWORD].widget;
   if (scene.page==LANGUAGES && transition.next==ACCOUNTS && scene.activating>=CONTROL_COUNT)
      fbkeyboard_set_locale(language_at(&scene,transition.language)->locale);
   scene.page=transition.next;
   scene.language=transition.language;
   g_clear_signal_handler(&picker_intro_draw,scene.canvas);
   g_clear_handle_id(&picker_intro_timer,g_source_remove);
   waiting_for_picker_input=FALSE;
   set_picker_title(scene.english);
   scene.activating=-1;
   memset(scene.account_hover,0,sizeof(scene.account_hover));
   memset(scene.account_border,0,sizeof(scene.account_border));
   gtk_entry_set_text(GTK_ENTRY(user),transition.username ? transition.username : "");
   gtk_entry_set_text(GTK_ENTRY(password),"");
   show_password(FALSE);
   const enum Copy labels[]={USER_LABEL,PASSWORD_LABEL,SHOW_PASSWORD,SUBMIT_LABEL,BACK_LABEL};
   for (int i=USERNAME; i<=BACK; i++)
      atk_object_set_name(gtk_widget_get_accessible(scene.buttons[i].widget),copy(&scene,labels[i-USERNAME]));
   if (scene.page==ACCOUNTS)
      atk_object_set_name(gtk_widget_get_accessible(scene.buttons[BACK].widget),"Back to language selection");
   atk_object_set_name(gtk_widget_get_accessible(scene.buttons[OTHER].widget),copy(&scene,OTHER_ACCOUNT));
   atk_object_set_description(gtk_widget_get_accessible(scene.buttons[ROOT].widget),copy(&scene,ROOT_DESCRIPTION));
   atk_object_set_description(gtk_widget_get_accessible(scene.buttons[GUEST].widget),copy(&scene,GUEST_DESCRIPTION));
   atk_object_set_name(gtk_widget_get_accessible(scene.canvas),copy(&scene,scene.page==LANGUAGES ? PICKER : TITLE));
   arrange_scene(&scene);
   feedback(NULL,FALSE);
}

/* Finish the transition before handing keyboard focus to the next view. */
static void finish_transition(void)
{
   scene.opacity=1;
   scene.fading_panel=FALSE;
   transition.start=0;
   for (int i=USERNAME; i<=PASSWORD; i++) gtk_widget_set_opacity(scene.buttons[i].widget,1);
   update_controls();
   gtk_widget_grab_focus(transition.focus<0 ? scene.canvas : scene.buttons[transition.focus].widget);
}

/* Use pointer hover first and keyboard focus second when previewing a language. */
static unsigned preview_language(void)
{
   unsigned focused=scene.english;
   for (unsigned i=0; i<scene.languages->len; i++) {
      GtkWidget *widget=language_at(&scene,i)->control.widget;
      if (gtk_widget_get_state_flags(widget)&GTK_STATE_FLAG_PRELIGHT) return i;
      if (gtk_widget_has_visible_focus(widget)) focused=i;
   }
   return focused;
}

/* Retarget a hover transition without jumping away from the current value. */
static gboolean animate_hover(Hover *hover, gboolean hot, gint64 now, int duration, int delay)
{
   if (hot!=hover->hot) *hover=(Hover){hover_value(*hover,now,duration),scene.motion ? now+delay*1000 : 0,hot};
   return hover->start && now-hover->start<duration*1000;
}

/* Include the focus outline in the damaged area around a painted control. */
static void redraw_control(int id)
{
   Rect box=scene.buttons[id].box;
   double scale=scene.scale;
   int left=floor(box.x*scale)-6, top=floor(box.y*scale)-6;
   int right=ceil((box.x+box.w)*scale)+6, bottom=ceil((box.y+box.h)*scale)+6;
   gtk_widget_queue_draw_area(scene.canvas,scene.monitor.x+left,scene.monitor.y+top,right-left,bottom-top);
}

/* Damage the start, every intermediate frame, and the settled end of the animation. */
static gboolean animate_control(Hover *hover, gboolean hot, gint64 now, int duration, int id)
{
   if (!hover->start && hover->hot==hot) return FALSE;
   gboolean active=animate_hover(hover,hot,now,duration,0);
   if (!active) hover->start=0;
   redraw_control(id);
   return active;
}

/* Keep the themed cursor visible when the greeter gives way to the X11 root window. */
static void set_handoff_cursor(GdkWindow *window, const char *name)
{
   g_autoptr(GdkCursor) cursor=gdk_cursor_new_from_name(gdk_window_get_display(window),name);
   gdk_window_set_cursor(window,cursor);
   /* The desktop restores the core root cursor with xsetroot. */
   GdkWindow *root=gdk_screen_get_root_window(gdk_window_get_screen(window));
   if (cursor) XDefineCursor(GDK_WINDOW_XDISPLAY(root),GDK_WINDOW_XID(root),gdk_x11_cursor_get_xcursor(cursor));
}

/* Submit the solid frame before asking LightDM to start the desktop session. */
static gboolean start_desktop_session(gpointer data)
{
   (void)data;
   GdkWindow *window=gtk_widget_get_window(scene.window);
   set_handoff_cursor(window,"wait");
   gdk_window_invalidate_rect(window,NULL,TRUE);
   G_GNUC_BEGIN_IGNORE_DEPRECATIONS
   gdk_window_process_updates(window,TRUE);
   G_GNUC_END_IGNORE_DEPRECATIONS
   gdk_display_sync(gdk_window_get_display(window));
   if (!lightdm_greeter_start_session_sync(manager,"slax",NULL)) {
      set_handoff_cursor(window,"left_ptr");
      scene.opacity=1;
      scene.blackout=0;
      for (int i=USERNAME; i<=PASSWORD; i++) gtk_widget_set_opacity(scene.buttons[i].widget,1);
      gtk_widget_set_opacity(scene.buttons[KEYBOARD].widget,1);
      gtk_widget_show(scene.controls);
      attempt=IDLE;
      feedback("Could not start the desktop session.",TRUE);
   }
   return G_SOURCE_REMOVE;
}

/* Fade the sign-in panel first, then darken the wallpaper and footer. */
static gboolean animate_handoff(gint64 now)
{
   gint64 elapsed=scene.motion ? now-handoff_start : FADE_OUT_US+FADE_IN_US;
   scene.opacity=1-ease((double)elapsed/FADE_OUT_US,.42,0,1,1);
   scene.blackout=ease((double)(elapsed-FADE_OUT_US)/FADE_IN_US,0,0,.58,1);
   for (int i=USERNAME; i<=PASSWORD; i++) gtk_widget_set_opacity(scene.buttons[i].widget,scene.opacity);
   gtk_widget_set_opacity(scene.buttons[KEYBOARD].widget,1-scene.blackout);
   gtk_widget_queue_draw(scene.canvas);
   if (elapsed<FADE_OUT_US+FADE_IN_US) return G_SOURCE_CONTINUE;
   gtk_widget_hide(scene.controls);
   g_idle_add(start_desktop_session,NULL);
   tick_id=0;
   return G_SOURCE_REMOVE;
}

/* Update motion on frame-clock ticks and stop redrawing once everything settles. */
static gboolean animate(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
   (void)widget;
   (void)clock;
   (void)data;
   gint64 now=g_get_monotonic_time();
   if (attempt==STARTING_SESSION) return animate_handoff(now);
   gboolean redraw_all=transition.start || scene.page==LANGUAGES;
   if (transition.start) {
      gint64 elapsed=now-transition.start;
      if (transition.swapped) {
         scene.opacity=ease((double)(elapsed-FADE_PAUSE_US)/FADE_IN_US,0,0,.58,1);
         if (elapsed>=FADE_PAUSE_US+FADE_IN_US) finish_transition();
      } else {
         scene.opacity=1-ease((double)elapsed/FADE_OUT_US,.42,0,1,1);
         if (elapsed>=FADE_OUT_US) {
            transition.swapped=TRUE;
            swap_page();
            transition.start=g_get_monotonic_time();
         }
      }
      for (int i=USERNAME; i<=PASSWORD; i++) gtk_widget_set_opacity(scene.buttons[i].widget,scene.opacity);
   }

   gboolean active=transition.start!=0;
   gboolean previewing=scene.page==LANGUAGES && attempt==IDLE && !scene.power;
   gboolean preview_ready=!picker_intro_draw && !picker_intro_timer && !waiting_for_picker_input;
   if (previewing && preview_ready && !transition.start) {
      unsigned index=preview_language();
      if (index!=scene.title) {
         animate_hover(&language_at(&scene,scene.title)->heading,FALSE,now,160,0);
         animate_hover(&language_at(&scene,index)->heading,TRUE,now,160,160);
         scene.title=index;
         scene.title_start=scene.motion ? now : 0;
      }
      active|=scene.title_start && now-scene.title_start<320000;
   }
   if (scene.page==ACCOUNTS) {
      for (int i=ROOT; i<=GUEST; i++) {
         GtkWidget *button=scene.buttons[i].widget;
         gboolean hovered=(gtk_widget_get_state_flags(button)&GTK_STATE_FLAG_PRELIGHT)!=0;
         active|=animate_control(&scene.account_border[i],hovered,now,160,i);
         active|=animate_control(&scene.account_hover[i],hovered || gtk_widget_has_visible_focus(button),now,220,i);
      }
   }
   if (scene.page!=LANGUAGES) {
      GtkWidget *back=scene.buttons[BACK].widget;
      gboolean hovered=gtk_widget_get_state_flags(back)&GTK_STATE_FLAG_PRELIGHT;
      active|=animate_control(&scene.back_hover,hovered || gtk_widget_has_visible_focus(back),now,160,BACK);
   }
   if (redraw_all) gtk_widget_queue_draw(scene.canvas);
   if (active) return G_SOURCE_CONTINUE;
   tick_id=0;
   return G_SOURCE_REMOVE;
}

/* Schedule animation only when an interaction changes what is painted. */
static void start_ticking(void)
{
   if (!tick_id) tick_id=gtk_widget_add_tick_callback(scene.canvas,animate,NULL,NULL);
}

/* Start the preview at the end of the intro if input has already arrived. */
static gboolean finish_picker_intro(gpointer data)
{
   (void)data;
   picker_intro_timer=0;
   if (!waiting_for_picker_input) start_ticking();
   return G_SOURCE_REMOVE;
}

/* Begin the delay once the first English heading has been drawn. */
static gboolean start_picker_intro(GtkWidget *widget, cairo_t *cr, gpointer data)
{
   (void)cr;
   (void)data;
   g_clear_signal_handler(&picker_intro_draw,widget);
   picker_intro_timer=g_timeout_add(PICKER_INTRO_MS,finish_picker_intro,NULL);
   return FALSE;
}

/* Remember the first input and preview immediately if the intro has ended. */
static void note_picker_input(void)
{
   if (!waiting_for_picker_input) return;
   waiting_for_picker_input=FALSE;
   if (!picker_intro_draw && !picker_intro_timer) start_ticking();
}

/* Observe motion without treating pointer crossings as input. */
static void picker_motion(GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
   (void)controller;
   (void)x;
   (void)y;
   (void)data;
   note_picker_input();
}

/* Observe key presses before language buttons handle their shortcuts. */
static gboolean picker_key(GtkEventControllerKey *controller, guint key, guint code, GdkModifierType state, gpointer data)
{
   (void)controller;
   (void)key;
   (void)code;
   (void)state;
   (void)data;
   note_picker_input();
   return FALSE;
}

/* Fade the whole foreground across the language boundary and just the form otherwise. */
static void change_page(enum Page page, unsigned language, int trigger, int focus,
                        const char *username)
{
   if (transition.start) return;
   transition.next=page;
   transition.language=language;
   transition.focus=focus;
   transition.username=username;
   transition.swapped=FALSE;
   scene.activating=trigger;
   if (!scene.motion) {
      swap_page();
      finish_transition();
      return;
   }
   scene.fading_panel=scene.page!=LANGUAGES && page!=LANGUAGES;
   transition.start=g_get_monotonic_time();
   update_controls();
   start_ticking();
}

/* Publish the session language for immediate use and background persistence. */
static void select_language(unsigned index)
{
   set_picker_title(index);
   if (manager) {
      g_autofree char *locale=g_strconcat("LANG=",language_at(&scene,index)->locale,"\n",NULL);
      g_autoptr(GError) error=NULL;
      if (!g_file_set_contents_full(GREETER_RUNTIME_LOCALE_CONF,locale,-1,G_FILE_SET_CONTENTS_CONSISTENT,0644,&error)) {
         g_warning("Could not publish the sign-in language: %s",error->message);
         feedback("Could not select the system language.",TRUE);
         return;
      }
   }
   scene.status=NULL;
   change_page(ACCOUNTS,index,CONTROL_COUNT+index,-1,NULL);
}

/* Reject an incomplete exchange even if a PAM module reports success without a password. */
static void reject_attempt(void)
{
   attempt=REJECTING;
   if (!lightdm_greeter_cancel_authentication(manager,NULL)) gtk_main_quit();
}

/* Respond to the local PAM password prompt with the current form or shortcut credential. */
static void show_prompt(LightDMGreeter *greeter, const char *prompt, LightDMPromptType type, gpointer data)
{
   (void)prompt;
   (void)data;
   if (attempt==REJECTING) return;
   if (attempt!=AWAITING_PASSWORD || type!=LIGHTDM_PROMPT_TYPE_SECRET) {
      reject_attempt();
      return;
   }
   GtkEntry *field=GTK_ENTRY(scene.buttons[PASSWORD].widget);
   const char *password=shortcut>=0 ? default_passwords[shortcut] : gtk_entry_get_text(field);
   attempt=PASSWORD_SENT;
   gboolean sent=lightdm_greeter_respond(greeter,password,NULL);
   gtk_entry_set_text(field,"");
   if (!sent) reject_attempt();
}

/* Return a failed shortcut to the same form with its account already filled in. */
static void authentication_complete(LightDMGreeter *greeter, gpointer data)
{
   (void)data;
   gboolean supplied=attempt==PASSWORD_SENT;
   attempt=IDLE;
   gtk_entry_set_text(GTK_ENTRY(scene.buttons[PASSWORD].widget),"");
   if (supplied && lightdm_greeter_get_is_authenticated(greeter)) {
      attempt=STARTING_SESSION;
      handoff_start=g_get_monotonic_time();
      start_ticking();
      return;
   }
   if (shortcut>=0) {
      change_page(CREDENTIALS,scene.language,-1,PASSWORD,accounts[shortcut]);
   } else {
      show_password(FALSE);
      feedback("Sign-in failed. Check your username and password.",TRUE);
      gtk_widget_grab_focus(scene.buttons[PASSWORD].widget);
   }
}

/* Start an explicit, serialized LightDM authentication request. */
static void authenticate(int account)
{
   if (attempt!=IDLE) return;
   shortcut=account;
   GtkEntry *user=GTK_ENTRY(scene.buttons[USERNAME].widget), *password=GTK_ENTRY(scene.buttons[PASSWORD].widget);
   g_autofree char *username=account>=0 ? g_strdup(accounts[account]) : g_strdup(gtk_entry_get_text(user));
   if (!*g_strstrip(username)) {
      gtk_widget_grab_focus(GTK_WIDGET(user));
      feedback(copy(&scene,USER_REQUIRED),TRUE);
      return;
   }
   if (account<0 && !gtk_entry_get_text_length(password)) {
      gtk_widget_grab_focus(GTK_WIDGET(password));
      feedback(copy(&scene,PASSWORD_REQUIRED),TRUE);
      return;
   }
   if (!manager) {
      feedback("Sign-in is unavailable in this preview.",FALSE);
      return;
   }
   attempt=AWAITING_PASSWORD;
   show_password(FALSE);
   feedback("Signing in…",FALSE);
   if (!lightdm_greeter_authenticate(manager,username,NULL)) {
      attempt=IDLE;
      gtk_entry_set_text(password,"");
      feedback("Could not contact the display manager.",TRUE);
   }
}

/* Follow the mockup's shortcut order and wrap arrows within each group. */
static gboolean language_key(GtkWidget *widget, GdkEventKey *key, gpointer data)
{
   (void)widget;
   int direction=0;
   if (key->keyval==GDK_KEY_Left || key->keyval==GDK_KEY_Up) direction=-1;
   if (key->keyval==GDK_KEY_Right || key->keyval==GDK_KEY_Down) direction=1;
   if (!direction) return FALSE;
   unsigned index=GPOINTER_TO_UINT(data), count=scene.languages->len;
   int order=language_at(&scene,index)->shortcut;
   if (order) {
      int next=(order-1+direction+6)%6+1;
      for (unsigned i=0; i<count; i++)
         if (language_at(&scene,i)->shortcut==next) index=i;
   } else {
      do { index=(index+count+direction)%count; }
      while (language_at(&scene,index)->shortcut);
   }
   gtk_widget_grab_focus(language_at(&scene,index)->control.widget);
   return TRUE;
}

/* Place the two actions over the scene and return focus when the menu closes. */
static void show_power(gboolean visible)
{
   scene.power=visible;
   update_controls();
   if (visible) {
      atk_object_set_name(gtk_widget_get_accessible(scene.buttons[RESTART].widget),copy(&scene,RESTART_LABEL));
      atk_object_set_name(gtk_widget_get_accessible(scene.buttons[SHUT_DOWN].widget),copy(&scene,SHUT_DOWN_LABEL));
      for (int i=RESTART; i<=SHUT_DOWN; i++) gdk_window_raise(gtk_button_get_event_window(GTK_BUTTON(scene.buttons[i].widget)));
   }
   gtk_widget_grab_focus(scene.buttons[visible ? RESTART : POWER].widget);
}

/* Use LightDM's ordinary logind power operations. */
static void power_action(gboolean restart)
{
   show_power(FALSE);
   if (!manager) {
      feedback("Power actions are unavailable in this preview.",FALSE);
      return;
   }
   if (!(restart ? lightdm_restart(NULL) : lightdm_shutdown(NULL)))
      feedback(restart ? "Could not restart Slax." : "Could not shut down Slax.",TRUE);
}

/* Route pointer and keyboard activation through the same buttons. */
static void activate(GtkWidget *widget, gpointer data)
{
   (void)widget;
   if (transition.start || attempt!=IDLE) return;
   int action=GPOINTER_TO_INT(data);
   if (scene.power && action!=POWER && action!=RESTART && action!=SHUT_DOWN) {
      show_power(FALSE);
      return;
   }
   if (action>=CONTROL_COUNT) {
      select_language(action-CONTROL_COUNT);
      return;
   }
   switch (action) {
      case ROOT: case GUEST: authenticate(action); break;
      case OTHER: change_page(CREDENTIALS,scene.language,OTHER,USERNAME,NULL); break;
      case BACK:
         if (scene.page==CREDENTIALS) change_page(ACCOUNTS,scene.language,BACK,OTHER,NULL);
         else change_page(LANGUAGES,scene.english,BACK,-1,NULL);
         break;
      case SIGN_IN: authenticate(-1); break;
      case EYE: {
         GtkEntry *entry=GTK_ENTRY(scene.buttons[PASSWORD].widget);
         show_password(!gtk_entry_get_visibility(entry));
         gtk_widget_grab_focus(GTK_WIDGET(entry));
         break;
      }
      case KEYBOARD:
         if (scene.page!=LANGUAGES) change_page(LANGUAGES,scene.english,KEYBOARD,-1,NULL);
         break;
      case POWER: show_power(!scene.power); break;
      case RESTART: case SHUT_DOWN: power_action(action==RESTART); break;
   }
}

/* Consume a press outside the power menu before an underlying control sees it. */
static void power_press(GtkGestureMultiPress *gesture, gint count, gdouble x, gdouble y, gpointer data)
{
   (void)count;
   (void)data;
   if (!scene.power) return;
   x=(x-scene.monitor.x)/scene.scale;
   y=(y-scene.monitor.y)/scene.scale;
   Rect menu=scene.menu;
   if (x>=menu.x && x<menu.x+menu.w && y>=menu.y && y<menu.y+menu.h) return;
   gtk_gesture_set_state(GTK_GESTURE(gesture),GTK_EVENT_SEQUENCE_CLAIMED);
   show_power(FALSE);
}

/* Return one step from either sign-in view. */
static gboolean window_key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
   (void)data;
   if (event->keyval!=GDK_KEY_Escape || attempt!=IDLE || transition.start) return FALSE;
   GtkWidget *focused=gtk_window_get_focus(GTK_WINDOW(widget));
   if (GTK_IS_ENTRY(focused) && gtk_entry_im_context_filter_keypress(GTK_ENTRY(focused),event)) return TRUE;
   if (scene.power) show_power(FALSE);
   else if (scene.page==CREDENTIALS) activate(NULL,GINT_TO_POINTER(BACK));
   else return FALSE;
   return TRUE;
}

/* Match the reference pointer feedback on native buttons. */
static void button_realized(GtkButton *button, gpointer data)
{
   (void)data;
   gdk_window_set_cursor(gtk_button_get_event_window(button),pointer);
}

/* Redraw the canvas when GTK changes the hover, active or focus state. */
static void state_changed(GtkWidget *widget, GtkStateFlags previous, gpointer data)
{
   (void)widget;
   (void)previous;
   int id=GPOINTER_TO_INT(data);
   if (id==ROOT || id==GUEST || id==BACK) redraw_control(id);
   else gtk_widget_queue_draw(scene.canvas);
   start_ticking();
}

/* Redraw the painted placeholder and remove stale validation on edits. */
static void entry_changed(GtkEditable *entry, gpointer data)
{
   (void)entry;
   (void)data;
   if (!transition.start && attempt==IDLE) scene.status=NULL;
   gtk_widget_queue_draw(scene.canvas);
}

/* Add the real input widget over the canvas, with an accessible label. */
static void create_control(Control *control, int action, const char *label)
{
   GtkWidget *widget;
   if (action==USERNAME || action==PASSWORD) {
      widget=gtk_entry_new();
      gtk_style_context_add_class(gtk_widget_get_style_context(widget),action==PASSWORD ? "password" : "username");
      gtk_entry_set_width_chars(GTK_ENTRY(widget),0);
      gtk_entry_set_max_length(GTK_ENTRY(widget),action==PASSWORD ? 1024 : 96);
      if (action==PASSWORD) {
         gtk_entry_set_input_purpose(GTK_ENTRY(widget),GTK_INPUT_PURPOSE_PASSWORD);
         gtk_entry_set_visibility(GTK_ENTRY(widget),FALSE);
         g_object_set(widget,"im-module","gtk-im-context-simple",NULL);
      } else g_object_set(widget,"im-module",SLAX_IME,NULL);
      g_signal_connect(widget,"activate",G_CALLBACK(activate),GINT_TO_POINTER(SIGN_IN));
      g_signal_connect(widget,"changed",G_CALLBACK(entry_changed),NULL);
   } else {
      widget=action==KEYBOARD ? gtk_button_new_with_label("EN") : gtk_button_new();
      if (action==KEYBOARD) {
         gtk_widget_set_name(widget,"slax-greeter-keyboard");
         gtk_widget_set_focus_on_click(widget,FALSE);
      }
      g_signal_connect(widget,"clicked",G_CALLBACK(activate),GINT_TO_POINTER(action));
      g_signal_connect(widget,"realize",G_CALLBACK(button_realized),NULL);
   }
   gtk_style_context_add_class(gtk_widget_get_style_context(widget),"slax-greeter-control");
   atk_object_set_name(gtk_widget_get_accessible(widget),label);
   g_signal_connect(widget,"state-flags-changed",G_CALLBACK(state_changed),GINT_TO_POINTER(action));
   gtk_fixed_put(GTK_FIXED(scene.controls),widget,0,0);
   control->widget=widget;
}

/* Use the build's locale catalog and the mockup's localized strings. */
static gboolean load_languages(void)
{
   g_autoptr(GKeyFile) strings=g_key_file_new();
   if (!g_key_file_load_from_file(strings,GREETER_ASSETS "/strings.ini",G_KEY_FILE_NONE,NULL)) return FALSE;
   const char *keys[]={"picker","title","root","guest","other","username","password","sign-in","back",
                       "show-password","hide-password","username-required","password-required","restart","shut-down"};
   g_autofree char *content=NULL;
   if (!g_file_get_contents(GREETER_ASSETS "/languages.tsv",&content,NULL,NULL)) return FALSE;
   g_auto(GStrv) rows=g_strsplit(content,"\n",-1);
   scene.languages=g_array_new(FALSE,FALSE,sizeof(Language));
   for (char **row=rows; *row; row++) {
      if (!**row || **row=='#') continue;
      g_auto(GStrv) fields=g_strsplit(*row,"\t",5);
      unsigned count=g_strv_length(fields);
      if (count!=5) return FALSE;
      Language language={.locale=g_strconcat(fields[0],".UTF-8",NULL),.tag=g_strdup(fields[1]),
                         .name=g_strdup(fields[2]),.shortcut=atoi(fields[3])};
      for (int i=0; i<COPY_COUNT; i++) {
         language.copy[i]=g_key_file_get_string(strings,language.tag,keys[i],NULL);
         if (!language.copy[i]) return FALSE;
      }
      if (!strcmp(language.tag,"en")) scene.english=scene.languages->len;
      g_array_append_val(scene.languages,language);
   }
   scene.language=scene.title=scene.english;
   language_at(&scene,scene.english)->heading.hot=TRUE;
   return scene.languages->len>0;
}

/* Prefer the active sign-in locale and resolve it against the picker catalog. */
static int configured_language(void)
{
   struct stat runtime;
   char *path=GREETER_LOCALE_CONF;
   if (manager && !stat(GREETER_RUNTIME_LOCALE_CONF,&runtime) && runtime.st_size>0) path=GREETER_RUNTIME_LOCALE_CONF;
   char *argv[]={"/usr/bin/awk","-f",GREETER_ASSETS "/locale-language.awk",path,NULL};
   g_autofree char *locale=NULL;
   int status;
   if (!g_spawn_sync(NULL,argv,NULL,G_SPAWN_STDERR_TO_DEV_NULL,NULL,NULL,&locale,NULL,&status,NULL) ||
       !g_spawn_check_wait_status(status,NULL)) return -1;
   g_strstrip(locale);
   size_t length=strcspn(locale,".");
   if (g_ascii_strcasecmp(locale+length,".UTF-8") && g_ascii_strcasecmp(locale+length,".utf8")) return -1;
   for (unsigned i=0; i<scene.languages->len; i++) {
      const char *candidate=language_at(&scene,i)->locale;
      if (strcspn(candidate,".")==length && !strncmp(candidate,locale,length)) return i;
   }
   return -1;
}

/* Keep native entry text and insets at the same scale as the painted form. */
static void apply_css(void)
{
   double scale=scene.scale;
   g_autofree char *css=g_strdup_printf(
      "#slax-greeter { background:#283b25; }"
      ".slax-greeter-control { padding:0; margin:0; min-height:0; min-width:0;"
      "background:none; border:none; box-shadow:none; text-shadow:none; outline:none; color:#f4f9ef;"
      "caret-color:#f4f9ef; font-family:'DejaVu Sans', Garuda, 'WenQuanYi Micro Hei'; font-size:%dpx; }"
      "#slax-greeter entry { padding-left:%dpx; padding-right:%dpx; }"
      "#slax-greeter entry.password { padding-right:%dpx; }"
      "#slax-greeter entry selection { background:#d7edb5; color:#193224; }"
      "#slax-greeter-keyboard { font-size:%dpx; }"
      "#slax-greeter-keyboard:hover, #slax-greeter-keyboard:focus { color:#d7edb5; }",
      (int)round(16*scale),(int)round(13*scale),(int)round(13*scale),(int)round(47*scale),(int)round(14*scale));
   gtk_css_provider_load_from_data(style,css,-1,NULL);
}

/* Cover the X root and fit the reference layouts on the primary output. */
static void resize(GdkScreen *screen, gpointer data)
{
   (void)data;
   GdkWindow *root=gdk_screen_get_root_window(screen);
   int width, height;
   gdk_window_get_geometry(root,NULL,NULL,&width,&height);
   GdkDisplay *display=gdk_screen_get_display(screen);
   GdkMonitor *primary=gdk_display_get_primary_monitor(display);
   if (!primary) primary=gdk_display_get_monitor(display,0);
   scene.monitor=(GdkRectangle){0,0,width,height};
   if (primary) gdk_monitor_get_geometry(primary,&scene.monitor);
   gtk_window_move(GTK_WINDOW(scene.window),0,0);
   gtk_window_resize(GTK_WINDOW(scene.window),width,height);
   arrange_scene(&scene);
   apply_css();
   render_background(&scene,width,height);
   gtk_widget_queue_draw(scene.canvas);
}

/* Start the unprivileged greeter. Preview mode never connects to LightDM. */
int main(int argc, char **argv)
{
   gboolean preview=argc==2 && !strcmp(argv[1],"--preview");
   if (argc!=1 && !preview) {
      g_printerr("Usage: slax-greeter [--preview]\n");
      return 2;
   }
   gdk_set_allowed_backends("x11");
   g_setenv("GDK_SCALE","1",TRUE);
   g_setenv("XCURSOR_THEME","Windows-Modern-Light",TRUE);
   g_setenv("XCURSOR_SIZE","32",TRUE);
   g_setenv("XMODIFIERS","@im=" SLAX_GREETER_IME,TRUE);
   gtk_init(NULL,NULL);
   g_object_get(gtk_settings_get_default(),"gtk-enable-animations",&scene.motion,NULL);
   if (!preview) {
      g_autoptr(GError) error=NULL;
      manager=lightdm_greeter_new();
      if (!lightdm_greeter_connect_to_daemon_sync(manager,&error)) {
         g_printerr("Could not connect to LightDM: %s\n",error->message);
         return 1;
      }
      g_signal_connect(manager,"show-prompt",G_CALLBACK(show_prompt),NULL);
      g_signal_connect(manager,"authentication-complete",G_CALLBACK(authentication_complete),NULL);
   }

   scene.wallpaper=gdk_pixbuf_new_from_file(GREETER_WALLPAPER,NULL);
   scene.clover=gdk_pixbuf_new_from_file_at_size(GREETER_ASSETS "/slax.ico",128,128,NULL);
   scene.wordmark=gdk_pixbuf_new_from_file(GREETER_ASSETS "/wordmark.png",NULL);
   scene.icons=rsvg_handle_new_from_file(GREETER_ASSETS "/icons.svg",NULL);
   if (!scene.wallpaper || !scene.clover || !scene.wordmark || !scene.icons || !load_languages()) {
      g_printerr("Could not load Slax greeter assets.\n");
      return 1;
   }
   int language=configured_language();
   const char *locale=language>=0 ? language_at(&scene,language)->locale : "C.UTF-8";
   g_autoptr(GError) input_error=NULL;
   g_autoptr(GSubprocess) ime=g_subprocess_new(G_SUBPROCESS_FLAGS_NONE,&input_error,
                                              SLAX_CJK_PROGRAM,"--greeter",locale,NULL);
   if (!ime) g_warning("Could not start sign-in input: %s",input_error->message);

   scene.window=gtk_window_new(GTK_WINDOW_TOPLEVEL);
   gtk_widget_set_name(scene.window,"slax-greeter");
   gtk_window_set_title(GTK_WINDOW(scene.window),"Sign in");
   gtk_window_set_decorated(GTK_WINDOW(scene.window),FALSE);
   gtk_window_set_resizable(GTK_WINDOW(scene.window),TRUE);
   GtkWidget *overlay=gtk_overlay_new();
   gtk_container_add(GTK_CONTAINER(scene.window),overlay);
   scene.canvas=gtk_drawing_area_new();
   gtk_widget_set_can_focus(scene.canvas,TRUE);
   atk_object_set_name(gtk_widget_get_accessible(scene.canvas),copy(&scene,PICKER));
   gtk_container_add(GTK_CONTAINER(overlay),scene.canvas);
   scene.controls=gtk_fixed_new();
   gtk_overlay_add_overlay(GTK_OVERLAY(overlay),scene.controls);
   scene.text=gtk_widget_create_pango_layout(scene.canvas,NULL);
   PangoContext *context=pango_layout_get_context(scene.text);
   pango_context_set_round_glyph_positions(context,FALSE);
   cairo_font_options_t *font=cairo_font_options_create();
   cairo_font_options_set_antialias(font,CAIRO_ANTIALIAS_GRAY);
   cairo_font_options_set_hint_style(font,CAIRO_HINT_STYLE_SLIGHT);
   cairo_font_options_set_hint_metrics(font,CAIRO_HINT_METRICS_OFF);
   pango_cairo_context_set_font_options(context,font);
   cairo_font_options_destroy(font);
   GdkScreen *screen=gtk_widget_get_screen(scene.window);
   style=gtk_css_provider_new();
   gtk_style_context_add_provider_for_screen(screen,GTK_STYLE_PROVIDER(style),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
   pointer=gdk_cursor_new_from_name(gdk_screen_get_display(screen),"pointer");
   const char *labels[]={"root","guest","Sign in with another account","Username","Password",
                        "Show password","Sign in","Back","Choose a language","Power","Restart","Shut down"};
   for (int i=ROOT; i<=BACK; i++) create_control(&scene.buttons[i],i,labels[i]);
   for (int order=1; order<=7; order++) {
      for (unsigned i=0; i<scene.languages->len; i++) {
         Language *language=language_at(&scene,i);
         if (language->shortcut!=order%7) continue;
         create_control(&language->control,CONTROL_COUNT+i,language->name);
         g_signal_connect(language->control.widget,"key-press-event",G_CALLBACK(language_key),GUINT_TO_POINTER(i));
      }
   }
   for (int i=KEYBOARD; i<CONTROL_COUNT; i++) create_control(&scene.buttons[i],i,labels[i]);
   fbkeyboard_start(scene.buttons[KEYBOARD].widget,locale);
   /* Follow the mockup's control order even though Back is drawn above the heading. */
   g_autoptr(GList) chain=gtk_container_get_children(GTK_CONTAINER(scene.controls));
   G_GNUC_BEGIN_IGNORE_DEPRECATIONS
   gtk_container_set_focus_chain(GTK_CONTAINER(scene.controls),chain);
   G_GNUC_END_IGNORE_DEPRECATIONS
   gtk_widget_set_tooltip_text(scene.buttons[POWER].widget,"Power");
   gtk_widget_set_tooltip_text(scene.buttons[KEYBOARD].widget,"Choose a language");
   g_signal_connect(scene.canvas,"draw",G_CALLBACK(draw_scene),&scene);
   g_autoptr(GtkGesture) outside=gtk_gesture_multi_press_new(scene.window);
   gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(outside),0);
   gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(outside),GTK_PHASE_CAPTURE);
   g_signal_connect(outside,"pressed",G_CALLBACK(power_press),NULL);
   g_autoptr(GtkEventController) motion=gtk_event_controller_motion_new(scene.window);
   gtk_event_controller_set_propagation_phase(motion,GTK_PHASE_CAPTURE);
   g_signal_connect(motion,"motion",G_CALLBACK(picker_motion),NULL);
   g_autoptr(GtkEventController) keys=gtk_event_controller_key_new(scene.window);
   gtk_event_controller_set_propagation_phase(keys,GTK_PHASE_CAPTURE);
   g_signal_connect(keys,"key-pressed",G_CALLBACK(picker_key),NULL);
   g_signal_connect(scene.window,"key-press-event",G_CALLBACK(window_key),NULL);
   g_signal_connect(scene.window,"set-focus",G_CALLBACK(focus_changed),NULL);
   g_signal_connect(scene.window,"destroy",G_CALLBACK(gtk_main_quit),NULL);
   g_signal_connect(screen,"size-changed",G_CALLBACK(resize),NULL);
   g_signal_connect(screen,"monitors-changed",G_CALLBACK(resize),NULL);
   resize(screen,NULL);
   gtk_widget_show_all(overlay);
   if (language>=0) {
      transition.next=ACCOUNTS;
      transition.language=language;
      swap_page();
   } else update_controls();
   gtk_widget_grab_focus(scene.canvas);
   gtk_widget_realize(scene.window);
   GdkWindow *window=gtk_widget_get_window(scene.window);
   g_autoptr(GdkCursor) arrow=gdk_cursor_new_from_name(gdk_window_get_display(window),"left_ptr");
   gdk_window_set_cursor(window,arrow);
   if (scene.page==LANGUAGES) {
      waiting_for_picker_input=TRUE;
      picker_intro_draw=g_signal_connect_after(scene.canvas,"draw",G_CALLBACK(start_picker_intro),NULL);
   }
   gtk_widget_show(scene.window);
   if (!preview) gdk_window_focus(window,GDK_CURRENT_TIME);
   gtk_main();
   g_clear_handle_id(&picker_intro_timer,g_source_remove);
   if (ime) g_subprocess_force_exit(ime);
   return 0;
}
