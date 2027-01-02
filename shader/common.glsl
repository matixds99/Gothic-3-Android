// Shared by shader/mesh.frag and shader/water.frag (#include)

layout(binding = 2, std140) uniform Scene {
  mat4 shadowVP;   // world -> shadow map (row vectors, uploaded raw like the other matrices)
  vec4 camera;     // xyz: camera position, w: near plane
  vec4 sun;        // xyz: direction to the sun
  vec4 params;     // x: time (s), y: 1 = shadows on, z: size of a texel of the shadow map (world units), w: far plane
  vec4 sunColor;   // colour of the light of the sun (by day) or the moon (at night)
  vec4 ambient;
  vec4 horizon;    // rgb: sky at the horizon (HazeColor), w: 1 by day, 0 at night
  vec4 zenith;
  vec4 backLight;  // rgb: BackLight of the hemisphere (from the side away from the light), w: ShadowDensity
  vec4 sunLight;   // rgb: SunLight of the hemisphere (from the side of the light)
  vec4 hdr;        // IP_HDRI.fx: x fExposure, y fGamma, z fVignette, w fBSThreshold
  vec4 hdr2;       // x fBSIntensity, y 1/width, z 1/height, w 1 = on
  vec4 lightPos[16];  // xyz position, w radius
  vec4 lightCol[16];  // rgb colour, w seed of the flicker
  vec4 lightInfo;    // x: count
  mat4 viewProj;     // (Fix 1053) world -> clip space, for the instanced world (shader/mesh_inst.vert)
  vec4 sunSpec;      // (Fix 1159) rgb: the specular colour of the sun (LightSpecularColor of the weather); w (Fix 1842, ours) the sandstorm of the desert, 0..1
  // (Fix 1168) the linear fog of eCWeatherAdmin::Process (Engine.dll 0x1028d070): x FogStart, y FogEnd of the blended
  // weather (cm of view depth, pulled in to the far plane as the game does); z, w: the dissolve of the plants
  // (eCVegetation_PS FadeOutStart, ViewRange; 0: off)
  vec4 fog;
  vec4 fogColor;     // rgb: weather fog colour; a: graphics option (0 off, 1 on)
  vec4 rim;          // (Fix 1391) colRimLight: x RimLightStart, y RimLightEnd, z RimLightIntensity, w 1 = on
  vec4 feedback;     // (Fix 1410) x: how grey the picture is (IP_Feedback.fx, Render.FeedbackGrayIntensity at low life);
                     // (Fix 1819) y: 1 = the grounds and rocks better than the game's (shader/mesh.frag)
                     // (Fix 1836-1838) with it: z how much of this place is the desert (its weather), w the wind over the sand 0..1.5
  // (Fix 1648) the plants bent by the bodies near the hero (shader/grassbend.glsl): the middle of them, w how far they reach;
  // x how many; feet and radius; xy the way they go, z the strength
  vec4 bendAt;
  vec4 bendInfo;
  vec4 bendPos[20];
  vec4 bendDir[20];
  vec4 sea;          // (Fix 1673) x: how high the waves of the sea are (cm), yz: the hero, w: 1 = he swims (src/world.h)
  vec4 treeAt[4];    // (Fix 1824) the branches struck by a weapon (src/world.h)
  vec4 treeBy[4];
  vec4 treeBody;     // (Fix 1827) the hero: the leaves make way for him
  } scene;
layout(binding = 3) uniform sampler2D shadowMap;

// the options Jasność / Kontrast as the game's gamma ramp (eCGfxMixerAdmin::UpdateGammaRamp, Engine.dll 0x1008d1c0):
// out = ((t^g x 255 - 127) x exp(3 x contrast) + 127 + 255 x brightness) / 255, g = exp(-3 x gamma); the port has
// no gamma option (g = 1). w of ambient: brightness, w of the sun: exp(3 x contrast) (src/viewer.cpp). Declared
// before the macros below: those replace every token 'ambient' / 'sunColor', also after 'scene.'
vec3 gammaRamp(vec3 c) {
  return clamp((c - 127.0 / 255.0) * scene.sunColor.w + 127.0 / 255.0 + scene.ambient.w, 0.0, 1.0);
  }

// the time of day comes from the program (src/viewer.cpp, lighting)
#define sunDir   normalize(scene.sun.xyz)
#define sunColor scene.sunColor.rgb
#define ambient  scene.ambient.rgb
#define skyColor scene.horizon.rgb

// (Fix 1168) the fog of the game: D3DFOG_LINEAR of eCDX9Device::SetFog (Engine.dll 0x100a26e0, eSGfxFogData +0x10
// start, +0x14 end) - 0 before FogStart, 1 at FogEnd, linear between. 'depth' is the view depth of the point (the
// vertex shaders hand gl_Position.w over); whether the game turns on the range fog (eCWeatherAdmin +0x294 into
// eSGfxFogData +1) is not read - the depth is D3D's default
float fogAt(float depth) {
  return scene.fogColor.a * clamp((depth - scene.fog.x) / max(scene.fog.y - scene.fog.x, 1.0), 0.0, 1.0);
  }
