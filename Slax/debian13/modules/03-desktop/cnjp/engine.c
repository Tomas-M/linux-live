#include "engine.h"
#include <stdlib.h>
#include <string.h>

typedef struct
{
   char key[37];
   guint8 tones[37];
   const char *simplified, *traditional;
   guint order;
} ChineseEntry;

typedef struct
{
   char key[INPUT_LIMIT+1];
   guint8 marks[INPUT_LIMIT], ends[INPUT_LIMIT];
   guint16 bytes[INPUT_LIMIT];
   guint length;
} ChineseInput;

static GArray *pinyin, *zhuyin;
static char **japanese;
static guint japanese_count;
static const char bopo_keys[]="1qaz2wsxedcrfv5tgbyhnujm8ik,9ol.0p;/-";
static const char *const bopo_tones[]={"", "", "ˊ", "ˇ", "ˋ", "˙"};

// Keep the first field sortable and retain the original reading's syllable boundaries.
static gboolean chinese_entry(ChineseEntry *entry, const char *spelling)
{
   guint count=0;
   for (const char *p=spelling; *p; p++)
   {
      if (*p>='1' && *p<='5')
      {
         if (!count || entry->tones[count-1]) return FALSE;
         entry->tones[count-1]=*p-'0';
      }
      else
      {
         if (count+1>=sizeof(entry->key)) return FALSE;
         entry->key[count++]=*p;
      }
   }
   return count && entry->tones[count-1];
}

// Preserve the dictionary's frequency order for homophones.
static gint chinese_order(gconstpointer a, gconstpointer b)
{
   const ChineseEntry *left=a, *right=b;
   int order=strcmp(left->key, right->key);
   if (order) return order;
   return (left->order>right->order)-(left->order<right->order);
}

// Expand each distinct syllable's Zhuyin spelling while building the second index.
static gboolean zhuyin_entry(ChineseEntry *phonetic, const ChineseEntry *entry, GHashTable *syllables)
{
   char syllable[7];
   guint start=0, end=0;
   *phonetic=(ChineseEntry){.simplified=entry->simplified, .traditional=entry->traditional, .order=entry->order};
   for (guint i=0; entry->key[i]; i++)
   {
      if (!entry->tones[i]) continue;
      guint length=i-start+1;
      if (length>=sizeof(syllable)) return FALSE;
      memcpy(syllable, entry->key+start, length);
      syllable[length]='\0';
      const char *spelling=g_hash_table_lookup(syllables, syllable);
      if (!spelling) return FALSE;
      length=strlen(spelling);
      if (!length || end+length>=sizeof(phonetic->key)) return FALSE;
      memcpy(phonetic->key+end, spelling, length);
      end+=length;
      phonetic->tones[end-1]=entry->tones[i];
      start=i+1;
   }
   return end>0;
}

// Read the packed tables once per session and build both indexes over the shared Chinese text.
gboolean dictionary_load(const char *dir)
{
   char *path=g_build_filename(dir, "zhuyin.tsv", NULL), *data=NULL;
   gboolean ok=g_file_get_contents(path, &data, NULL, NULL);
   g_free(path);
   if (!ok) return FALSE;
   char *syllable_data=data;
   GHashTable *syllables=g_hash_table_new(g_str_hash, g_str_equal);
   for (char *line=strtok(syllable_data, "\n"); line; line=strtok(NULL, "\n"))
   {
      char *tab=strchr(line, '\t');
      if (!tab) return FALSE;
      *tab='\0';
      g_hash_table_insert(syllables, line, tab+1);
   }
   path=g_build_filename(dir, "chinese.tsv", NULL);
   ok=g_file_get_contents(path, &data, NULL, NULL);
   g_free(path);
   if (!ok) return FALSE;
   pinyin=g_array_new(FALSE, FALSE, sizeof(ChineseEntry));
   zhuyin=g_array_new(FALSE, FALSE, sizeof(ChineseEntry));
   char *line=strtok(data, "\n");
   for (guint row=0; line; line=strtok(NULL, "\n"), row++)
   {
      char *simplified=strchr(line, '\t');
      if (!simplified) return FALSE;
      *simplified++='\0';
      char *traditional=strchr(simplified, '\t');
      if (traditional) *traditional++='\0';
      else traditional=simplified;
      ChineseEntry entry={.simplified=simplified, .traditional=traditional, .order=row}, phonetic;
      if (!chinese_entry(&entry, line)) return FALSE;
      g_array_append_val(pinyin, entry);
      if (zhuyin_entry(&phonetic, &entry, syllables)) g_array_append_val(zhuyin, phonetic);
   }
   g_hash_table_unref(syllables);
   g_free(syllable_data);
   g_array_sort(pinyin, chinese_order);
   g_array_sort(zhuyin, chinese_order);

   path=g_build_filename(dir, "japanese.tsv", NULL);
   ok=g_file_get_contents(path, &data, NULL, NULL);
   g_free(path);
   if (!ok) return FALSE;
   japanese=g_strsplit(data, "\n", -1);
   g_free(data);
   japanese_count=g_strv_length(japanese);
   if (japanese_count && !*japanese[japanese_count-1]) japanese_count--;
   return pinyin->len && zhuyin->len && japanese_count;
}

