#include "mrm/physics/PhysicsWorld.hpp"

#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace mrm::physics {

namespace {

std::mutex g_jolt_init_mutex;
int g_jolt_ref_count = 0;

void EnsureJoltInit() {
    std::lock_guard<std::mutex> lock(g_jolt_init_mutex);
    if (g_jolt_ref_count++ == 0) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
}

void EnsureJoltShutdown() {
    std::lock_guard<std::mutex> lock(g_jolt_init_mutex);
    if (g_jolt_ref_count > 0 && --g_jolt_ref_count == 0) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

inline JPH::RVec3 ToJPH(const Vec3& v) { return JPH::RVec3(v.x, v.y, v.z); }
inline JPH::Vec3 ToJPHf(const Vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
inline JPH::Quat ToJPH(const Quat& q) {
    JPH::Quat jq(q.x, q.y, q.z, q.w);
    return jq.LengthSq() > 1e-12f ? jq.Normalized() : JPH::Quat::sIdentity();
}
inline Vec3 FromJPH(const JPH::RVec3& v) { return {static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ())}; }
inline Quat FromJPH(const JPH::Quat& q) { return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}; }

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        switch (inLayer) {
            case ObjectLayers::LAYER_STATIC: return BroadPhaseLayers::BP_NON_MOVING;
            case ObjectLayers::LAYER_DYNAMIC:
            case ObjectLayers::LAYER_KINEMATIC_SOLID: return BroadPhaseLayers::BP_MOVING;
            case ObjectLayers::LAYER_SENSOR:
            case ObjectLayers::LAYER_KILLER: return BroadPhaseLayers::BP_SENSOR;
            default: return BroadPhaseLayers::BP_NON_MOVING;
        }
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer)) {
            case 0: return "BP_NON_MOVING";
            case 1: return "BP_MOVING";
            case 2: return "BP_SENSOR";
            default: return "UNKNOWN";
        }
    }
#endif
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
            case ObjectLayers::LAYER_STATIC:
                return inLayer2 == BroadPhaseLayers::BP_MOVING;
            case ObjectLayers::LAYER_DYNAMIC:
                return true;
            case ObjectLayers::LAYER_KINEMATIC_SOLID:
                return inLayer2 == BroadPhaseLayers::BP_MOVING || inLayer2 == BroadPhaseLayers::BP_SENSOR;
            case ObjectLayers::LAYER_SENSOR:
            case ObjectLayers::LAYER_KILLER:
                return inLayer2 == BroadPhaseLayers::BP_MOVING;
            default:
                return false;
        }
    }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        switch (inObject1) {
            case ObjectLayers::LAYER_STATIC:
                return inObject2 == ObjectLayers::LAYER_DYNAMIC;
            case ObjectLayers::LAYER_DYNAMIC:
                return true;
            case ObjectLayers::LAYER_KINEMATIC_SOLID:
                return inObject2 == ObjectLayers::LAYER_DYNAMIC || inObject2 == ObjectLayers::LAYER_SENSOR;
            case ObjectLayers::LAYER_SENSOR:
                return inObject2 == ObjectLayers::LAYER_DYNAMIC || inObject2 == ObjectLayers::LAYER_KINEMATIC_SOLID;
            case ObjectLayers::LAYER_KILLER:
                return inObject2 == ObjectLayers::LAYER_DYNAMIC;
            default:
                return false;
        }
    }
};

bool MatchesTriggerMask(uint32_t mask, const BodyMeta& other) {
    bool kind_ok = false;
    if (other.kind == EntityKind::Ball && (mask & TriggerMask::Ball)) kind_ok = true;
    if (other.kind == EntityKind::Box && (mask & TriggerMask::Box)) kind_ok = true;
    if ((other.kind == EntityKind::Contraption || other.kind == EntityKind::Motor || other.kind == EntityKind::Lifter) &&
        (mask & TriggerMask::Contraption)) {
        kind_ok = true;
    }
    if (!kind_ok) return false;

    uint32_t color_bits = (mask >> TriggerMask::ColorShift) & 0x7Fu;
    if (color_bits == 0 || color_bits == 0x7Fu) return true; // Any color
    if (other.color_id == ColorId::Any) return true;
    uint8_t cidx = static_cast<uint8_t>(other.color_id);
    if (cidx >= 7) return false;
    uint32_t cbit = 1u << cidx;
    return (color_bits & cbit) != 0;
}

