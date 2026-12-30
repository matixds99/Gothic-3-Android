#version 450

// (Fix 1621) the bloom of eCPostProcessingEffectMain (Engine.dll 0x1019c090), at a quarter of the screen's width and
// height: first the bright parts of the picture (eCIPImageFilterMaskHightLights, IP_MaskHighLights.fx), then blurred
// along x and along y (eCIPImageFilterBlur, IP_Blur.fx: 13 texels read as 7 linear taps, the step 1 / the size of
// the image). The port's picture is already tone mapped in the shaders of the world, so the mask of the plain picture
// is the same as the game's MaskHighLightsHDR (which tone maps first, with the same formula)
layout(binding = 0) uniform sampler2D src;

layout(push_constant, std140) uniform Push {
  vec4 p;   // x: 0 the mask, 1 a blur; the mask: y fThreshold, z fMultiplier; a blur: yz one texel along its direction
  } push;

layout(location = 0) in  vec2 inUV;
layout(location = 0) out vec4 outColor;

const vec3 kLum = vec3(0.3, 0.59, 0.11);

void main() {
  if(push.p.x < 0.5) {
    vec3  c    = texture(src, inUV).rgb;
    float over = max(dot(c, kLum) - push.p.y, 0.0);   // how far the brightness is above the threshold
    outColor = vec4(clamp(c * over * push.p.z, 0.0, 1.0), 1.0);
    return;
    }
  // the taps of the game's blur: the middle, then pairs at 1.41, 3.29 and 5.18 texels each side
  const float dist[3]   = float[](1.4117647058, 3.2941176468, 5.1764705871);
  const float weight[3] = float[](0.2969069646, 0.0944703978, 0.0103813624);
  vec3 sum = texture(src, inUV).rgb * 0.1964825501;
  for(int i = 0; i < 3; ++i) {
    vec2 d = push.p.yz * dist[i];
    sum += (texture(src, inUV + d).rgb + texture(src, inUV - d).rgb) * weight[i];
    }
  outColor = vec4(sum, 1.0);
  }
