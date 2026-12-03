#include "arcade.h"
#include <stdlib.h>
#include <string.h>

enum { COLS=8, ROWS=7, COUNT=COLS*ROWS, CELL=61,
       FIELD_X=(BOARD_W-COLS*CELL)/2, FIELD_Y=(BOARD_H-ROWS*CELL)/2, COLORS=6 };
typedef enum { PLAIN, H_BEAM, V_BEAM, BURST } Power;
typedef enum { STILL, SWAPPING, RETURNING, BREAKING, FALLING } Animation;
typedef struct { guint8 color, power; } Gem;

typedef struct
{
   Gem gems[COUNT];
   guint8 clear[COUNT], create[COUNT], drop[COUNT];
   int selected, cursor, hover, pressed, from, to, hints[2];
   guint goals[2], target[2], moves, chain;
   double elapsed;
   Animation animation;
   gboolean keyboard, shuffled;
} Prism;

static const guint palette[]={0, 0xff8eb1, 0x7fdef2, 0xffd47e, 0x9ea5ff, 0x92e5b3, 0xd5a3f4};
static const double seconds[]={0,0.17,0.19,0.23,0.26};

/* Find orthogonal neighbors without wrapping a row at its edge. */
static gboolean neighbors(int a, int b)
{
   return a>=0 && b>=0 && abs(a%COLS-b%COLS)+abs(a/COLS-b/COLS)==1;
}

/* Swapping and rolling back always use the same operation. */
static void exchange(Prism *p, int a, int b)
{
   Gem temp=p->gems[a];
   p->gems[a]=p->gems[b];
   p->gems[b]=temp;
}

/* Count straight lines through the candidate cell only. */
static gboolean aligned(const Prism *p, int cell)
{
   guint color=p->gems[cell].color;
   int x=cell%COLS, y=cell/COLS, across=1, down=1;
   for (int i=x-1; i>=0 && p->gems[y*COLS+i].color==color; i--) across++;
   for (int i=x+1; i<COLS && p->gems[y*COLS+i].color==color; i++) across++;
   for (int i=y-1; i>=0 && p->gems[i*COLS+x].color==color; i--) down++;
   for (int i=y+1; i<ROWS && p->gems[i*COLS+x].color==color; i++) down++;
   return across>=3 || down>=3;
}

/* A power prism is usable with any neighbor, even without creating a line. */
static gboolean legal_swap(Prism *p, int a, int b)
{
   if (p->gems[a].power || p->gems[b].power) return TRUE;
   if (p->gems[a].color==p->gems[b].color) return FALSE;
   exchange(p, a, b);
   gboolean legal=aligned(p, a) || aligned(p, b);
   exchange(p, a, b);
   return legal;
}

/* Search only right and down so a hint visits each pair once. */
static gboolean find_move(Prism *p, int pair[2])
{
   for (int i=0; i<COUNT; i++)
   {
      for (int j=0; j<2; j++)
      {
         int next=i+(j ? COLS : 1);
         if (j ? next>=COUNT : (i+1)%COLS==0) continue;
         if (!legal_swap(p, i, next)) continue;
         pair[0]=i;
         pair[1]=next;
         return TRUE;
      }
   }
   return FALSE;
}

/* Start with no completed matches and at least one move. */
static void generate(Prism *p)
{
   int pair[2];
   do
   {
      for (int i=0; i<COUNT; i++)
      {
         int x=i%COLS, y=i/COLS;
         guint color;
         do
         {
            color=g_random_int_range(1, COLORS+1);
         }
         while ((x>=2 && p->gems[i-1].color==color && p->gems[i-2].color==color) ||
                (y>=2 && p->gems[i-COLS].color==color && p->gems[i-2*COLS].color==color));
         p->gems[i]=(Gem){color,PLAIN};
      }
   }
   while (!find_move(p, pair));
}

