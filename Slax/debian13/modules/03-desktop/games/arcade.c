#include "arcade.h"
#include <pango/pangocairo.h>
#include <string.h>

#define APP_ID "org.slax.Arcade"
#define APP_TITLE N_("Games")
#define APP_ICON "slax-arcade"

enum { WIDTH=928, HEIGHT=638, HOME_W=800, HOME_H=360, BOARD_X=24, BOARD_Y=100, SIDE_X=BOARD_X+STATS_X, BUTTON_Y=562,
       GAMES_X=792, GAMES_Y=26, GAMES_W=112, SOUND_X=526, SOUND_W=126 };
static const Game *const games[]={&pulse_breaker, &stack_circuit, &prism_shift, &maze_relay};

typedef struct
{
   Arcade runs[G_N_ELEMENTS(games)], *arcade;
   GtkWidget *chooser_window, *game_window, *canvas, *cards[G_N_ELEMENTS(games)];
   guint tick;
   gint64 frame_time;
   double pointer_x, pointer_y, scroll_delta;
   gboolean muted;
} Session;

/* Keyboard state is shared by the continuous movement games. */
gboolean held(const Arcade *a, guint key)
{
   for (guint i=0; i<G_N_ELEMENTS(a->keys); i++)
      if (a->keys[i]==key) return TRUE;
   return FALSE;
}

/* Keep colors and coordinates in logical pixels across window sizes. */
void ink(cairo_t *cr, guint rgb, double alpha)
{
   cairo_set_source_rgba(cr, (rgb>>16)/255.0, ((rgb>>8)&255)/255.0, (rgb&255)/255.0, alpha);
}

void rounded(cairo_t *cr, double x, double y, double w, double h, double r)
{
   cairo_new_sub_path(cr);
   cairo_arc(cr, x+w-r, y+r, r, -G_PI_2, 0);
   cairo_arc(cr, x+w-r, y+h-r, r, 0, G_PI_2);
   cairo_arc(cr, x+r, y+h-r, r, G_PI_2, G_PI);
   cairo_arc(cr, x+r, y+r, r, G_PI, 3*G_PI_2);
   cairo_close_path(cr);
}

/* Fill and outline the same rounded path with a consistent stroke weight. */
void box(cairo_t *cr, double x, double y, double w, double h, double r, guint rgb)
{
   rounded(cr, x, y, w, h, r);
   ink(cr, rgb, 1);
   cairo_fill(cr);
}

void ring(cairo_t *cr, double x, double y, double w, double h, double r, guint rgb)
{
   rounded(cr, x, y, w, h, r);
   ink(cr, rgb, 1);
   cairo_set_line_width(cr, 1);
   cairo_stroke(cr);
}

/* Circles serve as status marks, particles and game pieces. */
void dot(cairo_t *cr, double x, double y, double r, guint rgb, double alpha)
{
   cairo_new_sub_path(cr);
   cairo_arc(cr, x, y, r, 0, 2*G_PI);
   ink(cr, rgb, alpha);
   cairo_fill(cr);
}

/* Fit text to a fixed game panel while preserving its proportions. */
void fitted_text(cairo_t *cr, double x, double y, int size, guint rgb, gboolean bold,
                 double align, const char *label, int max_width, int max_height)
{
   PangoLayout *layout=pango_cairo_create_layout(cr);
   PangoFontDescription *font=pango_font_description_new();
   pango_font_description_set_family(font, "Sans");
   pango_font_description_set_absolute_size(font, size*PANGO_SCALE);
   if (bold) pango_font_description_set_weight(font, PANGO_WEIGHT_SEMIBOLD);
   pango_layout_set_font_description(layout, font);
   pango_layout_set_text(layout, label, -1);
   pango_layout_set_alignment(layout, align==0.5 ? PANGO_ALIGN_CENTER : PANGO_ALIGN_LEFT);
   int width, height;
   pango_layout_get_pixel_size(layout, &width, &height);
   if (max_width && width>max_width && 2*height<=max_height)
   {
      pango_layout_set_width(layout, max_width*PANGO_SCALE);
      pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
      pango_layout_get_pixel_size(layout, &width, &height);
   }
   double scale=1;
   if (max_width && width>max_width) scale=(double)max_width/width;
   if (max_height && height>max_height) scale=MIN(scale,(double)max_height/height);
   cairo_save(cr);
   cairo_translate(cr, x-width*align*scale, y);
   cairo_scale(cr, scale, scale);
   cairo_move_to(cr, 0, 0);
   ink(cr, rgb, 1);
   pango_cairo_show_layout(cr, layout);
   cairo_restore(cr);
   pango_font_description_free(font);
   g_object_unref(layout);
}

