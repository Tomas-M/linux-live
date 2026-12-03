#include "arcade.h"

enum { COLS=10, ROWS=6, BRICK_W=52, BRICK_H=25, PITCH_X=58, PITCH_Y=31,
       FIELD_X=29, FIELD_Y=49, PADDLE_Y=460, RADIUS=7, MAX_BALLS=3, MAX_DROPS=6 };
typedef enum { NO_BOOST, WIDE, SPLIT, SHIELD } Boost;

typedef struct { guint hp, armor; Boost boost; } Brick;
typedef struct { double x, y, vx, vy; gboolean live; } Ball;
typedef struct { double x, y; Boost boost; } Drop;

typedef struct
{
   Brick bricks[ROWS][COLS];
   Ball balls[MAX_BALLS];
   Drop drops[MAX_DROPS];
   double paddle, target, wide, pulse, beam_x;
   guint lives, left, chain, charge;
   gboolean shield;
} Breaker;

static const guint colors[]={0xf1758b, 0xf2a36e, 0xf3cb79, 0x7dbadf, 0x9a8ff2, 0xce86cc};
static const guint boosts[]={0, 0x6fdaac, 0xb9a2ff, 0x80d6fc};

/* Each successive wave uses a different silhouette and strengthens its blocks. */
static void setup(Arcade *a)
{
   Breaker *b=a->state;
   b->paddle=b->target=BOARD_W/2;
   b->lives=3;
   for (int row=0; row<ROWS; row++)
      for (int col=0; col<COLS; col++)
      {
         int edge=MIN(col, COLS-1-col);
         switch ((a->stage-1)%4)
         {
            case 0: if (row==ROWS-1 && edge<2) continue; break;
            case 1: if ((row+edge)%4==3) continue; break;
            case 2: if (row>edge+1 && row>2) continue; break;
            case 3: if ((row+1)%3==0 && col%3!=1) continue; break;
         }
         guint armor=1;
         if (a->stage>1 && (row+col+a->stage)%3==0) armor++;
         if (a->stage>3 && (row+2*col)%5==0) armor++;
         Boost boost=(row+col*3+a->stage)%9==0 ? 1+(row+col+a->stage)%3 : NO_BOOST;
         b->bricks[row][col]=(Brick){armor,armor,boost};
         b->left++;
      }
}

/* Widening affects both the visible paddle and its collision surface. */
static double half_paddle(const Breaker *b)
{
   return b->wide>0 ? 78 : 56;
}

/* Count only balls still in play so the player loses at most one life per volley. */
static guint active_balls(const Breaker *b)
{
   guint count=0;
   for (guint i=0; i<G_N_ELEMENTS(b->balls); i++) count+=b->balls[i].live;
   return count;
}

/* Use the same angle for the shot and its dotted trajectory. */
static double serve_angle(const Breaker *b)
{
   return 0.25+(BOARD_W/2-b->paddle)/BOARD_W;
}

/* Serve at an inward angle to give the initial shot a predictable direction. */
static void serve(Arcade *a)
{
   Breaker *b=a->state;
   if (active_balls(b)) return;
   double speed=MIN(470, 343+a->stage*23.0);
   double angle=serve_angle(b);
   b->balls[0]=(Ball){b->paddle,PADDLE_Y-RADIUS-2,speed*sin(angle),-speed*cos(angle),TRUE};
   sound_play(FX_SERVE, 0);
}

/* Damage a block and release its bonus only when it breaks. */
static void hit(Arcade *a, int row, int col)
{
   Breaker *b=a->state;
   Brick *brick=&b->bricks[row][col];
   if (!brick->hp) return;
   if (--brick->hp)
   {
      a->score+=15;
      b->charge=MIN(100, b->charge+4);
      sound_play(FX_ARMOR, 0);
      return;
   }
   const int pitches[]={12,10,7,5,3,0};
   sound_play(FX_BRICK, pitches[row]);
   b->chain++;
   a->score+=60+12*MIN(b->chain-1, 12);
   b->left--;
   b->charge=MIN(100, b->charge+10);
   if (brick->boost==NO_BOOST) return;
   for (guint i=0; i<G_N_ELEMENTS(b->drops); i++)
      if (b->drops[i].boost==NO_BOOST)
      {
         b->drops[i]=(Drop){FIELD_X+col*PITCH_X+BRICK_W/2,FIELD_Y+row*PITCH_Y+BRICK_H,brick->boost};
         break;
      }
}

