cmake_minimum_required(VERSION 3.20)
project(mrm_physics_sim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# Jolt Physics options (ADR-002, INV-08)
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)

if(NOT TARGET Jolt)
    FetchContent_Declare(
        JoltPhysics
        GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
        GIT_TAG v5.2.0
        SOURCE_SUBDIR Build
    )
    FetchContent_MakeAvailable(JoltPhysics)
endif()

set(VHACD_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/vhacd_inc")
set(VHACD_HEADER "${VHACD_INCLUDE_DIR}/VHACD.h")
set(VHACD_NEED_DOWNLOAD TRUE)
if(EXISTS "${VHACD_HEADER}")
    file(SIZE "${VHACD_HEADER}" VHACD_SIZE)
    if(VHACD_SIZE GREATER 10000)
        set(VHACD_NEED_DOWNLOAD FALSE)
    else()
        file(REMOVE "${VHACD_HEADER}")
    endif()
endif()
if(VHACD_NEED_DOWNLOAD)
    file(MAKE_DIRECTORY "${VHACD_INCLUDE_DIR}")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/kmammou/v-hacd/v4.1.0/include/VHACD.h"
        "${VHACD_HEADER}"
        EXPECTED_HASH SHA256=02314c575909d656dc67d6e3c38cefc49c4403e8ca1dcb0ab4b05800cee61e1c
        STATUS VHACD_DL_STATUS
    )
    list(GET VHACD_DL_STATUS 0 VHACD_DL_CODE)
    if(NOT VHACD_DL_CODE EQUAL 0)
        file(REMOVE "${VHACD_HEADER}")
        message(FATAL_ERROR "Failed to download VHACD.h: ${VHACD_DL_STATUS}")
    endif()
endif()

add_library(mrm_physics_sim STATIC
    src/GeometryCompiler.cpp
    src/PhysicsWorld.cpp
    src/ContraptionVM.cpp
    src/GeneratorsAndLifters.cpp
)
add_library(mrm::physics_sim ALIAS mrm_physics_sim)

target_include_directories(mrm_physics_sim
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        SYSTEM ${VHACD_INCLUDE_DIR}
)

target_link_libraries(mrm_physics_sim
    PUBLIC
        Jolt
)

# Deterministic floating point flags (#13 Sec 2)
if(MSVC)
    target_compile_options(mrm_physics_sim PRIVATE /fp:precise /W4)
else()
    target_compile_options(mrm_physics_sim PRIVATE -ffp-contract=off -Wall -Wextra)
endif()

# Phase 0 Spike Executable
add_executable(mrm_phase0_spike
    tests/phase0_spike.cpp
)
target_link_libraries(mrm_phase0_spike PRIVATE mrm::physics_sim)
if(MSVC)
    target_compile_options(mrm_phase0_spike PRIVATE /fp:precise)
else()
    target_compile_options(mrm_phase0_spike PRIVATE -ffp-contract=off)
endif()

# Unit Tests Executable
add_executable(mrm_physics_tests
    tests/physics_tests.cpp
)
target_link_libraries(mrm_physics_tests PRIVATE mrm::physics_sim)
if(MSVC)
    target_compile_options(mrm_physics_tests PRIVATE /fp:precise)
else()
    target_compile_options(mrm_physics_tests PRIVATE -ffp-contract=off)
endif()

enable_testing()
add_test(NAME mrm_physics_tests COMMAND mrm_physics_tests)
add_test(NAME mrm_phase0_spike COMMAND mrm_phase0_spike)