/* Use the installed UI font for ordinary unconstrained labels. */
void text(cairo_t *cr, double x, double y, int size, guint rgb, gboolean bold, double align, const char *label)
{
   fitted_text(cr,x,y,size,rgb,bold,align,label,0,0);
}

/* Draw numeric counters with the same baseline as other text. */
void number(cairo_t *cr, double x, double y, int size, guint rgb, double align, guint value)
{
   char label[16];
   g_snprintf(label, sizeof label, "%u", value);
   text(cr, x, y, size, rgb, TRUE, align, label);
}

/* A zero meter retains its track and a full meter fills it exactly. */
void meter(cairo_t *cr, double x, double y, double w, double value, guint rgb)
{
   box(cr, x, y, w, 7, 3.5, 0x29354a);
   double width=w*CLAMP(value, 0, 1);
   if (width>0) box(cr, x, y, width, 7, MIN(3.5, width/2), rgb);
}

/* Draw each board's background grid in one stroke. */
void grid(cairo_t *cr, double x, double y, double w, double h, double spacing, guint rgb)
{
   for (double col=spacing; col<w; col+=spacing)
   {
      cairo_move_to(cr, x+col, y);
      cairo_line_to(cr, x+col, y+h);
   }
   for (double row=spacing; row<h; row+=spacing)
   {
      cairo_move_to(cr, x, y+row);
      cairo_line_to(cr, x+w, y+row);
   }
   ink(cr, rgb, 1);
   cairo_set_line_width(cr, 1);
   cairo_stroke(cr);
}

/* Fit the same logical canvas to both the input and the drawing surface. */
static double transform(GtkWidget *widget, double *x, double *y)
{
   int width=gtk_widget_get_allocated_width(widget), height=gtk_widget_get_allocated_height(widget);
   double zoom=MIN((double)width/WIDTH, (double)height/HEIGHT);
   *x=(width-WIDTH*zoom)/2;
   *y=(height-HEIGHT*zoom)/2;
   return zoom;
}

/* Test a control after converting the pointer to logical coordinates. */
gboolean inside(double x, double y, double left, double top, double w, double h)
{
   return x>=left && x<left+w && y>=top && y<top+h;
}

/* Button hover and disabled treatment follow the same visual language throughout. */
static void button(Session *s, cairo_t *cr, double x, double y, double w, const char *caption, gboolean primary, gboolean enabled)
{
   gboolean hover=enabled && inside(s->pointer_x, s->pointer_y, x, y, w, 46);
   guint accent=s->arcade->game->accent;
   guint fill=primary && enabled ? (hover ? INK : accent) : (hover ? 0x28374e : 0x1b2537);
   box(cr, x, y, w, 46, 9, fill);
   if (!primary || !enabled) ring(cr, x+0.5, y+0.5, w-1, 45, 9, 0x33435c);
   fitted_text(cr, x+w/2, y+13, 15, !enabled ? 0x687a93 : primary ? 0x131b29 : INK, TRUE, 0.5, caption, w-16, 25);
}

/* Prompt only when play is paused or waiting for the next round. */
static void overlay(Session *s, cairo_t *cr)
{
   Arcade *a=s->arcade;
   const char *title=_("Paused"), *message=_("Resume with Space or Esc."), *action=_("Resume");
   if (a->phase==STAGE_DONE)
   {
      title=_("Stage cleared");
      message=_("Your score carries forward to the next stage.");
      action=_("Continue");
   }
   else if (a->phase==GAME_OVER)
   {
      title=_("Game over");
      message=_("Start a new run to beat your best score.");
      action=_("Play again");
   }
   ink(cr, 0x080c16, 0.72);
   cairo_paint(cr);
   double x=BOARD_X+76, y=BOARD_Y+147, mid=BOARD_X+BOARD_W/2;
   box(cr, x, y+8, 480, 202, 18, 0x0b111e);
   box(cr, x, y, 480, 202, 18, 0x1a2538);
   ring(cr, x+0.5, y+0.5, 479, 201, 18, 0x384c67);
   box(cr, mid-22, y+20, 44, 4, 2, a->game->accent);
   fitted_text(cr, mid, y+36, 27, INK, TRUE, 0.5, title, 438, 34);
   fitted_text(cr, mid, y+81, 15, MUTED, FALSE, 0.5, message, 438, 46);
   button(s, cr, mid-94, y+137, 188, action, TRUE, TRUE);
}

