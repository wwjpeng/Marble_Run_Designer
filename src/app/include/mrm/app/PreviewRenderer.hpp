#pragma once

#include "mrm/app/SceneSession.hpp"

#ifdef MRM_HAS_UI_RENDER
#include "mrm/ui_render/SceneTypes.hpp"
#endif

#include <cstdint>
#include <filesystem>

namespace mrm::app {

#ifdef MRM_HAS_UI_RENDER
ui_render::RenderSceneSnapshot build_render_snapshot(const SceneSession& session);
#endif

bool render_preview_png(const std::filesystem::path& out_path,
                        const SceneSession& session,
                        uint32_t width = 1280,
                        uint32_t height = 720);

} // namespace mrm::app
