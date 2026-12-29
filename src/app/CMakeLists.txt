add_library(mrm_app_core STATIC
    src/SceneSession.cpp
    src/PreviewRenderer.cpp
)
add_library(mrm::app_core ALIAS mrm_app_core)

target_include_directories(mrm_app_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(mrm_app_core
    PUBLIC
        mrm::ir_io
        mrm::physics_sim
)
target_compile_definitions(mrm_app_core PUBLIC MRM_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/assets/samples")
if(TARGET mrm::ui_render)
    target_link_libraries(mrm_app_core PUBLIC mrm::ui_render)
    target_compile_definitions(mrm_app_core PUBLIC MRM_HAS_UI_RENDER=1)
endif()
if(TARGET mrm_warnings)
    target_link_libraries(mrm_app_core PRIVATE mrm_warnings)
endif()

add_executable(mrm src/main.cpp)
target_link_libraries(mrm PRIVATE mrm::app_core)
if(TARGET mrm::ui_render)
    target_link_libraries(mrm PRIVATE mrm::ui_render)
    target_compile_definitions(mrm PRIVATE MRM_HAS_UI_RENDER=1)
endif()
if(TARGET mrm_warnings)
    target_link_libraries(mrm PRIVATE mrm_warnings)
endif()

if(BUILD_TESTING)
    add_executable(mrm_app_tests tests/app_tests.cpp)
    target_link_libraries(mrm_app_tests PRIVATE mrm::app_core)
    if(TARGET mrm_warnings)
        target_link_libraries(mrm_app_tests PRIVATE mrm_warnings)
    endif()
    add_test(NAME mrm_app_tests COMMAND mrm_app_tests)
endif()
