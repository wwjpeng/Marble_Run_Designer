#include "mrm/physics/GeneratorsAndLifters.hpp"
#include "mrm/physics/GeometryCompiler.hpp"

#include <algorithm>
#include <cmath>

namespace mrm::physics {

namespace {

uint64_t HashSeed(uint64_t world_seed, uint64_t uuid) {
    uint64_t h = world_seed ^ (uuid * 0x9e3779b97f4a7c15ULL);
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
    return h ^ (h >> 31);
}

constexpr float kPi = 3.14159265358979323846f;

Quat RotY(float deg) {
    float half = 0.5f * deg * kPi / 180.0f;
    return {0.0f, std::sin(half), 0.0f, std::cos(half)};
}

Vec3 EvalMotorHermite(const Vec3& p0, const Vec3& m0, const Vec3& p1, const Vec3& m1, float t) {
    float t2 = t * t, t3 = t2 * t;
    return p0 * (2.0f * t3 - 3.0f * t2 + 1.0f) + m0 * (t3 - 2.0f * t2 + t) +
           p1 * (-2.0f * t3 + 3.0f * t2) + m1 * (t3 - t2);
}

Vec3 EvalMotorTangent(const Vec3& p0, const Vec3& m0, const Vec3& p1, const Vec3& m1, float t) {
    float t2 = t * t;
    return (p0 * (6.0f * t2 - 6.0f * t) + m0 * (3.0f * t2 - 4.0f * t + 1.0f) +
            p1 * (-6.0f * t2 + 6.0f * t) + m1 * (3.0f * t2 - 2.0f * t)).Normalized();
}

void EvalMotorPose(const TrackMotorConfig& cfg, float t, Vec3& out_pos, Quat& out_rot) {
    Vec3 delta = cfg.finish_pos - cfg.start_pos;
    float chord = std::max(0.1f, delta.Length());
    Vec3 m0;
    if (cfg.start_tangent.has_value() && cfg.start_tangent->LengthSq() > 1e-8f) {
        m0 = cfg.start_tangent->Normalized() * chord;
    } else if (cfg.start_horizontal) {
        Vec3 h{delta.x, 0.0f, delta.z};
        m0 = h.LengthSq() > 1e-6f ? h.Normalized() * chord : Vec3{1.0f, 0.0f, 0.0f} * chord;
    } else {
        m0 = Vec3{0.0f, delta.y >= 0.0f ? chord : -chord, 0.0f};
    }
    Vec3 m1;
    if (cfg.finish_tangent.has_value() && cfg.finish_tangent->LengthSq() > 1e-8f) {
        m1 = cfg.finish_tangent->Normalized() * chord;
    } else if (cfg.finish_horizontal) {
        Vec3 h{delta.x, 0.0f, delta.z};
        m1 = h.LengthSq() > 1e-6f ? h.Normalized() * chord : Vec3{1.0f, 0.0f, 0.0f} * chord;
    } else {
        m1 = Vec3{0.0f, delta.y >= 0.0f ? chord : -chord, 0.0f};
    }
    out_pos = EvalMotorHermite(cfg.start_pos, m0, cfg.finish_pos, m1, t);
    Vec3 fwd = EvalMotorTangent(cfg.start_pos, m0, cfg.finish_pos, m1, t);
    float yaw = std::atan2(-fwd.z, fwd.x);
    out_rot = {0.0f, std::sin(0.5f * yaw), 0.0f, std::cos(0.5f * yaw)};
}

} // namespace

ItemGenerator::ItemGenerator(const GeneratorConfig& cfg, bool is_box, uint64_t world_seed)
    : cfg_(cfg), is_box_(is_box), rng_(HashSeed(world_seed, cfg.uuid)) {}

void ItemGenerator::Reset(uint64_t world_seed) {
    rng_.seed(HashSeed(world_seed, cfg_.uuid));
    timer_ = 0.0f;
    spawned_count_ = 0;
}

void ItemGenerator::Step(PhysicsWorld& world, float dt) {
    if (!cfg_.turned_on) return;
    if (!cfg_.unlimited && spawned_count_ >= cfg_.count) return;

    timer_ += dt;
    float interval = std::max(0.01f, cfg_.seconds_per_item);
    while (timer_ >= interval) {
        if (!cfg_.unlimited && spawned_count_ >= cfg_.count) break;
        timer_ -= interval;

        ColorId color = cfg_.fixed_color;
        if (cfg_.color_mode == ColorMode::Random) {
            color = static_cast<ColorId>(rng_() % 7);
        } else if (cfg_.color_mode == ColorMode::SizeMapped) {
            float sz = std::isfinite(cfg_.size) ? std::clamp(cfg_.size, 0.0f, 1e6f) : 0.0f;
            color = static_cast<ColorId>(static_cast<uint64_t>(sz * 10.0f) % 7);
        }

        if (is_box_) {
            world.CreateBox(cfg_.position, {cfg_.size, cfg_.size, cfg_.size}, {}, color, 0);
        } else {
            world.CreateBall(cfg_.position, cfg_.size, color, 0);
        }
        ++spawned_count_;
    }
}

void TrackMotor::Init(PhysicsWorld& world, const TrackMotorConfig& cfg) {
    for (EntityId id : cog_ids_) world.DestroyBody(id);
    cfg_ = cfg;
    cog_ids_.clear();
    auto shape = GeometryCompiler::CompileBoxRect({-0.05f, -0.05f, -cfg.width * 0.4f}, {0.05f, 0.05f, cfg.width * 0.4f});
    for (uint32_t i = 0; i < cfg.cogs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(std::max(1u, cfg.cogs));
        Vec3 pos; Quat rot;
        EvalMotorPose(cfg, t, pos, rot);
        cog_ids_.push_back(world.CreateKinematicSolid(shape, pos, rot, EntityKind::Motor));
    }
}

void TrackMotor::Step(PhysicsWorld& world, float dt) {
    if (cog_ids_.empty()) return;
    if (!cfg_.enabled) {
        for (size_t i = 0; i < cog_ids_.size(); ++i) {
            float t = phase_ + static_cast<float>(i) / static_cast<float>(cog_ids_.size());
            t = t - std::floor(t);
            Vec3 pos; Quat rot;
            EvalMotorPose(cfg_, t, pos, rot);
            world.MoveKinematic(cog_ids_[i], pos, rot, dt);
        }
        return;
    }
    float dir = cfg_.reversed ? -1.0f : 1.0f;
    float old_phase = phase_;
    phase_ += dir * cfg_.frequency * dt;
    phase_ = phase_ - std::floor(phase_);

    for (size_t i = 0; i < cog_ids_.size(); ++i) {
        float t_old = old_phase + static_cast<float>(i) / static_cast<float>(cog_ids_.size());
        t_old = t_old - std::floor(t_old);
        float t = phase_ + static_cast<float>(i) / static_cast<float>(cog_ids_.size());
        t = t - std::floor(t);
        Vec3 pos; Quat rot;
        EvalMotorPose(cfg_, t, pos, rot);
        bool wrapped = (!cfg_.reversed && t < t_old) || (cfg_.reversed && t > t_old);
        if (wrapped) {
            world.TeleportBody(cog_ids_[i], pos, rot);
        } else {
            world.MoveKinematic(cog_ids_[i], pos, rot, dt);
        }
    }
}

void StairstepLifter::Init(PhysicsWorld& world, const StairstepLifterConfig& cfg) {
    for (EntityId id : step_ids_) world.DestroyBody(id);
    cfg_ = cfg;
    step_ids_.clear();
    auto shape = GeometryCompiler::CompileBoxRect({-cfg.width * 0.5f, -0.1f, -0.25f}, {cfg.width * 0.5f, 0.1f, 0.25f});
    Quat rot = RotY(cfg.rotation_y_deg);
    float rad = cfg.rotation_y_deg * kPi / 180.0f;
    float c = std::cos(rad), s = std::sin(rad);
    for (uint32_t i = 0; i < cfg.steps; ++i) {
        float lz = static_cast<float>(i) * 0.5f;
        Vec3 pos = cfg.base_pos + Vec3{lz * s, static_cast<float>(i) * cfg.step_height, lz * c};
        step_ids_.push_back(world.CreateKinematicSolid(shape, pos, rot, EntityKind::Lifter));
    }
}

void StairstepLifter::Step(PhysicsWorld& world, float dt) {
    time_ += dt;
    Quat rot = RotY(cfg_.rotation_y_deg);
    float rad = cfg_.rotation_y_deg * kPi / 180.0f;
    float c = std::cos(rad), s = std::sin(rad);
    for (size_t i = 0; i < step_ids_.size(); ++i) {
        float sign = (i % 2 == 0) ? 1.0f : -1.0f;
        float offset_y = sign * 0.5f * cfg_.step_height * std::sin(2.0f * kPi * cfg_.frequency * time_);
        float lz = static_cast<float>(i) * 0.5f;
        Vec3 pos = cfg_.base_pos + Vec3{lz * s, static_cast<float>(i) * cfg_.step_height + offset_y, lz * c};
        world.MoveKinematic(step_ids_[i], pos, rot, dt);
    }
}

void VerticalLifter::Init(PhysicsWorld& world, const VerticalLifterConfig& cfg) {
    for (EntityId id : platform_ids_) world.DestroyBody(id);
    cfg_ = cfg;
    platform_ids_.clear();
    auto shape = GeometryCompiler::CompileBoxRect({-cfg.width * 0.5f, -0.05f, -0.4f}, {cfg.width * 0.5f, 0.05f, 0.4f});
    Quat rot = RotY(cfg.rotation_y_deg);
    for (uint32_t i = 0; i < cfg.steps; ++i) {
        Vec3 pos = cfg.base_pos + Vec3{0.0f, static_cast<float>(i) * cfg.step_spacing, 0.0f};
        platform_ids_.push_back(world.CreateKinematicSolid(shape, pos, rot, EntityKind::Lifter));
    }
}

void VerticalLifter::Step(PhysicsWorld& world, float dt) {
    float old_phase = phase_;
    phase_ += cfg_.frequency * dt;
    phase_ = phase_ - std::floor(phase_);
    float total_h = static_cast<float>(cfg_.steps) * cfg_.step_spacing;
    Quat rot = RotY(cfg_.rotation_y_deg);
    for (size_t i = 0; i < platform_ids_.size(); ++i) {
        float t_old = old_phase + static_cast<float>(i) / static_cast<float>(platform_ids_.size());
        t_old = t_old - std::floor(t_old);
        float t = phase_ + static_cast<float>(i) / static_cast<float>(platform_ids_.size());
        t = t - std::floor(t);
        Vec3 pos = cfg_.base_pos + Vec3{0.0f, t * total_h, 0.0f};
        Quat tilt = rot;
        if (t > 0.85f) {
            float dump_rad = 0.5f * (t - 0.85f) / 0.15f * 0.5f;
            Vec3 ax = Vec3{0.0f, 1.0f, 0.0f}.Cross(cfg_.dump_direction).NormalizedOrZero();
            float s = std::sin(dump_rad);
            Quat tilt_delta{ax.x * s, ax.y * s, ax.z * s, std::cos(dump_rad)};
            tilt = {
                tilt_delta.w * rot.x + tilt_delta.x * rot.w + tilt_delta.y * rot.z - tilt_delta.z * rot.y,
                tilt_delta.w * rot.y - tilt_delta.x * rot.z + tilt_delta.y * rot.w + tilt_delta.z * rot.x,
                tilt_delta.w * rot.z + tilt_delta.x * rot.y - tilt_delta.y * rot.x + tilt_delta.z * rot.w,
                tilt_delta.w * rot.w - tilt_delta.x * rot.x - tilt_delta.y * rot.y - tilt_delta.z * rot.z
            };
            float l = std::sqrt(tilt.x * tilt.x + tilt.y * tilt.y + tilt.z * tilt.z + tilt.w * tilt.w);
            if (l > 1e-6f) tilt = {tilt.x / l, tilt.y / l, tilt.z / l, tilt.w / l};
        }
        if (t < t_old) {
            world.TeleportBody(platform_ids_[i], pos, rot);
        } else {
            world.MoveKinematic(platform_ids_[i], pos, tilt, dt);
        }
    }
}

} // namespace mrm::physics
