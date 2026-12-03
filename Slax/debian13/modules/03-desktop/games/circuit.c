#include "arcade.h"
#include <string.h>

enum { COLS=9, ROWS=16, CELL=29, FIELD_X=(BOARD_W-COLS*CELL)/2, FIELD_Y=24 };
enum { HOLD_X=24, HOLD_Y=114, HOLD_W=132, HOLD_H=140 };
enum { OVERLOAD_X=8, OVERLOAD_Y=41, OVERLOAD_W=SIDE_W-16, OVERLOAD_H=46 };
enum { LINE, SQUARE, TILES=4 };
typedef struct { int x,y; } Cell;
typedef struct { guint color; Cell cells[TILES]; } Shape;
/* The seven tetrominoes: I, O, T, S, Z, J and L. */
static const Shape shapes[]={
   [LINE]={0x72c9f3,{{-1,0},{0,0},{1,0},{2,0}}},
   [SQUARE]={0xf6ca7e,{{0,0},{1,0},{0,1},{1,1}}},
   {0xbea6fa,{{0,-1},{-1,0},{0,0},{1,0}}},
   {0x8be4b0,{{0,-1},{1,-1},{-1,0},{0,0}}},
   {0xff938c,{{-1,-1},{0,-1},{0,0},{1,0}}},
   {0x9ca9f9,{{-1,-1},{-1,0},{0,0},{1,0}}},
   {0xf29dcd,{{1,-1},{-1,0},{0,0},{1,0}}}
};

typedef struct
{
   guint8 board[ROWS][COLS];
   int bag[G_N_ELEMENTS(shapes)], next[3], bag_index, reserve;
   int kind, rotation, x, y, column, direction, flash_row;
   gboolean used_reserve;
   guint lines, streak, charge;
   double fall, lock, repeat, flash;
} Circuit;

/* The line rotates around a half-cell pivot, the other moving pieces around a tile. */
static Cell offset(int kind, int tile, int rotation)
{
   Cell cell=shapes[kind].cells[tile];
   int shift=kind==LINE ? 1 : 0;
   while (rotation--) cell=(Cell){shift-cell.y,cell.x};
   return cell;
}

/* Pieces can enter from above the lip, with solid sides and floor. */
static gboolean fits(const Circuit *c, int x, int y, int rotation)
{
   for (int i=0; i<TILES; i++)
   {
      Cell cell=offset(c->kind, i, rotation);
      cell.x+=x;
      cell.y+=y;
      if (cell.x<0 || cell.x>=COLS || cell.y>=ROWS) return FALSE;
      if (cell.y>=0 && c->board[cell.y][cell.x]) return FALSE;
   }
   return TRUE;
}

/* Move one column if all four tiles fit. */
static gboolean slide(Circuit *c, int dx)
{
   if (!fits(c, c->x+dx, c->y, c->rotation)) return FALSE;
   c->x+=dx;
   return TRUE;
}

/* Bring the piece's middle column under the cursor through legal positions. */
static void follow_column(Circuit *c)
{
   if (c->column<0) return;
   int left=offset(c->kind, 0, c->rotation).x, right=left;
   for (int i=1; i<TILES; i++)
   {
      int x=offset(c->kind, i, c->rotation).x;
      left=MIN(left, x);
      right=MAX(right, x);
   }
   int target=c->column-(left+(right-left)/2);
   int direction=target>c->x ? 1 : -1;
   while (c->x!=target)
      if (!slide(c, direction)) break;
}

/* Every shuffled bag contains one of each piece. */
static int take(Circuit *c)
{
   if (c->bag_index==(int)G_N_ELEMENTS(c->bag))
   {
      for (guint i=0; i<G_N_ELEMENTS(c->bag); i++) c->bag[i]=i;
      for (int i=G_N_ELEMENTS(c->bag)-1; i>0; i--)
      {
         int j=g_random_int_range(0, i+1), temp=c->bag[i];
         c->bag[i]=c->bag[j];
         c->bag[j]=temp;
      }
      c->bag_index=0;
   }
   return c->bag[c->bag_index++];
}

/* Consume the head of the queue only when a new piece enters play. */
static int next_piece(Circuit *c)
{
   int next=c->next[0];
   c->next[0]=c->next[1];
   c->next[1]=c->next[2];
   c->next[2]=take(c);
   return next;
}

/* Center the new piece and reset its movement timers. */
static void spawn(Arcade *a, int kind)
{
   Circuit *c=a->state;
   c->kind=kind;
   c->rotation=0;
   c->x=COLS/2;
   c->y=0;
   c->fall=c->lock=0;
   if (!fits(c, c->x, c->y, 0)) a->phase=GAME_OVER;
   else follow_column(c);
}

