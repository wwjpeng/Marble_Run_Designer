#version 330 core
in vec3 world_normal;
in vec4 color;
out vec4 out_color;
void main() {
    float light = 0.28 + 0.72 * max(dot(normalize(world_normal), normalize(vec3(0.45, 0.85, 0.35))), 0.0);
    out_color = vec4(color.rgb * light + vec3(0.035), color.a);
}