uint64_t Fnv1aMix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

uint64_t FloatBits(float f) {
    if (f == 0.0f) f = 0.0f; // canonicalize -0.0f
    uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    return static_cast<uint64_t>(u);
}

} // namespace

struct ConveyorData {
    std::vector<Vec3> section_tangents;
    uint32_t sections = 1;
};

struct PhysicsWorld::Impl final : public JPH::ContactListener {
    bool initialized = false;
    PhysicsConfig config;
    BPLayerInterfaceImpl bp_interface;
    ObjectVsBroadPhaseLayerFilterImpl obj_vs_bp_filter;
    ObjectLayerPairFilterImpl obj_pair_filter;

    std::unique_ptr<JPH::TempAllocatorImpl> temp_allocator;
    std::unique_ptr<JPH::JobSystemThreadPool> job_system;
    std::unique_ptr<JPH::PhysicsSystem> physics_system;

    uint64_t tick = 0;
    EntityId next_entity_id = 1;

    std::unordered_map<EntityId, JPH::BodyID> entity_to_body;
    std::vector<BodyMeta> meta_staging;
    std::vector<BodyMeta> meta_step_readonly; // immutable during Step(), O(1) indexed by EntityId
    std::unordered_map<EntityId, ConveyorData> conveyor_data;
    std::unordered_map<EntityId, ConveyorData> conveyor_step_readonly;

    std::mutex event_mutex;
    std::vector<DeferredEvent> event_queue;
    std::vector<DeferredEvent> last_drained_events;
    TriggerCallback trigger_cb;

    SimulationSnapshot snapshots[2];
    int active_snapshot = 0;

    void HandleContact(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings) {
        EntityId id1 = static_cast<EntityId>(inBody1.GetUserData());
        EntityId id2 = static_cast<EntityId>(inBody2.GetUserData());

        if (id1 >= meta_step_readonly.size() || id2 >= meta_step_readonly.size()) return;
        const BodyMeta& m1 = meta_step_readonly[id1];
        const BodyMeta& m2 = meta_step_readonly[id2];
        if (m1.kind == EntityKind::Unknown || m2.kind == EntityKind::Unknown) return;

        // Conveyor tangential surface velocity
        if (m1.kind == EntityKind::Conveyor || m2.kind == EntityKind::Conveyor) {
            ioSettings.mCombinedFriction = 0.85f;
            ioSettings.mCombinedRestitution = 0.0f;

            Vec3 n{inManifold.mWorldSpaceNormal.GetX(), inManifold.mWorldSpaceNormal.GetY(), inManifold.mWorldSpaceNormal.GetZ()};
            auto compute_surf_vel = [&](const BodyMeta& m, const JPH::Body& body, const JPH::SubShapeID& sub_id) -> Vec3 {
                if (m.kind != EntityKind::Conveyor) return {0.0f, 0.0f, 0.0f};
                Vec3 T_world{1.0f, 0.0f, 0.0f};
                auto cit = conveyor_step_readonly.find(m.entity_id);
                if (cit != conveyor_step_readonly.end() && !cit->second.section_tangents.empty()) {
                    uint32_t sec_idx = 0;
                    if (body.GetShape()->GetSubType() == JPH::EShapeSubType::Mesh) {
                        sec_idx = static_cast<const JPH::MeshShape*>(body.GetShape())->GetTriangleUserData(sub_id);
                    }
                    if (sec_idx < cit->second.section_tangents.size()) {
                        T_world = cit->second.section_tangents[sec_idx];
                    } else {
                        T_world = cit->second.section_tangents[0];
                    }
                }
                Vec3 T_proj = (T_world - n * T_world.Dot(n)).NormalizedOrZero();
                return T_proj * m.conveyor_speed;
            };

            Vec3 v1 = compute_surf_vel(m1, inBody1, inManifold.mSubShapeID1);
            Vec3 v2 = compute_surf_vel(m2, inBody2, inManifold.mSubShapeID2);
            Vec3 rel = v2 - v1;
            ioSettings.mRelativeLinearSurfaceVelocity = JPH::Vec3(rel.x, rel.y, rel.z);
        }

        // Sensors (Trigger / Killer) -> DeferredEventQueue (INV-02)
        auto check_sensor = [&](const BodyMeta& sensor, const BodyMeta& other) {
            if (sensor.kind == EntityKind::Killer) {
                if (MatchesTriggerMask(sensor.trigger_mask, other)) {
                    std::lock_guard<std::mutex> lock(event_mutex);
                    event_queue.push_back({tick, DeferredEventType::KillerHit, sensor.entity_id, other.entity_id});
                }
            } else if (sensor.kind == EntityKind::Trigger) {
                if (MatchesTriggerMask(sensor.trigger_mask, other)) {
                    std::lock_guard<std::mutex> lock(event_mutex);
                    event_queue.push_back({tick, DeferredEventType::TriggerHit, sensor.entity_id, other.entity_id});
                }
            }
        };

        if (m1.kind == EntityKind::Killer || m1.kind == EntityKind::Trigger) check_sensor(m1, m2);
        if (m2.kind == EntityKind::Killer || m2.kind == EntityKind::Trigger) check_sensor(m2, m1);
    }

