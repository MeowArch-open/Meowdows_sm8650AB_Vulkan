#version 450
layout(location=0) in vec4 position;
layout(location=1) in vec2 uv;
layout(location=0) out vec2 coords;
layout(set=0,binding=5,std140) uniform Camera { vec4 scale; } camera;
layout(push_constant) uniform Motion { vec4 turn; vec4 tint; } motion;
void main(){
    vec2 p=position.xy;
    float x=p.x*motion.turn.x-p.y*motion.turn.y;
    float y=p.y*motion.turn.x+p.x*motion.turn.y;
    gl_Position=vec4(x*camera.scale.x+motion.turn.z,y*camera.scale.y+motion.turn.w,0.4,1.0+x*camera.scale.z);
    coords=uv;
}