/* Change the two target colors and gradually raise the collection goal. */
static void setup(Arcade *a)
{
   Prism *p=a->state;
   p->selected=p->hover=p->pressed=p->hints[0]=p->hints[1]=-1;
   p->cursor=COLS*(ROWS/2)+COLS/2;
   p->moves=24;
   p->target[0]=1+(a->stage-1)%COLORS;
   p->target[1]=1+(a->stage+1)%COLORS;
   p->goals[0]=11+MIN(10, (a->stage-1)/2);
   p->goals[1]=9+MIN(9, (a->stage-1)/2);
   generate(p);
}

/* Mark runs and give long runs a power at the moved gem or at their center. */
static void mark_lines(Prism *p, gboolean vertical, int moved)
{
   int lines=vertical ? COLS : ROWS, size=vertical ? ROWS : COLS, stride=vertical ? COLS : 1;
   for (int line=0; line<lines; line++)
   {
      int base=vertical ? line : line*COLS;
      for (int begin=0; begin<size; )
      {
         guint color=p->gems[base+begin*stride].color;
         int end=begin+1;
         while (end<size && p->gems[base+end*stride].color==color) end++;
         if (end-begin>=3)
         {
            int at=base+((begin+end-1)/2)*stride;
            for (int pos=begin; pos<end; pos++)
            {
               int i=base+pos*stride;
               p->clear[i]|=vertical ? 2 : 1;
               if (i==moved) at=i;
            }
            if (end-begin>=4 && !p->gems[at].power)
               p->create[at]=end-begin>=5 || p->create[at] ? BURST : vertical ? V_BEAM : H_BEAM;
         }
         begin=end;
      }
   }
}

/* Blasts can trigger other powers hit by their beam or area. */
static gboolean plan_clear(Prism *p, gboolean swapped)
{
   memset(p->clear, 0, sizeof p->clear);
   memset(p->create, 0, sizeof p->create);
   mark_lines(p, FALSE, swapped ? p->to : -1);
   mark_lines(p, TRUE, swapped ? p->to : -1);
   for (int i=0; i<COUNT; i++)
      if (p->clear[i]==3 && !p->gems[i].power) p->create[i]=BURST;
   if (swapped)
   {
      if (p->gems[p->from].power) p->clear[p->from]=1;
      if (p->gems[p->to].power) p->clear[p->to]=1;
   }
   gboolean fired[COUNT]={0}, changed;
   do
   {
      changed=FALSE;
      for (int i=0; i<COUNT; i++)
      {
         Power power=p->gems[i].power;
         if (!p->clear[i] || !power || fired[i]) continue;
         fired[i]=changed=TRUE;
         int x=i%COLS, y=i/COLS, left=x, right=x, top=y, bottom=y;
         if (power==H_BEAM) { left=0; right=COLS-1; }
         if (power==V_BEAM) { top=0; bottom=ROWS-1; }
         if (power==BURST)
         {
            left=MAX(0, x-1);
            right=MIN(COLS-1, x+1);
            top=MAX(0, y-1);
            bottom=MIN(ROWS-1, y+1);
         }
         for (int row=top; row<=bottom; row++)
            for (int col=left; col<=right; col++) p->clear[row*COLS+col]=1;
      }
   }
   while (changed);
   for (int i=0; i<COUNT; i++)
      if (p->clear[i]) return TRUE;
   return FALSE;
}

/* Score the clear, then compact the columns and remember their travel distances. */
static void refill(Arcade *a)
{
   Prism *p=a->state;
   for (int i=0; i<COUNT; i++)
   {
      if (!p->clear[i]) continue;
      Gem *gem=&p->gems[i];
      for (int t=0; t<2; t++)
         if (gem->color==p->target[t] && p->goals[t]) p->goals[t]--;
      a->score+=30*MIN(10, p->chain)+20*gem->power;
      if (p->create[i]) gem->power=p->create[i];
      else *gem=(Gem){0};
   }
   for (int x=0; x<COLS; x++)
   {
      int dest=ROWS-1;
      for (int y=ROWS-1; y>=0; y--)
      {
         Gem gem=p->gems[y*COLS+x];
         if (!gem.color) continue;
         int index=dest*COLS+x;
         p->gems[index]=gem;
         p->drop[index]=dest-y;
         dest--;
      }
      int added=dest+1;
      for (int y=dest; y>=0; y--)
      {
         p->gems[y*COLS+x]=(Gem){g_random_int_range(1, COLORS+1),PLAIN};
         p->drop[y*COLS+x]=added;
      }
   }
}