    void OnContactAdded(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings) override {
        HandleContact(inBody1, inBody2, inManifold, ioSettings);
    }

    void OnContactPersisted(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings) override {
        HandleContact(inBody1, inBody2, inManifold, ioSettings);
    }
};

PhysicsWorld::PhysicsWorld() : impl_(std::make_unique<Impl>()) {}

PhysicsWorld::~PhysicsWorld() {
    Shutdown();
}

bool PhysicsWorld::Init(const PhysicsConfig& config) {
    if (impl_->initialized) return true;
    if (config.fixed_dt <= 0.0f || !std::isfinite(config.fixed_dt) ||
        config.collision_steps < 1 || config.max_bodies == 0 ||
        !std::isfinite(config.gravity_y)) {
        return false;
    }
    EnsureJoltInit();
    impl_->initialized = true;
    impl_->config = config;
    impl_->temp_allocator = std::make_unique<JPH::TempAllocatorImpl>(config.temp_allocator_bytes);

    int threads = config.worker_threads;
    if (threads < 0) {
        threads = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
    }
    impl_->job_system = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);

    impl_->physics_system = std::make_unique<JPH::PhysicsSystem>();
    impl_->physics_system->Init(
        config.max_bodies,
        0,
        config.max_body_pairs,
        config.max_contact_constraints,
        impl_->bp_interface,
        impl_->obj_vs_bp_filter,
        impl_->obj_pair_filter
    );

    JPH::PhysicsSettings settings;
    settings.mDeterministicSimulation = true;
    settings.mNumVelocitySteps = 10;
    settings.mNumPositionSteps = 2;
    settings.mAllowSleeping = true;
    settings.mBaumgarte = 0.2f;
    settings.mPenetrationSlop = 0.005f;
    settings.mSpeculativeContactDistance = 0.015f;
    settings.mLinearCastThreshold = 0.5f;
    settings.mLinearCastMaxPenetration = 0.25f;
    settings.mMinVelocityForRestitution = 1.0f;
    impl_->physics_system->SetPhysicsSettings(settings);
    impl_->physics_system->SetGravity(JPH::Vec3(0.0f, config.gravity_y, 0.0f));
    impl_->physics_system->SetContactListener(impl_.get());

    return true;
}

void PhysicsWorld::Shutdown() {
    if (impl_ && impl_->initialized) {
        impl_->physics_system.reset();
        impl_->job_system.reset();
        impl_->temp_allocator.reset();
        impl_->entity_to_body.clear();
        impl_->meta_staging.clear();
        impl_->meta_step_readonly.clear();
        impl_->conveyor_data.clear();
        impl_->conveyor_step_readonly.clear();
        impl_->initialized = false;
        EnsureJoltShutdown();
    }
}

