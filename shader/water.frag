#version 450
#extension GL_GOOGLE_include_directive : enable

// Water, as ge_water.fx of the game (Fix 1675): drawn after everything else, in its own pass, over the depth of the scene
// (binding 4). Its materials: eCShaderWater (src/g3/assets.h MaterialInfo::Water). What is not the game's: the waves, the foam
// and the deep blue of the sea (Fix 1673, the user's wish); and two things the port does in another way - the bottom is not
// bent by the waves (XFX_PS_DISTORTION reads a copy of the picture), and as the picture is already through the curves of
// IP_HDRI.fx when the water comes, the part of the bottom that shines through is worked out for an average ground
layout(binding = 0)  uniform sampler2D pic0;       // StaticBump: lerp( picture, picture, weight )
layout(binding = 1)  uniform sampler2D pic1;
layout(binding = 8)  uniform sampler2D pic2;       // FlowingBump
layout(binding = 11) uniform sampler2D pic3;
layout(binding = 4)  uniform sampler2D sceneDepth;
layout(binding = 9, std140) uniform WaterMat {     // WaterUbo of src/world.h
  vec4 look;      // x FresnelConstant, y ShoreFadingScale, z DepthScale, w 1 = the sea
  vec4 refl;      // rgb ReflectionColor, w 1 = the bottom seen through it
  vec4 absorb;    // rgb 1 / half life, w 1 = the shore faded
  vec4 diffuse;   // the constant of Diffuse
  vec4 spec;      // the constant of Specular, w SpecularPower
  vec4 blend;     // x, y the weight of the second picture; z, w 1 = it has StaticBump, FlowingBump
  vec4 tex[16];   // four of each picture: the matrix; its offset and the scroll; the oscillator (amplitude, rate); phase, as a factor
  vec4 kind;      // + 1 x y in rg (else ag), + 2 by the second uv, + 4 laid on the world
  } mat;

layout(location = 0) in vec3  inNormal;     // xy: the second texture coordinates (shader/mesh.vert)
layout(location = 1) in vec2  inUV;
layout(location = 2) in float inCutoff;
layout(location = 3) in float inFog;        // the view depth
layout(location = 4) in float inAO;
layout(location = 5) in float inWater;
layout(location = 6) in float inBlend;      // the alpha of the vertex colour: 0 FlowingBump .. 1 StaticBump
layout(location = 7) in vec3  inWorld;

layout(location = 0) out vec4 outColor;     // premultiplied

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

// the texture coordinates of picture i (eCTexCoordSrcScale, -Rotator, -Oscillator SetTime 0x1025d4d0, -Scroller)
vec2 coords(int i, vec2 uv0, vec2 uv1, vec2 world, float t) {
  float kind = mat.kind[i];
  vec2  uv   = kind > 3.5 ? world : mod(kind, 4.0) > 1.5 ? uv1 : uv0;
  vec4  m = mat.tex[i * 4], o = mat.tex[i * 4 + 1], w = mat.tex[i * 4 + 2], q = mat.tex[i * 4 + 3];
  uv = uv.x * m.xy + uv.y * m.zw + o.xy;
  vec2 s = sin(6.2831853 * (fract(w.zw * t) + q.xy)) * w.xy;
  return mix(uv + s, uv * (1.0 + s), q.zw) + fract(o.zw * t);
  }

// ( bump - 0.5 ) * 2: x in the alpha, y in the green
vec2 bumpOf(vec4 c, float kind) { return (mod(kind, 2.0) > 0.5 ? c.rg : c.ag) * 2.0 - 1.0; }

// the picture as the port has it on the screen (the curves of IP_HDRI.fx and of the options)
vec3 curve(vec3 c) { return gammaRamp(toneMapFrag(c)); }

// (Fix 1682, ours) the grain of the foam, 0..1: three layers of noise, each turned; those finer than a few pixels left out
float froth(vec2 p, float foot) {
  const mat2 r = mat2(1.9, 1.5, -1.5, 1.9);
  float v = vnoise(p) * 0.44;
  p = r * p + 5.3;
  v += mix(0.5, vnoise(p), clamp(1.6 - foot * 6.0, 0.0, 1.0)) * 0.32;
  p = r * p + 9.1;
  v += mix(0.5, vnoise(p), clamp(1.6 - foot * 14.0, 0.0, 1.0)) * 0.24;
  return v;
  }

