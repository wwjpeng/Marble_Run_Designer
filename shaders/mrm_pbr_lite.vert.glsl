#version 330 core

// Portable reference vertex shader. A bgfx integration may translate this
// source or use the same uniforms in its platform-specific shader variant.
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;

// Optional native-instancing stream.  The CPU contract is 64 bytes per
// instance: a 4x4 model matrix followed by RGBA albedo/material parameters.
// Backends that do not expose instancing keep these attributes disabled and
// use the regular uniforms below.
layout(location = 3) in vec4 a_instance_model_row0;
layout(location = 4) in vec4 a_instance_model_row1;
layout(location = 5) in vec4 a_instance_model_row2;
layout(location = 6) in vec4 a_instance_model_row3;
layout(location = 7) in vec4 a_instance_albedo;

uniform int u_use_instance_data;

uniform mat4 u_model;
uniform mat4 u_viewProjection;

out vec3 v_worldPosition;
out vec3 v_worldNormal;
out vec2 v_uv;

void main() {
    mat4 instanceModel = mat4(a_instance_model_row0,
                              a_instance_model_row1,
                              a_instance_model_row2,
                              a_instance_model_row3);
    mat4 model = u_use_instance_data != 0 ? instanceModel : u_model;
    vec4 worldPosition = model * vec4(a_position, 1.0);
    v_worldPosition = worldPosition.xyz;
    v_worldNormal = mat3(model) * a_normal;
    v_uv = a_uv;
    gl_Position = u_viewProjection * worldPosition;
}
