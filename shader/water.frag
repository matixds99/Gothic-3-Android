#version 450
#extension GL_GOOGLE_include_directive : enable

// Water: drawn after everything else, in its own pass, over the depth of the scene (binding 4). What the game gives
// (eCShaderWater, src/g3/assets.h MaterialInfo::Water): two bump maps, one of them flowing, the Fresnel constant, the
// colour of the reflection, how fast each colour goes with the depth, the fading at the shore. The formula of ge_water
// itself is not read; the waves, the foam and the light on the bottom are ours (Fix 1672-1673)
layout(binding = 0) uniform sampler2D bumpA;      // StaticBump
layout(binding = 1) uniform sampler2D bumpB;      // FlowingBump
layout(binding = 4) uniform sampler2D sceneDepth;
layout(binding = 9, std140) uniform WaterMat {
  vec4 look;      // x FresnelConstant, y ShoreFadingScale (cm), z 1 = the sea, w DepthScale (not used)
  vec4 refl;      // rgb ReflectionColor
  vec4 absorb;    // rgb 1 / half life (1/cm)
  vec4 uvA;       // xy scale, zw scroll (uv per second)
  vec4 uvB;
  vec4 kind;      // x, y: each map 0 none, 1 x y in rg, 2 in ag (DXT5); z, w: 1 = laid on the world, not by its uv
  } mat;

layout(location = 0) in vec3  inNormal;
layout(location = 1) in vec2  inUV;
layout(location = 2) in float inCutoff;
layout(location = 3) in float inFog;
layout(location = 4) in float inAO;
layout(location = 5) in float inWater;
layout(location = 6) in float inBlend;
layout(location = 7) in vec3  inWorld;

layout(location = 0) out vec4 outColor;      // premultiplied

#include "common.glsl"

// reversed depth of src/mat.h -> distance along the view axis
float linearDepth(float d) {
  float zn = scene.camera.w, zf = scene.params.w;
  return zn * zf / (d * (zf - zn) + zn);
  }

// The waves (ours): sharp crests and flat troughs, exp(sin - 1), eight lengths round the way of the wind, each as fast as
// water waves of its length go (w = sqrt(g k)). x: the height 0..1, yz: its slope along x and z (1/cm of p)
const float kLen[8] = float[8](2900.0, 1830.0, 1190.0, 740.0, 470.0, 285.0, 170.0, 104.0);
const float kAmp[8] = float[8](1.0, 0.72, 0.52, 0.34, 0.225, 0.14, 0.088, 0.056);
const float kDir[8] = float[8](0.35, 0.83, -0.22, 1.35, -0.75, 0.62, 1.95, -0.05);
const float kAmpSum = 3.089;

vec3 waves(vec2 p, float t, int n, float foot) {
  float h = 0.0;
  vec2  g = vec2(0.0);
  for(int i = 0; i < n; ++i) {
    float fade = clamp(kLen[i] / max(foot, 0.001) * 0.25 - 0.35, 0.0, 1.0);    // shorter than a few pixels: left out
    if(fade <= 0.0) { h += kAmp[i] * 0.47; continue; }
    float k  = 6.2831853 / kLen[i];
    vec2  d  = vec2(cos(kDir[i]), sin(kDir[i]));
    float a  = dot(p, d) * k + t * sqrt(981.0 * k) + float(i) * 1.7;
    float e  = exp(sin(a) - 1.0);
    float de = e * cos(a);
    h += kAmp[i] * mix(0.47, e, fade);
    g += d * (kAmp[i] * de * k * fade);
    p -= d * (de * kLen[i] * 0.045);                    // the shorter ones gather at the crests of the longer
    }
  for(int i = n; i < 8; ++i) h += kAmp[i] * 0.47;
  return vec3(h, g) / kAmpSum;
  }

vec2 bumpOf(sampler2D s, float kind, vec2 uv) {
  vec4 c = texture(s, uv);
  vec2 n = (kind > 1.5 ? c.ag : c.rg) * 2.0 - 1.0;
  return vec2(n.x, -n.y);
  }