void main() {
  // the frame of the surface from its texture coordinates (the game: the normal and the tangents of the mesh); before any
  // branch, for the derivatives
  vec3  dp1 = dFdx(inWorld), dp2 = dFdy(inWorld);
  vec2  du1 = dFdx(inUV),    du2 = dFdy(inUV);
  vec2  suv = gl_FragCoord.xy / vec2(textureSize(sceneDepth, 0));
  float dS  = textureLod(sceneDepth, suv, 0.0).r;
  float dW  = gl_FragCoord.z;

  float t    = scene.params.x;
  vec3  toE  = scene.camera.xyz - inWorld;
  float dist = length(toE);
  vec3  v    = toE / dist;
  bool  sea  = mat.look.w > 0.5;
  vec3  N    = cross(dp1, dp2);
  N = dot(N, N) > 1e-12 ? normalize(N) : vec3(0.0, 1.0, 0.0);
  if(N.y < 0.0) N = -N;
  vec3  p2 = cross(dp2, N), p1 = cross(N, dp1);
  vec3  Tu = p2 * du1.x + p1 * du2.x;
  vec3  Bv = p2 * du1.y + p1 * du2.y;
  float mm = max(dot(Tu, Tu), dot(Bv, Bv));
  vec3  Tn = mm > 1e-20 ? Tu * inversesqrt(mm) : vec3(1.0, 0.0, 0.0);
  vec3  Bn = mm > 1e-20 ? Bv * inversesqrt(mm) : vec3(0.0, 0.0, 1.0);

  if(mat.kind.x > 3.5) { Tn = vec3(1.0, 0.0, 0.0); Bn = vec3(0.0, 0.0, 1.0); }      // (Fix 1677) laid on the world

  // the bump maps of the game
  vec2  wuv = inWorld.xz / 500.0;
  float va  = clamp(inBlend, 0.0, 1.0);
  vec2  st  = vec2(0.0), fl = vec2(0.0);
  vec4  c0 = texture(pic0, coords(0, inUV, inNormal.xy, wuv, t));
  vec4  c1 = texture(pic1, coords(1, inUV, inNormal.xy, wuv, t));
  vec4  c2 = texture(pic2, coords(2, inUV, inNormal.xy, wuv, t));
  vec4  c3 = texture(pic3, coords(3, inUV, inNormal.xy, wuv, t));
  if(mat.blend.z > 0.5) st = mix(bumpOf(c0, mat.kind.x), bumpOf(c1, mat.kind.y), mat.blend.x);
  if(mat.blend.w > 0.5) fl = mix(bumpOf(c2, mat.kind.z), bumpOf(c3, mat.kind.w), mat.blend.y);
  vec2  nb  = mat.blend.z > 0.5 && mat.blend.w > 0.5 ? mix(fl, st, va) : mat.blend.z > 0.5 ? st : fl;
  float nz  = sqrt(max(1.0 - dot(nb, nb), 0.0));

  if(dS > dW)
    discard;                            // something solid in front of the water (reversed depth: bigger = nearer)

  // the way of the view to what is behind the water (cm along the view)
  float zW     = linearDepth(dW);
  float along  = dist / max(zW, 1.0);
  float ground = dS <= 0.0 ? 1e6 : linearDepth(dS) * along;
  float depth  = max(ground - dist, 0.0) * clamp(v.y, 0.05, 1.0);      // how deep it is there, about (cm)
  float foot   = dist * 0.0011 / max(v.y, 0.07);                       // a pixel on the water (cm)

  // (Fix 1673, ours) the waves of the sea. The picture is taken where the view meets them (the sheet of the game is
  // their highest place): the crests cover the troughs behind them. Calm at the shore and round the swimming hero
  vec3  P = inWorld;
  float tall = 0.0, top = 0.0;
  vec2  slope = vec2(0.0);
  if(sea) {
    vec2  hd   = inWorld.xz - scene.sea.yz;
    float calm = scene.sea.w > 0.5 ? smoothstep(220.0, 1100.0, length(hd)) : 1.0;
    float sets = 0.55 + 0.75 * vnoise(inWorld.xz / 5200.0 + t * 0.013);         // higher and lower ones by turns
    float H    = scene.sea.x * sets * calm * smoothstep(30.0, 650.0, depth);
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
    vec3 w = waves(P.xz, t, 8, foot);
    slope  = w.yz * max(H, 7.0);
    top    = w.x;
    tall   = clamp(H / 60.0, 0.0, 1.0);
    N = normalize(vec3(-slope.x, 1.0, -slope.y));
    }

  vec3  n  = normalize(Tn * nb.x - Bn * nb.y + N * max(nz, 0.05));
  // ge_water.fx: how much water the view goes through, 0..1: the difference of the view depths x 0.0001 x DepthScale (CalcDepthOutput
  // is the view depth / ( far - near ), SetDepthOutputOffset; the 1 / vecFogAndDepthOffset.z takes that out again)
  float thick = max(ground - dist, 0.0) / along;
  float local = clamp(thick * 0.0001 * mat.look.z, 0.0, 1.0);
  float a     = mat.absorb.w > 0.5 ? clamp(sqrt(local * mat.look.y), 0.0, 1.0) : 1.0;      // XFX_SHOREFADING
  vec3  dim   = clamp(exp(-local * mat.absorb.rgb), 0.0, 1.0);                             // vecDepthDimmer
  float ci    = 1.0 - clamp(dot(v, n), 0.0, 1.0);                                          // CalcFresnelReflection
  float F     = ci * ci * ci * ci * ci * (1.0 - mat.look.x) + mat.look.x;
  vec3  r     = reflect(-v, n);
  r.y = abs(r.y) + 0.02;                                                                   // (the cube of the sky has nothing below)
  vec3  sky   = mix(skyColor, scene.zenith.rgb, pow(clamp(normalize(r).y, 0.0, 1.0), 0.55)) * mat.refl.rgb;
  float Da    = mat.diffuse.a;
  vec3  dif   = mat.diffuse.rgb * sunColor * (max(dot(sunDir, n), 0.0) * 0.5);
  // lerp( lerp( bottom x dimmer, reflection, fresnel ), diffuse, its alpha )
  vec3  through = mat.refl.w > 0.5 ? dim * ((1.0 - F) * (1.0 - Da)) : vec3(0.0);           // the part of the bottom
  vec3  color   = (mat.refl.w > 0.5 ? vec3(0.0) : dim * (Da * 0.5 * (1.0 - F) * (1.0 - Da))) + sky * (F * (1.0 - Da)) + dif * Da;
  // XFX_SPECULAR: pow( N.H, power x 128 ) + smoothstep( 1, 0.98, z of the bump map ). No shadow falls on the water
  float nh = clamp(dot(normalize(sunDir + v), n), 0.0, 1.0);
  color += scene.sunSpec.rgb * mat.spec.rgb * (pow(nh, max(mat.spec.w, 0.01) * 128.0) + 1.0 - smoothstep(0.98, 1.0, nz));

  vec3  light = hemisphere(vec3(0.0, 1.0, 0.0)) + sunColor * clamp(sunDir.y * 1.6, 0.0, 1.0);
  float foam  = 0.0;
  // (Fix 1673, ours, the user's wish) the water has a colour of its own where the bottom is lost: the sea deep blue, the lakes
  // green - in the game it is only the grey of Diffuse and the sky
  float shal  = exp(-depth / 420.0);
  float crest = smoothstep(0.50, 0.95, top) * tall;
  vec3  own   = sea ? mix(vec3(0.004, 0.030, 0.072), vec3(0.018, 0.105, 0.120), shal) +
                      vec3(0.010, 0.075, 0.070) * crest * (0.35 + 0.65 * clamp(dot(-v, sunDir) * 0.5 + 0.5, 0.0, 1.0))   // (light through the crests)
                    : mix(vec3(0.010, 0.040, 0.046), vec3(0.028, 0.088, 0.080), shal);
  color += own * light * ((1.0 - F) * (1.0 - dot(dim, vec3(0.3333))));
  if(sea) {
    // (ours) the sun broken up by small ripples; the foam in streaks on the crests and at the shore
    vec2  fine = vec2(vnoise(P.xz * 0.11 + t * 1.1), vnoise(P.xz * 0.11 - t * 1.3 + 31.0)) - 0.5;
    vec3  rs   = reflect(-v, normalize(n + vec3(fine.x, 0.0, fine.y) * 0.10 * clamp(1.0 - foot / 25.0, 0.0, 1.0)));
    color += sunColor * (pow(max(dot(rs, sunDir), 0.0), 520.0) * 2.2);
    // (Fix 1682) how much foam a place has (0..1) eats into a cloud of fine noise: full where there is much, torn patches
    // and single flakes where it goes. Before: lines of noise, a net over the waves
    vec2  q   = P.xz + nb * 9.0;
    float fr  = froth(q * 0.021 + t * vec2(0.05, -0.04), foot * 0.021);
    float big = vnoise(P.xz * 0.0016 + t * vec2(0.035, 0.02));
    float much = 0.0;
    if(tall > 0.05) {
      // only some of the crests break, and what they leave lies behind them in streaks along the wind
      float brk = smoothstep(0.42, 0.72, big);
      vec2  al  = vec2(dot(q, vec2(0.94, 0.34)), dot(q, vec2(-0.34, 0.94)));
      float str = vnoise(al * vec2(0.0035, 0.017) + 11.0);
      much = (smoothstep(0.58, 0.95, top) * (0.26 + 0.36 * brk) + smoothstep(0.30, 0.75, top) * brk * smoothstep(0.40, 0.85, str) * 0.30) * tall;
      }
    // the shore: the water runs up and back, each stretch of it in its own time; a thicker seam at its front, the foam
    // left behind it thinning out to the deep. It ends before the sheet of the water does: no straight edge on the sand
    float near = 1.0 - clamp(dist / 9000.0, 0.0, 1.0);
    if(depth < 90.0 && near > 0.0) {
      float w1  = vnoise(P.xz * 0.0042 + 3.0), w2 = vnoise(P.xz * 0.019 - t * 0.05);
      float run = 0.5 + 0.5 * sin(t * 0.75 + w1 * 9.0);
      float lim = 1.5 + 15.0 * run + 9.0 * w2;                                             // the front lies this deep now (cm)
      float in1 = smoothstep(lim * 0.35, lim, depth);
      float sm  = in1 * (1.0 - smoothstep(lim, lim + 9.0 + 8.0 * w2, depth));
      float wake = in1 * (1.0 - smoothstep(lim, lim + 42.0, depth));
      much = max(much, (sm * 0.70 + wake * 0.44 * (1.0 - 0.4 * run)) * near);
      }
    foam = smoothstep(0.94 - much, 1.42 - much, fr + 0.10) * min(much * 2.2, 1.0) * (0.62 + 0.38 * fr) * 0.95;
    color   = mix(color, vec3(0.62, 0.66, 0.68) * light, foam);
    through *= 1.0 - foam;
    a = max(a, foam);
    }

  float fog = fogAt(inFog);   // (Fix 1168) the game's linear fog of the weather
  color    = withFog(color, inWorld, inFog, 0.0);      // (Fix 1836) of the desert too
  through *= 1.0 - fog;

  // the picture behind x K + this: K = 1 - a + a x through. On the curves of the picture: right for an average ground
  vec3  K    = vec3(1.0 - a) + through * a;
  float avg  = dot(K, vec3(0.3333));
  vec3  g0   = vec3(0.16, 0.14, 0.11) * light;
  float left = pow(avg, clamp(scene.hdr2.w > 0.5 ? scene.hdr.y : 1.0, 0.2, 1.0));
  vec3  rgb  = curve(g0 * K + color * a) - curve(g0) * left;
  outColor = vec4(feedbackGray(clamp(rgb, 0.0, 1.0)), 1.0 - left);   // (Fix 1410)
  }