/* Seed the preview queue before the first active piece appears. */
static void setup(Arcade *a)
{
   Circuit *c=a->state;
   c->bag_index=G_N_ELEMENTS(c->bag);
   c->reserve=c->column=-1;
   for (guint i=0; i<G_N_ELEMENTS(c->next); i++) c->next[i]=take(c);
   spawn(a, next_piece(c));
}

/* Compact the rows in a single pass so adjacent clears never skip a row. */
static guint clear_lines(Circuit *c)
{
   guint count=0;
   int dest=ROWS-1;
   for (int row=ROWS-1; row>=0; row--)
   {
      int filled=0;
      for (int col=0; col<COLS; col++) filled+=c->board[row][col]!=0;
      if (filled==COLS)
      {
         if (!count) c->flash_row=row;
         count++;
      }
      else
      {
         if (dest!=row) memcpy(c->board[dest], c->board[row], sizeof c->board[row]);
         dest--;
      }
   }
   while (dest>=0) memset(c->board[dest--], 0, sizeof c->board[0]);
   return count;
}

/* Settle the active piece and reward successive clears. */
static void lock_piece(Arcade *a)
{
   Circuit *c=a->state;
   for (int i=0; i<TILES; i++)
      if (c->y+offset(c->kind, i, c->rotation).y<0)
      {
         a->phase=GAME_OVER;
         return;
      }
   for (int i=0; i<TILES; i++)
   {
      Cell cell=offset(c->kind, i, c->rotation);
      c->board[c->y+cell.y][c->x+cell.x]=c->kind+1;
   }
   guint lines=clear_lines(c);
   if (lines)
   {
      c->lines+=lines;
      c->streak++;
      c->charge=MIN(100, c->charge+25*lines);
      a->score+=100*lines*lines+35*(c->streak-1);
      a->stage=1+c->lines/6;
      c->flash=0.28;
      sound_play(FX_LINES, lines>1 ? 5 : 0);
   }
   else
   {
      c->streak=0;
      sound_play(FX_LOCK, 0);
   }
   c->used_reserve=FALSE;
   spawn(a, next_piece(c));
}

/* Preview and hard drop share the same landing position calculation. */
static int landing(const Circuit *c)
{
   int row=c->y;
   while (fits(c, c->x, row+1, c->rotation)) row++;
   return row;
}

/* Gravity and soft drops use the same one-row movement. */
static void descend(Arcade *a, gboolean soft)
{
   Circuit *c=a->state;
   c->fall=0;
   if (!fits(c, c->x, c->y+1, c->rotation)) return;
   c->y++;
   c->lock=0;
   if (soft) a->score++;
   follow_column(c);
}

/* Score the distance and lock the piece immediately. */
static void hard_drop(Arcade *a)
{
   Circuit *c=a->state;
   int end=landing(c);
   a->score+=2*(end-c->y);
   c->y=end;
   lock_piece(a);
}

/* Store or swap the active piece once per placement. */
static void hold_piece(Arcade *a)
{
   Circuit *c=a->state;
   if (c->used_reserve) return;
   int kind=c->reserve<0 ? next_piece(c) : c->reserve;
   c->reserve=c->kind;
   c->used_reserve=TRUE;
   spawn(a, kind);
   sound_play(FX_RESERVE, 0);
}

/* Find a row the charged Overload control can clear. */
static int overload_row(const Circuit *c, int *occupied)
{
   *occupied=0;
   if (c->charge<100) return -1;
   int row=-1;
   for (int y=ROWS-1; y>=0; y--)
   {
      int count=0;
      for (int x=0; x<COLS; x++) count+=c->board[y][x]!=0;
      if (count<=*occupied) continue;
      row=y;
      *occupied=count;
   }
   return row;
}

/* Remove the densest settled row and free room above it. */
static void overload(Arcade *a)
{
   Circuit *c=a->state;
   int occupied, row=overload_row(c, &occupied);
   if (row<0) return;
   memmove(c->board[1], c->board[0], row*sizeof c->board[0]);
   memset(c->board[0], 0, sizeof c->board[0]);
   while (!fits(c, c->x, c->y, c->rotation)) c->y--;
   c->charge=0;
   c->flash=0.35;
   c->flash_row=row;
   a->score+=30*occupied;
   sound_play(FX_OVERLOAD, 0);
}

