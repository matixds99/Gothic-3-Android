#version 450

layout(push_constant, std140) uniform Push {
  vec4 right;     // w: fExposure of IP_HDRI.fx (0: the tone mapping off)
  vec4 up;        // w: fGamma
  vec4 fwd;       // w: fVignette
  vec4 sun;       // xyz: direction to the sun (below the horizon at night), w: time (s)
  vec4 horizon;   // rgb, w: 1 by day, 0 at night
  vec4 zenith;    // w: fBSThreshold
  vec4 sunColor;  // w: fBSIntensity
  vec4 ramp;      // the options Jasność / Kontrast: x brightness, y exp(3 x contrast) (shader/common.glsl gammaRamp); z (Fix 1410) the grey of IP_Feedback.fx
                  // w (Fix 1620): the clouds of the weather, 4 x 8 bits (CloudColor / 2, 1 + 124 x CloudThickness); 0 none
  } push;

// IP_HDRI.fx PS_HDRIBloom, as shader/common.glsl toneMap (the whole picture of the game goes through it)
vec3 toneMap(vec3 c, vec2 uv) {
  if(push.right.w <= 0.0)
    return c;
  c = 1.0 - exp(-push.right.w * max(c, vec3(0.0)));
  float lum    = dot(c, vec3(0.212, 0.715, 0.072));
  float amount = clamp(lum * push.zenith.w, 0.0, 1.0);
  amount = clamp(amount * amount, 0.0, 1.0);
  c = mix(vec3(1.0, 1.0, 1.6) * (lum * push.sunColor.w), c, amount);
  vec2 cc = uv - 0.5;
  c *= pow(max(1.0 - dot(cc, cc), 0.00001), push.fwd.w);
  c = pow(max(c, vec3(0.00001)), vec3(push.up.w));
  return clamp(c, 0.0, 1.0);
  }

layout(location = 0) in vec3 inDir;
layout(location = 0) out vec4 outColor;

// the horizon colour: HazeColor of the weather (eCShaderSkyDome SetHazeColor). (Fix 1168) The world fogs to FogColor
// (shader/common.glsl fogAt); the sky dome of the game declares no fog of its own (eCShaderSkyDome::GetDeclarations,
// Engine.dll 0x1024d030) - whether the D3D fog touches it is not read, the port leaves the sky as it was



// clouds: value noise layered (fbm) on a plane high above, drifting with the time
float hash12(vec2 p) {
  vec3 p3 = fract(vec3(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
  }
float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash12(i), hash12(i + vec2(1, 0)), u.x), mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), u.x), u.y);
  }
float fbm(vec2 p) {
  float v = 0.0, a = 0.5;
  // each layer turned: the grid of the noise does not line up into straight creases
  const mat2 r = mat2(1.6, 1.2, -1.2, 1.6);
  for(int i = 0; i < 5; ++i) { v += a * vnoise(p); p = r * p + vec2(1.7, 9.2); a *= 0.5; }
  return v;
  }
// coverage 0..1 of the clouds in the direction d (d.y > 0)
float cloudCover(vec3 d, float time) {
  vec2  p = d.xz / max(d.y, 0.05) * 0.9 + vec2(time * 0.006, time * 0.002);
  float n = fbm(p);
  return smoothstep(0.45, 0.80, n) * smoothstep(0.02, 0.25, d.y);
  }
vec3 withClouds(vec3 sky, vec3 d, vec3 sunD, float time, vec3 tint, float day) {
  if(d.y <= 0.0)
    return sky;
  float c  = cloudCover(d, time);
  float lit = 0.75 + 0.25 * max(dot(d, sunD), 0.0);
  // (Fix 1620) the weather's CloudColor and CloudThickness (eCSkydome_PS: its cloud textures x (colour, thickness) - the
  // textures not read: the noise above stands for them, the lighter side towards the sun ours)
  uint cb = floatBitsToUint(push.ramp.w);
  if(cb != 0u) {
    vec4  k     = unpackUnorm4x8(cb);
    float thick = clamp((k.a * 255.0 - 1.0) / 124.0, 0.0, 1.0);
    vec3  col   = k.rgb * 2.0 * mix(0.85, 1.0, (lit - 0.75) * 4.0);
    return mix(sky, col, c * thick);
    }
  vec3  col = mix(vec3(0.70, 0.73, 0.78), vec3(1.0, 0.98, 0.95), lit) * mix(vec3(0.10, 0.12, 0.18), tint, day);
  return mix(sky, col, c * mix(0.6, 0.9, day));
  }

void main() {
  vec3  d   = normalize(inDir);
  float h   = d.y;
  float day = push.horizon.w;
  vec3  hor = push.horizon.rgb, zen = push.zenith.rgb;
  vec3  ground = hor * 0.8;
  vec3  c = h > 0.0 ? mix(hor, zen, pow(clamp(h, 0.0, 1.0), 0.55)) : mix(hor, ground, clamp(-h * 4.0, 0.0, 1.0));
  vec3  sd = normalize(push.sun.xyz);
  // the sun with its glow; the moon opposite to it at night
  float s = max(dot(d, sd), 0.0);
  c += push.sunColor.rgb * (pow(s, 900.0) * 4.0 + pow(s, 24.0) * 0.25) * smoothstep(-0.05, 0.05, sd.y);
  float m = max(dot(d, -sd), 0.0);
  c += vec3(0.85, 0.88, 0.95) * (smoothstep(0.9993, 0.9996, m) * 1.2 + pow(m, 60.0) * 0.06) * (1.0 - day);
  // stars at night
  if(h > 0.0 && day < 0.9) {
    vec2  g  = d.xz / (h + 0.3) * 140.0;
    vec2  id = floor(g);
    float st = step(0.985, hash12(id)) * smoothstep(0.35, 0.0, length(fract(g) - 0.5));
    c += vec3(0.9, 0.92, 1.0) * st * (1.0 - day) * smoothstep(0.0, 0.2, h);
    }
  c  = withClouds(c, d, sd, push.sun.w, normalize(push.sunColor.rgb + 0.001) * 1.6, day);
  // the place on the screen from the direction (sky.vert: dir = fwd + right x p.x - up x p.y, p in -1..1)
  vec2 p = vec2(dot(inDir, push.right.xyz) / dot(push.right.xyz, push.right.xyz),
                -dot(inDir, push.up.xyz) / dot(push.up.xyz, push.up.xyz));
  vec3 o = toneMap(c, p * 0.5 + 0.5);
  vec3 g = clamp((o - 127.0 / 255.0) * push.ramp.y + 127.0 / 255.0 + push.ramp.x, 0.0, 1.0);
  g = mix(g, vec3(dot(g, vec3(0.299, 0.587, 0.114))), clamp(push.ramp.z, 0.0, 1.0));   // (Fix 1410) IP_Feedback.fx grey
  outColor = vec4(g, 1.0);
  }
