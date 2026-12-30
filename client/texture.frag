#version 450
layout(location = 0) in vec4 color;
layout(set = 0, binding = 3) uniform sampler2D pattern;
layout(location = 0) out vec4 pixel;
void main() {
    vec4 texel = texture(pattern, color.gb);
    pixel = vec4(color.g, texel.r, texel.b, texel.a);
}
