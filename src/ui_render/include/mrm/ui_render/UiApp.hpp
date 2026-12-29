#pragma once

#include "mrm/ui_render/SceneTypes.hpp"

#if __has_include("mrm/ui_render/EditorCore.hpp")
#include "mrm/ui_render/EditorCore.hpp"
#define MRM_UI_RENDER_HAS_EDITOR_CORE_HEADER 1
#endif

#if __has_include("mrm/ui_render/Renderer.hpp")
#include "mrm/ui_render/Renderer.hpp"
#define MRM_UI_RENDER_HAS_RENDERER_HEADER 1
#endif

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mrm::ui_render {

// This module intentionally keeps the public UI contract independent of SDL,
// bgfx, and ImGui.  A platform integration can consume the deterministic
// layout model below, while CI and command-line tools can use it unchanged.
enum class UiBackend : std::uint8_t {
    Headless,
    OptionalNative,
};

struct UiAppConfig {
    bool headless{false};
    bool prefer_native_backend{true};
    float ui_scale{1.0F};
    bool enable_opengl{true};
};

struct UiButton {
    std::string label;
    std::string hotkey_badge;
    bool white_hotkey_badge{true};
    bool enabled{true};
};

struct UiPanel {
    std::string name;
    std::string dock;
    std::vector<UiButton> buttons;
};

struct UiLayoutState {
    bool simulation_running{false};
    bool show_fps_overlay{true};
    bool graphics_settings_open{false};
    std::size_t instance_count{0};
    float fps{0.0F};
};

struct UiFrame {
    std::size_t frame_number{0};
    float delta_seconds{0.0F};
    UiBackend backend{UiBackend::Headless};
    bool layout_built{false};
    UiLayoutState layout_state{};
    std::vector<UiPanel> panels;
    bool real_imgui_frame{false};
    std::size_t imgui_draw_lists{0U};
    std::size_t imgui_vertices{0U};
    std::size_t imgui_commands{0U};

    [[nodiscard]] std::size_t button_count() const noexcept;
    [[nodiscard]] std::size_t white_badge_count() const noexcept;
};

struct RenderSubmissionStats {
    std::size_t balls{0};
    std::size_t boxes{0};
    std::size_t static_meshes{0};
    std::size_t debug_lines{0};
    std::size_t instance_count{0};
    bool headless_noop{true};
};

struct UiFrameResult {
    UiFrame frame{};
    RenderSubmissionStats submission{};
};

// These callbacks are the adapter seam between this module and the sibling
// EditorCore/Renderer implementations.  The viewer supplies them in the
// offline build; an application can bind them to its real core and renderer.
using EditorUpdate = std::function<RenderSceneSnapshot(float delta_seconds)>;
using RendererSubmit = std::function<RenderSubmissionStats(const RenderSceneSnapshot&)>;

struct UiCallbacks {
    std::function<void()> play_pause;
    std::function<void()> reset;
    std::function<void()> clear_dynamic;
    std::function<void(std::string_view)> spawn_tool;
    std::function<void(std::string_view)> load_sample;
    std::function<void(std::string_view)> apply_dsl;

    struct TrackCreateRequest {
        Vec3 start{};
        Vec3 finish{};
        float width{1.2F};
        bool treadmill{false};
        bool start_horizontal{true};
        bool finish_horizontal{true};
        std::string profile_str{"10,0,4,2,0,2,0,8,0,8,0,10,4"};
    };
    std::function<void(const TrackCreateRequest&)> on_create_track;
    std::function<void(EntityKind, Vec3)> on_spawn_at;
    std::function<void(std::string_view)> on_select_object;
    std::function<void(std::string_view, const SceneObjectSummary&)> on_update_object;
    std::function<void(std::string_view)> on_delete_object;
    std::function<void(std::string_view)> on_duplicate_object;
    std::function<void(std::string_view)> on_apply_profile;
    std::function<std::string()> on_export_scene_text;
    std::function<void(std::string_view)> on_import_scene_text;
    std::function<std::string()> on_export_contraption_text;
    std::function<std::string(std::string_view)> on_export_stl_text;
    std::function<void()> on_undo;
    std::function<void()> on_redo;
};

enum class EditorTool : std::uint8_t {
    Select,
    Track,
    Treadmill,
    Ball,
    Box,
    Killer,
    StairLifter,
    Lifter,
};

struct Ray3 {
    Vec3 origin{};
    Vec3 direction{0.0F, -1.0F, 0.0F};
};

class UiApp final {
public:
    explicit UiApp(UiAppConfig config = {});
    ~UiApp();

    UiApp(const UiApp&) = delete;
    UiApp& operator=(const UiApp&) = delete;
    UiApp(UiApp&&) = delete;
    UiApp& operator=(UiApp&&) = delete;

    // No OS/window calls are made when headless is true.  Native optional
    // backends are selected only when the build has detected them.
    [[nodiscard]] bool initialize();
    void shutdown() noexcept;

    [[nodiscard]] bool initialized() const noexcept { return initialized_; }
    [[nodiscard]] bool headless() const noexcept { return backend_ == UiBackend::Headless; }
    [[nodiscard]] UiBackend backend() const noexcept { return backend_; }
    [[nodiscard]] bool is_gpu_window_active() const noexcept { return gpu_window_active_; }
    [[nodiscard]] std::string_view video_driver_name() const noexcept;
    [[nodiscard]] bool should_close() const noexcept { return quit_requested_; }
    [[nodiscard]] const OrbitCameraState& camera_state() const noexcept { return camera_; }
    void set_callbacks(UiCallbacks callbacks) { callbacks_ = std::move(callbacks); }
    void request_screenshot(std::string path) { screenshot_path_ = std::move(path); screenshot_target_frame_ = 2U; }
    void request_screenshot_on_frame(std::string path, std::size_t target_frame = 0U) {
        screenshot_path_ = std::move(path);
        screenshot_target_frame_ = target_frame;
    }
    [[nodiscard]] bool capture_framebuffer_png(std::string_view path) const noexcept;

    [[nodiscard]] Ray3 screen_to_ray(float screen_x, float screen_y, float width,
                                     float height) const noexcept;
    [[nodiscard]] static bool intersect_horizontal_plane(const Ray3& ray, float y,
                                                         Vec3& hit) noexcept;
    [[nodiscard]] static std::string_view pick_scene_object(const RenderSceneSnapshot& snapshot,
                                                            const Ray3& ray) noexcept;
    [[nodiscard]] EditorTool active_tool() const noexcept { return active_tool_; }
    void set_active_tool(EditorTool tool) noexcept { active_tool_ = tool; }
    [[nodiscard]] float active_build_y() const noexcept { return active_build_y_; }
    void set_active_build_y(float y) noexcept { if (std::isfinite(y)) active_build_y_ = y; }

    [[nodiscard]] UiFrame begin_frame(std::size_t frame_number, float delta_seconds,
                                      const RenderSceneSnapshot& snapshot) const;
    void build_layout(UiFrame& frame, const UiLayoutState& state) const;
    void end_frame(UiFrame& frame) const noexcept;

    [[nodiscard]] UiFrameResult run_frame(std::size_t frame_number, float delta_seconds,
                                          const EditorUpdate& editor_update,
                                          const RendererSubmit& renderer_submit);

    [[nodiscard]] static bool native_backend_compiled() noexcept;

private:
    void handle_event(const void* event) noexcept;
    void* sdl_window_{nullptr};
    ImGuiBackendAdapter imgui_backend_{};
    UiAppConfig config_{};
    UiBackend backend_{UiBackend::Headless};
    bool initialized_{false};
    bool real_ui_active_{false};
    bool gpu_window_active_{false};
    bool quit_requested_{false};
    OrbitCameraState camera_{};
    UiCallbacks callbacks_{};
    mutable std::string screenshot_path_{};
    mutable std::size_t screenshot_target_frame_{0U};
    mutable bool dock_layout_built_{false};
    mutable std::vector<SceneObjectSummary> editor_objects_{};
    mutable std::string selected_object_{};
    mutable bool drawing_track_{false};
    mutable bool hover_snapped_{false};
    mutable Vec3 hover_cursor_{};
    mutable Vec3 track_start_{};
    mutable Vec3 track_finish_{};
    mutable std::string active_profile_str_{"10,0,4,2,0,2,0,8,0,8,0,10,4"};
    EditorTool active_tool_{EditorTool::Select};
    float active_build_y_{2.0F};
};

[[nodiscard]] std::string_view ui_backend_name(UiBackend backend) noexcept;

} // namespace mrm::ui_render