EntityId PhysicsWorld::CreateBall(const Vec3& pos, float radius, ColorId color, uint8_t size_class, const Vec3& initial_vel) {
    if (!impl_->initialized || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
        !std::isfinite(radius) || !std::isfinite(initial_vel.x) || !std::isfinite(initial_vel.y) || !std::isfinite(initial_vel.z)) {
        return 0;
    }
    JPH::SphereShapeSettings shape_settings(std::max(0.01f, radius));
    shape_settings.SetDensity(2500.0f);
    auto shape_res = shape_settings.Create();
    if (!shape_res.IsValid()) return 0;
    auto shape = shape_res.Get();

    EntityId id = impl_->next_entity_id++;
    JPH::BodyCreationSettings bcs(shape, ToJPH(pos), JPH::Quat::sIdentity(), JPH::EMotionType::Dynamic, ObjectLayers::LAYER_DYNAMIC);
    bcs.mMotionQuality = JPH::EMotionQuality::LinearCast;
    bcs.mFriction = 0.15f;
    bcs.mRestitution = 0.20f;
    bcs.mLinearDamping = 0.01f;
    bcs.mAngularDamping = 0.02f;
    bcs.mMaxLinearVelocity = 100.0f;
    bcs.mMaxAngularVelocity = 100.0f;
    bcs.mLinearVelocity = ToJPHf(initial_vel);
    bcs.mUserData = id;

    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::Activate);
    if (bid.IsInvalid()) return 0;
    impl_->entity_to_body[id] = bid;
    if (id >= impl_->meta_staging.size()) impl_->meta_staging.resize(id + 1);
    float r = std::max(0.01f, radius);
    impl_->meta_staging[id] = BodyMeta{id, EntityKind::Ball, color, size_class, 0.0f, 0, 0, r, {r, r, r}};
    return id;
}

EntityId PhysicsWorld::CreateBox(const Vec3& pos, const Vec3& half_extents, const Quat& rot, ColorId color, uint8_t size_class) {
    if (!impl_->initialized || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
        !std::isfinite(half_extents.x) || !std::isfinite(half_extents.y) || !std::isfinite(half_extents.z)) {
        return 0;
    }
    EntityId id = impl_->next_entity_id++;
    Vec3 clamped{
        std::max(0.01f, half_extents.x),
        std::max(0.01f, half_extents.y),
        std::max(0.01f, half_extents.z)
    };
    float min_he = std::min({clamped.x, clamped.y, clamped.z});
    float cr = std::min(0.02f, 0.25f * min_he);
    JPH::BoxShapeSettings shape_settings(ToJPHf(clamped), cr);
    shape_settings.SetDensity(800.0f);
    auto shape_res = shape_settings.Create();
    if (!shape_res.IsValid()) return 0;
    auto shape = shape_res.Get();

    JPH::BodyCreationSettings bcs(shape, ToJPH(pos), ToJPH(rot), JPH::EMotionType::Dynamic, ObjectLayers::LAYER_DYNAMIC);
    bcs.mMotionQuality = JPH::EMotionQuality::LinearCast;
    bcs.mFriction = 0.45f;
    bcs.mRestitution = 0.10f;
    bcs.mLinearDamping = 0.02f;
    bcs.mAngularDamping = 0.05f;
    bcs.mUserData = id;

    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::Activate);
    if (bid.IsInvalid()) return 0;
    impl_->entity_to_body[id] = bid;
    if (id >= impl_->meta_staging.size()) impl_->meta_staging.resize(id + 1);
    impl_->meta_staging[id] = BodyMeta{id, EntityKind::Box, color, size_class, 0.0f, 0, 0, min_he, clamped};
    return id;
}