// Apply only the sign-in locale's language and region.
enum Mode locale_mode(const char *lang)
{
   if (!lang) return DIRECT;
   size_t length=strcspn(lang, ".@");
   if (length!=5) return DIRECT;
   if (!strncmp(lang, "ja_JP", length)) return JAPANESE;
   if (!strncmp(lang, "zh_CN", length)) return PINYIN_SIMPLIFIED;
   if (!strncmp(lang, "zh_TW", length)) return PINYIN_TRADITIONAL;
   return DIRECT;
}

// Each XIM context owns its composition and candidates.
Composition *composition_new(void)
{
   Composition *text=g_new0(Composition, 1);
   text->input=g_string_new(NULL);
   text->preview=g_string_new(NULL);
   text->kana=g_string_new(NULL);
   return text;
}

// Release the context without retaining typed text.
void composition_free(gpointer data)
{
   Composition *text=data;
   g_string_free(text->input, TRUE);
   g_string_free(text->preview, TRUE);
   g_string_free(text->kana, TRUE);
   g_free(text);
}

// Convert a vowel or combining mark into the compact Pinyin spelling.
static char pinyin_letter(gunichar value, guint8 *tone, gboolean *umlaut)
{
   gunichar parts[4];
   gsize count=g_unichar_fully_decompose(g_unichar_tolower(value), FALSE, parts, G_N_ELEMENTS(parts));
   char letter=0;
   *tone=0;
   *umlaut=FALSE;
   for (guint i=0; i<MIN(count, G_N_ELEMENTS(parts)); i++)
   {
      gunichar part=parts[i];
      if (part>='a' && part<='z') letter=part;
      else if (part==0x304) *tone=1;
      else if (part==0x301) *tone=2;
      else if (part==0x30c) *tone=3;
      else if (part==0x300) *tone=4;
      else if (part==0x308) *umlaut=TRUE;
      else if (part==0x302 && letter=='e') letter='E';
      else return 0;
   }
   if (letter=='u' && *umlaut) return 'v';
   return letter;
}

// Decide which printable keys are input for the selected method.
gboolean composition_accepts(const Composition *text, enum Mode mode, gunichar key)
{
   if (!key || g_utf8_strlen(text->input->str, -1)>=INPUT_LIMIT) return FALSE;
   if (mode==JAPANESE) return (key<128 && g_ascii_isalpha(key)) || key=='-' || (key=='\'' && text->input->len);
   if (mode==ZHUYIN)
   {
      if (key<128 && strchr(bopo_keys, key)) return TRUE;
      return text->input->len && key<128 && strchr("6347'", key);
   }
   guint8 tone;
   gboolean umlaut;
   if (pinyin_letter(key, &tone, &umlaut)) return TRUE;
   if (!text->input->len) return FALSE;
   char last=text->input->str[text->input->len-1];
   if (key==':' && (last=='u' || last=='U')) return TRUE;
   if (key=='\'') return last!='\'';
   if (key>='1' && key<='5') return !strchr("12345'", last);
   return (tone || umlaut) && !strchr("12345'", last);
}

