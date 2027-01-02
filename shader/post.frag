#version 450

// (Fix 1621) the post effects of the game's picture (Engine.dll eCPostProcessingEffectMain::Create 0x1019c090 chains
// them in this order): the bloom added (eCIPImageFilterHDRI), the depth of field (eCIPImageFilterDOF), the edge blur
// (eCIPImageFilterEdgeBlur), the noise and the colour table (eCIPImageFilterNoise) and the feedback of low life and
// poison (eCIPImageFilterFeedback). Written for the port from the values and the rules read from the game; a stage
// that needs the neighbours of an earlier one gets it from a picture of its own (Viewer::drawPost), so in one pass at
// most one of the depth of field, the edge blur and the blur of the feedback runs.
layout(binding = 0) uniform sampler2D scene;      // the 3D picture (or the picture of the pass before)
layout(binding = 1) uniform sampler2D depthImg;   // the depth of the 3D picture (reversed, src/mat.h)
layout(binding = 2) uniform sampler2D bloomImg;   // the blurred highlights (shader/post_bloom.frag), a quarter of the size
layout(binding = 3) uniform sampler2D noiseImg;   // G3_Noisy_Urban.tga, 128 x 128, repeated
layout(binding = 4) uniform sampler2D lutImg;     // G3_Color_LUT_HDR.tga / _LDR.tga, 256 x 16 (16 slices of 16 x 16)
layout(binding = 5) uniform sampler2D maskImg;    // G3_Masked_Urban.dds: the frame of the feedback (green)

layout(push_constant, std140) uniform Push {
  vec4 on;      // x the bloom, y the depth of field, z the edge blur, w the noise (1 on)
  vec4 on2;     // x the colour table; y, z the feedback intensities 1 and 2 (0: none); w 1: the blur of the feedback
  vec4 texel;   // xy one texel of the picture read; zw the aberration of the bloom (bloom texels x Render.*Aberration)
  vec4 dof;     // x near plane, y far plane (cm), z Render.DOFStart, w 1 / (Render.DOFEnd - Render.DOFStart)
  vec4 dof2;    // x Render.DOFMaxBlur (pixels); (Fix 1841, ours) the heat over the desert: y how much (0 off), z time (s), w the horizon (uv)
  vec4 noise;   // xy the repeats of the noise over the screen, zw this frame's shift of it (Engine.dll 0x104267d8)
  vec4 noise2;  // x Render.NoiseThreshold, y Render.NoiseIntensity
  vec4 fb;      // x Render.FeedbackRedIntensity, y Green, z Gray
  } push;

layout(location = 0) in  vec2 inUV;
layout(location = 0) out vec4 outColor;

const vec3 kLum = vec3(0.3, 0.59, 0.11);

// the picture with the bloom laid over it as a screen (c + b (1 - c)); the red and the blue of the bloom read apart by
// its own brightness (the chromatic aberration of the game's bloom)
vec3 picture(vec2 uv) {
  vec3 c = texture(scene, uv).rgb;
  if(push.on.x > 0.5) {
    vec3 b     = texture(bloomImg, uv).rgb;
    vec2 shift = push.texel.zw * dot(b, kLum);
    b.r = texture(bloomImg, uv + shift).r;
    b.b = texture(bloomImg, uv - shift).b;
    c = clamp(c + b * (1.0 - c), 0.0, 1.0);
    }
  return c;
  }

// the distance along the view
float viewZ(vec2 uv) {
  float d = texture(depthImg, uv).r;
  return push.dof.x * push.dof.y / (d * (push.dof.y - push.dof.x) + push.dof.x);
  }

// (Fix 1841, ours - the user's wish) the hot air over the desert by day: what stands far away and low over the horizon quivers.
// Nothing near is moved, nor is the edge of something near pulled into the distance behind it
vec2 heat(vec2 uv) {
  if(push.dof2.y <= 0.0)
    return uv;
  float side = uv.y - push.dof2.w;
  float a = push.dof2.y * (side > 0.0 ? exp(-side * 6.0) : exp(side * 24.0));
  if(a < 0.03)
    return uv;
  a *= smoothstep(2500.0, 15000.0, viewZ(uv));
  float t = push.dof2.z;
  vec2  q = vec2(uv.x * push.texel.y / push.texel.x, uv.y);
  float w = sin(q.x * 90.0 + sin(q.y * 160.0 + t * 5.0) * 1.6 + t * 1.3) * 0.5 + sin(q.x * 37.0 - t * 1.9 + q.y * 420.0) * 0.5;
  float v = sin(q.y * 520.0 + t * 9.0 + sin(q.x * 55.0 + t) * 2.0);
  vec2  at = uv + vec2(v * 0.0015 * push.texel.x / push.texel.y, w * 0.0021) * a;
  return viewZ(at) < 2500.0 ? uv : at;
  }