EntityId PhysicsWorld::CreateStaticTrack(const JPH::ShapeRefC& shape, const Vec3& pos, const Quat& rot, EntityKind kind) {
    if (!impl_->initialized || !shape || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return 0;
    EntityId id = impl_->next_entity_id++;
    JPH::BodyCreationSettings bcs(shape, ToJPH(pos), ToJPH(rot), JPH::EMotionType::Static, ObjectLayers::LAYER_STATIC);
    bcs.mFriction = (kind == EntityKind::Bumper) ? 0.10f : 0.05f;
    bcs.mRestitution = (kind == EntityKind::Bumper) ? 0.90f : 0.10f;
    bcs.mUserData = id;

    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
    if (bid.IsInvalid()) return 0;
    impl_->entity_to_body[id] = bid;
    if (id >= impl_->meta_staging.size()) impl_->meta_staging.resize(id + 1);
    JPH::AABox lb = shape->GetLocalBounds();
    JPH::Vec3 ext = lb.GetExtent();
    JPH::Vec3 ctr = lb.GetCenter();
    Vec3 he{ext.GetX(), ext.GetY(), ext.GetZ()};
    Vec3 lc{ctr.GetX(), ctr.GetY(), ctr.GetZ()};
    impl_->meta_staging[id] = BodyMeta{id, kind, ColorId::White, 0, 0.0f, 0, 0, std::min({he.x, he.y, he.z}), he, lc};
    return id;
}

EntityId PhysicsWorld::CreateConveyor(const JPH::ShapeRefC& shape, float signed_speed, const std::vector<Vec3>& section_tangents, uint32_t sections, const Vec3& pos, const Quat& rot) {
    if (!impl_->initialized || !shape || !std::isfinite(signed_speed) || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return 0;
    EntityId id = impl_->next_entity_id++;
    JPH::BodyCreationSettings bcs(shape, ToJPH(pos), ToJPH(rot), JPH::EMotionType::Static, ObjectLayers::LAYER_STATIC);
    bcs.mFriction = 0.85f;
    bcs.mRestitution = 0.0f;
    bcs.mUserData = id;

    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
    if (bid.IsInvalid()) return 0;
    impl_->entity_to_body[id] = bid;
    if (id >= impl_->meta_staging.size()) impl_->meta_staging.resize(id + 1);
    JPH::AABox lb = shape->GetLocalBounds();
    JPH::Vec3 ext = lb.GetExtent();
    JPH::Vec3 ctr = lb.GetCenter();
    Vec3 he{ext.GetX(), ext.GetY(), ext.GetZ()};
    Vec3 lc{ctr.GetX(), ctr.GetY(), ctr.GetZ()};
    impl_->meta_staging[id] = BodyMeta{id, EntityKind::Conveyor, ColorId::White, 0, signed_speed, 0, 0, std::min({he.x, he.y, he.z}), he, lc};
    impl_->conveyor_data[id] = ConveyorData{section_tangents, std::max(1u, sections)};
    return id;
}

EntityId PhysicsWorld::CreateKinematicSolid(const JPH::ShapeRefC& shape, const Vec3& pos, const Quat& rot, EntityKind kind) {
    if (!impl_->initialized || !shape || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return 0;
    EntityId id = impl_->next_entity_id++;
    JPH::BodyCreationSettings bcs(shape, ToJPH(pos), ToJPH(rot), JPH::EMotionType::Kinematic, ObjectLayers::LAYER_KINEMATIC_SOLID);
    bcs.mFriction = (kind == EntityKind::Bumper) ? 0.10f : 0.35f;
    bcs.mRestitution = (kind == EntityKind::Bumper) ? 0.90f : 0.10f;
    bcs.mUserData = id;

    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::Activate);
    if (bid.IsInvalid()) return 0;
    impl_->entity_to_body[id] = bid;
    if (id >= impl_->meta_staging.size()) impl_->meta_staging.resize(id + 1);
    JPH::AABox lb = shape->GetLocalBounds();
    JPH::Vec3 ext = lb.GetExtent();
    JPH::Vec3 ctr = lb.GetCenter();
    Vec3 he{ext.GetX(), ext.GetY(), ext.GetZ()};
    Vec3 lc{ctr.GetX(), ctr.GetY(), ctr.GetZ()};
    impl_->meta_staging[id] = BodyMeta{id, kind, ColorId::White, 0, 0.0f, 0, 0, std::min({he.x, he.y, he.z}), he, lc};
    return id;
}

EntityId PhysicsWorld::CreateTriggerSensor(const JPH::ShapeRefC& shape, const Vec3& pos, const Quat& rot, uint32_t trigger_mask, EntityId target_part_id) {
    if (!impl_->initialized || !shape || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return 0;
    EntityId id = impl_->next_entity_id++;
    JPH::BodyCreationSettings bcs(shape, ToJPH(pos), ToJPH(rot), JPH::EMotionType::Kinematic, ObjectLayers::LAYER_SENSOR);
    bcs.mIsSensor = true;
    bcs.mAllowSleeping = false;
    if (trigger_mask & TriggerMask::Contraption) {
        bcs.mCollideKinematicVsNonDynamic = true; // #13 Sec 3
    }
    bcs.mUserData = id;

    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::Activate);
    if (bid.IsInvalid()) return 0;
    impl_->entity_to_body[id] = bid;
    if (id >= impl_->meta_staging.size()) impl_->meta_staging.resize(id + 1);
    JPH::AABox lb = shape->GetLocalBounds();
    JPH::Vec3 ext = lb.GetExtent();
    JPH::Vec3 ctr = lb.GetCenter();
    Vec3 he{ext.GetX(), ext.GetY(), ext.GetZ()};
    Vec3 lc{ctr.GetX(), ctr.GetY(), ctr.GetZ()};
    impl_->meta_staging[id] = BodyMeta{id, EntityKind::Trigger, ColorId::Any, 0, 0.0f, trigger_mask, target_part_id, std::min({he.x, he.y, he.z}), he, lc};
    return id;
}

EntityId PhysicsWorld::CreateKillerSensor(const JPH::ShapeRefC& shape, const Vec3& pos, const Quat& rot, uint32_t kill_mask) {
    if (!impl_->initialized || !shape || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return 0;
    EntityId id = impl_->next_entity_id++;
    JPH::BodyCreationSettings bcs(shape, ToJPH(pos), ToJPH(rot), JPH::EMotionType::Kinematic, ObjectLayers::LAYER_KILLER);
    bcs.mIsSensor = true;
    bcs.mAllowSleeping = false;
    bcs.mUserData = id;

    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::Activate);
    if (bid.IsInvalid()) return 0;
    impl_->entity_to_body[id] = bid;
    if (id >= impl_->meta_staging.size()) impl_->meta_staging.resize(id + 1);
    JPH::AABox lb = shape->GetLocalBounds();
    JPH::Vec3 ext = lb.GetExtent();
    JPH::Vec3 ctr = lb.GetCenter();
    Vec3 he{ext.GetX(), ext.GetY(), ext.GetZ()};
    Vec3 lc{ctr.GetX(), ctr.GetY(), ctr.GetZ()};
    impl_->meta_staging[id] = BodyMeta{id, EntityKind::Killer, ColorId::Any, 0, 0.0f, kill_mask, 0, std::min({he.x, he.y, he.z}), he, lc};
    return id;
}

void PhysicsWorld::DestroyBody(EntityId id) {
    if (!impl_->initialized) return;
    auto it = impl_->entity_to_body.find(id);
    if (it == impl_->entity_to_body.end()) return;
    auto& bi = impl_->physics_system->GetBodyInterface();
    Vec3 p = FromJPH(bi.GetPosition(it->second));
    bi.RemoveBody(it->second);
    bi.DestroyBody(it->second);
    impl_->entity_to_body.erase(it);
    if (id < impl_->meta_staging.size()) impl_->meta_staging[id] = BodyMeta{};
    impl_->conveyor_data.erase(id);
    ActivateBodiesInAABox(p - Vec3{0.5f, 0.5f, 0.5f}, p + Vec3{0.5f, 0.5f, 0.5f}, 0.1f);
}

void PhysicsWorld::MoveKinematic(EntityId id, const Vec3& target_pos, const Quat& target_rot, float dt) {
    if (!impl_->initialized) return;
    auto it = impl_->entity_to_body.find(id);
    if (it == impl_->entity_to_body.end()) return;
    auto& bi = impl_->physics_system->GetBodyInterface();
    bi.MoveKinematic(it->second, ToJPH(target_pos), ToJPH(target_rot), std::max(1e-5f, dt));
}

void PhysicsWorld::TeleportBody(EntityId id, const Vec3& pos, const Quat& rot) {
    if (!impl_->initialized) return;
    auto it = impl_->entity_to_body.find(id);
    if (it == impl_->entity_to_body.end()) return;
    auto& bi = impl_->physics_system->GetBodyInterface();
    Vec3 old_p = FromJPH(bi.GetPosition(it->second));
    bi.SetPositionAndRotation(it->second, ToJPH(pos), ToJPH(rot), JPH::EActivation::DontActivate);
    bi.SetLinearAndAngularVelocity(it->second, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    ActivateBodiesInAABox(old_p - Vec3{0.5f, 0.5f, 0.5f}, old_p + Vec3{0.5f, 0.5f, 0.5f}, 0.1f);
}

void PhysicsWorld::ActivateBodiesInAABox(const Vec3& min_pt, const Vec3& max_pt, float expand) {
    if (!impl_->initialized) return;
    JPH::AABox box(
        JPH::Vec3(min_pt.x - expand, min_pt.y - expand, min_pt.z - expand),
        JPH::Vec3(max_pt.x + expand, max_pt.y + expand, max_pt.z + expand)
    );
    auto& bi = impl_->physics_system->GetBodyInterface();
    bi.ActivateBodiesInAABox(box, JPH::SpecifiedBroadPhaseLayerFilter(BroadPhaseLayers::BP_MOVING), JPH::SpecifiedObjectLayerFilter(ObjectLayers::LAYER_DYNAMIC));
}

void PhysicsWorld::Step(float dt_override) {
    if (!impl_->initialized) return;
    float dt = dt_override > 0.0f ? dt_override : impl_->config.fixed_dt;

    // Sync step-immutable BodyMetaTable before Update()
    impl_->meta_step_readonly = impl_->meta_staging;
    impl_->conveyor_step_readonly = impl_->conveyor_data;

    impl_->physics_system->Update(dt, impl_->config.collision_steps, impl_->temp_allocator.get(), impl_->job_system.get());
    ++impl_->tick;

    // Drain DeferredEventQueue deterministically on main thread (#13 Sec 6)
    std::vector<DeferredEvent> events;
    {
        std::lock_guard<std::mutex> lock(impl_->event_mutex);
        events.swap(impl_->event_queue);
    }
    std::sort(events.begin(), events.end());
    events.erase(std::unique(events.begin(), events.end()), events.end());
    impl_->last_drained_events = events;

    // 1. Collect KILLER_HIT + world_kill_y
    std::vector<EntityId> to_kill;
    for (const auto& ev : events) {
        if (ev.event_type == DeferredEventType::KillerHit) {
            to_kill.push_back(ev.other_entity_id);
        }
    }
    auto& bi = impl_->physics_system->GetBodyInterface();
    for (const auto& [eid, bid] : impl_->entity_to_body) {
        if (eid < impl_->meta_staging.size()) {
            const auto& meta = impl_->meta_staging[eid];
            if (meta.kind == EntityKind::Ball || meta.kind == EntityKind::Box) {
                JPH::RVec3 p = bi.GetPosition(bid);
                if (p.GetY() < impl_->config.world_kill_y) {
                    to_kill.push_back(eid);
                }
            }
        }
    }
    std::sort(to_kill.begin(), to_kill.end());
    to_kill.erase(std::unique(to_kill.begin(), to_kill.end()), to_kill.end());
    for (EntityId eid : to_kill) {
        DestroyBody(eid);
    }

    // 2. Drain TRIGGER_HIT
    for (const auto& ev : events) {
        if (ev.event_type == DeferredEventType::TriggerHit) {
            if (ev.sensor_entity_id < impl_->meta_staging.size() && impl_->trigger_cb) {
                impl_->trigger_cb(impl_->meta_staging[ev.sensor_entity_id].target_part_id, ev.sensor_entity_id, ev.other_entity_id);
            }
        }
    }

    // 3. Update double-buffered SimulationSnapshot
    int next_snap = 1 - impl_->active_snapshot;
    SimulationSnapshot& snap = impl_->snapshots[next_snap];
    snap.tick = impl_->tick;
    snap.bodies.clear();
    snap.bodies.reserve(impl_->entity_to_body.size());

    std::vector<EntityId> sorted_ids;
    sorted_ids.reserve(impl_->entity_to_body.size());
    for (const auto& [eid, _] : impl_->entity_to_body) sorted_ids.push_back(eid);
    std::sort(sorted_ids.begin(), sorted_ids.end());

    for (EntityId eid : sorted_ids) {
        JPH::BodyID bid = impl_->entity_to_body[eid];
        const BodyMeta& meta = impl_->meta_staging[eid];
        JPH::RVec3 p;
        JPH::Quat q;
        bi.GetPositionAndRotation(bid, p, q);
        snap.bodies.push_back(BodySnapshot{eid, meta.kind, meta.color_id, FromJPH(p), FromJPH(q), {1.0f, 1.0f, 1.0f}, meta.radius, meta.half_extents, meta.local_center});
    }
    snap.state_hash = 0; // Computed on-demand via ComputeCanonicalStateHash()
    impl_->active_snapshot = next_snap;
}

bool PhysicsWorld::GetBodyTransform(EntityId id, Vec3& out_pos, Quat& out_rot) const {
    if (!impl_->initialized) return false;
    auto it = impl_->entity_to_body.find(id);
    if (it == impl_->entity_to_body.end()) return false;
    JPH::RVec3 p;
    JPH::Quat q;
    impl_->physics_system->GetBodyInterface().GetPositionAndRotation(it->second, p, q);
    out_pos = FromJPH(p);
    out_rot = FromJPH(q);
    return true;
}

bool PhysicsWorld::GetBodyVelocity(EntityId id, Vec3& out_lin_vel, Vec3& out_ang_vel) const {
    if (!impl_->initialized) return false;
    auto it = impl_->entity_to_body.find(id);
    if (it == impl_->entity_to_body.end()) return false;
    auto& bi = impl_->physics_system->GetBodyInterface();
    JPH::Vec3 lv = bi.GetLinearVelocity(it->second);
    JPH::Vec3 av = bi.GetAngularVelocity(it->second);
    out_lin_vel = {lv.GetX(), lv.GetY(), lv.GetZ()};
    out_ang_vel = {av.GetX(), av.GetY(), av.GetZ()};
    return true;
}

bool PhysicsWorld::HasBody(EntityId id) const {
    return impl_->entity_to_body.find(id) != impl_->entity_to_body.end();
}

size_t PhysicsWorld::GetActiveDynamicCount() const {
    size_t count = 0;
    for (const auto& meta : impl_->meta_staging) {
        if (meta.kind == EntityKind::Ball || meta.kind == EntityKind::Box) ++count;
    }
    return count;
}

uint64_t PhysicsWorld::GetTick() const { return impl_->tick; }

const SimulationSnapshot& PhysicsWorld::GetSnapshot() const {
    return impl_->snapshots[impl_->active_snapshot];
}

uint64_t PhysicsWorld::ComputeCanonicalStateHash() const {
    if (!impl_->initialized) return 0;
    uint64_t h = 14695981039346656037ULL;
    std::vector<EntityId> sorted_ids;
    sorted_ids.reserve(impl_->entity_to_body.size());
    for (const auto& [eid, _] : impl_->entity_to_body) sorted_ids.push_back(eid);
    std::sort(sorted_ids.begin(), sorted_ids.end());

    const auto& bi = impl_->physics_system->GetBodyInterface();
    for (EntityId eid : sorted_ids) {
        JPH::BodyID bid = impl_->entity_to_body.at(eid);
        JPH::RVec3 p;
        JPH::Quat q;
        bi.GetPositionAndRotation(bid, p, q);
        JPH::Vec3 lv = bi.GetLinearVelocity(bid);
        JPH::Vec3 av = bi.GetAngularVelocity(bid);

        h = Fnv1aMix(h, eid);
        h = Fnv1aMix(h, FloatBits(static_cast<float>(p.GetX())));
        h = Fnv1aMix(h, FloatBits(static_cast<float>(p.GetY())));
        h = Fnv1aMix(h, FloatBits(static_cast<float>(p.GetZ())));
        h = Fnv1aMix(h, FloatBits(q.GetX()));
        h = Fnv1aMix(h, FloatBits(q.GetY()));
        h = Fnv1aMix(h, FloatBits(q.GetZ()));
        h = Fnv1aMix(h, FloatBits(q.GetW()));
        h = Fnv1aMix(h, FloatBits(lv.GetX()));
        h = Fnv1aMix(h, FloatBits(lv.GetY()));
        h = Fnv1aMix(h, FloatBits(lv.GetZ()));
        h = Fnv1aMix(h, FloatBits(av.GetX()));
        h = Fnv1aMix(h, FloatBits(av.GetY()));
        h = Fnv1aMix(h, FloatBits(av.GetZ()));
    }
    return h;
}

void PhysicsWorld::SetTriggerCallback(TriggerCallback cb) {
    impl_->trigger_cb = std::move(cb);
}

const std::vector<DeferredEvent>& PhysicsWorld::GetLastDrainedEvents() const {
    return impl_->last_drained_events;
}

} // namespace mrm::physics
