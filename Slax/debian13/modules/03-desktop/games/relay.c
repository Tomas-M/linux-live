#include "arcade.h"
#include <stdlib.h>

enum { COLS=19, ROWS=15, COUNT=COLS*ROWS, CELL=30,
       FIELD_X=(BOARD_W-COLS*CELL)/2, FIELD_Y=(BOARD_H-ROWS*CELL)/2,
       START=COLS+1, EXIT=(ROWS-2)*COLS+COLS-2, SURGE_SECONDS=8 };
typedef enum { WALL, PATH, ENERGY, SIGNAL, BARRIER, SURGE } Tile;
typedef enum { NORTH, EAST, SOUTH, WEST, NO_DIRECTION } Direction;
typedef struct { int cell, next; Direction heading; double progress; } Pilot;
typedef struct { int cell, distance[COUNT]; } Route;

typedef struct
{
   Tile map[COUNT];
   Pilot player, drones[3];
   Direction wanted;
   Route route, preview;
   guint lives, remaining, total, drones_count, captured;
   double charge, dashing, invulnerable, surge, time;
   gboolean shield, started;
} Relay;

static const int increments[]={-COLS,1,COLS,-1};
static const int homes[]={(ROWS-4)*COLS+COLS-4,2*COLS-2,(ROWS-2)*COLS+1};
static const guint drone_colors[]={0xff8e9c,0xc0adff,0xffbb78};
static const guint surge_color=0xd6acff;

/* Carve a connected maze, then add alternate routes through some walls. */
static void carve(Relay *r)
{
   int stack[COUNT], depth=1;
   stack[0]=START;
   r->map[START]=PATH;
   while (depth)
   {
      int at=stack[depth-1], choices[4], count=0;
      for (int d=0; d<4; d++)
      {
         int next=at+2*increments[d];
         if (next<COLS || next>=COUNT-COLS) continue;
         if (abs(next%COLS-at%COLS)>2 || next%COLS==0 || next%COLS==COLS-1) continue;
         if (r->map[next]==WALL) choices[count++]=next;
      }
      if (!count) { depth--; continue; }
      int next=choices[g_random_int_range(0, count)];
      r->map[(at+next)/2]=r->map[next]=PATH;
      stack[depth++]=next;
   }
   int links[COUNT], count=0;
   for (int y=1; y<ROWS-1; y++)
      for (int x=1; x<COLS-1; x++)
      {
         int at=y*COLS+x;
         if (r->map[at]!=WALL) continue;
         gboolean across=r->map[at-1] && r->map[at+1];
         gboolean down=r->map[at-COLS] && r->map[at+COLS];
         if (across!=down) links[count++]=at;
      }
   for (int i=0; i<14 && count; i++)
   {
      int slot=g_random_int_range(0, count);
      r->map[links[slot]]=PATH;
      links[slot]=links[--count];
   }
   r->map[START+1]=r->map[START+COLS]=PATH;
}

/* Relays appear in different areas, clear of the starting cells and exit. */
static void populate(Relay *r)
{
   for (guint i=0; i<r->total; i++)
   {
      int eligible[COUNT], count=0, zone=i%4;
      for (int y=1; y<ROWS-1; y+=2)
         for (int x=1; x<COLS-1; x+=2)
         {
            int at=y*COLS+x;
            int area=(y>=ROWS/2)*2+(x>=COLS/2);
            if (area!=zone || x+y<6 || r->map[at]!=PATH || at==EXIT) continue;
            if (at!=homes[0] && at!=homes[1] && at!=homes[2]) eligible[count++]=at;
         }
      r->map[eligible[g_random_int_range(0, count)]]=SIGNAL;
   }
   int near_shield=3*COLS+3, far_shield=(ROWS-4)*COLS+5;
   if (r->map[near_shield]!=SIGNAL) r->map[near_shield]=BARRIER;
   if (r->map[far_shield]!=SIGNAL) r->map[far_shield]=BARRIER;
   r->map[START+2]=SURGE;
   int distant[COUNT], count=0;
   for (int i=0; i<COUNT; i++)
   {
      if (r->map[i]!=PATH || i==START || i==EXIT || i==homes[0] || i==homes[1] || i==homes[2]) continue;
      if (i/COLS>=ROWS/2) distant[count++]=i;
      if (g_random_int_range(0, 5)==0) r->map[i]=ENERGY;
   }
   r->map[distant[g_random_int_range(0, count)]]=SURGE;
}

