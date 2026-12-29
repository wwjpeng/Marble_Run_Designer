#pragma once

#include "mrm/ui_render/SceneTypes.hpp"
#include "mrm/ui_render/VisualTheme.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <string>
#include <vector>

namespace mrm::ui_render {

enum class RenderBackend : std::uint8_t {
    Auto,
    HeadlessNoop,
    External,
};

struct RendererOptions {
    bool headless{true};
    bool prefer_instancing{true};
    // This is supplied by the integration layer after querying its graphics
    // backend. No graphics SDK is required to use the planning API.
    bool instancing_available{false};
    std::size_t max_instances_per_batch{5000U};
    RenderBackend backend{RenderBackend::Auto};
};

struct RendererCapabilities {
    bool initialized{false};
    bool headless{true};
    bool instancing{false};
    bool bgfx_backend{false};
};

enum class InstanceKind : std::uint8_t {
    Balls,
    Boxes,
};

struct InstanceBatchPlan {
    InstanceKind kind{InstanceKind::Balls};
    std::size_t first_instance{0U};
    std::size_t instance_count{0U};
    bool instanced{false};
    std::size_t draw_count{0U};
};

using BatchPlan = std::vector<InstanceBatchPlan>;

struct RenderStats {
    std::size_t frame_number{0U};
    std::size_t balls_submitted{0U};
    std::size_t boxes_submitted{0U};
    std::size_t static_meshes_submitted{0U};
    std::size_t debug_primitives_submitted{0U};
    std::size_t instance_batches{0U};
    std::size_t instanced_instances{0U};
    std::size_t fallback_instance_draws{0U};
    std::size_t draw_calls{0U};
    float delta_seconds{0.0F};
    bool initialized{false};
    bool headless{true};
    bool instancing_used{false};
};

struct GridOptions {
    float half_extent{50.0F};
    float spacing{1.0F};
    std::uint32_t sub_major_every{2U};
    std::uint32_t major_every{10U};
};

enum class GizmoKind : std::uint8_t {
    Selection,
    SnapRing,
    StartEndcap,
    FinishEndcap,
};

struct GizmoSpec {
    Vec3 center{};
    float radius{1.0F};
    GizmoKind kind{GizmoKind::Selection};
    std::uint32_t segments{24U};
};

struct DebugVolume {
    Vec3 center{};
    Vec3 half_extents{0.5F, 0.5F, 0.5F};
    ColorRgba color{};
};

class Renderer {
public:
    Renderer() noexcept = default;
    ~Renderer() noexcept;

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    Renderer(Renderer&& other) noexcept;
    Renderer& operator=(Renderer&& other) noexcept;

    bool initialize(const RendererOptions& options = {}) noexcept;
    void shutdown() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }
    [[nodiscard]] bool isFrameActive() const noexcept { return frame_active_; }
    [[nodiscard]] RendererCapabilities capabilities() const noexcept;

    bool beginFrame(float delta_seconds = 1.0F / 60.0F) noexcept;
    bool endFrame() noexcept;
    bool submitScene(const RenderSceneSnapshot& scene) noexcept;

    void set_camera(const OrbitCameraState& camera) noexcept;
    [[nodiscard]] OrbitCameraState camera() const noexcept { return camera_; }
    [[nodiscard]] std::string_view gpu_renderer_name() const noexcept {
        return gpu_renderer_name_;
    }

    void clearDebugPrimitives() noexcept;
    void submitDebugGrid(const GridOptions& options = {}) noexcept;
    void submitDebugAxes(float length = 10.0F) noexcept;
    void submitDebugGizmo(const GizmoSpec& spec) noexcept;
    void submitDebugTrigger(const DebugVolume& volume) noexcept;
    void submitDebugKiller(const DebugVolume& volume) noexcept;

    [[nodiscard]] RenderStats stats() const noexcept { return stats_; }
    [[nodiscard]] const BatchPlan& lastBatchPlan() const noexcept { return last_batch_plan_; }

    static BatchPlan planBatches(InstanceKind kind,
                                 std::size_t instance_count,
                                 bool instancing_available,
                                 std::size_t max_instances_per_batch = 5000U);
    static BatchPlan planInstanceBatches(InstanceKind kind,
                                         std::size_t instance_count,
                                         bool instancing_available,
                                         std::size_t max_instances_per_batch = 5000U) {
        return planBatches(kind, instance_count, instancing_available,
                           max_instances_per_batch);
    }

private:
    void resetStats() noexcept;
    void submitDebugLine(const DebugLine& line) noexcept;

    RendererOptions options_{};
    RendererCapabilities capabilities_{};
    RenderStats stats_{};
    BatchPlan last_batch_plan_{};
    std::vector<DebugLine> debug_primitives_{};
    std::vector<DebugVolume> debug_volumes_{};
    RenderSceneSnapshot pending_scene_{};
    OrbitCameraState camera_{};
    std::string gpu_renderer_name_{};
    void* gl_state_{nullptr};
    bool gpu_active_{false};
    bool pending_scene_valid_{false};
    bool initialized_{false};
    bool frame_active_{false};
};

// A deliberately opaque adapter keeps ImGui/SDL3/bgfx out of the public ABI.
// Integrations can pass their native handles through this surface; headless
// mode remains a valid, deterministic no-op even when no SDK is installed.
struct ImGuiBackendConfig {
    void* window{nullptr};
    void* renderer_context{nullptr};
    bool headless{true};
    bool enable_external_backend{false};
    bool enable_opengl{false};
};

class ImGuiBackendAdapter {
public:
    ImGuiBackendAdapter() noexcept = default;
    ~ImGuiBackendAdapter() noexcept;

    ImGuiBackendAdapter(const ImGuiBackendAdapter&) = delete;
    ImGuiBackendAdapter& operator=(const ImGuiBackendAdapter&) = delete;

    bool initialize(const ImGuiBackendConfig& config = {}) noexcept;
    void shutdown() noexcept;
    bool beginFrame(float delta_seconds) noexcept;
    bool render() noexcept;
    bool processEvent(const void* event) noexcept;
    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }
    [[nodiscard]] bool isNoOp() const noexcept { return no_op_; }
    [[nodiscard]] std::size_t lastDrawListCount() const noexcept;
    [[nodiscard]] std::size_t lastVertexCount() const noexcept;
    [[nodiscard]] std::size_t lastCommandCount() const noexcept;

private:
    void* imgui_context_{nullptr};
    void* previous_imgui_context_{nullptr};
    ImGuiBackendConfig config_{};
    std::size_t last_draw_lists_{0U};
    std::size_t last_vertices_{0U};
    std::size_t last_commands_{0U};
    bool initialized_{false};
    bool no_op_{true};
    bool sdl_backend_initialized_{false};
    bool opengl_backend_initialized_{false};
    bool quit_requested_{false};
};

} // namespace mrm::ui_render
