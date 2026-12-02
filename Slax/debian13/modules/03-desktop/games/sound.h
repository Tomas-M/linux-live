#ifndef SLAX_GAMES_SOUND_H
#define SLAX_GAMES_SOUND_H

#include <glib.h>

typedef enum { TRACK_NONE, TRACK_BREAKER, TRACK_CIRCUIT, TRACK_PRISM, TRACK_RELAY } Soundtrack;
typedef enum
{
   FX_CLEAR, FX_LOST,
   FX_SERVE, FX_WALL, FX_PADDLE, FX_ARMOR, FX_BRICK, FX_BOOST, FX_BEAM, FX_MISS,
   FX_SLIDE, FX_ROTATE, FX_LOCK, FX_LINES, FX_RESERVE, FX_OVERLOAD,
   FX_SELECT, FX_SWAP, FX_RETURN, FX_MATCH, FX_HINT,
   FX_ENERGY, FX_SIGNAL, FX_SHIELD, FX_SURGE, FX_DASH, FX_CAPTURE, FX_IMPACT
} SoundEffect;

void sound_set(Soundtrack track, gboolean audible, gboolean playing);
void sound_play(SoundEffect effect, int transpose);
void sound_stop(void);

#endif
