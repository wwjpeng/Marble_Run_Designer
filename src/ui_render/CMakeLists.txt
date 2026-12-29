cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(mrm_ui_render LANGUAGES CXX C)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
include(CheckIncludeFile)

# Wave 5 uses the checked-in sysroot for both feature detection and SDL's
# X11/OpenGL dependency probes.  Keep this local to the UI subproject so the
# rest of the project retains its normal host toolchain search path.
set(MRM_LOCAL_SYSROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.local_sysroot")
if(EXISTS "${MRM_LOCAL_SYSROOT}/usr/include")
    list(PREPEND CMAKE_REQUIRED_INCLUDES "${MRM_LOCAL_SYSROOT}/usr/include")
    list(PREPEND CMAKE_PREFIX_PATH "${MRM_LOCAL_SYSROOT}/usr")
    include_directories(SYSTEM "${MRM_LOCAL_SYSROOT}/usr/include")
    if(EXISTS "${MRM_LOCAL_SYSROOT}/usr/lib")
        link_directories("${MRM_LOCAL_SYSROOT}/usr/lib")
    endif()
endif()

option(MRM_UI_RENDER_FETCH_DEPS
       "Fetch and build SDL3, bgfx and Dear ImGui for the real UI backend"
       ON)

set(MRM_UI_RENDER_REAL_DEPS OFF)
set(MRM_UI_RENDER_IMGUI_DIR "")
set(MRM_UI_RENDER_BGFX_TARGET "")
set(MRM_UI_RENDER_SDL_TARGET "")

if(MRM_UI_RENDER_FETCH_DEPS)
    include(FetchContent)
    unset(MRM_HAS_X11_H CACHE)
    unset(MRM_HAS_GL_H CACHE)
    check_include_file("X11/Xlib.h" MRM_HAS_X11_H)
    check_include_file("GL/gl.h" MRM_HAS_GL_H)
    check_include_file("wayland-client.h" MRM_HAS_WAYLAND_H)
    check_include_file("vulkan/vulkan.h" MRM_HAS_VULKAN_H)

    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
    set(SDL_RENDER OFF CACHE BOOL "" FORCE)
    set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
    set(SDL_JOYSTICK OFF CACHE BOOL "" FORCE)
    set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
    set(SDL_HIDAPI OFF CACHE BOOL "" FORCE)
    set(SDL_POWER OFF CACHE BOOL "" FORCE)
    set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
    set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
    set(SDL_GPU OFF CACHE BOOL "" FORCE)
    set(SDL_DUMMYVIDEO ON CACHE BOOL "" FORCE)
    set(SDL_OFFSCREEN ON CACHE BOOL "" FORCE)
    # SDL 3.2 rejects a Unix build without X11/Wayland unless it is
    # explicitly marked as a console/headless build.  The dummy/offscreen
    # video drivers are exactly the intended CI path here.
    if(MRM_HAS_X11_H)
        set(SDL_UNIX_CONSOLE_BUILD OFF CACHE BOOL "" FORCE)
    else()
        set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
    endif()
    set(SDL_X11 ${MRM_HAS_X11_H} CACHE BOOL "" FORCE)
    set(SDL_X11_XCURSOR ON CACHE BOOL "" FORCE)
    set(SDL_X11_XINPUT ON CACHE BOOL "" FORCE)
    set(SDL_X11_XFIXES ON CACHE BOOL "" FORCE)
    set(SDL_X11_XRANDR ON CACHE BOOL "" FORCE)
    set(SDL_X11_XINERAMA ON CACHE BOOL "" FORCE)
    set(SDL_X11_XSCRNSAVER ON CACHE BOOL "" FORCE)
    set(SDL_X11_XSHAPE ON CACHE BOOL "" FORCE)
    set(SDL_WAYLAND ${MRM_HAS_WAYLAND_H} CACHE BOOL "" FORCE)
    set(SDL_OPENGL ${MRM_HAS_GL_H} CACHE BOOL "" FORCE)
    set(SDL_OPENGLES ${MRM_HAS_GL_H} CACHE BOOL "" FORCE)
    set(SDL_VULKAN ${MRM_HAS_VULKAN_H} CACHE BOOL "" FORCE)
    set(SDL_KMSDRM OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(mrm_sdl3
        URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.2.8.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(mrm_sdl3)
    if(TARGET SDL3::SDL3-static)
        set(MRM_UI_RENDER_SDL_TARGET SDL3::SDL3-static)
    elseif(TARGET SDL3-static)
        set(MRM_UI_RENDER_SDL_TARGET SDL3-static)
    endif()

    set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BGFX_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)
    set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)
    set(BGFX_WITH_WAYLAND ${MRM_HAS_WAYLAND_H} CACHE BOOL "" FORCE)
    set(BGFX_CONFIG_MULTITHREADED OFF CACHE BOOL "" FORCE)
    set(BGFX_CONFIG_VIDEO OFF CACHE BOOL "" FORCE)
    set(BGFX_LIBRARY_TYPE STATIC CACHE STRING "" FORCE)

    # bgfx.cmake assumes X11/OpenGL targets exist on Linux.  This generated
    # helper keeps its Noop-only source set buildable in minimal containers.
    set(MRM_BGFX_HEADLESS_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/mrm_bgfx_headless.cmake")
    file(WRITE "${MRM_BGFX_HEADLESS_SCRIPT}" [=[
if(NOT MRM_HAS_X11_H OR NOT MRM_HAS_GL_H)
    foreach(_mrm_bgfx_file
            renderer_gl.cpp renderer_vk.cpp renderer_d3d11.cpp renderer_d3d12.cpp
            renderer_mtl.cpp renderer_agc.cpp renderer_gnm.cpp renderer_nvn.cpp
            renderer_webgpu.cpp glcontext_egl.cpp glcontext_wgl.cpp
            video_vk.cpp video_d3d11.cpp video_d3d12.cpp video_mtl.cpp)
        set_source_files_properties("${BGFX_DIR}/src/${_mrm_bgfx_file}"
                                    PROPERTIES HEADER_FILE_ONLY ON)
    endforeach()
    if(NOT TARGET X11::X11)
        add_library(X11::X11 INTERFACE IMPORTED GLOBAL)
    endif()
    if(NOT TARGET OpenGL::GL)
        add_library(OpenGL::GL INTERFACE IMPORTED GLOBAL)
    endif()
    set(BGFX_WITH_WAYLAND OFF CACHE BOOL "" FORCE)
endif()
]=])
    set(BGFX_CMAKE_USER_SCRIPT "${MRM_BGFX_HEADLESS_SCRIPT}" CACHE STRING "" FORCE)
    # Predeclare bgfx.cmake's nested repositories so its first configure does
    # not download the complete histories of bx, bimg and bgfx.
    FetchContent_Declare(bx
        URL https://github.com/bkaradzic/bx/archive/65b866cbbfca746c6b58ed65e4ca08d1aee90e2d.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_Declare(bimg
        URL https://github.com/bkaradzic/bimg/archive/8ac8ecf85671fb4923bf8e4ca53c1af38563298a.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_Declare(bgfx
        URL https://github.com/bkaradzic/bgfx/archive/61b4c8ba29208d443000a970c15680b58a38b6e4.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_Declare(mrm_bgfx_cmake
        URL https://github.com/bkaradzic/bgfx.cmake/archive/9784f157d075413b13612c14c26d4c0893ab9f26.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(mrm_bgfx_cmake)
    if(TARGET bgfx)
        set(MRM_UI_RENDER_BGFX_TARGET bgfx)
        if(NOT MRM_HAS_X11_H OR NOT MRM_HAS_GL_H)
            target_compile_definitions(bgfx PUBLIC
                BGFX_CONFIG_RENDERER_OPENGL=0
                BGFX_CONFIG_RENDERER_OPENGLES=0
                BGFX_CONFIG_RENDERER_VULKAN=0
                BGFX_USE_EGL=0)
        endif()
    endif()

    FetchContent_Declare(mrm_imgui
        URL https://github.com/ocornut/imgui/archive/8e37352da450748cb038ea9f80b5d320be070ac2.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(mrm_imgui)
    FetchContent_GetProperties(mrm_imgui)
    if(mrm_imgui_POPULATED)
        set(MRM_UI_RENDER_IMGUI_DIR "${mrm_imgui_SOURCE_DIR}")
    endif()
    if(MRM_UI_RENDER_SDL_TARGET AND MRM_UI_RENDER_BGFX_TARGET AND
       MRM_UI_RENDER_IMGUI_DIR)
        set(MRM_UI_RENDER_REAL_DEPS ON)
    endif()
endif()

# Explicit -DMRM_UI_RENDER_FETCH_DEPS=OFF remains a dependency-free fallback.
if(NOT MRM_UI_RENDER_REAL_DEPS)
    find_package(SDL3 CONFIG QUIET)
    find_package(bgfx CONFIG QUIET)
    find_path(MRM_UI_RENDER_IMGUI_INCLUDE_DIR imgui.h)
    if(TARGET SDL3::SDL3-static)
        set(MRM_UI_RENDER_SDL_TARGET SDL3::SDL3-static)
    elseif(TARGET SDL3::SDL3)
        set(MRM_UI_RENDER_SDL_TARGET SDL3::SDL3)
    endif()
    if(TARGET bgfx::bgfx)
        set(MRM_UI_RENDER_BGFX_TARGET bgfx::bgfx)
    elseif(TARGET bgfx)
        set(MRM_UI_RENDER_BGFX_TARGET bgfx)
    endif()
    if(MRM_UI_RENDER_IMGUI_INCLUDE_DIR AND MRM_UI_RENDER_SDL_TARGET AND
       MRM_UI_RENDER_BGFX_TARGET)
        set(MRM_UI_RENDER_REAL_DEPS ON)
        set(MRM_UI_RENDER_IMGUI_DIR "${MRM_UI_RENDER_IMGUI_INCLUDE_DIR}")
    endif()
endif()

if(MRM_UI_RENDER_REAL_DEPS)
    add_library(mrm_imgui STATIC
        "${MRM_UI_RENDER_IMGUI_DIR}/imgui.cpp"
        "${MRM_UI_RENDER_IMGUI_DIR}/imgui_draw.cpp"
        "${MRM_UI_RENDER_IMGUI_DIR}/imgui_tables.cpp"
        "${MRM_UI_RENDER_IMGUI_DIR}/imgui_widgets.cpp"
        "${MRM_UI_RENDER_IMGUI_DIR}/backends/imgui_impl_sdl3.cpp"
        "${MRM_UI_RENDER_IMGUI_DIR}/backends/imgui_impl_opengl3.cpp")
    target_include_directories(mrm_imgui SYSTEM PUBLIC
        "${MRM_UI_RENDER_IMGUI_DIR}"
        "${MRM_UI_RENDER_IMGUI_DIR}/backends")
    target_link_libraries(mrm_imgui PRIVATE ${MRM_UI_RENDER_SDL_TARGET})
    target_compile_features(mrm_imgui PRIVATE cxx_std_20)
endif()

set(_mrm_ui_render_sources src/ui_app.cpp)
foreach(_sibling_source
        src/editor_core.cpp src/EditorCore.cpp src/renderer.cpp
        src/Renderer.cpp src/imgui_backend.cpp src/gl_renderer.cpp
        src/png_writer.cpp)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_sibling_source}")
        list(APPEND _mrm_ui_render_sources "${_sibling_source}")
    endif()
endforeach()

add_library(mrm_ui_render STATIC ${_mrm_ui_render_sources})
add_library(mrm::ui_render ALIAS mrm_ui_render)
target_include_directories(mrm_ui_render PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_features(mrm_ui_render PUBLIC cxx_std_20)

if(MRM_UI_RENDER_REAL_DEPS)
    target_compile_definitions(mrm_ui_render PUBLIC MRM_UI_RENDER_REAL_DEPS=1)
    target_include_directories(mrm_ui_render SYSTEM PUBLIC
        "${MRM_UI_RENDER_IMGUI_DIR}"
        "${MRM_UI_RENDER_IMGUI_DIR}/backends")
    target_link_libraries(mrm_ui_render PUBLIC mrm_imgui
        ${MRM_UI_RENDER_SDL_TARGET} ${MRM_UI_RENDER_BGFX_TARGET})
endif()

add_executable(mrm_viewer src/viewer_main.cpp)
target_link_libraries(mrm_viewer PRIVATE mrm::ui_render)
target_compile_features(mrm_viewer PRIVATE cxx_std_20)

if(BUILD_TESTING)
    add_executable(mrm_ui_tests tests/mrm_ui_tests.cpp)
    target_link_libraries(mrm_ui_tests PRIVATE mrm::ui_render)
    target_compile_features(mrm_ui_tests PRIVATE cxx_std_20)
    add_test(NAME mrm_ui_tests COMMAND mrm_ui_tests)
endif()

foreach(_mrm_target mrm_ui_render mrm_viewer mrm_ui_tests)
    if(TARGET ${_mrm_target})
        if(TARGET mrm_warnings)
            target_link_libraries(${_mrm_target} PRIVATE mrm_warnings)
        elseif(MSVC)
            target_compile_options(${_mrm_target} PRIVATE /fp:precise /W4)
        else()
            target_compile_options(${_mrm_target} PRIVATE
                -ffp-contract=off -Wall -Wextra -Wpedantic)
        endif()
    endif()
endforeach()

if(MRM_UI_RENDER_REAL_DEPS)
    target_compile_definitions(mrm_ui_render PUBLIC MRM_UI_RENDER_NATIVE_BACKEND_AVAILABLE=1)
endif()

message(STATUS "MRM UI render real dependencies: ${MRM_UI_RENDER_REAL_DEPS}")
