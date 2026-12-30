#version 450
layout(push_constant) uniform Layer { vec4 value; } layer;
layout(location=0) out vec4 rgba;
void main(){
    vec2 xy=vec2(gl_VertexIndex==1?1:-1,gl_VertexIndex==2?1:-1);
    gl_Position=vec4(xy,layer.value.w,1);
    rgba=vec4(layer.value.rgb,1);
}