/* The charged beam damages the column above the paddle. */
static void fire(Arcade *a)
{
   Breaker *b=a->state;
   if (b->charge<100 || !active_balls(b)) return;
   int col=CLAMP((int)((b->paddle-FIELD_X)/PITCH_X), 0, COLS-1);
   b->charge=0;
   for (int row=0; row<ROWS; row++) hit(a, row, col);
   b->beam_x=FIELD_X+col*PITCH_X+BRICK_W/2;
   b->pulse=0.28;
   sound_play(FX_BEAM, 0);
}

/* Preserve the original ball's velocity while adding diverging shots. */
static void split(Breaker *b)
{
   Ball source={0};
   for (guint i=0; i<G_N_ELEMENTS(b->balls); i++)
      if (b->balls[i].live)
      {
         source=b->balls[i];
         break;
      }
   if (!source.live) return;
   double speed=hypot(source.vx, source.vy);
   int sign=1;
   for (guint i=0; i<G_N_ELEMENTS(b->balls); i++)
      if (!b->balls[i].live)
      {
         double angle=0.66*sign;
         b->balls[i]=(Ball){source.x,source.y,speed*sin(angle),-speed*cos(angle),TRUE};
         sign=-sign;
      }
}

/* Resolve a circle against the nearest surface of an occupied block. */
static void bounce_block(Arcade *a, Ball *ball, double last_x, double last_y)
{
   Breaker *b=a->state;
   for (int row=0; row<ROWS; row++)
      for (int col=0; col<COLS; col++)
      {
         if (!b->bricks[row][col].hp) continue;
         double x=FIELD_X+col*PITCH_X, y=FIELD_Y+row*PITCH_Y;
         double dx=ball->x-CLAMP(ball->x, x, x+BRICK_W);
         double dy=ball->y-CLAMP(ball->y, y, y+BRICK_H);
         if (dx*dx+dy*dy>=RADIUS*RADIUS) continue;
         if (fabs(dy)>=fabs(dx) || last_y<=y || last_y>=y+BRICK_H)
         {
            ball->y=last_y;
            ball->vy=-ball->vy;
         }
         else
         {
            ball->x=last_x;
            ball->vx=-ball->vx;
         }
         double speed=hypot(ball->vx, ball->vy);
         double gain=MIN(1.024, MAX(1, MIN(760, 580+a->stage*22.0)/speed));
         ball->vx*=gain;
         ball->vy*=gain;
         hit(a, row, col);
         return;
      }
}

/* Short integration steps keep fast shots from tunneling through blocks. */
static void move_ball(Arcade *a, Ball *ball, double dt)
{
   Breaker *b=a->state;
   double last_x=ball->x, last_y=ball->y;
   ball->x+=ball->vx*dt;
   ball->y+=ball->vy*dt;
   if (ball->x<12+RADIUS || ball->x>BOARD_W-12-RADIUS)
   {
      ball->x=CLAMP(ball->x, 12+RADIUS, BOARD_W-12-RADIUS);
      ball->vx=-ball->vx;
      sound_play(FX_WALL, 0);
   }
   if (ball->y<12+RADIUS)
   {
      ball->y=12+RADIUS;
      ball->vy=fabs(ball->vy);
      sound_play(FX_WALL, 0);
   }
   double pad=half_paddle(b), bounce_y=PADDLE_Y-RADIUS;
   if (ball->vy>0 && last_y<=bounce_y && ball->y>=bounce_y && fabs(ball->x-b->paddle)<pad+RADIUS)
   {
      double angle=CLAMP((ball->x-b->paddle)/pad, -1, 1)*1.12;
      if (fabs(angle)<0.12) angle=angle<0 ? -0.12 : 0.12;
      double speed=hypot(ball->vx, ball->vy);
      ball->vx=speed*sin(angle);
      ball->vy=-speed*cos(angle);
      ball->y=bounce_y;
      b->chain=0;
      sound_play(FX_PADDLE, 0);
   }
   if (b->shield && ball->y>BOARD_H-21-RADIUS && ball->vy>0)
   {
      ball->y=BOARD_H-21-RADIUS;
      ball->vy=-ball->vy;
      b->shield=FALSE;
      sound_play(FX_PADDLE, 7);
   }
   if (ball->y>BOARD_H+RADIUS) ball->live=FALSE;
   if (ball->y<FIELD_Y+ROWS*PITCH_Y+RADIUS) bounce_block(a, ball, last_x, last_y);
}

