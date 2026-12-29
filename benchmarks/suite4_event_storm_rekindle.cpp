#include "bench_common.hpp"

#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/physics/PhysicsWorld.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mrm::bench {
namespace {

struct BodyRecord {
    physics::EntityKind kind{physics::EntityKind::Unknown};
    physics::ColorId color{physics::ColorId::Any};
};

struct SensorRecord {
    std::uint32_t mask{0};
};

std::uint32_t color_bit(physics::ColorId color) {
    const auto index = static_cast<std::uint32_t>(color);
    return index < 7U ? (1U << (physics::TriggerMask::ColorShift + index)) : 0U;
}

bool mask_accepts(const SensorRecord& sensor, const BodyRecord& body) {
    bool kind_ok = false;
    if (body.kind == physics::EntityKind::Ball && (sensor.mask & physics::TriggerMask::Ball) != 0U) kind_ok = true;
    if (body.kind == physics::EntityKind::Box && (sensor.mask & physics::TriggerMask::Box) != 0U) kind_ok = true;
    if (body.kind == physics::EntityKind::Contraption && (sensor.mask & physics::TriggerMask::Contraption) != 0U) kind_ok = true;
    if (!kind_ok) return false;
    const std::uint32_t colors = (sensor.mask >> physics::TriggerMask::ColorShift) & 0x7FU;
    return colors == 0U || colors == 0x7FU || body.color == physics::ColorId::Any ||
           (sensor.mask & color_bit(body.color)) != 0U;
}

struct EventStormResult {
    LatencyStats latency;
    std::size_t events{0};
    std::size_t wrong_filter_hits{0};
    std::size_t wake_nudges{0};
    bool sorted{true};
    bool finite{true};
};

EventStormResult run_event_storm(bool quick) {
    EventStormResult result;
    physics::PhysicsConfig config;
    config.fixed_dt = 1.0f / 60.0f;
    config.collision_steps = 2;
    config.world_kill_y = -1000.0f;
    config.max_bodies = 32768;
    physics::PhysicsWorld world;
    if (!world.Init(config)) {
        result.finite = false;
        return result;
    }

    auto sensor_shape = physics::GeometryCompiler::CompilePlanarTrigger({-6.0f, -1.0f, -6.0f}, {6.0f, 18.0f, 6.0f});
    auto killer_shape = physics::GeometryCompiler::CompilePlanarTrigger({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f});
    std::unordered_map<physics::EntityId, SensorRecord> sensors;
    sensors.reserve(16U);
    for (std::uint32_t color = 0; color < 7U; ++color) {
        const auto c = static_cast<physics::ColorId>(color);
        const auto id = world.CreateTriggerSensor(sensor_shape, {}, {}, physics::TriggerMask::Ball | color_bit(c), 0);
        sensors.emplace(id, SensorRecord{physics::TriggerMask::Ball | color_bit(c)});
    }
    for (std::uint32_t color = 0; color < 6U; ++color) {
        const auto c = static_cast<physics::ColorId>(color);
        const auto id = world.CreateTriggerSensor(sensor_shape, {}, {}, physics::TriggerMask::Box | color_bit(c), 0);
        sensors.emplace(id, SensorRecord{physics::TriggerMask::Box | color_bit(c)});
    }
    const auto contraption_sensor = world.CreateTriggerSensor(
        sensor_shape, {}, {}, physics::TriggerMask::Contraption | physics::TriggerMask::AnyColor, 0);
    sensors.emplace(contraption_sensor,
                    SensorRecord{physics::TriggerMask::Contraption | physics::TriggerMask::AnyColor});
    world.CreateKillerSensor(killer_shape, {0.0f, -20.0f, 0.0f}, {});
    sensor_shape = nullptr;
    killer_shape = nullptr;

    std::unordered_map<physics::EntityId, BodyRecord> bodies;
    const std::size_t body_count = quick ? 240U : 2400U;
    bodies.reserve(body_count + 1U);
    for (std::size_t index = 0; index < body_count; ++index) {
        const auto color = static_cast<physics::ColorId>(index % 7U);
        const float x = static_cast<float>(index % 40U) * 0.23f - 4.5f;
        const float z = static_cast<float>((index / 40U) % 10U) * 0.23f - 1.0f;
        const float y = 3.0f + static_cast<float>(index / 400U) * 0.24f;
        const bool box = (index % 2U) != 0U;
        const auto id = box ? world.CreateBox({x, y, z}, {0.08f, 0.08f, 0.08f}, {}, color,
                                               static_cast<std::uint8_t>(index % 3U))
                            : world.CreateBall({x, y, z}, 0.09f, color,
                                                static_cast<std::uint8_t>(index % 3U));
        bodies.emplace(id, BodyRecord{box ? physics::EntityKind::Box : physics::EntityKind::Ball, color});
    }
    auto contraption_shape = physics::GeometryCompiler::CompileBoxRect({-0.15f, -0.15f, -0.15f},
                                                                         {0.15f, 0.15f, 0.15f});
    const auto contraption = world.CreateKinematicSolid(contraption_shape, {-5.0f, 1.0f, 0.0f}, {},
                                                        physics::EntityKind::Contraption);
    bodies.emplace(contraption, BodyRecord{physics::EntityKind::Contraption, physics::ColorId::Any});

    const int frame_count = quick ? 12 : 36;
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(frame_count));
    for (int frame = 0; frame < frame_count; ++frame) {
        if ((frame % 4) == 0) {
            world.ActivateBodiesInAABox({-5.0f, 0.0f, -2.0f}, {5.0f, 12.0f, 5.0f}, 0.2f);
            ++result.wake_nudges;
        }
        world.MoveKinematic(contraption, {-5.0f + static_cast<float>(frame) * 0.35f, 1.0f, 0.0f}, {}, 1.0f / 60.0f);
        const auto start = std::chrono::steady_clock::now();
        world.Step();
        const auto end = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double, std::milli>(end - start).count();
        samples.push_back(elapsed);
        result.finite = result.finite && finite_snapshot(world.GetSnapshot());

        const auto& events = world.GetLastDrainedEvents();
        result.events += events.size();
        result.sorted = result.sorted && std::is_sorted(events.begin(), events.end());
        for (std::size_t event_index = 1; event_index < events.size(); ++event_index) {
            result.sorted = result.sorted && !(events[event_index] == events[event_index - 1U]);
        }
        for (const auto& event : events) {
            if (event.event_type != physics::DeferredEventType::TriggerHit) continue;
            const auto sensor_it = sensors.find(event.sensor_entity_id);
            const auto body_it = bodies.find(event.other_entity_id);
            if (sensor_it != sensors.end() && body_it != bodies.end() &&
                !mask_accepts(sensor_it->second, body_it->second)) {
                ++result.wrong_filter_hits;
            }
        }
    }
    result.latency = summarize_latency(std::move(samples));
    contraption_shape = nullptr;
    world.Shutdown();
    return result;
}