// Retain the source byte boundaries so a committed syllable leaves the remaining input editable.
static ChineseInput normalize_chinese(Composition *text, gboolean bopo)
{
   ChineseInput input={0};
   for (const char *p=text->input->str; *p && input.length<INPUT_LIMIT; p=g_utf8_next_char(p))
   {
      gunichar key=g_utf8_get_char(p);
      guint8 tone=0, end=0;
      gboolean umlaut=FALSE;
      const char *position=bopo && key<128 ? strchr(bopo_keys, key) : NULL;
      char letter=0;
      if (position)
      {
         letter='A'+(position-bopo_keys);
         g_string_append_unichar(text->preview, 0x3105+(position-bopo_keys));
      }
      else if (key=='\'') end=6;
      else if (bopo && key<128)
      {
         const char *tones=" 6347";
         const char *position=strchr(tones, key);
         if (position) end=1+(position-tones);
         if (end) g_string_append(text->preview, bopo_tones[end]);
      }
      else if (key>='1' && key<='5') end=key-'0';
      else if (key==':') umlaut=TRUE;
      else if (!bopo) letter=pinyin_letter(key, &tone, &umlaut);

      if (letter) input.key[input.length++]=letter;
      if (input.length)
      {
         guint index=input.length-1;
         if (umlaut && input.key[index]=='u') input.key[index]='v';
         if (tone) input.marks[index]=tone;
         if (end && (!input.ends[index] || end<=5)) input.ends[index]=end;
         input.bytes[index]=g_utf8_next_char(p)-text->input->str;
      }
      if (bopo && key=='\'') g_string_append_c(text->preview, '\'');
   }
   if (!bopo) g_string_assign(text->preview, text->input->str);
   return input;
}

// Search in spelling order, then check explicit boundaries and tones against the recorded syllables.
static guint lower_bound(GArray *table, const char *key)
{
   guint low=0, high=table->len;
   while (low<high)
   {
      guint mid=low+(high-low)/2;
      if (strcmp(g_array_index(table, ChineseEntry, mid).key, key)<0) low=mid+1;
      else high=mid;
   }
   return low;
}

// Tone marks can occur inside a syllable, while tone digits also end it.
static gboolean tones_match(const ChineseEntry *entry, const ChineseInput *input, guint length)
{
   guint mark=0;
   for (guint i=0; entry->key[i]; i++)
   {
      if (i<length && input->marks[i]) mark=input->marks[i];
      guint tone=entry->tones[i];
      guint end=i<length ? input->ends[i] : 0;
      if (end && (!tone || (end<=5 && end!=tone))) return FALSE;
      if (tone && mark && tone!=mark) return FALSE;
      if (tone) mark=0;
   }
   return TRUE;
}

// Collect a bounded list in frequency order and collapse candidates with identical output.
static void lookup_chinese(Composition *text, const ChineseInput *input,
                           enum Mode mode, guint length, gboolean prefix)
{
   char key[INPUT_LIMIT+1];
   memcpy(key, input->key, length);
   key[length]='\0';
   GArray *table=mode==ZHUYIN ? zhuyin : pinyin;
   for (guint i=lower_bound(table, key); i<table->len && text->count<CANDIDATE_LIMIT; i++)
   {
      const ChineseEntry *entry=&g_array_index(table, ChineseEntry, i);
      if (strncmp(entry->key, key, length)) break;
      if (!prefix && entry->key[length]) continue;
      const char *value=mode==PINYIN_SIMPLIFIED ? entry->simplified : entry->traditional;
      if (!*value || !tones_match(entry, input, length)) continue;
      guint j=0;
      while (j<text->count && strcmp(text->choices[j].text, value)) j++;
      if (j==text->count) text->choices[text->count++]=(Candidate){value, input->bytes[length-1]};
   }
}

