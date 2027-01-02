#version 450
#extension GL_GOOGLE_include_directive : enable

layout(binding = 0) uniform sampler2D diffuse;
layout(binding = 1) uniform sampler2D diffuse2;   // blended terrain: second texture
layout(binding = 4) uniform sampler2D normalMap;  // relief of the picture (flat when it has none)
// (Fix 1159) the gloss of the material (src/world.h SpecUbo): its map and its values
layout(binding = 8) uniform sampler2D specMap;
// (Fix 1432) the cube picture of the reflections (G3_Misc_Cubemap_01) unfolded: longitude x latitude, y up
layout(binding = 11) uniform sampler2D envMap;
// (Fix 1809) the second layer of the ground: its relief and its gloss map
layout(binding = 12) uniform sampler2D normalMap2;
layout(binding = 13) uniform sampler2D specMap2;
// (Fix 1817) the second picture of the colour of each layer (( a * b ) of the material), (Fix 1818) its second relief
layout(binding = 14) uniform sampler2D detailMap1;
layout(binding = 15) uniform sampler2D detailMap2;
layout(binding = 16) uniform sampler2D normalMapB;
layout(binding = 9, std140) uniform Spec {
  vec4 color;   // rgb: constant colour (1 with a map), w: 1 on
  vec4 power;   // x: exponent, y: channel of the map for the colour (-1 rgb, 0..3, -2 no map), z: channel for the
                // exponent (-1: x), w: scale of a map channel to the exponent
  vec4 scroll;  // (Fix 1387) the scroll of the diffuse layers, uv per second: xy the first, zw the second
  vec4 layer;   // x: layers of the diffuse (0: the picture as is), z: 1 with a SelfIllumination
  vec4 illum;   // rgb: the constant of the SelfIllumination, w: the weight of the vertex alpha in it
  vec4 rim;     // (Fix 1759) the rim light of a skin: RimColor, RimPower (0: the rim light of the options)
  vec4 look;    // (Fix 1758) x: the gloss map a second time (0 none, 1 rgb, 2..5 a channel); (Fix 1760) y: mip bias of a person;
                // (Fix 1819) z, w: 1 = layer 1, 2 of the ground laid at shifted places
  // (Fix 1809) the ground (src/world.h SpecUbo)
  vec4 lay;     // x: layers, y: SelfIllumination 1 / 2 (+ 2: x the vertex alpha), z, w: how much snow each layer is (Fix 1837: < 0 sand)
  vec4 layUv;   // scales against that of colour 1 (in inUV): -, colour 2, relief 1, relief 2
  vec4 layUv2;  // scales: gloss 1, gloss 2; z: the exponent, w: 1 = the gloss on
  vec4 gloss1;  // rgb the constant, w: source (0 constant, 1 map, 2 the colour) + 4 added + 8 x (channel + 1)
  vec4 gloss2;
  vec4 det;     // (Fix 1817) scales of the second picture of each colour (0: none), z of the second relief, w how much of it (-: layer 2)
  vec4 near;    // their channels (-1 rgb); (Fix 1819) z, w: the scales of the grain under the feet of each layer (0: none)
  } spec;

layout(location = 0) in vec3  inNormal;
layout(location = 1) in vec2  inUV;
layout(location = 2) in float inCutoff;
layout(location = 3) in float inFog;
layout(location = 4) in float inAO;
layout(location = 5) in float inWater;
layout(location = 6) in float inBlend;
layout(location = 7) in vec3  inWorld;
layout(location = 8) in float inGhost;   // >= 0: a ghost of that alpha (a screen pattern, no blending)
layout(location = 9) in float inVeg;     // (Fix 1168) 1: a plant of eCVegetation_PS (the alpha dissolve)
layout(location = 10) flat in uint inLights;   // (Fix 1245) the point lights that reach this object (a bit each)
layout(location = 11) in vec3 inTint;          // (Fix 1253) the vertex colour of a plant (its entry's colour; 1: none)
layout(location = 12) in vec4 inLm;            // (Fix 1392) rgb: the baked static light of the vertex, w: 1 = has it

layout(location = 0) out vec4 outColor;

// (Fix 1241) G3_OPAQUE: the variant for the parts without an alpha test (mesh_opaque.frag.sprv). No discard in it, so the
// GPU tests the depth before the shader runs (on Adreno also the coarse LRZ): a pixel hidden by something nearer is not
// shaded. With a discard anywhere in the shader the driver tests late - every layer of the world was shaded in full
#ifdef G3_OPAQUE
layout(early_fragment_tests) in;
#endif

// (Fix 1267) the plants of eCVegetation_PS (grass, small plants) in two passes, as the depth pre-pass of the engines on the
// phones (the grass was ~6 ms of ~10 ms of the GPU, the test of Fix 1264):
//   G3_GRASS_DEPTH: only the alpha test, the depth written, no colour (the pipeline blends Zero/One) - cheap, every layer;
//   G3_GRASS:       the colour, depth test Equal, no discard - each pixel of the grass shaded once, the hidden layers not
//                   at all (early depth test). No relief and no gloss for the plants (not seen on a blade of grass)
#ifdef G3_GRASS
layout(early_fragment_tests) in;
#define DISCARD {}
#else
#define DISCARD discard
#endif

#include "common.glsl"

// (Fix 1810) CalcPhongSpecular of ge_default.fx: P = SpecularPower x 128 (given), 1/(2 pi) P + 1/pi the normalisation
float phongSpecular(vec3 l, vec3 r, float nl, float ne, float p) {
  return clamp((0.1591549 * p + 0.3183098) * pow(max(dot(l, r), 0.00001), p) * nl / max(ne, 0.00001), 0.0, 1.0);
  }
// (Fix 1809) XFX_PS_SPECULAR of a layer of the ground
vec3 layerGloss(vec4 g, vec3 map, vec3 colour) {
  int  w = int(g.w + 0.5), src = w & 3, ch = (w >> 3) - 1;
  if(src == 0)
    return g.rgb;
  vec3 s = src == 2 ? colour : ch < 0 ? map : vec3(map[min(ch, 2)]);
  return (w & 4) != 0 ? s + g.rgb : s * g.rgb;
  }