/* Paint the common score and input panels around the game's vector board. */
static gboolean draw(GtkWidget *widget, cairo_t *cr, gpointer data)
{
   Session *s=data;
   Arcade *a=s->arcade;
   if (!a) return FALSE;
   double x, y, zoom=transform(widget, &x, &y);
   ink(cr, 0x101827, 1);
   cairo_paint(cr);
   cairo_translate(cr, x, y);
   cairo_scale(cr, zoom, zoom);
   cairo_pattern_t *wash=cairo_pattern_create_linear(0, 0, WIDTH, HEIGHT);
   cairo_pattern_add_color_stop_rgb(wash, 0, 0.105, 0.150, 0.231);
   cairo_pattern_add_color_stop_rgb(wash, 1, 0.056, 0.080, 0.134);
   cairo_rectangle(cr, 0, 0, WIDTH, HEIGHT);
   cairo_set_source(cr, wash);
   cairo_fill(cr);
   cairo_pattern_destroy(wash);

   box(cr, 24, 28, 6, 43, 3, a->game->accent);
   fitted_text(cr, 46, 28, 32, INK, TRUE, 0, _(a->game->title), SOUND_X-64, 42);
   fitted_text(cr, 769, 23, 14, MUTED, TRUE, 1, _(a->game->stage_label), 97, 19);
   number(cr, 769, 42, 27, a->game->accent, 1, a->stage);
   button(s, cr, SOUND_X, GAMES_Y, SOUND_W, s->muted ? _("Unmute (M)") : _("Mute (M)"), FALSE, TRUE);
   button(s, cr, GAMES_X, GAMES_Y, GAMES_W, _("Games (G)"), FALSE, TRUE);
   cairo_save(cr);
   rounded(cr, BOARD_X, BOARD_Y, BOARD_W, BOARD_H, 14);
   cairo_clip(cr);
   cairo_save(cr);
   cairo_translate(cr, BOARD_X, BOARD_Y);
   a->game->board(a, cr);
   cairo_restore(cr);
   if (a->phase!=PLAYING) overlay(s, cr);
   cairo_restore(cr);
   ring(cr, BOARD_X+0.5, BOARD_Y+0.5, BOARD_W-1, BOARD_H-1, 14, 0x32455e);

   box(cr, SIDE_X, 100, SIDE_W, 112, 14, 0x1b2639);
   fitted_text(cr, SIDE_X+16, 117, 14, MUTED, TRUE, 0, _("Score"), SIDE_W-32, 18);
   number(cr, SIDE_X+16, 137, a->score>=10000000 ? 20 : 29, INK, 0, a->score);
   fitted_text(cr, SIDE_X+16, 180, 13, MUTED, FALSE, 0, _("Best"), SIDE_W-148, 18);
   number(cr, SIDE_X+SIDE_W-16, 175, 20, a->game->accent, 1, a->best);

   box(cr, SIDE_X, BOARD_Y+STATS_Y, SIDE_W, 135, 14, 0x1b2639);
   cairo_save(cr);
   cairo_translate(cr, SIDE_X, BOARD_Y+STATS_Y);
   a->game->stats(a, cr);
   cairo_restore(cr);

   box(cr, SIDE_X, 371, SIDE_W, 178, 14, 0x1b2639);
   fitted_text(cr, SIDE_X+16, 387, 14, INK, TRUE, 0, _("Controls"), SIDE_W-32, 18);
   fitted_text(cr, SIDE_X+16, 412, 14, MUTED, FALSE, 0, _(a->game->controls), SIDE_W-32, 104);
   fitted_text(cr, SIDE_X+16, 521, 13, MUTED, FALSE, 0, _("Esc: pause  ·  R: new game"), SIDE_W-32, 18);
   button(s, cr, SIDE_X, BUTTON_Y, 106, a->phase==PAUSED ? _("Resume") : _("Pause"), FALSE,
          a->phase==PLAYING || a->phase==PAUSED);
   button(s, cr, SIDE_X+116, BUTTON_Y, 116, _("New game"), FALSE, TRUE);
   return FALSE;
}

/* Keep the existing per-game score files under the unified launcher. */
static char *score_file(const Arcade *a)
{
   return g_build_filename(g_get_user_state_dir(), "slax-games", a->game->id, NULL);
}

/* Persist each game's best score independently using an atomic replacement. */
static void save_score(Arcade *a)
{
   if (a->best<=a->saved_best) return;
   g_autofree char *path=score_file(a);
   g_autofree char *dir=g_path_get_dirname(path);
   if (g_mkdir_with_parents(dir, 0700)<0) return;
   char value[24];
   int length=g_snprintf(value, sizeof value, "%u\n", a->best);
   if (g_file_set_contents_full(path, value, length, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL))
      a->saved_best=a->best;
}

