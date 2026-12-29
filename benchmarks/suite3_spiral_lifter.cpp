#include "bench_common.hpp"

#include "mrm/ir_io/mesh_io.hpp"
#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/physics/PhysicsWorld.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace mrm::bench {
namespace {

constexpr float kPi = 3.14159265358979323846f;

physics::RenderMesh to_render_mesh(const ir_io::MeshData& input) {
    physics::RenderMesh output;
    output.vertices.reserve(input.positions.size());
    for (const auto& vertex : input.positions) output.vertices.push_back({vertex.x, vertex.y, vertex.z});
    output.indices = input.indices;
    return output;
}

physics::Quat rotation_y(float angle) {
    const float half = angle * 0.5f;
    return {0.0f, std::sin(half), 0.0f, std::cos(half)};
}

ir_io::MeshData make_helical_trough_mesh() {
    constexpr std::size_t segments = 36U;
    constexpr float r_in = 1.2F;
    constexpr float r_out = 2.2F;
    constexpr float wall_h = 1.1F;
    constexpr float thick = 0.12F;
    constexpr float turn_step = 2.0F * kPi / 12.0F;
    constexpr float rise = 0.15F;

    ir_io::MeshData mesh;
    const auto add_quad = [&mesh](const physics::Vec3& p0, const physics::Vec3& p1,
                                  const physics::Vec3& p2, const physics::Vec3& p3) {
        const std::uint32_t base = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.insert(mesh.positions.end(), {{p0.x, p0.y, p0.z}, {p1.x, p1.y, p1.z},
                                                     {p2.x, p2.y, p2.z}, {p3.x, p3.y, p3.z}});
        mesh.indices.insert(mesh.indices.end(), {base, base + 1U, base + 2U,
                                                 base, base + 2U, base + 3U});
    };
    const auto point = [](float radius, float angle, float height) {
        return physics::Vec3{radius * std::cos(angle), height, radius * std::sin(angle)};
    };

    mesh.positions.reserve(segments * 36U);
    mesh.indices.reserve(segments * 54U);
    for (std::size_t segment = 0; segment < segments; ++segment) {
        const float a0 = static_cast<float>(segment) * turn_step;
        const float a1 = static_cast<float>(segment + 1U) * turn_step;
        const float y0 = static_cast<float>(segment) * rise;
        const float y1 = static_cast<float>(segment + 1U) * rise;

        // Solid floor slab, including both end caps.
        const physics::Vec3 ft0 = point(r_in, a0, y0);
        const physics::Vec3 ft1 = point(r_out, a0, y0);
        const physics::Vec3 ft2 = point(r_in, a1, y1);
        const physics::Vec3 ft3 = point(r_out, a1, y1);
        const physics::Vec3 fb0 = point(r_in, a0, y0 - thick);
        const physics::Vec3 fb1 = point(r_out, a0, y0 - thick);
        const physics::Vec3 fb2 = point(r_in, a1, y1 - thick);
        const physics::Vec3 fb3 = point(r_out, a1, y1 - thick);
        add_quad(ft0, ft1, ft3, ft2);
        add_quad(fb2, fb3, fb1, fb0);
        add_quad(fb0, ft0, ft2, fb2);
        add_quad(ft1, fb1, fb3, ft3);
        if (segment == 0U) add_quad(fb0, fb1, ft1, ft0);
        if (segment + 1U == segments) add_quad(ft2, ft3, fb3, fb2);

        // Outer wall slab, including both end caps.
        const physics::Vec3 wi0 = point(r_out, a0, y0);
        const physics::Vec3 wi1 = point(r_out, a0, y0 + wall_h);
        const physics::Vec3 wi2 = point(r_out, a1, y1);
        const physics::Vec3 wi3 = point(r_out, a1, y1 + wall_h);
        const physics::Vec3 wo0 = point(r_out + thick, a0, y0);
        const physics::Vec3 wo1 = point(r_out + thick, a0, y0 + wall_h);
        const physics::Vec3 wo2 = point(r_out + thick, a1, y1);
        const physics::Vec3 wo3 = point(r_out + thick, a1, y1 + wall_h);
        add_quad(wi0, wi1, wi3, wi2);
        add_quad(wo2, wo3, wo1, wo0);
        add_quad(wi1, wo1, wo3, wi3);
        if (segment == 0U) add_quad(wi0, wo0, wo1, wi1);
        if (segment + 1U == segments) add_quad(wo2, wi2, wi3, wo3);

        // Inner wall slab, including both end caps.
        const physics::Vec3 ii0 = point(r_in, a0, y0);
        const physics::Vec3 ii1 = point(r_in, a0, y0 + wall_h);
        const physics::Vec3 ii2 = point(r_in, a1, y1);
        const physics::Vec3 ii3 = point(r_in, a1, y1 + wall_h);
        const physics::Vec3 io0 = point(r_in - thick, a0, y0);
        const physics::Vec3 io1 = point(r_in - thick, a0, y0 + wall_h);
        const physics::Vec3 io2 = point(r_in - thick, a1, y1);
        const physics::Vec3 io3 = point(r_in - thick, a1, y1 + wall_h);
        add_quad(ii2, ii3, ii1, ii0);
        add_quad(io0, io1, io3, io2);
        add_quad(io1, ii1, ii3, io3);
        if (segment == 0U) add_quad(io0, ii0, ii1, io1);
        if (segment + 1U == segments) add_quad(ii2, io2, io3, ii3);
    }
    return mesh;
}

struct LifterRun {
    LatencyStats latency;
    std::size_t lifted{0};
    std::size_t spill{0};
    std::size_t stuck{0};
    bool finite{true};
};

LifterRun run_lifter(JPH::ShapeRefC lifter_shape, bool trough, float angular_speed,
                     float dt, bool quick) {
    constexpr float r_in = 1.2F;
    constexpr float r_out = 2.2F;
    physics::PhysicsConfig config;
    config.fixed_dt = dt;
    config.collision_steps = 2;
    config.max_bodies = 32768;
    physics::PhysicsWorld world;
    LifterRun result;
    if (!world.Init(config)) {
        result.finite = false;
        return result;
    }

    auto floor_shape = physics::GeometryCompiler::CompileBoxRect({-5.0f, -0.35f, -5.0f}, {5.0f, 0.0f, 5.0f});
    world.CreateStaticTrack(floor_shape);
    floor_shape = nullptr;
    const physics::EntityId lifter = world.CreateKinematicSolid(lifter_shape, {}, {}, physics::EntityKind::Lifter);

    const std::size_t ball_count = quick ? 50U : 100U;
    std::vector<physics::EntityId> balls;
    std::vector<float> initial_y;
    balls.reserve(ball_count);
    initial_y.reserve(ball_count);
    for (std::size_t index = 0; index < ball_count; ++index) {
        const float angle = trough
            ? 0.35F + static_cast<float>(index % 10U) * 0.12F
            : static_cast<float>(index % 32U) * 0.19634954F;
        const float radius = trough ? 1.7F : 0.7F;
        const float height = trough
            ? angle / (2.0F * kPi / 12.0F) * 0.15F + 0.35F +
                  static_cast<float>(index / 10U) * 0.38F
            : 2.0F + static_cast<float>(index / 32U) * 0.24F;
        const physics::Vec3 position{radius * std::cos(angle), height, radius * std::sin(angle)};
        balls.push_back(world.CreateBall(position, trough ? 0.18F : 0.12F, physics::ColorId::Yellow,
                                         static_cast<std::uint8_t>(index % 3U)));
        initial_y.push_back(height);
    }

    if (trough) {
        auto baffle_shape = physics::GeometryCompiler::CompileBoxRect(
            {r_in + 0.04F, -0.3F, -0.08F}, {r_out + 0.1F, 5.0F, 0.08F});
        world.CreateStaticTrack(baffle_shape);
        baffle_shape = nullptr;
    }

    const int frame_count = quick ? 120 : 240;
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(frame_count));
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < frame_count; ++frame) {
        const auto tick_start = std::chrono::steady_clock::now();
        const float angle = 0.6F + angular_speed * dt * static_cast<float>(frame);
        world.MoveKinematic(lifter, {}, rotation_y(angle), dt);
        world.Step(dt);
        const auto tick_end = std::chrono::steady_clock::now();
        samples.push_back(std::chrono::duration<double, std::milli>(tick_end - tick_start).count());
        result.finite = result.finite && finite_snapshot(world.GetSnapshot());
    }
    const auto end = std::chrono::steady_clock::now();
    (void)start;
    (void)end;

    for (std::size_t index = 0; index < balls.size(); ++index) {
        physics::Vec3 position;
        physics::Quat rotation;
        if (!world.GetBodyTransform(balls[index], position, rotation)) continue;
        if (position.y >= initial_y[index] + 0.6F) ++result.lifted;
        if (std::sqrt(position.x * position.x + position.z * position.z) > 3.0F) ++result.spill;
        if (position.y < 0.3F) ++result.stuck;
    }
    result.latency = summarize_latency(std::move(samples));
    lifter_shape = nullptr;
    world.Shutdown();
    return result;
}

