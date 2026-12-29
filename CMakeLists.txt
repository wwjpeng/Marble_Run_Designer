cmake_minimum_required(VERSION 3.20)

project(MarbleRunMaker
    VERSION 0.1.0
    DESCRIPTION "Marble Run Maker (MRM) - Cross-Platform C++20 3D Physics & Track Builder"
    LANGUAGES CXX C
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Export compile commands for tooling
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Enable testing across all subprojects
include(CTest)
enable_testing()

# Deterministic floating-point flags (INV-08 / Physics Contract #13)
# Forbid -ffast-math / /fp:fast; enforce -ffp-contract=off (GCC/Clang) or /fp:precise (MSVC)
if(MSVC)
    add_compile_options(/fp:precise)
else()
    add_compile_options(-ffp-contract=off)
endif()

# Project-local warning flags (not applied globally to FetchContent dependencies)
add_library(mrm_warnings INTERFACE)
if(MSVC)
    target_compile_options(mrm_warnings INTERFACE /W4)
else()
    target_compile_options(mrm_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

option(MRM_ENABLE_IR_IO "Build mrm_ir_io" ON)
option(MRM_ENABLE_PHYSICS "Build mrm_physics_sim" ON)
option(MRM_ENABLE_UI_RENDER "Build mrm_ui_render" ON)

# Subprojects (conditional so isolated Wave 1/2 builds work cleanly)
if(MRM_ENABLE_IR_IO AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ir_io/CMakeLists.txt")
    add_subdirectory(src/ir_io)
endif()

if(MRM_ENABLE_PHYSICS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/physics_sim/CMakeLists.txt")
    add_subdirectory(src/physics_sim)
endif()

if(MRM_ENABLE_UI_RENDER AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui_render/CMakeLists.txt")
    add_subdirectory(src/ui_render)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/CMakeLists.txt")
    add_subdirectory(src/app)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/CMakeLists.txt")
    add_subdirectory(benchmarks)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/CMakeLists.txt")
    add_subdirectory(tests/golden)
endif()

# Install rules
if(TARGET mrm)
    install(TARGETS mrm RUNTIME DESTINATION bin)
endif()
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/samples" DESTINATION share/mrm/assets)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tools/blender_bridge" DESTINATION share/mrm/tools)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/mrm)
