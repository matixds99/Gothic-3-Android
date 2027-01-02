#version 450
#extension GL_GOOGLE_include_directive : enable

// (Fix 1053) The world drawn instanced: the same as mesh.vert, but the model matrix of each instance comes from the
// instance buffer (binding 5, one entry per instance, gl_InstanceIndex includes firstInstance) and the clip space
// from the scene (Scene.viewProj). The push constants keep the parameters of the part in the 4th column of 'model'
// (cutoff, -, uv scale, mode); the rest of push.model is not used. Matrices are the game's row-major ones
// uploaded unchanged (see src/mat.h).
layout(push_constant, std140) uniform Push {
  mat4 mvp;     // (not used here)
  mat4 model;   // model[0][3] = alpha cutoff, model[1][3] unused (the plant mark is the instance's M[1][3], Fix 1168), model[2][3] = uv scale, model[3][3] = mode
  } push;

// (the same layout as shader/common.glsl and SceneUbo in src/world.h)
layout(binding = 2, std140) uniform Scene {
  mat4 shadowVP;
  vec4 camera;
  vec4 sun;
  vec4 params;     // x: time (s)
  vec4 sunColor;
  vec4 ambient;
  vec4 horizon;
  vec4 zenith;
  vec4 backLight;
  vec4 sunLight;
  vec4 hdr;
  vec4 hdr2;
  vec4 lightPos[16];
  vec4 lightCol[16];
  vec4 lightInfo;
  mat4 viewProj;
  vec4 sunSpec;
  vec4 fog;
  vec4 fogColor;
  vec4 rim;
  vec4 feedback;
  // (Fix 1648) the plants bent by the bodies near the hero (shader/grassbend.glsl): the middle of them, w how far they reach;
  // x how many; feet and radius; xy the way they go, z the strength
  vec4 bendAt;
  vec4 bendInfo;
  vec4 bendPos[20];
  vec4 bendDir[20];
  vec4 sea;
  vec4 treeAt[4];    // (Fix 1824) the branches struck by a weapon (src/world.h)
  vec4 treeBy[4];
  vec4 treeBody;     // (Fix 1827) the hero: the leaves make way for him
  } scene;

#include "grassbend.glsl"

struct InstData {
  mat4 model;   // the model matrix of the instance, its 4th column (0,0,0,1)
  vec4 extra;   // x, y: the leaves of a tree, z: the thinning of a plant, w: (Fix 1392) 1 + its lightmap in lmCol, 0 none
  };
layout(binding = 5, std430) readonly buffer Inst {
  InstData inst[];
  };
// (Fix 1392) the vertex lightmaps of the placed objects in sight: 1 + R << 16 | G << 8 | B per vertex, 0 none
layout(binding = 10, std430) readonly buffer Lightmaps {
  uint lmCol[];
  };

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV;
layout(location = 3) in float inAO;
layout(location = 4) in float inBlend;

layout(location = 0) out vec3  outNormal;
layout(location = 1) out vec2  outUV;
layout(location = 2) out float outCutoff;
layout(location = 3) out float outFog;
layout(location = 4) out float outAO;
layout(location = 5) out float outWater;
layout(location = 6) out float outBlend;
layout(location = 7) out vec3  outWorld;
layout(location = 8) out float outGhost;
layout(location = 9) out float outVeg;    // (Fix 1168) 1: a plant of eCVegetation_PS (the alpha dissolve)
layout(location = 10) flat out uint outLights;   // (Fix 1245) the point lights of this instance (a bit each)
layout(location = 12) out vec4 outLm;    // (Fix 1392) rgb: the baked static light (x 4 of ge_default.fx), w: 1 = has it
layout(location = 11) out vec3 outTint;   // (Fix 1253) the vertex colour of a plant (1: none)

// (Fix 1267) the same position in every pipeline (the grass: its depth pre-pass and its colour pass tested Equal)
invariant gl_Position;