/* Complete one animation at a time, consuming a move only for a valid swap. */
static gboolean step(Arcade *a, double dt)
{
   Prism *p=a->state;
   if (p->animation==STILL) return FALSE;
   p->elapsed+=dt;
   if (p->elapsed<seconds[p->animation]) return TRUE;
   p->elapsed=0;
   switch (p->animation)
   {
      case SWAPPING:
         exchange(p, p->from, p->to);
         if (plan_clear(p, TRUE))
         {
            p->moves--;
            p->chain=1;
            p->animation=BREAKING;
            sound_play(FX_MATCH, 0);
         }
         else
         {
            p->animation=RETURNING;
            sound_play(FX_RETURN, 0);
         }
         break;
      case RETURNING:
         exchange(p, p->from, p->to);
         p->animation=STILL;
         break;
      case BREAKING:
         refill(a);
         p->animation=FALLING;
         break;
      case FALLING:
         if (plan_clear(p, FALSE))
         {
            const int pitches[]={0,2,5,7,12};
            p->chain++;
            p->animation=BREAKING;
            sound_play(FX_MATCH, pitches[MIN(p->chain-1, G_N_ELEMENTS(pitches)-1)]);
         }
         else
         {
            int pair[2];
            p->animation=STILL;
            if (!p->goals[0] && !p->goals[1])
            {
               a->score+=75*p->moves;
               a->phase=STAGE_DONE;
            }
            else if (!p->moves) a->phase=GAME_OVER;
            else if (!find_move(p, pair))
            {
               generate(p);
               p->shuffled=TRUE;
            }
         }
         break;
      case STILL: break;
   }
   return p->animation!=STILL;
}

/* The six silhouettes remain distinguishable without relying on color. */
static void silhouette(cairo_t *cr, guint color, double x, double y, double r)
{
   const double outlines[COLORS][8][2]={
      {{0,-1},{1,0},{0,1},{-1,0}},
      {{-.73,-.84},{.73,-.84},{1,0},{.73,.84},{-.73,.84},{-1,0}},
      {{0,-1},{1,.74},{.63,1},{-.63,1},{-1,.74}},
      {{-.58,-1},{.58,-1},{1,-.58},{1,.58},{.58,1},{-.58,1},{-1,.58},{-1,-.58}},
      {{-.92,-.76},{.92,-.76},{.80,.32},{0,1},{-.80,.32}},
      {{0,-1},{.80,-.48},{.64,.53},{0,1},{-.64,.53},{-.80,-.48}}
   };
   const int count[]={4,6,5,8,5,6};
   cairo_new_sub_path(cr);
   for (int i=0; i<count[color-1]; i++)
      cairo_line_to(cr, x+outlines[color-1][i][0]*r, y+outlines[color-1][i][1]*r);
   cairo_close_path(cr);
}

