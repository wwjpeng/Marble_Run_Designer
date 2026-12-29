#include "mrm/physics/PhysicsWorld.hpp"
#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/physics/ContraptionVM.hpp"
#include "mrm/physics/GeneratorsAndLifters.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numeric>
#include <vector>

using namespace mrm::physics;

namespace {

constexpr float kPi = 3.14159265358979323846f;

double Percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t idx = static_cast<size_t>(std::min<double>(v.size() - 1, std::floor(p * (v.size() - 1))));
    return v[idx];
}

void BuildWalledBasin(PhysicsWorld& world, float half_w, float wall_h) {
    world.CreateStaticTrack(GeometryCompiler::CompileBoxRect({-half_w, -0.5f, -half_w}, {half_w, 0.0f, half_w}));
    world.CreateStaticTrack(GeometryCompiler::CompileBoxRect({-half_w - 0.5f, 0.0f, -half_w}, {-half_w, wall_h, half_w}));
    world.CreateStaticTrack(GeometryCompiler::CompileBoxRect({half_w, 0.0f, -half_w}, {half_w + 0.5f, wall_h, half_w}));
    world.CreateStaticTrack(GeometryCompiler::CompileBoxRect({-half_w, 0.0f, -half_w - 0.5f}, {half_w, wall_h, -half_w}));
    world.CreateStaticTrack(GeometryCompiler::CompileBoxRect({-half_w, 0.0f, half_w}, {half_w, wall_h, half_w + 0.5f}));
}

bool Gate1_1500NominalBalls() {
    PhysicsWorld world;
    world.Init();
    BuildWalledBasin(world, 15.0f, 6.0f);

    TrackSweepParams tsp;
    tsp.start_pos = {-10.0f, 8.0f, -5.0f};
    tsp.finish_pos = {5.0f, 2.0f, 5.0f};
    tsp.start_width = 3.0f;
    tsp.finish_width = 3.0f;
    tsp.sections = 16;
    auto compiled = GeometryCompiler::CompileTrackSweep(tsp);
    world.CreateStaticTrack(compiled.collision_shape);
    compiled.collision_shape = nullptr;

    for (int i = 0; i < 1500; ++i) {
        float x = static_cast<float>((i % 25) - 12) * 0.8f;
        float z = static_cast<float>(((i / 25) % 25) - 12) * 0.8f;
        float y = 3.0f + static_cast<float>(i / 625) * 0.8f;
        world.CreateBall({x, y, z}, 0.25f, static_cast<ColorId>(i % 7));
    }

    std::vector<double> step_ms;
    step_ms.reserve(240);
    for (int f = 0; f < 240; ++f) {
        auto t0 = std::chrono::steady_clock::now();
        world.Step();
        auto t1 = std::chrono::steady_clock::now();
        step_ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }

    double mean = std::accumulate(step_ms.begin(), step_ms.end(), 0.0) / step_ms.size();
    double p99 = Percentile(step_ms, 0.99);
    std::cout << "[Gate 1] 1,500 balls (240 ticks): mean=" << mean << " ms, p99=" << p99 << " ms\n";
    world.Shutdown();
    return mean <= 8.0 && p99 <= 14.0;
}

bool Gate2_5000StressBalls() {
    PhysicsWorld world;
    world.Init();
    BuildWalledBasin(world, 18.0f, 12.0f);

    for (int i = 0; i < 5000; ++i) {
        float x = static_cast<float>((i % 40) - 20) * 0.7f;
        float z = static_cast<float>(((i / 40) % 40) - 20) * 0.7f;
        float y = 2.0f + static_cast<float>(i / 1600) * 0.7f;
        world.CreateBall({x, y, z}, 0.25f, static_cast<ColorId>(i % 7));
    }

    std::vector<double> step_ms;
    step_ms.reserve(240);
    for (int f = 0; f < 240; ++f) {
        auto t0 = std::chrono::steady_clock::now();
        world.Step();
        auto t1 = std::chrono::steady_clock::now();
        step_ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }

    double p50 = Percentile(step_ms, 0.50);
    double p95 = Percentile(step_ms, 0.95);
    double p99 = Percentile(step_ms, 0.99);
    bool no_nans = true;
    for (const auto& b : world.GetSnapshot().bodies) {
        if (!std::isfinite(b.pos.x) || !std::isfinite(b.pos.y) || !std::isfinite(b.pos.z)) {
            no_nans = false;
            break;
        }
    }
    bool ok = (world.GetActiveDynamicCount() == 5000) && no_nans;
    std::cout << "[Gate 2] 5,000 balls (240 ticks): p50=" << p50 << " ms, p95=" << p95
              << " ms, p99=" << p99 << " ms, active=" << world.GetActiveDynamicCount() << "\n";
    world.Shutdown();
    return ok;
}

