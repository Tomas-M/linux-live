#define _POSIX_C_SOURCE 200809L
#include "score.h"
#include <alsa/asoundlib.h>
#include <math.h>
#include <string.h>

enum { RATE=48000, PERIOD=480, WAVE_BITS=11, WAVE_SIZE=1<<WAVE_BITS };

typedef struct
{
   float harmonics[5], sustain;
   int attack, decay, release;
} Instrument;

/* Attack, decay and release are in milliseconds. */
static const Instrument instruments[TIMBRES]={
   [BASS]= {{.90,.08,.02,0,0},     .63, 12, 125,  95},
   [KEYS]= {{.69,.20,.07,.02,.02}, .22,  5, 245, 180},
   [GLASS]={{.76,0,.14,.08,.02},   .09,  3, 280, 220},
   [PAD]=  {{.68,.17,.08,.05,.02}, .82, 95, 320, 420},
   [PULSE]={{.73,.11,.11,.02,.03}, .38,  6, 105, 110},
   [CHIP]= {{.75,0,.17,0,.08},    .54,  2,  45,  46},
   [WOOD]= {{.55,.24,.14,.05,.02}, .03,  2,  38,  60},
   [AIR]=  {{0},                  .04,  2,  44,  70}
};

typedef struct
{
   guint32 phase, increment;
   gint32 bend;
   Timbre timbre;
   int age, length, attack, decay, release;
   float left, right, sustain, filter;
} Voice;

typedef struct { Voice voice[32]; guint count; } Voices;
typedef struct
{
   float waves[TIMBRES][WAVE_SIZE];
   Voices song, effects;
   guint32 noise;
   guint section, step, until_step;
   float music_gain;
} Mixer;

typedef struct { SoundEffect effect; int transpose; } Cue;
static struct
{
   GMutex lock;
   GCond changed;
   GThread *thread;
   Soundtrack track;
   gboolean audible, playing, stop;
   guint revision, count;
   Cue pending[24];
} audio;

/* Build smooth oscillators once for the mixer thread. */
static void waves(Mixer *mixer)
{
   for (int i=0; i<WAVE_SIZE; i++)
   {
      double phase=2*G_PI*i/WAVE_SIZE;
      for (int harmonic=0; harmonic<5; harmonic++)
      {
         float sample=sin(phase*(harmonic+1));
         for (int tone=0; tone<TIMBRES; tone++)
            mixer->waves[tone][i]+=sample*instruments[tone].harmonics[harmonic];
      }
   }
}

/* Convert semitones to unsigned fixed-point phase increments. */
static guint32 increment(int pitch)
{
   return 440*exp2((pitch-69)/12.0)*(4294967296.0/RATE);
}

/* Use a short envelope and constant-power stereo panning for each voice. */
static void note(Voices *voices, Timbre tone, int pitch, int glide, int delay, int length, float gain, int pan)
{
   if (voices->count==G_N_ELEMENTS(voices->voice)) return;
   const Instrument *shape=&instruments[tone];
   int attack=MIN(length/4, shape->attack*(RATE/1000));
   guint32 start=increment(pitch);
   voices->voice[voices->count++]=(Voice){
      .increment=start, .bend=((gint64)increment(pitch+glide)-start)/length, .timbre=tone,
      .age=-delay, .length=length, .attack=attack, .decay=shape->decay*(RATE/1000),
      .release=MIN((length-attack)/2, shape->release*(RATE/1000)), .sustain=shape->sustain,
      .left=gain*sqrtf((100-pan)/200.0f), .right=gain*sqrtf((100+pan)/200.0f)
   };
}

/* Mix only live voices, recycling each slot when its envelope ends. */
static void mix_voices(Mixer *mixer, Voices *voices, float gain, float *left, float *right)
{
   for (guint i=0; i<voices->count;)
   {
      Voice *v=&voices->voice[i];
      int age=v->age++;
      if (age>=v->length)
      {
         *v=voices->voice[--voices->count];
         continue;
      }
      i++;
      if (age<0) continue;
      float level=v->sustain;
      if (age<v->attack) level=(float)age/v->attack;
      else if (age<v->attack+v->decay)
      {
         float tail=1-(float)(age-v->attack)/v->decay;
         level+=(1-level)*tail*tail;
      }
      int remaining=v->length-age;
      if (remaining<v->release)
      {
         float tail=(float)remaining/v->release;
         level*=tail*tail;
      }
      float sample;
      if (v->timbre==AIR)
      {
         mixer->noise=mixer->noise*1664525u+1013904223u;
         float noise=(mixer->noise>>16)/32768.0f-1;
         v->filter+=.38f*(noise-v->filter);
         sample=v->filter;
      }
      else
      {
         guint index=v->phase>>(32-WAVE_BITS);
         sample=mixer->waves[v->timbre][index];
         v->phase+=v->increment;
         v->increment+=v->bend;
      }
      sample*=level*gain;
      *left+=sample*v->left;
      *right+=sample*v->right;
   }
}