void main() {
  mat4  M    = inst[gl_InstanceIndex].model;
  vec3  p    = inPos;
  float mode = push.model[3][3];     // -1: actor material normal map in DXT5nm
  float ghost = -1.0;
  if(mode > 50.0) { float raw = mode - 100.0; mode = floor(raw); ghost = raw - mode; }
  if(mode > 2.5 && mode < 4.5) {     // the wind, as in mesh.vert
    bool  tree = mode > 3.5;
    vec3  wp   = (M * vec4(inPos, 1.0)).xyz;
    float ph   = dot(wp.xz, vec2(0.0011, 0.0007));
    float t    = scene.params.x;
    float s    = sin(t * (tree ? 0.9 : 1.7) + ph) * 0.7 + sin(t * (tree ? 1.7 : 3.1) + ph * 2.3) * 0.3;
    float k    = tree ? 0.006 : 0.09;
    float hgt  = clamp(inPos.y, 0.0, tree ? 2500.0 : 250.0);
    p.xz += vec2(s, s * 0.55) * k * hgt;
    }
  vec4 world  = M * vec4(p, 1.0);
  if(mode > 2.5 && mode < 3.5)       // (Fix 1648) those who walk through it press the grass aside
    world.xyz += grassBend(world.xyz, M[3].xyz);
  if(mode > 3.5 && mode < 4.5)       // (Fix 1824) the branches struck by a weapon
    world.xyz += treeShake(world.xyz);
  gl_Position = scene.viewProj * vec4(world.xyz, 1.0);
  outNormal   = mat3(M) * inNormal;
  outUV       = inUV * push.model[2][3];
  outAO       = inAO;
  outWater    = mode;
  outGhost    = ghost;
  outBlend    = inBlend;
  // (Fix 1113) the leaves of a tree (mode 4): the fading of the cards the next level of detail drops - inBlend marks
  // them (1: dropped at level 2, 2: dropped at level 1), the instance gives their weights (extra.y, extra.x)
  if(mode > 3.5 && mode < 4.5) {
    vec4 ex  = inst[gl_InstanceIndex].extra;
    outBlend = inBlend > 1.5 ? ex.x : inBlend > 0.5 ? ex.y : 0.0;
    }
  outWorld    = world.xyz;
  outCutoff   = push.model[0][3];
  // (Fix 1168) the view depth: shader/common.glsl fogAt makes the game's linear fog of it in the fragment shader
  outFog      = gl_Position.w;
  // (Fix 1245) [1][3]: the plant mark (bit 0) and the point lights that reach the object (bits 1..16, World::lightMaskOf - as
  // eCIlluminationAdmin::GetEffectedDynamicLights gives each object the lights whose range takes it in)
  uint bits   = uint(max(M[1][3], 0.0) + 0.5);
  outVeg      = float(bits & 1u);
  // (Fix 1268) a plant the thinning drops a little farther: 1 + how much of it is gone (extra.z 1 whole .. 0 gone)
  if(outVeg > 0.5)
    outVeg = 1.0 + clamp(1.0 - inst[gl_InstanceIndex].extra.z, 0.0, 1.0);
  outLights   = bits >> 1;
  // (Fix 1253) [0][3]: the colour of the plant's entry (eCVegetation_GridNode::CacheInGeometry, Engine.dll 0x1027d830,
  // writes it into each vertex) as R x 65536 + G x 256 + B, + 1; 0: none
  outTint     = vec3(1.0);
  // (Fix 1392) XFX_VERTEXLIGHTMAP of ge_default.fx: vSpec.rgb = vCol1.rgb x 4, the colours of the .xlmp of this placed
  // object (Lightmaps.pak, <mesh>_{GUID of its entity}): extra.w = 1 + where its colours begin in lmCol (one per vertex
  // of the mesh, gl_VertexIndex), 0 none; a colour 0 = none of its own (Mixed: lit by a picture of the lightmap)
  outLm       = vec4(0.0);
  float lmAt  = inst[gl_InstanceIndex].extra.w;
  if(lmAt > 0.5) {
    uint c = lmCol[uint(lmAt - 0.5) + uint(gl_VertexIndex)];
    if(c != 0u) {
      c -= 1u;
      outLm = vec4(vec3(float((c >> 16) & 255u), float((c >> 8) & 255u), float(c & 255u)) * (4.0 / 255.0), 1.0);
      }
    }
  if(M[0][3] > 0.5) {
    uint c  = uint(M[0][3] - 0.5);
    outTint = vec3(float((c >> 16) & 255u), float((c >> 8) & 255u), float(c & 255u)) / 255.0;
    }
  }