/* Reset movement after a hit while keeping the relays already collected. */
static void respawn(Relay *r)
{
   r->player=(Pilot){START,-1,EAST,0};
   for (guint i=0; i<r->drones_count; i++) r->drones[i]=(Pilot){homes[i],-1,WEST,0};
   r->dashing=0;
   r->wanted=NO_DIRECTION;
   r->route.cell=r->preview.cell=-1;
   r->started=FALSE;
}

/* Later mazes bring more objectives and an extra patrolling drone. */
static void setup(Arcade *a)
{
   Relay *r=a->state;
   r->total=r->remaining=3+MIN(2, (a->stage-1)/2);
   r->drones_count=a->stage>=3 ? 3 : 2;
   r->charge=100;
   r->lives=3;
   carve(r);
   populate(r);
   respawn(r);
}

/* Measure path distance from a target using a bounded breadth-first search. */
static void paths(const Relay *r, int target, int distance[COUNT])
{
   int queue[COUNT], tail=1;
   for (int i=0; i<COUNT; i++) distance[i]=COUNT+1;
   distance[target]=0;
   queue[0]=target;
   for (int head=0; head<tail; head++)
   {
      int at=queue[head];
      for (int d=0; d<4; d++)
      {
         int next=at+increments[d];
         if (!r->map[next] || distance[next]<=COUNT) continue;
         distance[next]=distance[at]+1;
         queue[tail++]=next;
      }
   }
}

/* Follow a shortest route, preferring to continue straight when routes tie. */
static Direction route_turn(int at, Direction heading, const Route *route)
{
   for (int i=0; i<4; i++)
   {
      Direction turn=(heading+i)%4;
      if (route->distance[at+increments[turn]]<route->distance[at]) return turn;
   }
   return NO_DIRECTION;
}

/* Compare both ends of a partially traveled corridor. */
static gboolean route_reverses(const Pilot *p, const Route *route)
{
   if (p->next<0) return FALSE;
   double forward=1-p->progress+route->distance[p->next];
   return p->progress+route->distance[p->cell]<forward;
}

/* Reverse direction while preserving the pilot's exact position. */
static void reverse_pilot(Pilot *p)
{
   int previous=p->cell;
   p->cell=p->next;
   p->next=previous;
   p->heading=(p->heading+2)%4;
   p->progress=1-p->progress;
}

/* Keep following the clicked route until its destination or a keyboard turn. */
static Direction player_turn(Relay *r)
{
   int at=r->player.cell;
   Direction heading=r->player.heading;
   if (r->route.cell>=0) return route_turn(at, heading, &r->route);
   if (r->wanted!=NO_DIRECTION && r->map[at+increments[r->wanted]]) return r->wanted;
   return r->map[at+increments[heading]] ? heading : NO_DIRECTION;
}

/* Drones seek their normal targets until a surge makes them flee the pilot. */
static Direction drone_turn(Relay *r, const Pilot *p, int index)
{
   gboolean flee=r->surge>0;
   int target=r->player.next<0 ? r->player.cell : r->player.next;
   if (!flee && index==1)
   {
      int step=increments[r->player.heading];
      for (int i=0; i<4 && r->map[target+step]; i++) target+=step;
   }
   if (!flee && index==2 && (int)r->time%10<7)
      target=(int)r->time%10<4 ? EXIT : homes[0];
   if (!flee && target==p->cell && index==2) target=homes[2];
   int distance[COUNT];
   paths(r, target, distance);
   int best=COUNT+1;
   Direction choice=NO_DIRECTION;
   for (int i=0; i<4; i++)
   {
      Direction d=(p->heading+i)%4;
      int next=p->cell+increments[d];
      if (!r->map[next]) continue;
      int rank=flee ? COUNT-distance[next] : distance[next];
      if (rank>=best) continue;
      choice=d;
      best=rank;
   }
   return choice;
}

