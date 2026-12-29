#pragma once

#include "mrm/ui_render/SceneTypes.hpp"
#include "mrm/ui_render/Renderer.hpp"

#include <string_view>
#include <vector>

namespace mrm::ui_render::detail {

struct GlRendererState;

GlRendererState* create_gl_renderer() noexcept;
void destroy_gl_renderer(GlRendererState* state) noexcept;
bool initialize_gl_renderer(GlRendererState* state) noexcept;
void render_gl_renderer(GlRendererState* state,
                        const RenderSceneSnapshot& scene,
                        const std::vector<DebugLine>& lines,
                        const std::vector<DebugVolume>& volumes,
                        const OrbitCameraState& camera,
                        float elapsed_seconds) noexcept;
[[nodiscard]] std::string_view gl_renderer_name(const GlRendererState* state) noexcept;

} // namespace mrm::ui_render::detail
