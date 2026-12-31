#include "guires.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <unordered_map>

using namespace g3;

namespace {

bool isSpace(char c) { return c==' ' || c=='\t' || c=='\r' || c=='\n'; }

std::string lowered(std::string s) {
  for(auto& c:s) c = char(std::tolower(uint8_t(c)));
  return s;
  }

// a whole number, decimal or 0x hex; -1: not one
long number(const std::string& s) {
  if(s.empty() || s.size()>10) return -1;
  const bool hex = s.size()>2 && s[0]=='0' && (s[1]=='x' || s[1]=='X');
  for(size_t i=hex ? 2 : 0; i<s.size(); ++i)
    if(!(hex ? std::isxdigit(uint8_t(s[i])) : std::isdigit(uint8_t(s[i])))) return -1;
  return std::strtol(s.c_str(),nullptr,hex ? 16 : 10);
  }

bool placement(const std::string& s, float out[4]) {
  const char* p = s.c_str();
  for(int k=0; k<4; ++k) {
    char* e = nullptr;
    out[k] = std::strtof(p,&e);
    if(e==p) return false;
    p = e;
    while(*p==' ') ++p;
    if(k<3) { if(*p!=',') return false; ++p; }
    }
  return true;
  }

// the outermost element with a place around an element (its dialog)
int dialogOf(const std::vector<GuiWindow>& all, int i) {
  int top = -1;
  for(int k=all[size_t(i)].parent; k>=0; k=all[size_t(k)].parent)
    if(all[size_t(k)].placed) top = k;
  return top;
  }

}

const std::string* GuiWindow::attr(const std::string& name) const {
  for(auto& [k,v]:attrs) if(k==name) return &v;
  return nullptr;
  }

std::vector<GuiWindow> g3::loadGuiWindows(const std::vector<uint8_t>& data) {
  std::vector<GuiWindow> out;
  std::vector<int> open;
  const char* s = reinterpret_cast<const char*>(data.data());
  const size_t n = data.size();
  size_t i = 0;
  while(i<n) {
    if(s[i]!='<') { ++i; continue; }
    ++i;
    if(i>=n) break;
    if(s[i]=='!' && i+2<n && s[i+1]=='-' && s[i+2]=='-') {       // a comment
      i += 3;
      while(i+2<n && !(s[i]=='-' && s[i+1]=='-' && s[i+2]=='>')) ++i;
      i += 3;
      continue;
      }
    if(s[i]=='?' || s[i]=='!') { while(i<n && s[i]!='>') ++i; continue; }
    if(s[i]=='/') {
      while(i<n && s[i]!='>') ++i;
      if(!open.empty()) open.pop_back();
      continue;
      }
    GuiWindow w;
    while(i<n && !isSpace(s[i]) && s[i]!='>' && s[i]!='/') w.tag += s[i++];
    w.parent = open.empty() ? -1 : open.back();
    bool closed = false;
    while(i<n && s[i]!='>') {
      if(isSpace(s[i])) { ++i; continue; }
      if(s[i]=='/') { closed = true; ++i; continue; }
      std::string key, val;
      while(i<n && !isSpace(s[i]) && s[i]!='=' && s[i]!='>' && s[i]!='/') key += s[i++];
      while(i<n && isSpace(s[i])) ++i;
      if(i<n && s[i]=='=') {
        ++i;
        while(i<n && isSpace(s[i])) ++i;
        if(i<n && (s[i]=='"' || s[i]=='\'')) {
          const char q = s[i++];
          while(i<n && s[i]!=q) val += s[i++];
          ++i;
          }
        }
      if(key.empty()) { ++i; continue; }
      if(key=="GUI.Window.Placement") w.placed = placement(val,w.rect);
      closed = false;
      w.attrs.emplace_back(std::move(key),std::move(val));
      }
    ++i;
    out.push_back(std::move(w));
    if(!closed) open.push_back(int(out.size()-1));
    }
  return out;
  }

GuiControls g3::findGuiControls(const std::vector<GuiWindow>& all, const std::vector<int>& ids, int minFound) {
  std::unordered_map<long,size_t> want;
  for(size_t k=0; k<ids.size(); ++k) want.emplace(ids[k],k);
  std::map<std::pair<int,std::string>,GuiControls> by;
  for(size_t i=0; i<all.size(); ++i) {
    if(!all[i].placed) continue;
    for(auto& [k,v]:all[i].attrs) {
      const auto it = want.find(number(v));
      if(it==want.end()) continue;
      const int d = dialogOf(all,int(i));
      if(d<0) continue;
      auto& c = by[{d,k}];
      if(c.window.empty()) { c.dialog = d; c.idAttr = k; c.window.assign(ids.size(),-1); }
      if(c.window[it->second]<0) { c.window[it->second] = int(i); ++c.found; }
      }
    }
  GuiControls best;
  best.window.assign(ids.size(),-1);
  for(auto& [k,c]:by) if(c.found>=minFound && c.found>best.found) best = c;
  return best;
  }

GuiControls g3::findGuiControlsByWord(const std::vector<GuiWindow>& all, const std::vector<std::vector<std::string>>& words,
                                      int minFound) {
  std::map<int,GuiControls> by;
  for(size_t i=0; i<all.size(); ++i) {
    if(!all[i].placed) continue;
    const int d = dialogOf(all,int(i));
    if(d<0) continue;
    for(auto& [k,v]:all[i].attrs) {
      const std::string l = lowered(v);
      for(size_t q=0; q<words.size(); ++q) {
        const bool has = std::any_of(words[q].begin(),words[q].end(),[&](const std::string& w) { return l.find(w)!=std::string::npos; });
        if(!has) continue;
        auto& c = by[d];
        if(c.window.empty()) { c.dialog = d; c.window.assign(words.size(),-1); }
        if(c.window[q]<0) { c.window[q] = int(i); ++c.found; c.idAttr = k; }
        }
      }
    }
  GuiControls best;
  best.window.assign(words.size(),-1);
  for(auto& [k,c]:by) if(c.found>=minFound && c.found>best.found) best = c;
  return best;
  }