/* Keep the chooser, paused games and unfocused windows silent. */
static void sync_sound(Session *s)
{
   Arcade *a=s->arcade;
   gboolean ready=a && !s->muted && gtk_window_is_active(GTK_WINDOW(s->game_window));
   sound_set(a ? a->game->track : TRACK_NONE, ready && a->phase!=PAUSED, ready && a->phase==PLAYING);
}

/* Transpose the shared round cues to each soundtrack's tonic. */
static void round_sound(const Arcade *a, Phase before)
{
   if (a->phase==before) return;
   const int transpose[]={ [TRACK_BREAKER]=-3, [TRACK_CIRCUIT]=2, [TRACK_PRISM]=0, [TRACK_RELAY]=-1 };
   if (a->phase==STAGE_DONE) sound_play(FX_CLEAR, transpose[a->game->track]);
   if (a->phase==GAME_OVER) sound_play(FX_LOST, transpose[a->game->track]);
}

/* Stop requesting frames when a game is idle or its state has changed. */
static gboolean tick(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
   Session *s=data;
   Arcade *a=s->arcade;
   gint64 now=gdk_frame_clock_get_frame_time(clock);
   double dt=CLAMP((now-s->frame_time)/1000000.0, 0, 0.045);
   s->frame_time=now;
   Phase before=a->phase;
   gboolean more=a->phase==PLAYING && a->game->step(a, dt);
   if (a->phase!=before)
   {
      round_sound(a, before);
      sync_sound(s);
   }
   a->best=MAX(a->best, a->score);
   gtk_widget_queue_draw(widget);
   if (more && a->phase==PLAYING) return G_SOURCE_CONTINUE;
   s->tick=0;
   save_score(a);
   return G_SOURCE_REMOVE;
}

/* Resume frame callbacks after input, drawing once even for a static board. */
static void refresh(Session *s)
{
   Arcade *a=s->arcade;
   sync_sound(s);
   a->best=MAX(a->best, a->score);
   if (!s->tick && a->phase==PLAYING)
   {
      s->frame_time=gdk_frame_clock_get_frame_time(gtk_widget_get_frame_clock(s->canvas));
      s->tick=gtk_widget_add_tick_callback(s->canvas, tick, s, NULL);
   }
   if (a->phase!=PLAYING)
   {
      s->scroll_delta=0;
      save_score(a);
   }
   gtk_widget_queue_draw(s->canvas);
}

/* A new stage resets only the board. A new game also resets the score. */
static void setup(Arcade *a, gboolean restart)
{
   a->best=MAX(a->score, a->best);
   if (restart)
   {
      save_score(a);
      a->stage=1;
      a->score=0;
   }
   memset(a->state, 0, a->game->size);
   a->phase=PLAYING;
   a->game->setup(a);
}

/* Advance the action shown in the board's overlay. */
static void advance(Arcade *a)
{
   if (a->phase==GAME_OVER) setup(a, TRUE);
   else if (a->phase==STAGE_DONE)
   {
      a->stage++;
      setup(a, FALSE);
   }
   else a->phase=PLAYING;
}

/* Clear hover and drag input when the board stops accepting it. */
static void release_pointer(Arcade *a)
{
   if (a->game->pointer) a->game->pointer(a, RELEASE, -1, -1);
}

/* Freeze the current run while its board is hidden, keeping its progress. */
static void leave_game(Session *s)
{
   Arcade *a=s->arcade;
   if (!a) return;
   if (s->tick) gtk_widget_remove_tick_callback(s->canvas, s->tick);
   s->tick=0;
   s->scroll_delta=0;
   memset(a->keys, 0, sizeof a->keys);
   release_pointer(a);
   save_score(a);
   s->arcade=NULL;
   sync_sound(s);
}

