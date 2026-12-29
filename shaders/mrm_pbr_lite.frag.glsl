#version 330 core

// Palette: red E63946, orange F77F00, yellow FFD166, green 2A9D8F,
// blue 2563EB, white F1F5F9, purple 8B5CF6 (sRGB).
const vec3 PALETTE[7] = vec3[7](
    vec3(230.0, 57.0, 70.0) / 255.0,
    vec3(247.0, 127.0, 0.0) / 255.0,
    vec3(255.0, 209.0, 102.0) / 255.0,
    vec3(42.0, 157.0, 143.0) / 255.0,
    vec3(37.0, 99.0, 235.0) / 255.0,
    vec3(241.0, 245.0, 249.0) / 255.0,
    vec3(139.0, 92.0, 246.0) / 255.0
);

// PBR-lite defaults: marbles (0.15 metallic, 0.12 roughness, 0.25 rim),
// boxes (0.00, 0.58), static tracks (0.35, 0.48), walls (0.50, 0.42),
// belts (0.00, 0.85), and machined steel (0.70, 0.32).
const vec3 STATIC_TRACK = vec3(43.0, 48.0, 58.0) / 255.0;
const vec3 TRACK_WALL = vec3(82.0, 91.0, 107.0) / 255.0;
const vec3 TRACK_WALL_EDGE = vec3(122.0, 134.0, 154.0) / 255.0;
const vec3 CONVEYOR_BELT = vec3(30.0, 34.0, 41.0) / 255.0;
const vec3 CONVEYOR_CHEVRON = vec3(100.0, 116.0, 139.0) / 255.0;
const vec3 GIZMO_SELECTED = vec3(56.0, 189.0, 248.0) / 255.0;
const vec3 GIZMO_SNAP = vec3(74.0, 222.0, 128.0) / 255.0;
const vec3 GIZMO_START = vec3(42.0, 212.0, 191.0) / 255.0;
const vec3 GIZMO_FINISH = vec3(245.0, 158.0, 11.0) / 255.0;

in vec3 v_worldPosition;
in vec3 v_worldNormal;
in vec2 v_uv;

uniform int u_paletteIndex;
uniform float u_metallic;
uniform float u_roughness;
uniform float u_fresnelRim;
uniform float u_time;
uniform float u_conveyorVelocity; // signed tangent velocity, units per second
uniform int u_isConveyor;
uniform vec4 u_emissive;
uniform float u_alpha;
uniform int u_use_instance_data;
uniform vec4 u_instance_albedo;

layout(location = 0) out vec4 o_color;

void main() {
    int safePaletteIndex = clamp(u_paletteIndex, 0, 6);
    vec3 albedo = u_use_instance_data != 0
                      ? u_instance_albedo.rgb
                      : PALETTE[safePaletteIndex];
    vec2 uv = v_uv;
    if (u_isConveyor != 0) {
        uv.x += u_conveyorVelocity * u_time;
        // A compact chevron-like stripe signal; speed follows signed velocity.
        float chevron = step(0.72, fract(uv.x * 4.0 + uv.y * 0.5));
        albedo = mix(CONVEYOR_BELT, CONVEYOR_CHEVRON, chevron);
    }
    vec3 n = normalize(v_worldNormal);
    if (length(v_worldNormal) < 0.0001) {
        n = vec3(0.0, 1.0, 0.0);
    }
    vec3 lightDirection = normalize(vec3(0.45, 0.78, 0.35));
    float diffuse = max(dot(n, lightDirection), 0.0);
    float specular = mix(0.04, 0.9, u_metallic) * pow(diffuse, mix(8.0, 64.0, 1.0 - u_roughness));
    float rim = u_fresnelRim * pow(1.0 - max(dot(n, normalize(-v_worldPosition)), 0.0), 3.0);
    vec3 color = albedo * (0.28 + 0.72 * diffuse) + specular + rim + u_emissive.rgb;
    o_color = vec4(color, clamp(u_alpha, 0.0, 1.0));
}
