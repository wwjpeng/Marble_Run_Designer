#pragma once

#include "mrm/ir_io/limits.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mrm::ir_io {

// 7-color palette matching #12 Art Spec & DSL color names
enum class ColorId : uint8_t {
    Red = 0,
    Orange = 1,
    Yellow = 2,
    Green = 3,
    Blue = 4,
    White = 5,
    Purple = 6,
    Any = 255
};

struct ColorRGBA {
    uint8_t r = 255, g = 255, b = 255, a = 255;
};

inline constexpr std::array<ColorRGBA, 7> kColorPalette = {{
    {0xE6, 0x39, 0x46, 0xFF}, // Red    #E63946
    {0xF7, 0x7F, 0x00, 0xFF}, // Orange #F77F00
    {0xFF, 0xD1, 0x66, 0xFF}, // Yellow #FFD166
    {0x2A, 0x9D, 0x8F, 0xFF}, // Green  #2A9D8F
    {0x25, 0x63, 0xEB, 0xFF}, // Blue   #2563EB
    {0xF1, 0xF5, 0xF9, 0xFF}, // White  #F1F5F9
    {0x8B, 0x5C, 0xF6, 0xFF}, // Purple #8B5CF6
}};

std::string_view color_to_string(ColorId c) noexcept;
std::optional<ColorId> parse_color(std::string_view s) noexcept;

enum class ColorMode : uint8_t {
    Fixed = 0,
    Random = 1,
    SizeMapped = 2
};

// M04: 2D Track Profile
struct Segment2D {
    float x0 = 0.0f, y0 = 0.0f;
    float x1 = 0.0f, y1 = 0.0f;
    bool operator==(const Segment2D&) const = default;
};

struct TrackProfile2D {
    float grid_size = 10.0f;
    std::vector<Segment2D> segments;

    void invert() noexcept; // x' = G - x
    std::string to_string() const;
    static std::optional<TrackProfile2D> parse(std::string_view text);
    static std::vector<std::pair<std::string, TrackProfile2D>> builtin_samples();
    bool operator==(const TrackProfile2D&) const = default;
};

// M02: Generators
enum class GeneratorKind : uint8_t {
    Ball = 0,
    Box = 1
};

struct GeneratorParams {
    GeneratorKind kind = GeneratorKind::Ball;
    bool turned_on = true;
    bool unlimited = true;
    int32_t count = 10;
    float seconds_per_item = 1.0f;
    float size = 0.4f;
    Vec3 box_dimensions{0.4f, 0.4f, 0.4f};
    ColorMode color_mode = ColorMode::Fixed;
    ColorId fixed_color = ColorId::Red;
    bool operator==(const GeneratorParams&) const = default;
};

// M03 & M05: Tracks, Conveyors, Motors
enum class TrackKind : uint8_t {
    Track = 0,
    Treadmill = 1
};

enum class TrackOrientation : uint8_t {
    Horizontal = 0,
    Vertical = 1
};

struct MotorParams {
    bool enabled = false;
    bool reversed = false;
    int32_t cogs = 4;
    float frequency = 1.0f;
    bool operator==(const MotorParams&) const = default;
};

struct TrackParams {
    TrackKind kind = TrackKind::Track;
    Vec3 start_pos{0.0f, 0.0f, 0.0f};
    Vec3 finish_pos{5.0f, 0.0f, 0.0f};
    float start_width = 1.0f;
    float finish_width = 1.0f;
    TrackOrientation start_orientation = TrackOrientation::Horizontal;
    TrackOrientation finish_orientation = TrackOrientation::Horizontal;
    int32_t sections = 12;
    TrackProfile2D cross_section;
    float conveyor_speed = 2.0f;
    bool has_left_wall = false;
    bool has_right_wall = false;
    int32_t wall_stack_count = 1;
    MotorParams motor;
    bool operator==(const TrackParams&) const = default;
};

// M05: Lifters
enum class LifterKind : uint8_t {
    Stairstep = 0,
    Vertical = 1
};

struct LifterParams {
    LifterKind kind = LifterKind::Stairstep;
    float width = 1.0f;
    int32_t steps = 5;
    float step_height = 0.5f;   // Stairstep
    float step_spacing = 1.0f;  // Vertical
    float frequency = 1.0f;
    float rotation_deg = 0.0f;
    Vec3 dump_direction{1.0f, 0.0f, 0.0f};
    bool operator==(const LifterParams&) const = default;
};

