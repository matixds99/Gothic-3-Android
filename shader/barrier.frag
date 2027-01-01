#version 450
#extension GL_GOOGLE_include_directive : enable

// (Fix 1704/1705) The magic barrier of Vengard, drawn in the pass of the water over the depth of the scene (src/barrier.cpp).
// Its material, G3_Special_Magic_Barrier_01 (eCShaderDefault, BlendMode 7), as the game puts it together:
//   the picture 04 read at ( red of cloud picture 1, red of cloud picture 2 ) - eCTexCoordSrcColor, Engine.dll 0x1025c140 -, each
//   cloud picture with its own way of the coordinates (scale; eCTexCoordSrcRotator 0x1025f910, eCTexCoordSrcOscillator 0x1025d4d0);
//   Diffuse = 04 in the light, SelfIllumination = the picture 05, Opacity = 04.r + 05 (of a picture where one number is
//   asked for its first channel [a guess: ge_default.fx is not at hand]), added.
// That alone is a faint blue haze with thin arcs. What the user wished for on top of it (ours, all of it marked below) is made of
// the same two pictures: a glass body, a brighter edge, filaments, lightning, a seam where it meets the ground, rings where
// somebody touches it
layout(binding = 0)  uniform sampler2D pic04;
layout(binding = 1)  uniform sampler2D pic05;
layout(binding = 8)  uniform sampler2D cloudU;     // ColorU of eCTexCoordSrcColor
layout(binding = 11) uniform sampler2D cloudV;     // ColorV
layout(binding = 4)  uniform sampler2D sceneDepth;
layout(binding = 9, std140) uniform BarrierMat {   // BarrierUbo of src/world.h
  vec4 ball;      // its middle, its radius (cm)
  vec4 uvMap;     // its texture coordinates: u = lon x x + y, v = lat x z + w (lon -0.5..0.5, lat 0..1)
  vec4 tex[8];    // of each cloud picture: the matrix; the offset and the scroll; the oscillator (amplitude, rate); its phase
  vec4 spin[2];   // x: turned by that many radians a second round yz, before the rest
  vec4 look;      // x: channel of cloudU, y: of cloudV, z 1 = lit, w how strong our part is
  vec4 hero;      // (every frame) the middle of the hero, w 1 = he is there
  vec4 hit[4];    // (every frame) where it was touched, w how long ago (s; < 0: not)
  } mat;

layout(location = 0) in vec3  inNormal;     // the direction from its middle in the space of its model
layout(location = 3) in float inFog;        // the view depth
layout(location = 7) in vec3  inWorld;

layout(location = 0) out vec4 outColor;     // premultiplied

#include "common.glsl"

float linearDepth(float d) {
  float zn = scene.camera.w, zf = scene.params.w;
  return zn * zf / (d * (zf - zn) + zn);
  }

float hash13(vec3 p) {
  p = fract(p * 0.1031);
  p += dot(p, p.zyx + 31.32);
  return fract((p.x + p.y) * p.z);
  }
float vnoise3(vec3 p) {
  vec3 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(mix(hash13(i), hash13(i + vec3(1, 0, 0)), f.x), mix(hash13(i + vec3(0, 1, 0)), hash13(i + vec3(1, 1, 0)), f.x), f.y),
             mix(mix(hash13(i + vec3(0, 0, 1)), hash13(i + vec3(1, 0, 1)), f.x), mix(hash13(i + vec3(0, 1, 1)), hash13(i + vec3(1, 1, 1)), f.x), f.y), f.z);
  }

// the coordinates of cloud picture i
vec2 coords(int i, vec2 uv, float t) {
  vec4 m = mat.tex[i * 4], o = mat.tex[i * 4 + 1], w = mat.tex[i * 4 + 2], q = mat.tex[i * 4 + 3], s = mat.spin[i];
  float a = s.x * t, c = cos(a), n = sin(a);
  uv -= s.yz;
  uv  = vec2(uv.x * c - uv.y * n, uv.x * n + uv.y * c) + s.yz;
  uv  = uv.x * m.xy + uv.y * m.zw + o.xy;
  vec2 k = sin(6.2831853 * (fract(w.zw * t) + q.xy)) * w.xy;
  return mix(uv + k, uv * (1.0 + k), q.zw) + fract(o.zw * t);
  }

// the red of the two cloud pictures at a place of the barrier; foot: a pixel in its texture coordinates
vec2 clouds(vec2 uv, float t, float foot) {
  float lu = log2(max(foot * length(mat.tex[0].xy) * float(textureSize(cloudU, 0).x), 1.0));
  float lv = log2(max(foot * length(mat.tex[4].xy) * float(textureSize(cloudV, 0).x), 1.0));
  return vec2(textureLod(cloudU, coords(0, uv, t), lu)[int(mat.look.x)], textureLod(cloudV, coords(1, uv, t), lv)[int(mat.look.y)]);
  }