/* Score an arrival once and allow the exit after all relays are restored. */
static void arrive(Arcade *a)
{
   Relay *r=a->state;
   int at=r->player.cell;
   Tile tile=r->map[at];
   if (tile==ENERGY)
   {
      r->charge=MIN(100, r->charge+25);
      a->score+=18;
      sound_play(FX_ENERGY, 0);
   }
   if (tile==SIGNAL)
   {
      r->remaining--;
      r->charge=MIN(100, r->charge+35);
      a->score+=160;
      sound_play(FX_SIGNAL, 0);
   }
   if (tile==BARRIER)
   {
      r->shield=TRUE;
      sound_play(FX_SHIELD, 0);
   }
   if (tile==SURGE)
   {
      r->surge=SURGE_SECONDS;
      sound_play(FX_SURGE, 0);
   }
   r->map[at]=PATH;
   if (at==EXIT && !r->remaining)
   {
      a->score+=300*r->lives;
      a->phase=STAGE_DONE;
   }
}

/* Integrate travel to tile centers before checking the next turn. */
static void travel(Arcade *a, Pilot *p, int enemy, double distance)
{
   Relay *r=a->state;
   while (distance>0 && a->phase==PLAYING)
   {
      if (p->next<0)
      {
         Direction turn=enemy<0 ? player_turn(r) : drone_turn(r, p, enemy);
         if (turn==NO_DIRECTION) return;
         p->heading=turn;
         p->next=p->cell+increments[turn];
      }
      double left=1-p->progress;
      if (distance<left)
      {
         p->progress+=distance;
         return;
      }
      distance-=left;
      p->cell=p->next;
      p->next=-1;
      p->progress=0;
      if (enemy<0) arrive(a);
   }
}

/* Use interpolated positions for drawing and for contact between tiles. */
static void position(const Pilot *p, double *x, double *y)
{
   *x=p->cell%COLS+0.5;
   *y=p->cell/COLS+0.5;
   if (p->next<0) return;
   *x+=(p->next%COLS-p->cell%COLS)*p->progress;
   *y+=(p->next/COLS-p->cell/COLS)*p->progress;
}

/* During a surge, contact captures the drone even when the pilot is dashing. */
static void contact(Arcade *a)
{
   Relay *r=a->state;
   double x, y;
   position(&r->player, &x, &y);
   for (guint i=0; i<r->drones_count; i++)
   {
      guint bit=1u<<i;
      if (r->captured&bit) continue;
      double u, v;
      position(&r->drones[i], &u, &v);
      if (hypot(x-u, y-v)>0.58) continue;
      if (r->surge>0)
      {
         r->captured|=bit;
         a->score+=240;
         sound_play(FX_CAPTURE, 0);
         continue;
      }
      if (r->dashing>0 || r->invulnerable>0) return;
      r->invulnerable=1.6;
      if (r->shield) r->shield=FALSE;
      else if (--r->lives) respawn(r);
      else a->phase=GAME_OVER;
      if (a->phase==PLAYING) sound_play(FX_IMPACT, 0);
      return;
   }
}

/* Captured drones return to their pads once the surge runs out. */
static void expire_surge(Relay *r, double dt)
{
   r->surge=MAX(0, r->surge-dt);
   if (r->surge>0 || !r->captured) return;
   for (guint i=0; i<r->drones_count; i++)
      if (r->captured&(1u<<i)) r->drones[i]=(Pilot){homes[i],-1,WEST,0};
   r->captured=0;
   r->invulnerable=MAX(r->invulnerable, 0.6);
}

