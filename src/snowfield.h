#pragma once
// (Fix 1815, ours, the user's wish) The snow some centimetres thick round the hero. The game has none: its snow is only the
// picture of the ground. The ground stays where it is (the collision, the files); over it lies a surface of its own in
// square tiles - higher than the ground where the picture is snow, trodden down where somebody went, and ending under the
// ground where the snow ends. This file: only the shape of a tile (no graphics card, no world), used by
// src/snow_ground.cpp and by tests/material_check.cpp. All the numbers here are ours.
#include "g3/mesh.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace snow {

constexpr float kDepth    = 16.f;     // cm of fresh snow, +-20 % in wide drifts
constexpr int   kCells    = 32;       // cells of a tile along a side
constexpr float kFine     = 5.f;      // cm, a cell near the hero (the feet are seen in it)
constexpr float kCoarse   = 20.f;     // farther away
constexpr int   kBorder   = 9;        // columns read round a fine tile: the snow gets lower over 30 cm towards an end of it
constexpr int   kBorderC  = 4;
constexpr int   kRound    = 2;        // (Fix 1831) columns over which a drift is rounded (farther away 1)

// what stands in one column of the ground (World::snowColumn)
struct Column {
  float y = 0;                        // the ground of snow there (without one: the highest solid thing)
  float n[3] = {0,1,0};               // its smooth normal
  float uv[2] = {0,0};                // of the mesh of the ground
  float ao = 1;
  float weight = 0;                   // how much of the picture is snow, 0..1
  bool  has = false;                  // something solid there
  bool  open = false;                 // the sky over it (or a thing standing in the snow): snow may lie here
  };

// a place trodden or pressed down: an ellipse along dir
struct Press {
  float x = 0, z = 0;
  float dx = 0, dz = 1;
  float along = 15, across = 7;       // half axes, cm
  float soft = 5;                     // the width of its wall
  float deep = 1;                     // 1: down to what is left under a foot
  float age = 0;
  };

// how high the snow lies in an open column, before the presses
float fresh(float x, float z, const Column& c);
// how far down it is pressed there, 0..1; lip: a little thrown up round the edge
float pressed(const Press& p, float x, float z, float& lip);

struct TileShape {
  int   ix = 0, iz = 0;               // its place in tiles
  float cell = kFine;
  int   border = kBorder;
  std::vector<Column> cols;           // (kCells+1+2*border)^2, z by z
  int   side() const { return kCells+1+2*border; }
  float x0() const { return float(ix)*cell*float(kCells); }
  float z0() const { return float(iz)*cell*float(kCells); }
  };

// (Fix 1823) A narrow gap between two pieces of the ground (the files have such cracks: the sky seen through them): the snow goes
// over it. A column without ground, or with the ground far below, between two columns of snow opposite each other (35 cm each
// way at most, about the same height) gets what lies between them. read: a column outside the square that was read - so two
// tiles beside each other make the same of a gap at their edge. Returns how many columns; at: one of them
int closeGaps(TileShape& t, const std::function<Column(float,float)>& read, float* at = nullptr);

// the surface: a vertex has the normal 1 + how far it is pressed down long, its height over the ground in `blend`
// (shader/mesh.vert). No triangles where no snow lies and over a step of the ground. Returns false: no snow in the tile
// (Fix 1825) A step of the ground between two pieces of snow (one of them ends 30..150 cm higher, nothing drawn between them: the
// sky seen through the crack): the snow lies against it as a drift of some 60 degrees. drift: where the largest one is, how high
struct Drift { float x = 0, y = 0, z = 0, high = 0; };
bool build(const TileShape& t, const std::vector<Press>& presses, std::vector<g3::Vertex>& v, std::vector<uint32_t>& idx, Drift* drift = nullptr);

}
