#include "pak.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <stdexcept>

#include "miniz.h"

#if defined(_WIN32)
#define g3_fseek _fseeki64
#define g3_ftell _ftelli64
#else
#define g3_fseek fseeko
#define g3_ftell ftello
#endif

using namespace g3;

namespace {

struct Reader {
  const std::vector<uint8_t>& d;
  size_t                      p = 0;

  template<class T>
  T get() {
    if(p+sizeof(T)>d.size())
      throw std::runtime_error("pak: directory is truncated");
    T v;
    std::memcpy(&v,d.data()+p,sizeof(T));
    p += sizeof(T);
    return v;
    }

  std::string str() {
    uint32_t n = get<uint32_t>();
    if(n==0)
      return {};
    if(p+n+1>d.size())
      throw std::runtime_error("pak: bad string");
    std::string s(reinterpret_cast<const char*>(d.data()+p),n);
    p += n+1; // trailing NUL
    return s;
    }
  };

void readEntry(Reader& r, std::vector<PakEntry>& out, int depth) {
  if(depth>64)
    throw std::runtime_error("pak: folders nested too deep");
  r.p += 3*8;          // FILETIME created, accessed, modified
  r.get<uint64_t>();   // size, unused
  uint32_t attr = r.get<uint32_t>();
  if(attr & 0x10) {    // folder
    r.str();
    uint32_t folders = r.get<uint32_t>();
    for(uint32_t i=0; i<folders; ++i)
      readEntry(r,out,depth+1);
    uint32_t nfiles = r.get<uint32_t>();
    for(uint32_t i=0; i<nfiles; ++i)
      readEntry(r,out,depth+1);
    return;
    }
  PakEntry e;
  e.offset      = r.get<uint64_t>();
  e.sizeStored  = r.get<uint64_t>();
  e.sizeRaw     = r.get<uint64_t>();
  uint32_t enc  = r.get<uint32_t>();
  e.compression = r.get<uint32_t>();
  e.path        = r.str();
  r.str();             // path of the original build machine
  if(enc==0)
    out.push_back(std::move(e));
  }

}

std::string g3::lowerName(std::string_view path) {
  auto slash = path.find_last_of("/\\");
  if(slash!=std::string_view::npos)
    path = path.substr(slash+1);
  std::string s(path);
  for(auto& c:s)
    c = char(std::tolower(uint8_t(c)));
  return s;
  }

Pak::Pak(const std::string& f) : file(f) {
  fd = std::fopen(f.c_str(),"rb");
  if(fd==nullptr)
    throw std::runtime_error("pak: cannot open " + f);

  uint8_t hdr[48] = {};
  if(std::fread(hdr,1,sizeof(hdr),fd)!=sizeof(hdr) || std::memcmp(hdr+4,"G3V0",4)!=0) {
    std::fclose(fd);
    throw std::runtime_error("pak: not a Gothic 3 archive: " + f);
    }
  uint64_t offRoot = 0, volume = 0;
  std::memcpy(&offRoot,hdr+32,8);
  std::memcpy(&volume, hdr+40,8);

  g3_fseek(fd,0,SEEK_END);
  uint64_t fileSize = uint64_t(g3_ftell(fd));
  if(offRoot>=fileSize) {
    std::fclose(fd);
    throw std::runtime_error("pak: bad directory offset: " + f);
    }
  std::vector<uint8_t> dir(size_t(fileSize-offRoot));
  g3_fseek(fd,int64_t(offRoot),SEEK_SET);
  if(std::fread(dir.data(),1,dir.size(),fd)!=dir.size()) {
    std::fclose(fd);
    throw std::runtime_error("pak: cannot read directory: " + f);
    }
  Reader r{dir};
  readEntry(r,files,0);
  }

Pak::~Pak() {
  if(fd!=nullptr)
    std::fclose(fd);
  }

std::vector<uint8_t> Pak::read(const PakEntry& e) const {
  std::vector<uint8_t> stored(size_t(e.sizeStored));
  {
    // the seek and the read together; unpacking outside, in parallel
    std::lock_guard<std::mutex> g(lock);
    g3_fseek(fd,int64_t(e.offset),SEEK_SET);
    if(std::fread(stored.data(),1,stored.size(),fd)!=stored.size())
      throw std::runtime_error("pak: cannot read " + e.path);
  }
  if(e.compression==0)
    return stored;
  if(e.compression!=2)
    throw std::runtime_error("pak: unknown compression of " + e.path);
  std::vector<uint8_t> raw(size_t(e.sizeRaw));
  mz_ulong len = mz_ulong(raw.size());
  if(mz_uncompress(raw.data(),&len,stored.data(),mz_ulong(stored.size()))!=MZ_OK || len!=raw.size())
    throw std::runtime_error("pak: cannot unpack " + e.path);
  return raw;
  }

size_t Vfs::addArchive(const std::string& file) {
  auto pak = std::make_unique<Pak>(file);
  size_t replaced = 0;
  for(size_t i=0; i<pak->entries().size(); ++i) {
    auto [it,fresh] = index.insert_or_assign(lowerName(pak->entries()[i].path),Ref{pak.get(),i});
    (void)it;
    if(!fresh) ++replaced;
    }
  paks.push_back(std::move(pak));
  return replaced;
  }