// ... and the mirage: right under the horizon the far ground shows the sky over it, in torn strips
vec3 mirage(vec3 c, vec2 uv) {
  float side = uv.y - push.dof2.w;
  if(push.dof2.y <= 0.0 || side < 0.001 || side > 0.03)
    return c;
  float k = push.dof2.y * smoothstep(9000.0, 22000.0, viewZ(uv)) * smoothstep(0.03, 0.007, side) * smoothstep(0.001, 0.005, side);
  float x = uv.x * push.texel.y / push.texel.x, t = push.dof2.z;
  k *= smoothstep(-0.2, 0.9, sin(x * 23.0 + sin(x * 9.0) * 2.0 + side * 700.0) + 0.5 * sin(x * 61.0 - side * 1500.0 + t * 0.7));
  vec2 up = vec2(uv.x, push.dof2.w - side * 1.6);
  if(k < 0.01 || viewZ(up) < 9000.0)
    return c;
  return mix(c, texture(scene, up).rgb, 0.5 * k);
  }

// how blurred a pixel is: by its distance along the view, none nearer than DOFStart, full beyond DOFEnd (Game.dll
// 0x100acac0 sets the depth written by the materials and the focal range to this)
float blurOf(vec2 uv) {
  return clamp((viewZ(uv) - push.dof.x - push.dof.z) * push.dof.w, 0.0, 1.0);
  }

// the eight points on the unit disc the game reads round a pixel (eCIPImageFilterDOF::PreExecuteFilterShader
// 0x10115740, constants 0x10488958..0x104889d0)
const vec2 kDisc[8] = vec2[](
  vec2(-0.286573, 0.763830), vec2( 0.527837,-0.085868), vec2(-0.040088, 0.536087), vec2(-0.670445,-0.179949),
  vec2(-0.419418,-0.616039), vec2( 0.440453,-0.639399), vec2(-0.757088, 0.349334), vec2( 0.574619, 0.685879));

vec3 depthOfField(vec2 uv) {
  vec3  mid    = picture(uv);
  float midBl  = blurOf(uv);
  vec2  radius = push.texel.xy * (midBl * push.dof2.x);
  vec3  sum    = vec3(0.0);
  float total  = 0.0;
  for(int i = 0; i < 8; ++i) {
    vec2  at = uv + kDisc[i] * radius;
    float bl = blurOf(at);
    // a sharp point stands for the middle; one sharper than the middle counts as little as it is blurred, so a near
    // sharp object does not bleed into the blurred distance behind it
    vec3  col = mix(mid, picture(at), bl);
    float w   = mix(midBl, bl, bl);
    if(w >= midBl) w = 1.0;
    sum   += col * w;
    total += w;
    }
  return sum / max(total, 0.00001);
  }

// the edge blur: the game's is an anti-aliasing filter on the brightness (the green channel) of the picture, skipping
// flat parts (a contrast under 0.375 of the brightest neighbour, or under 0.0625) and softening a lone pixel by 0.25 at
// most. The port's own, smaller form of it: the pixel is mixed with its neighbour across the edge, by how far the
// edge runs along (a short step of the stairs: more) and by how much the pixel differs from its surroundings
vec3 edgeBlur(vec2 uv) {
  vec2  px = push.texel.xy;
  vec3  c  = picture(uv);
  float m  = c.g;
  float n  = picture(uv + vec2(0.0, -px.y)).g, s = picture(uv + vec2(0.0, px.y)).g;
  float w  = picture(uv + vec2(-px.x, 0.0)).g, e = picture(uv + vec2(px.x, 0.0)).g;
  float hi = max(m, max(max(n, s), max(w, e)));
  float lo = min(m, min(min(n, s), min(w, e)));
  if(hi - lo < max(0.0625, hi * 0.375))
    return c;
  float nw = picture(uv + vec2(-px.x, -px.y)).g, ne = picture(uv + vec2(px.x, -px.y)).g;
  float sw = picture(uv + vec2(-px.x,  px.y)).g, se = picture(uv + vec2(px.x,  px.y)).g;
  // which way the brightness changes most: up and down (an edge lying along x) or left and right
  float acrossY = abs(n + s - 2.0 * m) * 2.0 + abs(nw + sw - 2.0 * w) + abs(ne + se - 2.0 * e);
  float acrossX = abs(w + e - 2.0 * m) * 2.0 + abs(nw + ne - 2.0 * n) + abs(sw + se - 2.0 * s);
  bool  alongX  = acrossY >= acrossX;
  float a = alongX ? n : w, b = alongX ? s : e;
  vec2  side  = alongX ? vec2(0.0, px.y) : vec2(px.x, 0.0);
  if(abs(a - m) > abs(b - m)) side = -side;            // towards the neighbour that differs more
  float edge  = 0.5 * (m + (abs(a - m) > abs(b - m) ? a : b));
  float step2 = 0.25 * max(abs(a - m), abs(b - m));
  // how far the edge goes each way along it (up to 8 texels), half a texel off towards that neighbour
  vec2  dir   = alongX ? vec2(px.x, 0.0) : vec2(0.0, px.y);
  vec2  base  = uv + side * 0.5;
  float run1 = 8.0, run2 = 8.0;
  for(int i = 1; i <= 8; ++i) {
    if(run1 > 7.5 && abs(picture(base - dir * float(i)).g - edge) >= step2) run1 = float(i);
    if(run2 > 7.5 && abs(picture(base + dir * float(i)).g - edge) >= step2) run2 = float(i);
    }
  float shift = 0.5 - min(run1, run2) / (run1 + run2);
  // a lone pixel against its surroundings (the average of the eight neighbours)
  float around = (2.0 * (n + s + w + e) + nw + ne + sw + se) / 12.0;
  float lone   = clamp(abs(around - m) / (hi - lo), 0.0, 1.0);
  lone = lone * lone * (3.0 - 2.0 * lone);
  shift = max(shift, lone * lone * 0.25);
  return picture(uv + side * shift);
  }

