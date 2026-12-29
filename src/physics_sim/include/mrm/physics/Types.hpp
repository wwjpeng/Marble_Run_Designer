#pragma once

#include <cstdint>
#include <vector>
#include <array>
#include <cmath>

namespace mrm::physics {

using EntityId = uint64_t;

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    float Dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    Vec3 Cross(const Vec3& o) const {
        return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
    }
    float LengthSq() const { return x * x + y * y + z * z; }
    float Length() const { return std::sqrt(LengthSq()); }
    Vec3 Normalized() const {
        float l = Length();
        return l > 1e-6f ? Vec3{x / l, y / l, z / l} : Vec3{0.0f, 1.0f, 0.0f};
    }
    Vec3 NormalizedOrZero() const {
        float lsq = LengthSq();
        if (lsq <= 1e-8f) return {0.0f, 0.0f, 0.0f};
        float l = std::sqrt(lsq);
        return {x / l, y / l, z / l};
    }
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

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

enum class EntityKind : uint8_t {
    Unknown = 0,
    Ball,
    Box,
    Track,
    Conveyor,
    Wall,
    Motor,
    Lifter,
    Contraption,
    Trigger,
    Killer,
    Bumper
};

// Bitmask for Trigger::triggeredby
namespace TriggerMask {
    constexpr uint32_t Ball        = 1u << 0;
    constexpr uint32_t Box         = 1u << 1;
    constexpr uint32_t Contraption = 1u << 2;
    constexpr uint32_t ColorShift  = 8u; // bits 8..14 for 7 colors, 0xFF00 = any color
    constexpr uint32_t AnyColor    = 0x7Fu << ColorShift;
}

struct BodyMeta {
    EntityId entity_id = 0;
    EntityKind kind = EntityKind::Unknown;
    ColorId color_id = ColorId::White;
    uint8_t size_class = 0;
    float conveyor_speed = 0.0f; // signed tangential speed along spline
    uint32_t trigger_mask = 0;   // for Trigger/Killer: what it detects
    EntityId target_part_id = 0; // for Trigger: target contraption part
    float radius = 0.25f;
    Vec3 half_extents{0.25f, 0.25f, 0.25f};
    Vec3 local_center{0.0f, 0.0f, 0.0f};
};

enum class DeferredEventType : uint8_t {
    KillerHit = 0,
    TriggerHit = 1
};

struct DeferredEvent {
    uint64_t tick = 0;
    DeferredEventType event_type = DeferredEventType::KillerHit;
    EntityId sensor_entity_id = 0;
    EntityId other_entity_id = 0;

    bool operator<(const DeferredEvent& o) const {
        if (tick != o.tick) return tick < o.tick;
        if (event_type != o.event_type) return static_cast<uint8_t>(event_type) < static_cast<uint8_t>(o.event_type);
        if (sensor_entity_id != o.sensor_entity_id) return sensor_entity_id < o.sensor_entity_id;
        return other_entity_id < o.other_entity_id;
    }
    bool operator==(const DeferredEvent& o) const {
        return tick == o.tick && event_type == o.event_type &&
               sensor_entity_id == o.sensor_entity_id && other_entity_id == o.other_entity_id;
    }
};

struct RenderMesh {
    std::vector<Vec3> vertices;
    std::vector<Vec3> normals;
    std::vector<uint32_t> indices;
    std::vector<Vec3> triangle_tangents; // per-triangle tangent for conveyors
};

struct BodySnapshot {
    EntityId entity_id = 0;
    EntityKind kind = EntityKind::Unknown;
    ColorId color_id = ColorId::White;
    Vec3 pos;
    Quat rot;
    Vec3 scale{1.0f, 1.0f, 1.0f};
    float radius = 0.25f;
    Vec3 half_extents{0.25f, 0.25f, 0.25f};
    Vec3 local_center{0.0f, 0.0f, 0.0f};
};

struct SimulationSnapshot {
    uint64_t tick = 0;
    std::vector<BodySnapshot> bodies;
    uint64_t state_hash = 0;
};

} // namespace mrm::physics
