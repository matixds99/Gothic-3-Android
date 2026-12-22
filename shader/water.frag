#version 450
#extension GL_GOOGLE_include_directive : enable

// Water: drawn after everything else, in its own pass. The depth of the scene (binding 4) tells how deep the
// water is under each pixel: clear and green-blue in the shallows, a band of foam at the shore, deep blue further.
layout(binding = 0) uniform sampler2D diffuse;
layout(binding = 4) uniform sampler2D sceneDepth;

layout(location = 0) in vec3  inNormal;
layout(location = 1) in vec2  inUV;
layout(location = 2) in float inCutoff;
layout(location = 3) in float inFog;
layout(location = 4) in float inAO;
layout(location = 5) in float inWater;
layout(location = 6) in float inBlend;
layout(location = 7) in vec3  inWorld;

layout(location = 0) out vec4 outColor;

#include "common.glsl"

// reversed depth of src/mat.h -> distance along the view axis
float linearDepth(float d) {
  float zn = scene.camera.w, zf = scene.params.w;
  return zn * zf / (d * (zf - zn) + zn);
  }

void main() {
  vec2  suv  = gl_FragCoord.xy / vec2(textureSize(sceneDepth, 0));
  float dS   = texture(sceneDepth, suv).r;
  float dW   = gl_FragCoord.z;
  if(dS > dW)
    discard;                            // something solid in front of the water (reversed depth: bigger = nearer)

  float t    = scene.params.x;
  vec3  v    = normalize(scene.camera.xyz - inWorld);
  float dist = length(scene.camera.xyz - inWorld);
  // water depth: the distance from the surface to the ground behind it along the view, made vertical
  float thick = dS <= 0.0 ? 100000.0 : max(linearDepth(dS) - linearDepth(dW), 0.0) * (dist / max(linearDepth(dW), 1.0));
  float depth = thick * clamp(v.y, 0.08, 1.0);

  // ripples of several sizes moving in different directions bend the normal
  vec2  w  = inWorld.xz;
  vec2  g  = vec2(0.0);
  g += vec2(cos(dot(w, vec2( 0.0021,  0.0013)) + t*0.9), sin(dot(w, vec2(-0.0012,  0.0020)) + t*0.8)) * 1.0;
  g += vec2(cos(dot(w, vec2(-0.0057,  0.0031)) - t*1.5), sin(dot(w, vec2( 0.0042,  0.0050)) + t*1.3)) * 0.55;
  g += vec2(cos(dot(w, vec2( 0.0150, -0.0090)) + t*2.6), sin(dot(w, vec2( 0.0110,  0.0160)) - t*2.2)) * 0.30;
  g += (vec2(vnoise(w*0.02 + t*0.35), vnoise(w*0.02 - t*0.31 + 17.0)) - 0.5) * 1.2;
  float amp  = mix(0.05, 0.012, clamp(dist / 8000.0, 0.0, 1.0));   // calmer far away: no glittering noise
  vec3  n    = normalize(vec3(g.x * amp, 1.0, g.y * amp));
  float f    = 0.02 + 0.98 * pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 5.0);
  vec3  r    = reflect(-v, n);
  r.y = abs(r.y);
  float sh   = sunShadow(inWorld, vec3(0.0, 1.0, 0.0));

  // colour of the water body by its depth
  float shallow = exp(-depth / 140.0);
  vec3  deep    = vec3(0.03, 0.10, 0.15);
  vec3  clear   = vec3(0.12, 0.34, 0.33);
  vec3  body    = mix(deep, clear, shallow);
  vec3  color   = mix(body, skyAt(r) * 0.85, clamp(f * 1.1, 0.0, 0.85));
  float spec = pow(max(dot(r, sunDir), 0.0), 400.0) * 3.0 + pow(max(dot(r, sunDir), 0.0), 60.0) * 0.25;
  color += vec3(1.0, 0.93, 0.80) * spec * sh;

  // foam along the shore: broken by noise, moving with the waves
  float fn   = vnoise(w * 0.035 + vec2(t * 0.4, -t * 0.25)) * 0.6 + vnoise(w * 0.09 - t * 0.6) * 0.4;
  float band = 1.0 - smoothstep(0.0, 22.0 + 14.0 * sin(t * 0.8 + w.x * 0.004), depth);
  float foam = clamp(band * smoothstep(0.35, 0.75, fn + band * 0.3), 0.0, 1.0) * (1.0 - clamp(dist / 6000.0, 0.0, 1.0));
  color = mix(color, vec3(0.90, 0.93, 0.92) * mix(0.75, 1.0, sh), foam * 0.85);

  float fog = fogAt(inFog);   // (Fix 1168) the game's linear fog of the weather
  color = mix(color, fogTint, fog);
  // see-through in the shallows, opaque in the deep, at grazing angles and far away; the edge fades out softly
  float a = mix(0.92, 0.35, shallow);
  a = max(a, clamp(f * 1.3, 0.0, 1.0));
  a = max(a, foam * 0.9);
  a = mix(a, 0.97, fog);
  a *= smoothstep(0.0, 6.0, depth);
  outColor = vec4(feedbackGray(gammaRamp(toneMapFrag(color))), clamp(a, 0.0, 0.97));   // (Fix 1410)
  }
