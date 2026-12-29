#version 330 core
in vec2 uv;
out vec4 out_color;
void main() {
    out_color = vec4(mix(vec3(0.22, 0.34, 0.48), vec3(0.035, 0.08, 0.16), clamp(uv.y, 0.0, 1.0)), 1.0);
}
