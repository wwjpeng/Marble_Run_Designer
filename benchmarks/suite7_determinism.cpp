#include "bench_common.hpp"

#include "mrm/ir_io/json_ir.hpp"
#include "mrm/ir_io/legacy_parser.hpp"
#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/physics/GeneratorsAndLifters.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace mrm::bench {

namespace {

using physics::ColorId;
using physics::ContraptionPartDef;
using physics::ContraptionVM;
using physics::EntityId;
using physics::EntityKind;
using physics::GeometryCompiler;
using physics::PhysicsConfig;
using physics::PhysicsWorld;
using physics::Quat;
using physics::Vec3;

struct RunResult {
    std::uint64_t hash{0U};
    std::size_t body_count{0U};
    bool finite{false};
    bool initialized{false};
    std::string error;
};

struct RuntimeObjects {
    ContraptionVM vm;
    std::vector<physics::ItemGenerator> generators;
    std::vector<physics::TrackMotor> motors;
    std::vector<physics::StairstepLifter> stair_lifters;
    std::vector<physics::VerticalLifter> vertical_lifters;
    std::vector<JPH::ShapeRefC> shapes;

    void clear_shapes() noexcept {
        for (auto& shape : shapes) shape = nullptr;
        shapes.clear();
    }
};

std::string read_text(const std::filesystem::path& path, std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "cannot open " + path.string();
        return {};
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    if (!input.good() && !input.eof()) {
        error = "cannot read " + path.string();
        return {};
    }
    return contents.str();
}

physics::ColorId to_physics_color(ir_io::ColorId color) noexcept {
    switch (color) {
    case ir_io::ColorId::Red: return physics::ColorId::Red;
    case ir_io::ColorId::Orange: return physics::ColorId::Orange;
    case ir_io::ColorId::Yellow: return physics::ColorId::Yellow;
    case ir_io::ColorId::Green: return physics::ColorId::Green;
    case ir_io::ColorId::Blue: return physics::ColorId::Blue;
    case ir_io::ColorId::White: return physics::ColorId::White;
    case ir_io::ColorId::Purple: return physics::ColorId::Purple;
    case ir_io::ColorId::Any: break;
    }
    return physics::ColorId::Any;
}

physics::ColorMode to_physics_color_mode(ir_io::ColorMode mode) noexcept {
    switch (mode) {
    case ir_io::ColorMode::Fixed: return physics::ColorMode::Fixed;
    case ir_io::ColorMode::Random: return physics::ColorMode::Random;
    case ir_io::ColorMode::SizeMapped: return physics::ColorMode::SizeMapped;
    }
    return physics::ColorMode::Fixed;
}

physics::LifecycleMode to_physics_lifecycle(ir_io::LifecycleMode mode) noexcept {
    switch (mode) {
    case ir_io::LifecycleMode::LoopContinuous: return physics::LifecycleMode::LoopContinuous;
    case ir_io::LifecycleMode::ResetToOrigin: return physics::LifecycleMode::ResetToOrigin;
    case ir_io::LifecycleMode::OneTimeHold: return physics::LifecycleMode::OneTimeHold;
    case ir_io::LifecycleMode::DestroyOnEnd: return physics::LifecycleMode::DestroyOnEnd;
    }
    return physics::LifecycleMode::LoopContinuous;
}

Vec3 to_physics(const ir_io::Vec3& value) noexcept {
    return {value.x, value.y, value.z};
}

Quat to_physics(const ir_io::Quat& value) noexcept {
    return {value.x, value.y, value.z, value.w};
}

std::uint32_t trigger_mask(const std::vector<ir_io::TriggerSelector>& selectors) noexcept {
    if (selectors.empty()) {
        return physics::TriggerMask::Ball | physics::TriggerMask::Box |
               physics::TriggerMask::Contraption | physics::TriggerMask::AnyColor;
    }
    std::uint32_t mask = 0U;
    for (const auto& selector : selectors) {
        switch (selector.kind) {
        case ir_io::TriggerEntityKind::Ball: mask |= physics::TriggerMask::Ball; break;
        case ir_io::TriggerEntityKind::Box: mask |= physics::TriggerMask::Box; break;
        case ir_io::TriggerEntityKind::Contraption: mask |= physics::TriggerMask::Contraption; break;
        }
        if (selector.color == ir_io::ColorId::Any) {
            mask |= physics::TriggerMask::AnyColor;
        } else {
            const auto color = static_cast<std::uint8_t>(to_physics_color(selector.color));
            if (color < 7U) mask |= 1U << (physics::TriggerMask::ColorShift + color);
        }
    }
    return mask;
}

JPH::ShapeRefC part_shape(const ir_io::ContraptionPart& part) {
    std::vector<JPH::ShapeRefC> parts;
    for (const auto& shape : part.shapes) {
        JPH::ShapeRefC compiled;
        if (shape.point_count == 2U) {
            compiled = GeometryCompiler::CompileBoxRect(to_physics(shape.points[0]),
                                                        to_physics(shape.points[1]));
        } else if (shape.point_count >= 3U) {
            std::vector<Vec3> points;
            const auto count = std::min<std::uint8_t>(shape.point_count, 4U);
            points.reserve(count);
            for (std::uint8_t index = 0U; index < count; ++index) {
                points.push_back(to_physics(shape.points[index]));
            }
            compiled = GeometryCompiler::CompilePlanarPolygon(points);
        }
        if (compiled != nullptr) parts.push_back(compiled);
    }
    if (parts.empty()) {
        return GeometryCompiler::CompileBoxRect({-0.5F, -0.1F, -0.5F}, {0.5F, 0.1F, 0.5F});
    }
    if (parts.size() == 1U) return parts.front();
    return GeometryCompiler::CompileCompoundShape(parts);
}

void add_scene_objects(const ir_io::SceneIR& scene, PhysicsWorld& world, RuntimeObjects& runtime) {
    std::uint64_t generator_uuid = 1U;
    for (const auto& object : scene.objects) {
        switch (object.type) {
        case ir_io::SceneObjectType::Track:
        case ir_io::SceneObjectType::Treadmill: {
            physics::TrackSweepParams params;
            params.start_pos = to_physics(object.track.start_pos);
            params.finish_pos = to_physics(object.track.finish_pos);
            params.start_width = object.track.start_width;
            params.finish_width = object.track.finish_width;
            params.start_horizontal = object.track.start_orientation == ir_io::TrackOrientation::Horizontal;
            params.finish_horizontal = object.track.finish_orientation == ir_io::TrackOrientation::Horizontal;
            params.sections = static_cast<std::uint32_t>(std::max(1, object.track.sections));
            params.profile.grid_size = object.track.cross_section.grid_size;
            for (const auto& segment : object.track.cross_section.segments) {
                params.profile.segments.push_back({segment.x0, segment.y0, segment.x1, segment.y1});
            }
            if (params.profile.segments.empty()) {
                params.profile.segments.push_back({0.0F, 0.0F, 10.0F, 0.0F});
            }
            auto compiled = GeometryCompiler::CompileTrackSweep(params);
            if (compiled.collision_shape != nullptr) {
                if (object.type == ir_io::SceneObjectType::Treadmill) {
                    world.CreateConveyor(compiled.collision_shape, object.track.conveyor_speed,
                                         compiled.section_tangents, params.sections,
                                         to_physics(object.position), to_physics(object.rotation));
                } else {
                    world.CreateStaticTrack(compiled.collision_shape, to_physics(object.position),
                                            to_physics(object.rotation));
                }
                runtime.shapes.push_back(compiled.collision_shape);
            }
            if (object.track.has_left_wall || object.track.has_right_wall) {
                const float wall_height = 0.25F * static_cast<float>(std::max(1, object.track.wall_stack_count));
                const auto add_wall = [&](float offset) {
                    auto wall_params = params;
                    wall_params.profile.grid_size = 10.0F;
                    wall_params.profile.segments.clear();
                    wall_params.profile.segments.push_back({offset, 0.0F, offset, wall_height * 10.0F});
                    auto wall = GeometryCompiler::CompileTrackSweep(wall_params);
                    if (wall.collision_shape != nullptr) {
                        world.CreateStaticTrack(wall.collision_shape, to_physics(object.position),
                                                to_physics(object.rotation), EntityKind::Wall);
                        runtime.shapes.push_back(wall.collision_shape);
                    }
                };
                if (object.track.has_left_wall) add_wall(0.0F);
                if (object.track.has_right_wall) add_wall(10.0F);
            }
            if (object.track.motor.enabled) {
                physics::TrackMotorConfig motor_config;
                motor_config.start_pos = params.start_pos + to_physics(object.position);
                motor_config.finish_pos = params.finish_pos + to_physics(object.position);
                motor_config.width = params.start_width;
                motor_config.enabled = true;
                motor_config.reversed = object.track.motor.reversed;
                motor_config.cogs = static_cast<std::uint32_t>(std::max(1, object.track.motor.cogs));
                motor_config.frequency = object.track.motor.frequency;
                physics::TrackMotor motor;
                motor.Init(world, motor_config);
                runtime.motors.push_back(std::move(motor));
            }
            break;
        }
        case ir_io::SceneObjectType::BallGenerator:
        case ir_io::SceneObjectType::BoxGenerator: {
            physics::GeneratorConfig generator;
            generator.uuid = generator_uuid++;
            generator.position = to_physics(object.position);
            generator.turned_on = object.generator.turned_on;
            generator.unlimited = object.generator.unlimited;
            generator.count = static_cast<std::uint32_t>(std::max(0, object.generator.count));
            generator.seconds_per_item = object.generator.seconds_per_item;
            generator.size = object.generator.size;
            generator.color_mode = to_physics_color_mode(object.generator.color_mode);
            generator.fixed_color = to_physics_color(object.generator.fixed_color);
            runtime.generators.emplace_back(generator,
                                           object.type == ir_io::SceneObjectType::BoxGenerator,
                                           scene.metadata.world_seed);
            break;
        }
        case ir_io::SceneObjectType::Killer: {
            auto shape = GeometryCompiler::CompilePlanarTrigger({-1.0F, -1.0F, -1.0F},
                                                                  {1.0F, 1.0F, 1.0F});
            if (shape != nullptr) {
                world.CreateKillerSensor(shape, to_physics(object.position), to_physics(object.rotation));
                runtime.shapes.push_back(shape);
            }
            break;
        }
        case ir_io::SceneObjectType::StairstepLifter: {
            physics::StairstepLifterConfig config;
            config.base_pos = to_physics(object.position);
            config.width = object.lifter.width;
            config.steps = static_cast<std::uint32_t>(std::max(1, object.lifter.steps));
            config.step_height = object.lifter.step_height;
            config.frequency = object.lifter.frequency;
            config.rotation_y_deg = object.lifter.rotation_deg;
            physics::StairstepLifter lifter;
            lifter.Init(world, config);
            runtime.stair_lifters.push_back(std::move(lifter));
            break;
        }
        case ir_io::SceneObjectType::VerticalLifter: {
            physics::VerticalLifterConfig config;
            config.base_pos = to_physics(object.position);
            config.width = object.lifter.width;
            config.steps = static_cast<std::uint32_t>(std::max(1, object.lifter.steps));
            config.step_spacing = object.lifter.step_spacing;
            config.frequency = object.lifter.frequency;
            config.rotation_y_deg = object.lifter.rotation_deg;
            config.dump_direction = to_physics(object.lifter.dump_direction);
            physics::VerticalLifter lifter;
            lifter.Init(world, config);
            runtime.vertical_lifters.push_back(std::move(lifter));
            break;
        }
        case ir_io::SceneObjectType::Contraption: {
            std::vector<std::pair<std::string, EntityId>> part_ids;
            for (const auto& part : object.contraption.parts) {
                if (part.type == ir_io::ContraptionPartType::Trigger) continue;
                ContraptionPartDef definition;
                definition.name = part.name;
                definition.activation = part.activation == ir_io::ActivationMethod::Trigger
                    ? physics::ActivationMethod::Trigger : physics::ActivationMethod::AutoStart;
                definition.lifecycle = to_physics_lifecycle(part.lifecycle);
                definition.initial_pos = to_physics(object.position);
                definition.initial_rot = to_physics(object.rotation);
                definition.shape = part_shape(part);
                if (definition.shape != nullptr) runtime.shapes.push_back(definition.shape);
                for (const auto& op : part.movement) {
                    physics::MoveOp move;
                    move.vec = to_physics(op.direction_or_axis);
                    move.origin = to_physics(op.origin);
                    move.speed = op.speed;
                    move.amount = op.type == ir_io::MovementOpType::Pause
                        ? op.pause_seconds : op.distance_or_angle;
                    move.rekindle_count = static_cast<std::uint32_t>(std::max(0, op.rekindle_count));
                    switch (op.type) {
                    case ir_io::MovementOpType::Slide: move.type = physics::MoveOpType::Slide; break;
                    case ir_io::MovementOpType::Rotate: move.type = physics::MoveOpType::Rotate; break;
                    case ir_io::MovementOpType::Pause: move.type = physics::MoveOpType::Pause; break;
                    case ir_io::MovementOpType::Rekindle: move.type = physics::MoveOpType::Rekindle; break;
                    }
                    definition.ops.push_back(move);
                }
                const auto id = runtime.vm.AddPart(world, definition);
                part_ids.emplace_back(part.name, id);
            }
            for (const auto& part : object.contraption.parts) {
                if (part.type != ir_io::ContraptionPartType::Trigger) continue;
                EntityId target = 0U;
                for (const auto& [name, id] : part_ids) {
                    if (name == part.trigger_target) {
                        target = id;
                        break;
                    }
                }
                auto shape = part_shape(part);
                if (shape != nullptr) {
                    world.CreateTriggerSensor(shape, to_physics(object.position), to_physics(object.rotation),
                                              trigger_mask(part.triggered_by), target);
                    runtime.shapes.push_back(shape);
                }
            }
            break;
        }
        case ir_io::SceneObjectType::ExternalMesh:
            break;
        }
    }
}

void add_chaos_bodies(PhysicsWorld& world) {
    constexpr std::size_t kChaosBodies = 1500U;
    for (std::size_t index = 0U; index < kChaosBodies; ++index) {
        const float column = static_cast<float>(index % 30U);
        const float row = static_cast<float>((index / 30U) % 20U);
        const float layer = static_cast<float>(index / 600U);
        const Vec3 position{(column - 14.5F) * 0.55F, 2.0F + layer * 0.9F + row * 0.08F,
                            (row - 9.5F) * 0.55F};
        const auto color = static_cast<ColorId>(index % 7U);
        if (index % 5U == 0U) {
            world.CreateBox(position, {0.18F, 0.18F, 0.18F}, {}, color,
                             static_cast<std::uint8_t>(index % 3U));
        } else {
            world.CreateBall(position, 0.18F, color, static_cast<std::uint8_t>(index % 3U));
        }
    }
}

RunResult run_scene(const ir_io::SceneIR& scene, const BenchContext& context,
                    int ticks, int worker_threads, bool chaos) {
    RunResult result;
    PhysicsWorld world;
    PhysicsConfig config;
    config.fixed_dt = 1.0F / 120.0F;
    config.collision_steps = 2;
    config.world_seed = scene.metadata.world_seed;
    config.world_kill_y = scene.metadata.world_kill_y;
    config.worker_threads = worker_threads;
    config.max_bodies = chaos ? 32768U : 8192U;
    config.max_body_pairs = chaos ? 131072U : 65536U;
    config.max_contact_constraints = chaos ? 131072U : 65536U;
    config.temp_allocator_bytes = chaos ? 256U * 1024U * 1024U : 128U * 1024U * 1024U;
    if (!world.Init(config)) {
        result.error = "PhysicsWorld::Init failed";
        return result;
    }
    result.initialized = true;

    RuntimeObjects runtime;
    world.SetTriggerCallback([&runtime](EntityId target, EntityId, EntityId) {
        if (target != 0U) runtime.vm.TriggerById(target);
    });
    add_scene_objects(scene, world, runtime);
    if (chaos) add_chaos_bodies(world);

    const float dt = config.fixed_dt;
    for (int tick = 0; tick < ticks; ++tick) {
        for (auto& generator : runtime.generators) generator.Step(world, dt);
        for (auto& motor : runtime.motors) motor.Step(world, dt);
        for (auto& lifter : runtime.stair_lifters) lifter.Step(world, dt);
        for (auto& lifter : runtime.vertical_lifters) lifter.Step(world, dt);
        runtime.vm.Step(world, dt);
        world.Step();
    }

    result.body_count = world.GetSnapshot().bodies.size();
    result.finite = finite_snapshot(world.GetSnapshot());
    result.hash = world.ComputeCanonicalStateHash();

    runtime.vm.Clear();
    runtime.clear_shapes();
    world.Shutdown();
    if (!result.finite) result.error = "non-finite body state";
    if (result.hash == 0U) result.error = "zero canonical hash";
    (void)context;
    return result;
}

std::optional<ir_io::SceneIR> load_sample(const std::filesystem::path& path,
                                          bool legacy, std::string& error) {
    const std::string text = read_text(path, error);
    if (text.empty() && !error.empty()) return std::nullopt;
    if (legacy) return ir_io::parse_legacy_scene(text, &error);

    auto definition = ir_io::parse_contraption_dsl(text, &error);
    if (!definition) return std::nullopt;
    ir_io::SceneIR scene;
    scene.metadata.name = path.stem().string();
    scene.metadata.world_seed = 42U;

    ir_io::SceneObject generator;
    generator.uuid = "determinism-generator";
    generator.type = ir_io::SceneObjectType::BallGenerator;
    generator.position = {0.5F, 3.0F, -0.5F};
    generator.generator.kind = ir_io::GeneratorKind::Ball;
    generator.generator.count = 64;
    generator.generator.unlimited = false;
    generator.generator.seconds_per_item = 0.05F;
    generator.generator.size = 0.2F;
    generator.generator.color_mode = ir_io::ColorMode::Fixed;
    generator.generator.fixed_color = ir_io::ColorId::White;
    scene.objects.push_back(generator);

    ir_io::SceneObject contraption;
    contraption.uuid = "determinism-contraption";
    contraption.type = ir_io::SceneObjectType::Contraption;
    contraption.position = {0.0F, 0.0F, 0.0F};
    contraption.contraption = *definition;
    scene.objects.push_back(std::move(contraption));
    return scene;
}

ir_io::SceneIR make_chaos_scene() {
    ir_io::SceneIR scene;
    scene.metadata.name = "wave4-chaos";
    scene.metadata.world_seed = 0xC0FFEEU;
    ir_io::SceneObject track;
    track.uuid = "chaos-track";
    track.type = ir_io::SceneObjectType::Track;
    track.track.start_pos = {-12.0F, 0.0F, 0.0F};
    track.track.finish_pos = {12.0F, 0.0F, 0.0F};
    track.track.sections = 24;
    track.track.cross_section.grid_size = 10.0F;
    track.track.cross_section.segments.push_back({0.0F, 0.0F, 10.0F, 0.0F});
    track.track.has_left_wall = true;
    track.track.has_right_wall = true;
    scene.objects.push_back(std::move(track));

    ir_io::SceneObject treadmill;
    treadmill.uuid = "chaos-conveyor";
    treadmill.type = ir_io::SceneObjectType::Treadmill;
    treadmill.track = scene.objects.front().track;
    treadmill.track.conveyor_speed = 1.0F;
    treadmill.position = {0.0F, 2.0F, 0.0F};
    scene.objects.push_back(std::move(treadmill));

    ir_io::SceneObject stair;
    stair.uuid = "chaos-stairstep";
    stair.type = ir_io::SceneObjectType::StairstepLifter;
    stair.position = {-5.0F, 0.0F, 0.0F};
    stair.lifter.steps = 8;
    stair.lifter.step_height = 0.45F;
    scene.objects.push_back(std::move(stair));

    ir_io::SceneObject vertical;
    vertical.uuid = "chaos-vertical";
    vertical.type = ir_io::SceneObjectType::VerticalLifter;
    vertical.position = {5.0F, 0.0F, 0.0F};
    vertical.lifter.steps = 6;
    scene.objects.push_back(std::move(vertical));
    return scene;
}

void record_hash(SuiteResult& result, std::string_view prefix, std::string_view label,
                 const RunResult& run) {
    metric(result, std::string(prefix) + "." + std::string(label), std::to_string(run.hash));
    metric_number(result, std::string(prefix) + ".bodies_" + std::string(label), run.body_count);
    if (!run.finite || !run.initialized || run.hash == 0U) {
        result.passed = false;
        result.notes.push_back(std::string(prefix) + " " + std::string(label) +
                               " failed: " + (run.error.empty() ? "unknown" : run.error));
    }
}

bool equal_hashes(SuiteResult& result, std::string_view prefix,
                  const RunResult& first, const RunResult& second, std::string_view relation) {
    const bool equal = first.hash != 0U && first.hash == second.hash && first.finite && second.finite;
    metric(result, std::string(prefix) + ".match_" + std::string(relation), equal ? "true" : "false");
    if (!equal) {
        result.passed = false;
        result.notes.push_back(std::string(prefix) + " hash mismatch for " + std::string(relation));
    }
    return equal;
}

} // namespace

