#version 450
struct Glyph { vec4 rect; vec2 origin; vec2 scale; };
layout(set=0,binding=0,std430) readonly buffer Upload { uint pixels[1048576]; Glyph glyphs[]; };
layout(location=0) out vec2 uv;
void main(){
    Glyph g = glyphs[gl_InstanceIndex];
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec2 delta = corner * g.rect.zw;
    gl_Position = vec4((g.rect.xy + delta) * g.scale - 1, 0, 1);
    uv = g.origin + delta;
}