// M06: Contraption DSL & VM
enum class ContraptionPartType : uint8_t {
    Track = 0,
    Trigger = 1
};

enum class ActivationMethod : uint8_t {
    Autostart = 0,
    Trigger = 1
};

enum class LifecycleMode : uint8_t {
    LoopContinuous = 0,
    ResetToOrigin = 1,
    OneTimeHold = 2,
    DestroyOnEnd = 3
};

struct ContraptionShape {
    // 2-point rect (count=2), 3-point tri (count=3), 4-point quad (count=4)
    // Stored in canonical Y-up world coordinates after import!
    uint8_t point_count = 2;
    std::array<Vec3, 4> points{};
    bool operator==(const ContraptionShape&) const = default;
};

enum class TriggerEntityKind : uint8_t {
    Ball = 0,
    Box = 1,
    Contraption = 2
};

struct TriggerSelector {
    TriggerEntityKind kind = TriggerEntityKind::Ball;
    ColorId color = ColorId::Any;
    bool operator==(const TriggerSelector&) const = default;
};

enum class MovementOpType : uint8_t {
    Slide = 0,
    Rotate = 1,
    Pause = 2,
    Rekindle = 3
};

struct MovementOp {
    MovementOpType type = MovementOpType::Pause;
    Vec3 direction_or_axis{0.0f, 1.0f, 0.0f};
    Vec3 origin{0.0f, 0.0f, 0.0f};
    float speed = 1.0f;
    float distance_or_angle = 0.0f; // distance (m) for Slide, angle (deg) for Rotate
    float pause_seconds = 0.0f;
    int32_t rekindle_count = 0;
    bool operator==(const MovementOp&) const = default;
};

struct ContraptionPart {
    std::string name;
    ContraptionPartType type = ContraptionPartType::Track;
    ActivationMethod activation = ActivationMethod::Autostart;
    std::vector<ContraptionShape> shapes;
    std::string trigger_target;
    std::vector<TriggerSelector> triggered_by;
    std::vector<MovementOp> movement;
    LifecycleMode lifecycle = LifecycleMode::LoopContinuous;
    bool operator==(const ContraptionPart&) const = default;
};

struct ContraptionDef {
    std::vector<ContraptionPart> parts;
    bool operator==(const ContraptionDef&) const = default;
};

// Scene Objects
enum class SceneObjectType : uint8_t {
    BallGenerator = 0,
    BoxGenerator = 1,
    Killer = 2,
    Track = 3,
    Treadmill = 4,
    StairstepLifter = 5,
    VerticalLifter = 6,
    Contraption = 7,
    ExternalMesh = 8
};

struct SceneObject {
    std::string uuid;
    SceneObjectType type = SceneObjectType::Track;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation{0.0f, 0.0f, 0.0f, 1.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    uint16_t group_mask = 0; // bits 1..9

    GeneratorParams generator;
    TrackParams track;
    LifterParams lifter;
    ContraptionDef contraption;
    std::string mesh_asset_id;
    bool operator==(const SceneObject&) const = default;
};

struct CameraSlot {
    std::string name = "main";
    bool is_main = true;
    Vec3 position{0.0f, 5.0f, 10.0f};
    Quat rotation{0.0f, 0.0f, 0.0f, 1.0f};
    bool operator==(const CameraSlot&) const = default;
};

struct SceneMetadata {
    std::string name = "Untitled";
    std::string author;
    std::string created_at;
    uint64_t world_seed = 42;
    float world_kill_y = -100.0f;
    bool high_precision_physics = false;
    bool operator==(const SceneMetadata&) const = default;
};

struct SceneIR {
    std::string format_version = "1.0.0";
    SceneMetadata metadata;
    std::vector<SceneObject> objects;
    std::array<std::vector<std::string>, 9> groups; // 1..9 -> object UUIDs
    std::vector<CameraSlot> cameras;
    std::unordered_map<std::string, std::string> assets; // asset_id -> path or hash
    bool operator==(const SceneIR&) const = default;
};

} // namespace mrm::ir_io