typedef struct { const char *roman, *kana; } Romaji;
static const Romaji romaji[]={
   {"a","あ"},{"i","い"},{"u","う"},{"e","え"},{"o","お"},
   {"ka","か"},{"ki","き"},{"ku","く"},{"ke","け"},{"ko","こ"},
   {"sa","さ"},{"shi","し"},{"si","し"},{"su","す"},{"se","せ"},{"so","そ"},
   {"ta","た"},{"chi","ち"},{"ti","ち"},{"tsu","つ"},{"tu","つ"},{"te","て"},{"to","と"},
   {"na","な"},{"ni","に"},{"nu","ぬ"},{"ne","ね"},{"no","の"},
   {"ha","は"},{"hi","ひ"},{"fu","ふ"},{"hu","ふ"},{"he","へ"},{"ho","ほ"},
   {"ma","ま"},{"mi","み"},{"mu","む"},{"me","め"},{"mo","も"},
   {"ya","や"},{"yu","ゆ"},{"yo","よ"},{"ra","ら"},{"ri","り"},{"ru","る"},{"re","れ"},{"ro","ろ"},
   {"wa","わ"},{"wi","うぃ"},{"we","うぇ"},{"wo","を"},
   {"ga","が"},{"gi","ぎ"},{"gu","ぐ"},{"ge","げ"},{"go","ご"},
   {"za","ざ"},{"ji","じ"},{"zi","じ"},{"zu","ず"},{"ze","ぜ"},{"zo","ぞ"},
   {"da","だ"},{"di","ぢ"},{"du","づ"},{"de","で"},{"do","ど"},
   {"ba","ば"},{"bi","び"},{"bu","ぶ"},{"be","べ"},{"bo","ぼ"},
   {"pa","ぱ"},{"pi","ぴ"},{"pu","ぷ"},{"pe","ぺ"},{"po","ぽ"},
   {"kya","きゃ"},{"kyu","きゅ"},{"kyo","きょ"},{"gya","ぎゃ"},{"gyu","ぎゅ"},{"gyo","ぎょ"},
   {"sha","しゃ"},{"shu","しゅ"},{"sho","しょ"},{"sya","しゃ"},{"syu","しゅ"},{"syo","しょ"},
   {"cha","ちゃ"},{"chu","ちゅ"},{"cho","ちょ"},{"tya","ちゃ"},{"tyu","ちゅ"},{"tyo","ちょ"},
   {"cya","ちゃ"},{"cyu","ちゅ"},{"cyo","ちょ"},
   {"ja","じゃ"},{"ju","じゅ"},{"jo","じょ"},{"jya","じゃ"},{"jyu","じゅ"},{"jyo","じょ"},
   {"zya","じゃ"},{"zyu","じゅ"},{"zyo","じょ"},{"dya","ぢゃ"},{"dyu","ぢゅ"},{"dyo","ぢょ"},
   {"nya","にゃ"},{"nyu","にゅ"},{"nyo","にょ"},{"hya","ひゃ"},{"hyu","ひゅ"},{"hyo","ひょ"},
   {"bya","びゃ"},{"byu","びゅ"},{"byo","びょ"},{"pya","ぴゃ"},{"pyu","ぴゅ"},{"pyo","ぴょ"},
   {"mya","みゃ"},{"myu","みゅ"},{"myo","みょ"},{"rya","りゃ"},{"ryu","りゅ"},{"ryo","りょ"},
   {"fa","ふぁ"},{"fi","ふぃ"},{"fe","ふぇ"},{"fo","ふぉ"},{"fyu","ふゅ"},
   {"va","ゔぁ"},{"vi","ゔぃ"},{"vu","ゔ"},{"ve","ゔぇ"},{"vo","ゔぉ"},
   {"she","しぇ"},{"che","ちぇ"},{"je","じぇ"},{"thi","てぃ"},{"dhi","でぃ"},
   {"tsa","つぁ"},{"tsi","つぃ"},{"tse","つぇ"},{"tso","つぉ"},
   {"xa","ぁ"},{"xi","ぃ"},{"xu","ぅ"},{"xe","ぇ"},{"xo","ぉ"},{"xtu","っ"},{"xtsu","っ"},
   {"xya","ゃ"},{"xyu","ゅ"},{"xyo","ょ"},{"xwa","ゎ"},
   {"la","ぁ"},{"li","ぃ"},{"lu","ぅ"},{"le","ぇ"},{"lo","ぉ"},{"ltu","っ"},{"ltsu","っ"},
   {"lya","ゃ"},{"lyu","ゅ"},{"lyo","ょ"},{"lwa","ゎ"},{"-","ー"},
};