/* Facets and power glyphs share the same vector gem at every scale. */
static void jewel(cairo_t *cr, Gem gem, double x, double y, double r, double alpha)
{
   guint color=palette[gem.color];
   silhouette(cr, gem.color, x, y+3, r);
   ink(cr, 0x080c1a, alpha*0.8);
   cairo_fill(cr);
   silhouette(cr, gem.color, x, y, r);
   ink(cr, color, alpha);
   cairo_fill_preserve(cr);
   cairo_save(cr);
   cairo_clip(cr);
   cairo_move_to(cr, x-r, y-r);
   cairo_line_to(cr, x+r, y-r);
   cairo_line_to(cr, x+r*0.24, y-r*0.1);
   cairo_line_to(cr, x-r, y+r*0.35);
   cairo_close_path(cr);
   ink(cr, 0xffffff, alpha*0.36);
   cairo_fill(cr);
   cairo_move_to(cr, x+r, y-r);
   cairo_line_to(cr, x+r, y+r);
   cairo_line_to(cr, x-r, y+r);
   cairo_line_to(cr, x+r*0.25, y+r*0.42);
   cairo_close_path(cr);
   ink(cr, 0x4c285c, alpha*0.26);
   cairo_fill(cr);
   cairo_restore(cr);
   if (!gem.power) return;
   dot(cr, x, y, r*0.48, 0x211638, alpha*0.88);
   cairo_new_path(cr);
   if (gem.power!=V_BEAM) { cairo_move_to(cr, x-r*.26, y); cairo_line_to(cr, x+r*.26, y); }
   if (gem.power!=H_BEAM) { cairo_move_to(cr, x, y-r*.26); cairo_line_to(cr, x, y+r*.26); }
   cairo_set_line_width(cr, 2.4);
   cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
   ink(cr, INK, alpha);
   cairo_stroke(cr);
}

/* Slide swaps and falling gems between their exact logical slots. */
static void board(Arcade *a, cairo_t *cr)
{
   Prism *p=a->state;
   ink(cr, 0x171526, 1);
   cairo_paint(cr);
   box(cr, FIELD_X-10, FIELD_Y-10, COLS*CELL+20, ROWS*CELL+20, 15, 0x242239);
   for (int i=0; i<COUNT; i++)
   {
      int x=FIELD_X+i%COLS*CELL, y=FIELD_Y+i/COLS*CELL;
      gboolean selected=i==p->selected || i==p->pressed;
      gboolean hint=i==p->hints[0] || i==p->hints[1];
      gboolean pointing=i==p->hover || (p->keyboard && i==p->cursor);
      box(cr, x+2, y+2, CELL-4, CELL-4, 8, selected ? 0x4b3b64 : pointing ? 0x36304c : 0x1b1a2e);
      if (selected || hint) ring(cr, x+3, y+3, CELL-6, CELL-6, 8, hint ? 0xf6da85 : a->game->accent);
   }
   cairo_save(cr);
   cairo_rectangle(cr, FIELD_X, FIELD_Y, COLS*CELL, ROWS*CELL);
   cairo_clip(cr);
   double time=p->animation ? CLAMP(p->elapsed/seconds[p->animation], 0, 1) : 0;
   double slide=time*time*(3-2*time);
   gboolean swapping=p->animation==SWAPPING || p->animation==RETURNING;
   for (int i=0; i<COUNT; i++)
   {
      double x=FIELD_X+i%COLS*CELL+CELL/2.0, y=FIELD_Y+i/COLS*CELL+CELL/2.0;
      double scale=1, alpha=1;
      if (p->animation==FALLING) y-=(1-slide)*p->drop[i]*CELL;
      else if (p->animation==BREAKING && p->clear[i])
      {
         scale=p->create[i] ? 1+0.12*sin(time*G_PI) : 1-0.58*time;
         alpha=p->create[i] ? 1 : 1-time;
         dot(cr, x, y, 22+time*8, palette[p->gems[i].color], (1-time)*0.25);
      }
      else if (swapping && (i==p->from || i==p->to))
      {
         int other=i==p->from ? p->to : p->from;
         double dx=other%COLS-i%COLS, dy=other/COLS-i/COLS, arc=sin(time*G_PI)*10;
         x+=slide*dx*CELL+arc*dy;
         y+=slide*dy*CELL-arc*dx;
      }
      jewel(cr, p->gems[i], x, y, 20.5*scale, alpha);
   }
   cairo_restore(cr);
}