/* Permit a small correction against a wall or stack during rotation. */
static void rotate(Circuit *c, int direction)
{
   if (c->kind==SQUARE) return;
   const Cell shifts[]={{0,0},{-1,0},{1,0},{0,-1},{-2,0},{2,0}};
   int rotation=(c->rotation+direction+4)%4;
   for (guint i=0; i<G_N_ELEMENTS(shifts); i++)
   {
      int x=c->x+shifts[i].x, y=c->y+shifts[i].y;
      if (!fits(c, x, y, rotation)) continue;
      c->x=x;
      c->y=y;
      c->rotation=rotation;
      follow_column(c);
      sound_play(FX_ROTATE, direction>0 ? 0 : -5);
      return;
   }
}

/* A held direction repeats after a short initial delay. */
static gboolean step(Arcade *a, double dt)
{
   Circuit *c=a->state;
   int direction=(int)held(a, GDK_KEY_Right)-(int)held(a, GDK_KEY_Left);
   if (direction!=c->direction)
   {
      c->direction=direction;
      c->repeat=0.15;
   }
   if (direction && (c->repeat-=dt)<=0)
   {
      c->column=-1;
      slide(c, direction);
      c->repeat=0.057;
   }
   c->flash=MAX(0, c->flash-dt);
   gboolean soft=held(a, GDK_KEY_Down);
   double interval=soft ? 0.052 : MAX(0.105, 0.71*pow(0.84, a->stage-1));
   c->fall+=dt;
   if (c->fall>=interval) descend(a, soft);
   if (fits(c, c->x, c->y+1, c->rotation)) c->lock=0;
   else if ((c->lock+=dt)>=0.34) lock_piece(a);
   return a->phase==PLAYING;
}

/* Render active, settled and landing cells from the same shape geometry. */
static void tile(cairo_t *cr, double x, double y, double size, guint color, gboolean ghost)
{
   if (ghost)
   {
      rounded(cr, x+2, y+2, size-4, size-4, 4);
      ink(cr, color, 0.46);
      cairo_set_line_width(cr, 1.4);
      cairo_stroke(cr);
      return;
   }
   box(cr, x+1, y+3, size-2, size-2, 4, 0x091323);
   box(cr, x+1, y+1, size-2, size-3, 4, color);
   rounded(cr, x+3, y+3, size-6, 4, 2);
   ink(cr, 0xffffff, 0.34);
   cairo_fill(cr);
   dot(cr, x+size/2, y+size*0.57, size*0.075, 0x132339, 0.39);
}

/* Draw a piece relative to the center of its spawn or preview cell. */
static void piece(cairo_t *cr, int kind, int rotation, double x, double y, double cell, gboolean ghost)
{
   for (int i=0; i<TILES; i++)
   {
      Cell point=offset(kind, i, rotation);
      tile(cr, x+point.x*cell, y+point.y*cell, cell, shapes[kind].color, ghost);
   }
}

/* Keep the playfield clear and show the held piece and incoming queue beside it. */
static void board(Arcade *a, cairo_t *cr)
{
   Circuit *c=a->state;
   ink(cr, 0x101b23, 1);
   cairo_paint(cr);
   box(cr, FIELD_X-8, FIELD_Y-8, COLS*CELL+16, ROWS*CELL+16, 11, 0x182b34);
   box(cr, FIELD_X, FIELD_Y, COLS*CELL, ROWS*CELL, 3, 0x0d1822);
   grid(cr, FIELD_X, FIELD_Y, COLS*CELL, ROWS*CELL, CELL, 0x233640);
   cairo_save(cr);
   cairo_rectangle(cr, FIELD_X, FIELD_Y, COLS*CELL, ROWS*CELL);
   cairo_clip(cr);
   for (int y=0; y<ROWS; y++)
      for (int x=0; x<COLS; x++)
         if (c->board[y][x]) tile(cr, FIELD_X+x*CELL, FIELD_Y+y*CELL, CELL, shapes[c->board[y][x]-1].color, FALSE);
   if (a->phase!=GAME_OVER)
   {
      int end=landing(c);
      if (end>c->y) piece(cr, c->kind, c->rotation, FIELD_X+c->x*CELL, FIELD_Y+end*CELL, CELL, TRUE);
      piece(cr, c->kind, c->rotation, FIELD_X+c->x*CELL, FIELD_Y+c->y*CELL, CELL, FALSE);
   }
   if (c->flash>0)
   {
      cairo_rectangle(cr, FIELD_X, FIELD_Y+c->flash_row*CELL, COLS*CELL, CELL);
      ink(cr, a->game->accent, c->flash*1.6);
      cairo_fill(cr);
   }
   cairo_restore(cr);

   box(cr, HOLD_X, HOLD_Y, HOLD_W, HOLD_H, 13, 0x192a34);
   fitted_text(cr, 40, 130, 15, INK, TRUE, 0, _("Held piece"), HOLD_W-32, 19);
   if (c->reserve>=0) piece(cr, c->reserve, 0, 81, 182, 18, c->used_reserve);
   else ring(cr, 80, 183, 20, 20, 5, 0x41586a);
   fitted_text(cr, 40, 214, 13, MUTED, FALSE, 0, c->used_reserve ? _("Used this turn") : _("Click or press C"), HOLD_W-32, 34);

   box(cr, 475, 74, 133, 303, 13, 0x192a34);
   fitted_text(cr, 492, 89, 15, INK, TRUE, 0, _("Next pieces"), 100, 19);
   for (guint i=0; i<G_N_ELEMENTS(c->next); i++)
   {
      double y=118+i*80;
      box(cr, 486, y, 111, 71, 8, 0x111f2a);
      piece(cr, c->next[i], 0, 533, y+26, 17, FALSE);
   }
}

