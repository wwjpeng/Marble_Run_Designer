#pragma once

#include "mrm/ir_io/limits.hpp"
#include "mrm/physics/ContraptionVM.hpp"
#include "mrm/physics/PhysicsWorld.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/resource.h>
#elif defined(__linux__) || defined(__unix__)
#include <sys/resource.h>
#endif

namespace mrm::bench {

struct LatencyStats {
    double min_ms{0.0};
    double mean_ms{0.0};
    double p50_ms{0.0};
    double p95_ms{0.0};
    double p99_ms{0.0};
    double max_ms{0.0};
    double equiv_fps{0.0};
};

inline LatencyStats summarize_latency(std::vector<double> samples_ms) {
    LatencyStats result;
    if (samples_ms.empty()) return result;
    std::sort(samples_ms.begin(), samples_ms.end());
    const auto percentile = [&samples_ms](double p) {
        const double index = p * static_cast<double>(samples_ms.size() - 1U);
        const auto lo = static_cast<std::size_t>(index);
        const auto hi = std::min(lo + 1U, samples_ms.size() - 1U);
        const double fraction = index - static_cast<double>(lo);
        return samples_ms[lo] * (1.0 - fraction) + samples_ms[hi] * fraction;
    };
    result.min_ms = samples_ms.front();
    result.mean_ms = std::accumulate(samples_ms.begin(), samples_ms.end(), 0.0) /
                     static_cast<double>(samples_ms.size());
    result.p50_ms = percentile(0.50);
    result.p95_ms = percentile(0.95);
    result.p99_ms = percentile(0.99);
    result.max_ms = samples_ms.back();
    result.equiv_fps = result.mean_ms > 0.0 ? 1000.0 / result.mean_ms : 0.0;
    return result;
}

struct MemoryStats {
    std::uint64_t rss_mb{0};
    std::uint64_t hwm_mb{0};
};

inline std::uint64_t kb_to_mb(std::uint64_t kb) noexcept { return (kb + 1023U) / 1024U; }
inline std::uint64_t bytes_to_mb(std::uint64_t bytes) noexcept {
    return (bytes + (1024ULL * 1024ULL - 1ULL)) / (1024ULL * 1024ULL);
}

inline MemoryStats read_memory_stats() {
    MemoryStats stats;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        stats.rss_mb = bytes_to_mb(static_cast<std::uint64_t>(pmc.WorkingSetSize));
        stats.hwm_mb = bytes_to_mb(static_cast<std::uint64_t>(pmc.PeakWorkingSetSize));
    }
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                  reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) {
        stats.rss_mb = bytes_to_mb(static_cast<std::uint64_t>(info.resident_size));
        stats.hwm_mb = bytes_to_mb(static_cast<std::uint64_t>(info.resident_size_max));
    }
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) == 0 && usage.ru_maxrss > 0) {
        // On macOS, ru_maxrss is reported in bytes (not kilobytes).
        stats.hwm_mb = std::max(stats.hwm_mb, bytes_to_mb(static_cast<std::uint64_t>(usage.ru_maxrss)));
    }
#elif defined(__linux__)
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        const bool is_rss = line.rfind("VmRSS:", 0U) == 0U;
        const bool is_hwm = line.rfind("VmHWM:", 0U) == 0U;
        if (!is_rss && !is_hwm) continue;
        std::istringstream parsed(line.substr(6U));
        std::uint64_t value = 0U;
        if (!(parsed >> value)) continue;
        if (is_rss) stats.rss_mb = kb_to_mb(value);
        if (is_hwm) stats.hwm_mb = kb_to_mb(value);
    }
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) == 0 && usage.ru_maxrss > 0) {
        stats.hwm_mb = std::max(stats.hwm_mb, kb_to_mb(static_cast<std::uint64_t>(usage.ru_maxrss)));
    }
#elif defined(__unix__)
    struct rusage usage {};
    if (getrusage(RUSAGE_SELF, &usage) == 0 && usage.ru_maxrss > 0) {
        stats.hwm_mb = kb_to_mb(static_cast<std::uint64_t>(usage.ru_maxrss));
    }
#endif
    return stats;
}

inline bool finite_snapshot(const physics::SimulationSnapshot& snapshot) noexcept {
    for (const auto& body : snapshot.bodies) {
        const auto finite = [](float value) { return std::isfinite(value); };
        if (!finite(body.pos.x) || !finite(body.pos.y) || !finite(body.pos.z) ||
            !finite(body.rot.x) || !finite(body.rot.y) || !finite(body.rot.z) || !finite(body.rot.w) ||
            !finite(body.scale.x) || !finite(body.scale.y) || !finite(body.scale.z)) {
            return false;
        }
    }
    return true;
}

inline bool finite_value(float value) noexcept { return std::isfinite(value); }

struct CliOptions {
    bool quick{false};
    std::filesystem::path report_dir{};
};

inline bool parse_size(std::string_view text, std::size_t& value) noexcept {
    const char* first = text.data();
    const char* last = first + text.size();
    const auto parsed = std::from_chars(first, last, value);
    return parsed.ec == std::errc{} && parsed.ptr == last;
}