// (Fix 1811, ours) the crystals that flash in the sun: cells on the ground, twice as large at twice the distance, so a flash
// stays about a pixel. rare: the share of the cells without one
float crystals(vec3 n, vec3 e, float dist, float rare, float sharp) {
  float lv   = max(log2(max(dist, 1.0) / 260.0), 0.0), l0 = floor(lv);
  float sum  = 0.0;
  for(int k = 0; k < 2; ++k) {
    float cell = 0.9 * exp2(l0 + float(k));
    vec2  id   = floor(inWorld.xz / cell);
    vec2  at   = fract(inWorld.xz / cell) - 0.5;
    float s    = (l0 + float(k)) * 31.0;       // (by the size of the cell: the same crystal as it goes over)
    if(hash12(id + s) < rare) continue;
    vec3  f    = vec3(hash12(id + s + 3.1) - 0.5, 0.0, hash12(id + s + 7.7) - 0.5) * 1.5;
    float g    = pow(max(dot(reflect(-e, normalize(n + f)), sunDir), 0.0), sharp);
    sum += g * smoothstep(0.5, 0.2, length(at)) * (k == 0 ? 1.0 - fract(lv) : fract(lv));
    }
  return sum;
  }
// (Fix 1811, ours) the light in the snow: the white of the picture held back so the curve of the HDR leaves the relief in it,
// the hollows darker, the light that goes through the snow softens the edge of the shade, the shade is blue as the sky, and
// single crystals flash in the sun. high: the height of the drift 0..1
vec3 snowLook(vec3 color, vec3 n, float nl, float lit, float snow, float dist, float high) {
  vec3  e     = normalize(scene.camera.xyz - inWorld);
  float soft  = clamp((dot(n, sunDir) + 0.30) / 1.30, 0.0, 1.0) - nl;
  float sunny = nl * lit;
  vec3  snowy = color * mix(vec3(0.58, 0.63, 0.70), vec3(0.86, 0.84, 0.81), smoothstep(0.05, 0.75, sunny)) * mix(0.84, 1.08, high);
  snowy += sunColor * vec3(0.05, 0.08, 0.12) * max(soft, 0.0) * mix(0.3, 1.0, lit);
  float far  = clamp(1.0 - dist / 3000.0, 0.0, 1.0);
  if(far > 0.0 && sunny > 0.02)
    snowy += sunColor * (crystals(n, e, dist, 0.80, 90.0) * 3.0 * far * lit);
  return mix(color, snowy, snow);
  }
// (Fix 1811, ours) the wind on the snow: low ridges across the wind over wide soft drifts, the height in cm
float snowHeight(vec2 p) {
  vec2  q = mat2(0.94, 0.34, -0.34, 0.94) * p;
  float bend = vnoise(q * 0.006) * 5.0;
  float a = vnoise(vec2(q.x * 0.045 + bend, q.y * 0.011));
  return a * a * 3.5 + vnoise(q * 0.0045) * 30.0;
  }

#if !defined(G3_GRASS) && !defined(G3_GRASS_DEPTH)
// (Fix 1837, ours) the sand of the desert. The wind goes along +x of kSandWind * p (src/sandwind.cpp has the same one)
const mat2 kSandWind = mat2(0.94, 0.34, -0.34, 0.94);
vec3 vnoiseD(vec2 p) {                 // vnoise and its slope
  vec2  i = floor(p), f = fract(p);
  vec2  u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);
  float a = hash12(i), b = hash12(i + vec2(1, 0)), c = hash12(i + vec2(0, 1)), d = hash12(i + vec2(1, 1));
  float k = a - b - c + d;
  return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));
  }
// waves across the wind, 'span' cm from crest to crest, their lines bent: the slope of their height (xy), the height itself
// (-1..1, z). Gone where a wave is no longer two pixels wide (px, py: how the place changes over a pixel)
vec3 sandWaves(vec2 p, vec2 px, vec2 py, float span, float steep) {
  vec2  q   = kSandWind * p;
  float k   = 6.2831853 / span;
  vec2  s   = vec2(0.16, 0.11) / span, s2 = vec2(0.45, 0.60) / span;
  vec3  w   = vnoiseD(q * s + span), w2 = vnoiseD(q * s2 + 5.0);      // wide bends, and small ones that break the lines
  vec2  g   = vec2(k, 0.0) + 8.0 * w.yz * s + 2.6 * w2.yz * s2;
  float fw  = abs(dot(g, kSandWind * px)) + abs(dot(g, kSandWind * py));
  float vis = 1.0 - smoothstep(0.8, 2.4, fw);
  if(vis <= 0.0)
    return vec3(0.0);
  float ph  = k * q.x + 8.0 * w.x + 2.6 * w2.x;
  vis *= smoothstep(0.02, 0.60, w2.x);                   // (not equally high along their length)
  float up  = cos(ph) + 0.35 * cos(2.0 * ph + 0.6);      // long towards the wind, short behind the crest
  return vec3((g / k * (up * steep)) * kSandWind, sin(ph)) * vis;
  }
// (Fix 1838, ours) the sand that runs low over the ground with the wind: long thin snakes, in gusts
float sandStream(vec2 p, float wind) {
  vec2  q = kSandWind * p;
  float t = scene.params.x;
  float gust = smoothstep(0.34, 0.72, vnoise(vec2(q.x * 0.0004 - t * 0.27, q.y * 0.0006)));
  if(gust <= 0.0)
    return 0.0;
  float a = q.x * 0.0022 - t * 1.5;                       // 6.8 m a second
  float b = q.y * 0.021 + 2.6 * vnoise(vec2(q.x * 0.0016 - t * 0.35, q.y * 0.003));
  float v = vnoise(vec2(a, b)) * 0.62 + vnoise(vec2(a * 2.3, b * 2.1 + 7.0)) * 0.38;
  return smoothstep(0.50, 0.86, v) * gust * min(wind, 1.5);
  }
// (Fix 1819, ours: the option "Ziemia i skały") a repeated picture read at two shifted places; the patches of each place are
// uneven and go over where the pictures differ least, so the repeat of 2..20 m is not seen from afar (after I. Quilez, "texture
// repetition"). w: 0 the first place alone, 1 the second one alone. Where both are mixed their contrast is kept: the mean of two
// pictures is duller than either by sqrt( w^2 + (1 - w)^2 ). (Fix 1822) only of their brightness: by each colour for itself the
// bands between the patches came out pink in Kap Dun - the mean was the last level of the picture, one texel with a hue off
struct Spot { vec2 a; vec2 b; float w; };
// how bright a picture is as a whole: its level of 4 x 4 texels
float lumaOf(vec3 c) { return dot(c, vec3(0.212, 0.715, 0.072)); }
float meanOf(sampler2D pic, vec2 uv) {
  ivec2 s = textureSize(pic, 0);
  return max(lumaOf(textureLod(pic, uv, max(log2(float(max(s.x, s.y))) - 2.0, 0.0)).rgb), 0.02);
  }