// Render romaji incrementally, delaying a trailing n until its role is known.
static void render_kana(GString *output, const char *raw, gboolean final)
{
   g_string_truncate(output, 0);
   char *roman=g_ascii_strdown(raw, -1);
   for (const char *p=roman; *p;)
   {
      if (*p=='n' && ((!p[1] && final) || (p[1] && !strchr("aiueoy", p[1]))))
      {
         g_string_append(output, "ん");
         gboolean pair=p[1]=='\'' || (p[1]=='n' && (!p[2] || !strchr("aiueoy", p[2])));
         p+=pair ? 2 : 1;
         continue;
      }
      if (p[1] && ((*p==p[1] && strchr("bcdfghjklmpqrstvwxyz", *p)) || g_str_has_prefix(p, "tch")))
      {
         g_string_append(output, "っ");
         p++;
         continue;
      }
      const Romaji *match=NULL;
      for (guint i=0; i<G_N_ELEMENTS(romaji); i++)
         if (g_str_has_prefix(p, romaji[i].roman)) { match=&romaji[i]; break; }
      if (match)
      {
         g_string_append(output, match->kana);
         p+=strlen(match->roman);
      }
      else g_string_append_c(output, *p++);
   }
   g_free(roman);
}

// Look up exact kana and always provide kana alternatives alongside conversions.
static void lookup_japanese(Composition *text)
{
   const char *key=text->preview->str;
   guint low=0, high=japanese_count;
   size_t length=strlen(key);
   while (low<high)
   {
      guint mid=low+(high-low)/2;
      int order=strncmp(japanese[mid], key, length);
      if (!order && japanese[mid][length]!='\t') order=1;
      if (order<0) low=mid+1;
      else high=mid;
   }
   GPtrArray *values=g_ptr_array_new_with_free_func(g_free);
   if (low<japanese_count && !strncmp(japanese[low], key, length) && japanese[low][length]=='\t')
   {
      char **words=g_strsplit(japanese[low]+length+1, "\t", -1);
      for (guint i=0; words[i] && i<CANDIDATE_LIMIT-2; i++) g_ptr_array_add(values, g_strdup(words[i]));
      g_strfreev(words);
   }
   g_string_truncate(text->kana, 0);
   for (const char *p=key; *p; p=g_utf8_next_char(p))
   {
      gunichar syllable=g_utf8_get_char(p);
      g_string_append_unichar(text->kana, syllable>=0x3041 && syllable<=0x3096 ? syllable+0x60 : syllable);
   }
   guint kanji=values->len;
   g_ptr_array_insert(values, MIN(kanji, PAGE_SIZE-2), g_strdup(key));
   if (strcmp(text->kana->str, key))
      g_ptr_array_insert(values, MIN(kanji, PAGE_SIZE-2)+1, g_strdup(text->kana->str));
   // Keep the text contiguous so the context can release it in one operation.
   g_string_truncate(text->kana, 0);
   guint offsets[CANDIDATE_LIMIT];
   for (guint i=0; i<values->len; i++)
   {
      offsets[i]=text->kana->len;
      const char *word=values->pdata[i];
      g_string_append_len(text->kana, word, strlen(word)+1);
   }
   text->count=values->len;
   for (guint i=0; i<text->count; i++)
      text->choices[i]=(Candidate){text->kana->str+offsets[i], text->input->len};
   g_ptr_array_free(values, TRUE);
}

// Recompute candidates after an edit, with progressively shorter Chinese matches as a fallback.
void composition_update(Composition *text, enum Mode mode)
{
   text->count=0;
   text->selected=0;
   g_string_truncate(text->preview, 0);
   if (!text->input->len) return;
   if (mode==JAPANESE)
   {
      render_kana(text->preview, text->input->str, text->picking);
      if (text->picking) lookup_japanese(text);
      return;
   }
   ChineseInput query=normalize_chinese(text, mode==ZHUYIN);
   if (!query.length) return;
   lookup_chinese(text, &query, mode, query.length, FALSE);
   if (!text->count) lookup_chinese(text, &query, mode, query.length, TRUE);
   for (guint n=query.length-1; n && !text->count; n--)
      lookup_chinese(text, &query, mode, n, FALSE);
}
