#include "grub-assets.h"
#include <cstring>
#include <lzma.h>
#include <set>
#include <stdexcept>

// Decode only USTAR's bounded octal fields, without GNU base-256 extensions.
static uint64_t tarNumber(const unsigned char *text,size_t bytes)
{
   while (bytes && (*text==' ' || !*text)) { ++text; --bytes; }
   while (bytes && (text[bytes-1]==' ' || !text[bytes-1])) --bytes;
   uint64_t value=0;
   for (size_t i=0; i<bytes; ++i)
   {
      if (text[i]<'0' || text[i]>'7' || value>(UINT64_MAX-7)/8) throw std::runtime_error("The GRUB BIOS archive has an invalid numeric field.");
      value=value*8+text[i]-'0';
   }
   return value;
}

// Match one portable filename component instead of accepting archive paths or links.
static bool assetName(const std::string &name)
{
   if (name.empty() || name=="." || name=="..") return false;
   for (unsigned char c:name)
      if (!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-' || c=='.')) return false;
   return true;
}

// Grow the output as needed without trusting the archive to declare a safe size.
static std::vector<unsigned char> unpackGrub(const std::vector<unsigned char> &compressed)
{
   lzma_stream stream=LZMA_STREAM_INIT;
   std::unique_ptr<lzma_stream,decltype(&lzma_end)> cleanup(&stream,lzma_end);
   if (lzma_stream_decoder(&stream,128*1024*1024,0)!=LZMA_OK) throw std::runtime_error("Cannot initialize the GRUB BIOS archive decoder.");
   stream.next_in=compressed.data(); stream.avail_in=compressed.size();
   std::vector<unsigned char> archive;
   lzma_ret result;
   do
   {
      if (archive.size()==64*1024*1024) throw std::runtime_error("The GRUB BIOS support archive is too large.");
      archive.resize(archive.empty()?8*1024*1024:archive.size()*2);
      stream.next_out=archive.data()+stream.total_out; stream.avail_out=archive.size()-stream.total_out;
      result=lzma_code(&stream,LZMA_FINISH);
   } while (result==LZMA_OK && !stream.avail_out);
   if (result!=LZMA_STREAM_END || stream.avail_in) throw std::runtime_error("The GRUB BIOS support archive cannot be decompressed.");
   archive.resize(stream.total_out);
   return archive;
}

// Use the tools and modules supplied by the selected Slax source.
GrubAssets::GrubAssets(const Image &image)
{
   auto entry=std::find_if(image.entries.begin(),image.entries.end(),[](const ImageEntry &e) { return e.path==grubArchivePath && !e.directory; });
   if (entry==image.entries.end()) throw std::runtime_error("The Slax source is missing its GRUB BIOS support archive. Use a complete Slax ISO or source directory.");
   if (entry->bytes>32*1024*1024) throw std::runtime_error("The GRUB BIOS support archive is too large.");
   std::vector<unsigned char> compressed(entry->bytes);
   std::unique_ptr<FILE,int (*)(FILE *)> input(openImage(image.path),fclose);
   SourceFile source(input.get(),*entry); source.read(compressed.data(),compressed.size());
   auto archive=unpackGrub(compressed);
   std::set<std::string> names; bool ended=false;
   for (size_t at=0; at+512<=archive.size();)
   {
      auto header=archive.data()+at;
      if (std::all_of(header,header+512,[](unsigned char c) { return !c; }))
      {
         ended=archive.size()-at>=1024 && std::all_of(header,archive.data()+archive.size(),[](unsigned char c) { return !c; });
         break;
      }
      uint64_t sum=0;
      for (size_t i=0; i<512; ++i) sum+=i>=148 && i<156?' ':header[i];
      if (sum!=tarNumber(header+148,8) || memcmp(header+257,"ustar\0",6) || (header[156]!='0' && header[156])) throw std::runtime_error("The GRUB BIOS archive contains an invalid header or special file.");
      std::string name(reinterpret_cast<const char *>(header),std::find(header,header+100,0)-header);
      if (header[345]) throw std::runtime_error("The GRUB BIOS archive contains an unsupported path prefix.");
      auto slash=name.find('/');
      if (slash==std::string::npos || !assetName(name.substr(slash+1)) || !names.insert(name).second || names.size()>1024) throw std::runtime_error("The GRUB BIOS archive contains an unsafe or duplicate filename.");
      std::string group=name.substr(0,slash),file=name.substr(slash+1);
      bool common=group=="i386-pc";
      bool linuxTool=group=="linux" && (file=="grub-mkimage" || file=="grub-fstest");
      bool windowsTool=group=="windows" && (file=="grub-mkimage.exe" || file=="grub-fstest.exe");
      if (!common && !linuxTool && !windowsTool) throw std::runtime_error("The GRUB BIOS archive contains an unknown asset.");
      uint64_t bytes=tarNumber(header+124,12); at+=512;
      if (!bytes || bytes>archive.size()-at || bytes>16*1024*1024) throw std::runtime_error("The GRUB BIOS archive contains an invalid file size.");
#ifdef _WIN32
      bool native=windowsTool;
#else
      bool native=linuxTool;
#endif
      if (common || native) files.push_back({common?name:file,std::string(reinterpret_cast<const char *>(archive.data()+at),bytes),native?0700U:0600U});
      size_t padded=(bytes+511)/512*512;
      if (padded>archive.size()-at) throw std::runtime_error("The GRUB BIOS archive is truncated.");
      at+=padded;
   }
   if (!ended) throw std::runtime_error("The GRUB BIOS archive has no valid end marker.");
   for (const char *required:{"i386-pc/boot.img","i386-pc/kernel.img","i386-pc/moddep.lst"})
      if (std::none_of(files.begin(),files.end(),[&](const GrubAsset &file) { return file.name==required; })) throw std::runtime_error("The GRUB BIOS archive is incomplete.");
   tool("grub-mkimage"); tool("grub-fstest");
}

// Look up a native executable by its platform-independent name.
const GrubAsset &GrubAssets::tool(const std::string &name) const
{
   std::string native=name;
#ifdef _WIN32
   native+=".exe";
#endif
   auto found=std::find_if(files.begin(),files.end(),[&](const GrubAsset &file) { return file.name==native; });
   if (found==files.end()) throw std::runtime_error("The Slax source has no matching native GRUB BIOS tool.");
   return *found;
}