/* Set geometry before mapping either window, centered on the previous view. */
static void place_window(GtkWidget *widget, GtkWidget *anchor, gboolean home)
{
   GtkWindow *window=GTK_WINDOW(widget);
   GdkDisplay *display=gtk_widget_get_display(widget);
   GdkWindow *surface=anchor ? gtk_widget_get_window(anchor) : NULL;
   GdkMonitor *monitor=surface ? gdk_display_get_monitor_at_window(display, surface) : gdk_display_get_primary_monitor(display);
   if (!monitor) monitor=gdk_display_get_monitor(display, 0);
   GdkRectangle work={0,0,WIDTH+32,HEIGHT+48};
   if (monitor) gdk_monitor_get_workarea(monitor, &work);
   double zoom=CLAMP(MIN((work.width-32.0)/WIDTH, (work.height-48.0)/HEIGHT), 0.64, 1);
   int width=home ? HOME_W : WIDTH*zoom, height=home ? HOME_H : HEIGHT*zoom;
   if (gtk_widget_get_realized(widget))
   {
      if (gtk_window_is_maximized(window)) gtk_window_unmaximize(window);
      gtk_window_resize(window, width, height);
   }
   else gtk_window_set_default_size(window, width, height);
   if (!surface)
   {
      gtk_window_set_position(window, GTK_WIN_POS_CENTER);
      return;
   }
   int x, y, old_width, old_height;
   gtk_window_get_position(GTK_WINDOW(anchor), &x, &y);
   gtk_window_get_size(GTK_WINDOW(anchor), &old_width, &old_height);
   gtk_window_set_position(window, GTK_WIN_POS_NONE);
   gtk_window_move(window,
      CLAMP(x+(old_width-width)/2, work.x, MAX(work.x, work.x+work.width-width-8)),
      CLAMP(y+(old_height-height)/2, work.y, MAX(work.y, work.y+work.height-height-36)));
}

/* Return focus to the tile for the game the user just left. */
static void show_home(Session *s)
{
   guint card=s->arcade ? s->arcade-s->runs : 0;
   leave_game(s);
   if (s->game_window)
   {
      place_window(s->chooser_window, s->game_window, TRUE);
      gtk_widget_destroy(s->game_window);
      s->game_window=s->canvas=NULL;
   }
   gtk_window_present(GTK_WINDOW(s->chooser_window));
   gtk_widget_grab_focus(s->cards[card]);
}

static void create_game_window(Session *s);

/* Selecting a tile immediately starts or resumes its game. */
static void play_game(Session *s, guint index)
{
   if (s->arcade==&s->runs[index])
   {
      gtk_window_present(GTK_WINDOW(s->game_window));
      return;
   }
   leave_game(s);
   Arcade *a=s->arcade=&s->runs[index];
   if (!a->state)
   {
      a->game=games[index];
      a->state=g_malloc0(a->game->size);
      g_autofree char *path=score_file(a), *value=NULL;
      if (g_file_get_contents(path, &value, NULL, NULL))
         a->saved_best=a->best=(guint)MIN(g_ascii_strtoull(value, NULL, 10), G_MAXUINT);
      setup(a, TRUE);
   }
   else if (a->phase!=PLAYING) advance(a);
   s->pointer_x=s->pointer_y=-1;
   if (!s->game_window) create_game_window(s);
   gtk_window_set_title(GTK_WINDOW(s->game_window), _(a->game->title));
   gtk_widget_hide(s->chooser_window);
   gtk_window_present(GTK_WINDOW(s->game_window));
   gtk_widget_grab_focus(s->canvas);
   refresh(s);
}

/* Share the action between the side button and the pause shortcuts. */
static void pause_game(Arcade *a)
{
   if (a->phase==PLAYING)
   {
      a->phase=PAUSED;
      release_pointer(a);
   }
   else if (a->phase==PAUSED) a->phase=PLAYING;
}

/* Dispatch one-shot actions on the first press and track held direction keys. */
static gboolean key(GtkWidget *widget, GdkEventKey *event, gpointer data)
{
   (void)widget;
   Session *s=data;
   Arcade *a=s->arcade;
   if (!a) return FALSE;
   guint slot=event->hardware_keycode, value=gdk_keyval_to_lower(event->keyval);
   if (slot>=G_N_ELEMENTS(a->keys)) return FALSE;
   if (event->type==GDK_KEY_RELEASE)
   {
      a->keys[slot]=0;
      return FALSE;
   }
   if (event->state&(GDK_CONTROL_MASK|GDK_MOD1_MASK|GDK_SUPER_MASK)) return FALSE;
   if (a->keys[slot]) return TRUE;
   a->keys[slot]=value;
   if (value==GDK_KEY_g)
   {
      show_home(s);
      return TRUE;
   }
   Phase before=a->phase;
   if (value==GDK_KEY_m) s->muted=!s->muted;
   else if (value==GDK_KEY_Escape || value==GDK_KEY_p) pause_game(a);
   else if (value==GDK_KEY_r) setup(a, TRUE);
   else if (a->phase==PLAYING) a->game->key(a, value);
   else if (value==GDK_KEY_space || value==GDK_KEY_Return || value==GDK_KEY_KP_Enter) advance(a);
   round_sound(a, before);
   refresh(s);
   return TRUE;
}

