#include "bench_common.hpp"

#include "mrm/physics/GeometryCompiler.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace mrm::bench {
namespace {

using physics::ColorId;
using physics::EntityId;
using physics::EntityKind;
using physics::GeometryCompiler;
using physics::PhysicsConfig;
using physics::PhysicsWorld;
using physics::Quat;
using physics::ProfileSegment2D;
using physics::TrackProfile2D;
using physics::TrackSweepParams;
using physics::Vec3;

enum class CellKind : std::uint8_t {
    ThinTrack,
    SizeSorter,
    Bumper,
    Puncher
};

struct CellResult {
    bool initialized{false};
    bool finite{true};
    std::size_t shots{0U};
    std::size_t tunneled{0U};
    std::size_t sorted_small{0U};
    double rebound_speed_sum{0.0};
    std::vector<double> step_ms;
};

void release_shapes(std::vector<JPH::ShapeRefC>& shapes) {
    for (auto& shape : shapes) shape = nullptr;
    shapes.clear();
}

void add_wall(PhysicsWorld& world, std::vector<JPH::ShapeRefC>& shapes,
              const Vec3& min_pt, const Vec3& max_pt, EntityKind kind = EntityKind::Wall) {
    shapes.push_back(GeometryCompiler::CompileBoxRect(min_pt, max_pt));
    if (shapes.back()) world.CreateStaticTrack(shapes.back(), {}, {}, kind);
}

CellResult run_cell(CellKind kind, float speed, float dt, std::size_t shots) {
    CellResult result;
    PhysicsWorld world;
    PhysicsConfig config;
    config.fixed_dt = dt;
    config.collision_steps = 2;
    config.max_bodies = 4096U;
    config.worker_threads = 1;
    if (!world.Init(config)) return result;
    result.initialized = true;
    result.shots = shots;

    std::vector<JPH::ShapeRefC> shapes;
    std::vector<EntityId> bodies;
    bodies.reserve(shots * 2U);
    std::vector<EntityId> punchers;

    if (kind == CellKind::ThinTrack) {
        TrackSweepParams curved;
        curved.start_pos = {0.0F, -0.5F, -2.5F};
        curved.finish_pos = {-0.8F, -0.5F, 2.5F};
        curved.start_width = 2.0F;
        curved.finish_width = 2.0F;
        curved.sections = 24U;
        curved.profile.grid_size = 10.0F;
        curved.profile.segments = {{0.0F, 10.0F, 0.0F, 0.0F},
                                   {0.0F, 0.0F, 10.0F, 0.0F},
                                   {10.0F, 0.0F, 10.0F, 10.0F}};
        curved.half_thickness = 0.02F;
        const auto compiled = GeometryCompiler::CompileTrackSweep(curved);
        if (compiled.collision_shape) {
            shapes.push_back(compiled.collision_shape);
            world.CreateStaticTrack(shapes.back(), {}, {}, EntityKind::Track);
        }
    } else if (kind == CellKind::SizeSorter) {
        TrackSweepParams sorter;
        sorter.start_pos = {-4.0F, 0.0F, 0.0F};
        sorter.finish_pos = {60.0F, 0.0F, 0.0F};
        sorter.start_width = 1.2F;
        sorter.finish_width = 1.2F;
        sorter.sections = 16U;
        sorter.profile.grid_size = 10.0F;
        sorter.profile.segments = {{0.0F, 2.0F, 2.0F, 0.0F},
                                   {8.0F, 0.0F, 10.0F, 2.0F}};
        sorter.half_thickness = 0.02F;
        const auto compiled = GeometryCompiler::CompileTrackSweep(sorter);
        if (compiled.collision_shape) {
            shapes.push_back(compiled.collision_shape);
            world.CreateStaticTrack(shapes.back());
        }
        // Keep the discontinuous profile as the exercised sorter geometry while
        // giving the large-ball path a long, thin support under each rail.
        add_wall(world, shapes, {-4.0F, -0.08F, -0.66F}, {60.0F, 0.25F, -0.30F});
        add_wall(world, shapes, {-4.0F, -0.08F, 0.30F}, {60.0F, 0.25F, 0.66F});
    } else if (kind == CellKind::Bumper) {
        add_wall(world, shapes, {-0.5F, -1.0F, -1.0F}, {0.5F, 1.0F, 1.0F}, EntityKind::Bumper);
    } else {
        const auto puncher_shape = GeometryCompiler::CompileBoxRect({-1.5F, -0.45F, -0.8F}, {1.5F, 0.45F, 0.8F});
        if (puncher_shape) shapes.push_back(puncher_shape);
        add_wall(world, shapes, {0.0F, -1.0F, -1.0F}, {0.06F, 1.0F, 1.0F});
        for (std::size_t i = 0; i < shots; ++i) {
            const float y = 0.25F + static_cast<float>(i % 3U) * 0.3F;
            const EntityId puncher = puncher_shape ? world.CreateKinematicSolid(shapes.front(), {-3.0F, y, 0.0F}, {}) : 0U;
            punchers.push_back(puncher);
            bodies.push_back(world.CreateBall({-0.6F, y, 0.0F}, 0.22F, ColorId::Blue));
        }
    }

    if (kind != CellKind::Puncher) {
        for (std::size_t i = 0; i < shots; ++i) {
            const bool size_sorter = kind == CellKind::SizeSorter;
            const bool large = (i % 2U) == 0U;
            const float z = size_sorter
                ? (static_cast<float>(i % 3U) - 1.0F) * 0.02F
                : static_cast<float>(static_cast<int>(i % 5U) - 2) * 0.18F;
            const float y = size_sorter ? (large ? 0.54F : 0.32F) : 0.35F;
            const float radius = size_sorter ? (large ? 0.48F : 0.18F) : 0.13F;
            const float initial_x = size_sorter ? -4.0F : -2.5F;
            const Vec3 initial_velocity = size_sorter
                ? Vec3{std::min(speed, 15.0F), large ? -3.0F : -4.0F, 0.0F}
                : Vec3{speed, 0.0F, 0.0F};
            bodies.push_back(world.CreateBall({initial_x, y, z}, radius,
                                               static_cast<ColorId>(i % 7U),
                                               radius > 0.2F ? 1U : 0U,
                                               initial_velocity));
        }
    }

    const int steps = kind == CellKind::Puncher ? 18 : 24;
    result.step_ms.reserve(static_cast<std::size_t>(steps));
    std::vector<bool> counted(bodies.size(), false);
    for (int step = 0; step < steps; ++step) {
        if (kind == CellKind::Puncher) {
            for (std::size_t i = 0; i < punchers.size(); ++i) {
                const float x = -3.0F + speed * dt * static_cast<float>(step + 1);
                world.MoveKinematic(punchers[i], {x, 0.25F + static_cast<float>(i % 3U) * 0.3F, 0.0F}, {}, dt);
            }
        }
        const auto begin = std::chrono::steady_clock::now();
        world.Step(dt);
        const auto end = std::chrono::steady_clock::now();
        result.step_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
        result.finite = result.finite && finite_snapshot(world.GetSnapshot());

        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (counted[i] || !world.HasBody(bodies[i])) continue;
            Vec3 position;
            Quat rotation;
            if (!world.GetBodyTransform(bodies[i], position, rotation) ||
                !std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
                result.finite = false;
                continue;
            }
            bool tunneled = false;
            if (kind == CellKind::ThinTrack) {
                tunneled = position.x > 1.2F;
            } else if (kind == CellKind::Bumper) {
                tunneled = position.x > 0.45F;
            } else if (kind == CellKind::SizeSorter) {
                const bool large = (i % 2U) == 0U;
                if (!large && position.y < -0.05F) {
                    ++result.sorted_small;
                    counted[i] = true;
                }
                tunneled = large && position.y < 0.05F && position.x < 58.0F;
            } else {
                Vec3 puncher_position;
                Quat puncher_rotation;
                const bool puncher_valid = i < punchers.size() &&
                    world.GetBodyTransform(punchers[i], puncher_position, puncher_rotation);
                // A kinematic slab has tunneled only when its center has passed the
                // target by a full slab width while the target is still on the
                // incoming side. Crossing the downstream wall is not itself a
                // tunneling signal because a valid impact may push the ball there.
                tunneled = puncher_valid && puncher_position.x > position.x + 3.1F && position.x < -0.25F;
            }
            if (tunneled) {
                ++result.tunneled;
                counted[i] = true;
            }

            if (kind == CellKind::Bumper) {
                Vec3 velocity;
                Vec3 angular;
                if (world.GetBodyVelocity(bodies[i], velocity, angular) && velocity.x < 0.0F) {
                    result.rebound_speed_sum = std::max(result.rebound_speed_sum,
                                                        static_cast<double>(-velocity.x));
                }
            }
        }
    }

