#include "mrm/ui_render/UiApp.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string_view>
#include <string>
#include <vector>

#if defined(MRM_UI_RENDER_NATIVE_BACKEND_AVAILABLE)
#include <SDL3/SDL.h>
#endif

namespace {

using mrm::ui_render::BoxInstance;
using mrm::ui_render::BallInstance;
using mrm::ui_render::ColorRgba;
using mrm::ui_render::RenderSceneSnapshot;
using mrm::ui_render::RenderSubmissionStats;
using mrm::ui_render::RenderBackend;
using mrm::ui_render::Renderer;
using mrm::ui_render::RendererOptions;
using mrm::ui_render::UiApp;
using mrm::ui_render::UiAppConfig;
using mrm::ui_render::Vec3;
using mrm::ui_render::EntityKind;
using mrm::ui_render::SceneObjectSummary;
using mrm::ui_render::StaticMeshBatch;
using mrm::ui_render::UiCallbacks;

struct ViewerOptions {
    bool headless{false};
    bool has_frame_limit{false};
    std::size_t frames{0};
    std::size_t stress_instances{1500};
    std::string screenshot_path{};
};

bool parse_count(std::string_view text, std::size_t& value)
{
    if (text.empty()) {
        return false;
    }
    std::uint64_t parsed = 0;
    const char* first = text.data();
    const char* last = first + text.size();
    const auto result = std::from_chars(first, last, parsed);
    if (result.ec != std::errc{} || result.ptr != last ||
        parsed > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        return false;
    }
    value = static_cast<std::size_t>(parsed);
    return true;
}

void print_usage(const char* executable)
{
    std::cerr << "usage: " << executable
              << " [--headless] [--frames N] [--stress-instances COUNT] [--screenshot PATH]\n";
}

bool parse_options(int argc, char** argv, ViewerOptions& options)
{
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--headless") {
            options.headless = true;
            continue;
        }

        const auto read_value = [&](std::size_t& destination) {
            if (index + 1 >= argc) {
                return false;
            }
            ++index;
            return parse_count(argv[index], destination);
        };

        if (argument == "--frames") {
            if (!read_value(options.frames)) {
                return false;
            }
            options.has_frame_limit = true;
        } else if (argument == "--stress-instances") {
            if (!read_value(options.stress_instances)) {
                return false;
            }
        } else if (argument == "--screenshot") {
            if (index + 1 >= argc) return false;
            options.screenshot_path = argv[++index];
        } else if (argument == "--help" || argument == "-h") {
            print_usage(argv[0]);
            return false;
        } else {
            return false;
        }
    }
    return true;
}

void append_box_mesh(RenderSceneSnapshot& snapshot, Vec3 center, Vec3 half_extents,
                     ColorRgba color, std::uint64_t entity_id, std::uint32_t material_kind = 0U,
                     bool translucent = false, float alpha = 1.0F)
{
    const Vec3 p[8] = {{center.x-half_extents.x,center.y-half_extents.y,center.z-half_extents.z}, {center.x+half_extents.x,center.y-half_extents.y,center.z-half_extents.z}, {center.x+half_extents.x,center.y+half_extents.y,center.z-half_extents.z}, {center.x-half_extents.x,center.y+half_extents.y,center.z-half_extents.z}, {center.x-half_extents.x,center.y-half_extents.y,center.z+half_extents.z}, {center.x+half_extents.x,center.y-half_extents.y,center.z+half_extents.z}, {center.x+half_extents.x,center.y+half_extents.y,center.z+half_extents.z}, {center.x-half_extents.x,center.y+half_extents.y,center.z+half_extents.z}};
    StaticMeshBatch mesh{}; mesh.color=color; mesh.entity_id=entity_id; mesh.material_kind=material_kind; mesh.translucent=translucent; mesh.alpha=alpha;
    for (const auto& vertex : p) mesh.positions.insert(mesh.positions.end(), {vertex.x,vertex.y,vertex.z});
    mesh.indices = {0,1,2,2,3,0,4,6,5,6,4,7,0,4,5,5,1,0,3,2,6,6,7,3,0,3,7,7,4,0,1,5,6,6,2,1};
    snapshot.static_meshes.push_back(std::move(mesh));
}

