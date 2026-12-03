#ifndef SLAX_CNJP_ENGINE_H
#define SLAX_CNJP_ENGINE_H

#include <glib.h>

enum Mode { DIRECT, JAPANESE, PINYIN_SIMPLIFIED, PINYIN_TRADITIONAL, ZHUYIN, MODE_COUNT };
enum { PAGE_SIZE=7, INPUT_LIMIT=96, CANDIDATE_LIMIT=140 };

typedef struct
{
   const char *text;
   guint bytes;
} Candidate;

typedef struct
{
   GString *input, *preview, *kana;
   Candidate choices[CANDIDATE_LIMIT];
   guint count, selected;
   gboolean picking;
} Composition;

gboolean dictionary_load(const char *dir);
enum Mode locale_mode(const char *lang);
Composition *composition_new(void);
void composition_free(gpointer data);
void composition_update(Composition *text, enum Mode mode);
gboolean composition_accepts(const Composition *text, enum Mode mode, gunichar key);

#endif
