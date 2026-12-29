#include "mrm/app/SceneSession.hpp"
#include "mrm/ir_io/json_ir.hpp"
#include "mrm/ir_io/legacy_parser.hpp"
#include "mrm/physics/GeometryCompiler.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace mrm::app {

namespace {

physics::Vec3 to_phys(const ir_io::Vec3& v) noexcept {
    return physics::Vec3{v.x, v.y, v.z};
}

physics::Quat to_phys(const ir_io::Quat& q) noexcept {
    return physics::Quat{q.x, q.y, q.z, q.w};
}

physics::ColorId to_phys_color(ir_io::ColorId c) noexcept {
    if (static_cast<uint8_t>(c) <= 6) return static_cast<physics::ColorId>(static_cast<uint8_t>(c));
    return physics::ColorId::Any;
}

float dist_sq(const ir_io::Vec3& a, const ir_io::Vec3& b) noexcept {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

uint64_t fnv1a_64(std::string_view s) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

uint32_t build_trigger_mask(const std::vector<ir_io::TriggerSelector>& selectors) noexcept {
    if (selectors.empty()) return physics::TriggerMask::Ball | physics::TriggerMask::Box;
    uint32_t mask = 0;
    for (const auto& s : selectors) {
        if (s.kind == ir_io::TriggerEntityKind::Ball) mask |= physics::TriggerMask::Ball;
        else if (s.kind == ir_io::TriggerEntityKind::Box) mask |= physics::TriggerMask::Box;
        else if (s.kind == ir_io::TriggerEntityKind::Contraption) mask |= physics::TriggerMask::Contraption;
        if (s.color == ir_io::ColorId::Any) {
            mask |= physics::TriggerMask::AnyColor;
        } else if (static_cast<uint8_t>(s.color) <= 6) {
            mask |= (1u << (physics::TriggerMask::ColorShift + static_cast<uint8_t>(s.color)));
        }
    }
    return mask;
}

} // namespace

SceneSession::SceneSession() = default;
SceneSession::~SceneSession() {
    contraption_vm_.reset();
    generators_.clear();
    motors_.clear();
    stairstep_lifters_.clear();
    vertical_lifters_.clear();
    world_.reset();
}

bool SceneSession::load_scene(const ir_io::SceneIR& scene, std::string* out_error) {
    scene_ = scene;
    ++revision_;
    return rebuild_physics(out_error);
}

bool SceneSession::rebuild_physics(std::string* out_error) {
    // Destroy VM and lifters BEFORE shutting down PhysicsWorld (Jolt ShapeRefC lifetime)
    contraption_vm_.reset();
    generators_.clear();
    motors_.clear();
    stairstep_lifters_.clear();
    vertical_lifters_.clear();
    uuid_to_entities_.clear();
    world_.reset();

    world_ = std::make_unique<physics::PhysicsWorld>();
    physics::PhysicsConfig cfg;
    cfg.world_seed = scene_.metadata.world_seed;
    cfg.world_kill_y = scene_.metadata.world_kill_y;
    if (scene_.metadata.high_precision_physics) {
        cfg.fixed_dt = 1.0f / 120.0f;
        cfg.collision_steps = 2;
    }
    if (!world_->Init(cfg)) {
        if (out_error) *out_error = "Failed to initialize PhysicsWorld";
        return false;
    }

    contraption_vm_ = std::make_unique<physics::ContraptionVM>();
    generators_.clear();
    motors_.clear();
    stairstep_lifters_.clear();
    vertical_lifters_.clear();
    uuid_to_entities_.clear();

    world_->SetTriggerCallback([this](physics::EntityId target_part_id, physics::EntityId /*sensor_id*/, physics::EntityId /*other_id*/) {
        if (contraption_vm_) contraption_vm_->TriggerById(target_part_id);
    });

    for (const auto& obj : scene_.objects) {
        if (!compile_object_into_world(obj, out_error)) return false;
    }
    return true;
}

bool SceneSession::compile_object_into_world(const ir_io::SceneObject& obj, std::string* out_error) {
    std::vector<physics::EntityId> created;
    switch (obj.type) {
        case ir_io::SceneObjectType::BallGenerator:
        case ir_io::SceneObjectType::BoxGenerator: {
            bool is_box = (obj.type == ir_io::SceneObjectType::BoxGenerator);
            physics::GeneratorConfig gc;
            gc.position = to_phys(obj.position);
            gc.turned_on = obj.generator.turned_on;
            gc.unlimited = obj.generator.unlimited;
            gc.count = static_cast<uint32_t>(std::max(0, obj.generator.count));
            gc.seconds_per_item = obj.generator.seconds_per_item;
            gc.size = obj.generator.size;
            gc.color_mode = static_cast<physics::ColorMode>(static_cast<uint8_t>(obj.generator.color_mode));
            gc.fixed_color = to_phys_color(obj.generator.fixed_color);
            uint64_t seed = scene_.metadata.world_seed ^ fnv1a_64(obj.uuid);
            auto gen = std::make_unique<physics::ItemGenerator>(gc, is_box, seed);
            generators_.push_back(std::move(gen));
            break;
        }
        case ir_io::SceneObjectType::Track:
        case ir_io::SceneObjectType::Treadmill: {
            physics::TrackSweepParams tsp;
            tsp.start_pos = to_phys(obj.track.start_pos);
            tsp.finish_pos = to_phys(obj.track.finish_pos);
            tsp.start_width = obj.track.start_width;
            tsp.finish_width = obj.track.finish_width;
            tsp.start_horizontal = (obj.track.start_orientation == ir_io::TrackOrientation::Horizontal);
            tsp.finish_horizontal = (obj.track.finish_orientation == ir_io::TrackOrientation::Horizontal);
            tsp.sections = static_cast<uint32_t>(std::max(1, obj.track.sections));
            tsp.profile.grid_size = obj.track.cross_section.grid_size > 0.0f ? obj.track.cross_section.grid_size : 10.0f;
            if (obj.track.cross_section.segments.empty()) {
                tsp.profile.segments = {{0, 4, 2, 0}, {2, 0, 8, 0}, {8, 0, 10, 4}};
            } else {
                for (const auto& s : obj.track.cross_section.segments) {
                    tsp.profile.segments.push_back({s.x0, s.y0, s.x1, s.y1});
                }
            }
            auto compiled = physics::GeometryCompiler::CompileTrackSweep(tsp);
            if (!compiled.collision_shape) {
                if (out_error) *out_error = "Failed to compile track geometry: " + obj.uuid;
                return false;
            }
            physics::EntityId eid = 0;
            if (obj.type == ir_io::SceneObjectType::Treadmill) {
                eid = world_->CreateConveyor(compiled.collision_shape, obj.track.conveyor_speed, compiled.section_tangents, tsp.sections);
            } else {
                eid = world_->CreateStaticTrack(compiled.collision_shape);
            }
            created.push_back(eid);
            if (obj.track.has_left_wall || obj.track.has_right_wall) {
                int stacks = std::max(1, obj.track.wall_stack_count);
                float wall_h = 2.0f * static_cast<float>(stacks);
                physics::TrackSweepParams wsp = tsp;
                wsp.profile.grid_size = 10.0f;
                wsp.profile.segments.clear();
                if (obj.track.has_left_wall) wsp.profile.segments.push_back({0.0f, 0.0f, 0.0f, wall_h});
                if (obj.track.has_right_wall) wsp.profile.segments.push_back({10.0f, 0.0f, 10.0f, wall_h});
                auto wcompiled = physics::GeometryCompiler::CompileTrackSweep(wsp);
                if (wcompiled.collision_shape) {
                    created.push_back(world_->CreateStaticTrack(wcompiled.collision_shape, {}, {}, physics::EntityKind::Wall));
                }
            }
            if (obj.track.motor.enabled) {
                physics::TrackMotorConfig mc;
                mc.start_pos = tsp.start_pos;
                mc.finish_pos = tsp.finish_pos;
                mc.width = tsp.start_width;
                mc.finish_width = tsp.finish_width;
                mc.start_horizontal = tsp.start_horizontal;
                mc.finish_horizontal = tsp.finish_horizontal;
                mc.enabled = true;
                mc.reversed = obj.track.motor.reversed;
                mc.cogs = static_cast<uint32_t>(std::max(1, obj.track.motor.cogs));
                mc.frequency = obj.track.motor.frequency;
                auto m = std::make_unique<physics::TrackMotor>();
                m->Init(*world_, mc);
                motors_.push_back(std::move(m));
            }
            break;
        }
        case ir_io::SceneObjectType::Killer: {
            auto shape = physics::GeometryCompiler::CompileBoxRect({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
            created.push_back(world_->CreateKillerSensor(shape, to_phys(obj.position), to_phys(obj.rotation)));
            break;
        }
        case ir_io::SceneObjectType::StairstepLifter: {
            physics::StairstepLifterConfig lc;
            lc.base_pos = to_phys(obj.position);
            lc.width = obj.lifter.width;
            lc.steps = static_cast<uint32_t>(std::max(1, obj.lifter.steps));
            lc.step_height = obj.lifter.step_height;
            lc.frequency = obj.lifter.frequency;
            lc.rotation_y_deg = obj.lifter.rotation_deg;
            auto lf = std::make_unique<physics::StairstepLifter>();
            lf->Init(*world_, lc);
            stairstep_lifters_.push_back(std::move(lf));
            break;
        }
        case ir_io::SceneObjectType::VerticalLifter: {
            physics::VerticalLifterConfig lc;
            lc.base_pos = to_phys(obj.position);
            lc.width = obj.lifter.width;
            lc.steps = static_cast<uint32_t>(std::max(1, obj.lifter.steps));
            lc.step_spacing = obj.lifter.step_spacing;
            lc.frequency = obj.lifter.frequency;
            lc.rotation_y_deg = obj.lifter.rotation_deg;
            lc.dump_direction = to_phys(obj.lifter.dump_direction);
            auto lf = std::make_unique<physics::VerticalLifter>();
            lf->Init(*world_, lc);
            vertical_lifters_.push_back(std::move(lf));
            break;
        }
        case ir_io::SceneObjectType::Contraption: {
            std::unordered_map<std::string, physics::EntityId> part_name_to_id;
            // Pass 1: Add non-trigger parts to ContraptionVM
            for (const auto& pt : obj.contraption.parts) {
                if (pt.type == ir_io::ContraptionPartType::Trigger) continue;
                physics::ContraptionPartDef pdef;
                pdef.name = pt.name;
                pdef.activation = (pt.activation == ir_io::ActivationMethod::Trigger)
                                ? physics::ActivationMethod::Trigger : physics::ActivationMethod::AutoStart;
                pdef.lifecycle = static_cast<physics::LifecycleMode>(static_cast<uint8_t>(pt.lifecycle));
                pdef.initial_pos = to_phys(obj.position);
                pdef.initial_rot = to_phys(obj.rotation);
                if (!pt.shapes.empty()) {
                    std::vector<JPH::ShapeRefC> sub_shapes;
                    for (const auto& sh : pt.shapes) {
                        if (sh.point_count == 2) {
                            physics::Vec3 mn{std::min(sh.points[0].x, sh.points[1].x), std::min(sh.points[0].y, sh.points[1].y), std::min(sh.points[0].z, sh.points[1].z)};
                            physics::Vec3 mx{std::max(sh.points[0].x, sh.points[1].x), std::max(sh.points[0].y, sh.points[1].y), std::max(sh.points[0].z, sh.points[1].z)};
                            if (auto s = physics::GeometryCompiler::CompileBoxRect(mn, mx)) sub_shapes.push_back(s);
                        } else {
                            std::vector<physics::Vec3> pts;
                            for (uint8_t k = 0; k < sh.point_count; ++k) pts.push_back(to_phys(sh.points[k]));
                            if (auto s = physics::GeometryCompiler::CompilePlanarPolygon(pts)) sub_shapes.push_back(s);
                        }
                    }
                    if (sub_shapes.size() == 1) {
                        pdef.shape = sub_shapes[0];
                    } else if (sub_shapes.size() > 1) {
                        pdef.shape = physics::GeometryCompiler::CompileCompoundShape(sub_shapes);
                    }
                }
                if (!pdef.shape) {
                    pdef.shape = physics::GeometryCompiler::CompileBoxRect({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
                }
                for (const auto& op : pt.movement) {
                    physics::MoveOp mop;
                    mop.type = static_cast<physics::MoveOpType>(static_cast<uint8_t>(op.type));
                    mop.vec = to_phys(op.direction_or_axis);
                    mop.origin = to_phys(op.origin);
                    mop.speed = op.speed;
                    mop.amount = (op.type == ir_io::MovementOpType::Pause) ? op.pause_seconds : op.distance_or_angle;
                    mop.rekindle_count = static_cast<uint32_t>(std::max(0, op.rekindle_count));
                    pdef.ops.push_back(mop);
                }
                physics::EntityId pid = contraption_vm_->AddPart(*world_, pdef);
                part_name_to_id[pt.name] = pid;
                created.push_back(pid);
            }
            // Pass 2: Add trigger sensors wired to target_part_id
            for (const auto& pt : obj.contraption.parts) {
                if (pt.type != ir_io::ContraptionPartType::Trigger) continue;
                JPH::ShapeRefC shape;
                if (!pt.shapes.empty()) {
                    const auto& sh = pt.shapes[0];
                    if (sh.point_count == 2) {
                        physics::Vec3 mn{std::min(sh.points[0].x, sh.points[1].x), std::min(sh.points[0].y, sh.points[1].y), std::min(sh.points[0].z, sh.points[1].z)};
                        physics::Vec3 mx{std::max(sh.points[0].x, sh.points[1].x), std::max(sh.points[0].y, sh.points[1].y), std::max(sh.points[0].z, sh.points[1].z)};
                        shape = physics::GeometryCompiler::CompilePlanarTrigger(mn, mx);
                    } else {
                        std::vector<physics::Vec3> pts;
                        for (uint8_t k = 0; k < sh.point_count; ++k) pts.push_back(to_phys(sh.points[k]));
                        shape = physics::GeometryCompiler::CompilePlanarPolygon(pts, 0.04f);
                    }
                }
                if (!shape) {
                    shape = physics::GeometryCompiler::CompilePlanarTrigger({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
                }
                physics::EntityId target_id = 0;
                if (auto tid_it = part_name_to_id.find(pt.trigger_target); tid_it != part_name_to_id.end()) {
                    target_id = tid_it->second;
                }
                created.push_back(world_->CreateTriggerSensor(
                    shape, to_phys(obj.position), to_phys(obj.rotation),
                    build_trigger_mask(pt.triggered_by), target_id));
            }
            break;
        }
        case ir_io::SceneObjectType::ExternalMesh: {
            if (!obj.mesh_asset_id.empty()) {
                if (auto it = scene_.assets.find(obj.mesh_asset_id); it != scene_.assets.end()) {
                    std::filesystem::path mp(it->second);
                    std::string ext = mp.extension().string();
                    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    auto mesh_opt = (ext == ".glb" || ext == ".gltf")
                                  ? ir_io::read_gltf_file(mp, out_error)
                                  : ir_io::read_stl_file(mp, out_error);
                    if (mesh_opt) {
                        physics::RenderMesh rm;
                        for (const auto& p : mesh_opt->positions) rm.vertices.push_back(to_phys(p));
                        for (const auto& n : mesh_opt->normals) rm.normals.push_back(to_phys(n));
                        rm.indices = mesh_opt->indices;
                        auto shape = physics::GeometryCompiler::CompileMovingConcaveMesh(rm);
                        if (shape) created.push_back(world_->CreateKinematicSolid(shape, to_phys(obj.position), to_phys(obj.rotation)));
                    }
                }
            }
            break;
        }
    }
    uuid_to_entities_[obj.uuid] = std::move(created);
    return true;
}

void SceneSession::step(uint32_t ticks) {
    if (!world_) return;
    const float dt = scene_.metadata.high_precision_physics ? (1.0f / 120.0f) : (1.0f / 60.0f);
    for (uint32_t i = 0; i < ticks; ++i) {
        for (auto& g : generators_) g->Step(*world_, dt);
        for (auto& m : motors_) m->Step(*world_, dt);
        for (auto& l : stairstep_lifters_) l->Step(*world_, dt);
        for (auto& l : vertical_lifters_) l->Step(*world_, dt);
        if (contraption_vm_) contraption_vm_->Step(*world_, dt);
        world_->Step(dt);
    }
}

bool SceneSession::reset(std::string* out_error) {
    return rebuild_physics(out_error);
}

void SceneSession::clear_dynamic_bodies() {
    if (!world_) return;
    const auto& snap = world_->GetSnapshot();
    std::vector<physics::EntityId> to_destroy;
    for (const auto& b : snap.bodies) {
        if (b.kind == physics::EntityKind::Ball || b.kind == physics::EntityKind::Box) {
            to_destroy.push_back(b.entity_id);
        }
    }
    for (physics::EntityId id : to_destroy) {
        world_->DestroyBody(id);
    }
}

bool SceneSession::add_object(const ir_io::SceneObject& obj, std::string* out_error) {
    if (!world_) return false;
    scene_.objects.push_back(obj);
    if (!compile_object_into_world(scene_.objects.back(), out_error)) {
        scene_.objects.pop_back();
        return false;
    }
    ++revision_;
    return true;
}

bool SceneSession::update_object(const std::string& uuid, const ir_io::SceneObject& updated, std::string* out_error) {
    auto it = std::find_if(scene_.objects.begin(), scene_.objects.end(), [&](const auto& o) { return o.uuid == uuid; });
    if (it == scene_.objects.end()) return false;
    *it = updated;
    ++revision_;
    return rebuild_physics(out_error);
}

bool SceneSession::remove_object(const std::string& uuid) {
    auto it = std::find_if(scene_.objects.begin(), scene_.objects.end(), [&](const auto& o) { return o.uuid == uuid; });
    if (it == scene_.objects.end()) return false;
    scene_.objects.erase(it);
    ++revision_;
    ++revision_;
    return rebuild_physics();
}

void SceneSession::push_undo() {
    undo_stack_.push_back(scene_);
    if (undo_stack_.size() > 64) undo_stack_.erase(undo_stack_.begin());
    redo_stack_.clear();
}

bool SceneSession::undo(std::string* out_error) {
    if (undo_stack_.empty()) return false;
    redo_stack_.push_back(scene_);
    scene_ = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    ++revision_;
    return rebuild_physics(out_error);
}

bool SceneSession::redo(std::string* out_error) {
    if (redo_stack_.empty()) return false;
    undo_stack_.push_back(scene_);
    scene_ = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    ++revision_;
    return rebuild_physics(out_error);
}

std::optional<std::string> SceneSession::duplicate_above(const std::string& uuid, float dy) {
    auto it = std::find_if(scene_.objects.begin(), scene_.objects.end(), [&](const auto& o) { return o.uuid == uuid; });
    if (it == scene_.objects.end()) return std::nullopt;
    ir_io::SceneObject copy = *it;
    copy.uuid = uuid + "_dup_" + std::to_string(next_id_++);
    copy.position.y += dy;
    copy.track.start_pos.y += dy;
    copy.track.finish_pos.y += dy;
    if (!add_object(copy)) return std::nullopt;
    return copy.uuid;
}

std::optional<ir_io::Vec3> SceneSession::endcap_snap_pos(const ir_io::Vec3& query, float radius) const {
    float best_d2 = radius * radius;
    std::optional<ir_io::Vec3> best;
    for (const auto& obj : scene_.objects) {
        if (obj.type != ir_io::SceneObjectType::Track && obj.type != ir_io::SceneObjectType::Treadmill) continue;
        if (float d2 = dist_sq(query, obj.track.start_pos); d2 <= best_d2) { best_d2 = d2; best = obj.track.start_pos; }
        if (float d2 = dist_sq(query, obj.track.finish_pos); d2 <= best_d2) { best_d2 = d2; best = obj.track.finish_pos; }
    }
    return best;
}

bool SceneSession::adjust_track_endcap(const std::string& uuid, bool is_start, const ir_io::Vec3& new_pos, bool joint_mode) {
    auto it = std::find_if(scene_.objects.begin(), scene_.objects.end(), [&](const auto& o) { return o.uuid == uuid; });
    if (it == scene_.objects.end()) return false;
    ir_io::Vec3 old_pos = is_start ? it->track.start_pos : it->track.finish_pos;
    if (is_start) it->track.start_pos = new_pos;
    else it->track.finish_pos = new_pos;

    if (joint_mode) {
        for (auto& o : scene_.objects) {
            if (o.uuid == uuid) continue;
            if (o.type != ir_io::SceneObjectType::Track && o.type != ir_io::SceneObjectType::Treadmill) continue;
            if (dist_sq(o.track.start_pos, old_pos) < 1e-4f) o.track.start_pos = new_pos;
            if (dist_sq(o.track.finish_pos, old_pos) < 1e-4f) o.track.finish_pos = new_pos;
        }
    }
    ++revision_;
    return rebuild_physics();
}

bool SceneSession::save_mrm(const std::filesystem::path& path, std::string* out_error) const {
    std::ofstream ofs(path);
    if (!ofs) { if (out_error) *out_error = "Failed to open file for writing"; return false; }
    ofs << ir_io::serialize_scene_json(scene_);
    return ofs.good();
}

bool SceneSession::load_mrm(const std::filesystem::path& path, std::string* out_error) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) { if (out_error) *out_error = "Failed to open .mrm file"; return false; }
    auto sz = ifs.tellg();
    if (sz <= 0 || static_cast<std::size_t>(sz) > ir_io::kMaxInputBytes) {
        if (out_error) *out_error = ".mrm file size exceeds 16MB limit (INV-06)";
        return false;
    }
    ifs.seekg(0);
    std::string content(static_cast<std::size_t>(sz), '\0');
    if (!ifs.read(content.data(), sz)) return false;
    auto sc = ir_io::deserialize_scene_json(content, out_error);
    if (!sc) return false;
    return load_scene(*sc, out_error);
}

bool SceneSession::save_mrmb(const std::filesystem::path& path, std::string* out_error) const {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) { if (out_error) *out_error = "Failed to open .mrmb file for writing"; return false; }
    auto bytes = ir_io::serialize_scene_binary(scene_);
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return ofs.good();
}

bool SceneSession::load_mrmb(const std::filesystem::path& path, std::string* out_error) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) { if (out_error) *out_error = "Failed to open .mrmb file"; return false; }
    auto sz = ifs.tellg();
    if (sz <= 0 || static_cast<std::size_t>(sz) > ir_io::kMaxInputBytes) {
        if (out_error) *out_error = ".mrmb file size exceeds 16MB limit (INV-06)";
        return false;
    }
    std::vector<uint8_t> buf(static_cast<std::size_t>(sz));
    ifs.seekg(0);
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) return false;
    auto sc = ir_io::deserialize_scene_binary(buf.data(), buf.size(), out_error);
    if (!sc) return false;
    return load_scene(*sc, out_error);
}

bool SceneSession::import_legacy_scene(std::string_view text, std::string* out_error) {
    auto sc = ir_io::parse_legacy_scene(text, out_error);
    if (!sc) return false;
    return load_scene(*sc, out_error);
}

std::string SceneSession::export_legacy_scene(std::vector<std::string>* out_warnings) const {
    return ir_io::export_legacy_scene(scene_, out_warnings);
}

std::optional<std::string> SceneSession::import_contraption_dsl(std::string_view text, const ir_io::Vec3& pos, std::string* out_error) {
    auto def = ir_io::parse_contraption_dsl(text, out_error);
    if (!def) return std::nullopt;
    ir_io::SceneObject obj;
    obj.uuid = "contraption_" + std::to_string(next_id_++);
    obj.type = ir_io::SceneObjectType::Contraption;
    obj.position = pos;
    obj.contraption = std::move(*def);
    if (!add_object(obj, out_error)) return std::nullopt;
    return obj.uuid;
}

std::optional<std::string> SceneSession::export_contraption_dsl(const std::string& uuid) const {
    auto it = std::find_if(scene_.objects.begin(), scene_.objects.end(), [&](const auto& o) { return o.uuid == uuid; });
    if (it == scene_.objects.end() || it->type != ir_io::SceneObjectType::Contraption) return std::nullopt;
    return ir_io::export_contraption_dsl(it->contraption);
}

std::string SceneSession::export_selected_tracks_stl(const std::vector<std::string>& uuids) const {
    ir_io::MeshData combined;
    for (const auto& u : uuids) {
        auto it = std::find_if(scene_.objects.begin(), scene_.objects.end(), [&](const auto& o) { return o.uuid == u; });
        if (it == scene_.objects.end()) continue;
        if (it->type != ir_io::SceneObjectType::Track && it->type != ir_io::SceneObjectType::Treadmill) continue;
        physics::TrackSweepParams tsp;
        tsp.start_pos = to_phys(it->track.start_pos);
        tsp.finish_pos = to_phys(it->track.finish_pos);
        tsp.start_width = it->track.start_width;
        tsp.finish_width = it->track.finish_width;
        tsp.sections = static_cast<uint32_t>(std::max(1, it->track.sections));
        tsp.profile.grid_size = it->track.cross_section.grid_size > 0.0f ? it->track.cross_section.grid_size : 10.0f;
        if (it->track.cross_section.segments.empty()) {
            tsp.profile.segments = {{0, 4, 2, 0}, {2, 0, 8, 0}, {8, 0, 10, 4}};
        } else {
            for (const auto& s : it->track.cross_section.segments) tsp.profile.segments.push_back({s.x0, s.y0, s.x1, s.y1});
        }
        auto compiled = physics::GeometryCompiler::CompileTrackSweep(tsp);
        uint32_t base = static_cast<uint32_t>(combined.positions.size());
        for (const auto& p : compiled.render_mesh.vertices) combined.positions.push_back(ir_io::Vec3{p.x, p.y, p.z});
        for (const auto& n : compiled.render_mesh.normals) combined.normals.push_back(ir_io::Vec3{n.x, n.y, n.z});
        for (uint32_t idx : compiled.render_mesh.indices) combined.indices.push_back(base + idx);
    }
    return ir_io::write_stl_ascii(combined, "mrm_tracks");
}

} // namespace mrm::app