void main() {
  vec3  dP1 = dFdx(inWorld), dP2 = dFdy(inWorld);
  float foot = sqrt(max(dot(dP1, dP1), dot(dP2, dP2)));                    // a pixel on it (cm)
  vec2  suv  = gl_FragCoord.xy / vec2(textureSize(sceneDepth, 0));
  float dS   = textureLod(sceneDepth, suv, 0.0).r;
  if(dS > gl_FragCoord.z)
    discard;                                                                 // something solid before it

  float t    = scene.params.x;
  vec3  toE  = scene.camera.xyz - inWorld;
  float dist = length(toE);
  vec3  v    = toE / max(dist, 1.0);
  vec3  d    = normalize(inNormal);
  vec3  N    = normalize(inWorld - mat.ball.xyz);
  float face = dot(N, v);                                                    // > 0: seen from outside
  vec3  n    = face < 0.0 ? -N : N;

  // the texture coordinates of its mesh (five pictures round it, three from the bottom to the top), worked out for each pixel: the
  // mesh is coarse. Where they meet and at the top the two readings are mixed over a stretch (ours: no seam)
  float lon  = atan(d.z, d.x) / 6.2831853;
  float lat  = asin(clamp(d.y, -1.0, 1.0)) / 3.1415927 + 0.5;
  vec2  uv   = vec2(lon * mat.uvMap.x + mat.uvMap.y, lat * mat.uvMap.z + mat.uvMap.w);
  float cm   = mat.uvMap.x / (6.2831853 * mat.ball.w);                       // uv per cm
  float fuv  = foot * cm;
  vec2  c    = clouds(uv, t, fuv);
  float ring = smoothstep(0.46, 0.5, abs(lon)) * 0.5;
  vec2  uvb  = vec2(uv.x - sign(lon) * mat.uvMap.x, uv.y);
  if(ring > 0.0) c = mix(c, clouds(uvb, t, fuv), ring);
  float pole = smoothstep(0.80, 0.94, abs(d.y));
  vec2  uvp  = d.xz * mat.ball.w * cm;
  if(pole > 0.0) c = mix(c, clouds(uvp, t, fuv), pole);

  float l5 = log2(max(fuv * float(textureSize(pic05, 0).x), 1.0));
  vec4  s  = textureLod(pic05, uv, l5);
  if(ring > 0.0) s = mix(s, textureLod(pic05, uvb, l5), ring);
  if(pole > 0.0) s = mix(s, textureLod(pic05, uvp, l5), pole);
  vec3  a  = texture(pic04, clamp(c, 0.004, 0.996)).rgb;

  // the game: ( Diffuse x light + SelfIllumination ) x Opacity
  vec3  light = mat.look.z > 0.5 ? hemisphere(n) + sunColor * max(dot(n, sunDir), 0.0) : vec3(0.0);
  vec3  E     = (a * light + s.rgb) * clamp(a.r + s.r, 0.0, 1.0);
  float body  = 0.0;

  // ---- ours from here (Fix 1705) ----
  float K = mat.look.w;
  if(K > 0.0) {
    const vec3 deep = vec3(0.10, 0.26, 1.00), pale = vec3(0.45, 0.78, 1.00);
    float day  = scene.horizon.w;
    float back = face < 0.0 && length(scene.camera.xyz - mat.ball.xyz) > mat.ball.w ? 0.45 : 1.0;      // its far side, through the near one
    float gain = mix(0.42, 1.0, day) * K * back;                             // (at night it needs less to be seen)
    float edge = 1.0 - clamp(abs(face), 0.0, 1.0);
    float rim  = edge * edge * edge;
    float mist = s.b;                                                        // the clouds of the picture 05

    // the filaments: the picture 04 laid on it itself, dragged about by the cloud pictures; two layers going different ways
    vec2  drag = (c - 0.5) * 0.16;
    vec2  w1   = mix(uv, uvp, pole) * 0.72 + drag + vec2(t * 0.006, -t * 0.010);
    vec2  w2   = mix(uv, uvp, pole).yx * 1.55 - drag.yx * 0.8 + vec2(-t * 0.012, t * 0.007) + 0.37;
    float lw   = log2(max(fuv * 512.0, 1.0));
    vec3  f1   = textureLod(pic04, w1, lw).rgb, f2 = textureLod(pic04, w2, lw + 0.6).rgb;
    if(ring > 0.0 && pole < 1.0) {
      f1 = mix(f1, textureLod(pic04, uvb * 0.72 + drag + vec2(t * 0.006, -t * 0.010), lw).rgb, ring);
      f2 = mix(f2, textureLod(pic04, uvb.yx * 1.55 - drag.yx * 0.8 + vec2(-t * 0.012, t * 0.007) + 0.37, lw + 0.6).rgb, ring);
      }
    float beat = 0.72 + 0.28 * sin(t * 1.1 + c.x * 9.0);
    vec3  fil  = f1 * f1 * 1.5 + f1 * 0.16 + (f2 * f2 * 0.9 + f2 * 0.08) * beat + a * a * 0.55 + a * 0.05;

    // lightning: thin crooked lines that flash up here and there, each part of the barrier in its own time
    float zap = 0.0;
    for(int i = 0; i < 2; ++i) {
      float tt   = t * (i == 0 ? 0.55 : 0.37) + float(i) * 7.3;
      float turn = floor(tt), at = fract(tt);
      vec3  q    = d * (i == 0 ? 3.1 : 5.3) + hash13(vec3(turn, float(i), 3.0)) * 40.0;
      float here = smoothstep(0.60, 0.74, vnoise3(q * 0.9 + 17.0));          // only a stretch of it
      if(here <= 0.0) continue;
      float x    = vnoise3(q * 2.0) + (vnoise3(q * 6.5) - 0.5) * 0.34 + (vnoise3(q * 19.0) - 0.5) * 0.11;
      float wide = max(0.0032, foot * 4.0 / mat.ball.w);
      float line = wide / (abs(x - 0.5) + wide);
      float flick = exp(-at * 7.0) * (0.65 + 0.35 * sin(at * 90.0)) + 0.55 * exp(-abs(at - 0.22) * 34.0);
      zap += here * flick * (line * line * 1.9 + line * 0.10);
      }

    // where it goes into the ground (and through walls): a glowing seam, some 1-3 m wide, uneven and crawling
    float along  = dist / max(linearDepth(gl_FragCoord.z), 1.0);
    float gap    = dS <= 0.0 ? 1e6 : max(linearDepth(dS) * along - dist, 0.0) * max(abs(face), 0.25);
    float crawl  = vnoise3(inWorld * 0.011 + vec3(0.0, -t * 0.9, t * 0.2));
    float reach  = 70.0 + 190.0 * crawl + dist * 0.006;
    float seam   = exp(-gap / reach * 2.2) * (0.45 + 0.75 * crawl) + exp(-gap / (14.0 + dist * 0.0022)) * 0.8;

    // rings running out from where somebody touched it
    float wave = 0.0;
    for(int i = 0; i < 4; ++i) {
      float age = mat.hit[i].w;
      if(age < 0.0 || age > 2.6) continue;
      float r  = length(inWorld - mat.hit[i].xyz);
      float q  = (r - age * 620.0) / (26.0 + age * 60.0);
      float q2 = (r - age * 380.0) / (20.0 + age * 45.0);
      wave += (exp(-q * q) + 0.55 * exp(-q2 * q2)) * exp(-age * 1.5) + 1.6 * exp(-r / 130.0 - age * 4.5);
      }
    // and it stirs before the hero who comes near
    float hr   = mat.hero.w > 0.5 ? length(inWorld - mat.hero.xyz) : 1e6;
    float stir = exp(-hr * hr / (420.0 * 420.0)) * (0.55 + 0.45 * sin(hr * 0.055 - t * 7.0));

    // slow bands rising over it
    float band = pow(0.5 + 0.5 * sin(d.y * 11.0 - t * 0.42 + c.y * 2.2), 14.0) * 0.35;

    vec3 o = deep * (0.02 * mist + 0.22 * rim) + pale * (rim * rim * 0.16);
    o += fil * vec3(0.9, 1.15, 1.45) * (0.34 + 0.25 * edge + 1.2 * stir);
    o += mix(deep, pale, 0.35) * (band * (0.02 + 0.10 * mist));
    o += mix(pale, vec3(1.0), 0.35) * zap * 0.8;
    o += mix(deep, pale, clamp(seam * 0.7, 0.0, 1.0)) * seam * seam * 0.34;
    o += mix(deep, pale, clamp(wave, 0.0, 1.0)) * wave * 0.55 + pale * stir * 0.035;
    E += o * gain;
    // the glass: it takes a part of what is behind it, so it is seen before a bright sky as well
    body = clamp(0.05 + 0.09 * mist + 0.40 * rim + 0.06 * seam, 0.0, 0.6) * K * back;
    }

  float clear = 1.0 - fogAt(inFog) * 0.8;                                    // (ours: the fog leaves a fifth of its glow)
  vec3  w = feedbackGray(gammaRamp(toneMapFrag(E * clear)));
  // as Fix 1674: the game adds before the curves of IP_HDRI.fx; after them two lights are a + b - a b
  float m = max(w.r, max(w.g, w.b));
  outColor = vec4(w, clamp(max(m * 0.85, body * clear), 0.0, 1.0));
  }
