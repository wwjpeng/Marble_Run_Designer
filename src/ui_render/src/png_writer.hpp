#pragma once

#include <string_view>

namespace mrm::ui_render::detail {

bool write_current_framebuffer_png(void* window, std::string_view path,
                                   bool read_front = false) noexcept;

} // namespace mrm::ui_render::detail