Spot spotOf(vec2 uv, float on) {
  if(on < 0.5)
    return Spot(vec2(0.0), vec2(0.0), 0.0);
  float k = vnoise(uv * 0.6) * 7.0, i = floor(k);
  return Spot(sin(vec2(3.0, 7.0) * i), sin(vec2(3.0, 7.0) * (i + 1.0)), k - i);
  }
vec4 spotted(sampler2D pic, vec2 uv, vec2 dx, vec2 dy, inout Spot s) {
  vec4 a = vec4(0.0), b = vec4(0.0);
  if(s.w < 0.75) a = textureGrad(pic, uv + s.a, dx, dy);
  if(s.w > 0.25) b = textureGrad(pic, uv + s.b, dx, dy);
  if(s.w <= 0.25) { s.w = 0.0; return a; }
  if(s.w >= 0.75) { s.w = 1.0; return b; }
  float edge = 4.0 * (s.w - 0.25) * (0.75 - s.w) * 4.0;
  s.w = smoothstep(0.25, 0.75, s.w - 0.12 * edge * dot(a.rgb - b.rgb, vec3(1.0)));
  vec4  m = mix(a, b, s.w);
  float l = max(lumaOf(m.rgb), 0.01), mean = meanOf(pic, uv);
  m.rgb *= clamp((mean + (l - mean) / length(vec2(s.w, 1.0 - s.w))) / l, 0.5, 1.5);
  return min(m, 1.0);
  }
// the normal in the plane of the picture; DXT5 normal maps keep x in the alpha
vec2 normalXY(vec4 t) { return (t.a < 0.98 ? vec2(t.a, t.g) : t.rg) * 2.0 - 1.0; }
vec2 spottedXY(sampler2D pic, vec2 uv, vec2 dx, vec2 dy, Spot s, float k) {
  vec2 r = vec2(0.0);
  if(s.w < 0.999) r += normalXY(textureGrad(pic, uv + s.a * k, dx, dy)) * (1.0 - s.w);
  if(s.w > 0.001) r += normalXY(textureGrad(pic, uv + s.b * k, dx, dy)) * s.w;
  return r / length(vec2(s.w, 1.0 - s.w));
  }
// (Fix 1817) "( a * b )": the second picture, all of it or one channel
vec3 detailOf(vec3 d, float chan) { return chan < -0.5 ? d : vec3(d[min(int(chan + 0.5), 2)]); }
// (Fix 1819, ours) the grain: the same picture small and turned, its light and dark against its own mean
const mat2 kGrainTurn = mat2(0.8, 0.6, -0.6, 0.8);
float grainOf(sampler2D pic, vec2 uv, vec2 dx, vec2 dy, float f, float mean) {
  vec3 g = textureGrad(pic, kGrainTurn * uv * f, kGrainTurn * dx * f, kGrainTurn * dy * f).rgb;
  return clamp(dot(g, vec3(0.212, 0.715, 0.072)) / mean, 0.5, 1.7);
  }
vec2 grainXY(sampler2D pic, vec2 uv, vec2 dx, vec2 dy, float f) {
  vec2 n = normalXY(textureGrad(pic, kGrainTurn * uv * f, kGrainTurn * dx * f, kGrainTurn * dy * f));
  n = vec2(n.x, -n.y) * kGrainTurn;      // (turned back with the picture; y points down in it)
  return vec2(n.x, -n.y);
  }
#endif

