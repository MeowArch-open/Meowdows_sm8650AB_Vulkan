#version 450
out gl_PerVertex { vec4 gl_Position; };
layout(location = 0) out vec4 color;
void main() {
    if (gl_VertexIndex == 0) {
        gl_Position = vec4(-0.75, -0.75, 0.5, 1.0);
        color = vec4(1.0, 0.0, 0.0, 1.0);
    } else if (gl_VertexIndex == 1) {
        gl_Position = vec4(0.75, -0.75, 0.5, 1.0);
        color = vec4(0.0, 1.0, 0.0, 1.0);
    } else {
        gl_Position = vec4(0.0, 0.75, 0.5, 1.0);
        color = vec4(0.0, 0.0, 1.0, 1.0);
    }
}
