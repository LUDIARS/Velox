#version 450
layout(set = 0, binding = 1) uniform sampler2D atlas;
layout(location = 0) flat in vec4 color;
layout(location = 1) in vec2 at;
layout(location = 2) flat in vec4 shape;
layout(location = 3) flat in uint kind;
layout(location = 0) out vec4 result;

void main() {
    if (kind == 1u) {
        float coverage = texelFetch(atlas, ivec2(at), 0).r;
        // 混ぜ合わせはリニア色空間なので、明るい地の暗い文字は細く見える。文字の明るさに応じて濃さを補う。
        float luminance = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
        result = vec4(color.rgb, color.a * pow(coverage, mix(0.62, 0.95, sqrt(luminance))));
        return;
    }
    float alpha = 1.0;
    if (shape.z > 0.0) {
        vec2 outside = abs(at) - shape.xy + shape.z;
        float d = length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0) - shape.z;
        alpha = clamp(0.5 - d, 0.0, 1.0);
    }
    result = vec4(color.rgb, color.a * alpha);
}
