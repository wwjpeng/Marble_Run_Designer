#include "bench_common.hpp"

#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/physics/GeneratorsAndLifters.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mrm::bench {
namespace {

using physics::ColorId;
using physics::EntityKind;
using physics::GeometryCompiler;
using physics::PhysicsConfig;
using physics::PhysicsWorld;
using physics::Quat;
using physics::TrackSweepParams;
using physics::Vec3;

struct ScenarioMetrics {
    bool initialized{false};
    bool finite{true};
    std::size_t active{0U};
    std::size_t expected{0U};
    std::vector<double> samples_ms;
    MemoryStats memory{};
};

void release_shapes(std::vector<JPH::ShapeRefC>& shapes) {
    for (auto& shape : shapes) shape = nullptr;
    shapes.clear();
}

void add_walled_basin(PhysicsWorld& world, std::vector<JPH::ShapeRefC>& shapes,
                      float half_width, float wall_height) {
    const std::vector<std::pair<Vec3, Vec3>> boxes = {
        {{-half_width, -0.5F, -half_width}, {half_width, 0.0F, half_width}},
        {{-half_width - 0.5F, 0.0F, -half_width}, {-half_width, wall_height, half_width}},
        {{half_width, 0.0F, -half_width}, {half_width + 0.5F, wall_height, half_width}},
        {{-half_width, 0.0F, -half_width - 0.5F}, {half_width, wall_height, -half_width}},
        {{-half_width, 0.0F, half_width}, {half_width, wall_height, half_width + 0.5F}}
    };
    for (const auto& [min_pt, max_pt] : boxes) {
        shapes.push_back(GeometryCompiler::CompileBoxRect(min_pt, max_pt));
        if (shapes.back()) world.CreateStaticTrack(shapes.back(), {}, {}, EntityKind::Wall);
    }
}

void add_cascade_tracks(PhysicsWorld& world, std::vector<JPH::ShapeRefC>& shapes) {
    const std::array<TrackSweepParams, 3> params = {{
        TrackSweepParams{{-9.0F, 8.0F, -5.0F}, {-2.0F, 5.5F, -1.0F}, 2.4F, 2.4F, true, true,
                         std::nullopt, std::nullopt, 18U, {}, 0.02F},
        TrackSweepParams{{-2.0F, 5.5F, -1.0F}, {4.0F, 3.5F, 2.0F}, 2.4F, 2.0F, true, true,
                         std::nullopt, std::nullopt, 18U, {}, 0.02F},
        TrackSweepParams{{4.0F, 3.5F, 2.0F}, {8.0F, 1.3F, 5.0F}, 2.0F, 2.0F, true, true,
                         std::nullopt, std::nullopt, 18U, {}, 0.02F}
    }};
    for (const auto& param : params) {
        auto compiled = GeometryCompiler::CompileTrackSweep(param);
        if (compiled.collision_shape) {
            shapes.push_back(compiled.collision_shape);
            world.CreateStaticTrack(shapes.back());
        }
    }

    const auto conveyor_shape = GeometryCompiler::CompileBoxRect({-7.0F, 0.2F, -1.2F}, {1.0F, 0.45F, 1.2F});
    if (conveyor_shape) {
        shapes.push_back(conveyor_shape);
        world.CreateConveyor(shapes.back(), 2.0F, {{1.0F, 0.0F, 0.0F}}, 1U, {}, {});
    }
    const auto second_conveyor = GeometryCompiler::CompileBoxRect({2.0F, 0.2F, 1.0F}, {7.0F, 0.45F, 3.0F});
    if (second_conveyor) {
        shapes.push_back(second_conveyor);
        world.CreateConveyor(shapes.back(), -1.5F, {{-1.0F, 0.0F, 0.0F}}, 1U, {}, {});
    }
}

ScenarioMetrics run_nominal(const CliOptions& options) {
    ScenarioMetrics result;
    PhysicsWorld world;
    PhysicsConfig config;
    config.fixed_dt = 1.0F / 60.0F;
    config.collision_steps = 2;
    config.max_bodies = 32768U;
    config.worker_threads = 1;
    if (!world.Init(config)) return result;
    result.initialized = true;

    std::vector<JPH::ShapeRefC> shapes;
    add_walled_basin(world, shapes, 15.0F, 7.0F);
    add_cascade_tracks(world, shapes);

    const std::size_t count = options.quick ? 360U : 1500U;
    const int ticks = options.quick ? 120 : 360;
    result.expected = count;
    for (std::size_t i = 0; i < count; ++i) {
        const float x = static_cast<float>(static_cast<int>(i % 30U) - 15) * 0.48F;
        const float z = static_cast<float>(static_cast<int>((i / 30U) % 24U) - 12) * 0.48F;
        const float y = 2.5F + static_cast<float>(i / 720U) * 0.55F;
        world.CreateBall({x, y, z}, 0.22F, static_cast<ColorId>(i % 7U), 0U,
                         {(i % 3U == 0U) ? 1.0F : 0.0F, 0.0F, (i % 5U == 0U) ? 0.4F : 0.0F});
    }

    result.samples_ms.reserve(static_cast<std::size_t>(ticks));
    for (int tick = 0; tick < ticks; ++tick) {
        const auto begin = std::chrono::steady_clock::now();
        world.Step();
        const auto end = std::chrono::steady_clock::now();
        result.samples_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
        result.finite = result.finite && finite_snapshot(world.GetSnapshot());
    }
    result.active = world.GetActiveDynamicCount();
    result.memory = read_memory_stats();
    release_shapes(shapes);
    world.Shutdown();
    return result;
}

ScenarioMetrics run_free_fall(const CliOptions& options) {
    ScenarioMetrics result;
    PhysicsWorld world;
    PhysicsConfig config;
    config.fixed_dt = 1.0F / 60.0F;
    config.collision_steps = 2;
    config.max_bodies = 32768U;
    config.worker_threads = 1;
    if (!world.Init(config)) return result;
    result.initialized = true;

    std::vector<JPH::ShapeRefC> shapes;
    add_walled_basin(world, shapes, 18.0F, 12.0F);
    const auto deflector = GeometryCompiler::CompileBoxRect({-2.0F, 0.0F, -12.0F}, {2.0F, 0.3F, 12.0F});
    if (deflector) {
        shapes.push_back(deflector);
        world.CreateStaticTrack(shapes.back(), {0.0F, 2.0F, 0.0F}, {0.0F, 0.0F, 0.12F, 0.99F}, EntityKind::Bumper);
    }

    const std::size_t balls = options.quick ? 500U : 4000U;
    const std::size_t boxes = options.quick ? 125U : 1000U;
    const int ticks = options.quick ? 100 : 300;
    result.expected = balls + boxes;
    for (std::size_t i = 0; i < balls; ++i) {
        const float x = static_cast<float>(static_cast<int>(i % 50U) - 25) * 0.62F;
        const float z = static_cast<float>(static_cast<int>((i / 50U) % 40U) - 20) * 0.62F;
        const float y = 12.0F + static_cast<float>(i / 2000U) * 0.7F;
        world.CreateBall({x, y, z}, 0.23F, static_cast<ColorId>(i % 7U), 0U, {0.0F, -2.0F, 0.0F});
    }
    for (std::size_t i = 0; i < boxes; ++i) {
        const float x = static_cast<float>(static_cast<int>(i % 25U) - 12) * 0.9F;
        const float z = static_cast<float>(static_cast<int>((i / 25U) % 10U) - 5) * 0.9F;
        const float y = 16.0F + static_cast<float>(i / 250U) * 0.8F;
        world.CreateBox({x, y, z}, {0.28F, 0.28F, 0.28F}, {}, static_cast<ColorId>((i + 2U) % 7U));
    }

    result.samples_ms.reserve(static_cast<std::size_t>(ticks));
    for (int tick = 0; tick < ticks; ++tick) {
        const auto begin = std::chrono::steady_clock::now();
        world.Step();
        const auto end = std::chrono::steady_clock::now();
        result.samples_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
        result.finite = result.finite && finite_snapshot(world.GetSnapshot());
    }
    result.active = world.GetActiveDynamicCount();
    result.memory = read_memory_stats();
    release_shapes(shapes);
    world.Shutdown();
    return result;
}

ScenarioMetrics run_dense_pile(const CliOptions& options) {
    ScenarioMetrics result;
    PhysicsWorld world;
    PhysicsConfig config;
    config.fixed_dt = 1.0F / 60.0F;
    config.collision_steps = 2;
    config.gravity_y = -4.0F;
    config.max_bodies = 32768U;
    config.worker_threads = 1;
    if (!world.Init(config)) return result;
    result.initialized = true;

    std::vector<JPH::ShapeRefC> shapes;
    add_walled_basin(world, shapes, 5.0F, 23.0F);
    const std::size_t balls = options.quick ? 500U : 4500U;
    const std::size_t boxes = options.quick ? 120U : 1000U;
    const int ticks = options.quick ? 120 : 360;
    result.expected = balls + boxes;

    constexpr std::size_t columns = 20U;
    constexpr std::size_t rows = 15U;
    for (std::size_t i = 0; i < balls; ++i) {
        const std::size_t layer = i / (columns * rows);
        const std::size_t column = i % columns;
        const std::size_t row = (i / columns) % rows;
        const float x = (static_cast<float>(column) - 9.5F) * 0.46F;
        const float z = (static_cast<float>(row) - 7.0F) * 0.46F;
        const float y = 0.38F + static_cast<float>(layer) * 0.48F;
        world.CreateBall({x, y, z}, 0.21F, static_cast<ColorId>(i % 7U));
    }
    for (std::size_t i = 0; i < boxes; ++i) {
        const std::size_t layer = i / 100U;
        const std::size_t column = i % 10U;
        const std::size_t row = (i / 10U) % 10U;
        const float x = (static_cast<float>(column) - 4.5F) * 0.82F;
        const float z = (static_cast<float>(row) - 4.5F) * 0.82F;
        const float y = 0.43F + static_cast<float>(layer) * 0.84F;
        world.CreateBox({x, y, z}, {0.26F, 0.26F, 0.26F}, {}, static_cast<ColorId>((i + 3U) % 7U));
    }

    result.samples_ms.reserve(static_cast<std::size_t>(ticks));
    for (int tick = 0; tick < ticks; ++tick) {
        const auto begin = std::chrono::steady_clock::now();
        world.Step();
        const auto end = std::chrono::steady_clock::now();
        result.samples_ms.push_back(std::chrono::duration<double, std::milli>(end - begin).count());
        result.finite = result.finite && finite_snapshot(world.GetSnapshot());
    }
    result.active = world.GetActiveDynamicCount();
    result.memory = read_memory_stats();
    release_shapes(shapes);
    world.Shutdown();
    return result;
}

void add_scenario_metrics(SuiteResult& result, const std::string& prefix,
                          const ScenarioMetrics& scenario) {
    const auto stats = summarize_latency(scenario.samples_ms);
    add_latency_metrics(result, prefix + ".step", stats);
    metric_number(result, prefix + ".active", scenario.active);
    metric_number(result, prefix + ".expected", scenario.expected);
    metric_number(result, prefix + ".rss_mb", scenario.memory.rss_mb);
    metric_number(result, prefix + ".peak_hwm_mb", scenario.memory.hwm_mb);
    metric(result, prefix + ".finite", scenario.finite ? "true" : "false");
    metric(result, prefix + ".initialized", scenario.initialized ? "true" : "false");
}

} // namespace