/* Keep the start safe until the pilot chooses a direction or destination. */
static gboolean step(Arcade *a, double dt)
{
   Relay *r=a->state;
   if (!r->started) return FALSE;
   r->time+=dt;
   r->dashing=MAX(0, r->dashing-dt);
   r->invulnerable=MAX(0, r->invulnerable-dt);
   r->charge=MIN(100, r->charge+7*dt);
   expire_surge(r, dt);
   travel(a, &r->player, -1, (r->dashing>0 ? 13.8 : 6.5)*dt);
   for (guint i=0; i<r->drones_count && a->phase==PLAYING; i++)
      if (!(r->captured&(1u<<i)))
         travel(a, &r->drones[i], i, (r->surge>0 ? 2.8 : MIN(6.0, 4.10+0.22*a->stage+0.10*i))*dt);
   if (a->phase==PLAYING) contact(a);
   return a->phase==PLAYING && r->started;
}

/* Render the maze as connected tracks rather than individual wall sprites. */
static void tracks(cairo_t *cr, Relay *r)
{
   for (int y=1; y<ROWS-1; y++)
      for (int x=1; x<COLS-1; x++)
      {
         int at=y*COLS+x;
         if (!r->map[at]) continue;
         double px=FIELD_X+(x+0.5)*CELL, py=FIELD_Y+(y+0.5)*CELL;
         if (r->map[at+1])
         {
            cairo_move_to(cr, px, py);
            cairo_line_to(cr, px+CELL, py);
         }
         if (r->map[at+COLS])
         {
            cairo_move_to(cr, px, py);
            cairo_line_to(cr, px, py+CELL);
         }
      }
   cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
   cairo_set_line_width(cr, 24);
   ink(cr, 0x25445c, 1);
   cairo_stroke_preserve(cr);
   cairo_set_line_width(cr, 20);
   ink(cr, 0x152d41, 1);
   cairo_stroke_preserve(cr);
   cairo_set_line_width(cr, 1);
   ink(cr, 0x31546c, 1);
   cairo_stroke(cr);
}

/* Trace the same steps the pilot would take from its current position. */
static void draw_route(cairo_t *cr, const Relay *r, guint color)
{
   gboolean preview=r->preview.cell>=0 && r->preview.cell!=r->route.cell;
   const Route *route=preview ? &r->preview : &r->route;
   if (route->cell<0) return;
   const Pilot *p=&r->player;
   Direction heading=p->heading;
   int at=p->cell;
   if (p->next>=0)
   {
      if (route_reverses(p, route)) heading=(heading+2)%4;
      else at=p->next;
   }
   cairo_save(cr);
   double x, y;
   position(p, &x, &y);
   cairo_move_to(cr, FIELD_X+x*CELL, FIELD_Y+y*CELL);
   while (TRUE)
   {
      x=FIELD_X+(at%COLS+0.5)*CELL;
      y=FIELD_Y+(at/COLS+0.5)*CELL;
      cairo_line_to(cr, x, y);
      heading=route_turn(at, heading, route);
      if (heading==NO_DIRECTION) break;
      at+=increments[heading];
   }
   double dashes[]={4, 6};
   if (preview) cairo_set_dash(cr, dashes, G_N_ELEMENTS(dashes), 0);
   cairo_set_line_width(cr, 2.5);
   cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
   ink(cr, color, preview ? 0.6 : 0.8);
   cairo_stroke(cr);
   cairo_set_dash(cr, NULL, 0, 0);
   dot(cr, x, y, 14, color, 0.2);
   cairo_arc(cr, x, y, 12.5, 0, 2*G_PI);
   cairo_set_line_width(cr, 1.5);
   ink(cr, color, 0.85);
   cairo_stroke(cr);
   cairo_restore(cr);
}

/* The small shuttle and the pursuers have distinct silhouettes. */
static void ship(cairo_t *cr, const Pilot *pilot, gboolean player, guint color, double alpha)
{
   double x, y;
   position(pilot, &x, &y);
   cairo_save(cr);
   cairo_translate(cr, FIELD_X+x*CELL, FIELD_Y+y*CELL);
   cairo_rotate(cr, pilot->heading*G_PI_2);
   dot(cr, 0, 0, 14, color, 0.17*alpha);
   if (player)
   {
      cairo_move_to(cr, 0, -13);
      cairo_line_to(cr, 10, 7);
      cairo_line_to(cr, 0, 4);
      cairo_line_to(cr, -10, 7);
      cairo_close_path(cr);
      ink(cr, color, alpha);
      cairo_fill(cr);
      dot(cr, 0, -3, 2.8, 0x16465b, alpha);
   }
   else
   {
      rounded(cr, -10, -10, 20, 20, 5);
      ink(cr, color, alpha);
      cairo_fill(cr);
      box(cr, -6, -6, 12, 6, 3, 0x273148);
      dot(cr, 0, -3, 1.6, INK, alpha);
   }
   cairo_restore(cr);
}