bool Gate3_CCDThinTrackAndFastPuncher() {
    PhysicsWorld world;
    world.Init();

    TrackSweepParams tsp;
    tsp.start_pos = {-5.0f, 0.0f, 0.0f};
    tsp.finish_pos = {5.0f, 0.0f, 0.0f};
    tsp.start_width = 4.0f;
    tsp.finish_width = 4.0f;
    tsp.sections = 8;
    auto compiled = GeometryCompiler::CompileTrackSweep(tsp);
    world.CreateStaticTrack(compiled.collision_shape);
    compiled.collision_shape = nullptr;

    EntityId ball = world.CreateBall({0.0f, 5.0f, 0.0f}, 0.25f, ColorId::Red, 0, {0.0f, -30.0f, 0.0f});

    auto puncher_shape = GeometryCompiler::CompileBoxRect({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
    EntityId puncher = world.CreateKinematicSolid(puncher_shape, {-4.0f, 0.5f, 0.0f}, {});
    puncher_shape = nullptr;
    EntityId target_ball = world.CreateBall({-1.0f, 0.5f, 0.0f}, 0.25f, ColorId::Blue);

    bool tunneled = false;
    for (int f = 0; f < 60; ++f) {
        if (f < 20) {
            world.MoveKinematic(puncher, {-4.0f + static_cast<float>(f) * 0.25f, 0.5f, 0.0f}, {}, 1.0f / 60.0f);
        }
        world.Step();
        Vec3 p; Quat q;
        if (world.GetBodyTransform(ball, p, q) && std::abs(p.x) < 4.5f && p.y < -0.5f) tunneled = true;
        if (world.GetBodyTransform(target_ball, p, q) && std::abs(p.x) < 4.5f && p.y < -0.5f) tunneled = true;
    }
    std::cout << "[Gate 3] CCD 30 m/s + puncher: tunneled=" << (tunneled ? "YES" : "NO") << "\n";
    world.Shutdown();
    return !tunneled;
}

bool Gate4_ConvexDecomposedSpiralLifter() {
    PhysicsWorld world;
    world.Init();

    // Watertight closed-manifold helical U-trough (0.12m solid thickness + closed caps)
    RenderMesh mesh;
    const int segs = 24;
    const float r_in = 1.2f, r_out = 2.2f, wall_h = 1.0f, thick = 0.12f;
    auto add_quad = [&](const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3) {
        uint32_t idx = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back(p0); mesh.vertices.push_back(p1);
        mesh.vertices.push_back(p2); mesh.vertices.push_back(p3);
        mesh.indices.push_back(idx); mesh.indices.push_back(idx + 1); mesh.indices.push_back(idx + 2);
        mesh.indices.push_back(idx); mesh.indices.push_back(idx + 2); mesh.indices.push_back(idx + 3);
    };
    for (int i = 0; i < segs; ++i) {
        float a0 = static_cast<float>(i) * (2.0f * kPi / 12.0f);
        float a1 = static_cast<float>(i + 1) * (2.0f * kPi / 12.0f);
        float y0 = static_cast<float>(i) * 0.15f;
        float y1 = static_cast<float>(i + 1) * 0.15f;

        Vec3 ft0{r_in * std::cos(a0), y0, r_in * std::sin(a0)};
        Vec3 ft1{r_out * std::cos(a0), y0, r_out * std::sin(a0)};
        Vec3 ft2{r_in * std::cos(a1), y1, r_in * std::sin(a1)};
        Vec3 ft3{r_out * std::cos(a1), y1, r_out * std::sin(a1)};
        Vec3 fb0{ft0.x, y0 - thick, ft0.z}, fb1{ft1.x, y0 - thick, ft1.z};
        Vec3 fb2{ft2.x, y1 - thick, ft2.z}, fb3{ft3.x, y1 - thick, ft3.z};
        add_quad(ft0, ft1, ft3, ft2);
        add_quad(fb2, fb3, fb1, fb0);
        add_quad(fb0, ft0, ft2, fb2);
        add_quad(ft1, fb1, fb3, ft3);
        if (i == 0) add_quad(fb0, fb1, ft1, ft0);
        if (i == segs - 1) add_quad(ft2, ft3, fb3, fb2);

        Vec3 wi0{r_out * std::cos(a0), y0, r_out * std::sin(a0)};
        Vec3 wi1{r_out * std::cos(a0), y0 + wall_h, r_out * std::sin(a0)};
        Vec3 wi2{r_out * std::cos(a1), y1, r_out * std::sin(a1)};
        Vec3 wi3{r_out * std::cos(a1), y1 + wall_h, r_out * std::sin(a1)};
        Vec3 wo0{(r_out + thick) * std::cos(a0), y0, (r_out + thick) * std::sin(a0)};
        Vec3 wo1{(r_out + thick) * std::cos(a0), y0 + wall_h, (r_out + thick) * std::sin(a0)};
        Vec3 wo2{(r_out + thick) * std::cos(a1), y1, (r_out + thick) * std::sin(a1)};
        Vec3 wo3{(r_out + thick) * std::cos(a1), y1 + wall_h, (r_out + thick) * std::sin(a1)};
        add_quad(wi0, wi1, wi3, wi2);
        add_quad(wo2, wo3, wo1, wo0);
        add_quad(wi1, wo1, wo3, wi3);
        if (i == 0) add_quad(wi0, wo0, wo1, wi1);
        if (i == segs - 1) add_quad(wo2, wi2, wi3, wo3);

        Vec3 ii0{r_in * std::cos(a0), y0, r_in * std::sin(a0)};
        Vec3 ii1{r_in * std::cos(a0), y0 + wall_h, r_in * std::sin(a0)};
        Vec3 ii2{r_in * std::cos(a1), y1, r_in * std::sin(a1)};
        Vec3 ii3{r_in * std::cos(a1), y1 + wall_h, r_in * std::sin(a1)};
        Vec3 io0{(r_in - thick) * std::cos(a0), y0, (r_in - thick) * std::sin(a0)};
        Vec3 io1{(r_in - thick) * std::cos(a0), y0 + wall_h, (r_in - thick) * std::sin(a0)};
        Vec3 io2{(r_in - thick) * std::cos(a1), y1, (r_in - thick) * std::sin(a1)};
        Vec3 io3{(r_in - thick) * std::cos(a1), y1 + wall_h, (r_in - thick) * std::sin(a1)};
        add_quad(ii2, ii3, ii1, ii0);
        add_quad(io0, io1, io3, io2);
        add_quad(io1, ii1, ii3, io3);
        if (i == 0) add_quad(io0, ii0, ii1, io1);
        if (i == segs - 1) add_quad(ii2, io2, io3, ii3);
    }

    auto compound_shape = GeometryCompiler::CompileMovingConcaveMesh(mesh, 96);
    if (!compound_shape) {
        std::cout << "[Gate 4] V-HACD failed\n";
        world.Shutdown();
        return false;
    }

    EntityId lifter = world.CreateKinematicSolid(compound_shape, {0, 0, 0}, {0.0f, std::sin(0.3f), 0.0f, std::cos(0.3f)}, EntityKind::Lifter);
    compound_shape = nullptr;
    auto baffle_shape = GeometryCompiler::CompileBoxRect({r_in, -0.5f, -0.1f}, {r_out + 0.2f, 5.0f, 0.1f});
    world.CreateStaticTrack(baffle_shape);
    baffle_shape = nullptr;
    auto floor_shape = GeometryCompiler::CompileBoxRect({-3.0f, -0.3f, -3.0f}, {3.0f, -0.1f, 3.0f});
    world.CreateStaticTrack(floor_shape);
    floor_shape = nullptr;

    std::vector<EntityId> balls;
    for (int i = 0; i < 5; ++i) {
        float a = 0.35f + static_cast<float>(i) * 0.15f;
        balls.push_back(world.CreateBall({1.7f * std::cos(a), 0.70f, 1.7f * std::sin(a)}, 0.2f, ColorId::Yellow));
    }

    for (int f = 0; f < 240; ++f) {
        float ang = 0.6f + static_cast<float>(f) * 0.03f;
        Quat rot{0.0f, std::sin(ang * 0.5f), 0.0f, std::cos(ang * 0.5f)};
        world.MoveKinematic(lifter, {0.0f, 0.0f, 0.0f}, rot, 1.0f / 60.0f);
        world.Step();
    }

    int lifted = 0;
    for (EntityId bid : balls) {
        Vec3 p; Quat q;
        if (world.GetBodyTransform(bid, p, q) && p.y >= 1.4f) ++lifted;
    }
    std::cout << "[Gate 4] V-HACD spiral lifter (rotation-only): lifted=" << lifted << "/" << balls.size() << "\n";
    world.Shutdown();
    return lifted >= 4;
}

bool Gate5_ConveyorClimbAndCurved() {
    PhysicsWorld world;
    world.Init();

    float angle = 25.0f * kPi / 180.0f;
    float len = 10.0f;
    TrackSweepParams tsp;
    tsp.start_pos = {0.0f, 0.0f, 0.0f};
    tsp.finish_pos = {len * std::cos(angle), len * std::sin(angle), 0.0f};
    tsp.start_width = 2.0f;
    tsp.finish_width = 2.0f;
    tsp.start_horizontal = true;
    tsp.finish_horizontal = true;
    tsp.sections = 1;
    tsp.profile.grid_size = 10.0f;
    tsp.profile.segments = {{0.0f, 0.0f, 10.0f, 0.0f}};
    auto compiled = GeometryCompiler::CompileTrackSweep(tsp);
    world.CreateConveyor(compiled.collision_shape, 4.0f, compiled.section_tangents, tsp.sections);
    compiled.collision_shape = nullptr;

    Quat q{0, 0, std::sin(angle * 0.5f), std::cos(angle * 0.5f)};
    EntityId box = world.CreateBox({1.0f * std::cos(angle), 1.0f * std::sin(angle) + 0.3f, 0.0f}, {0.25f, 0.25f, 0.25f}, q, ColorId::Orange);

    TrackSweepParams curved;
    curved.start_pos = {0.0f, 0.0f, 10.0f};
    curved.finish_pos = {8.0f, 0.0f, 18.0f};
    curved.start_width = 2.5f;
    curved.finish_width = 2.5f;
    curved.start_tangent = Vec3{1.0f, 0.0f, 0.0f};
    curved.finish_tangent = Vec3{0.0f, 0.0f, 1.0f};
    curved.sections = 16;
    auto c_comp = GeometryCompiler::CompileTrackSweep(curved);
    world.CreateConveyor(c_comp.collision_shape, 5.0f, c_comp.section_tangents, curved.sections);
    c_comp.collision_shape = nullptr;
    EntityId c_ball = world.CreateBall({0.5f, 0.35f, 10.0f}, 0.25f, ColorId::Green);

    TrackSweepParams rev_p;
    rev_p.start_pos = {0.0f, 0.0f, -10.0f};
    rev_p.finish_pos = {8.0f, 0.0f, -10.0f};
    rev_p.start_width = 2.5f;
    rev_p.finish_width = 2.5f;
    rev_p.sections = 4;
    auto r_comp = GeometryCompiler::CompileTrackSweep(rev_p);
    world.CreateConveyor(r_comp.collision_shape, -4.0f, r_comp.section_tangents, rev_p.sections);
    r_comp.collision_shape = nullptr;
    EntityId r_ball = world.CreateBall({6.0f, 0.35f, -10.0f}, 0.25f, ColorId::Purple);

    Vec3 p_start, p_end, cp_start, cp_end, rp_start, rp_end;
    Quat r_tmp;
    world.GetBodyTransform(box, p_start, r_tmp);
    world.GetBodyTransform(c_ball, cp_start, r_tmp);
    world.GetBodyTransform(r_ball, rp_start, r_tmp);
    for (int f = 0; f < 240; ++f) {
        world.Step();
        if (f == 120) world.GetBodyTransform(box, p_end, r_tmp);
    }
    world.GetBodyTransform(c_ball, cp_end, r_tmp);
    world.GetBodyTransform(r_ball, rp_end, r_tmp);

    bool climbed = (p_end.x > p_start.x + 1.0f) && (p_end.y > p_start.y + 0.4f);
    bool curved_ok = (cp_end.x > cp_start.x + 1.5f) && (cp_end.z > cp_start.z + 0.5f) && (cp_end.y > -0.5f);
    bool rev_ok = (rp_end.x < rp_start.x - 1.0f);
    std::cout << "[Gate 5] Conveyor 25-deg climb=" << (climbed ? "YES" : "NO")
              << ", 90-deg curved=" << (curved_ok ? "YES" : "NO")
              << ", reversed=" << (rev_ok ? "YES" : "NO") << "\n";
    world.Shutdown();
    return climbed && curved_ok && rev_ok;
}

bool Gate6_KinematicSensorAndWake() {
    PhysicsWorld world;
    world.Init();

    EntityId red_ball_id = 0;
    EntityId blue_ball_id = 0;
    EntityId kin_part_id = 0;
    int red_hits = 0;
    int blue_hits = 0;
    int contraption_hits = 0;

    world.SetTriggerCallback([&](EntityId target_part_id, EntityId, EntityId other_id) {
        if (target_part_id == 1) {
            if (other_id == red_ball_id) ++red_hits;
            if (other_id == blue_ball_id) ++blue_hits;
        } else if (target_part_id == 2) {
            if (other_id == kin_part_id) ++contraption_hits;
        }
    });

    auto trig_shape = GeometryCompiler::CompilePlanarTrigger({-0.04f, -2.0f, -2.0f}, {0.04f, 2.0f, 2.0f});
    uint32_t red_mask = TriggerMask::Ball | (1u << (TriggerMask::ColorShift + static_cast<uint8_t>(ColorId::Red)));
    world.CreateTriggerSensor(trig_shape, {0, 0, 0}, {}, red_mask, 1);

    world.CreateTriggerSensor(trig_shape, {0, 0, 20.0f}, {}, TriggerMask::Contraption | TriggerMask::AnyColor, 2);
    auto kin_shape = GeometryCompiler::CompileBoxRect({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
    kin_part_id = world.CreateKinematicSolid(kin_shape, {-2.0f, 0.0f, 20.0f}, {}, EntityKind::Contraption);
    trig_shape = nullptr;
    kin_shape = nullptr;

    red_ball_id = world.CreateBall({-5.0f, 0.0f, 0.0f}, 0.25f, ColorId::Red, 0, {25.0f, 0.0f, 0.0f});
    blue_ball_id = world.CreateBall({-5.0f, 0.0f, 0.5f}, 0.25f, ColorId::Blue, 0, {25.0f, 0.0f, 0.0f});

    EntityId support = world.CreateBox({10.0f, 0.0f, 0.0f}, {1.0f, 0.2f, 1.0f}, {}, ColorId::White);
    EntityId top_ball = world.CreateBall({10.0f, 0.5f, 0.0f}, 0.25f, ColorId::White);
    for (int f = 0; f < 60; ++f) {
        if (f < 30) {
            world.MoveKinematic(kin_part_id, {-2.0f + static_cast<float>(f) * 0.15f, 0.0f, 20.0f}, {}, 1.0f / 60.0f);
        }
        world.Step();
    }
    world.DestroyBody(support);
    for (int f = 0; f < 30; ++f) world.Step();
    Vec3 p_top; Quat q_tmp;
    world.GetBodyTransform(top_ball, p_top, q_tmp);
    bool woke_and_fell = (p_top.y < 0.0f);

    std::cout << "[Gate 6] Sensor 25m/s red_hits=" << red_hits << " blue_hits=" << blue_hits
              << " contraption_hits=" << contraption_hits << " wake_fell=" << (woke_and_fell ? "YES" : "NO") << "\n";
    world.Shutdown();
    return red_hits >= 1 && blue_hits == 0 && contraption_hits >= 1 && woke_and_fell;
}

bool Gate7_DeterministicReplayHash() {
    auto run_sim = [](int threads) -> uint64_t {
        PhysicsConfig cfg;
        cfg.worker_threads = threads;
        PhysicsWorld world;
        world.Init(cfg);
        world.CreateStaticTrack(GeometryCompiler::CompileBoxRect({-10, -0.5f, -10}, {10, 0, 10}));

        GeneratorConfig gcfg;
        gcfg.position = {0.0f, 4.0f, 0.0f};
        gcfg.seconds_per_item = 0.2f;
        ItemGenerator gen(gcfg, false, cfg.world_seed);

        ContraptionVM vm;
        ContraptionPartDef pdef;
        pdef.name = "slider";
        pdef.shape = GeometryCompiler::CompileBoxRect({-0.5f, -0.1f, -0.5f}, {0.5f, 0.1f, 0.5f});
        pdef.initial_pos = {2.0f, 1.0f, 0.0f};
        pdef.ops = {
            MoveOp{MoveOpType::Slide, {1, 0, 0}, {}, 2.0f, 2.0f, 0},
            MoveOp{MoveOpType::Pause, {}, {}, 0.0f, 0.2f, 0}
        };
        vm.AddPart(world, pdef);

        for (int f = 0; f < 120; ++f) {
            gen.Step(world, cfg.fixed_dt);
            vm.Step(world, cfg.fixed_dt);
            world.Step();
        }
        uint64_t h = world.ComputeCanonicalStateHash();
        vm.Clear();
        pdef.shape = nullptr;
        world.Shutdown();
        return h;
    };

    uint64_t h1 = run_sim(1);
    uint64_t h2 = run_sim(1);
    uint64_t h4 = run_sim(4);
    std::cout << "[Gate 7] Determinism h1=" << h1 << " h2=" << h2 << " h4(4-thread)=" << h4 << "\n";
    return h1 == h2 && h1 == h4 && h1 != 0;
}

} // namespace

int main() {
    bool g1 = Gate1_1500NominalBalls();
    bool g2 = Gate2_5000StressBalls();
    bool g3 = Gate3_CCDThinTrackAndFastPuncher();
    bool g4 = Gate4_ConvexDecomposedSpiralLifter();
    bool g5 = Gate5_ConveyorClimbAndCurved();
    bool g6 = Gate6_KinematicSensorAndWake();
    bool g7 = Gate7_DeterministicReplayHash();

    std::cout << "\n=== Phase 0 Spike Summary ===\n"
              << "Gate 1 (1,500 balls): " << (g1 ? "PASS" : "FAIL") << "\n"
              << "Gate 2 (5,000 balls): " << (g2 ? "PASS" : "FAIL") << "\n"
              << "Gate 3 (CCD 30m/s):   " << (g3 ? "PASS" : "FAIL") << "\n"
              << "Gate 4 (Spiral lift): " << (g4 ? "PASS" : "FAIL") << "\n"
              << "Gate 5 (Conveyor):    " << (g5 ? "PASS" : "FAIL") << "\n"
              << "Gate 6 (Sensor/Wake): " << (g6 ? "PASS" : "FAIL") << "\n"
              << "Gate 7 (Determinism): " << (g7 ? "PASS" : "FAIL") << "\n";

    return (g1 && g2 && g3 && g4 && g5 && g6 && g7) ? 0 : 1;
}
