#include "mrm/physics/ContraptionVM.hpp"

#include <algorithm>
#include <cmath>

namespace mrm::physics {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

Quat QuatFromAxisAngle(const Vec3& axis, float rad) {
    Vec3 a = axis.Normalized();
    float half = 0.5f * rad;
    float s = std::sin(half);
    return {a.x * s, a.y * s, a.z * s, std::cos(half)};
}

Quat QuatMul(const Quat& a, const Quat& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

Quat QuatNormalize(const Quat& q) {
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-6f ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{0.0f, 0.0f, 0.0f, 1.0f};
}

Vec3 RotateVec(const Quat& q, const Vec3& v) {
    Vec3 u{q.x, q.y, q.z};
    float s = q.w;
    return u * (2.0f * u.Dot(v)) + v * (s * s - u.Dot(u)) + u.Cross(v) * (2.0f * s);
}

} // namespace

EntityId ContraptionVM::AddPart(PhysicsWorld& world, const ContraptionPartDef& def) {
    uint32_t def_idx = static_cast<uint32_t>(defs_.size());
    defs_.push_back(def);
    name_to_defs_[def.name].push_back(def_idx);

    EntityId eid = world.CreateKinematicSolid(def.shape, def.initial_pos, def.initial_rot, EntityKind::Contraption);
    if (eid == 0) return 0;
    ContraptionInstance inst;
    inst.entity_id = eid;
    inst.def_index = def_idx;
    inst.source_group_id = def_idx;
    inst.pc = 0;
    inst.progress = 0.0f;
    inst.state = (def.activation == ActivationMethod::AutoStart && !def.ops.empty()) ? VMState::Running : VMState::Idle;
    inst.current_pos = def.initial_pos;
    inst.current_rot = def.initial_rot;
    instances_.push_back(inst);
    return eid;
}

void ContraptionVM::TriggerByName(const std::string& name) {
    auto it = name_to_defs_.find(name);
    if (it == name_to_defs_.end()) return;
    for (auto& inst : instances_) {
        if (inst.state == VMState::Idle) {
            for (uint32_t d_idx : it->second) {
                if (inst.def_index == d_idx && !defs_[d_idx].ops.empty()) {
                    inst.state = VMState::Running;
                    inst.pc = 0;
                    inst.progress = 0.0f;
                    inst.rekindled_at_pc = false;
                    break;
                }
            }
        }
    }
}

void ContraptionVM::TriggerById(EntityId part_id) {
    for (auto& inst : instances_) {
        if (inst.entity_id == part_id && inst.state == VMState::Idle && !defs_[inst.def_index].ops.empty()) {
            inst.state = VMState::Running;
            inst.pc = 0;
            inst.progress = 0.0f;
            inst.rekindled_at_pc = false;
            break;
        }
    }
}

void ContraptionVM::Step(PhysicsWorld& world, float dt) {
    // Deterministic order sorted by entity_id
    std::sort(instances_.begin(), instances_.end(), [](const ContraptionInstance& a, const ContraptionInstance& b) {
        return a.entity_id < b.entity_id;
    });

    std::vector<ContraptionInstance> new_clones;
    std::vector<EntityId> to_destroy;

    for (auto& inst : instances_) {
        if (inst.state != VMState::Running && inst.state != VMState::Paused) continue;
        const ContraptionPartDef& def = defs_[inst.def_index];
        if (def.ops.empty()) continue;

        if (inst.pc >= def.ops.size()) {
            switch (def.lifecycle) {
                case LifecycleMode::LoopContinuous:
                    inst.pc = 0;
                    inst.progress = 0.0f;
                    inst.rekindled_at_pc = false;
                    if (def.activation == ActivationMethod::Trigger) {
                        inst.state = VMState::Idle;
                        world.MoveKinematic(inst.entity_id, inst.current_pos, inst.current_rot, dt);
                        continue;
                    }
                    break;
                case LifecycleMode::ResetToOrigin:
                    inst.pc = 0;
                    inst.progress = 0.0f;
                    inst.rekindled_at_pc = false;
                    inst.current_pos = def.initial_pos;
                    inst.current_rot = def.initial_rot;
                    world.TeleportBody(inst.entity_id, inst.current_pos, inst.current_rot);
                    if (def.activation == ActivationMethod::Trigger) inst.state = VMState::Idle;
                    continue;
                case LifecycleMode::OneTimeHold:
                    inst.state = VMState::Finished;
                    world.MoveKinematic(inst.entity_id, inst.current_pos, inst.current_rot, dt);
                    continue;
                case LifecycleMode::DestroyOnEnd:
                    to_destroy.push_back(inst.entity_id);
                    inst.state = VMState::Finished;
                    continue;
            }
        }

        const MoveOp& op = def.ops[inst.pc];
        bool advance_pc = false;

        switch (op.type) {
            case MoveOpType::Slide: {
                float dist_total = std::abs(op.amount);
                float step_dist = std::abs(op.speed) * dt;
                float rem = dist_total - inst.progress;
                float move = std::min(step_dist, std::max(0.0f, rem));
                Vec3 dir = op.vec.LengthSq() > 1e-8f ? op.vec.Normalized() : Vec3{0.0f, 0.0f, 0.0f};
                inst.current_pos = inst.current_pos + dir * move;
                inst.progress += move;
                world.MoveKinematic(inst.entity_id, inst.current_pos, inst.current_rot, dt);
                if (inst.progress >= dist_total - 1e-5f) advance_pc = true;
                break;
            }
            case MoveOpType::Rotate: {
                float angle_total = std::abs(op.amount);
                float sign = op.amount >= 0.0f ? 1.0f : -1.0f;
                float step_deg = std::abs(op.speed) * dt;
                float rem = angle_total - inst.progress;
                float delta_deg = std::min(step_deg, std::max(0.0f, rem));

                Quat dq = QuatFromAxisAngle(op.vec, sign * delta_deg * kDegToRad);
                Vec3 rel = inst.current_pos - op.origin;
                inst.current_pos = op.origin + RotateVec(dq, rel);
                inst.current_rot = QuatNormalize(QuatMul(dq, inst.current_rot));
                inst.progress += delta_deg;
                world.MoveKinematic(inst.entity_id, inst.current_pos, inst.current_rot, dt);
                if (inst.progress >= angle_total - 1e-4f) advance_pc = true;
                break;
            }
            case MoveOpType::Pause: {
                inst.progress += dt;
                world.MoveKinematic(inst.entity_id, inst.current_pos, inst.current_rot, dt);
                if (inst.progress >= op.amount) advance_pc = true;
                break;
            }
            case MoveOpType::Rekindle: {
                if (!inst.rekindled_at_pc) {
                    inst.rekindled_at_pc = true;
                    uint32_t limit = std::min(op.rekindle_count, kMaxRekindleCount);
                    uint32_t& count = group_rekindle_counts_[inst.source_group_id];
                    if (count < limit) {
                        ++count;
                        EntityId cid = world.CreateKinematicSolid(def.shape, def.initial_pos, def.initial_rot, EntityKind::Contraption);
                        if (cid != 0) {
                            ContraptionInstance clone;
                            clone.entity_id = cid;
                            clone.def_index = inst.def_index;
                            clone.source_group_id = inst.source_group_id;
                            clone.pc = 0;
                            clone.progress = 0.0f;
                            clone.state = VMState::Running;
                            clone.current_pos = def.initial_pos;
                            clone.current_rot = def.initial_rot;
                            new_clones.push_back(clone);
                        }
                    }
                }
                advance_pc = true;
                break;
            }
        }

        if (advance_pc) {
            ++inst.pc;
            inst.progress = 0.0f;
            inst.rekindled_at_pc = false;
        }
    }

    for (EntityId eid : to_destroy) {
        world.DestroyBody(eid);
    }
    if (!to_destroy.empty()) {
        instances_.erase(
            std::remove_if(instances_.begin(), instances_.end(), [&](const ContraptionInstance& i) {
                return std::find(to_destroy.begin(), to_destroy.end(), i.entity_id) != to_destroy.end();
            }),
            instances_.end()
        );
    }
    for (auto& c : new_clones) {
        instances_.push_back(c);
    }
}

void ContraptionVM::Clear() {
    defs_.clear();
    name_to_defs_.clear();
    instances_.clear();
    group_rekindle_counts_.clear();
}

} // namespace mrm::physics
