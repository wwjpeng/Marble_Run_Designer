#include "bench_common.hpp"

#include "mrm/ui_render/EditorCore.hpp"
#include "mrm/ui_render/Renderer.hpp"
#include "mrm/ui_render/UiApp.hpp"
#include "mrm/ui_render/VisualTheme.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mrm::bench {
namespace {

bool finite_render_scene(const ui_render::RenderSceneSnapshot& scene) noexcept {
    const auto finite_vec = [](const ui_render::Vec3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    };
    const auto finite_quat = [](const ui_render::Quat& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) &&
               std::isfinite(value.z) && std::isfinite(value.w);
    };
    const auto finite_color = [](const ui_render::ColorRgba& value) {
        return std::isfinite(value.r) && std::isfinite(value.g) &&
               std::isfinite(value.b) && std::isfinite(value.a);
    };
    for (const auto& ball : scene.balls) {
        if (!finite_vec(ball.position) || !finite_quat(ball.rotation) ||
            !std::isfinite(ball.radius) || !finite_color(ball.color)) return false;
    }
    for (const auto& box : scene.boxes) {
        if (!finite_vec(box.position) || !finite_quat(box.rotation) ||
            !finite_vec(box.half_extents) || !finite_color(box.color)) return false;
    }
    for (const auto& mesh : scene.static_meshes) {
        for (const float value : mesh.positions) if (!std::isfinite(value)) return false;
        for (const auto& index : mesh.indices) {
            if (static_cast<std::size_t>(index) * 3U >= mesh.positions.size()) return false;
        }
    }
    for (const auto& line : scene.debug_lines) {
        if (!finite_vec(line.from) || !finite_vec(line.to) || !finite_color(line.color) ||
            !std::isfinite(line.width)) return false;
    }
    return std::isfinite(scene.simulation_time) && std::isfinite(scene.fps);
}

ui_render::StaticMeshBatch make_track_mesh(std::uint64_t entity_id, float offset) {
    ui_render::StaticMeshBatch mesh;
    mesh.entity_id = entity_id;
    mesh.color = ui_render::theme::kStaticTrackColor;
    mesh.positions = {offset - 2.0F, 0.0F, -0.4F, offset + 2.0F, 0.0F, -0.4F,
                     offset + 2.0F, 0.0F, 0.4F, offset - 2.0F, 0.0F, 0.4F};
    mesh.indices = {0U, 1U, 2U, 0U, 2U, 3U};
    return mesh;
}

} // namespace

