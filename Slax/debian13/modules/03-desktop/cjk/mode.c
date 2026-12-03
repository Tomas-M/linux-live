#include "mode.h"
#include <string.h>

const InputMethod input_methods[MODE_COUNT]={
   [JAPANESE]={"romaji", "JP"},
   [PINYIN_SIMPLIFIED]={"pinyin-simplified", "CN"},
   [PINYIN_TRADITIONAL]={"pinyin-traditional", "TW"},
   [ZHUYIN]={"zhuyin", "TW"},
   [KOREAN]={"dubeolsik", "KO"}
};

// Match the exact locale without its encoding or modifier.
enum Mode locale_mode(const char *lang)
{
   if (!lang || strcspn(lang, ".@")!=5) return DIRECT;
   if (!strncmp(lang, "ja_JP", 5)) return JAPANESE;
   if (!strncmp(lang, "zh_CN", 5)) return PINYIN_SIMPLIFIED;
   if (!strncmp(lang, "zh_TW", 5)) return PINYIN_TRADITIONAL;
   if (!strncmp(lang, "ko_KR", 5)) return KOREAN;
   return DIRECT;
}