size_t Vfs::addDataFolder(const std::string& dataDir, const std::vector<std::string>& prefixes) {
  namespace fs = std::filesystem;
  std::vector<fs::path> found;
  std::error_code ec;
  for(auto& it:fs::directory_iterator(dataDir,ec)) {
    if(!it.is_regular_file(ec))
      continue;
    std::string n   = lowerName(it.path().filename().string());
    auto        dot = n.rfind('.');
    if(dot==std::string::npos)
      continue;
    std::string base = n.substr(0,dot), ext = n.substr(dot+1);
    // .pak first, then .p00, .p01 ... so that patches override
    bool isPak = ext=="pak" || (ext.size()==3 && ext[0]=='p' && std::isdigit(uint8_t(ext[1])) && std::isdigit(uint8_t(ext[2])));
    // (Fix 1116) the archives of mods (Quest Pack, Content Pack: the same format): .mod and its patches .m00 ... - after
    // all the game's, whatever their names (a mod may bring archives of names of its own)
    const bool isMod = ext=="mod" || (ext.size()==3 && ext[0]=='m' && std::isdigit(uint8_t(ext[1])) && std::isdigit(uint8_t(ext[2])));
    if(isMod) { found.push_back(it.path()); continue; }
    if(!isPak)
      continue;
    for(auto& p:prefixes) {
      // "Speech*": every archive whose name begins so (Speech_Polish, Speech_English, ...)
      const std::string lp = lowerName(p);
      const bool any = !lp.empty() && lp.back()=='*';
      if(any ? base.rfind(lp.substr(0,lp.size()-1),0)==0 : base==lp) {
        found.push_back(it.path());
        break;
        }
      }
    }
  auto modOf = [](const fs::path& p) { const auto e = lowerName(p.extension().string()); return e.size()==4 && e[1]=='m'; };
  std::sort(found.begin(),found.end(),[&](const fs::path& a, const fs::path& b){
    auto ea = lowerName(a.extension().string()), eb = lowerName(b.extension().string());
    // the game's archives first, the mods' after them: a file of a mod replaces the game's of the same name
    if(modOf(a)!=modOf(b)) return !modOf(a);
    if((ea==".mod")!=(eb==".mod") && modOf(a) && a.stem()==b.stem())
      return ea==".mod";
    if(a.stem()!=b.stem())
      return a.stem()<b.stem();
    if((ea==".pak")!=(eb==".pak"))
      return ea==".pak";
    return ea<eb;
    });
  for(auto& f:found) {
    const size_t before = index.size();
    const size_t replaced = addArchive(f.string());
    if(modOf(f))
      modReport.push_back(f.filename().string() + ": " + std::to_string(paks.back()->entries().size()) + " files, " +
                          std::to_string(replaced) + " replacing the game's, " + std::to_string(index.size()-before) + " new");
    }
  return found.size();
  }

bool Vfs::exists(std::string_view name) const {
  return index.find(lowerName(name))!=index.end();
  }

std::vector<uint8_t> Vfs::read(std::string_view name) const {
  auto it = index.find(lowerName(name));
  if(it==index.end())
    return {};
  return it->second.pak->read(it->second.pak->entries()[it->second.id]);
  }

std::string Vfs::path(std::string_view name) const {
  auto it = index.find(lowerName(name));
  if(it==index.end())
    return {};
  std::string p = it->second.pak->entries()[it->second.id].path;
  for(auto& c:p) { c = char(std::tolower(static_cast<unsigned char>(c))); if(c=='\\') c = '/'; }
  return p;
  }

std::string Vfs::archiveName(std::string_view name) const {
  const auto it = index.find(lowerName(name));
  return it==index.end() ? std::string() : lowerName(it->second.pak->name());
  }

std::vector<std::string> Vfs::findPrefix(std::string_view prefix) const {
  const std::string c = lowerName(prefix);
  std::lock_guard<std::mutex> g(sortedLock);
  if(sortedOf!=index.size()) {
    sorted.clear();
    sorted.reserve(index.size());
    for(auto& i:index) sorted.push_back(i.first);
    std::sort(sorted.begin(),sorted.end());
    sortedOf = index.size();
    }
  std::vector<std::string> out;
  for(auto it = std::lower_bound(sorted.begin(),sorted.end(),c); it!=sorted.end() && it->starts_with(c); ++it)
    out.push_back(*it);
  return out;
  }

std::vector<std::string> Vfs::find(std::string_view contains) const {
  std::string c = lowerName(contains);
  {
    std::lock_guard<std::mutex> g(findLock);
    if(findCacheOf!=index.size()) { findCache.clear(); findCacheOf = index.size(); }
    if(auto it = findCache.find(c); it!=findCache.end())
      return it->second;
  }
  std::vector<std::string> out;
  // (Fix 1733) all the names one after the other in one piece of memory, looked through with jumps of the length of the text
  // (Horspool): before, each new text went through 146 thousand names all over the memory - ~30 ms on the phone for every sound
  // not heard yet, a picture held at nearly every step on stairs of another material
  std::lock_guard<std::mutex> g(findLock);
  if(namesOf!=index.size()) {
    std::vector<std::string_view> v;
    v.reserve(index.size());
    size_t all = 1;
    for(auto& i:index) { v.push_back(i.first); all += i.first.size()+1; }
    std::sort(v.begin(),v.end());
    names.clear(); names.reserve(all);
    names += '\n';
    for(auto& s:v) { names.append(s); names += '\n'; }
    namesOf = index.size();
    }
  if(c.empty()) { for(auto& i:index) out.push_back(i.first); std::sort(out.begin(),out.end()); return out; }
  findInNames(names,c,out);
  if(findCacheOf==index.size() && findCache.size()<20000)
    findCache.emplace(c,out);
  return out;
  }