void main() {
  vec2  suv  = gl_FragCoord.xy / vec2(textureSize(sceneDepth, 0));
  float dS   = texture(sceneDepth, suv).r;
  float dW   = gl_FragCoord.z;
  if(dS > dW)
    discard;                            // something solid in front of the water (reversed depth: bigger = nearer)

  float t    = scene.params.x;
  vec3  toE  = scene.camera.xyz - inWorld;
  float dist = length(toE);
  vec3  v    = toE / dist;
  bool  sea  = mat.look.z > 0.5;
  // the way of the view to what is behind the water
  float along  = dist / max(linearDepth(dW), 1.0);
  float ground = dS <= 0.0 ? 1e6 : linearDepth(dS) * along;
  float depth  = max(ground - dist, 0.0) * clamp(v.y, 0.05, 1.0);      // how deep it is there, about (cm)
  float foot   = dist * 0.0011 / max(v.y, 0.07);                       // a pixel on the water (cm)

  // (Fix 1673, ours) the waves. On the sea the picture is taken where the view meets them (the sheet of the game is
  // their highest place): the crests cover the troughs behind them. Calm at the shore and round the swimming hero
  vec3  P = inWorld;
  float H, tall = 0.0;
  vec3  w;
  vec2  slope;
  if(sea) {
    vec2  hd   = inWorld.xz - scene.sea.yz;
    float calm = scene.sea.w > 0.5 ? smoothstep(220.0, 1100.0, length(hd)) : 1.0;
    float sets = 0.55 + 0.75 * vnoise(inWorld.xz / 5200.0 + t * 0.013);         // higher and lower ones by turns
    H = scene.sea.x * sets * calm * smoothstep(30.0, 650.0, depth);
    if(H > 2.0 && dist < 25000.0) {
      vec3  d    = -v;
      float way  = min(H / max(-d.y, 0.02), 1600.0);
      float step = way / 9.0, s0 = 0.0, g0 = 0.0, s = 0.0;
      for(int i = 1; i <= 9; ++i) {
        s = step * float(i);
        vec3  q   = inWorld + d * s;
        float gap = (q.y - inWorld.y) + H * (1.0 - waves(q.xz, t, 5, foot).x);  // > 0: still above the water
        if(gap <= 0.0) { s = mix(s0, s, g0 / max(g0 - gap, 1e-3)); break; }
        s0 = s; g0 = gap;
        }
      P = inWorld + d * s;
      if(ground < dist + s)
        discard;                                          // it stands before this wave
      dist += s;
      }
    w     = waves(P.xz, t, 8, foot);
    slope = w.yz * max(H, 7.0);
    tall  = clamp(H / 60.0, 0.0, 1.0);
    }
  else {
    // lakes and rivers: small ones, a tenth as long
    w     = waves(P.xz * 9.0, t * 2.2, 7, foot * 9.0);
    H     = 2.6 * smoothstep(0.0, 60.0, depth);
    slope = w.yz * 9.0 * H * 1.5;
    }
  // the bump maps of the game
  vec2 bump = vec2(0.0);
  if(mat.kind.x > 0.5)
    bump += bumpOf(bumpA, mat.kind.x, (mat.kind.z > 0.5 ? P.xz / 600.0 : inUV * mat.uvA.xy) + fract(mat.uvA.zw * t));
  if(mat.kind.y > 0.5)
    bump += bumpOf(bumpB, mat.kind.y, (mat.kind.w > 0.5 ? P.xz / 430.0 + vec2(0.02, 0.013) * t : inUV * mat.uvB.xy) + fract(mat.uvB.zw * t));
  slope += bump * (sea ? 0.10 : 0.07) * clamp(1.2 - foot / 30.0, 0.0, 1.0);

  vec3  up   = vec3(0.0, 1.0, 0.0);
  if(!sea) { up = normalize(inNormal + vec3(0.0, 1e-4, 0.0)); up *= up.y < 0.0 ? -1.0 : 1.0; }     // (a river runs down)
  vec3  n    = normalize(up + vec3(-slope.x, 0.0, -slope.y));
  float nv   = clamp(dot(n, v), 0.0, 1.0);
  nv = mix(nv, max(nv, 0.13), sea ? 0.75 : 0.35);         // seen along it, it is the sides of the waves that face the eye
  float f    = mat.look.x + (1.0 - mat.look.x) * pow(1.0 - nv, 5.0);     // vecWaterConstants: 1 - F, F
  vec3  r    = reflect(-v, n);
  r.y        = abs(r.y) + 0.02;
  r          = normalize(r);
  float sh   = sunShadow(P, vec3(0.0, 1.0, 0.0));
  float sunUp = clamp(sunDir.y * 1.6, 0.0, 1.0);
  vec3  light = hemisphere(vec3(0.0, 1.0, 0.0)) + sunColor * (sunUp * mix(0.35, 1.0, sh));

  // the water itself: each colour goes by its half life along the view (vecDepthColorHalfLife), its own colour comes
  float thick = max(ground - dist, 0.0);
  float path  = min(thick, depth * 2.2 + 20.0);
  vec3  T     = exp2(-path * mat.absorb.rgb);
  float far01 = exp(-depth / 420.0);
  vec3  own   = sea ? mix(vec3(0.004, 0.030, 0.072), vec3(0.018, 0.105, 0.120), far01)
                    : mix(vec3(0.010, 0.040, 0.046), vec3(0.028, 0.088, 0.080), far01);
  // the light through the crests
  float crest = smoothstep(0.50, 0.95, w.x) * tall;
  own += vec3(0.010, 0.075, 0.070) * crest * (0.35 + 0.65 * clamp(dot(-v, sunDir) * 0.5 + 0.5, 0.0, 1.0));
  // the sky in it, without its clouds (their edges stood out on the water as spots; and it costs less)
  vec3  plain = mix(skyColor, scene.zenith.rgb, pow(clamp(r.y, 0.0, 1.0), 0.55));
  vec3  color = mix(own * light, plain * mat.refl.rgb * 0.85, clamp(f, 0.0, 0.92));

  // the sun in it: broken up by ripples too small for the waves
  vec2  fine  = vec2(vnoise(P.xz * 0.11 + t * 1.1), vnoise(P.xz * 0.11 - t * 1.3 + 31.0)) - 0.5;
  vec3  rs    = reflect(-v, normalize(n + vec3(fine.x, 0.0, fine.y) * 0.10 * clamp(1.0 - foot / 25.0, 0.0, 1.0)));
  float rl    = max(dot(rs, sunDir), 0.0);
  vec3  glint = sunColor * ((pow(rl, 520.0) * 2.2 + pow(rl, 60.0) * 0.09) * sh);

  // foam: in streaks on the crests and behind them; a broken edge at the shore
  float foam = 0.0;
  if(tall > 0.05) {
    vec2  q  = P.xz * 0.0075 + bump * 0.05;
    float a1 = 1.0 - abs(vnoise(q * vec2(1.0, 2.3) + t * 0.05) * 2.0 - 1.0);
    float a2 = 1.0 - abs(vnoise(q * 3.1 - t * 0.09 + 7.0) * 2.0 - 1.0);
    float web = pow(a1, 5.0) * 0.6 + pow(a1 * a2, 4.0) * 1.1;
    float top = smoothstep(0.52, 0.86, w.x);
    foam = clamp(top * web * 1.5 + smoothstep(0.80, 0.98, w.x) * (0.35 + 0.65 * a2), 0.0, 1.0) * tall;
    }
  {
    float fn   = vnoise(P.xz * 0.035 + vec2(t * 0.4, -t * 0.25)) * 0.6 + vnoise(P.xz * 0.09 - t * 0.6) * 0.4;
    float edge = (sea ? 30.0 : 9.0) * (1.0 + 0.6 * sin(t * 0.8 + P.x * 0.004));
    float band = 1.0 - smoothstep(0.0, edge, depth);
    foam = max(foam, band * smoothstep(0.38, 0.78, fn + band * 0.3) * (sea ? 0.9 : 0.55) * (1.0 - clamp(dist / 6000.0, 0.0, 1.0)));
  }
  vec3 white = vec3(0.62, 0.66, 0.68) * light;
  color = mix(color, white, foam * 0.85);

  // the light the waves gather on the bottom (ours)
  float gather = 0.0;
  if(dist < 3500.0 && depth > 4.0 && depth < 320.0) {
    vec2  b  = scene.camera.xz - v.xz * ground;
    float c1 = 1.0 - abs(vnoise(b * 0.021 + vec2( t * 0.42, t * 0.30)) * 2.0 - 1.0);
    float c2 = 1.0 - abs(vnoise(b * 0.027 + vec2(-t * 0.36, t * 0.25) + 11.0) * 2.0 - 1.0);
    gather = pow(c1 * c2, 4.0) * smoothstep(4.0, 30.0, depth) * exp(-depth / 130.0) * sh * sunUp * (1.0 - dist / 3500.0);
    }

  float fog = fogAt(inFog);   // (Fix 1168) the game's linear fog of the weather
  color = mix(color, fogTint, fog);
  float a = 1.0 - dot(T, vec3(0.30, 0.45, 0.25));
  a = max(a, clamp(f * 1.15, 0.0, 1.0));
  a = max(a, foam * 0.9);
  a = mix(a, 0.98, fog);
  a *= clamp(thick / max(mat.look.y, 4.0), 0.0, 1.0);     // XFX_SHOREFADING
  a = clamp(a, 0.0, 0.98);
  vec3 add = glint * (1.0 - fog) * (1.0 - foam);
  vec3 c    = gammaRamp(toneMapFrag(color + add));        // (the glint also where the water is clear)
  vec3 base = gammaRamp(toneMapFrag(color));
  vec3 rgb  = base * a + (c - base) * smoothstep(0.0, 12.0, depth) + sunColor * (gather * 0.16 * (1.0 - a));
  outColor = vec4(feedbackGray(clamp(rgb, 0.0, 1.0)), a);   // (Fix 1410)
  }
