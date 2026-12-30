#version 450

// (Fix 1621) the post passes of the picture: one triangle over the whole target, uv 0..1 from the top left
layout(location = 0) out vec2 outUV;

void main() {
  vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
  outUV = p;
  }