SuiteResult run_suite1(const BenchContext& context) {
    SuiteResult result;
    result.name = "suite1_throughput_pile";
    const CliOptions options{context.quick, {},};

    const ScenarioMetrics nominal = run_nominal(options);
    const ScenarioMetrics free_fall = run_free_fall(options);
    const ScenarioMetrics dense = run_dense_pile(options);
    add_scenario_metrics(result, "1a_nominal_1500", nominal);
    add_scenario_metrics(result, "1b_free_fall_5000", free_fall);
    add_scenario_metrics(result, "1c_dense_pile_5500", dense);

    const auto nominal_stats = summarize_latency(nominal.samples_ms);
    const bool valid = nominal.initialized && free_fall.initialized && dense.initialized &&
                       nominal.finite && free_fall.finite && dense.finite &&
                       nominal.active == nominal.expected && free_fall.active == free_fall.expected &&
                       dense.active == dense.expected;
    const bool gate1 = nominal_stats.mean_ms <= 8.0 && nominal_stats.p99_ms <= 14.0;
    metric(result, "gate1_mean_p99_within_budget", gate1 ? "true" : "false");
    result.passed = valid;
    result.summary = valid ? "three physics throughput workloads completed with finite snapshots"
                           : "one or more throughput workloads failed initialization, retention, or finite-state checks";
    if (!gate1) result.notes.emplace_back("Gate #1 timing budget was exceeded on this host; metrics are retained for capacity planning.");
    return result;
}

} // namespace mrm::bench
