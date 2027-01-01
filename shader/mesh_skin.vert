#version 450

// (Fix 1063) The people skinned on the graphics card: as mesh.vert, but each vertex is first moved by the bones of its
// character - the sum of its influences (bone, weight), as g3::skin did on the processor (all of them, up to 17 a
// vertex, the weights as written). The bind pose is the vertex buffer, uploaded once; the skinning matrices of the
// pose (Skeleton::pose: the posed node times its inverse bind) come each frame in binding 7, three rows a bone.
// Also the vertex shader of the people in the shadow map (shadow.frag reads the uv and the cutoff).
// Matrices are the game's row-major matrices uploaded unchanged (see src/mat.h).
layout(push_constant, std140) uniform Push {
  mat4 mvp;
  mat4 model;   // model[0][3] = alpha cutoff, model[1][3] = the lights, model[2][3] = uv scale (from 1000 on: a wet body,
                // Fix 1656), model[3][3] = mode
  } push;

layout(binding = 2, std140) uniform Scene {
  mat4 shadowVP;
  vec4 camera;
  vec4 sun;
  vec4 params;     // x: time (s)
  } scene;

// per vertex: (the index of its first pair in this array << 8) | the number of pairs; a pair: bone, weight (its bits)
layout(binding = 6, std430) readonly buffer Infl {
  uint infl[];
  };
// per bone: the rows of its 3x4 skinning matrix (p' = r*p + t: row = r[i][0..2], t[i])
layout(binding = 7, std430) readonly buffer Bones {
  vec4 bone[];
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
layout(location = 10) flat out uint outLights;   // (Fix 1245) the point lights of this person (a bit each)
layout(location = 12) out vec4 outLm;    // (Fix 1392) rgb: the baked static light (x 4 of ge_default.fx), w: 1 = has it
layout(location = 11) out vec3 outTint;   // (Fix 1253) the vertex colour of a plant (1: none)

void main() {
  // (Fix 1064) plain loads only (no length() of the arrays, no const locals of loaded values): the drivers of the
  // phones are touchy with those. The bones of the influences are always in the skeleton (World::buildNpc)
  uint h     = infl[gl_VertexIndex];
  uint start = h >> 8;
  uint cnt   = min(h & 255u, 17u);
  vec4 v     = vec4(inPos, 1.0);
  vec3 p = vec3(0.0), n = vec3(0.0);
  for(uint k=0u; k<cnt; ++k) {
    uint  b = infl[start + 2u*k];
    float w = uintBitsToFloat(infl[start + 2u*k + 1u]);
    vec4 r0 = bone[3u*b];
    vec4 r1 = bone[3u*b+1u];
    vec4 r2 = bone[3u*b+2u];
    p += w * vec3(dot(r0, v), dot(r1, v), dot(r2, v));
    n += w * vec3(dot(r0.xyz, inNormal), dot(r1.xyz, inNormal), dot(r2.xyz, inNormal));
    }
  float ln = length(n);
  n = ln > 1e-6 ? n / ln : inNormal;

  float mode = push.model[3][3];     // -1: actor material normal map in DXT5nm
  float ghost = -1.0;
  if(mode > 50.0) { float raw = mode - 100.0; mode = floor(raw); ghost = raw - mode; }
  gl_Position = push.mvp * vec4(p, 1.0);
  outNormal   = mat3(push.model) * n;
  // (Fix 1656, ours) a wet body: 1000 + the line of the water (cm) + 256 x how wet (0..63) + 16384 x the height of the water
  // over its feet now (x 4 cm, Fix 1678), the uv scale is 1 then
  float scale = push.model[2][3];
  vec4  wet   = vec4(0.0);
  if(scale > 999.0) {
    float r = scale - 1000.0;
    float s = floor(r / 16384.0);
    r -= s * 16384.0;
    float a = floor(r / 256.0);
    // the height in the bind pose: wet stays wet whatever the pose; z: how high over the water it is now
    wet   = vec4(inPos.y, r - a * 256.0, s > 0.5 ? (push.model * vec4(p, 1.0)).y - push.model[3].y - s * 4.0 : 1000.0, -a / 63.0);
    scale = 1.0;
    }
  outUV       = inUV * scale;
  outAO       = inAO;
  outWater    = mode;
  outGhost    = ghost;
  outBlend    = inBlend;
  outWorld    = (push.model * vec4(p, 1.0)).xyz;
  outCutoff   = push.model[0][3];
  // (Fix 1168) the view depth: shader/common.glsl fogAt makes the game's linear fog of it in the fragment shader
  outFog      = gl_Position.w;
  // (Fix 1245) [1][3]: the plant mark (bit 0) and the point lights that reach the object (bits 1..16, World::lightMaskOf - as
  // eCIlluminationAdmin::GetEffectedDynamicLights gives each object the lights whose range takes it in)
  outVeg      = 0.0;
  outLights   = uint(max(push.model[1][3], 0.0) + 0.5) >> 1;
  outTint     = vec3(1.0);   // (Fix 1253) only the instanced plants carry a colour
  outLm       = wet;         // (Fix 1392) the people: no lightmap; (Fix 1656) w < 0: wet (x height, y line)
  }