/* Restore audio only when the game window is active again. */
static void active_changed(GObject *window, GParamSpec *property, gpointer data)
{
   (void)window;
   (void)property;
   sync_sound(data);
}

/* Pausing on focus loss prevents a workspace switch from costing the player a run. */
static gboolean focus_out(GtkWidget *widget, GdkEventFocus *event, gpointer data)
{
   (void)widget;
   (void)event;
   Session *s=data;
   Arcade *a=s->arcade;
   if (!a) return FALSE;
   memset(a->keys, 0, sizeof a->keys);
   if (a->phase==PLAYING) pause_game(a);
   refresh(s);
   return FALSE;
}

/* Quantize smooth scrolling to the same steps as a mouse wheel. */
static int wheel_steps(Session *s, GdkEvent *event)
{
   const GdkEventScroll *scroll=&event->scroll;
   if (scroll->direction!=GDK_SCROLL_SMOOTH)
   {
      s->scroll_delta=0;
      return scroll->direction==GDK_SCROLL_DOWN;
   }
   if (scroll->delta_y<=0 || gdk_event_is_scroll_stop_event(event))
   {
      s->scroll_delta=0;
      return 0;
   }
   double amount=s->scroll_delta+scroll->delta_y;
   int steps=(int)amount;
   s->scroll_delta=amount-steps;
   return steps;
}

/* Convert the window's pointer position before acting on shared or game controls. */
static gboolean pointer(GtkWidget *widget, GdkEvent *event, gpointer data)
{
   Session *s=data;
   Arcade *a=s->arcade;
   if (!a) return FALSE;
   PointerEvent action=MOVE;
   int steps=1;
   double x=-1, y=-1, left, top;
   if (event->type==GDK_LEAVE_NOTIFY)
   {
      action=LEAVE;
      s->scroll_delta=0;
   }
   else
   {
      gdk_event_get_coords(event, &x, &y);
      double zoom=transform(widget, &left, &top);
      x=(x-left)/zoom;
      y=(y-top)/zoom;
      if (event->type==GDK_BUTTON_PRESS || event->type==GDK_BUTTON_RELEASE)
      {
         guint button_number;
         if (!gdk_event_get_button(event, &button_number)) return FALSE;
         if (button_number==GDK_BUTTON_PRIMARY) action=event->type==GDK_BUTTON_PRESS ? PRESS : RELEASE;
         else if (button_number==GDK_BUTTON_SECONDARY && event->type==GDK_BUTTON_PRESS) action=SECONDARY_PRESS;
         else return FALSE;
      }
      else if (event->type==GDK_SCROLL)
      {
         if (a->phase!=PLAYING) return FALSE;
         if (!inside(x, y, BOARD_X, BOARD_Y, BOARD_W, BOARD_H))
         {
            s->scroll_delta=0;
            return FALSE;
         }
         steps=wheel_steps(s, event);
         if (!steps) return FALSE;
         action=WHEEL_DOWN;
      }
      else if (event->type!=GDK_MOTION_NOTIFY) return FALSE;
   }
   s->pointer_x=x;
   s->pointer_y=y;
   if (action==PRESS && inside(x, y, GAMES_X, GAMES_Y, GAMES_W, 46))
   {
      show_home(s);
      return TRUE;
   }
   Phase before=a->phase;
   if (action==PRESS && inside(x, y, SOUND_X, GAMES_Y, SOUND_W, 46)) s->muted=!s->muted;
   else if (action==PRESS && inside(x, y, SIDE_X, BUTTON_Y, 106, 46)) pause_game(a);
   else if (action==PRESS && inside(x, y, SIDE_X+116, BUTTON_Y, 116, 46)) setup(a, TRUE);
   else if (action==PRESS && a->phase!=PLAYING && inside(x, y, BOARD_X+BOARD_W/2-94, BOARD_Y+284, 188, 46))
      advance(a);
   else if (a->game->pointer)
      for (int i=0; i<steps && a->phase==PLAYING; i++)
         a->game->pointer(a, action, x-BOARD_X, y-BOARD_Y);
   round_sound(a, before);
   refresh(s);
   return TRUE;
}

/* Use ordinary GTK buttons so the chooser also works with keyboard focus. */
static void game_clicked(GtkButton *button, gpointer data)
{
   play_game(data, GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "game-index")));
}

