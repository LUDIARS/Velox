#version 450
// 1 インスタンスが 1 つの四角 (塗りか字形)。頂点バッファは使わない。
struct Instance {
    vec4 rect;    // 物理ピクセル。左上と大きさ
    vec2 origin;  // 字形: アトラスの左上。塗り: x は角の丸み
    uint color;   // RGBA8、sRGB
    uint kind;    // 0: 塗り、1: 字形
};
layout(std430, set = 0, binding = 0) readonly buffer Instances { Instance instances[]; };
layout(push_constant) uniform Push { vec2 scale; } push;
layout(location = 0) flat out vec4 color;
layout(location = 1) out vec2 at;
layout(location = 2) flat out vec4 shape;  // 塗り: 大きさの半分と角の丸み
layout(location = 3) flat out uint kind;

vec3 to_linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045))); }

void main() {
    Instance it = instances[gl_InstanceIndex];
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec4 srgb = unpackUnorm4x8(it.color);
    color = vec4(to_linear(srgb.rgb), srgb.a);
    kind = it.kind;
    shape = vec4(it.rect.zw * 0.5, it.origin.x, 0.0);
    at = it.kind == 1u ? it.origin + corner * it.rect.zw : (corner - 0.5) * it.rect.zw;
    gl_Position = vec4((it.rect.xy + corner * it.rect.zw) * push.scale - 1.0, 0.0, 1.0);
}
