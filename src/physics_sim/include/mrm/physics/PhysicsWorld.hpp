#pragma once

#include "mrm/physics/Types.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <memory>
#include <vector>
#include <functional>

namespace mrm::physics {

namespace ObjectLayers {
    static constexpr JPH::ObjectLayer LAYER_STATIC          = 0;
    static constexpr JPH::ObjectLayer LAYER_DYNAMIC         = 1;
    static constexpr JPH::ObjectLayer LAYER_KINEMATIC_SOLID = 2;
    static constexpr JPH::ObjectLayer LAYER_SENSOR          = 3;
    static constexpr JPH::ObjectLayer LAYER_KILLER          = 4;
    static constexpr JPH::ObjectLayer NUM_LAYERS            = 5;
}

namespace BroadPhaseLayers {
    static constexpr JPH::BroadPhaseLayer BP_NON_MOVING(0);
    static constexpr JPH::BroadPhaseLayer BP_MOVING(1);
    static constexpr JPH::BroadPhaseLayer BP_SENSOR(2);
    static constexpr JPH::uint NUM_LAYERS = 3;
}

struct PhysicsConfig {
    float fixed_dt = 1.0f / 60.0f;
    int collision_steps = 2;
    float gravity_y = -9.81f;
    float world_kill_y = -100.0f;
    uint64_t world_seed = 42;
    uint32_t max_bodies = 32768;
    uint32_t max_body_pairs = 65536;
    uint32_t max_contact_constraints = 65536;
    uint32_t temp_allocator_bytes = 64 * 1024 * 1024;
    int worker_threads = -1; // -1 = auto
};

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    bool Init(const PhysicsConfig& config = {});
    void Shutdown();

    // Advance simulation by one fixed_dt step (or custom dt if > 0)
    void Step(float dt_override = -1.0f);

    // Body creation
    EntityId CreateBall(const Vec3& pos, float radius, ColorId color, uint8_t size_class = 0, const Vec3& initial_vel = {});
    EntityId CreateBox(const Vec3& pos, const Vec3& half_extents, const Quat& rot, ColorId color, uint8_t size_class = 0);
    EntityId CreateStaticTrack(const JPH::ShapeRefC& shape, const Vec3& pos = {}, const Quat& rot = {}, EntityKind kind = EntityKind::Track);
    EntityId CreateConveyor(const JPH::ShapeRefC& shape, float signed_speed, const std::vector<Vec3>& section_tangents, uint32_t sections, const Vec3& pos = {}, const Quat& rot = {});
    EntityId CreateKinematicSolid(const JPH::ShapeRefC& shape, const Vec3& pos, const Quat& rot, EntityKind kind = EntityKind::Contraption);
    EntityId CreateTriggerSensor(const JPH::ShapeRefC& shape, const Vec3& pos, const Quat& rot, uint32_t trigger_mask, EntityId target_part_id);
    EntityId CreateKillerSensor(const JPH::ShapeRefC& shape, const Vec3& pos, const Quat& rot, uint32_t kill_mask = TriggerMask::Ball | TriggerMask::Box);

    void DestroyBody(EntityId id);

    // Kinematic control
    void MoveKinematic(EntityId id, const Vec3& target_pos, const Quat& target_rot, float dt);
    void TeleportBody(EntityId id, const Vec3& pos, const Quat& rot);

    // Wake policy (INV-05): wake sleeping dynamic bodies in expanded AABB
    void ActivateBodiesInAABox(const Vec3& min_pt, const Vec3& max_pt, float expand = 0.1f);

    // Queries & Snapshots
    bool GetBodyTransform(EntityId id, Vec3& out_pos, Quat& out_rot) const;
    bool GetBodyVelocity(EntityId id, Vec3& out_lin_vel, Vec3& out_ang_vel) const;
    bool HasBody(EntityId id) const;
    size_t GetActiveDynamicCount() const;
    uint64_t GetTick() const;

    const SimulationSnapshot& GetSnapshot() const;
    uint64_t ComputeCanonicalStateHash() const;

    // Trigger callback for ContraptionVM integration
    using TriggerCallback = std::function<void(EntityId target_part_id, EntityId sensor_id, EntityId other_id)>;
    void SetTriggerCallback(TriggerCallback cb);

    // Access drained events from last step (for testing/inspection)
    const std::vector<DeferredEvent>& GetLastDrainedEvents() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace mrm::physics
