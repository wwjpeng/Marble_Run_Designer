#pragma once

#include "mrm/physics/Types.hpp"
#include "mrm/physics/PhysicsWorld.hpp"
#include <optional>
#include <random>
#include <vector>

namespace mrm::physics {

enum class ColorMode : uint8_t {
    Fixed = 0,
    Random = 1,
    SizeMapped = 2
};

struct GeneratorConfig {
    uint64_t uuid = 1;
    Vec3 position{0.0f, 5.0f, 0.0f};
    bool turned_on = true;
    bool unlimited = true;
    uint32_t count = 10;
    float seconds_per_item = 0.5f;
    float size = 0.25f; // radius for ball, half-extent for box
    ColorMode color_mode = ColorMode::Random;
    ColorId fixed_color = ColorId::Red;
};

class ItemGenerator {
public:
    ItemGenerator(const GeneratorConfig& cfg, bool is_box, uint64_t world_seed);

    void Step(PhysicsWorld& world, float dt);
    void Reset(uint64_t world_seed);
    uint32_t GetSpawnedCount() const { return spawned_count_; }

private:
    GeneratorConfig cfg_;
    bool is_box_ = false;
    std::mt19937_64 rng_;
    float timer_ = 0.0f;
    uint32_t spawned_count_ = 0;
};

struct TrackMotorConfig {
    Vec3 start_pos{0.0f, 0.0f, 0.0f};
    Vec3 finish_pos{10.0f, 0.0f, 0.0f};
    float width = 1.0f;
    float finish_width = 1.0f;
    bool start_horizontal = true;
    bool finish_horizontal = true;
    std::optional<Vec3> start_tangent;
    std::optional<Vec3> finish_tangent;
    bool enabled = true;
    bool reversed = false;
    uint32_t cogs = 4;
    float frequency = 0.5f; // cycles per second
};

class TrackMotor {
public:
    void Init(PhysicsWorld& world, const TrackMotorConfig& cfg);
    void Step(PhysicsWorld& world, float dt);

private:
    TrackMotorConfig cfg_;
    std::vector<EntityId> cog_ids_;
    float phase_ = 0.0f;
};

struct StairstepLifterConfig {
    Vec3 base_pos{0.0f, 0.0f, 0.0f};
    float width = 1.5f;
    uint32_t steps = 6;
    float step_height = 0.4f;
    float frequency = 0.5f;
    float rotation_y_deg = 0.0f;
};

class StairstepLifter {
public:
    void Init(PhysicsWorld& world, const StairstepLifterConfig& cfg);
    void Step(PhysicsWorld& world, float dt);

private:
    StairstepLifterConfig cfg_;
    std::vector<EntityId> step_ids_;
    float time_ = 0.0f;
};

struct VerticalLifterConfig {
    Vec3 base_pos{0.0f, 0.0f, 0.0f};
    float width = 1.2f;
    uint32_t steps = 5;
    float step_spacing = 1.0f;
    float frequency = 0.25f;
    float rotation_y_deg = 0.0f;
    Vec3 dump_direction{1.0f, 0.0f, 0.0f};
};

class VerticalLifter {
public:
    void Init(PhysicsWorld& world, const VerticalLifterConfig& cfg);
    void Step(PhysicsWorld& world, float dt);

private:
    VerticalLifterConfig cfg_;
    std::vector<EntityId> platform_ids_;
    float phase_ = 0.0f;
};

} // namespace mrm::physics