#define fogTint scene.fogColor.rgb
float vnoise(vec2 p);
// (Fix 1836, ours - the user's wish) the far dunes of the desert. The fog of the game's weather is whole at FogEnd, so all
// the low detail land behind it was one flat patch in the colour of the fog, brighter than the sky over it. Here the land
// keeps a part of its own light and shade there, and the air goes over into the very colour of the sky behind it, all of it
// at the far plane, so no edge is seen. land: 1 the ground and the low detail world, less for what stands on it
vec3 withFog(vec3 color, vec3 world, float depth, float land) {
  float f = fogAt(depth);
  float desert = scene.feedback.z;
  // (Fix 1842, ours) the sandstorm: the sand flies in banks, thicker low over the ground, going by with the wind (src/sandwind.cpp kWind)
  float storm = scene.sunSpec.w * desert;
  if(storm > 0.0) {
    vec2  go   = vec2(0.9404, -0.3401) * scene.params.x;
    vec2  p    = world.xz + vec2(0.0, world.y * 0.7);
    float bank = vnoise(p * 0.0016 - go * 1.15) * 0.65 + vnoise(p * 0.0047 - go * 2.9) * 0.35;
    float low  = 1.0 - smoothstep(0.0, 1400.0, world.y - scene.camera.y);
    f = mix(f, 1.0 - (1.0 - f) * (1.0 - f), storm);          // (thick near, not a wall far off)
    f = clamp(f + storm * (bank - 0.42) * (0.45 + 0.35 * low) * smoothstep(250.0, 1800.0, depth) * scene.fogColor.a, 0.0, 1.0);
    }
  vec3  game = mix(color, fogTint, f);
  if(desert <= 0.0 || f <= 0.0)
    return game;
  vec3  d   = normalize(world - scene.camera.xyz);
  // the sky there, as shader/sky.frag has it low over the horizon
  vec3  sky = mix(skyColor, scene.zenith.rgb, pow(clamp(d.y, 0.0, 1.0), 0.55));
  sky += sunColor * (pow(max(dot(d, sunDir), 0.0), 24.0) * 0.25 * scene.horizon.w);
  const vec3 kLuma = vec3(0.212, 0.715, 0.072);
  vec3  tint = fogTint * min(1.0, 1.05 * dot(sky, kLuma) / max(dot(fogTint, kLuma), 0.001));
  float over = clamp((depth - scene.fog.y) / max(scene.params.w - scene.fog.y, 1.0), 0.0, 1.0);
  tint = mix(tint, sky, max(0.55 * smoothstep(0.3, 1.0, f), smoothstep(0.0, 0.85, over)));
  float keep = land * 0.48 * (1.0 - smoothstep(0.0, 0.9, over)) * (1.0 - storm);
  return mix(game, mix(color, tint, f * (1.0 - keep)), desert);
  }

// the ambient light of the hemisphere (eCHemisphere_PS::UpdateSHHemisphere, Engine.dll 0x100ecf50; ge_globals.fx
// CalcSHLight2rd): spherical harmonics of 2 bands, c0 + c1 n.x + c2 n.y + c3 n.z. GeneralAmbient x Intensity goes in
// as c0 x 0.282095; BackLight and SunLight as directional lights (FUN_100edbf0): x 0.282095 into c0, x 0.488603 x
// their axis into c1..c3. 'ambient', backLight and sunLight hold the colour x Intensity x 0.282095 (src/viewer.cpp);
// 0.488603 / 0.282095 = 1.7320508. BackLight along the light's travel (from the side away from the sun), SunLight
// towards it (its axis bCVector::Invert).
vec3 hemisphere(vec3 n) {
  float c = dot(n, sunDir) * 1.7320508;
  return ambient + scene.backLight.rgb * (1.0 - c) + scene.sunLight.rgb * (1.0 + c);
  }

// IP_HDRI.fx PS_HDRIBloom (the picture of the game): 1 - exp(-fExposure x c); the blue shift of the dark
// (lum x fBSThreshold squared: below it towards (1, 1, 1.6) x lum x fBSIntensity); the vignette
// (1 - |uv - 0.5|^2)^fVignette; then ^fGamma. The bloom (BloomImage of IP_MaskHighLights) is not drawn by the port.
vec3 toneMap(vec3 c, vec2 uv) {
  if(scene.hdr2.w < 0.5)
    return c;
  c = 1.0 - exp(-scene.hdr.x * max(c, vec3(0.0)));
  float lum    = dot(c, vec3(0.212, 0.715, 0.072));
  float amount = clamp(lum * scene.hdr.w, 0.0, 1.0);
  amount = clamp(amount * amount, 0.0, 1.0);
  c = mix(vec3(1.0, 1.0, 1.6) * (lum * scene.hdr2.x), c, amount);
  vec2 cc = uv - 0.5;
  c *= pow(max(1.0 - dot(cc, cc), 0.00001), scene.hdr.z);
  c = pow(max(c, vec3(0.00001)), vec3(scene.hdr.y));
  return clamp(c, 0.0, 1.0);
  }