/* Bonuses are caught at the paddle and otherwise leave the arena. */
static void move_drops(Breaker *b, double dt)
{
   for (guint i=0; i<G_N_ELEMENTS(b->drops); i++)
   {
      Drop *drop=&b->drops[i];
      if (drop->boost==NO_BOOST) continue;
      double previous=drop->y;
      drop->y+=152*dt;
      if (previous<PADDLE_Y && drop->y>=PADDLE_Y && fabs(drop->x-b->paddle)<half_paddle(b)+10)
      {
         if (drop->boost==WIDE) b->wide=15;
         if (drop->boost==SPLIT) split(b);
         if (drop->boost==SHIELD) b->shield=TRUE;
         sound_play(FX_BOOST, 0);
         drop->boost=NO_BOOST;
      }
      if (drop->y>BOARD_H+12) drop->boost=NO_BOOST;
   }
}

/* Drive the volley and keep the idle serve visible without a continuous timer. */
static gboolean step(Arcade *a, double dt)
{
   Breaker *b=a->state;
   gboolean left=held(a, GDK_KEY_Left) || held(a, GDK_KEY_a);
   gboolean right=held(a, GDK_KEY_Right) || held(a, GDK_KEY_d);
   if (left!=right) b->target=b->paddle+(right ? 590 : -590)*dt;
   b->wide=MAX(0, b->wide-dt);
   b->pulse=MAX(0, b->pulse-dt);
   double limit=13+half_paddle(b);
   b->paddle=CLAMP(b->target, limit, BOARD_W-limit);
   gboolean served=active_balls(b)>0;
   int passes=MAX(1, (int)ceil(dt*150));
   for (int pass=0; pass<passes && b->left; pass++)
      for (guint i=0; i<G_N_ELEMENTS(b->balls); i++)
         if (b->balls[i].live) move_ball(a, &b->balls[i], dt/passes);
   if (!b->left)
   {
      a->score+=250*b->lives;
      a->phase=STAGE_DONE;
      return FALSE;
   }
   move_drops(b, dt);
   if (served && !active_balls(b))
   {
      b->chain=0;
      if (!--b->lives) a->phase=GAME_OVER;
      else sound_play(FX_MISS, 0);
   }
   gboolean falling=FALSE;
   for (guint i=0; i<G_N_ELEMENTS(b->drops); i++) falling|=b->drops[i].boost!=NO_BOOST;
   return active_balls(b)>0 || left || right || b->pulse>0 || falling || b->wide>0;
}

