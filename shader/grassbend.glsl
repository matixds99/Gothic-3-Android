// (Fix 1824, ours) The leaves of a tree where a weapon went through them: pushed along with it, then swinging out; the bunches
// farther off tremble a little. world: a vertex of the leaves. Returns how far it moves (src/treehit.h works out the swing)
vec3 treeShake(vec3 world) {
  vec3 r = vec3(0.0);
  // (Fix 1827, ours) round the hero they are pressed aside, out of his body
  vec3  q = (world - scene.treeBody.xyz) * vec3(1.0, 0.5, 1.0);
  float e = length(q) / max(scene.treeBody.w, 1.0);
  if(e < 1.0) {
    vec2 o = length(q.xz) > 1.0 ? normalize(q.xz) : vec2(1.0, 0.0);
    r += vec3(o.x, 0.15, o.y) * 42.0 * (1.0 - smoothstep(0.2, 1.0, e));
    }
  for(int i = 0; i < 4; ++i) {
    vec4 a = scene.treeAt[i];
    if(a.w <= 0.0)
      continue;
    float d = distance(world, a.xyz) / a.w;
    if(d < 2.5)
      r += scene.treeBy[i].xyz * (0.85 * (1.0 - smoothstep(0.1, 1.0, d)) + 0.15 * (1.0 - smoothstep(1.0, 2.5, d)));
    }
  return r;
  }

// (Fix 1648, ours) The plants bent by those who walk through them (src/grassbend.h fills scene.bendAt / bendPos / bendDir).
// Included after the block 'scene'. world: a vertex of the plant, already moved by the wind; root: the plant's own place.
// Returns how far the vertex moves: turned about its root, so a blade keeps its length. The same in every pipeline (the
// depth pre-pass of the grass and its colour pass are tested Equal, Fix 1267).
vec3 grassBend(vec3 world, vec3 root) {
  int  n = int(scene.bendInfo.x);
  vec2 c = world.xz - scene.bendAt.xz;
  if(n == 0 || dot(c, c) > scene.bendAt.w * scene.bendAt.w)
    return vec3(0.0);
  float h = world.y - root.y;
  if(h < 1.0)
    return vec3(0.0);
  vec2  push = vec2(0.0);
  float most = 0.0;
  for(int i = 0; i < n; ++i) {
    vec4  b = scene.bendPos[i];           // xyz: the feet, w: the radius
    vec2  d = world.xz - b.xz;
    float q = dot(d, d);
    if(q >= b.w * b.w || abs(root.y - b.y) > 120.0)
      continue;
    float l = sqrt(q);
    float w = 1.0 - l / b.w;
    float s = scene.bendDir[i].z * w * (2.0 - w);
    vec2  a = d / max(l, 1.0) * min(l / 15.0, 1.0) + scene.bendDir[i].xy * 0.9;
    push += a * s;
    most  = max(most, abs(s));
    }
  float len = length(push);
  if(len < 0.001 || most < 0.001)
    return vec3(0.0);
  float t = min(most, len) * 1.15;        // the angle (rad), 66 degrees at most
  float e = min(h, 90.0);                 // a tall bush gives way only as high as a body reaches
  vec2  o = push / len * (e * sin(t));
  return vec3(o.x, e * (cos(t) - 1.0), o.y);
  }