void main() {
#ifndef G3_OPAQUE
  if(inGhost >= 0.0) {
    float gd = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    if(gd > inGhost)
      DISCARD;
    }
#endif
  // Distance zones of the picture (ours): up to the near distance (scene.lightInfo.y, world units = cm, 40 m = 4000) the pictures as
  // set by the options; beyond it a coarser mip level (the bias lightInfo.w) and no relief / shadow / point lights. farK
  // rises 0 -> 1 over +-lightInfo.z around the distance (smoothstep), so nothing jumps at the border. lightInfo.y = 0: off
  float camDist = length(inWorld - scene.camera.xyz);
  float farDist = scene.lightInfo.y;
  float farK    = farDist > 0.0 ? smoothstep(farDist - scene.lightInfo.z, farDist + scene.lightInfo.z, camDist) : 0.0;
  float farBias = farK * abs(scene.lightInfo.w);
  // the eyes (cutoff -1): three mip levels sharper. The iris is a few dozen texels of a large picture; from a few
  // metres on the smaller levels melt it into the white of the eye and the picture around it
  float diffuseBias = inCutoff < 0.0 ? -3.0 : (inCutoff > 2.0 && inCutoff <= 3.0) ? min(-0.75 + max(spec.look.y, 0.0), 0.5) :
                      farBias + ((inCutoff > 1.0 && inCutoff <= 2.0) ? 0.0 : spec.look.y);   // (Fix 1760) not the strands of hair
  bool ground = spec.lay.x > 0.5;
#if !defined(G3_GRASS) && !defined(G3_GRASS_DEPTH)
  // (Fix 1819) scene.feedback.y: the option, 1 = better than the game's
  bool  better = scene.feedback.y > 0.5;
  vec2  uvx = dFdx(inUV), uvy = dFdy(inUV);
  float coarse = exp2(farBias);
  Spot  spot1 = spotOf(inUV, ground && better ? spec.look.z : 0.0), spot2 = Spot(vec2(0.0), vec2(0.0), 0.0);
  float grain = better && max(spec.near.z, spec.near.w) > 0.0 ? 1.0 - smoothstep(450.0, 1500.0, camDist) : 0.0;
  if(grain > 0.0)
    grain *= 0.55 + 0.45 * vnoise(inWorld.xz * 0.011 + inWorld.y * 0.017);   // not the same everywhere
  vec4 tex = ground && better ? spotted(diffuse, inUV, uvx * coarse, uvy * coarse, spot1) : texture(diffuse, inUV, diffuseBias);
  // (Fix 1817) ge_default.fx with a Diffuse "( a * b )" of the material (eCColorSrcCombiner 0x102650c0, type 2)
  if(spec.det.x > 0.0)
    tex.rgb *= detailOf(texture(detailMap1, inUV * spec.det.x, farBias).rgb, spec.near.x);
#else
  vec4 tex = texture(diffuse, inUV, diffuseBias);
#endif
  // (Fix 1387) the colour graph of the material (Engine.dll): a sampler fed by eCTexCoordSrcScroller reads at
  // "( uv + offset )", offset = Direction x Rate x t (t in seconds, frac of the repeat); eCColorSrcBlend "lerp( Color1,
  // Color2, Blend )" of two such layers by the alpha of the vertex colour (the lava of the ore furnace of Nordmar)
  if(spec.layer.x > 2.5) {
    // (Fix 1674) a waterfall (G3_Myrtana_Water_Falls_01_A): two pictures, each by its scale and scroll, the darker of the
    // two (eCColorSrcCombiner type 4 "min( a, b )"; 3: max); their alpha x the alpha of the vertex colour the Opacity
    float t  = scene.params.x;
    vec4  t1 = texture(diffuse,  inUV * spec.illum.xy + fract(spec.scroll.xy * t));
    vec4  t2 = texture(diffuse2, inUV * spec.illum.zw + fract(spec.scroll.zw * t));
    tex = spec.layer.y > 3.5 ? min(t1, t2) : max(t1, t2);
    tex.a *= clamp(inBlend, 0.0, 1.0);
    }
  else if(spec.layer.x > 0.5) {
    float t = scene.params.x;
    tex = texture(diffuse, inUV + fract(spec.scroll.xy * t), diffuseBias);
    if(spec.layer.x > 1.5)
      tex = mix(tex, texture(diffuse, inUV + fract(spec.scroll.zw * t), diffuseBias), clamp(inAO, 0.0, 1.0));
    }
  // (Fix 1809) the ground: each layer by its own scale; the weight of the second one is the alpha of the vertex colour
  float gw = 0.0, snow = 0.0, sand = 0.0, edge = 0.0;   // edge: the same weight without the grains of the pictures
  vec3  colour1 = tex.rgb, colour2 = tex.rgb;
#if !defined(G3_GRASS) && !defined(G3_GRASS_DEPTH)
  if(ground) {
    snow = spec.lay.z;
    if(spec.lay.x > 1.5) {
      vec2 uv2 = inUV * spec.layUv.y;
      if(better) {
        spot2   = spotOf(uv2 + 3.7, spec.look.w);
        colour2 = spotted(diffuse2, uv2, uvx * (coarse * spec.layUv.y), uvy * (coarse * spec.layUv.y), spot2).rgb;
        }
      else
        colour2 = texture(diffuse2, uv2, farBias).rgb;
      if(spec.det.y > 0.0)
        colour2 *= detailOf(texture(detailMap2, inUV * spec.det.y, farBias).rgb, spec.near.y);
      gw       = clamp(inBlend, 0.0, 1.0);
      // (Fix 1811, ours: the game mixes them evenly, a grey haze as wide as a triangle) the one that stands higher comes
      // out of the other: the bright grains and blades of a picture over its mean, the line between them uneven
      float h1 = lumaOf(colour1) / meanOf(diffuse, inUV);
      float h2 = lumaOf(colour2) / meanOf(diffuse2, uv2);
      float un = vnoise(inWorld.xz * 0.004) * 0.6 + vnoise(inWorld.xz * 0.019) * 0.4 - 0.5;
      float mid = 4.0 * gw * (1.0 - gw);
      edge     = smoothstep(0.24, 0.76, gw + mid * un * 0.75);
      gw       = smoothstep(0.24, 0.76, gw + mid * (un * 0.75 + clamp(h2 - h1, -1.0, 1.0) * 0.16));
      tex.rgb  = mix(colour1, colour2, gw);
      snow     = mix(spec.lay.z, spec.lay.w, gw);
      }
    sand = clamp(-snow, 0.0, 1.0);      // (Fix 1837) 1 the smooth sand of the dunes, 0.5 one with waves of its own or trodden
    snow = max(snow, 0.0);
    if(snow > 0.0)                       // the trodden and the leafy snow: only its bright places
      snow *= smoothstep(0.20, 0.38, dot(tex.rgb, vec3(0.212, 0.715, 0.072)));
    }
  else
#endif
  if(inWater > 1.5 && inWater < 2.5 && !ground)   // terrain transition: the second texture by the weight of the vertex
    tex.rgb = mix(tex.rgb, texture(diffuse2, inUV, farBias).rgb, clamp(inBlend, 0.0, 1.0));
#if !defined(G3_GRASS) && !defined(G3_GRASS_DEPTH)
  // (Fix 1819, ours) near the eye a texel of the old pictures is some centimetres of the screen: their own grain once more
  if(grain > 0.0) {
    float k1 = 1.0, k2 = 1.0;
    if(spec.near.z > 0.0 && gw < 0.97)
      k1 = grainOf(diffuse, inUV, uvx, uvy, spec.near.z, meanOf(diffuse, inUV));
    if(spec.near.w > 0.0 && gw > 0.03)
      k2 = grainOf(diffuse2, inUV, uvx, uvy, spec.near.w, meanOf(diffuse2, inUV));
    tex.rgb *= mix(1.0, mix(k1, k2, gw), 0.55 * grain);
    }
#endif
  if(inWater > 5.2 && inWater < 5.4) {
    // (Fix 1674) the waterfall: BlendMode 7 = the picture in its light x the Opacity, added (SetShaderRenderStates
    // 0x1023d0e0: source SRCALPHA, destination ONE). The game adds it before the curves of IP_HDRI.fx, the port draws on
    // what has gone through them: for 1 - exp(-E c) the sum of two lights is a + b - a b, which the alpha blending gives with
    // the strongest channel as the alpha (a plain sum came out white)
    vec3  fn = normalize(inNormal);
    if(dot(fn, scene.camera.xyz - inWorld) < 0.0) fn = -fn;
    // (Fix 1696) 5.35: the magic barrier with DisableLighting - the picture is its own light
    vec3  w  = inWater > 5.325 ? tex.rgb : tex.rgb * (hemisphere(fn) + sunColor * (max(dot(fn, sunDir), 0.0) * sunShadow(inWorld, fn)));
    w = feedbackGray(gammaRamp(toneMapFrag(w * (tex.a * (1.0 - fogAt(inFog))))));
    float m = max(w.r, max(w.g, w.b));
    outColor = vec4(w / max(m, 0.001), m);
    return;
    }
  if(inWater > 6.5)
    tex.a = max(tex.r, max(tex.g, tex.b));   // blended by brightness (a picture without alpha: cobwebs)
  else if(inWater > 5.5) {
    // added light (BlendMode 7 of the material: waterfalls, crystals, the magic barrier): the picture as light,
    // weaker in the fog
    outColor = vec4(tex.rgb * tex.a * (1.0 - fogAt(inFog)), 1.0);
    return;
    }
#ifndef G3_OPAQUE
  if(inCutoff > 2.0 && inCutoff <= 3.0) {
    // the eye openings of a face (cutoff + 2): the alpha of the full picture (at most one mip level down). Smaller
    // levels average the light, transparent texels of the openings into the skin around them, and the lift of the
    // leaves closed the openings with light patches: white eyes from a few metres on
    float lod = textureQueryLod(diffuse, inUV).x;
    if(textureLod(diffuse, inUV, min(lod, 1.0)).a < inCutoff - 2.0)
      DISCARD;
    }
  else if(inCutoff > 1.0 && inCutoff <= 2.0) {
    // hair, beards, lashes (cutoff + 1): the transparent texels are light, not black, so no lift of the alpha in
    // the distance and no undoing of a black fringe (both turned the lashes into white patches over the eyes)
    if(tex.a < inCutoff - 1.0)
      DISCARD;
    }
  else if(inCutoff > 0.0 && (inCutoff <= 1.0 || inCutoff > 3.0)) {
    // (Fix 1254) cutoff + 3: the transparent texels of the picture are coloured, not black - no division by the alpha
    const bool  colouredFringe = inCutoff > 3.0;
    const float cutoff0 = colouredFringe ? inCutoff - 3.0 : inCutoff;
    // leaves, fences and other cut-out cards right before the camera (it has no collision with them: plants are
    // not solid) thin out in a pattern of the screen and are gone under 60 cm, so a bush between the camera and the
    // hero does not fill the picture - ours, how the game handles it is not read
    if(camDist < 170.0) {
      float fade = 1.0 - smoothstep(60.0, 170.0, camDist);
      float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
      if(dither < fade)
        DISCARD;
      }
    // smaller mip levels average the alpha away: leaves and fences would thin out in the distance
    float lod = textureQueryLod(diffuse, inUV).x;
    // (a mild lift only: too much turns the dark fringes of grass blades into black strokes)
    // (Fix 1113) the leaves of a tree fading out before the next level of detail drops them: the alpha test rises with
    // the weight (as RenderLeafs of the engine: each level with its own alpha test)
    float cut = cutoff0;
    // (Fix 1168) the plants fade out as XFX_VEGETATION_ALPHADISOLVE of the game: eCShaderVegetation::
    // OnNotifyPropertyValueChangedExitEx (Engine.dll 0x10249c70) with d = AlphaDisolveEnd - AlphaDisolveStart (ViewRange -
    // FadeOutStart) and ext = d x AlphaReference / 255 hands the shader END = ViewRange + ext and 1 / (d + ext); the alpha
    // x saturate((END - distance) x 1/(d + ext)) then goes through the alpha test [zgad: that formula of
    // ge_vegetation.fx and the distance to the camera - the text of the shader not read]
    // (Fix 1268) the thinning with the distance: the plant that goes fades by its alpha (inVeg 1 + the part gone)
    if(inVeg > 1.0)
      tex.a *= clamp(2.0 - inVeg, 0.0, 1.0);
    if(inVeg > 0.5 && scene.fog.w > 0.0) {
      float vd  = max(scene.fog.w - scene.fog.z, 1.0);
      float ext = vd * clamp(cutoff0, 0.0, 1.0);
      tex.a *= clamp((scene.fog.w + ext - camDist) / (vd + ext), 0.0, 1.0);
      }
    if(inWater > 3.5 && inWater < 4.5 && inBlend > 0.0) {
      if(inBlend >= 0.999) DISCARD;
      cut = mix(cutoff0, 1.0, inBlend);
      }
    if(tex.a * (1.0 + clamp(lod + farBias, 0.0, 4.0) * 0.12) < cut)
      DISCARD;
    // the transparent texels of these textures are black: at the edges filtering mixes black into the colour,
    // which gave dark strokes along grass blades; undo that mix
    if(!colouredFringe)
      tex.rgb = clamp(tex.rgb / max(tex.a, 0.3), 0.0, 1.0);
    }
#endif
#ifdef G3_GRASS_DEPTH
  outColor = vec4(0.0);   // the depth only (blended Zero / One: the colour stays)
  return;
#endif
  // (Fix 1253) the plants of eCVegetation_PS: the picture x the colour of their entry (the vertex colour of the game's
  // vegetation geometry) [zgad: diffuse x vertex colour - the text of ge_vegetation.fx not read]
  tex.rgb *= inTint;
#ifndef G3_GRASS
  // (Fix 1656, ours: the game has no such effect) a body out of the water (mesh_skin.vert: w < 0): below the line of the
  // water, its edge uneven, the cloth and the skin darker, and a shine of the sky and the sun further down
  float wet = 0.0;
  if(inLm.w < 0.0) {
    float edge = inLm.x + 3.0 * sin(inUV.x * 41.0) + 2.0 * sin(inUV.y * 67.0 + inUV.x * 23.0);
    wet = clamp(-inLm.w, 0.0, 1.0) * (1.0 - smoothstep(inLm.y - 6.0, inLm.y + 8.0, edge));
    tex.rgb *= mix(1.0, 0.52, wet);
    }
#endif
  vec3  n     = normalize(inNormal);
  vec3  nGeo  = n;        // the normal of the surface (before the relief)
  bool  relief = false;   // a real normal map was applied (the flat one is 1 x 1)
  float cavity = 1.0;     // the relief also in the shade: where the normal map leans away, darker
  // the normal map of the game (no tangents in our vertices: the frame comes from the derivatives of the position
  // and of the texture coordinates). DXT5 normal maps keep x in the alpha; DirectX y points down the picture
#ifndef G3_GRASS
  if(inCutoff >= 0.0 && inWater < 2.5) {
    // the derivatives before the branch on farK (they are not defined in a branch the quad does not take together),
    // the normal map by textureGrad for the same reason
    vec3  dp1 = dFdx(inWorld), dp2 = dFdy(inWorld);
    vec2  du1 = dFdx(inUV),    du2 = dFdy(inUV);
    if(farK < 1.0) {       // the far zone: no relief (neither the fetch nor the frame of the surface)
      float nk = exp2(spec.look.y) * (ground ? spec.layUv.z : 1.0);   // (Fix 1760) the relief of a person as sharp as its picture
      vec4  nm = textureGrad(normalMap, ground ? inUV * spec.layUv.z : inUV, du1 * nk, du2 * nk);
      // Explicit DXT5 actor maps carry X in alpha even where that channel is close to 1.
      vec2  xy = (inWater < -0.5 || nm.a < 0.98 ? vec2(nm.a, nm.g) : nm.rg) * 2.0 - 1.0;
#ifndef G3_GRASS_DEPTH
      if(ground) {
        if(better && spec.look.z > 0.5)
          xy = spottedXY(normalMap, inUV * spec.layUv.z, du1 * spec.layUv.z, du2 * spec.layUv.z, spot1, spec.layUv.z);
        // (Fix 1818) lerp( relief, second relief, constant ) of a layer
        vec2 xyB = spec.det.z > 0.0 ? normalXY(textureGrad(normalMapB, inUV * spec.det.z, du1 * spec.det.z, du2 * spec.det.z)) : vec2(0.0);
        if(spec.det.z > 0.0 && spec.det.w > 0.0)
          xy = mix(xy, xyB, spec.det.w);
        // (Fix 1809) the relief of both layers, mixed as their colours (eCColorSrcBlend of Normal)
        if(spec.lay.x > 1.5) {
          float k2 = spec.layUv.w;
          vec2  n2 = better ? spottedXY(normalMap2, inUV * k2, du1 * k2, du2 * k2, spot2, k2 / spec.layUv.y) :
                              normalXY(textureGrad(normalMap2, inUV * k2, du1 * k2, du2 * k2));
          if(spec.det.z > 0.0 && spec.det.w < 0.0)
            n2 = mix(n2, xyB, -spec.det.w);
          xy = mix(xy, n2, gw);
          }
        }
      if(grain > 0.0) {                 // (Fix 1819, ours) the relief of the grain
        vec2 gr = vec2(0.0);
        if(spec.near.z > 0.0 && gw < 0.97) gr += grainXY(normalMap, inUV, du1, du2, spec.near.z) * (1.0 - gw);
        if(spec.near.w > 0.0 && gw > 0.03) gr += grainXY(normalMap2, inUV, du1, du2, spec.near.w) * gw;
        xy += gr * (0.45 * grain * (1.0 - 0.6 * min(length(xy), 1.0)));
        xy *= min(1.0, 0.9 / max(length(xy), 1e-4));
        }
#endif
      xy.y = -xy.y;
      vec3  tn = vec3(xy * 1.6, sqrt(max(0.0, 1.0 - dot(xy, xy))));
      vec3  p2  = cross(dp2, n), p1 = cross(n, dp1);
      vec3  T   = p2 * du1.x + p1 * du2.x;
      vec3  B   = p2 * du1.y + p1 * du2.y;
      float m   = max(dot(T, T), dot(B, B));
      if(m > 1e-12) {
        vec3 ng = n;
        vec3 nr = normalize(mat3(T * inversesqrt(m), B * inversesqrt(m), n) * tn);
        n = normalize(mix(nr, ng, farK));
        relief = textureSize(normalMap, 0).x > 1;
        float c = clamp(dot(nr, ng), 0.0, 1.0);
        cavity = mix(1.0, mix(1.0, c * c, 0.7), 1.0 - farK);
        }
      }
    }
#endif
#ifndef G3_GRASS
  float drift = 0.5;
  // (Fix 1811, ours) the snow: the drifts and the ridges of the wind, and a soft lip where it ends on the grass or the rock
  if(snow > 0.01 && farK < 1.0) {
    vec2  sp = inWorld.xz;
    float nearK = (1.0 - farK) * snow;
    float e  = 3.0 + camDist * 0.004;
    float h0 = snowHeight(sp);
    vec2  gr = vec2(snowHeight(sp + vec2(e, 0.0)) - h0, snowHeight(sp + vec2(0.0, e)) - h0) / e;
    drift = mix(0.5, clamp(h0 / 30.0, 0.0, 1.0), nearK);
    n = normalize(n - vec3(gr.x, 0.0, gr.y) * nearK);
    if(spec.lay.x > 1.5 && camDist < 2500.0) {
      vec3  dx = dFdx(inWorld), dy = dFdy(inWorld);
      vec3  r1 = cross(dy, nGeo), r2 = cross(nGeo, dx);
      float det = dot(dx, r1);
      float lip = (spec.lay.w > spec.lay.z ? edge : 1.0 - edge) * 9.0;     // 9 cm deep
      vec3  up  = (dFdx(lip) * r1 + dFdy(lip) * r2) * (sign(det) / max(abs(det), 1e-6));
      up *= min(1.0, 1.2 / max(length(up), 1e-6));                     // (the edge of a triangle: no wild slopes)
      n = normalize(n - up * nearK * (1.0 - camDist / 2500.0));
      }
    }
#endif
#if !defined(G3_GRASS) && !defined(G3_GRASS_DEPTH)
  // (Fix 1837, ours) the sand of the desert: small ripples under the feet, longer waves over them, wide forms farther away.
  // (Fix 1836) The low detail world behind (inLights bit 17) has no relief of its own: the same forms, large, where it is sand
  float desert  = scene.feedback.z;
  bool  farLand = (inLights & 0x20000u) != 0u;
  float ripple  = 0.0;
  if(desert > 0.0 && (ground || farLand)) {
    vec2  px = dFdx(inWorld.xz), py = dFdy(inWorld.xz);
    vec2  sp = inWorld.xz;
    float flatK = smoothstep(0.55, 0.85, nGeo.y) * desert;
    vec3  w = vec3(0.0);
    if(farLand) {
      float warm = smoothstep(0.10, 0.30, (tex.r - tex.b) / max(tex.r, 0.01));
      w = (sandWaves(sp, px, py, 2600.0, 0.16) + sandWaves(sp + 900.0, px, py, 9000.0, 0.24)) * warm;
      }
    else if(sand > 0.01) {
      float fine  = smoothstep(0.55, 0.95, sand);
      float patch_ = 0.30 + 0.70 * smoothstep(0.25, 0.65, vnoise(sp * 0.0031));
      w = sandWaves(sp, px, py, 2600.0, 0.10) * min(sand * 2.0, 1.0);
      if(fine > 0.0 && camDist < 6000.0) {
        vec3 r = sandWaves(sp, px, py, 12.0, 0.27) * patch_ + sandWaves(sp + 50.0, px, py, 41.0, 0.085) * (1.15 - patch_);
        ripple = r.z * fine * flatK;
        w += (r + sandWaves(sp + 90.0, px, py, 190.0, 0.045)) * fine;
        }
      }
    n = normalize(n - vec3(w.x, 0.0, w.y) * flatK);
    }
#endif
  // ge_default.fx PS: the hemisphere (SH) x the vertex AO x VDAScale(N.E) = 0.75 + 0.25 N.E; the sun x N.L x the
  // shadow scaled by vecShadowDensity (x density, y 1 - density); the point lights; texture x the sum; fog; then the
  // HDR picture of IP_HDRI.fx
  float nl     = max(dot(n, sunDir), 0.0);
  float ne     = max(dot(n, normalize(scene.camera.xyz - inWorld)), 0.0);
  float shadow = farK < 1.0 ? mix(sunShadow(inWorld, n), 1.0, farK) : 1.0;   // beyond the zone: no shadow lookups
  float dens   = clamp(scene.backLight.w, 0.0, 1.0);
  float lit    = max(0.0, shadow * dens + (1.0 - dens));
  // (Fix 1159) ge_default.fx: with a normal map the shadow x saturate(4 N.L), (Fix 1810) N the normal of the relief itself
  // (fNDotL of CalcDirLight), not of the surface under it
  if(relief)
    lit *= clamp(4.0 * nl, 0.0, 1.0);
  // (Fix 1392) a vertex lightmap (XFX_VERTEXLIGHTMAP): its static light in place of the static point lights of the object
  // (XFX_INSTANCELIGHTMAP, the negative radii of pointLights): ge_default.fx colDiffuse = vSpec.rgb, then the ambient,
  // the sun and the dynamic lights
  bool  baked  = inLm.w > 0.5;
  vec3  light  = hemisphere(n) * (inAO * (ne * 0.25 + 0.75)) + sunColor * (nl * lit) + (farK < 1.0 ? pointLights(inWorld, n, inLights, baked) * (1.0 - farK) : vec3(0.0));
  if(baked)
    light += inLm.rgb;
  // (Fix 1391) XFX_PS_RIMLIGHT of ge_default.fx, defined for every eCShaderDefault / eCShaderSkin (GetDeclarations
  // 0x10242cb0, 0x10254b80); bRimLightSkin is 0 but for a skin with EnableRimLighting and its own colour (Fix 1759, below):
  // diffuse light += (clamp(light, 0, 0.5) x start + end) x smoothstep(start, end, 1 - N.E) x intensity - after the
  // sun and the point lights, before the light is put on the picture
  // (Fix 1759) bRimLightSkin 1 (eCShaderSkin with EnableRimLighting, 0x10255b60): light += light x RimColor x (1 - N.E)^RimPower x 5
  if(spec.rim.w > 0.0)
    light += light * spec.rim.rgb * (pow(1.0 - min(ne, 1.0), spec.rim.w) * 5.0);
  else if(scene.rim.w > 0.5)
    light += (clamp(light, 0.0, 0.5) * scene.rim.x + scene.rim.y) * (smoothstep(scene.rim.x, scene.rim.y, 1.0 - ne) * scene.rim.z);
  vec3  color  = tex.rgb * light;
#ifndef G3_GRASS
  // (Fix 1809) the SelfIllumination of the ground: the gloss map of the snow, added as it is - what makes its snow bright
  vec3  map1 = vec3(0.0), map2 = vec3(0.0);
  if(ground) {
    bool gl = spec.layUv2.w > 0.5 && farK < 1.0;
    if(gl || (spec.lay.y > 0.5 && mod(spec.lay.y, 2.0) > 0.5))
      map1 = texture(specMap, inUV * spec.layUv2.x, farBias).rgb;
    if(spec.lay.x > 1.5 && (gl || (spec.lay.y > 0.5 && mod(spec.lay.y, 2.0) < 0.5)))
      map2 = texture(specMap2, inUV * spec.layUv2.y, farBias).rgb;
    if(spec.lay.y > 0.5)
      color += (mod(spec.lay.y, 2.0) > 0.5 ? map1 : map2) * (spec.lay.y > 2.5 ? gw : 1.0);
    }
#endif
  // (Fix 1387) XFX_PS_SELFILLUMINATION (eCShaderDefault::GetDeclarations 0x10242cb0): the source of the material (the lava:
  // the diffuse x (vertex alpha + 0.196), eCColorSrcCombiner Multiply of an Add) added to the lit colour, not lit.
  // (Fix 1388) so ge_default.fx: added to the colour after the light and the gloss (not in the additional pass of the
  // lights), before the fog - the order here (before our gloss) gives the same sum
  if(spec.layer.z > 0.5)
    color += tex.rgb * (spec.illum.w * clamp(inAO, 0.0, 1.0) + spec.illum.rgb);
  // (Fix 1429) the SelfIllumination of the reflection (eCColorSrcCubeSampler x the specular map: the soup of the cauldron,
  // gold, statues): the port has no cube picture of the game - the sky light (hemisphere) in the mirrored direction x
  // the map [zgad]
  if(spec.layer.w > 0.5) {
    vec3  ev = normalize(scene.camera.xyz - inWorld);
    vec4  em = texture(specMap, inUV, farBias);
    bool  cube = spec.layer.w > 9.5;
    float ch = spec.layer.w - (cube ? 12.0 : 2.0);
    vec3  mk = ch < -0.5 ? em.rgb : vec3(em[int(ch + 0.5)]);
    vec3  rd = reflect(-ev, n);
    // (Fix 1432) the cube picture of the game (eCColorSrcCubeSampler) by the mirrored direction; without it the sky light
    vec3  env = hemisphere(rd);
    if(cube) {
      vec2 ll = vec2(atan(rd.x, rd.z) * 0.15915494 + 0.5, acos(clamp(rd.y, -1.0, 1.0)) * 0.31830989);
      env = textureLod(envMap, ll, 0.0).rgb;
      }
    color += env * mk;
    }
  // (Fix 1159) the gloss (XFX_SPECULAR, CalcPhongSpecular of the game's shader): the colour of the material (its map or
  // a constant) x the specular colour of the sun (eCDirectionalLight_PS SpecularColor = LightSpecularColor of the
  // weather, scene.sunSpec) x (R.E)^exponent, R the light mirrored on the normal, in the light and the shadow of the
  // sun. Phong by the name of the function; the shader text was not at hand - see DoIT.md. Not in the far zone.
#ifndef G3_GRASS
  if(spec.color.w > 0.5 && farK < 1.0 && nl > 0.0) {
    vec3  sc  = spec.color.rgb;
    float pw  = spec.power.x;
    if(spec.power.y > -1.5 || spec.power.z > -0.5) {
      vec4 sm = texture(specMap, inUV, farBias);
      if(spec.power.y > -1.5)
        sc *= spec.power.y < -0.5 ? sm.rgb : vec3(sm[int(spec.power.y)]);
      if(spec.look.x > 0.5)          // (Fix 1758) the picture x itself (its alpha)
        sc *= spec.look.x < 1.5 ? sm.rgb : vec3(sm[int(spec.look.x) - 2]);
      if(spec.power.z > -0.5)
        pw = max(1.0, sm[int(spec.power.z)] * spec.power.w);
      }
    vec3  e  = normalize(scene.camera.xyz - inWorld);
    color += sc * scene.sunSpec.rgb * (phongSpecular(sunDir, reflect(-e, n), nl, ne, pw) * lit * (1.0 - farK));
    }
  // (Fix 1809) the gloss of the ground, of both layers
  if(ground && spec.layUv2.w > 0.5 && farK < 1.0 && nl > 0.0) {
    vec3  e  = normalize(scene.camera.xyz - inWorld);
    vec3  sc = layerGloss(spec.gloss1, map1, colour1);
    if(spec.lay.x > 1.5)
      sc = mix(sc, layerGloss(spec.gloss2, map2, colour2), gw);
    // (Fix 1814, ours) the game's term as it is stood at its limit (1) over a third of a slope and the curve of the picture made
    // blank white patches of the snow and the rocks: held back, most in the snow, which has its own crystals
    vec3  gl = sc * scene.sunSpec.rgb * (phongSpecular(sunDir, reflect(-e, n), nl, ne, spec.layUv2.z) * lit * (1.0 - farK));
    gl *= mix(0.40, 0.12, snow);
    color += gl / (1.0 + 1.5 * max(gl.r, max(gl.g, gl.b)));
    }
  if(snow > 0.01)
    color = snowLook(color, n, nl, lit, snow, camDist, drift);
#ifndef G3_GRASS_DEPTH
  // (Fix 1837, 1838, ours) the sand: lighter on the crests of the ripples, grains that flash in the sun, the sand in the wind
  if(ground && desert > 0.0) {
    color *= 1.0 + 0.07 * ripple;
    float flash = sand * desert * clamp(1.0 - camDist / 2200.0, 0.0, 1.0) * (1.0 - scene.sunSpec.w);
    if(flash > 0.0 && nl * lit > 0.05)
      color += sunColor * vec3(1.0, 0.90, 0.70) * (crystals(n, normalize(scene.camera.xyz - inWorld), camDist, 0.91, 120.0) * 1.5 * flash * lit);
    float wind = scene.feedback.w * desert * smoothstep(0.45, 0.80, nGeo.y) * (1.0 - smoothstep(4000.0, 12000.0, camDist));
    if(wind > 0.01) {
      float veil = sandStream(inWorld.xz, wind) * (0.35 + 0.65 * min(sand * 2.0, 1.0));
      vec3  air  = vec3(0.76, 0.57, 0.35) * (hemisphere(vec3(0.0, 1.0, 0.0)) + sunColor * (max(sunDir.y, 0.25) * lit * (0.25 + 0.75 * smoothstep(0.0, 0.25, dot(nGeo, sunDir)))));
      color = mix(color, air, clamp(veil * 0.42, 0.0, 0.65));
      }
    }
#endif
  // (Fix 1656, 1665) the film of water, ours: the sky by the angle (Fresnel), the sun as a glint - the first version again,
  // the user's choice (1661 and 1664, without the reflection at the edges, were hardly seen), the sky with a third of its colour
  // (Fix 1678) none on what is under the water now: no film of water there, and the sky it mirrored came out as white legs
  // through the surface
  wet *= smoothstep(-1.0, 6.0, inLm.z);
  if(wet > 0.01) {
    vec3  we  = normalize(scene.camera.xyz - inWorld);
    float wf  = 0.03 + 0.40 * pow(1.0 - max(dot(n, we), 0.0), 4.0);
    vec3  sky = hemisphere(reflect(-we, n));
    color += mix(vec3(dot(sky, vec3(0.212, 0.715, 0.072))), sky, 0.35) * (wf * wet);
    if(nl > 0.0)
      color += sunColor * (0.35 * wet * lit * pow(max(dot(reflect(-sunDir, n), we), 0.0), 40.0));
    }
#endif
#if !defined(G3_GRASS) && !defined(G3_GRASS_DEPTH)
  color = withFog(color, inWorld, inFog, ground || farLand ? 1.0 : 0.35);   // (Fix 1168) FogColor of the weather, FogStart..FogEnd; (Fix 1836) the desert
#else
  color = withFog(color, inWorld, inFog, 0.0);
#endif
  color = toneMapFrag(color);
  color = gammaRamp(color);   // the options Jasność / Kontrast
  if(scene.lightInfo.w < 0.0)   // the option Podgląd: the far zone tinted (magenta), the border band half
    color = mix(color, vec3(1.0, 0.0, 1.0), 0.45 * farK);
  // alpha blended (BlendMode 2 of the material: cobwebs, flags): the alpha of the picture
  outColor = vec4(feedbackGray(color), (inWater > 4.5 && inWater < 5.5) || inWater > 6.5 ? tex.a : 1.0);   // (Fix 1410)
  }