class DemoEditorCore {
public:
    explicit DemoEditorCore(std::size_t instance_count) : snapshot_{}
    {
        snapshot_.balls.reserve(instance_count);
        for (std::size_t index = 0; index < instance_count; ++index) {
            const float lane = static_cast<float>(index % 100U) * 0.25F;
            const float row = static_cast<float>(index / 100U) * 0.25F;
            snapshot_.balls.push_back({Vec3{lane, 0.5F, row}, {}, 0.12F,
                                       ColorRgba{0.15F, 0.39F, 0.92F, 1.0F}, index + 1U});
        }
        append_box_mesh(snapshot_, Vec3{0.0F,0.0F,0.0F}, Vec3{8.0F,0.12F,1.15F}, ColorRgba{0.20F,0.24F,0.30F,1.0F}, 9001U, 0U);
        append_box_mesh(snapshot_, Vec3{-5.0F,0.8F,0.0F}, Vec3{0.12F,0.8F,1.25F}, ColorRgba{0.33F,0.38F,0.46F,1.0F}, 9002U);
        append_box_mesh(snapshot_, Vec3{5.0F,0.8F,0.0F}, Vec3{0.12F,0.8F,1.25F}, ColorRgba{0.33F,0.38F,0.46F,1.0F}, 9003U);
        append_box_mesh(snapshot_, Vec3{0.0F,0.85F,0.0F}, Vec3{0.8F,0.06F,1.1F}, ColorRgba{0.08F,0.12F,0.16F,1.0F}, 9004U, 1U);
        snapshot_.editor_objects = {
            SceneObjectSummary{"track-main", "Main Track", EntityKind::Track, Vec3{0,0,0}, Vec3{8,0.2F,1.2F}, Vec3{-8,0,0}, Vec3{8,0,0}, 1.2F, 0, true, true, true},
            SceneObjectSummary{"generator-ball", "Ball Generator", EntityKind::BallGenerator, Vec3{-6,1.2F,0}, Vec3{0.6F,0.6F,0.6F}},
            SceneObjectSummary{"generator-box", "Box Generator", EntityKind::BoxGenerator, Vec3{-3,2.0F,0}, Vec3{0.7F,0.7F,0.7F}},
            SceneObjectSummary{"killer-1", "Killer Volume", EntityKind::Killer, Vec3{3,0.6F,0}, Vec3{0.7F,0.6F,1.1F}},
            SceneObjectSummary{"lifter-1", "Vertical Lifter", EntityKind::VerticalLifter, Vec3{6,0.6F,0}, Vec3{0.8F,0.6F,0.8F}}
        };
        snapshot_.simulation_running = true;
    }

    RenderSceneSnapshot update(float delta_seconds)
    {
        const float step = std::isfinite(delta_seconds) ? delta_seconds : 0.0F;
        elapsed_seconds_ += std::max(0.0F, step);
        ++snapshot_.frame_number;
        snapshot_.simulation_time = elapsed_seconds_;
        snapshot_.fps = step > 0.0F ? 1.0F / step : 0.0F;
        for (std::size_t index = 0; index < snapshot_.balls.size(); ++index) {
            auto& ball = snapshot_.balls[index];
            ball.position.y = 0.5F + 0.02F * std::sin(elapsed_seconds_ + static_cast<float>(index) * 0.01F);
        }
        return snapshot_;
    }

    void spawn(EntityKind kind, Vec3 position)
    {
        const std::uint64_t id = 10000U + static_cast<std::uint64_t>(snapshot_.editor_objects.size());
        snapshot_.editor_objects.push_back(SceneObjectSummary{"spawn-" + std::to_string(id), "Spawned", kind, position, Vec3{0.5F,0.5F,0.5F}});
        if (kind == EntityKind::Ball) snapshot_.balls.push_back(BallInstance{position, {}, 0.22F, ColorRgba{0.95F,0.28F,0.12F,1.0F}, id});
        else if (kind == EntityKind::Box) snapshot_.boxes.push_back(BoxInstance{position, {}, Vec3{0.3F,0.3F,0.3F}, ColorRgba{0.95F,0.75F,0.15F,1.0F}, id});
    }