SuiteResult run_suite6(const BenchContext& context) {
    SuiteResult result;
    result.name = "suite6_ui_render_throughput";
    const std::size_t frame_count = context.quick ? 100U : 300U;
    constexpr std::size_t ball_count = 4000U;
    constexpr std::size_t box_count = 1000U;
    constexpr std::size_t instance_count = ball_count + box_count;
    const MemoryStats before = read_memory_stats();
    std::vector<double> frame_samples;
    frame_samples.reserve(frame_count);

    ui_render::EditorCore editor;
    for (std::size_t index = 0U; index < 56U; ++index) {
        const float x = static_cast<float>(index % 14U) * 2.0F;
        const float z = static_cast<float>(index / 14U) * 1.5F;
        const auto id = editor.addTrack({x, 0.0F, z}, {x + 1.0F, 0.25F, z}, 1.0F, 1.0F);
        editor.setScreenBounds(id, ui_render::Rect2{x, z, x + 1.0F, z + 1.0F});
        if (index == 0U) editor.selectSingle(id);
    }
    editor.editContraptionDsl("contraption\nname:main\nshape:0,0,0 to 1,1,0\n");
    editor.trackDraw().begin({0.0F, 0.0F, 0.0F});
    editor.trackDraw().mouseMove({1.0F, 0.1F, 0.0F});
    editor.processKey(ui_render::Key::Escape);

    ui_render::UiApp app(ui_render::UiAppConfig{true, true, 1.0F});
    ui_render::Renderer renderer;
    bool app_ready = false;
    bool renderer_ready = false;
    std::size_t layout_failures = 0U;
    std::size_t finite_failures = 0U;
    std::size_t submitted_instances = 0U;
    std::size_t total_imgui_vertices = 0U;
    std::size_t total_imgui_commands = 0U;
    std::size_t total_instanced_batches = 0U;
    std::size_t total_instanced_instances = 0U;
    std::size_t real_imgui_frames = 0U;
    ui_render::UiFrame last_frame{};
    std::size_t last_frame_number = 0U;

    try {
        app_ready = app.initialize();
        ui_render::RendererOptions options;
        options.headless = true;
        options.prefer_instancing = true;
        options.instancing_available = true;
        options.max_instances_per_batch = 5000U;
        options.backend = ui_render::RenderBackend::HeadlessNoop;
        renderer_ready = renderer.initialize(options);
        if (!app_ready || !renderer_ready) {
            result.passed = false;
            result.summary = "headless UI or renderer initialization failed";
        } else {
            ui_render::RenderSceneSnapshot scene;
            scene.balls.resize(ball_count);
            scene.boxes.resize(box_count);
            scene.static_meshes = {make_track_mesh(9001U, -6.0F), make_track_mesh(9002U, 0.0F),
                                   make_track_mesh(9003U, 6.0F)};
            scene.debug_lines.reserve(32U);
            for (int axis = -10; axis <= 10; ++axis) {
                const float coordinate = static_cast<float>(axis);
                scene.debug_lines.push_back(ui_render::DebugLine{{-10.0F, 0.0F, coordinate},
                                                                  {10.0F, 0.0F, coordinate},
                                                                  ui_render::theme::studio::ground, 1.0F});
            }
            for (std::size_t index = 0U; index < ball_count; ++index) {
                scene.balls[index].entity_id = static_cast<std::uint64_t>(index + 1U);
                scene.balls[index].radius = 0.18F + static_cast<float>(index % 5U) * 0.01F;
                scene.balls[index].rotation.w = 1.0F;
            }
            for (std::size_t index = 0U; index < box_count; ++index) {
                scene.boxes[index].entity_id = static_cast<std::uint64_t>(ball_count + index + 1U);
                scene.boxes[index].half_extents = {0.25F, 0.25F, 0.25F};
                scene.boxes[index].rotation.w = 1.0F;
            }

            const auto editor_update = [&editor, &scene](float delta_seconds) {
                scene.simulation_time += delta_seconds;
                scene.fps = delta_seconds > 0.0F ? 1.0F / delta_seconds : 0.0F;
                const auto ids = editor.entityIds();
                if (!ids.empty() && scene.frame_number % 32U == 0U) {
                    editor.selectSingle(ids[scene.frame_number % ids.size()]);
                }
                for (std::size_t index = 0U; index < scene.balls.size(); ++index) {
                    const float lane = static_cast<float>(index % 100U) * 0.045F;
                    scene.balls[index].position = {lane - 2.25F,
                                                   1.0F + static_cast<float>((index / 100U) % 20U) * 0.06F,
                                                   static_cast<float>((index / 100U) % 50U) * 0.11F - 2.75F};
                    scene.balls[index].color = ui_render::theme::kPalette[
                        (index + scene.frame_number) % ui_render::theme::kPalette.size()];
                }
                for (std::size_t index = 0U; index < scene.boxes.size(); ++index) {
                    scene.boxes[index].position = {static_cast<float>(index % 50U) * 0.08F - 2.0F,
                                                   2.0F + static_cast<float>((index / 50U) % 20U) * 0.08F,
                                                   static_cast<float>(index / 100U) * 0.12F - 3.0F};
                    scene.boxes[index].color = ui_render::theme::kPalette[
                        (index + scene.frame_number + 3U) % ui_render::theme::kPalette.size()];
                }
                scene.frame_number = scene.frame_number + 1U;
                scene.simulation_running = true;
                return scene;
            };
            const auto renderer_submit = [&renderer](const ui_render::RenderSceneSnapshot& snapshot) {
                ui_render::RenderSubmissionStats submission;
                if (!renderer.beginFrame(snapshot.simulation_time > 0.0F ? 1.0F / 60.0F : 1.0F / 60.0F)) {
                    submission.headless_noop = renderer.capabilities().headless;
                    return submission;
                }
                renderer.clearDebugPrimitives();
                renderer.submitScene(snapshot);
                renderer.submitDebugGrid(ui_render::GridOptions{1.0F, 1.0F, 2U, 10U});
                renderer.submitDebugGrid(ui_render::GridOptions{2.0F, 2.0F, 2U, 10U});
                renderer.submitDebugGrid(ui_render::GridOptions{10.0F, 10.0F, 2U, 10U});
                renderer.submitDebugAxes(10.0F);
                renderer.submitDebugTrigger(ui_render::DebugVolume{{0.0F, 1.0F, 0.0F},
                                                                    {2.0F, 1.0F, 2.0F},
                                                                    ui_render::theme::kTriggerColor});
                renderer.submitDebugKiller(ui_render::DebugVolume{{0.0F, -1.0F, 0.0F},
                                                                   {3.0F, 0.2F, 3.0F},
                                                                   ui_render::theme::kKillerColor});
                renderer.endFrame();
                const auto stats = renderer.stats();
                submission.balls = stats.balls_submitted;
                submission.boxes = stats.boxes_submitted;
                submission.static_meshes = stats.static_meshes_submitted;
                submission.debug_lines = stats.debug_primitives_submitted;
                submission.instance_count = stats.balls_submitted + stats.boxes_submitted;
                submission.headless_noop = stats.headless;
                return submission;
            };

            for (std::size_t frame = 0U; frame < frame_count; ++frame) {
                const auto started = std::chrono::steady_clock::now();
                const ui_render::UiFrameResult frame_result =
                    app.run_frame(frame, 1.0F / 60.0F, editor_update, renderer_submit);
                const auto finished = std::chrono::steady_clock::now();
                frame_samples.push_back(std::chrono::duration<double, std::milli>(finished - started).count());
                last_frame = frame_result.frame;
                last_frame_number = frame;
                submitted_instances += frame_result.submission.instance_count;
                total_imgui_vertices += frame_result.frame.imgui_vertices;
                total_imgui_commands += frame_result.frame.imgui_commands;
                if (frame_result.frame.real_imgui_frame) ++real_imgui_frames;
                if (!frame_result.frame.layout_built || frame_result.frame.button_count() != 56U ||
                    frame_result.frame.white_badge_count() != 56U) ++layout_failures;
                if (!finite_render_scene(scene)) ++finite_failures;
                const auto stats = renderer.stats();
                total_instanced_batches += stats.instance_batches;
                total_instanced_instances += stats.instanced_instances;
            }
            result.passed = layout_failures == 0U && finite_failures == 0U &&
                            submitted_instances == frame_count * instance_count &&
                            total_instanced_instances == frame_count * instance_count;
            result.summary = result.passed ? "5000-instance headless UI/render throughput completed"
                                           : "UI/render throughput invariant failed";
        }
    } catch (const std::exception& exception) {
        result.passed = false;
        result.summary = std::string("exception: ") + exception.what();
    } catch (...) {
        result.passed = false;
        result.summary = "unknown exception";
    }

    renderer.shutdown();
    app.shutdown();
    const LatencyStats latency = summarize_latency(std::move(frame_samples));
    const MemoryStats after = read_memory_stats();
    add_latency_metrics(result, "frame", latency);
    metric_number(result, "frames", frame_count);
    metric_number(result, "instances_per_frame", instance_count);
    metric_number(result, "balls_per_frame", ball_count);
    metric_number(result, "boxes_per_frame", box_count);
    metric_number(result, "submitted_instances", submitted_instances);
    metric_number(result, "average_imgui_vertices",
                  frame_count > 0U ? total_imgui_vertices / frame_count : 0U);
    metric_number(result, "average_imgui_commands",
                  frame_count > 0U ? total_imgui_commands / frame_count : 0U);
    metric_number(result, "average_instanced_batches",
                  frame_count > 0U ? total_instanced_batches / frame_count : 0U);
    metric_number(result, "average_instanced_instances",
                  frame_count > 0U ? total_instanced_instances / frame_count : 0U);
    metric_number(result, "real_imgui_frames", real_imgui_frames);
    metric_number(result, "last_frame_number", last_frame_number);
    metric_number(result, "last_panel_count", last_frame.panels.size());
    metric_number(result, "last_button_count", last_frame.button_count());
    metric_number(result, "last_white_badge_count", last_frame.white_badge_count());
    metric_number(result, "layout_failures", layout_failures);
    metric_number(result, "finite_snapshot_failures", finite_failures);
    metric_number(result, "peak_hwm_mb", after.hwm_mb);
    metric_number(result, "rss_delta_mb",
                  static_cast<long long>(after.rss_mb) - static_cast<long long>(before.rss_mb));
    result.notes.push_back(std::string("ui_backend=") + std::string(ui_render::ui_backend_name(app.backend())));
    result.notes.push_back(std::string("native_backend_compiled=") +
                           (ui_render::UiApp::native_backend_compiled() ? "true" : "false"));
    return result;
}

} // namespace mrm::bench
