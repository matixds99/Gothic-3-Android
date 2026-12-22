#version 450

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
  } scene;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV;
layout(location = 3) in float inAO;
layout(location = 4) in float inBlend;
layout(location = 5) in float inLm;    // (Fix 1392) the baked static light: 0 none, else 1 + (R << 16 | G << 8 | B)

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
  gl_Position = push.mvp * vec4(p, 1.0);
  outNormal   = mat3(push.model) * inNormal;
  outUV       = inUV * push.model[2][3];
  outAO       = inAO;
  outWater    = mode;
  outGhost    = ghost;
  outBlend    = inBlend;
  if(mode > 3.5 && mode < 4.5) outBlend = 0.0;   // (Fix 1113) the leaves: the mark of the level, no fading drawn one by one
  // the game matrix read as a GLSL matrix gives the world position in xyz (w holds flags, see src/world.cpp)
  outWorld    = (push.model * vec4(p, 1.0)).xyz;
  outCutoff   = push.model[0][3];
  // (Fix 1168) the view depth: shader/common.glsl fogAt makes the game's linear fog of it in the fragment shader
  outFog      = gl_Position.w;
  // (Fix 1245) [1][3]: the plant mark (bit 0) and the point lights that reach the object (bits 1..16, World::lightMaskOf - as
  // eCIlluminationAdmin::GetEffectedDynamicLights gives each object the lights whose range takes it in)
  uint bits   = uint(max(push.model[1][3], 0.0) + 0.5);
  outVeg      = float(bits & 1u);
  outLights   = bits >> 1;
  outTint     = vec3(1.0);   // (Fix 1253) only the instanced plants carry a colour
  // (Fix 1392) XFX_VERTEXLIGHTMAP of ge_default.fx: vSpec.rgb = vCol1.rgb x 4 (the colour of a .xlmp of Lightmaps.pak)
  outLm       = vec4(0.0);
  if(inLm > 0.5) {
    uint c = uint(inLm - 0.5);
    outLm  = vec4(vec3(float((c >> 16) & 255u), float((c >> 8) & 255u), float(c & 255u)) * (4.0 / 255.0), 1.0);
    }
  }
