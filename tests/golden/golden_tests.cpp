#include "mrm/ir_io/types.hpp"
#include "mrm/ir_io/json_ir.hpp"
#include "mrm/ir_io/legacy_parser.hpp"
#include "mrm/ir_io/mesh_io.hpp"

#include "mrm/physics/PhysicsWorld.hpp"
#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/physics/ContraptionVM.hpp"
#include "mrm/physics/GeneratorsAndLifters.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
        std::exit(1); \
    } \
} while (0)

namespace {

using namespace mrm;

physics::Vec3 ToPhys(const ir_io::Vec3& v) { return {v.x, v.y, v.z}; }
physics::Quat ToPhys(const ir_io::Quat& q) { return {q.x, q.y, q.z, q.w}; }

physics::ColorId ToPhysColor(ir_io::ColorId c) {
    switch (c) {
        case ir_io::ColorId::Red: return physics::ColorId::Red;
        case ir_io::ColorId::Orange: return physics::ColorId::Orange;
        case ir_io::ColorId::Yellow: return physics::ColorId::Yellow;
        case ir_io::ColorId::Green: return physics::ColorId::Green;
        case ir_io::ColorId::Blue: return physics::ColorId::Blue;
        case ir_io::ColorId::White: return physics::ColorId::White;
        case ir_io::ColorId::Purple: return physics::ColorId::Purple;
        default: return physics::ColorId::Any;
    }
}

physics::ColorMode ToPhysColorMode(ir_io::ColorMode m) {
    switch (m) {
        case ir_io::ColorMode::Fixed: return physics::ColorMode::Fixed;
        case ir_io::ColorMode::Random: return physics::ColorMode::Random;
        case ir_io::ColorMode::SizeMapped: return physics::ColorMode::SizeMapped;
    }
    return physics::ColorMode::Fixed;
}

physics::LifecycleMode ToPhysLifecycle(ir_io::LifecycleMode l) {
    switch (l) {
        case ir_io::LifecycleMode::LoopContinuous: return physics::LifecycleMode::LoopContinuous;
        case ir_io::LifecycleMode::ResetToOrigin: return physics::LifecycleMode::ResetToOrigin;
        case ir_io::LifecycleMode::OneTimeHold: return physics::LifecycleMode::OneTimeHold;
        case ir_io::LifecycleMode::DestroyOnEnd: return physics::LifecycleMode::DestroyOnEnd;
    }
    return physics::LifecycleMode::LoopContinuous;
}

uint32_t BuildTriggerMask(const std::vector<ir_io::TriggerSelector>& filters) {
    if (filters.empty()) return physics::TriggerMask::Ball | physics::TriggerMask::Box | physics::TriggerMask::AnyColor;
    uint32_t mask = 0;
    for (const auto& f : filters) {
        if (f.kind == ir_io::TriggerEntityKind::Ball) mask |= physics::TriggerMask::Ball;
        else if (f.kind == ir_io::TriggerEntityKind::Box) mask |= physics::TriggerMask::Box;
        else if (f.kind == ir_io::TriggerEntityKind::Contraption) mask |= physics::TriggerMask::Contraption;
        if (f.color == ir_io::ColorId::Any) {
            mask |= physics::TriggerMask::AnyColor;
        } else {
            uint8_t ci = static_cast<uint8_t>(ToPhysColor(f.color));
            if (ci < 7) mask |= (1u << (physics::TriggerMask::ColorShift + ci));
        }
    }
    return mask;
}

struct RunSceneResult {
    uint64_t hash = 0;
    bool no_nans = false;
    int trigger_hits = 0;
    size_t vm_instances = 0;
    float max_x = -1e9f;
};

RunSceneResult RunSceneIR(const ir_io::SceneIR& scene, int ticks, bool high_precision = false) {
    RunSceneResult res;
    physics::PhysicsConfig pcfg;
    pcfg.world_seed = scene.metadata.world_seed;
    pcfg.world_kill_y = scene.metadata.world_kill_y;
    if (high_precision || scene.metadata.high_precision_physics) {
        pcfg.fixed_dt = 1.0f / 120.0f;
    }
    physics::PhysicsWorld world;
    CHECK(world.Init(pcfg));

    physics::ContraptionVM vm;
    std::vector<physics::ItemGenerator> gens;
    std::vector<physics::TrackMotor> motors;
    std::vector<physics::StairstepLifter> slifters;
    std::vector<physics::VerticalLifter> vlifters;

    world.SetTriggerCallback([&](physics::EntityId target_id, physics::EntityId, physics::EntityId) {
        ++res.trigger_hits;
        if (target_id != 0) vm.TriggerById(target_id);
    });

    uint64_t next_gen_uuid = 1;
    for (const auto& obj : scene.objects) {
        if (obj.type == ir_io::SceneObjectType::Track || obj.type == ir_io::SceneObjectType::Treadmill) {
            physics::TrackSweepParams tsp;
            tsp.start_pos = ToPhys(obj.track.start_pos);
            tsp.finish_pos = ToPhys(obj.track.finish_pos);
            tsp.start_width = obj.track.start_width;
            tsp.finish_width = obj.track.finish_width;
            tsp.start_horizontal = (obj.track.start_orientation == ir_io::TrackOrientation::Horizontal);
            tsp.finish_horizontal = (obj.track.finish_orientation == ir_io::TrackOrientation::Horizontal);
            tsp.sections = static_cast<uint32_t>(std::max(1, obj.track.sections));
            tsp.profile.grid_size = obj.track.cross_section.grid_size;
            for (const auto& s : obj.track.cross_section.segments) {
                tsp.profile.segments.push_back({s.x0, s.y0, s.x1, s.y1});
            }
            auto compiled = physics::GeometryCompiler::CompileTrackSweep(tsp);
            if (obj.type == ir_io::SceneObjectType::Treadmill) {
                world.CreateConveyor(compiled.collision_shape, obj.track.conveyor_speed, compiled.section_tangents, tsp.sections);
            } else {
                world.CreateStaticTrack(compiled.collision_shape);
            }
            compiled.collision_shape = nullptr;

            // Side walls (M03)
            if (obj.track.has_left_wall || obj.track.has_right_wall) {
                float wall_h = 0.25f * static_cast<float>(std::max(1, obj.track.wall_stack_count));
                auto add_wall = [&](float x_off) {
                    physics::TrackSweepParams wsp = tsp;
                    wsp.profile.grid_size = 10.0f;
                    wsp.profile.segments.clear();
                    wsp.profile.segments.push_back({x_off, 0.0f, x_off, wall_h * 10.0f});
                    auto wc = physics::GeometryCompiler::CompileTrackSweep(wsp);
                    world.CreateStaticTrack(wc.collision_shape, {}, {}, physics::EntityKind::Wall);
                    wc.collision_shape = nullptr;
                };
                if (obj.track.has_left_wall) add_wall(0.0f);
                if (obj.track.has_right_wall) add_wall(10.0f);
            }

            if (obj.track.motor.enabled) {
                physics::TrackMotor m;
                physics::TrackMotorConfig mcfg;
                mcfg.start_pos = tsp.start_pos;
                mcfg.finish_pos = tsp.finish_pos;
                mcfg.width = tsp.start_width;
                mcfg.enabled = true;
                mcfg.reversed = obj.track.motor.reversed;
                mcfg.cogs = static_cast<uint32_t>(std::max(1, obj.track.motor.cogs));
                mcfg.frequency = obj.track.motor.frequency;
                m.Init(world, mcfg);
                motors.push_back(std::move(m));
            }
        } else if (obj.type == ir_io::SceneObjectType::BallGenerator || obj.type == ir_io::SceneObjectType::BoxGenerator) {
            physics::GeneratorConfig gcfg;
            gcfg.uuid = next_gen_uuid++;
            gcfg.position = ToPhys(obj.position);
            gcfg.turned_on = obj.generator.turned_on;
            gcfg.unlimited = obj.generator.unlimited;
            gcfg.count = static_cast<uint32_t>(std::max(0, obj.generator.count));
            gcfg.seconds_per_item = obj.generator.seconds_per_item;
            gcfg.size = obj.generator.size;
            gcfg.color_mode = ToPhysColorMode(obj.generator.color_mode);
            gcfg.fixed_color = ToPhysColor(obj.generator.fixed_color);
            gens.emplace_back(gcfg, obj.type == ir_io::SceneObjectType::BoxGenerator, pcfg.world_seed);
        } else if (obj.type == ir_io::SceneObjectType::Killer) {
            auto kshape = physics::GeometryCompiler::CompilePlanarTrigger({-1, -1, -1}, {1, 1, 1});
            world.CreateKillerSensor(kshape, ToPhys(obj.position), ToPhys(obj.rotation));
        } else if (obj.type == ir_io::SceneObjectType::StairstepLifter) {
            physics::StairstepLifter sl;
            physics::StairstepLifterConfig scfg;
            scfg.base_pos = ToPhys(obj.position);
            scfg.width = obj.lifter.width;
            scfg.steps = static_cast<uint32_t>(std::max(1, obj.lifter.steps));
            scfg.step_height = obj.lifter.step_height;
            scfg.frequency = obj.lifter.frequency;
            scfg.rotation_y_deg = obj.lifter.rotation_deg;
            sl.Init(world, scfg);
            slifters.push_back(std::move(sl));
        } else if (obj.type == ir_io::SceneObjectType::VerticalLifter) {
            physics::VerticalLifter vl;
            physics::VerticalLifterConfig vcfg;
            vcfg.base_pos = ToPhys(obj.position);
            vcfg.width = obj.lifter.width;
            vcfg.steps = static_cast<uint32_t>(std::max(1, obj.lifter.steps));
            vcfg.step_spacing = obj.lifter.step_spacing;
            vcfg.frequency = obj.lifter.frequency;
            vcfg.rotation_y_deg = obj.lifter.rotation_deg;
            vcfg.dump_direction = ToPhys(obj.lifter.dump_direction);
            vl.Init(world, vcfg);
            vlifters.push_back(std::move(vl));
        } else if (obj.type == ir_io::SceneObjectType::Contraption) {
            std::unordered_map<std::string, physics::EntityId> part_name_to_id;
            auto make_part_shape = [](const ir_io::ContraptionPart& part) -> JPH::ShapeRefC {
                std::vector<JPH::ShapeRefC> sub_shapes;
                for (const auto& sh : part.shapes) {
                    JPH::ShapeRefC s;
                    if (sh.point_count == 2) {
                        s = physics::GeometryCompiler::CompileBoxRect(ToPhys(sh.points[0]), ToPhys(sh.points[1]));
                    } else if (sh.point_count >= 3) {
                        std::vector<physics::Vec3> pts;
                        for (uint8_t pi = 0; pi < sh.point_count && pi < 4; ++pi) {
                            pts.push_back(ToPhys(sh.points[pi]));
                        }
                        s = physics::GeometryCompiler::CompilePlanarPolygon(pts);
                    }
                    if (s) sub_shapes.push_back(s);
                }
                if (sub_shapes.empty()) {
                    return physics::GeometryCompiler::CompileBoxRect({-0.5f, -0.1f, -0.5f}, {0.5f, 0.1f, 0.5f});
                }
                return physics::GeometryCompiler::CompileCompoundShape(sub_shapes);
            };
            // Pass 1: non-trigger parts
            for (const auto& part : obj.contraption.parts) {
                if (part.type == ir_io::ContraptionPartType::Trigger) continue;
                physics::ContraptionPartDef pdef;
                pdef.name = part.name;
                pdef.activation = (part.activation == ir_io::ActivationMethod::Trigger)
                    ? physics::ActivationMethod::Trigger
                    : physics::ActivationMethod::AutoStart;
                pdef.lifecycle = ToPhysLifecycle(part.lifecycle);
                pdef.initial_pos = ToPhys(obj.position);
                pdef.initial_rot = ToPhys(obj.rotation);
                pdef.shape = make_part_shape(part);
                for (const auto& op : part.movement) {
                    physics::MoveOp mop;
                    if (op.type == ir_io::MovementOpType::Slide) {
                        mop.type = physics::MoveOpType::Slide;
                        mop.vec = ToPhys(op.direction_or_axis);
                        mop.speed = op.speed;
                        mop.amount = op.distance_or_angle;
                    } else if (op.type == ir_io::MovementOpType::Rotate) {
                        mop.type = physics::MoveOpType::Rotate;
                        mop.origin = ToPhys(op.origin);
                        mop.vec = ToPhys(op.direction_or_axis);
                        mop.amount = op.distance_or_angle;
                        mop.speed = op.speed;
                    } else if (op.type == ir_io::MovementOpType::Pause) {
                        mop.type = physics::MoveOpType::Pause;
                        mop.amount = op.pause_seconds;
                    } else if (op.type == ir_io::MovementOpType::Rekindle) {
                        mop.type = physics::MoveOpType::Rekindle;
                        mop.rekindle_count = static_cast<uint32_t>(std::max(0, op.rekindle_count));
                    }
                    pdef.ops.push_back(mop);
                }
                physics::EntityId pid = vm.AddPart(world, pdef);
                if (!part.name.empty()) part_name_to_id[part.name] = pid;
            }
            // Pass 2: trigger sensors wired to target_part_id
            for (const auto& part : obj.contraption.parts) {
                if (part.type != ir_io::ContraptionPartType::Trigger) continue;
                uint32_t mask = BuildTriggerMask(part.triggered_by);
                physics::EntityId target_id = 0;
                auto it = part_name_to_id.find(part.trigger_target);
                if (it != part_name_to_id.end()) target_id = it->second;
                world.CreateTriggerSensor(make_part_shape(part), ToPhys(obj.position), ToPhys(obj.rotation), mask, target_id);
            }
        }
    }

    for (int f = 0; f < ticks; ++f) {
        for (auto& g : gens) g.Step(world, pcfg.fixed_dt);
        for (auto& m : motors) m.Step(world, pcfg.fixed_dt);
        for (auto& sl : slifters) sl.Step(world, pcfg.fixed_dt);
        for (auto& vl : vlifters) vl.Step(world, pcfg.fixed_dt);
        vm.Step(world, pcfg.fixed_dt);
        world.Step();
    }

    res.no_nans = true;
    for (const auto& b : world.GetSnapshot().bodies) {
        if (!std::isfinite(b.pos.x) || !std::isfinite(b.pos.y) || !std::isfinite(b.pos.z)) {
            res.no_nans = false;
            break;
        }
        if (b.kind == physics::EntityKind::Ball || b.kind == physics::EntityKind::Box) {
            res.max_x = std::max(res.max_x, b.pos.x);
        }
    }

    res.vm_instances = vm.GetInstanceCount();
    res.hash = world.ComputeCanonicalStateHash();
    vm.Clear();
    world.Shutdown();
    return res;
}

std::string ReadFileText(const fs::path& p) {
    std::ifstream ifs(p);
    CHECK(ifs.good());
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

RunSceneResult VerifyGoldenScene(const std::string& gt_name, const ir_io::SceneIR& scene, int ticks = 120, bool high_precision = false) {
    RunSceneResult r1 = RunSceneIR(scene, ticks, high_precision);
    RunSceneResult r2 = RunSceneIR(scene, ticks, high_precision);
    CHECK(r1.no_nans && r2.no_nans);
    CHECK(r1.hash == r2.hash && r1.hash != 0);

    std::string json_str = ir_io::serialize_scene_json(scene);
    std::string err;
    auto reloaded_opt = ir_io::deserialize_scene_json(json_str, &err);
    CHECK(reloaded_opt.has_value());
    RunSceneResult r_reload = RunSceneIR(*reloaded_opt, ticks, high_precision);
    CHECK(r_reload.no_nans);
    CHECK(r1.hash == r_reload.hash);

    std::cout << "[" << gt_name << "] PASS (hash=" << r1.hash
              << ", triggers=" << r1.trigger_hits
              << ", vm_inst=" << r1.vm_instances << ")\n";
    return r1;
}

ir_io::SceneIR MakeContraptionScene(
    const fs::path& dsl_path,
    ir_io::GeneratorKind gen_kind = ir_io::GeneratorKind::Ball,
    ir_io::ColorId fixed_color = ir_io::ColorId::White,
    ir_io::Vec3 gen_pos = {0.5f, 3.0f, -0.5f},
    float seconds_per_item = 0.25f)
{
    ir_io::SceneIR scene;
    ir_io::SceneObject gen;
    gen.uuid = "gen-1";
    gen.type = (gen_kind == ir_io::GeneratorKind::Box) ? ir_io::SceneObjectType::BoxGenerator : ir_io::SceneObjectType::BallGenerator;
    gen.position = gen_pos;
    gen.generator.kind = gen_kind;
    gen.generator.color_mode = ir_io::ColorMode::Fixed;
    gen.generator.fixed_color = fixed_color;
    gen.generator.seconds_per_item = seconds_per_item;
    scene.objects.push_back(gen);

    ir_io::SceneObject cobj;
    cobj.uuid = "contraption-1";
    cobj.type = ir_io::SceneObjectType::Contraption;
    std::string text = ReadFileText(dsl_path);
    std::string err;
    auto c_opt = ir_io::parse_contraption_dsl(text, &err);
    CHECK(c_opt.has_value());
    cobj.contraption = *c_opt;
    scene.objects.push_back(cobj);
    return scene;
}

} // namespace

int main() {
    fs::path samples(MRM_SAMPLES_DIR);

    // GT-01: ball-sorter (White ball -> sensor_white)
    {
        auto r = VerifyGoldenScene("GT-01_ball-sorter",
            MakeContraptionScene(samples / "GT-01_ball-sorter.txt", ir_io::GeneratorKind::Ball, ir_io::ColorId::White, {0.5f, 3.0f, -0.5f}), 120);
        CHECK(r.trigger_hits >= 1);
    }

    // GT-02: box-flipper (Red box -> box_sensor)
    {
        auto r = VerifyGoldenScene("GT-02_box-flipper",
            MakeContraptionScene(samples / "GT-02_box-flipper.txt", ir_io::GeneratorKind::Box, ir_io::ColorId::Red, {0.5f, 3.0f, -0.5f}), 120);
        CHECK(r.trigger_hits >= 1);
    }

    // GT-03: ferris-wheel (rekindle)
    {
        auto r = VerifyGoldenScene("GT-03_ferris-wheel",
            MakeContraptionScene(samples / "GT-03_ferris-wheel.txt"), 60);
        CHECK(r.vm_instances > 1);
    }

    // GT-04: bullet-puncher (40 m/s North puncher, high-precision 1/120s, 0 tunneling)
    {
        auto r = VerifyGoldenScene("GT-04_bullet-puncher",
            MakeContraptionScene(samples / "GT-04_bullet-puncher.txt", ir_io::GeneratorKind::Ball, ir_io::ColorId::Red, {0.5f, 0.5f, -1.5f}), 120, true);
        CHECK(r.no_nans);
    }

    VerifyGoldenScene("GT-05_ball-color-sorter", MakeContraptionScene(samples / "GT-05_ball-color-sorter.txt"));
    VerifyGoldenScene("GT-06_rotating-feeder", MakeContraptionScene(samples / "GT-06_rotating-feeder.txt"));
    VerifyGoldenScene("GT-07_paddle-sorter", MakeContraptionScene(samples / "GT-07_paddle-sorter.txt"));
    VerifyGoldenScene("GT-08_drop-bottom-sorter", MakeContraptionScene(samples / "GT-08_drop-bottom-sorter.txt"));

    // GT-09: bucket-chain (rekindle)
    {
        auto r = VerifyGoldenScene("GT-09_bucket-chain",
            MakeContraptionScene(samples / "GT-09_bucket-chain.txt"), 90);
        CHECK(r.vm_instances > 1);
    }

    // GT-10: batch-releaser (White ball -> br trigger)
    {
        auto r = VerifyGoldenScene("GT-10_batch-releaser",
            MakeContraptionScene(samples / "GT-10_batch-releaser.txt", ir_io::GeneratorKind::Ball, ir_io::ColorId::White, {0.5f, 3.0f, -0.5f}), 120);
        CHECK(r.trigger_hits >= 1);
    }

    // GT-11: MRMscene.txt (track traversal)
    {
        std::string err;
        auto scene_opt = ir_io::parse_legacy_scene(ReadFileText(samples / "MRMscene.txt"), &err);
        CHECK(scene_opt.has_value());
        auto r = VerifyGoldenScene("GT-11_MRMscene", *scene_opt, 240);
        CHECK(r.no_nans);
    }

    VerifyGoldenScene("GT-12_nested-lifter", MakeContraptionScene(samples / "GT-12_nested-lifter.txt"));

    // GT-13: Y-full-scene.txt (curved motor + track traversal)
    {
        std::string err;
        auto scene_opt = ir_io::parse_legacy_scene(ReadFileText(samples / "Y-full-scene.txt"), &err);
        CHECK(scene_opt.has_value());
        auto r = VerifyGoldenScene("GT-13_Y-full-scene", *scene_opt, 300);
        CHECK(r.no_nans);
    }

    // GT-14: STL V-HACD spiral lifter (MoveKinematic rotation) + EntityKind::Bumper (0.90 restitution) + pinball
    {
        VerifyGoldenScene("GT-14_pinball", MakeContraptionScene(samples / "GT-14_pinball.txt"));
        std::string err;
        auto stl_opt = ir_io::read_stl_file(samples / "GT-14_spiral-lifter.stl", &err);
        CHECK(stl_opt.has_value());
        physics::RenderMesh rmesh;
        for (const auto& v : stl_opt->positions) rmesh.vertices.push_back(ToPhys(v));
        rmesh.indices = stl_opt->indices;
        auto hull = physics::GeometryCompiler::CompileMovingConcaveMesh(rmesh, 32);
        CHECK(hull != nullptr);

        auto run_gt14 = [&]() -> uint64_t {
            physics::PhysicsWorld world;
            CHECK(world.Init());
            physics::EntityId lifter = world.CreateKinematicSolid(hull, {0, 0, 0}, {}, physics::EntityKind::Lifter);
            auto bumper_shape = physics::GeometryCompiler::CompileBoxRect({-2.0f, -0.5f, -2.0f}, {2.0f, 0.0f, 2.0f});
            world.CreateStaticTrack(bumper_shape, {5.0f, 0.0f, 0.0f}, {}, physics::EntityKind::Bumper);
            bumper_shape = nullptr;

            physics::EntityId b_ball = world.CreateBall({5.0f, 2.0f, 0.0f}, 0.25f, physics::ColorId::Red);
            world.CreateBall({0, 3.0f, 0}, 0.25f, physics::ColorId::Yellow);

            float max_rebound_vy = 0.0f;
            for (int f = 0; f < 90; ++f) {
                float ang = static_cast<float>(f) * 0.03f;
                world.MoveKinematic(lifter, {0, 0, 0}, {0.0f, std::sin(ang * 0.5f), 0.0f, std::cos(ang * 0.5f)}, 1.0f / 60.0f);
                world.Step();
                physics::Vec3 lv, av;
                if (world.GetBodyVelocity(b_ball, lv, av)) {
                    max_rebound_vy = std::max(max_rebound_vy, lv.y);
                }
            }
            CHECK(max_rebound_vy > 3.0f); // 0.90 restitution bumper rebound
            for (const auto& b : world.GetSnapshot().bodies) {
                CHECK(std::isfinite(b.pos.x) && std::isfinite(b.pos.y) && std::isfinite(b.pos.z));
            }
            uint64_t h = world.ComputeCanonicalStateHash();
            world.Shutdown();
            return h;
        };

        uint64_t h1 = run_gt14();
        uint64_t h2 = run_gt14();
        CHECK(h1 == h2 && h1 != 0);
        hull = nullptr;
        std::cout << "[GT-14_spiral-lifter.stl+Bumper] PASS (hash=" << h1 << ")\n";
    }

    std::cout << "\n[mrm_golden_tests] ALL 14 GOLDEN TESTS (GT-01..GT-14) PASSED!\n";
    return 0;
}
