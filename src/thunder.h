#pragma once
// (Fix 1844-1845, ours, the user's wish: "can a storm with thunder be added?") Gothic 3 has rain and no storm: its weather states
// (WeatherStates.g3ws) know Rainy, and neither Engine.dll nor Game.dll has lightning or thunder in the weather. The port makes some of
// the game's rains a thunderstorm. This file: when lightning strikes and how it flares, the shape of a bolt, the sound of thunder worked
// out from it - no graphics card, no sound device, no world (tests/material_check.cpp). All the numbers here are ours.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace thunder {

constexpr float kNearest = 0.35f, kFarthest = 4.5f;      // km
constexpr float kSound   = 0.34f;                        // km a second
constexpr int   kRate    = 22050;

struct Strike {
  float    age = 0;                // s since the first stroke
  float    km  = 1;
  float    dirX = 0, dirZ = 1;     // where it is, from the camera
  uint32_t seed = 1;
  bool     bolt = true;            // a bolt to the ground; else only the clouds light up
  bool     heard = false;
  };

// is the rain of this day of the game a thunderstorm (4 of 10; the same answer after loading a saved game)
bool  stormToday(int day, uint32_t land);
// how bright a strike is at its age: two or three strokes and the glow after them, 0..1
float flare(uint32_t seed, float age);
// how much of its light comes here, 0..1
float energy(float km);
inline float delay(float km) { return km/kSound; }

// a bolt: lines from the cloud (y 1) to the ground (y 0), x in the same measure; bright: 1 the channel, less its branches
struct Line { std::vector<float> x, y; float bright = 1; };
std::vector<Line> bolt(uint32_t seed);

// the thunder of a strike that far: every piece of the channel gives its crack, they come one after another as they lie farther;
// the air takes the high tones, the hills give it back. 16 bit, one channel, kRate
std::vector<int16_t> sound(uint32_t seed, float km);
std::vector<uint8_t> wav(const std::vector<int16_t>& pcm);

class Storm {
  public:
    // target 0..1: how much of a storm it is now; (lookX, lookZ): where the camera looks. Gives the strikes that began and those
    // whose thunder comes now
    void  update(float dt, float target, bool atOnce, float lookX, float lookZ, std::vector<Strike>& born, std::vector<Strike>& heard);
    float light() const;                                 // the flash of the sky now, 0..1
    float strength() const { return now; }
    const std::vector<Strike>& strikes() const { return list; }
    void  clear() { list.clear(); now = 0; next = 4.f; }
  private:
    float rnd();
    std::vector<Strike> list;
    float    now = 0, next = 4.f;
    uint32_t seed = 0x2545F491u;
  };

}
