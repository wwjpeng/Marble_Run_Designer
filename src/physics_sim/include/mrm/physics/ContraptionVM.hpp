#pragma once

#include "mrm/physics/Types.hpp"
#include "mrm/physics/PhysicsWorld.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <string>
#include <vector>
#include <unordered_map>

namespace mrm::physics {

enum class MoveOpType : uint8_t {
    Slide,
    Rotate,
    Pause,
    Rekindle
};

struct MoveOp {
    MoveOpType type = MoveOpType::Pause;
    Vec3 vec{0.0f, 0.0f, 0.0f};   // Slide direction (normalized) or Rotate axis (normalized)
    Vec3 origin{0.0f, 0.0f, 0.0f}; // Rotate origin
    float speed = 1.0f;           // Slide speed (m/s) or Rotate speed (deg/s)
    float amount = 0.0f;          // Slide distance (m), Rotate angle (deg), or Pause time (s)
    uint32_t rekindle_count = 0;  // Max clones for Rekindle (<= 1000, INV-06)
};

enum class LifecycleMode : uint8_t {
    LoopContinuous,
    ResetToOrigin,
    OneTimeHold,
    DestroyOnEnd
};

enum class ActivationMethod : uint8_t {
    AutoStart,
    Trigger
};

enum class VMState : uint8_t {
    Idle,
    Running,
    Paused,
    Finished
};

struct ContraptionPartDef {
    std::string name;
    ActivationMethod activation = ActivationMethod::AutoStart;
    LifecycleMode lifecycle = LifecycleMode::LoopContinuous;
    Vec3 initial_pos{0.0f, 0.0f, 0.0f};
    Quat initial_rot{0.0f, 0.0f, 0.0f, 1.0f};
    JPH::ShapeRefC shape;
    std::vector<MoveOp> ops;
};

struct ContraptionInstance {
    EntityId entity_id = 0;
    uint32_t def_index = 0;
    uint32_t source_group_id = 0;
    size_t pc = 0;
    float progress = 0.0f;
    VMState state = VMState::Idle;
    Vec3 current_pos{0.0f, 0.0f, 0.0f};
    Quat current_rot{0.0f, 0.0f, 0.0f, 1.0f};
    bool rekindled_at_pc = false;
};

class ContraptionVM {
public:
    static constexpr uint32_t kMaxRekindleCount = 1000; // INV-06

    // Register a part definition and spawn its initial instance in PhysicsWorld
    EntityId AddPart(PhysicsWorld& world, const ContraptionPartDef& def);

    // Trigger all parts matching name (IDLE -> RUNNING)
    void TriggerByName(const std::string& name);
    void TriggerById(EntityId part_id);

    // Advance all active instances deterministically (sorted by entity_id)
    void Step(PhysicsWorld& world, float dt);

    void Clear();
    size_t GetInstanceCount() const { return instances_.size(); }

private:
    std::vector<ContraptionPartDef> defs_;
    std::unordered_map<std::string, std::vector<uint32_t>> name_to_defs_;
    std::vector<ContraptionInstance> instances_;
    std::unordered_map<uint32_t, uint32_t> group_rekindle_counts_;
};

} // namespace mrm::physics