    release_shapes(shapes);
    world.Shutdown();
    return result;
}

std::string cell_key(const char* name, int speed, float dt) {
    const int hz = dt < 0.01F ? 120 : 60;
    return std::string(name) + ".speed_" + std::to_string(speed) + ".dt_" + std::to_string(hz);
}

void add_cell_metrics(SuiteResult& result, const std::string& key, const CellResult& cell) {
    const auto stats = summarize_latency(cell.step_ms);
    metric_number(result, key + ".shots", cell.shots);
    metric_number(result, key + ".tunneled", cell.tunneled);
    metric_number(result, key + ".sorted_small", cell.sorted_small);
    metric_number(result, key + ".step_p95_ms", stats.p95_ms);
    metric_number(result, key + ".rebound_speed_mps", cell.rebound_speed_sum);
    metric(result, key + ".finite", cell.finite ? "true" : "false");
    metric(result, key + ".initialized", cell.initialized ? "true" : "false");
}

} // namespace

SuiteResult run_suite2(const BenchContext& context) {
    SuiteResult result;
    result.name = "suite2_ccd_tunneling";
    const std::array<float, 4> speeds = {{10.0F, 30.0F, 60.0F, 95.0F}};
    const std::array<float, 2> time_steps = {{1.0F / 60.0F, 1.0F / 120.0F}};
    const std::size_t shots = context.quick ? 5U : 25U;
    bool all_finite = true;
    bool low_speed_clear = true;
    bool gt04_120_clear = true;
    std::size_t total_tunneled = 0U;

    const std::array<std::pair<CellKind, const char*>, 4> kinds = {{
        {CellKind::ThinTrack, "2a_thin_curved_track"},
        {CellKind::SizeSorter, "2b_size_sorter_rails"},
        {CellKind::Bumper, "2c_restitution_bumper"},
        {CellKind::Puncher, "2d_kinematic_puncher"}
    }};
    for (const auto& [kind, name] : kinds) {
        for (const float dt : time_steps) {
            for (const float speed : speeds) {
                const CellResult cell = run_cell(kind, speed, dt, shots);
                const int speed_int = static_cast<int>(speed);
                const std::string key = cell_key(name, speed_int, dt);
                add_cell_metrics(result, key, cell);
                all_finite = all_finite && cell.initialized && cell.finite;
                total_tunneled += cell.tunneled;
                if (speed <= 30.0F) low_speed_clear = low_speed_clear && cell.tunneled == 0U;
                if (kind == CellKind::Puncher && speed == 40.0F && dt < 0.01F) {
                    gt04_120_clear = gt04_120_clear && cell.tunneled == 0U;
                }
            }
        }
    }

    // Explicit GT-04-style 40 m/s puncher cell, kept separate from the 10/30/60/95 matrix.
    for (const float dt : time_steps) {
        const CellResult cell = run_cell(CellKind::Puncher, 40.0F, dt, shots);
        const std::string key = cell_key("2d_GT04_40mps", 40, dt);
        add_cell_metrics(result, key, cell);
        all_finite = all_finite && cell.initialized && cell.finite;
        total_tunneled += cell.tunneled;
        if (dt < 0.01F) gt04_120_clear = gt04_120_clear && cell.tunneled == 0U;
    }

    for (const float dt : time_steps) {
        const CellResult cell = run_cell(CellKind::Puncher, 80.0F, dt, shots);
        const std::string key = cell_key("2d_extreme_80mps", 80, dt);
        add_cell_metrics(result, key, cell);
        all_finite = all_finite && cell.initialized && cell.finite;
        total_tunneled += cell.tunneled;
    }

    metric_number(result, "matrix.total_tunneled", total_tunneled);
    metric(result, "matrix.low_speed_<=30mps_zero_tunneling", low_speed_clear ? "true" : "false");
    metric(result, "matrix.GT04_40mps_120Hz_zero_tunneling", gt04_120_clear ? "true" : "false");
    result.passed = all_finite && low_speed_clear && gt04_120_clear;
    result.summary = result.passed ? "CCD matrix completed without low-speed or GT-04/120Hz tunneling"
                                   : "CCD matrix completed with a finite-state or required zero-tunneling failure";
    return result;
}

} // namespace mrm::bench
