#version 450
#extension GL_GOOGLE_include_directive : enable

// Matrices are the game's row-major matrices uploaded unchanged (see src/mat.h).
layout(push_constant, std140) uniform Push {
  mat4 mvp;
  mat4 model;   // model[0][3] = alpha cutoff, model[1][3] = 1 for a plant (Fix 1168), model[2][3] = uv scale
  } push;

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
layout(location = 10) flat out uint outLights;   // (Fix 1245) the point lights of this object (a bit each)
layout(location = 12) out vec4 outLm;    // (Fix 1392) rgb: the baked static light (x 4 of ge_default.fx), w: 1 = has it
layout(location = 11) out vec3 outTint;   // (Fix 1253) the vertex colour of a plant (1: none)

void main() {
  vec3  p    = inPos;
  float mode = push.model[3][3];     // -1: actor material normal map in DXT5nm
  // a ghost (MagicSoulTravel: Entity::SetAlpha): 100 + its alpha added to the mode; seen through a pattern of the screen
  float ghost = -1.0;
  if(mode > 50.0) { float raw = mode - 100.0; mode = floor(raw); ghost = raw - mode; }
  if(mode > 2.5 && mode < 4.5) {     // (5, 6, 7: blended parts, see src/world.cpp)
    // wind: the higher above its root, the more a vertex moves; the phase follows the place in the world,
    // so neighbouring plants move together like in a gust, not all at once
    bool  tree = mode > 3.5;
    vec3  wp   = (push.model * vec4(inPos, 1.0)).xyz;
    float ph   = dot(wp.xz, vec2(0.0011, 0.0007));
    float t    = scene.params.x;
    float s    = sin(t * (tree ? 0.9 : 1.7) + ph) * 0.7 + sin(t * (tree ? 1.7 : 3.1) + ph * 2.3) * 0.3;
    float k    = tree ? 0.006 : 0.09;
    float hgt  = clamp(inPos.y, 0.0, tree ? 2500.0 : 250.0);
    p.xz += vec2(s, s * 0.55) * k * hgt;
    }
  // the game matrix read as a GLSL matrix gives the world position in xyz (w holds flags, see src/world.cpp)
  vec3 world  = (push.model * vec4(p, 1.0)).xyz;
  gl_Position = push.mvp * vec4(p, 1.0);
  if(mode > 2.5 && mode < 3.5) {     // (Fix 1648) as in mesh_inst.vert; the clip space is linear: the move alone added
    vec3 b = grassBend(world, push.model[3].xyz);
    world += b;
    gl_Position += scene.viewProj * vec4(b, 0.0);
    }
  if(mode > 3.5 && mode < 4.5) {     // (Fix 1824) the branches struck
    vec3 b = treeShake(world);
    world += b;
    gl_Position += scene.viewProj * vec4(b, 0.0);
    }
  outNormal   = mode > 0.5 && mode < 1.5 ? inNormal : mat3(push.model) * inNormal;     // (Fix 1675) the water: its second uv
  outUV       = inUV * push.model[2][3];
  outAO       = inAO;
  outWater    = mode;
  outGhost    = ghost;
  outBlend    = inBlend;
  if(mode > 3.5 && mode < 4.5) outBlend = 0.0;   // (Fix 1113) the leaves: the mark of the level, no fading drawn one by one
  outWorld    = world;
  outCutoff   = push.model[0][3];
  // (Fix 1168) the view depth: shader/common.glsl fogAt makes the game's linear fog of it in the fragment shader
  outFog      = gl_Position.w;
  // (Fix 1245) [1][3]: the plant mark (bit 0) and the point lights that reach the object (bits 1..16, World::lightMaskOf - as
  // eCIlluminationAdmin::GetEffectedDynamicLights gives each object the lights whose range takes it in)
  uint bits   = uint(max(push.model[1][3], 0.0) + 0.5);
  outVeg      = float(bits & 1u);
  outLights   = bits >> 1;
  outTint     = vec3(1.0);   // (Fix 1253) only the instanced plants carry a colour
  // (Fix 1815, ours) bit 17: a tile of the thick snow (src/snowfield.cpp): inBlend its height over the ground, the length of the
  // normal 1 + how far it is trodden down. In the distance it sinks into the ground, so none of its borders is seen
  if((bits & 131072u) != 0u) {
    float down = (max(inBlend, 0.0) + 3.0) * smoothstep(1700.0, 2300.0, distance(world.xz, scene.camera.xz));
    outWorld.y  -= down;
    gl_Position -= scene.viewProj * vec4(0.0, down, 0.0, 0.0);
    outLights   &= 0xFFFFu;
    outBlend     = 0.0;
    outTint      = mix(vec3(1.0), vec3(0.66, 0.72, 0.84), clamp(length(inNormal) - 1.0, 0.0, 1.0));   // less sky down in it
    }
  outLm       = vec4(0.0);   // (Fix 1392) the lightmaps only in mesh_inst.vert (each placed object its own)
  }
