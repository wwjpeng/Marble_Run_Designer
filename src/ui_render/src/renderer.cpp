#include "mrm/ui_render/Renderer.hpp"
#include "gl_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

#if defined(MRM_UI_RENDER_REAL_DEPS)
#include <bgfx/bgfx.h>
#endif

namespace mrm::ui_render {
namespace {

constexpr float kDefaultDelta = 1.0F / 60.0F;
constexpr std::size_t kMaximumDebugGridSteps = 10000U;

#if defined(MRM_UI_RENDER_REAL_DEPS)
std::size_t g_bgfx_refcount = 0U;

// bgfx instance data is a 3x4 affine transform (48 bytes) plus a packed
// RGBA/material vector (16 bytes), deliberately fixed at 64 bytes.
struct alignas(16) PackedInstance {
    float world_3x4[12]{};
    float material[4]{};
};
static_assert(sizeof(PackedInstance) == 64U);

void packInstance(PackedInstance& destination, const BallInstance& source) noexcept {
    destination.world_3x4[0] = 1.0F;
    destination.world_3x4[5] = 1.0F;
    destination.world_3x4[10] = 1.0F;
    destination.world_3x4[3] = source.position.x;
    destination.world_3x4[7] = source.position.y;
    destination.world_3x4[11] = source.position.z;
    destination.material[0] = source.color.r;
    destination.material[1] = source.color.g;
    destination.material[2] = source.color.b;
    destination.material[3] = source.radius;
}

void packInstance(PackedInstance& destination, const BoxInstance& source) noexcept {
    destination.world_3x4[0] = source.half_extents.x;
    destination.world_3x4[5] = source.half_extents.y;
    destination.world_3x4[10] = source.half_extents.z;
    destination.world_3x4[3] = source.position.x;
    destination.world_3x4[7] = source.position.y;
    destination.world_3x4[11] = source.position.z;
    destination.material[0] = source.color.r;
    destination.material[1] = source.color.g;
    destination.material[2] = source.color.b;
    destination.material[3] = 1.0F;
}
#endif

bool finite(const float value) noexcept {
    return std::isfinite(value) != 0;
}

bool finite(const Vec3& value) noexcept {
    return finite(value.x) && finite(value.y) && finite(value.z);
}

ColorRgba gridColor(const std::size_t distance, const GridOptions& options) noexcept {
    float alpha = 0.18F;
    if (options.major_every != 0U && distance % options.major_every == 0U) {
        alpha = 0.45F;
    } else if (options.sub_major_every != 0U && distance % options.sub_major_every == 0U) {
        alpha = 0.30F;
    }
    return ColorRgba{0.25F, 0.30F, 0.37F, alpha};
}

ColorRgba gizmoColor(const GizmoKind kind) noexcept {
    switch (kind) {
    case GizmoKind::Selection: return theme::gizmo::selected;
    case GizmoKind::SnapRing: return theme::gizmo::snap_ring;
    case GizmoKind::StartEndcap: return theme::gizmo::start_marker;
    case GizmoKind::FinishEndcap: return theme::gizmo::finish_marker;
    }
    return theme::gizmo::selected;
}

void addBoxEdges(std::vector<DebugLine>& lines,
                 const DebugVolume& volume,
                 ColorRgba color) noexcept {
    const Vec3& c = volume.center;
    const Vec3& h = volume.half_extents;
    const Vec3 corners[8]{
        {c.x - h.x, c.y - h.y, c.z - h.z}, {c.x + h.x, c.y - h.y, c.z - h.z},
        {c.x + h.x, c.y - h.y, c.z + h.z}, {c.x - h.x, c.y - h.y, c.z + h.z},
        {c.x - h.x, c.y + h.y, c.z - h.z}, {c.x + h.x, c.y + h.y, c.z - h.z},
        {c.x + h.x, c.y + h.y, c.z + h.z}, {c.x - h.x, c.y + h.y, c.z + h.z},
    };
    constexpr std::size_t edges[12][2]{
        {0U, 1U}, {1U, 2U}, {2U, 3U}, {3U, 0U}, {4U, 5U}, {5U, 6U},
        {6U, 7U}, {7U, 4U}, {0U, 4U}, {1U, 5U}, {2U, 6U}, {3U, 7U},
    };
    for (const auto& edge : edges) {
        try {
            lines.push_back(DebugLine{corners[edge[0]], corners[edge[1]], color, 1.0F});
        } catch (...) {
            // Debug geometry is optional and should not fail a render frame.
        }
    }
}

} // namespace

Renderer::~Renderer() noexcept {
    shutdown();
}

Renderer::Renderer(Renderer&& other) noexcept
    : options_(other.options_),
      capabilities_(other.capabilities_),
      stats_(other.stats_),
      last_batch_plan_(std::move(other.last_batch_plan_)),
      debug_primitives_(std::move(other.debug_primitives_)),
      debug_volumes_(std::move(other.debug_volumes_)),
      pending_scene_(std::move(other.pending_scene_)),
      camera_(other.camera_),
      gpu_renderer_name_(std::move(other.gpu_renderer_name_)),
      gl_state_(other.gl_state_),
      gpu_active_(other.gpu_active_),
      pending_scene_valid_(other.pending_scene_valid_),
      initialized_(other.initialized_),
      frame_active_(other.frame_active_) {
    other.gl_state_ = nullptr;
    other.gpu_active_ = false;
    other.pending_scene_valid_ = false;
    other.initialized_ = false;
    other.frame_active_ = false;
    other.capabilities_ = RendererCapabilities{};
    other.stats_ = RenderStats{};
}

Renderer& Renderer::operator=(Renderer&& other) noexcept {
    if (this != &other) {
        shutdown();
        options_ = other.options_;
        capabilities_ = other.capabilities_;
        stats_ = other.stats_;
        last_batch_plan_ = std::move(other.last_batch_plan_);
        debug_primitives_ = std::move(other.debug_primitives_);
        debug_volumes_ = std::move(other.debug_volumes_);
        pending_scene_ = std::move(other.pending_scene_);
        camera_ = other.camera_;
        gpu_renderer_name_ = std::move(other.gpu_renderer_name_);
        gl_state_ = other.gl_state_;
        gpu_active_ = other.gpu_active_;
        pending_scene_valid_ = other.pending_scene_valid_;
        initialized_ = other.initialized_;
        frame_active_ = other.frame_active_;
        other.gl_state_ = nullptr;
        other.gpu_active_ = false;
        other.pending_scene_valid_ = false;
        other.initialized_ = false;
        other.frame_active_ = false;
        other.capabilities_ = RendererCapabilities{};
        other.stats_ = RenderStats{};
    }
    return *this;
}

bool Renderer::initialize(const RendererOptions& options) noexcept {
    shutdown();
    options_ = options;
    if (options_.max_instances_per_batch == 0U) {
        options_.max_instances_per_batch = 1U;
    }

    capabilities_.headless = options_.headless || options_.backend == RenderBackend::HeadlessNoop;
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (g_bgfx_refcount == 0U) {
        bgfx::Init init{};
        // The Wave 5 renderer owns the SDL OpenGL context directly.  Keep
        // bgfx as the deterministic statistics/lifetime backend, but never
        // let it try to create a second native window/context.
        init.type = bgfx::RendererType::Noop;
        if (!bgfx::init(init)) {
            capabilities_ = RendererCapabilities{};
            return false;
        }
        bgfx::reset(BGFX_RESET_VSYNC);
        bgfx::setViewClear(0U, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x101820ffU, 1.0F, 0U);
        bgfx::setViewRect(0U, 0U, 0U, 1280U, 720U);
    }
    ++g_bgfx_refcount;
    const bgfx::Caps* caps = bgfx::getCaps();
    const bool supports_instancing = caps != nullptr &&
        caps->limits.maxInstanceData > 0U;
    capabilities_.instancing = options_.prefer_instancing &&
                               (options_.instancing_available || supports_instancing);
    capabilities_.bgfx_backend = true;
#else
    capabilities_.instancing = options_.prefer_instancing &&
                               options_.instancing_available && !capabilities_.headless;
    capabilities_.bgfx_backend = options_.backend == RenderBackend::External &&
                                 !capabilities_.headless;
#endif
    capabilities_.initialized = true;
    if (!capabilities_.headless && options_.backend != RenderBackend::HeadlessNoop) {
        gl_state_ = detail::create_gl_renderer();
        if (gl_state_ != nullptr && detail::initialize_gl_renderer(
                static_cast<detail::GlRendererState*>(gl_state_))) {
            gpu_active_ = true;
            gpu_renderer_name_ = std::string(detail::gl_renderer_name(
                static_cast<detail::GlRendererState*>(gl_state_)));
        }
    }
    initialized_ = true;
    frame_active_ = false;
    resetStats();
    return true;
}

void Renderer::shutdown() noexcept {
    if (gl_state_ != nullptr) {
        detail::destroy_gl_renderer(static_cast<detail::GlRendererState*>(gl_state_));
        gl_state_ = nullptr;
    }
    gpu_active_ = false;
    gpu_renderer_name_.clear();
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (initialized_ && g_bgfx_refcount > 0U) {
        --g_bgfx_refcount;
        if (g_bgfx_refcount == 0U) {
            bgfx::shutdown();
        }
    }
#endif
    frame_active_ = false;
    initialized_ = false;
    capabilities_ = RendererCapabilities{};
    stats_ = RenderStats{};
    last_batch_plan_.clear();
    debug_primitives_.clear();
    debug_volumes_.clear();
    pending_scene_ = RenderSceneSnapshot{};
    pending_scene_valid_ = false;
}

RendererCapabilities Renderer::capabilities() const noexcept {
    return capabilities_;
}

void Renderer::resetStats() noexcept {
    const std::size_t frame_number = stats_.frame_number;
    stats_ = RenderStats{};
    stats_.frame_number = frame_number;
    stats_.initialized = initialized_;
    stats_.headless = capabilities_.headless;
    stats_.instancing_used = false;
}

bool Renderer::beginFrame(const float delta_seconds) noexcept {
    if (!initialized_ || frame_active_) {
        return false;
    }
    const float safe_delta = finite(delta_seconds) && delta_seconds >= 0.0F
                                 ? delta_seconds
                                 : kDefaultDelta;
    ++stats_.frame_number;
    resetStats();
    stats_.delta_seconds = safe_delta;
    frame_active_ = true;
    debug_primitives_.clear();
    last_batch_plan_.clear();
    return true;
}

bool Renderer::endFrame() noexcept {
    if (!initialized_ || !frame_active_) {
        return false;
    }
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (gpu_active_ && pending_scene_valid_) {
        detail::render_gl_renderer(static_cast<detail::GlRendererState*>(gl_state_), pending_scene_,
                                   debug_primitives_, debug_volumes_, camera_, pending_scene_.simulation_time);
    }
    if (!gpu_active_) {
        bgfx::touch(0U);
        bgfx::frame();
    }
#endif
    frame_active_ = false;
    return true;
}

bool Renderer::submitScene(const RenderSceneSnapshot& scene) noexcept {
    if (!initialized_) {
        return false;
    }

    try {
        stats_.balls_submitted = scene.balls.size();
        stats_.boxes_submitted = scene.boxes.size();
        stats_.static_meshes_submitted = scene.static_meshes.size();

        last_batch_plan_ = planBatches(InstanceKind::Balls, scene.balls.size(),
                                       capabilities_.instancing,
                                       options_.max_instances_per_batch);
        BatchPlan box_plan = planBatches(InstanceKind::Boxes, scene.boxes.size(),
                                         capabilities_.instancing,
                                         options_.max_instances_per_batch);
        last_batch_plan_.insert(last_batch_plan_.end(), box_plan.begin(), box_plan.end());

        stats_.instance_batches = last_batch_plan_.size();
        for (const InstanceBatchPlan& plan : last_batch_plan_) {
            if (plan.instanced) {
#if defined(MRM_UI_RENDER_REAL_DEPS)
                bgfx::InstanceDataBuffer instance_buffer{};
                bgfx::allocInstanceDataBuffer(&instance_buffer,
                                               static_cast<std::uint32_t>(plan.instance_count),
                                               static_cast<std::uint16_t>(sizeof(PackedInstance)));
                if (instance_buffer.data != nullptr) {
                    auto* packed = reinterpret_cast<PackedInstance*>(instance_buffer.data);
                    for (std::size_t index = 0U; index < plan.instance_count; ++index) {
                        const std::size_t source_index = plan.first_instance + index;
                        if (plan.kind == InstanceKind::Balls && source_index < scene.balls.size()) {
                            packInstance(packed[index], scene.balls[source_index]);
                        } else if (plan.kind == InstanceKind::Boxes && source_index < scene.boxes.size()) {
                            packInstance(packed[index], scene.boxes[source_index]);
                        }
                    }
                    bgfx::setInstanceDataBuffer(&instance_buffer);
                }
#endif
                stats_.instanced_instances += plan.instance_count;
                ++stats_.draw_calls;
                stats_.instancing_used = true;
            } else {
                stats_.fallback_instance_draws += plan.draw_count;
                stats_.draw_calls += plan.draw_count;
            }
        }
        stats_.draw_calls += scene.static_meshes.size();

        pending_scene_ = scene;
        pending_scene_valid_ = true;

        for (const DebugLine& line : scene.debug_lines) {
            submitDebugLine(line);
        }
        stats_.debug_primitives_submitted = debug_primitives_.size();
        if (!debug_primitives_.empty()) {
            ++stats_.draw_calls;
        }
        return true;
    } catch (...) {
        // A render submission is allowed to fail cleanly under memory
        // pressure; it must not take down a headless editor/test process.
        return false;
    }
}

void Renderer::clearDebugPrimitives() noexcept {
    debug_primitives_.clear();
    debug_volumes_.clear();
    stats_.debug_primitives_submitted = 0U;
}

void Renderer::submitDebugLine(const DebugLine& line) noexcept {
    if (!finite(line.from) || !finite(line.to) || !finite(line.width) || line.width <= 0.0F) {
        return;
    }
    try {
        debug_primitives_.push_back(line);
    } catch (...) {
        // Debug geometry is optional and should never make a frame fail.
    }
}

void Renderer::submitDebugGrid(const GridOptions& options) noexcept {
    if (!finite(options.half_extent) || !finite(options.spacing) ||
        options.half_extent < 0.0F || options.spacing <= 0.0F) {
        return;
    }
    const double raw_steps = std::ceil(static_cast<double>(options.half_extent) /
                                       static_cast<double>(options.spacing));
    const std::size_t steps = raw_steps >= static_cast<double>(kMaximumDebugGridSteps)
                                  ? kMaximumDebugGridSteps
                                  : static_cast<std::size_t>(raw_steps);
    for (std::size_t index = 0U; index <= steps; ++index) {
        const float offset = static_cast<float>(index) * options.spacing;
        const ColorRgba color_value = gridColor(index, options);
        for (const float signed_offset : {offset, -offset}) {
            if (index == 0U && signed_offset < 0.0F) {
                continue;
            }
            submitDebugLine(DebugLine{{-options.half_extent, 0.0F, signed_offset},
                                      {options.half_extent, 0.0F, signed_offset},
                                      color_value, 1.0F});
            submitDebugLine(DebugLine{{signed_offset, 0.0F, -options.half_extent},
                                      {signed_offset, 0.0F, options.half_extent},
                                      color_value, 1.0F});
        }
    }
    stats_.debug_primitives_submitted = debug_primitives_.size();
}

void Renderer::submitDebugAxes(const float length) noexcept {
    if (!finite(length) || length <= 0.0F) {
        return;
    }
    submitDebugLine(DebugLine{{0.0F, 0.0F, 0.0F}, {length, 0.0F, 0.0F}, theme::gizmo::axis_x, 2.0F});
    submitDebugLine(DebugLine{{0.0F, 0.0F, 0.0F}, {0.0F, length, 0.0F}, theme::gizmo::axis_y, 2.0F});
    submitDebugLine(DebugLine{{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, length}, theme::gizmo::axis_z, 2.0F});
    stats_.debug_primitives_submitted = debug_primitives_.size();
}

void Renderer::submitDebugGizmo(const GizmoSpec& spec) noexcept {
    if (!finite(spec.center) || !finite(spec.radius) || spec.radius <= 0.0F) {
        return;
    }
    const std::uint32_t segment_count = std::max(spec.segments, 3U);
    const ColorRgba color_value = gizmoColor(spec.kind);
    const float tau = 6.28318530717958647692F;
    for (std::uint32_t index = 0U; index < segment_count; ++index) {
        const float a0 = tau * static_cast<float>(index) / static_cast<float>(segment_count);
        const float a1 = tau * static_cast<float>(index + 1U) / static_cast<float>(segment_count);
        submitDebugLine(DebugLine{{spec.center.x + std::cos(a0) * spec.radius,
                                   spec.center.y,
                                   spec.center.z + std::sin(a0) * spec.radius},
                                  {spec.center.x + std::cos(a1) * spec.radius,
                                   spec.center.y,
                                   spec.center.z + std::sin(a1) * spec.radius},
                                  color_value, 2.0F});
    }
    stats_.debug_primitives_submitted = debug_primitives_.size();
}

void Renderer::submitDebugTrigger(const DebugVolume& volume) noexcept {
    ColorRgba color_value = volume.color;
    if (color_value.a <= 0.0F) {
        color_value = theme::kTriggerColor;
        color_value.a = 0.75F;
    }
    if (!finite(volume.center) || !finite(volume.half_extents) || volume.half_extents.x < 0.0F ||
        volume.half_extents.y < 0.0F || volume.half_extents.z < 0.0F) {
        return;
    }
    addBoxEdges(debug_primitives_, volume, color_value);
    try {
        debug_volumes_.push_back(DebugVolume{volume.center, volume.half_extents, color_value});
    } catch (...) {
        // Transparent volume geometry is optional under memory pressure.
    }
    stats_.debug_primitives_submitted = debug_primitives_.size();
}

void Renderer::submitDebugKiller(const DebugVolume& volume) noexcept {
    ColorRgba color_value = volume.color;
    if (color_value.a <= 0.0F) {
        color_value = theme::kKillerColor;
        color_value.a = 0.85F;
    }
    if (!finite(volume.center) || !finite(volume.half_extents) || volume.half_extents.x < 0.0F ||
        volume.half_extents.y < 0.0F || volume.half_extents.z < 0.0F) {
        return;
    }
    addBoxEdges(debug_primitives_, volume, color_value);
    try {
        debug_volumes_.push_back(DebugVolume{volume.center, volume.half_extents, color_value});
    } catch (...) {
        // Transparent volume geometry is optional under memory pressure.
    }
    stats_.debug_primitives_submitted = debug_primitives_.size();
}

void Renderer::set_camera(const OrbitCameraState& camera) noexcept
{
    if (std::isfinite(camera.yaw) && std::isfinite(camera.pitch) &&
        std::isfinite(camera.distance) && camera.distance > 0.1F &&
        finite(camera.target) && finite(camera.pan)) {
        camera_ = camera;
        camera_.pitch = std::clamp(camera_.pitch, -1.45F, 1.45F);
        camera_.distance = std::clamp(camera_.distance, 1.0F, 500.0F);
    }
}

BatchPlan Renderer::planBatches(const InstanceKind kind,
                               const std::size_t instance_count,
                               const bool instancing_available,
                               std::size_t max_instances_per_batch) {
    BatchPlan result;
    if (instance_count == 0U) {
        return result;
    }
    if (max_instances_per_batch == 0U) {
        max_instances_per_batch = 1U;
    }

    if (!instancing_available) {
        result.push_back(InstanceBatchPlan{kind, 0U, instance_count, false, instance_count});
        return result;
    }

    std::size_t first = 0U;
    while (first < instance_count) {
        const std::size_t count = std::min(max_instances_per_batch, instance_count - first);
        result.push_back(InstanceBatchPlan{kind, first, count, true, 1U});
        first += count;
    }
    return result;
}

} // namespace mrm::ui_render
