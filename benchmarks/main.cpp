#include "bench_common.hpp"

#include <Jolt/Jolt.h>

#include <exception>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

using mrm::bench::BenchContext;
using mrm::bench::SuiteResult;

void print_suite(const SuiteResult& result) {
    std::cout << "[" << (result.passed ? "PASS" : "FAIL") << "] " << result.name
              << " - " << result.summary << '\n';
    for (const auto& [key, value] : result.metrics) {
        std::cout << "  " << key << " = " << value << '\n';
    }
    for (const auto& note : result.notes) std::cout << "  note: " << note << '\n';
}

template <typename Function>
void run_one(const char* name, Function&& function, const BenchContext& context,
             std::vector<SuiteResult>& results) {
    try {
        results.push_back(function(context));
    } catch (const std::exception& exception) {
        SuiteResult failed;
        failed.name = name;
        failed.passed = false;
        failed.summary = "uncaught exception while running suite";
        failed.notes.push_back(exception.what());
        results.push_back(std::move(failed));
    } catch (...) {
        SuiteResult failed;
        failed.name = name;
        failed.passed = false;
        failed.summary = "unknown uncaught exception while running suite";
        results.push_back(std::move(failed));
    }
}

} // namespace

int main(int argc, char** argv) {
    std::string cli_error;
    const auto options = mrm::bench::parse_cli(argc, argv, cli_error);
    if (!options) {
        if (cli_error == "help") {
            std::cout << "Usage: mrm_stress_benchmarks [--quick] [--report-dir DIR]\n";
            return 0;
        }
        std::cerr << "error: " << cli_error << '\n';
        return 2;
    }

    mrm::physics::PhysicsWorld keepalive;
    mrm::physics::PhysicsConfig keepalive_config;
    keepalive_config.worker_threads = 1;
    keepalive_config.max_bodies = 16;
    keepalive_config.max_body_pairs = 64;
    keepalive_config.max_contact_constraints = 64;
    keepalive_config.temp_allocator_bytes = 1U * 1024U * 1024U;
    if (!keepalive.Init(keepalive_config)) {
        std::cerr << "error: failed to initialize PhysicsWorld keepalive\n";
        return 1;
    }

    mrm::physics::ContraptionVM keepalive_vm;
    JPH::ShapeRefC keepalive_shape;
    BenchContext context{options->quick, std::filesystem::path(MRM_SAMPLES_DIR), keepalive, keepalive_vm};
    std::vector<SuiteResult> results;
    results.reserve(7U);

    run_one("Suite 1 - Throughput/Pile", mrm::bench::run_suite1, context, results);
    run_one("Suite 2 - CCD/Tunneling", mrm::bench::run_suite2, context, results);
    run_one("Suite 3 - Spiral/Lifter", mrm::bench::run_suite3, context, results);
    run_one("Suite 4 - Event Storm/Rekindle", mrm::bench::run_suite4, context, results);
    run_one("Suite 5 - Adversarial Fuzz", mrm::bench::run_suite5, context, results);
    run_one("Suite 6 - UI Render Throughput", mrm::bench::run_suite6, context, results);
    run_one("Suite 7 - Determinism", mrm::bench::run_suite7, context, results);

    bool all_passed = true;
    std::cout << "MRM Wave 4 Stress Benchmark Suite\n";
    for (const auto& result : results) {
        print_suite(result);
        all_passed = all_passed && result.passed;
    }

    if (!mrm::bench::write_reports(options->report_dir, results)) {
        std::cerr << "error: failed to write benchmark reports\n";
        all_passed = false;
    }

    // All VM-owned and explicitly held ShapeRefC values are released before
    // the last PhysicsWorld shuts down Jolt's process-global state.
    keepalive_vm.Clear();
    keepalive_shape = nullptr;
    keepalive.Shutdown();
    return all_passed ? 0 : 1;
}