/* Draw the arena's blocks, bonus marks and movement trails as vector shapes. */
static void board(Arcade *a, cairo_t *cr)
{
   Breaker *b=a->state;
   ink(cr, 0x111726, 1);
   cairo_paint(cr);
   grid(cr, 13, 13, BOARD_W-26, BOARD_H-26, 28, 0x1a2437);
   ring(cr, 12.5, 12.5, BOARD_W-25, BOARD_H-25, 8, 0x2a3650);
   for (int row=0; row<ROWS; row++)
      for (int col=0; col<COLS; col++)
      {
         Brick brick=b->bricks[row][col];
         if (!brick.hp) continue;
         double x=FIELD_X+col*PITCH_X, y=FIELD_Y+row*PITCH_Y;
         box(cr, x, y+3, BRICK_W, BRICK_H, 5, 0x080f1c);
         box(cr, x, y, BRICK_W, BRICK_H, 5, colors[row]);
         rounded(cr, x+2, y+2, BRICK_W-4, 8, 4);
         ink(cr, 0xffffff, 0.25);
         cairo_fill(cr);
         if (brick.boost) dot(cr, x+BRICK_W/2, y+BRICK_H/2, 4.5, 0x273652, 0.88);
         if (brick.armor>1)
            for (guint i=0; i<brick.hp; i++) dot(cr, x+8+6*i, y+17, 1.7, 0x263552, 0.82);
      }
   if (b->shield)
   {
      rounded(cr, 19, BOARD_H-22, BOARD_W-38, 4, 2);
      ink(cr, boosts[SHIELD], 0.7);
      cairo_fill(cr);
   }
   if (b->pulse>0)
   {
      rounded(cr, b->beam_x-14, FIELD_Y-4, 28, PADDLE_Y-FIELD_Y+12, 8);
      ink(cr, a->game->accent, b->pulse*2.35);
      cairo_fill(cr);
   }
   double pad=half_paddle(b), x=b->paddle-pad;
   box(cr, x, PADDLE_Y+4, 2*pad, 14, 7, 0x4c3b64);
   box(cr, x, PADDLE_Y, 2*pad, 14, 7, b->wide>0 ? boosts[WIDE] : a->game->accent);
   box(cr, x+7, PADDLE_Y+3, 2*pad-14, 3, 1.5, 0xffc7cf);
   if (!active_balls(b))
   {
      double angle=serve_angle(b);
      for (int i=1; i<=4; i++)
         dot(cr, b->paddle+sin(angle)*i*13, PADDLE_Y-10-cos(angle)*i*13, 2, INK, 0.46-i*0.075);
      dot(cr, b->paddle, PADDLE_Y-RADIUS-3, RADIUS, INK, 1);
   }
   for (guint i=0; i<G_N_ELEMENTS(b->balls); i++)
   {
      Ball ball=b->balls[i];
      if (!ball.live) continue;
      for (int n=3; n>0; n--) dot(cr, ball.x-ball.vx*n*0.014, ball.y-ball.vy*n*0.014, 6-n, a->game->accent, 0.40-n*0.09);
      dot(cr, ball.x, ball.y, RADIUS+4, a->game->accent, 0.21);
      dot(cr, ball.x, ball.y, RADIUS, INK, 1);
   }
   for (guint i=0; i<G_N_ELEMENTS(b->drops); i++)
   {
      Drop drop=b->drops[i];
      if (!drop.boost) continue;
      const char *name=drop.boost==WIDE ? "+" : drop.boost==SPLIT ? "2" : "S";
      dot(cr, drop.x, drop.y, 13, boosts[drop.boost], 1);
      text(cr, drop.x, drop.y-9, 14, 0x122238, TRUE, 0.5, name);
   }
}

/* Show resources that can change the next shot. */
static void stats(Arcade *a, cairo_t *cr)
{
   Breaker *b=a->state;
   fitted_text(cr, 16, 15, 14, MUTED, TRUE, 0, _("Lives"), SIDE_W-90, 18);
   for (guint i=0; i<3; i++) dot(cr, SIDE_W-22-20*i, 25, 5, i<b->lives ? a->game->accent : 0x43526b, 1);
   fitted_text(cr, 16, 47, 14, MUTED, TRUE, 0, _("Column pulse"), 116, 18);
   fitted_text(cr, SIDE_W-16, 47, 14, a->game->accent, TRUE, 1, b->charge>=100 ? _("Ready") : "X", 76, 18);
   meter(cr, 16, 73, SIDE_W-32, b->charge/100.0, a->game->accent);
   const char *effect=b->shield ? _("Floor shield active") : b->wide>0 ? _("Wide paddle active") : _("Chain");
   fitted_text(cr, 16, 100, 14, INK, FALSE, 0, effect, b->shield || b->wide>0 ? SIDE_W-32 : SIDE_W-88, 18);
   if (!b->shield && b->wide<=0) number(cr, SIDE_W-16, 98, 16, INK, 1, b->chain);
}

/* The keyboard and pointer both support serving with a single action. */
static void key(Arcade *a, guint value)
{
   if (value==GDK_KEY_space || value==GDK_KEY_Return) serve(a);
   if (value==GDK_KEY_x) fire(a);
}

static void pointer(Arcade *a, PointerEvent event, double x, double y)
{
   if (event!=MOVE && event!=PRESS) return;
   if (x<0 || x>BOARD_W || y<0 || y>BOARD_H) return;
   Breaker *b=a->state;
   double limit=13+half_paddle(b);
   b->paddle=b->target=CLAMP(x, limit, BOARD_W-limit);
   if (event==PRESS) serve(a);
}

const Game pulse_breaker={
   "pulse-breaker", N_("Pulse Breaker"), N_("Wave"),
   N_("Break blocks, catch boosts and fire a charged pulse."),
   N_("Mouse / ← →   Move paddle\nSpace / click   Serve\nX   Fire charged pulse\n+  Wide    2  Split    S  Shield"),
   0xff8ca4, TRACK_BREAKER, sizeof(Breaker), setup, step, board, stats, key, pointer
};
