#ifndef SLAX_ARCADE_H
#define SLAX_ARCADE_H

#include <gtk/gtk.h>
#include <math.h>
#include "../ui-translations.h"
#include "sound.h"

#define BOARD_W 632
#define BOARD_H 512
#define SIDE_W 232
/* Stats panel origin in board coordinates. */
#define STATS_X (BOARD_W+16)
#define STATS_Y 124
#define INK 0xf2f5fc
#define MUTED 0xaabbd2

typedef enum { PLAYING, PAUSED, STAGE_DONE, GAME_OVER } Phase;
typedef enum { MOVE, PRESS, RELEASE, LEAVE, SECONDARY_PRESS, WHEEL_DOWN } PointerEvent;
typedef struct Arcade Arcade;

typedef struct
{
   const char *id, *title, *stage_label, *summary, *controls;
   guint accent;
   Soundtrack track;
   gsize size;
   void (*setup)(Arcade *);
   gboolean (*step)(Arcade *, double);
   void (*board)(Arcade *, cairo_t *);
   void (*stats)(Arcade *, cairo_t *);
   void (*key)(Arcade *, guint);
   void (*pointer)(Arcade *, PointerEvent, double, double);
} Game;

struct Arcade
{
   const Game *game;
   void *state;
   guint stage, score, best, saved_best, keys[256];
   Phase phase;
};

extern const Game pulse_breaker;
extern const Game stack_circuit;
extern const Game prism_shift;
extern const Game maze_relay;

gboolean held(const Arcade *a, guint key);
gboolean inside(double x, double y, double left, double top, double w, double h);
void ink(cairo_t *cr, guint rgb, double alpha);
void rounded(cairo_t *cr, double x, double y, double w, double h, double r);
void box(cairo_t *cr, double x, double y, double w, double h, double r, guint rgb);
void ring(cairo_t *cr, double x, double y, double w, double h, double r, guint rgb);
void dot(cairo_t *cr, double x, double y, double r, guint rgb, double alpha);
void text(cairo_t *cr, double x, double y, int size, guint rgb, gboolean bold, double align, const char *label);
void fitted_text(cairo_t *cr, double x, double y, int size, guint rgb, gboolean bold,
                 double align, const char *label, int max_width, int max_height);
void number(cairo_t *cr, double x, double y, int size, guint rgb, double align, guint value);
void meter(cairo_t *cr, double x, double y, double w, double value, guint rgb);
void grid(cairo_t *cr, double x, double y, double w, double h, double spacing, guint rgb);

#endif
