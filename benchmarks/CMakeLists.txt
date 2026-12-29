cmake_minimum_required(VERSION 3.20)

if(TARGET mrm::ir_io AND TARGET mrm::physics_sim AND TARGET mrm::ui_render)
    add_executable(mrm_stress_benchmarks
        main.cpp
        suite1_throughput_pile.cpp
        suite2_ccd_tunneling.cpp
        suite3_spiral_lifter.cpp
        suite4_event_storm_rekindle.cpp
        suite5_adversarial_fuzz.cpp
        suite6_ui_render_throughput.cpp
        suite7_determinism.cpp
    )

    target_compile_features(mrm_stress_benchmarks PRIVATE cxx_std_20)
    target_compile_definitions(mrm_stress_benchmarks PRIVATE
        MRM_SAMPLES_DIR="${CMAKE_SOURCE_DIR}/assets/samples"
    )
    if(MSVC)
        target_compile_options(mrm_stress_benchmarks PRIVATE /fp:precise)
    else()
        target_compile_options(mrm_stress_benchmarks PRIVATE -ffp-contract=off)
    endif()

    target_link_libraries(mrm_stress_benchmarks PRIVATE
        mrm::ir_io
        mrm::physics_sim
        mrm::ui_render
    )
    if(TARGET mrm_warnings)
        target_link_libraries(mrm_stress_benchmarks PRIVATE mrm_warnings)
    endif()
    if(WIN32)
        target_link_libraries(mrm_stress_benchmarks PRIVATE psapi)
    endif()

    if(BUILD_TESTING)
        add_test(NAME mrm_stress_benchmarks
                 COMMAND mrm_stress_benchmarks --quick)
    endif()
endif()