// the noise: a grain repeated over the screen and shifted each frame, stronger in the dark (1 - brightness) ^ threshold
vec3 grain(vec3 c, vec2 uv) {
  vec3  g    = texture(noiseImg, uv * push.noise.xy + push.noise.zw).rgb - 0.5;
  float dark = max(1.0 - dot(c, kLum), 0.00001);
  return clamp(c + g * pow(dark, push.noise2.x) * push.noise2.y, 0.0, 1.0);
  }

// the colour table: 16 slices of 16 x 16 side by side, red along x, green along y, the slice by blue (two slices
// mixed)
vec3 grade(vec3 c) {
  c = clamp(c, 0.0, 1.0);
  float b     = c.b * 15.0;
  float slice = floor(b);
  vec2  t     = vec2((c.r * 15.0 + 0.5) / 256.0, (c.g * 15.0 + 0.5) / 16.0);
  vec3  lo    = texture(lutImg, t + vec2(slice / 16.0, 0.0)).rgb;
  vec3  hi    = texture(lutImg, t + vec2((slice + 1.0) / 16.0, 0.0)).rgb;
  return mix(lo, hi, b - slice);
  }

// the feedback: the picture pulled towards the middle where the frame of the mask is (10 reads, at most a tenth of the
// way x the first intensity)
vec3 feedbackBlur(vec2 uv, float mask) {
  float pull = -0.1 * push.on2.y * mask;
  vec3  sum  = vec3(0.0);
  for(int i = 0; i < 10; ++i)
    sum += picture((uv - 0.5) * (1.0 + pull * float(i) / 11.0) + 0.5);
  return sum * 0.1;
  }

// ... the colours taken away (Gray, at most intensity 1 - intensity 2) and the frame tinted red at low life, green when
// poisoned (intensity 2), as strong as the mask x intensity 1
vec3 feedbackColour(vec3 c, float mask) {
  c = mix(c, vec3(dot(c, kLum)), min(push.fb.z, push.on2.y - push.on2.z));
  vec3 tint = mix(vec3(0.9, 0.0, 0.0) * push.fb.x, vec3(0.4, 0.9, 0.2) * push.fb.y, push.on2.z);
  return mix(c, tint, mask * push.on2.y);
  }

void main() {
  bool  fb   = push.on2.y > 0.0;
  float mask = fb ? texture(maskImg, inUV).g : 0.0;
  vec2  uv   = heat(inUV);
  vec3  c;
  if(push.on.y > 0.5)
    c = depthOfField(uv);
  else if(push.on.z > 0.5)
    c = edgeBlur(uv);
  else if(fb && push.on2.w > 0.5 && mask > 0.0)
    c = feedbackBlur(inUV, mask);
  else
    c = picture(uv);
  c = mirage(c, uv);
  if(push.on.w > 0.5)
    c = grain(c, inUV);
  if(push.on2.x > 0.5)
    c = grade(c);
  if(fb)
    c = feedbackColour(c, mask);
  outColor = vec4(c, 1.0);
  }