    void create_track(const UiCallbacks::TrackCreateRequest& request)
    {
        const std::uint64_t id=11000U+static_cast<std::uint64_t>(snapshot_.editor_objects.size());
        snapshot_.editor_objects.push_back(SceneObjectSummary{"track-"+std::to_string(id), request.treadmill?"Treadmill":"Track", request.treadmill?EntityKind::Treadmill:EntityKind::Track, request.start, Vec3{1,0.2F,1}, request.start, request.finish, request.width});
        append_box_mesh(snapshot_, Vec3{(request.start.x+request.finish.x)*0.5F,request.start.y,(request.start.z+request.finish.z)*0.5F}, Vec3{std::max(std::abs(request.finish.x-request.start.x)*0.5F,0.5F),0.12F,request.width*0.5F}, ColorRgba{0.18F,0.22F,0.28F,1.0F}, id, request.treadmill?1U:0U);
    }

    void update_object(std::string_view uuid, const SceneObjectSummary& updated)
    { for (auto& object : snapshot_.editor_objects) if (object.uuid == uuid) { object = updated; break; } }

private:
    RenderSceneSnapshot snapshot_{};
    float elapsed_seconds_{0.0F};
};

RenderSubmissionStats submit_headless(const RenderSceneSnapshot& snapshot)
{
    RenderSubmissionStats stats{};
    stats.balls = snapshot.balls.size();
    stats.boxes = snapshot.boxes.size();
    stats.static_meshes = snapshot.static_meshes.size();
    stats.debug_lines = snapshot.debug_lines.size();
    stats.instance_count = stats.balls + stats.boxes;
    stats.headless_noop = true;
    return stats;
}

#if defined(MRM_UI_RENDER_HAS_RENDERER_HEADER)
RenderSubmissionStats submit_with_renderer(Renderer& renderer,
                                           UiApp& app,
                                           const RenderSceneSnapshot& snapshot,
                                           float delta_seconds)
{
    RenderSubmissionStats fallback = submit_headless(snapshot);
    renderer.set_camera(app.camera_state());
    if (!renderer.beginFrame(delta_seconds) || !renderer.submitScene(snapshot)) {
        return fallback;
    }
    renderer.submitDebugGrid(mrm::ui_render::GridOptions{12.0F, 1.0F, 2U, 10U});
    renderer.submitDebugAxes(5.0F);
    renderer.submitDebugTrigger(mrm::ui_render::DebugVolume{{2.0F, 1.0F, 0.0F}, {0.8F, 1.0F, 1.2F}, {0.0F, 0.85F, 1.0F, 0.22F}});
    renderer.submitDebugKiller(mrm::ui_render::DebugVolume{{-2.0F, 0.7F, 0.0F}, {0.6F, 0.7F, 0.9F}, {0.75F, 0.05F, 0.04F, 0.25F}});
    const auto stats = renderer.stats();
    (void)renderer.endFrame();
    return RenderSubmissionStats{stats.balls_submitted,
                                 stats.boxes_submitted,
                                 stats.static_meshes_submitted,
                                 stats.debug_primitives_submitted,
                                 stats.balls_submitted + stats.boxes_submitted,
                                 stats.headless};
}
#endif

