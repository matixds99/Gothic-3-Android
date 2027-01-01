#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace g3 {

struct Vertex {
  float pos[3];
  float nrm[3];
  float uv[2];
  float ao;      // baked ambient occlusion of the game (alpha of the vertex colour), 0..1
  float blend;   // weight of the second texture of blended terrain materials (alpha of stream 4), 0..1
  };

struct SubMesh {
  std::string           material;  // .xshmat file name
  std::vector<Vertex>   vertices;
  std::vector<uint32_t> indices;   // triangle list
  // (Fix 1675) for the water: its second texture coordinates (stream 15; empty: none), 1 = it has the vertex colour
  std::vector<float>    uv1;
  bool                  vertexColour = false;
  };

struct Mesh {
  std::vector<SubMesh> subMeshes;
  float bboxMin[3] = {};
  float fileBoxOff = 0;   // how far (cm) the vertices reach out of the box written in the file
  float bboxMax[3] = {};
  uint32_t declared = 0;  // submeshes the header announces
  uint32_t lost     = 0;  // of them not read: header not found, or no positions / indices
  std::string note;       // why a submesh was searched for or lost (log)
  };

// (Fix 1392) a vertex lightmap of one placed object (Lightmaps.pak, <mesh>_{GUID}.xlmp; eCResourceLightmap_PS::Read
// 0x101cbb70, eCLightmap::Write 0x101d3e90): per element (submesh) of its mesh the colours of its vertices (D3DCOLOR,
// 0xAARRGGBB; rgb x 4 the static light, alpha the AO), empty when that element has none
struct VertexLightmap {
  uint32_t type = 0;                          // eELightmapType: 0 PerVertex, 1 Mixed (also pictures, not read)
  std::vector<std::vector<uint32_t>> colours;
  uint32_t declared = 0;                      // elements the file announces
  uint32_t bitmaps  = 0;                      // pictures of the Mixed type met (the reading stops at the first)
  };
bool loadVertexLightmap(const std::vector<uint8_t>& data, VertexLightmap& out, std::string& why);

// Reads a compiled static mesh (.xcmsh, eCResourceMeshComplex_PS) in all three known variants.
// Throws std::runtime_error on data it does not understand.
// 'read' gives the data of another mesh file by its name: the old meshes that only name their parts (Fix 1700)
Mesh loadMesh(const std::vector<uint8_t>& data, const std::function<std::vector<uint8_t>(const std::string&)>& read = {});

}