SuiteResult run_suite7(const BenchContext& context) {
    SuiteResult result;
    result.name = "Suite 7 - Determinism";
    result.summary = "canonical state hashes across runs, workers, IR reloads, and 1500-body chaos";

    struct SampleCase {
        const char* label;
        const char* file;
        bool legacy;
        int ticks;
    };
    const int standard_ticks = context.quick ? 36 : 120;
    const std::vector<SampleCase> samples = {
        {"GT-01", "GT-01_ball-sorter.txt", false, standard_ticks},
        {"GT-03", "GT-03_ferris-wheel.txt", false, standard_ticks},
        {"GT-04", "GT-04_bullet-puncher.txt", false, standard_ticks},
        {"GT-09", "GT-09_bucket-chain.txt", false, standard_ticks},
        {"GT-10", "GT-10_batch-releaser.txt", false, standard_ticks},
        {"GT-11_MRMscene", "MRMscene.txt", true, context.quick ? 48 : 240},
        {"GT-13_Y-full-scene", "Y-full-scene.txt", true, context.quick ? 48 : 240},
    };

    std::size_t cases = 0U;
    for (const auto& sample : samples) {
        std::string error;
        auto scene = load_sample(context.samples_dir / sample.file, sample.legacy, error);
        if (!scene) {
            result.passed = false;
            result.notes.push_back(std::string(sample.label) + " load failed: " +
                                   (error.empty() ? "parser rejected sample" : error));
            continue;
        }
        ++cases;
        const std::string prefix = sample.label;
        const auto run_a = run_scene(*scene, context, sample.ticks, 1, false);
        const auto run_b = run_scene(*scene, context, sample.ticks, 1, false);
        const auto run_t2 = run_scene(*scene, context, sample.ticks, 2, false);
        const auto run_t4 = run_scene(*scene, context, sample.ticks, 4, false);
        record_hash(result, prefix, "t1_runA", run_a);
        record_hash(result, prefix, "t1_runB", run_b);
        record_hash(result, prefix, "t2", run_t2);
        record_hash(result, prefix, "t4", run_t4);
        equal_hashes(result, prefix, run_a, run_b, "t1_runs");
        equal_hashes(result, prefix, run_a, run_t2, "t1_vs_t2");
        equal_hashes(result, prefix, run_a, run_t4, "t1_vs_t4");

        const std::string json = ir_io::serialize_scene_json(*scene);
        std::string reload_error;
        const auto json_scene = ir_io::deserialize_scene_json(json, &reload_error);
        if (!json_scene) {
            result.passed = false;
            result.notes.push_back(prefix + " JSON reload failed: " + reload_error);
        } else {
            const auto reload = run_scene(*json_scene, context, sample.ticks, 1, false);
            record_hash(result, prefix, "mrm_reload", reload);
            equal_hashes(result, prefix, run_a, reload, "mrm_reload");
        }

        const auto binary = ir_io::serialize_scene_binary(*scene);
        const auto binary_scene = ir_io::deserialize_scene_binary(binary.data(), binary.size(), &reload_error);
        if (!binary_scene) {
            result.passed = false;
            result.notes.push_back(prefix + " binary reload failed: " + reload_error);
        } else {
            const auto reload = run_scene(*binary_scene, context, sample.ticks, 1, false);
            record_hash(result, prefix, "mrmb_reload", reload);
            equal_hashes(result, prefix, run_a, reload, "mrmb_reload");
        }
    }

    const auto chaos = make_chaos_scene();
    const int chaos_ticks = context.quick ? 24 : 240;
    const auto chaos_a = run_scene(chaos, context, chaos_ticks, 1, true);
    const auto chaos_b = run_scene(chaos, context, chaos_ticks, 1, true);
    const auto chaos_t2 = run_scene(chaos, context, chaos_ticks, 2, true);
    const auto chaos_t4 = run_scene(chaos, context, chaos_ticks, 4, true);
    record_hash(result, "chaos", "t1_runA", chaos_a);
    record_hash(result, "chaos", "t1_runB", chaos_b);
    record_hash(result, "chaos", "t2", chaos_t2);
    record_hash(result, "chaos", "t4", chaos_t4);
    equal_hashes(result, "chaos", chaos_a, chaos_b, "t1_runs");
    equal_hashes(result, "chaos", chaos_a, chaos_t2, "t1_vs_t2");
    equal_hashes(result, "chaos", chaos_a, chaos_t4, "t1_vs_t4");

    std::string reload_error;
    const auto chaos_json = ir_io::deserialize_scene_json(ir_io::serialize_scene_json(chaos), &reload_error);
    if (chaos_json) {
        const auto reload = run_scene(*chaos_json, context, chaos_ticks, 1, true);
        record_hash(result, "chaos", "mrm_reload", reload);
        equal_hashes(result, "chaos", chaos_a, reload, "mrm_reload");
    } else {
        result.passed = false;
        result.notes.push_back("chaos JSON reload failed: " + reload_error);
    }
    const auto chaos_binary_bytes = ir_io::serialize_scene_binary(chaos);
    const auto chaos_binary = ir_io::deserialize_scene_binary(chaos_binary_bytes.data(),
                                                               chaos_binary_bytes.size(), &reload_error);
    if (chaos_binary) {
        const auto reload = run_scene(*chaos_binary, context, chaos_ticks, 1, true);
        record_hash(result, "chaos", "mrmb_reload", reload);
        equal_hashes(result, "chaos", chaos_a, reload, "mrmb_reload");
    } else {
        result.passed = false;
        result.notes.push_back("chaos binary reload failed: " + reload_error);
    }

    metric_number(result, "sample_cases_loaded", cases);
    metric_number(result, "sample_cases_requested", samples.size());
    metric_number(result, "chaos_body_target", 1500U);
    metric_number(result, "chaos_ticks", chaos_ticks);
    return result;
}

} // namespace mrm::bench