/* Show pickups, the exit and both shades of a vulnerable drone. */
static void board(Arcade *a, cairo_t *cr)
{
   Relay *r=a->state;
   ink(cr, 0x102032, 1);
   cairo_paint(cr);
   grid(cr, FIELD_X, FIELD_Y, COLS*CELL, ROWS*CELL, CELL, 0x16283b);
   tracks(cr, r);
   if (a->phase==PLAYING) draw_route(cr, r, a->game->accent);
   for (int i=0; i<COUNT; i++)
   {
      Tile tile=r->map[i];
      if (tile<ENERGY) continue;
      double x=FIELD_X+(i%COLS+0.5)*CELL, y=FIELD_Y+(i/COLS+0.5)*CELL;
      if (tile==ENERGY) dot(cr, x, y, 3.2, 0x77b6d7, 1);
      if (tile==SIGNAL)
      {
         dot(cr, x, y, 13+1.5*sin(r->time*5), 0xffd88a, 0.22);
         box(cr, x-8, y-8, 16, 16, 5, 0xffd88a);
         box(cr, x-2.5, y-4.5, 5, 9, 2.5, 0x5b4835);
      }
      if (tile==BARRIER)
      {
         dot(cr, x, y, 8, 0x76ebba, 1);
         dot(cr, x, y, 4.2, 0x264f56, 1);
      }
      if (tile==SURGE)
      {
         dot(cr, x, y, 12, surge_color, 0.24);
         cairo_move_to(cr, x+1, y-10);
         cairo_line_to(cr, x-7, y+1);
         cairo_line_to(cr, x-1, y+1);
         cairo_line_to(cr, x-2, y+10);
         cairo_line_to(cr, x+7, y-2);
         cairo_line_to(cr, x+1, y-2);
         cairo_close_path(cr);
         ink(cr, surge_color, 1);
         cairo_fill(cr);
      }
   }
   double x=FIELD_X+(EXIT%COLS+0.5)*CELL, y=FIELD_Y+(EXIT/COLS+0.5)*CELL;
   guint color=r->remaining ? 0x4d637a : 0x80e5b3;
   box(cr, x-10, y-10, 20, 20, 5, color);
   box(cr, x-5, y-6, 10, 15, 2, 0x152b3c);
   gboolean bright=((int)(r->surge*4)%2)==0;
   for (guint i=0; i<r->drones_count; i++)
      if (!(r->captured&(1u<<i)))
      {
         guint hue=drone_colors[i];
         if (r->surge>0) hue=bright ? 0xf1dfff : 0x7774af;
         ship(cr, &r->drones[i], FALSE, hue, 1);
      }
   position(&r->player, &x, &y);
   if (r->shield || r->dashing>0 || r->surge>0)
      dot(cr, FIELD_X+x*CELL, FIELD_Y+y*CELL, r->dashing>0 ? 20 : 15, r->surge>0 ? surge_color : a->game->accent, 0.4);
   double alpha=r->invulnerable>0 && ((int)(r->invulnerable*12)%2) ? 0.48 : 1;
   ship(cr, &r->player, TRUE, a->game->accent, alpha);
}

