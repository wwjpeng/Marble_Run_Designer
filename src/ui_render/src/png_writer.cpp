#include "png_writer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#if defined(MRM_UI_RENDER_REAL_DEPS)
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#endif

namespace mrm::ui_render::detail {
namespace {
std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept
{
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1U) ^ (0xEDB88320U & (-(crc & 1U)));
    }
    return ~crc;
}

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    out.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(value & 0xFFU));
}

void chunk(std::vector<std::uint8_t>& png, const char type[4], const std::vector<std::uint8_t>& data)
{
    append_u32(png, static_cast<std::uint32_t>(data.size()));
    const std::size_t start = png.size();
    png.insert(png.end(), type, type + 4); png.insert(png.end(), data.begin(), data.end());
    append_u32(png, crc32(png.data() + start, png.size() - start));
}
}

bool write_current_framebuffer_png(void* window, std::string_view path, bool read_front) noexcept
{
#if !defined(MRM_UI_RENDER_REAL_DEPS)
    (void)window; (void)path; return false;
#else
    if (window == nullptr || path.empty() || SDL_GL_GetCurrentContext() == nullptr) return false;
    int width = 0; int height = 0;
    if (!SDL_GetWindowSizeInPixels(static_cast<SDL_Window*>(window), &width, &height) || width <= 0 || height <= 0) return false;
    using ReadPixels = void (*)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*);
    const auto read_pixels = reinterpret_cast<ReadPixels>(SDL_GL_GetProcAddress("glReadPixels"));
    if (read_pixels == nullptr) return false;
    using ReadBuffer = void (*)(GLenum);
    const auto read_buffer = reinterpret_cast<ReadBuffer>(SDL_GL_GetProcAddress("glReadBuffer"));
    const std::size_t pixel_bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U;
    std::vector<std::uint8_t> pixels(pixel_bytes);
    if (read_buffer != nullptr) read_buffer(read_front ? GL_FRONT : GL_BACK);
    read_pixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    // SDL/OpenGL drivers are allowed to leave alpha undefined for the default
    // framebuffer. PNG captures are presentation images, so make them opaque.
    for (std::size_t i = 3U; i < pixels.size(); i += 4U) pixels[i] = 255U;
    std::vector<std::uint8_t> scanlines;
    scanlines.reserve((static_cast<std::size_t>(width) * 4U + 1U) * static_cast<std::size_t>(height));
    for (int row = height - 1; row >= 0; --row) {
        scanlines.push_back(0U);
        const auto* begin = pixels.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(width) * 4U;
        scanlines.insert(scanlines.end(), begin, begin + static_cast<std::size_t>(width) * 4U);
    }
    std::vector<std::uint8_t> zlib{0x78U, 0x01U};
    std::uint32_t adler_a = 1U; std::uint32_t adler_b = 0U;
    for (std::size_t offset = 0; offset < scanlines.size();) {
        const std::size_t count = std::min<std::size_t>(65535U, scanlines.size() - offset);
        const bool final_block = offset + count == scanlines.size();
        zlib.push_back(final_block ? 1U : 0U);
        const std::uint16_t length = static_cast<std::uint16_t>(count);
        zlib.push_back(static_cast<std::uint8_t>(length & 0xFFU)); zlib.push_back(static_cast<std::uint8_t>(length >> 8U));
        const std::uint16_t inverse = static_cast<std::uint16_t>(~length);
        zlib.push_back(static_cast<std::uint8_t>(inverse & 0xFFU)); zlib.push_back(static_cast<std::uint8_t>(inverse >> 8U));
        for (std::size_t i = 0; i < count; ++i) { const std::uint32_t v = scanlines[offset + i]; adler_a = (adler_a + v) % 65521U; adler_b = (adler_b + adler_a) % 65521U; zlib.push_back(static_cast<std::uint8_t>(v)); }
        offset += count;
    }
    const std::uint32_t adler = (adler_b << 16U) | adler_a; append_u32(zlib, adler);
    std::vector<std::uint8_t> png{137U,80U,78U,71U,13U,10U,26U,10U};
    std::vector<std::uint8_t> header; append_u32(header, static_cast<std::uint32_t>(width)); append_u32(header, static_cast<std::uint32_t>(height)); header.insert(header.end(), {8U, 6U, 0U, 0U, 0U}); chunk(png, "IHDR", header); chunk(png, "IDAT", zlib); chunk(png, "IEND", {});
    std::ofstream output(std::string(path), std::ios::binary); if (!output) return false; output.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size())); return output.good();
#endif
}
} // namespace mrm::ui_render::detail
