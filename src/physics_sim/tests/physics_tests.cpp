#include "mrm/physics/PhysicsWorld.hpp"
#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/physics/ContraptionVM.hpp"
#include "mrm/physics/GeneratorsAndLifters.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace mrm::physics;

int main() {
    // 1. GeometryCompiler tests
    {
        PhysicsWorld world;
        if (!world.Init()) return 1;
        {
            TrackSweepParams tsp;
            tsp.start_pos = {0.0f, 2.0f, 0.0f};
            tsp.finish_pos = {10.0f, 0.0f, 0.0f};
            tsp.sections = 16;
            auto compiled = GeometryCompiler::CompileTrackSweep(tsp);
            CHECK(!compiled.render_mesh.vertices.empty());
            CHECK(!compiled.render_mesh.indices.empty());
            CHECK(compiled.collision_shape != nullptr);

            auto box_shape = GeometryCompiler::CompileBoxRect({2, 0, 0}, {4, 2, 2});
            CHECK(box_shape != nullptr);
            auto com = box_shape->GetCenterOfMass();
            CHECK(com.GetX() >= 2.99f && com.GetX() <= 3.01f);

            auto poly_shape = GeometryCompiler::CompilePlanarPolygon({{0,0,0}, {1,0,0}, {1,0,1}, {0,0,1}});
            CHECK(poly_shape != nullptr);

            auto trig_shape = GeometryCompiler::CompilePlanarTrigger({0, 0, 0}, {2, 0, 2});
            CHECK(trig_shape != nullptr);
        }
        world.Shutdown();
    }

    // 2. ContraptionVM Rekindle & Zero-Drift Pause/OneTimeHold test
    {
        PhysicsWorld world;
        if (!world.Init()) return 1;
        ContraptionVM vm;

        auto box_shape = GeometryCompiler::CompileBoxRect({-0.5f, -0.1f, -0.5f}, {0.5f, 0.1f, 0.5f});
        ContraptionPartDef def;
        def.name = "rekindler";
        def.activation = ActivationMethod::AutoStart;
        def.lifecycle = LifecycleMode::OneTimeHold;
        def.shape = box_shape;
        def.ops = {
            MoveOp{MoveOpType::Rekindle, {}, {}, 0.0f, 0.0f, 3},
            MoveOp{MoveOpType::Slide, {0, 1, 0}, {}, 2.0f, 1.0f, 0},
            MoveOp{MoveOpType::Pause, {}, {}, 0.0f, 0.5f, 0}
        };
        EntityId root_id = vm.AddPart(world, def);
        for (int i = 0; i < 60; ++i) {
            vm.Step(world, 1.0f / 60.0f);
            world.Step();
        }
        // 1 original + 3 rekindled clones = 4
        CHECK(vm.GetInstanceCount() == 4);

        // Step another 60 frames in OneTimeHold Finished state -> verify 0 drift
        Vec3 p_before, p_after, lv, av;
        Quat r_tmp;
        world.GetBodyTransform(root_id, p_before, r_tmp);
        for (int i = 0; i < 60; ++i) {
            vm.Step(world, 1.0f / 60.0f);
            world.Step();
        }
        world.GetBodyTransform(root_id, p_after, r_tmp);
        world.GetBodyVelocity(root_id, lv, av);
        CHECK((p_after - p_before).Length() < 1e-4f);
        CHECK(lv.Length() < 1e-4f);

        vm.Clear();
        def.shape = nullptr;
        box_shape = nullptr;
        world.Shutdown();
    }

    // 3. TrackMotor & VerticalLifter wrap-around zero velocity spike test
    {
        PhysicsWorld world;
        if (!world.Init()) return 1;

        TrackMotor motor;
        TrackMotorConfig mcfg;
        mcfg.start_pos = {0, 0, 0};
        mcfg.finish_pos = {10, 0, 0};
        mcfg.cogs = 2;
        mcfg.frequency = 1.0f; // wraps every 1.0s
        motor.Init(world, mcfg);

        VerticalLifter vlifter;
        VerticalLifterConfig vcfg;
        vcfg.base_pos = {0, 0, 5};
        vcfg.steps = 2;
        vcfg.step_spacing = 2.0f;
        vcfg.frequency = 1.0f;
        vlifter.Init(world, vcfg);

        // Place a ball near the motor wrap-around; ensure it never gets catapulted
        EntityId ball = world.CreateBall({0.0f, 0.5f, 0.0f}, 0.25f, ColorId::Red);
        for (int i = 0; i < 120; ++i) {
            motor.Step(world, 1.0f / 60.0f);
            vlifter.Step(world, 1.0f / 60.0f);
            world.Step();
            Vec3 lv, av;
            world.GetBodyVelocity(ball, lv, av);
            CHECK(lv.Length() < 30.0f);
        }
        world.Shutdown();
    }

    // 4. Killer & world_kill_y test
    {
        PhysicsWorld world;
        if (!world.Init()) return 1;
        auto killer_shape = GeometryCompiler::CompilePlanarTrigger({-5, -1, -5}, {5, 1, 5});
        world.CreateKillerSensor(killer_shape, {0, 0, 0}, {});
        EntityId b1 = world.CreateBall({0, 0.5f, 0}, 0.25f, ColorId::Red);
        EntityId b2 = world.CreateBall({100, -105.0f, 0}, 0.25f, ColorId::Blue);
        for (int i = 0; i < 30; ++i) {
            world.Step();
        }
        CHECK(!world.HasBody(b1));
        CHECK(!world.HasBody(b2));
        killer_shape = nullptr;
        world.Shutdown();
    }

    // 5. VerticalLifter dump_direction test (+Z)
    {
        PhysicsWorld world;
        if (!world.Init()) return 1;
        VerticalLifter vlifter;
        VerticalLifterConfig vcfg;
        vcfg.base_pos = {0, 0, 0};
        vcfg.steps = 1;
        vcfg.step_spacing = 2.0f;
        vcfg.frequency = 1.0f;
        vcfg.dump_direction = {0.0f, 0.0f, 1.0f}; // +Z
        vlifter.Init(world, vcfg);

        EntityId ball = world.CreateBall({0.0f, 0.35f, 0.0f}, 0.25f, ColorId::Green);
        for (int i = 0; i < 90; ++i) {
            vlifter.Step(world, 1.0f / 60.0f);
            world.Step();
        }
        Vec3 p; Quat q;
        world.GetBodyTransform(ball, p, q);
        CHECK(p.z > 0.2f);
        world.Shutdown();
    }

    // 6. Sloped U-track rolling regression test + BodySnapshot radius/half_extents
    {
        PhysicsWorld world;
        if (!world.Init()) return 1;
        {
            TrackSweepParams tsp;
            tsp.start_pos = {0.0f, 6.0f, 0.0f};
            tsp.finish_pos = {12.0f, 2.0f, 0.0f};
            tsp.start_width = 1.2f;
            tsp.finish_width = 1.2f;
            tsp.sections = 16;
            tsp.profile.grid_size = 10.0f;
            tsp.profile.segments = {
                {0.0f, 4.0f, 2.0f, 0.0f},
                {2.0f, 0.0f, 8.0f, 0.0f},
                {8.0f, 0.0f, 10.0f, 4.0f}
            };
            auto compiled = GeometryCompiler::CompileTrackSweep(tsp);
            CHECK(compiled.collision_shape != nullptr);
            world.CreateStaticTrack(compiled.collision_shape);
            compiled.collision_shape = nullptr;

            EntityId ball = world.CreateBall({0.5f, 6.5f, 0.0f}, 0.35f, ColorId::Red);
            bool reached_end = false;
            for (int i = 0; i < 300; ++i) {
                world.Step();
                Vec3 p; Quat q;
                if (world.GetBodyTransform(ball, p, q) && p.x > 10.0f && p.y > 1.0f) {
                    reached_end = true;
                }
            }
            CHECK(reached_end);

            bool found_ball = false;
            for (const auto& b : world.GetSnapshot().bodies) {
                if (b.entity_id == ball) {
                    found_ball = true;
                    CHECK(std::abs(b.radius - 0.35f) < 1e-4f);
                }
            }
            CHECK(found_ball);
        }
        world.Shutdown();
    }

    std::cout << "[mrm_physics_tests] All unit tests passed.\n";
    return 0;
}