/* Lay each bar's voicing under its melody and leave releases across the loop. */
static void music_step(Mixer *mixer, Soundtrack track)
{
   const Score *score=&scores[track];
   const Section *section=&score->sections[mixer->section];
   guint bar=mixer->step/STEPS, step=mixer->step%STEPS;
   guint frames=(RATE*15+score->bpm/2)/score->bpm;
   const guint8 *chord=score->chords[section->progression[bar]];
   const float volume=.0019f;
   for (guint i=0; i<section->parts_count; i++)
   {
      const Part *p=&section->parts[i];
      if (p->at==step)
         note(&mixer->song, p->timbre, chord[p->degree]+12*p->octave, 0,
              0, frames*p->length, p->velocity*volume, p->pan);
   }
   for (guint i=0; i<G_N_ELEMENTS(*section->melody); i++)
   {
      const Melody *m=&section->melody[bar][i];
      if (m->pitch && m->at==step)
         note(&mixer->song, section->lead, m->pitch+12*section->octave, 0, 0, frames*m->length, m->velocity*volume, -8);
   }
   if (++mixer->step==section->bars*STEPS)
   {
      mixer->step=0;
      mixer->section=(mixer->section+1)%score->section_count;
   }
   mixer->until_step=frames;
}

/* Play a short cue over the mix, without changing the music transport. */
static void effect(Mixer *mixer, Cue cue)
{
   for (guint i=0; i<G_N_ELEMENTS(effects[cue.effect]); i++)
   {
      const EffectNote *n=&effects[cue.effect][i];
      if (!n->length) break;
      note(&mixer->effects, n->timbre, n->pitch+cue.transpose, n->glide,
           n->at*(RATE/100), n->length*(RATE/100), n->velocity*.0048f, 0);
   }
}

/* Ease the music in and out so end-of-stage cues have room in the mix. */
static void render(Mixer *mixer, Soundtrack track, gboolean playing, gint16 samples[PERIOD*2])
{
   for (int i=0; i<PERIOD; i++)
   {
      float left=0, right=0;
      float change=1.0f/(RATE/12);
      if (playing) mixer->music_gain=MIN(1, mixer->music_gain+change);
      else mixer->music_gain=MAX(0, mixer->music_gain-change);
      if (mixer->music_gain>0)
      {
         if (!mixer->until_step) music_step(mixer, track);
         mixer->until_step--;
         mix_voices(mixer, &mixer->song, mixer->music_gain, &left, &right);
      }
      mix_voices(mixer, &mixer->effects, 1, &left, &right);
      samples[2*i]=(gint16)(CLAMP(left,-1,1)*32767);
      samples[2*i+1]=(gint16)(CLAMP(right,-1,1)*32767);
   }
}

/* Start early even if the default ALSA mixer fixes the hardware buffer size. */
static snd_pcm_t *open_output(snd_pcm_sframes_t *lead)
{
   snd_pcm_t *pcm;
   if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK)<0) return NULL;
   snd_pcm_uframes_t buffer, period;
   snd_pcm_sw_params_t *params;
   snd_pcm_sw_params_alloca(&params);
   if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16, SND_PCM_ACCESS_RW_INTERLEAVED, 2, RATE, 1, 36000)<0) goto failed;
   if (snd_pcm_get_params(pcm, &buffer, &period)<0) goto failed;
   snd_pcm_uframes_t prefill=MIN(buffer, MAX(3u*PERIOD, period+PERIOD));
   if (snd_pcm_sw_params_current(pcm, params)<0) goto failed;
   if (snd_pcm_sw_params_set_start_threshold(pcm, params, prefill)<0) goto failed;
   if (snd_pcm_sw_params(pcm, params)<0) goto failed;
   *lead=prefill;
   return pcm;

failed:
   snd_pcm_close(pcm);
   return NULL;
}

/* Limit queued samples on shared routes so actions don't wait behind the music. */
static void pace_output(snd_pcm_t *pcm, snd_pcm_sframes_t lead)
{
   for (int i=0; i<3; i++)
   {
      snd_pcm_sframes_t delay;
      if (snd_pcm_delay(pcm, &delay)<0 || delay<=lead) return;
      g_usleep(MIN(delay-lead, PERIOD)*G_USEC_PER_SEC/RATE);
   }
}