inline std::optional<CliOptions> parse_cli(int argc, char** argv, std::string& error) {
    CliOptions options;
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (arg == "--quick") {
            options.quick = true;
        } else if (arg == "--report-dir") {
            if (index + 1 >= argc) {
                error = "--report-dir requires a directory";
                return std::nullopt;
            }
            options.report_dir = argv[++index];
        } else if (arg == "--help") {
            error = "help";
            return std::nullopt;
        } else {
            error = "unknown option: " + std::string(arg);
            return std::nullopt;
        }
    }
    return options;
}

struct SuiteResult {
    std::string name;
    bool passed{true};
    std::string summary;
    std::map<std::string, std::string> metrics;
    std::vector<std::string> notes;
};

inline void metric(SuiteResult& result, std::string key, std::string value) {
    result.metrics.emplace(std::move(key), std::move(value));
}

template <typename T>
inline void metric_number(SuiteResult& result, std::string key, T value) {
    std::ostringstream stream;
    stream << std::setprecision(10) << value;
    metric(result, std::move(key), stream.str());
}

inline void add_latency_metrics(SuiteResult& result, std::string prefix, const LatencyStats& stats) {
    metric_number(result, prefix + ".min_ms", stats.min_ms);
    metric_number(result, prefix + ".mean_ms", stats.mean_ms);
    metric_number(result, prefix + ".p50_ms", stats.p50_ms);
    metric_number(result, prefix + ".p95_ms", stats.p95_ms);
    metric_number(result, prefix + ".p99_ms", stats.p99_ms);
    metric_number(result, prefix + ".max_ms", stats.max_ms);
    metric_number(result, prefix + ".equiv_fps", stats.equiv_fps);
}

struct BenchContext {
    bool quick{false};
    std::filesystem::path samples_dir;
    physics::PhysicsWorld& world;
    physics::ContraptionVM& vm;
};

SuiteResult run_suite1(const BenchContext& context);
SuiteResult run_suite2(const BenchContext& context);
SuiteResult run_suite3(const BenchContext& context);
SuiteResult run_suite4(const BenchContext& context);
SuiteResult run_suite5(const BenchContext& context);
SuiteResult run_suite6(const BenchContext& context);
SuiteResult run_suite7(const BenchContext& context);

inline std::string json_escape(std::string_view text) {
    std::string result;
    result.reserve(text.size() + 8U);
    for (const char character : text) {
        switch (character) {
        case '\\': result += "\\\\"; break;
        case '"': result += "\\\""; break;
        case '\n': result += "\\n"; break;
        case '\r': result += "\\r"; break;
        case '\t': result += "\\t"; break;
        default: result.push_back(character); break;
        }
    }
    return result;
}

inline bool write_reports(const std::filesystem::path& directory,
                         const std::vector<SuiteResult>& results) {
    if (directory.empty()) return true;
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return false;

    std::ofstream markdown(directory / "stress_benchmark_report.md");
    std::ofstream json(directory / "stress_benchmark_report.json");
    if (!markdown || !json) return false;

    markdown << "# MRM Wave 4 Stress Benchmark Report\n\n";
    markdown << "| Suite | Status | Summary |\n|---|---|---|\n";
    for (const auto& result : results) {
        markdown << "| " << result.name << " | " << (result.passed ? "PASS" : "FAIL")
                 << " | " << result.summary << " |\n";
    }
    markdown << "\n## Quantitative metrics\n\n";
    for (const auto& result : results) {
        markdown << "### " << result.name << "\n\n";
        markdown << "- status: " << (result.passed ? "PASS" : "FAIL") << "\n";
        for (const auto& [key, value] : result.metrics) markdown << "- " << key << ": " << value << "\n";
        for (const auto& note : result.notes) markdown << "- note: " << note << "\n";
        markdown << "\n";
    }

    json << "{\n  \"suite_count\": " << results.size() << ",\n  \"suites\": [\n";
    for (std::size_t i = 0; i < results.size(); ++i) {
        const auto& result = results[i];
        json << "    {\n      \"name\": \"" << json_escape(result.name)
             << "\",\n      \"passed\": " << (result.passed ? "true" : "false")
             << ",\n      \"summary\": \"" << json_escape(result.summary) << "\",\n      \"metrics\": {";
        std::size_t metric_index = 0;
        for (const auto& [key, value] : result.metrics) {
            json << (metric_index++ == 0U ? "\n" : ",\n")
                 << "        \"" << json_escape(key) << "\": \"" << json_escape(value) << "\"";
        }
        if (!result.metrics.empty()) json << '\n' << "      ";
        json << "},\n      \"notes\": [";
        for (std::size_t note_index = 0; note_index < result.notes.size(); ++note_index) {
            if (note_index != 0U) json << ", ";
            json << "\"" << json_escape(result.notes[note_index]) << "\"";
        }
        json << "]\n    }" << (i + 1U == results.size() ? "\n" : ",\n");
    }
    json << "  ]\n}\n";
    return static_cast<bool>(markdown) && static_cast<bool>(json);
}

} // namespace mrm::bench
