cmake_minimum_required(VERSION 3.20)

if(TARGET mrm::ir_io AND TARGET mrm::physics_sim)
    add_executable(mrm_golden_tests
        golden_tests.cpp
    )
    target_link_libraries(mrm_golden_tests
        PRIVATE
            mrm::ir_io
            mrm::physics_sim
    )
    target_compile_definitions(mrm_golden_tests
        PRIVATE
            MRM_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/assets/samples"
    )
    if(MSVC)
        target_compile_options(mrm_golden_tests PRIVATE /fp:precise /W4)
    else()
        target_compile_options(mrm_golden_tests PRIVATE -ffp-contract=off -Wall -Wextra)
    endif()
    add_test(NAME mrm_golden_tests COMMAND mrm_golden_tests)
endif()