/* Handle a full ring buffer and recover from underruns without blocking GTK. */
static gboolean write_period(snd_pcm_t *pcm, const gint16 *samples)
{
   for (int sent=0; sent<PERIOD;)
   {
      snd_pcm_sframes_t n=snd_pcm_writei(pcm, samples+2*sent, PERIOD-sent);
      if (n>0)
      {
         sent+=n;
         continue;
      }
      if (n==0 || n==-EAGAIN)
      {
         int ready=snd_pcm_wait(pcm, 24);
         if (ready>0) continue;
         if (ready==0) return TRUE;
         n=ready;
      }
      if (n!=-EPIPE || snd_pcm_prepare(pcm)<0) return FALSE;
   }
   return TRUE;
}

/* The worker owns the PCM and mixer. GTK passes only short cues and playback state. */
static gpointer audio_worker(gpointer unused)
{
   (void)unused;
   Mixer mixer={0};
   waves(&mixer);
   Soundtrack current=TRACK_NONE;
   guint revision=0, quiet=0;
   snd_pcm_t *pcm=NULL;
   snd_pcm_sframes_t lead=0;
   for (;;)
   {
      g_mutex_lock(&audio.lock);
      while (!audio.stop && !pcm && !(audio.audible && (audio.playing || audio.count)))
         g_cond_wait(&audio.changed, &audio.lock);
      gboolean stop=audio.stop, audible=audio.audible, playing=audio.playing;
      gboolean changed=audio.revision!=revision;
      revision=audio.revision;
      Soundtrack track=audio.track;
      Cue pending[G_N_ELEMENTS(audio.pending)];
      guint count=audio.count;
      memcpy(pending, audio.pending, count*sizeof *pending);
      audio.count=0;
      g_mutex_unlock(&audio.lock);
      if (stop) break;
      if (changed)
      {
         if (pcm)
         {
            snd_pcm_drop(pcm);
            snd_pcm_close(pcm);
            pcm=NULL;
         }
         mixer.effects.count=0;
         mixer.music_gain=0;
      }
      if (track!=current)
      {
         mixer.song.count=mixer.section=mixer.step=mixer.until_step=0;
         current=track;
      }
      if (!audible) continue;
      if (!pcm) pcm=open_output(&lead);
      if (pcm)
      {
         for (guint i=0; i<count; i++) effect(&mixer, pending[i]);
         gboolean busy=playing || mixer.effects.count || mixer.music_gain>0;
         quiet=busy ? 0 : quiet+1;
         /* Leave enough silence for the buffered tail to play before releasing the device. */
         if (quiet>15)
         {
            snd_pcm_close(pcm);
            pcm=NULL;
            quiet=0;
            continue;
         }
         gint16 samples[PERIOD*2];
         render(&mixer, track, playing, samples);
         if (write_period(pcm, samples))
         {
            pace_output(pcm, lead);
            continue;
         }
         snd_pcm_close(pcm);
         pcm=NULL;
         mixer.effects.count=0;
      }
      /* No device or a disconnected route. Try again on gameplay or audio state changes. */
      g_mutex_lock(&audio.lock);
      while (!audio.stop && audio.revision==revision)
         g_cond_wait(&audio.changed, &audio.lock);
      g_mutex_unlock(&audio.lock);
   }
   if (pcm)
   {
      snd_pcm_drop(pcm);
      snd_pcm_close(pcm);
   }
   return NULL;
}

/* A change of game or an interruption drops queued audio from the old scene. */
void sound_set(Soundtrack track, gboolean audible, gboolean playing)
{
   g_mutex_lock(&audio.lock);
   if (audio.track!=track || audio.audible!=audible)
   {
      audio.revision++;
      audio.count=0;
      audio.track=track;
      audio.audible=audible;
      audio.playing=playing;
      if (audible && !audio.thread) audio.thread=g_thread_new("games-audio", audio_worker, NULL);
      g_cond_signal(&audio.changed);
   }
   else if (audio.playing!=playing)
   {
      audio.playing=playing;
      g_cond_signal(&audio.changed);
   }
   g_mutex_unlock(&audio.lock);
}

/* Coalesce simultaneous collisions of the same kind. */
void sound_play(SoundEffect cue, int transpose)
{
   g_mutex_lock(&audio.lock);
   if (audio.audible && audio.count<G_N_ELEMENTS(audio.pending))
   {
      guint i=0;
      while (i<audio.count && audio.pending[i].effect!=cue) i++;
      if (i==audio.count)
      {
         audio.pending[audio.count++]=(Cue){cue, transpose};
         g_cond_signal(&audio.changed);
      }
   }
   g_mutex_unlock(&audio.lock);
}

/* Signal and join the sole worker before the application exits. */
void sound_stop(void)
{
   if (!audio.thread) return;
   g_mutex_lock(&audio.lock);
   audio.stop=TRUE;
   g_cond_signal(&audio.changed);
   g_mutex_unlock(&audio.lock);
   g_thread_join(audio.thread);
}
