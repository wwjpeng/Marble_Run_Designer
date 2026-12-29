#include "mrm/ui_render/Renderer.hpp"

#include <cmath>
#include <cstddef>

#if defined(MRM_UI_RENDER_REAL_DEPS)
#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_opengl3.h>
#include <imgui.h>
#endif

namespace mrm::ui_render {

ImGuiBackendAdapter::~ImGuiBackendAdapter() noexcept {
    shutdown();
}

bool ImGuiBackendAdapter::initialize(const ImGuiBackendConfig& config) noexcept {
    shutdown();
    config_ = config;
#if defined(MRM_UI_RENDER_REAL_DEPS)
    ImGuiContext* previous_ctx = ImGui::GetCurrentContext();
    ImGuiContext* ctx = ImGui::CreateContext();
    if (ctx == nullptr) {
        return false;
    }
    ImGui::SetCurrentContext(ctx);
    previous_imgui_context_ = previous_ctx;
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.BackendPlatformName = "mrm_sdl3_imgui_backend";

    unsigned char* atlas_pixels = nullptr;
    int atlas_width = 0;
    int atlas_height = 0;
    io.Fonts->GetTexDataAsRGBA32(&atlas_pixels, &atlas_width, &atlas_height);
    (void)atlas_pixels;
    (void)atlas_width;
    (void)atlas_height;

    ImGui::StyleColorsDark();
    sdl_backend_initialized_ = config.window != nullptr && config.enable_external_backend;
    if (sdl_backend_initialized_) {
        if (config.enable_opengl && config.renderer_context != nullptr) {
            sdl_backend_initialized_ = ImGui_ImplSDL3_InitForOpenGL(
                static_cast<SDL_Window*>(config.window), config.renderer_context);
            if (sdl_backend_initialized_) {
                opengl_backend_initialized_ = ImGui_ImplOpenGL3_Init("#version 330 core");
                if (!opengl_backend_initialized_) ImGui_ImplSDL3_Shutdown();
            }
        } else {
            sdl_backend_initialized_ = ImGui_ImplSDL3_InitForOther(
                static_cast<SDL_Window*>(config.window));
        }
    }
    imgui_context_ = ctx;
    initialized_ = true;
    no_op_ = config.window == nullptr || !config.enable_external_backend;
    if (previous_ctx != nullptr && no_op_) {
        ImGui::SetCurrentContext(previous_ctx);
    }
    return true;
#else
    initialized_ = true;
    no_op_ = true;
    return true;
#endif
}

void ImGuiBackendAdapter::shutdown() noexcept {
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (imgui_context_ != nullptr) {
        auto* ctx = static_cast<ImGuiContext*>(imgui_context_);
        ImGui::SetCurrentContext(ctx);
        if (sdl_backend_initialized_) {
            if (opengl_backend_initialized_) {
                ImGui_ImplOpenGL3_Shutdown();
                opengl_backend_initialized_ = false;
            }
            ImGui_ImplSDL3_Shutdown();
            sdl_backend_initialized_ = false;
        }
        ImGui::DestroyContext(ctx);
        imgui_context_ = nullptr;
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(previous_imgui_context_));
        previous_imgui_context_ = nullptr;
    }
#endif
    last_draw_lists_ = 0U;
    last_vertices_ = 0U;
    last_commands_ = 0U;
    initialized_ = false;
    no_op_ = true;
    quit_requested_ = false;
    config_ = ImGuiBackendConfig{};
}

bool ImGuiBackendAdapter::beginFrame(const float delta_seconds) noexcept {
    if (!initialized_ || !std::isfinite(delta_seconds) || delta_seconds < 0.0F) {
        return false;
    }
    if (no_op_) {
        return true;
    }
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (imgui_context_ == nullptr) {
        return false;
    }
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(imgui_context_));
    ImGuiIO& io = ImGui::GetIO();
    int width = 1280;
    int height = 720;
    if (config_.window != nullptr) {
        SDL_GetWindowSizeInPixels(static_cast<SDL_Window*>(config_.window), &width, &height);
    }
    io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    io.DeltaTime = delta_seconds > 0.0F ? delta_seconds : (1.0F / 60.0F);
    if (sdl_backend_initialized_) {
        if (opengl_backend_initialized_) ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
    }
    ImGui::NewFrame();
    return true;
#else
    return false;
#endif
}

bool ImGuiBackendAdapter::render() noexcept {
    if (!initialized_) {
        return false;
    }
    if (no_op_) {
        return true;
    }
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (imgui_context_ == nullptr) {
        return false;
    }
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(imgui_context_));
    ImGui::Render();
    const ImDrawData* draw_data = ImGui::GetDrawData();
    last_vertices_ = 0U;
    last_commands_ = 0U;
    last_draw_lists_ = draw_data != nullptr ? static_cast<std::size_t>(draw_data->CmdListsCount) : 0U;
    if (draw_data != nullptr) {
        for (int index = 0; index < draw_data->CmdListsCount; ++index) {
            const ImDrawList* list = draw_data->CmdLists[index];
            if (list != nullptr) {
                last_vertices_ += static_cast<std::size_t>(list->VtxBuffer.Size);
                last_commands_ += static_cast<std::size_t>(list->CmdBuffer.Size);
            }
        }
    }
    if (opengl_backend_initialized_ && draw_data != nullptr) {
        ImGui_ImplOpenGL3_RenderDrawData(const_cast<ImDrawData*>(draw_data));
    }
    return draw_data != nullptr && last_vertices_ != 0U && last_commands_ != 0U;
#else
    return false;
#endif
}

bool ImGuiBackendAdapter::processEvent(const void* event) noexcept
{
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if (event == nullptr) return false;
    const auto* sdl_event = static_cast<const SDL_Event*>(event);
    if (sdl_event->type == SDL_EVENT_QUIT ||
        sdl_event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        quit_requested_ = true;
    }
    if (sdl_backend_initialized_) {
        return ImGui_ImplSDL3_ProcessEvent(sdl_event);
    }
    return true;
#else
    (void)event;
    return false;
#endif
}

std::size_t ImGuiBackendAdapter::lastDrawListCount() const noexcept {
    return no_op_ ? 0U : last_draw_lists_;
}

std::size_t ImGuiBackendAdapter::lastVertexCount() const noexcept {
    return no_op_ ? 0U : last_vertices_;
}

std::size_t ImGuiBackendAdapter::lastCommandCount() const noexcept {
    return no_op_ ? 0U : last_commands_;
}

} // namespace mrm::ui_render
