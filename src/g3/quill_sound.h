#pragma once

// (Fix 1714, ours: the player's wish) the sound of a quill writing on paper, for a quest done - as the entry of the log of Gothic 2
// had. Gothic 3 has no such sound among its files and the one of Gothic 2 is not ours to give away: this one is computed here -
// noise through a narrow band that rises and falls with the speed of the pen, a dozen strokes and a last long one. All numbers
// of it are ours, made by ear and by the look of the wave. The same bytes every time (its own random numbers).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace g3 {

// a whole .wav file: mono, 16 bit, 44100 Hz
inline std::vector<uint8_t> quillWav() {
  constexpr int   rate = 44100;
  constexpr float pi   = 3.14159265f;
  uint32_t seed = 0x51ca7c3u;
  auto rnd = [&]() { seed = seed*1664525u+1013904223u; return float(seed>>8)/float(1u<<24); };      // 0 .. 1

  struct Stroke { float from, len, loud, tone; };
  std::vector<Stroke> strokes;
  float t = 0.03f;
  for(int i=0; i<13; ++i) {
    const float len = 0.045f+0.075f*rnd();
    strokes.push_back({t,len,0.55f+0.45f*rnd(),2300.f+1500.f*rnd()});
    t += len+0.012f+0.03f*rnd()+(i%5==4 ? 0.10f : 0.f);      // the pen goes up between the words
    }
  strokes.push_back({t+0.05f,0.30f,0.85f,2700.f});           // the line under it
  const float total = strokes.back().from+strokes.back().len+0.12f;

  std::vector<float> wave(size_t(total*float(rate)),0.f);
  for(const auto& s:strokes) {
    float low = 0, band = 0, grain = 1, grainTo = 1;
    int   next = 0;
    const int n = int(s.len*float(rate)), at = int(s.from*float(rate));
    for(int i=0; i<n && size_t(at+i)<wave.size(); ++i) {
      const float k = float(i)/float(n);
      const float speed = std::sin(pi*std::pow(k,0.8f));     // slow, fast, slow: the hand
      if(i>=next) { grainTo = 0.25f+0.75f*rnd(); next = i+int(float(rate)*(0.0008f+0.0025f*rnd())); }   // the grain of the paper
      grain += (grainTo-grain)*0.05f;
      // a band filter (two states), its middle with the speed
      const float f = 2.f*std::sin(pi*(s.tone*(0.65f+0.6f*speed))/float(rate)), q = 0.55f;
      const float in = rnd()*2.f-1.f;
      low  += f*band;
      band += f*(in-low-q*band);
      float v = band*grain*std::pow(std::max(speed,0.f),0.7f)*s.loud;
      if(i<int(0.004f*float(rate))) v += (rnd()*2.f-1.f)*0.35f*(1.f-float(i)/(0.004f*float(rate)));     // the tip put down
      wave[size_t(at+i)] += v;
      }
    }
  float peak = 0.001f;
  for(float v:wave) peak = std::max(peak,std::fabs(v));

  std::vector<uint8_t> out;
  out.reserve(44+wave.size()*2);
  auto text = [&](const char* s) { for(; *s; ++s) out.push_back(uint8_t(*s)); };
  auto u16  = [&](uint32_t v) { out.push_back(uint8_t(v)); out.push_back(uint8_t(v>>8)); };
  auto u32  = [&](uint32_t v) { u16(v&0xffff); u16(v>>16); };
  const uint32_t bytes = uint32_t(wave.size()*2);
  text("RIFF"); u32(36+bytes); text("WAVE");
  text("fmt "); u32(16); u16(1); u16(1); u32(rate); u32(rate*2); u16(2); u16(16);
  text("data"); u32(bytes);
  for(float v:wave) u16(uint32_t(uint16_t(int16_t(std::lround(v/peak*0.8f*32767.f)))));
  return out;
  }

}
