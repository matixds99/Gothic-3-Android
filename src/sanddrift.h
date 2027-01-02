#pragma once
// (Fix 1840, ours, the user's wish) The sand drifted against the walls, ruins and rocks of the desert. The game has none: its sand
// meets a wall in a straight line. The ground stays where it is (the collision, the files); over it lies a surface of its own in
// square tiles, highest at the foot of what stands there and running out over a metre or two. This file: only the shape of a
// tile (no graphics card, no world), used by src/sand_ground.cpp and by tests/material_check.cpp. All the numbers here are ours.
#include "g3/mesh.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace sanddrift {

constexpr int   kCells  = 24;         // cells of a tile along a side
constexpr float kCell   = 20.f;       // cm
constexpr float kTile   = kCell*float(kCells);
constexpr int   kBorder = 2;
constexpr float kReach  = 175.f;      // how far from a wall the sand runs out at most
constexpr float kMost   = 42.f;       // cm, the highest
constexpr float kStand  = 30.f;       // what reaches this high over the sand counts as standing there

// what the eye sees from above at a place
struct Column {
  float y = 0;                        // the highest solid thing there
  bool  has = false;
  bool  sand = false;                 // ... and it is dry sand, not steep
  bool  keep = false;                 // kept free (a fire, a door)
  };

using Tri = std::array<float,9>;      // a steep triangle of something solid that is not sand

// how high the sand lies at (x, z) over the ground y; d: how far from the nearest wall, from: the way from that wall to here
float height(float x, float z, float d, float fromX, float fromZ);
// how far from (x, z) the triangles are at the height y; gives the way there too. > kReach: none near
float wallAt(const std::vector<Tri>& walls, float x, float y, float z, float& fromX, float& fromZ);

// the surface of the tile (ix, iz). v.blend: its height over the ground (shader/mesh.vert sinks it in the distance), affine: uv of a
// place = {a*x + b*z + c, d*x + e*z + f}. false: no sand lies there
bool build(int ix, int iz, const std::function<Column(float,float)>& column, const std::vector<Tri>& walls, const float affine[6],
           std::vector<g3::Vertex>& v, std::vector<uint32_t>& idx, float* highest = nullptr);

}