[[maybe_unused]] int run_viewer(int argc, char** argv)
{
    ViewerOptions options{};
    if (!parse_options(argc, argv, options)) {
        print_usage(argv[0]);
        return 2;
    }

    UiApp app(UiAppConfig{options.headless, true, 1.0F, true});
    if (!app.initialize()) {
        std::cerr << "mrm_viewer: unable to initialize UI app\n";
        return 1;
    }
    if (!options.screenshot_path.empty()) app.request_screenshot(options.screenshot_path);

    DemoEditorCore editor(options.stress_instances);
    Renderer renderer;
#if defined(MRM_UI_RENDER_HAS_RENDERER_HEADER)
    RendererOptions renderer_options{};
    renderer_options.headless = app.headless();
    renderer_options.prefer_instancing = true;
    renderer_options.instancing_available = !app.headless();
    renderer_options.max_instances_per_batch = 5000U;
    renderer_options.backend = app.headless() ? RenderBackend::HeadlessNoop : RenderBackend::Auto;
    if (!renderer.initialize(renderer_options)) {
        std::cerr << "mrm_viewer: unable to initialize headless renderer\n";
        return 1;
    }
#endif
    UiCallbacks callbacks{};
    callbacks.play_pause = [&editor]() { (void)editor; };
    callbacks.on_spawn_at = [&editor](EntityKind kind, Vec3 position) { editor.spawn(kind, position); };
    callbacks.on_create_track = [&editor](const UiCallbacks::TrackCreateRequest& request) { editor.create_track(request); };
    callbacks.on_update_object = [&editor](std::string_view uuid, const SceneObjectSummary& object) { editor.update_object(uuid, object); };
    callbacks.load_sample = [](std::string_view) {};
    app.set_callbacks(std::move(callbacks));
    const auto update = [&editor](float delta_seconds) { return editor.update(delta_seconds); };
    const auto submit = [&renderer, &app](const RenderSceneSnapshot& snapshot) {
#if defined(MRM_UI_RENDER_HAS_RENDERER_HEADER)
        return submit_with_renderer(renderer, app, snapshot, 1.0F / 60.0F);
#else
        return submit_headless(snapshot);
#endif
    };

    const std::size_t max_frames = options.has_frame_limit
                                       ? options.frames
                                       : std::numeric_limits<std::size_t>::max();
    std::size_t frame = 0;
    while (frame < max_frames) {
        const auto result = app.run_frame(frame, 1.0F / 60.0F, update, submit);
        if (frame == 0 || (frame + 1U) == max_frames || ((frame + 1U) % 60U) == 0U) {
            std::cout << "frame=" << (frame + 1U)
                      << " backend=" << mrm::ui_render::ui_backend_name(result.frame.backend)
                      << " imgui=" << (UiApp::native_backend_compiled() ? "real" : "fallback")
                      << " instances=" << result.submission.instance_count
                      << " balls=" << result.submission.balls
                      << " boxes=" << result.submission.boxes
                      << " panels=" << result.frame.panels.size()
                      << " buttons=" << result.frame.button_count()
                      << " white_badges=" << result.frame.white_badge_count()
                      << " imgui_lists=" << result.frame.imgui_draw_lists
                      << " imgui_vertices=" << result.frame.imgui_vertices
                      << " imgui_commands=" << result.frame.imgui_commands << '\n';
        }
        ++frame;
        if (app.should_close()) break;
    }

    const std::string gpu_name(renderer.gpu_renderer_name());
    renderer.shutdown();
    app.shutdown();
    std::cout << "mrm_viewer complete frames=" << frame
              << " instances=" << options.stress_instances
              << " video=" << app.video_driver_name() << " gpu=" << gpu_name << '\n';
    return 0;
}

} // namespace

#if defined(MRM_UI_RENDER_TEST_MAIN)
int run_ui_tests()
{
    UiApp app(UiAppConfig{true, false, 1.0F});
    if (!app.initialize() || !app.headless()) {
        return 1;
    }

    std::size_t updates = 0;
    std::size_t submissions = 0;
    const auto update = [&updates](float) {
        ++updates;
        RenderSceneSnapshot snapshot{};
        snapshot.simulation_running = true;
        snapshot.balls.resize(5);
        snapshot.fps = 60.0F;
        return snapshot;
    };
    const auto submit = [&submissions](const RenderSceneSnapshot& snapshot) {
        ++submissions;
        return submit_headless(snapshot);
    };
    const auto result = app.run_frame(3, 1.0F / 60.0F, update, submit);
    if (updates != 1U || submissions != 1U || !result.frame.layout_built ||
        result.frame.panels.size() != 7U || result.frame.button_count() == 0U ||
        result.frame.white_badge_count() != result.frame.button_count() ||
        result.submission.instance_count != 5U) {
        return 1;
    }
    return 0;
}

int main()
{
    return run_ui_tests();
}
#else
int main(int argc, char** argv)
{
    return run_viewer(argc, argv);
}
#endif
