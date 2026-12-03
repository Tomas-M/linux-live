#ifndef SLAX_CNJP_MODE_H
#define SLAX_CNJP_MODE_H

#define SLAX_IME "slax-cnjp"
#define SLAX_GREETER_IME "slax-cnjp-greeter"
#define SLAX_IM_MODE "_SLAX_INPUT_METHOD"
#define SLAX_GREETER_IM_MODE "_SLAX_GREETER_INPUT_METHOD"

enum Mode { DIRECT, JAPANESE, PINYIN_SIMPLIFIED, PINYIN_TRADITIONAL, ZHUYIN, KOREAN, MODE_COUNT };
typedef struct { const char *translation_key, *label; } InputMethod;
extern const InputMethod input_methods[MODE_COUNT];
enum Mode locale_mode(const char *lang);

#endif