/* Keep the move budget and both color targets visible during cascades. */
static void stats(Arcade *a, cairo_t *cr)
{
   Prism *p=a->state;
   fitted_text(cr, 16, 15, 14, MUTED, TRUE, 0, _("Moves left"), SIDE_W-88, 18);
   number(cr, SIDE_W-16, 10, 23, p->moves<=4 ? 0xffa698 : INK, 1, p->moves);
   fitted_text(cr, 16, 47, 14, MUTED, TRUE, 0, _("Targets"), SIDE_W-32, 18);
   for (guint i=0; i<2; i++)
   {
      double x=28+i*102;
      jewel(cr, (Gem){p->target[i],PLAIN}, x, 86, 11, 1);
      number(cr, x+21, 74, 18, p->goals[i] ? INK : a->game->accent, 0, p->goals[i]);
   }
   g_autofree char *chain=p->chain>1 ? g_strdup_printf(_("Cascade ×%u"), p->chain) : NULL;
   const char *hint=p->shuffled ? _("Board reshuffled") : chain ? chain : _("H to show a hint");
   fitted_text(cr, 16, 109, 13, a->game->accent, FALSE, 0, hint, SIDE_W-32, 17);
}

/* Select with keyboard or mouse, then animate an adjacent swap. */
static void select_cell(Prism *p, int cell)
{
   if (neighbors(p->selected, cell))
   {
      p->from=p->selected;
      p->to=cell;
      p->animation=SWAPPING;
      p->elapsed=0;
      p->selected=p->hints[0]=p->hints[1]=-1;
      p->shuffled=FALSE;
      sound_play(FX_SWAP, 0);
   }
   else
   {
      p->selected=p->selected==cell ? -1 : cell;
      if (p->selected>=0) sound_play(FX_SELECT, 0);
   }
}

/* The same selection path supports action keys and arrow navigation. */
static void key(Arcade *a, guint value)
{
   Prism *p=a->state;
   if (p->animation!=STILL) return;
   if (value==GDK_KEY_h)
   {
      if (find_move(p, p->hints)) sound_play(FX_HINT, 0);
      return;
   }
   int x=p->cursor%COLS, y=p->cursor/COLS;
   if (value==GDK_KEY_Left) x--;
   else if (value==GDK_KEY_Right) x++;
   else if (value==GDK_KEY_Up) y--;
   else if (value==GDK_KEY_Down) y++;
   else if (value==GDK_KEY_space || value==GDK_KEY_Return) select_cell(p, p->cursor);
   else return;
   p->cursor=CLAMP(y, 0, ROWS-1)*COLS+CLAMP(x, 0, COLS-1);
   p->keyboard=TRUE;
}

/* Click two cells or drag a prism directly to an adjacent slot. */
static void pointer(Arcade *a, PointerEvent event, double x, double y)
{
   if (event==SECONDARY_PRESS || event==WHEEL_DOWN) return;
   Prism *p=a->state;
   gboolean in_grid=x>=FIELD_X && x<FIELD_X+COLS*CELL && y>=FIELD_Y && y<FIELD_Y+ROWS*CELL;
   int cell=in_grid ? (int)((y-FIELD_Y)/CELL)*COLS+(int)((x-FIELD_X)/CELL) : -1;
   p->hover=cell;
   if (cell>=0) p->keyboard=FALSE;
   if (p->animation!=STILL) return;
   if (event==PRESS) p->pressed=cell;
   if (event==RELEASE)
   {
      if (cell>=0 && p->pressed>=0)
      {
         p->cursor=cell;
         if (neighbors(p->pressed, cell))
         {
            p->selected=p->pressed;
            select_cell(p, cell);
         }
         else if (p->pressed==cell) select_cell(p, cell);
      }
      p->pressed=-1;
   }
}

const Game prism_shift={
   "prism-shift", N_("Prism Shift"), N_("Stage"),
   N_("Swap colorful prisms, build cascades and meet both targets."),
   N_("Click / drag   Swap prisms\nArrows   Move selection\nEnter   Select or swap\nH   Hint\n4 in a line   Beam\n5 in a line   Burst"),
   0xd5abff, TRACK_PRISM, sizeof(Prism), setup, step, board, stats, key, pointer
};