vec3 toneMapFrag(vec3 c) { return toneMap(c, gl_FragCoord.xy * scene.hdr2.yz); }

// 1 = in the sun, 0 = in the shadow (2x2 samples, faded out at the border of the shadow map)
float sunShadow(vec3 world, vec3 n) {
  if(scene.params.y < 0.5)
    return 1.0;
  // pushed a little along the normal against self-shadowing (acne)
  vec3 p  = world + n * (scene.params.z * 1.5);
  vec4 lc = scene.shadowVP * vec4(p, 1.0);
  vec2 uv = lc.xy * 0.5 + 0.5;
  if(uv.x <= 0.0 || uv.y <= 0.0 || uv.x >= 1.0 || uv.y >= 1.0 || lc.z >= 1.0)
    return 1.0;
  vec2  ts   = 1.0 / vec2(textureSize(shadowMap, 0));
  float bias = 0.00025;
  float lit  = 0.0;
  for(int y = 0; y < 2; ++y)
    for(int x = 0; x < 2; ++x)
      lit += (lc.z - bias <= textureLod(shadowMap, uv + (vec2(x, y) - 0.5) * ts, 0.0).r) ? 1.0 : 0.0;
  lit *= 0.25;
  vec2  e    = min(uv, 1.0 - uv);
  float edge = clamp(min(e.x, e.y) * 12.0, 0.0, 1.0);
  return mix(1.0, lit, edge);
  }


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
  vec3  col = mix(vec3(0.70, 0.73, 0.78), vec3(1.0, 0.98, 0.95), lit) * mix(vec3(0.10, 0.12, 0.18), tint, day);
  return mix(sky, col, c * mix(0.6, 0.9, day));
  }

vec3 skyAt(vec3 d) {
  float h = clamp(d.y, 0.0, 1.0);
  vec3  c = mix(skyColor, scene.zenith.rgb, pow(h, 0.55));
  return withClouds(c, d, sunDir, scene.params.x, normalize(sunColor + 0.001) * 1.6, scene.horizon.w);
  }


// warm light of fires, torches and candles nearby (flickering), smooth falloff to 0 at the radius
// (Fix 1245) mask: the lights that reach the object (eCLightSet of the game: the lights whose range takes the object in,
// eCIlluminationAdmin::GetEffectedDynamicLights 0x100e4d60); the others are not looked at
// (Fix 1392) noStatic: the vertex has a baked lightmap, the static lights (negative radius) are in it already
vec3 pointLights(vec3 world, vec3 n, uint mask, bool noStatic) {
  vec3 sum = vec3(0.0);
  int  cnt = int(scene.lightInfo.x);
  for(int i = 0; i < 16; ++i) {
    if(i >= cnt || mask == 0u)
      break;
    if((mask & (1u << uint(i))) == 0u)
      continue;
    if(noStatic && scene.lightPos[i].w < 0.0)
      continue;
    vec3  d    = scene.lightPos[i].xyz - world;
    float r    = abs(scene.lightPos[i].w);
    float d2   = dot(d, d);
    if(d2 >= r * r)          // (Fix 1244) out of its reach: no square root
      continue;
    float dist = sqrt(d2);
    // (Fix 1244) the flicker (ours, eEDynamicLightEffect not read) is the same for every pixel: worked out on the CPU
    // (World::nearLights) and already in the colour - before, two sines per light per pixel
    // ge_default.fx: a dynamic light (CalcPSPointLight) saturate(1 - d/r) x N.L; a static one (the instance static
    // lighting of the vertex shader) max(1 - d^2/r^2, 0) x N.L (the game: the vertex AO in place of 1)
    float q    = dist / r;
    float fall = scene.lightPos[i].w < 0.0 ? max(1.0 - q * q, 0.0) : clamp(1.0 - q, 0.0, 1.0);
    float lam  = max(dot(n, d / max(dist, 1.0)), 0.0);
    sum += scene.lightCol[i].rgb * (fall * lam);
    }
  return sum;
  }

// (Fix 1410) IP_Feedback.fx: at low life the picture loses its colours (Render.FeedbackGrayIntensity; the weight of the
// grey: the luminance of Rec. 601 - the shader of the game is not copied, only its effect as the PC shows it)
vec3 feedbackGray(vec3 c) {
  float l = dot(c, vec3(0.299, 0.587, 0.114));
  return mix(c, vec3(l), clamp(scene.feedback.x, 0.0, 1.0));
  }
