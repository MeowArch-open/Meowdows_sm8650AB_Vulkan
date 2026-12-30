#version 450
layout(location=0) in vec2 coords;
layout(location=0) out vec4 pixel;
layout(set=0,binding=7) uniform sampler2D detail;
layout(set=0,binding=2) uniform sampler2D baseColor;
layout(push_constant) uniform Motion { vec4 turn; vec4 tint; } motion;
void main(){
    vec3 a=texture(baseColor,coords).rgb;
    vec3 b=textureLod(detail,coords,1.0).rgb;
    pixel=vec4((0.5*a+0.5*b)*motion.tint.rgb,motion.tint.a);
}
