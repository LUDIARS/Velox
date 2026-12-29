#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(set=0,binding=0,std430) readonly buffer Atlas { uint pixels[]; };
void main(){
    if (uv.x < 0) {
        color = vec4(0.13,0.82,0.68,1);
        return;
    }
    uint i = uint(uv.y)*2048 + uint(uv.x);
    float alpha = float((pixels[i/4] >> ((i%4)*8)) & 255)/255.0;
    color = vec4(0.77,0.84,0.94,alpha);
}
