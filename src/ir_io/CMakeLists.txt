add_library(mrm_ir_io STATIC
    src/types.cpp
    src/json_ir.cpp
    src/legacy_parser.cpp
    src/mesh_io.cpp
)
add_library(mrm::ir_io ALIAS mrm_ir_io)

target_include_directories(mrm_ir_io
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(mrm_ir_io PUBLIC cxx_std_20)
if(TARGET mrm_warnings)
    target_link_libraries(mrm_ir_io PRIVATE mrm_warnings)
endif()

if(BUILD_TESTING)
    add_executable(mrm_ir_io_tests
        tests/ir_io_tests.cpp
    )
    target_link_libraries(mrm_ir_io_tests PRIVATE mrm::ir_io)
    target_compile_definitions(mrm_ir_io_tests PRIVATE MRM_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/assets/samples")
    if(TARGET mrm_warnings)
        target_link_libraries(mrm_ir_io_tests PRIVATE mrm_warnings)
    endif()
    add_test(NAME mrm_ir_io_tests COMMAND mrm_ir_io_tests)
endif()