struct RekindleResult {
    std::size_t instances{0};
    bool finite{true};
    LatencyStats latency;
};

RekindleResult run_rekindle(bool quick) {
    RekindleResult result;
    physics::PhysicsConfig config;
    config.fixed_dt = 1.0f / 60.0f;
    config.collision_steps = 2;
    config.max_bodies = 32768;
    physics::PhysicsWorld world;
    physics::ContraptionVM vm;
    if (!world.Init(config)) {
        result.finite = false;
        vm.Clear();
        return result;
    }
    auto shape = physics::GeometryCompiler::CompileBoxRect({-0.12f, -0.12f, -0.12f}, {0.12f, 0.12f, 0.12f});
    physics::ContraptionPartDef definition;
    definition.name = "rekindle_storm";
    definition.shape = shape;
    definition.initial_pos = {0.0f, 3.0f, 0.0f};
    definition.ops.push_back(physics::MoveOp{physics::MoveOpType::Rekindle, {}, {}, 0.0f, 0.0f, 5000U});
    vm.AddPart(world, definition);
    auto floor_shape = physics::GeometryCompiler::CompileBoxRect({-8.0f, -0.3f, -8.0f}, {8.0f, 0.0f, 8.0f});
    world.CreateStaticTrack(floor_shape);
    floor_shape = nullptr;
    const std::size_t ball_count = quick ? 50U : 200U;
    for (std::size_t index = 0; index < ball_count; ++index) {
        const float x = static_cast<float>(index % 20U) * 0.25f - 2.5f;
        const float z = static_cast<float>(index / 20U) * 0.25f - 1.0f;
        world.CreateBall({x, 5.0f + static_cast<float>(index / 100U) * 0.2f, z}, 0.09f,
                         static_cast<physics::ColorId>(index % 7U));
    }

    const int frame_count = quick ? 18 : 36;
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(frame_count));
    for (int frame = 0; frame < frame_count; ++frame) {
        const auto start = std::chrono::steady_clock::now();
        vm.Step(world, 1.0f / 60.0f);
        world.Step();
        const auto end = std::chrono::steady_clock::now();
        samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
        result.finite = result.finite && finite_snapshot(world.GetSnapshot());
    }
    result.instances = vm.GetInstanceCount();
    result.latency = summarize_latency(std::move(samples));
    vm.Clear();
    shape = nullptr;
    world.Shutdown();
    return result;
}

} // namespace

SuiteResult run_suite4(const BenchContext& context) {
    SuiteResult result;
    result.name = "Suite 4 - event storm / rekindle cap";
    metric_number(result, "keepalive_tick", context.world.GetTick());

    const EventStormResult storm = run_event_storm(context.quick);
    add_latency_metrics(result, "4a.step", storm.latency);
    metric_number(result, "4a.events", storm.events);
    metric_number(result, "4a.events_per_sec", storm.latency.mean_ms > 0.0
                                                   ? static_cast<double>(storm.events) * 1000.0 /
                                                         (storm.latency.mean_ms * static_cast<double>(context.quick ? 12 : 36))
                                                   : 0.0);
    metric_number(result, "4a.wrong_filter_hits", storm.wrong_filter_hits);
    metric_number(result, "4a.wake_nudges", storm.wake_nudges);
    metric_number(result, "4a.sorted_unique", storm.sorted ? 1 : 0);
    metric_number(result, "4a.finite", storm.finite ? 1 : 0);

    const RekindleResult rekindle = run_rekindle(context.quick);
    add_latency_metrics(result, "4b.step", rekindle.latency);
    metric_number(result, "4b.instance_count", rekindle.instances);
    metric_number(result, "4b.requested_rekindle_count", 5000U);
    metric_number(result, "4b.max_rekindle_count", physics::ContraptionVM::kMaxRekindleCount);
    metric_number(result, "4b.finite", rekindle.finite ? 1 : 0);

    result.passed = storm.finite && storm.sorted && storm.wrong_filter_hits == 0U && rekindle.finite &&
                    rekindle.instances == static_cast<std::size_t>(physics::ContraptionVM::kMaxRekindleCount + 1U);
    result.summary = result.passed ? "event filters are ordered and rekindle count clamps at 1000"
                                   : "event storm or rekindle invariant failed";
    return result;
}

} // namespace mrm::bench
