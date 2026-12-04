#include "translations.h"
#include "translations-data.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <lzma.h>

static std::string catalog;
static const char *messages[std::size(translationKeys)]={};

// Select a catalog before the GUI starts any discovery or installation workers.
bool useInstallerLocale(std::string locale)
{
   for (char &c:locale)
   {
      if (c>='A' && c<='Z') c+='a'-'A';
      if (c=='_') c='-';
   }
   locale=locale.substr(0,locale.find_first_of(".@"));
   auto separator=locale.find('-');
   auto tag=locale.substr(0,separator);
   if (tag=="no" || tag=="nn") tag="nb";
   if (tag=="pt" && (locale=="pt-br" || locale.rfind("pt-br-",0)==0)) tag="pt-br";
   if (tag=="zh")
   {
      auto region=separator==std::string::npos?"":locale.substr(separator+1);
      region=region.substr(0,region.find('-'));
      bool traditional=region=="hant" || region=="tw" || region=="hk" || region=="mo";
      tag=traditional?"zh-hant":"zh-hans";
   }
   if (tag=="en" || tag=="c" || tag=="posix")
   {
      catalog.clear();
      return true;
   }
   for (const auto &language:translationLanguages)
   {
      if (tag!=language.tag) continue;
      std::string expanded(translationBytes,'\0');
      uint64_t memory=32*1024*1024; size_t in=0,out=0;
      auto decoded=lzma_stream_buffer_decode(&memory,0,nullptr,translationData,&in,sizeof(translationData),
         reinterpret_cast<unsigned char *>(expanded.data()),&out,expanded.size());
      if (decoded!=LZMA_OK || out!=expanded.size()) return false;
      catalog=expanded.substr(language.start,language.length);
      const char *value=catalog.c_str();
      for (auto &message:messages) { message=value; value+=strlen(value)+1; }
      return true;
   }
   return false;
}

// The build checks that every English message has a unique lookup key.
const char *tr(const char *text)
{
   if (catalog.empty()) return text;
   uint32_t key=2166136261U;
   for (auto c=reinterpret_cast<const unsigned char *>(text); *c; ++c) key=(key^*c)*16777619U;
   auto found=std::lower_bound(std::begin(translationKeys),std::end(translationKeys),key);
   if (found==std::end(translationKeys) || *found!=key) return text;
   const char *message=messages[found-translationKeys];
   return *message?message:text;
}

// Numbered slots let translators reorder complete sentences without touching paths or sizes.
std::string tr(const char *text,std::initializer_list<std::string> arguments)
{
   const char *part=tr(text);
   std::string result;
   while (*part)
   {
      if (part[0]=='{' && part[1]>='1' && size_t(part[1]-'0')<=arguments.size() && part[2]=='}')
      {
         result+=arguments.begin()[part[1]-'1']; part+=3;
      }
      else result+=*part++;
   }
   return result;
}