/* Show the clear streak and the charge available to recover from a crowded board. */
static void stats(Arcade *a, cairo_t *cr)
{
   Circuit *c=a->state;
   fitted_text(cr, 16, 15, 14, MUTED, TRUE, 0, _("Rows cleared"), SIDE_W-88, 18);
   number(cr, SIDE_W-16, 12, 19, INK, 1, c->lines);
   int occupied;
   gboolean ready=overload_row(c, &occupied)>=0;
   if (ready) box(cr, OVERLOAD_X, OVERLOAD_Y, OVERLOAD_W, OVERLOAD_H, 7, 0x294239);
   fitted_text(cr, 16, 47, 14, MUTED, TRUE, 0, _("Overload"), 116, 18);
   fitted_text(cr, SIDE_W-16, 47, 14, a->game->accent, TRUE, 1, ready ? _("Click / X") : "X", 76, 18);
   meter(cr, 16, 73, SIDE_W-32, c->charge/100.0, a->game->accent);
   fitted_text(cr, 16, 100, 14, INK, FALSE, 0, _("Clear streak"), SIDE_W-88, 18);
   number(cr, SIDE_W-16, 97, 17, INK, 1, c->streak);
}

/* Dispatch keyboard actions and prime held movement. */
static void key(Arcade *a, guint value)
{
   Circuit *c=a->state;
   if (value==GDK_KEY_Left || value==GDK_KEY_Right)
   {
      int dx=value==GDK_KEY_Right ? 1 : -1;
      c->column=-1;
      if (slide(c, dx)) sound_play(FX_SLIDE, 0);
      c->direction=dx;
      c->repeat=0.15;
   }
   else if (value==GDK_KEY_Up || value==GDK_KEY_z)
   {
      c->column=-1;
      rotate(c, value==GDK_KEY_z ? -1 : 1);
   }
   else if (value==GDK_KEY_space) hard_drop(a);
   else if (value==GDK_KEY_c) hold_piece(a);
   else if (value==GDK_KEY_x) overload(a);
}

/* Aim inside the grid and keep the two panel actions in their own hit areas. */
static void pointer(Arcade *a, PointerEvent event, double x, double y)
{
   Circuit *c=a->state;
   if (!inside(x, y, FIELD_X, FIELD_Y, COLS*CELL, ROWS*CELL))
   {
      c->column=-1;
      if (event!=PRESS) return;
      if (inside(x, y, HOLD_X, HOLD_Y, HOLD_W, HOLD_H)) hold_piece(a);
      else if (inside(x-STATS_X, y-STATS_Y, OVERLOAD_X, OVERLOAD_Y, OVERLOAD_W, OVERLOAD_H)) overload(a);
      return;
   }
   if (event==MOVE)
   {
      c->column=(int)((x-FIELD_X)/CELL);
      follow_column(c);
   }
   else if (event==SECONDARY_PRESS) rotate(c, 1);
   else if (event==PRESS) hard_drop(a);
   else if (event==WHEEL_DOWN) descend(a, TRUE);
}

const Game stack_circuit={
   "stack-circuit", N_("Stack Circuit"), N_("Level"),
   N_("Fit falling pieces together and overload crowded rows."),
   N_("Mouse / ← →   Move\nRight click / ↑ / Z   Rotate\nLeft click / Space   Drop\nWheel down / ↓   Lower\nHeld piece / C   Hold\nOverload / X   Clear row"),
   0xa4ebad, TRACK_CIRCUIT, sizeof(Circuit), setup, step, board, stats, key, pointer
};