/* Four vector icons and short descriptions fit in a resizable two-column chooser. */
static GtkWidget *chooser(Session *s)
{
   GtkWidget *home=gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
   gtk_widget_set_name(home, "arcade-home");
   GtkWidget *heading=gtk_label_new(_("Choose a game"));
   gtk_label_set_xalign(GTK_LABEL(heading), 0);
   gtk_widget_set_name(heading, "arcade-heading");
   gtk_box_pack_start(GTK_BOX(home), heading, FALSE, FALSE, 0);
   GtkWidget *grid=gtk_grid_new();
   gtk_grid_set_column_spacing(GTK_GRID(grid), 16);
   gtk_grid_set_row_spacing(GTK_GRID(grid), 12);
   gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
   gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
   gtk_box_pack_start(GTK_BOX(home), grid, TRUE, TRUE, 0);
   for (guint i=0; i<G_N_ELEMENTS(games); i++)
   {
      GtkWidget *card=s->cards[i]=gtk_button_new();
      GtkWidget *content=gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
      GtkWidget *icon=gtk_image_new_from_icon_name(games[i]->id, GTK_ICON_SIZE_DIALOG);
      gtk_image_set_pixel_size(GTK_IMAGE(icon), 64);
      gtk_box_pack_start(GTK_BOX(content), icon, FALSE, FALSE, 0);
      GtkWidget *labels=gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
      gtk_widget_set_valign(labels, GTK_ALIGN_CENTER);
      GtkWidget *name=gtk_label_new(_(games[i]->title)), *summary=gtk_label_new(_(games[i]->summary));
      gtk_widget_set_name(name, "arcade-game-name");
      gtk_label_set_xalign(GTK_LABEL(name), 0);
      gtk_label_set_line_wrap(GTK_LABEL(name), TRUE);
      gtk_label_set_xalign(GTK_LABEL(summary), 0);
      gtk_label_set_line_wrap(GTK_LABEL(summary), TRUE);
      gtk_label_set_width_chars(GTK_LABEL(summary), 22);
      gtk_label_set_max_width_chars(GTK_LABEL(summary), 30);
      gtk_box_pack_start(GTK_BOX(labels), name, FALSE, FALSE, 0);
      gtk_box_pack_start(GTK_BOX(labels), summary, FALSE, FALSE, 0);
      gtk_box_pack_start(GTK_BOX(content), labels, TRUE, TRUE, 0);
      gtk_container_add(GTK_CONTAINER(card), content);
      atk_object_set_name(gtk_widget_get_accessible(card), _(games[i]->title));
      g_object_set_data(G_OBJECT(card), "game-index", GUINT_TO_POINTER(i));
      g_signal_connect(card, "clicked", G_CALLBACK(game_clicked), s);
      gtk_grid_attach(GTK_GRID(grid), card, i%2, i/2, 1, 1);
   }
   GtkCssProvider *css=gtk_css_provider_new();
   gtk_css_provider_load_from_data(css,
      "#arcade-home { background-image: linear-gradient(135deg,#203047,#101826); padding: 24px 32px; }"
      "#arcade-home label { color:#b5c5dc; font-size:14px; font-weight:400; text-shadow:none; }"
      "#arcade-home #arcade-heading { color:#f2f5fc; font-size:32px; font-weight:700; }"
      "#arcade-home #arcade-game-name { color:#f2f5fc; font-size:20px; font-weight:700; }"
      "#arcade-home button { padding:12px 16px; border:1px solid #3a4d67; border-radius:14px;"
         " background-color:#202d42; background-image:none; box-shadow:none; }"
      "#arcade-home button:hover { background-color:#2b3d55; border-color:#81cfbd; }"
      "#arcade-home button:focus { border-color:#a1e9d7; }", -1, NULL);
   gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(s->chooser_window), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
   g_object_unref(css);
   return home;
}

/* Closing either visible window exits the application. */
static gboolean close_window(GtkWidget *widget, GdkEvent *event, gpointer data)
{
   (void)widget;
   (void)event;
   Session *s=data;
   leave_game(s);
   if (s->game_window) gtk_widget_destroy(s->game_window);
   gtk_widget_destroy(s->chooser_window);
   s->game_window=s->chooser_window=s->canvas=NULL;
   return TRUE;
}

/* Give both views the same application identity and taskbar icon. */
static GtkWidget *new_window(GtkApplication *app, Session *s)
{
   GtkWidget *window=gtk_application_window_new(app);
   gtk_window_set_icon_name(GTK_WINDOW(window), APP_ICON);
   gtk_window_set_wmclass(GTK_WINDOW(window), APP_ID, APP_ID);
   g_signal_connect(window, "delete-event", G_CALLBACK(close_window), s);
   return window;
}

