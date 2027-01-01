#pragma once

#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace g3 {

// One file inside a Gothic 3 archive (.pak / .p00 ...), format G3V0. See docs/formats.md.
struct PakEntry {
  uint64_t    offset      = 0;
  uint64_t    sizeStored  = 0;
  uint64_t    sizeRaw     = 0;
  uint32_t    compression = 0;  // 0 = none, 2 = zlib
  std::string path;             // relative path inside the archive
  };

class Pak {
  public:
    explicit Pak(const std::string& file);
    ~Pak();

    Pak(const Pak&) = delete;
    Pak& operator=(const Pak&) = delete;

    const std::vector<PakEntry>& entries() const { return files; }
    std::vector<uint8_t>         read(const PakEntry& e) const;
    const std::string&           name() const { return file; }

  private:
    std::string           file;
    FILE*                 fd = nullptr;
    mutable std::mutex    lock;      // one file read from several threads (the start reads in parallel)
    std::vector<PakEntry> files;
  };

// All archives of the game, looked up by file name (case insensitive, without folders).
// Archives added later override earlier ones (patches .p00, .p01 ...).
class Vfs {
  public:
    // Adds every archive of the Data folder whose name starts with one of the prefixes
    // (e.g. "_compiledMesh" adds _compiledMesh.pak, _compiledMesh.p00 ...).
    size_t addDataFolder(const std::string& dataDir, const std::vector<std::string>& prefixes);
    // returns how many files it replaced (an archive added later wins)
    size_t addArchive(const std::string& file);
    // (Fix 1116) the mod archives read (.mod, .m00 ...): "name: N files, M replacing the game's"
    std::vector<std::string> modReport;

    bool                 exists(std::string_view name) const;
    std::vector<uint8_t> read(std::string_view name) const;
    // file names (lower case) that contain the given text
    std::vector<std::string> find(std::string_view contains) const;
    // file names (lower case) that begin with the given text: a jump into the sorted names, not a pass over all of
    // them as find (the motions of a kind are looked up by tens of beginnings of names; each find went through every
    // file of the game: 0.6..0.8 s to build the first boar, wolf, deer... - the hitches of the profile log)
    std::vector<std::string> findPrefix(std::string_view prefix) const;
    // the path of a file inside its archive (lower case, with its folders), empty when there is none
    std::string path(std::string_view name) const;
    // Archive containing the selected (possibly patched) entry, or empty when missing.
    std::string archiveName(std::string_view name) const;

    size_t archives() const { return paks.size(); }
    size_t files()    const { return index.size(); }

  private:
    struct Ref { const Pak* pak; size_t id; };
    std::vector<std::unique_ptr<Pak>>     paks;
    std::unordered_map<std::string, Ref>  index;
    mutable std::mutex                    sortedLock;
    mutable std::vector<std::string>      sorted;       // the names of index, sorted (made on the first findPrefix)
    mutable size_t                        sortedOf = size_t(-1);   // the size of index it was made for
    // (Fix 1249) the answers of find, kept: a look through all ~140 thousand names a call (an effect sound of the
    // game - playEffectSound - looked its file up this way at every sound: a hitch of several ms in the frame)
    mutable std::mutex                    findLock;
    mutable std::unordered_map<std::string,std::vector<std::string>> findCache;
    mutable size_t                        findCacheOf = size_t(-1);   // the size of index it was made for
    mutable std::string                   names;                       // (Fix 1733) all names, sorted, '\n' before and after each
    mutable size_t                        namesOf = size_t(-1);
  };

// (Fix 1733) the names in which the text c is, from names: '\n' name '\n' name '\n' ... (Horspool: jumps of the length of the text)
inline void findInNames(const std::string& names, const std::string& c, std::vector<std::string>& out) {
  const size_t m = c.size();
  if(m==0) return;
  size_t jump[256];
  for(auto& j:jump) j = m;
  for(size_t i=0; i+1<m; ++i) jump[uint8_t(c[i])] = m-1-i;
  for(size_t at=0; at+m<=names.size();) {
    const char e = names[at+m-1];
    if(e==c.back() && names.compare(at,m,c)==0) {
      const size_t b = names.rfind('\n',at)+1, f = names.find('\n',at);
      out.push_back(names.substr(b,f-b));
      at = f;                                   // the next name
      continue;
      }
    at += jump[uint8_t(e)];
    }
  }

std::string lowerName(std::string_view path); // file name without folders, lower case

}