/* Keep exit progress and the resources for evasive maneuvers at hand. */
static void stats(Arcade *a, cairo_t *cr)
{
   Relay *r=a->state;
   char count[24];
   g_snprintf(count, sizeof count, "%u / %u", r->total-r->remaining, r->total);
   fitted_text(cr, 16, 15, 14, MUTED, TRUE, 0, r->remaining ? _("Relays found") : _("Exit unlocked"), SIDE_W-96, 18);
   text(cr, SIDE_W-16, 12, 19, r->remaining ? INK : a->game->accent, TRUE, 1, count);
   fitted_text(cr, 16, 45, 14, MUTED, TRUE, 0, _("Dash charge"), 100, 18);
   meter(cr, 124, 52, SIDE_W-140, r->charge/100, a->game->accent);
   g_autofree char *surge=r->surge>0 ? g_strdup_printf(_("Surge %us"), (guint)ceil(r->surge)) : NULL;
   fitted_text(cr, 16, 72, 14, surge_color, TRUE, 0, surge ? surge : _("Surge"), 100, 18);
   meter(cr, 124, 79, SIDE_W-140, r->surge/SURGE_SECONDS, surge_color);
   fitted_text(cr, 16, 100, 14, INK, FALSE, 0, r->shield ? _("Shield active") : _("Lives"), SIDE_W-90, 18);
   for (guint i=0; i<3; i++) dot(cr, SIDE_W-22-20*i, 109, 4.5, i<r->lives ? a->game->accent : 0x43526b, 1);
}

/* Spend a charge on the same dash from either input. */
static void dash(Relay *r)
{
   if (!r->started || r->charge<45 || r->dashing>0) return;
   r->dashing=0.36;
   r->charge-=45;
   sound_play(FX_DASH, 0);
}

/* Reverse within a corridor immediately and buffer turns for intersections. */
static void key(Arcade *a, guint value)
{
   Relay *r=a->state;
   if (value==GDK_KEY_space) dash(r);
   Direction direction=NO_DIRECTION;
   if (value==GDK_KEY_Up || value==GDK_KEY_w) direction=NORTH;
   if (value==GDK_KEY_Right || value==GDK_KEY_d) direction=EAST;
   if (value==GDK_KEY_Down || value==GDK_KEY_s) direction=SOUTH;
   if (value==GDK_KEY_Left || value==GDK_KEY_a) direction=WEST;
   if (direction!=NO_DIRECTION)
   {
      Pilot *p=&r->player;
      if (!r->started && !r->map[p->cell+increments[direction]]) return;
      r->started=TRUE;
      r->wanted=direction;
      r->route.cell=r->preview.cell=-1;
      if (p->next>=0 && direction==(p->heading+2)%4)
         reverse_pilot(p);
   }
}

/* Preview a nearby track cell and commit that same route on a click. */
static void pointer(Arcade *a, PointerEvent event, double x, double y)
{
   Relay *r=a->state;
   if (!inside(x, y, 0, 0, BOARD_W, BOARD_H))
   {
      r->preview.cell=-1;
      return;
   }
   if (event==SECONDARY_PRESS) dash(r);
   if (event!=MOVE && event!=PRESS) return;
   int cell=START;
   double closest=G_MAXDOUBLE;
   for (int i=0; i<COUNT; i++)
   {
      if (r->map[i]==WALL) continue;
      double dx=FIELD_X+(i%COLS+0.5)*CELL-x, dy=FIELD_Y+(i/COLS+0.5)*CELL-y;
      double distance=dx*dx+dy*dy;
      if (distance>=closest) continue;
      closest=distance;
      cell=i;
   }
   if (cell!=r->preview.cell)
   {
      r->preview.cell=cell;
      paths(r, cell, r->preview.distance);
   }
   if (event==PRESS)
   {
      r->route=r->preview;
      r->wanted=NO_DIRECTION;
      r->started=TRUE;
      if (route_reverses(&r->player, &r->route)) reverse_pilot(&r->player);
   }
}

const Game maze_relay={
   "maze-relay", N_("Maze Relay"), N_("Maze"),
   N_("Find relays to unlock the exit. Use a surge to catch drones."),
   N_("Click   Move to target\nArrows / WASD   Steer\nSpace / right click   Dash\nGold   Relay\nBlue   Recharge\nGreen   Shield\nViolet   Eat drones"),
   0x84e8eb, TRACK_RELAY, sizeof(Relay), setup, step, board, stats, key, pointer
};