/* Keep the chooser ready when the player returns from a game. */
static void create_chooser(GtkApplication *app, Session *s)
{
   if (s->chooser_window) return;
   s->chooser_window=new_window(app, s);
   gtk_window_set_title(GTK_WINDOW(s->chooser_window), _(APP_TITLE));
   gtk_window_set_default_size(GTK_WINDOW(s->chooser_window), HOME_W, HOME_H);
   gtk_window_set_position(GTK_WINDOW(s->chooser_window), GTK_WIN_POS_CENTER);
   GtkWidget *home=chooser(s);
   gtk_container_add(GTK_CONTAINER(s->chooser_window), home);
   gtk_widget_show_all(home);
}

/* Create the board at its gameplay size before it reaches the window manager. */
static void create_game_window(Session *s)
{
   GtkApplication *app=gtk_window_get_application(GTK_WINDOW(s->chooser_window));
   s->game_window=new_window(app, s);
   place_window(s->game_window, s->chooser_window, FALSE);
   s->canvas=gtk_drawing_area_new();
   gtk_widget_set_size_request(s->canvas, 600, 412);
   gtk_widget_set_can_focus(s->canvas, TRUE);
   gtk_widget_add_events(s->canvas, GDK_POINTER_MOTION_MASK|GDK_BUTTON_PRESS_MASK|GDK_BUTTON_RELEASE_MASK|
                         GDK_LEAVE_NOTIFY_MASK|GDK_SCROLL_MASK|GDK_SMOOTH_SCROLL_MASK);
   gtk_container_add(GTK_CONTAINER(s->game_window), s->canvas);
   g_signal_connect(s->canvas, "draw", G_CALLBACK(draw), s);
   g_signal_connect(s->canvas, "motion-notify-event", G_CALLBACK(pointer), s);
   g_signal_connect(s->canvas, "button-press-event", G_CALLBACK(pointer), s);
   g_signal_connect(s->canvas, "button-release-event", G_CALLBACK(pointer), s);
   g_signal_connect(s->canvas, "leave-notify-event", G_CALLBACK(pointer), s);
   g_signal_connect(s->canvas, "scroll-event", G_CALLBACK(pointer), s);
   g_signal_connect(s->game_window, "key-press-event", G_CALLBACK(key), s);
   g_signal_connect(s->game_window, "key-release-event", G_CALLBACK(key), s);
   g_signal_connect(s->game_window, "focus-out-event", G_CALLBACK(focus_out), s);
   g_signal_connect(s->game_window, "notify::is-active", G_CALLBACK(active_changed), s);
   gtk_widget_show(s->canvas);
}

/* Present the current view when the application is activated. */
static void activate(GtkApplication *app, gpointer data)
{
   Session *s=data;
   create_chooser(app, s);
   gtk_window_present(GTK_WINDOW(s->game_window ? s->game_window : s->chooser_window));
}

/* The menu opens the chooser, and a game ID remains usable from the terminal. */
static gint command_line(GApplication *app, GApplicationCommandLine *command, gpointer data)
{
   Session *s=data;
   int argc;
   g_auto(GStrv) argv=g_application_command_line_get_arguments(command, &argc);
   if (argc==1)
   {
      create_chooser(GTK_APPLICATION(app), s);
      show_home(s);
      return 0;
   }
   if (argc==2)
      for (guint i=0; i<G_N_ELEMENTS(games); i++)
         if (g_str_equal(argv[1], games[i]->id))
         {
            create_chooser(GTK_APPLICATION(app), s);
            play_game(s, i);
            return 0;
         }
   g_application_command_line_printerr(command, "%s", _("Usage: slax-games [GAME]\n"));
   for (guint i=0; i<G_N_ELEMENTS(games); i++) g_application_command_line_printerr(command, "  %s\n", games[i]->id);
   return 2;
}

/* Keep each game's best and release its in-memory board on exit. */
int main(int argc, char **argv)
{
   slax_ui_translations("slax-games");
   g_set_prgname(APP_ID);
   g_set_application_name(_(APP_TITLE));
   Session s={.pointer_x=-1,.pointer_y=-1};
   GtkApplication *app=gtk_application_new(APP_ID, G_APPLICATION_HANDLES_COMMAND_LINE);
   g_signal_connect(app, "activate", G_CALLBACK(activate), &s);
   g_signal_connect(app, "command-line", G_CALLBACK(command_line), &s);
   int result=g_application_run(G_APPLICATION(app), argc, argv);
   sound_stop();
   g_object_unref(app);
   for (guint i=0; i<G_N_ELEMENTS(s.runs); i++)
   {
      save_score(&s.runs[i]);
      g_free(s.runs[i].state);
   }
   return result;
}
