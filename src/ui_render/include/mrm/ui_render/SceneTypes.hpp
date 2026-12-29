#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace mrm::ui_render {

struct Vec3 {
    float x{0.0F};
    float y{0.0F};
    float z{0.0F};
};

struct Quat {
    float x{0.0F};
    float y{0.0F};
    float z{0.0F};
    float w{1.0F};
};

struct ColorRgba {
    float r{1.0F};
    float g{1.0F};
    float b{1.0F};
    float a{1.0F};
};

using EntityId = std::uint64_t;

enum class EntityKind : std::uint8_t {
    BallGenerator,
    BoxGenerator,
    Killer,
    Track,
    Treadmill,
    StairLifter,
    VerticalLifter,
    Contraption,
    Ball,
    Box,
    Wall,
};

struct BallInstance {
    Vec3 position{};
    Quat rotation{};
    float radius{0.5F};
    ColorRgba color{};
    EntityId entity_id{0};
};

struct BoxInstance {
    Vec3 position{};
    Quat rotation{};
    Vec3 half_extents{0.5F, 0.5F, 0.5F};
    ColorRgba color{};
    EntityId entity_id{0};
};

struct StaticMeshBatch {
    std::vector<float> positions;
    std::vector<std::uint32_t> indices;
    ColorRgba color{};
    EntityId entity_id{0};
    // Optional vertex attributes/material metadata appended after the legacy
    // fields so old aggregate initializers remain source-compatible.
    std::vector<float> normals;
    std::vector<float> uvs;
    std::uint32_t material_kind{0U};
    float conveyor_speed{0.0F};
    float alpha{1.0F};
    bool translucent{false};
};

struct DebugLine {
    Vec3 from{};
    Vec3 to{};
    ColorRgba color{};
    float width{1.0F};
};

struct SceneObjectSummary {
    std::string uuid;
    std::string name;
    EntityKind kind{EntityKind::Wall};
    Vec3 position{};
    Vec3 half_extents{0.5F, 0.5F, 0.5F};
    Vec3 track_start{};
    Vec3 track_finish{};
    float track_width{1.2F};
    float track_speed{0.0F};
    bool side_walls{false};
    bool start_endcap{true};
    bool finish_endcap{true};
    bool motor_enabled{false};
    float motor_frequency{1.0F};
    float lifter_height{0.5F};
    float lifter_angle{0.0F};
    // Appended Wave 6 inspector fields:
    float track_finish_width{1.2F};
    int track_sections{16};
    std::string profile_str{"10,0,4,2,0,2,0,8,0,8,0,10,4"};
    bool motor_reversed{false};
    int motor_cogs{4};
    bool generator_on{true};
    bool generator_unlimited{true};
    int generator_count{50};
    float seconds_per_item{0.6F};
    float item_size{0.25F};
    std::uint8_t color_mode{0U};
    std::uint8_t fixed_color{0U};
    int lifter_steps{6};
};

struct RenderSceneSnapshot {
    std::vector<BallInstance> balls;
    std::vector<BoxInstance> boxes;
    std::vector<StaticMeshBatch> static_meshes;
    std::vector<DebugLine> debug_lines;
    std::size_t frame_number{0};
    float simulation_time{0.0F};
    float fps{0.0F};
    bool simulation_running{false};
    std::vector<SceneObjectSummary> editor_objects{};
    std::string active_sample_name{"Studio Showcase"};
};

struct CameraState {
    std::string name;
    Vec3 position{};
    Quat orientation{};
};

struct OrbitCameraState {
    Vec3 target{};
    Vec3 pan{};
    float yaw{0.72F};
    float pitch{0.58F};
    float distance{22.0F};
};

} // namespace mrm::ui_render