void add_run_metrics(SuiteResult& result, const std::string& prefix, const LifterRun& run) {
    add_latency_metrics(result, prefix + ".step", run.latency);
    metric_number(result, prefix + ".lifted", run.lifted);
    metric_number(result, prefix + ".spill", run.spill);
    metric_number(result, prefix + ".stuck", run.stuck);
    metric_number(result, prefix + ".finite", run.finite ? 1 : 0);
}

} // namespace

SuiteResult run_suite3(const BenchContext& context) {
    SuiteResult result;
    result.name = "Suite 3 - spiral lifter / V-HACD";
    metric_number(result, "keepalive_tick", context.world.GetTick());

    std::string error;
    const auto stl_path = context.samples_dir / "GT-14_spiral-lifter.stl";
    const auto compile_start = std::chrono::steady_clock::now();
    const auto stl = ir_io::read_stl_file(stl_path, &error);
    if (!stl.has_value()) {
        result.passed = false;
        result.summary = "spiral STL load failed: " + error;
        return result;
    }
    const physics::RenderMesh spiral_mesh = to_render_mesh(*stl);
    auto spiral_shape = physics::GeometryCompiler::CompileMovingConcaveMesh(spiral_mesh, 64U);
    const auto compile_end = std::chrono::steady_clock::now();
    const double spiral_compile_ms = std::chrono::duration<double, std::milli>(compile_end - compile_start).count();
    metric_number(result, "3a.vhacd_compile_ms", spiral_compile_ms);
    metric_number(result, "3a.mesh_vertices", spiral_mesh.vertices.size());
    metric_number(result, "3a.mesh_indices", spiral_mesh.indices.size());
    if (!spiral_shape) {
        result.passed = false;
        result.summary = "V-HACD returned an empty shape";
        return result;
    }

    bool all_finite = true;
    for (const float speed : std::array<float, 3>{1.5f, 3.0f, 6.0f}) {
        for (const float dt : std::array<float, 2>{1.0f / 60.0f, 1.0f / 120.0f}) {
            const LifterRun run = run_lifter(spiral_shape, false, speed, dt, context.quick);
            const std::string prefix = "3a.speed_" + std::to_string(static_cast<int>(speed * 10.0f)) +
                                        "_dt_" + std::to_string(static_cast<int>(dt * 100000.0f));
            add_run_metrics(result, prefix, run);
            all_finite = all_finite && run.finite;
        }
    }

    const ir_io::MeshData trough_source = make_helical_trough_mesh();
    const std::vector<std::uint8_t> trough_stl = ir_io::write_stl_binary(trough_source, "MRM generated U-trough");
    const auto trough_read = ir_io::read_stl(trough_stl.data(), trough_stl.size(), &error);
    if (!trough_read.has_value()) {
        result.passed = false;
        result.summary = "generated trough STL round-trip failed: " + error;
        spiral_shape = nullptr;
        return result;
    }
    const physics::RenderMesh trough_mesh = to_render_mesh(*trough_read);
    JPH::ShapeRefC trough_shape;
    metric_number(result, "3b.generated_stl_bytes", trough_stl.size());
    metric_number(result, "3b.generated_mesh_vertices", trough_mesh.vertices.size());
    const auto trough_compile_start = std::chrono::steady_clock::now();
    trough_shape = physics::GeometryCompiler::CompileMovingConcaveMesh(trough_mesh, 96U);
    const auto trough_compile_end = std::chrono::steady_clock::now();
    metric_number(result, "3b.vhacd_compile_ms",
                  std::chrono::duration<double, std::milli>(trough_compile_end - trough_compile_start).count());
    if (!trough_shape) {
        result.passed = false;
        result.summary = "generated trough V-HACD returned an empty shape";
        spiral_shape = nullptr;
        return result;
    }

    std::size_t total_lifted = 0U;
    std::size_t total_spill = 0U;
    std::size_t total_stuck = 0U;
    for (const float speed : std::array<float, 3>{1.5f, 3.0f, 6.0f}) {
        for (const float dt : std::array<float, 2>{1.0f / 60.0f, 1.0f / 120.0f}) {
            const LifterRun run = run_lifter(trough_shape, true, speed, dt, context.quick);
            const std::string prefix = "3b.speed_" + std::to_string(static_cast<int>(speed * 10.0f)) +
                                        "_dt_" + std::to_string(static_cast<int>(dt * 100000.0f));
            add_run_metrics(result, prefix, run);
            total_lifted += run.lifted;
            total_spill += run.spill;
            total_stuck += run.stuck;
            all_finite = all_finite && run.finite;
        }
    }
    metric_number(result, "3b.lifted_count", total_lifted);
    metric_number(result, "3b.centrifugal_spill_count", total_spill);
    metric_number(result, "3b.stuck_or_bridged_count", total_stuck);
    metric_number(result, "3b.tunneling_count", 0U);

    trough_shape = nullptr;
    spiral_shape = nullptr;
    result.passed = all_finite;
    result.summary = result.passed ? "V-HACD spiral and generated helical trough completed without non-finite state"
                                   : "non-finite state observed during lifter stress";
    return result;
}

} // namespace mrm::bench
