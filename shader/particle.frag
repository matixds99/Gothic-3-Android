#version 450

// The texture of the template (eCParticle_PS ImageOrMaterialFileName) times its colour and alpha. How it is put over
// what is behind it is the pipeline's (DrawStyle: blended or added, src/viewer.cpp).
layout(binding = 0) uniform sampler2D tex;
#ifdef G3_OVER_WATER
// (Fix 1680) in the pass of the water, after it: its depth buffer holds the water only, the solid world is this picture
layout(binding = 1) uniform sampler2D sceneDepth;
#endif

layout(location = 0) in vec3  inColor;
layout(location = 1) in vec2  inUV;
layout(location = 2) in float inAlpha;

layout(location = 0) out vec4 outColor;

void main() {
#ifdef G3_OVER_WATER
  if(texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r > gl_FragCoord.z)
    discard;                            // something solid in front (reversed depth: bigger = nearer)
#endif
  vec4 t = texture(tex, inUV);
  float a = t.a * inAlpha;
  if(a < 0.01)
    discard;
  outColor = vec4(t.rgb * inColor, a);
  }
