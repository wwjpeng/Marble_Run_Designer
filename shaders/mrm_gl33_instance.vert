#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in mat4 instance_model;
layout(location=6) in vec4 instance_color;
uniform mat4 view_projection;
out vec3 world_normal;
out vec4 color;
void main() {
    world_normal = mat3(instance_model) * normal;
    color = instance_color;
    gl_Position = view_projection * instance_model * vec4(position, 1.0);
}
