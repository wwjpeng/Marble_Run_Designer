#include "bench_common.hpp"

#include "mrm/ir_io/json_ir.hpp"
#include "mrm/ir_io/legacy_parser.hpp"
#include "mrm/ir_io/mesh_io.hpp"
#include "mrm/ir_io/types.hpp"
#include "mrm/ui_render/EditorCore.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mrm::bench {
namespace {

struct FuzzCounters {
    std::size_t total{0U};
    std::size_t rejected{0U};
    std::size_t accepted{0U};
    std::size_t exceptions{0U};
    std::size_t nonfinite{0U};
};

bool finite_vec(const ir_io::Vec3& value) noexcept { return ir_io::is_finite(value); }

bool finite_quat(const ir_io::Quat& value) noexcept { return ir_io::is_finite(value); }

bool finite_scene(const ir_io::SceneIR& scene) noexcept {
    if (!std::isfinite(scene.metadata.world_kill_y)) return false;
    for (const auto& object : scene.objects) {
        if (!finite_vec(object.position) || !finite_quat(object.rotation) ||
            !finite_vec(object.scale)) return false;
        const auto& generator = object.generator;
        if (!std::isfinite(generator.seconds_per_item) || !std::isfinite(generator.size) ||
            !finite_vec(generator.box_dimensions)) return false;
        const auto& track = object.track;
        if (!finite_vec(track.start_pos) || !finite_vec(track.finish_pos) ||
            !std::isfinite(track.start_width) || !std::isfinite(track.finish_width) ||
            !std::isfinite(track.conveyor_speed) || !std::isfinite(track.cross_section.grid_size)) {
            return false;
        }
        for (const auto& segment : track.cross_section.segments) {
            if (!std::isfinite(segment.x0) || !std::isfinite(segment.y0) ||
                !std::isfinite(segment.x1) || !std::isfinite(segment.y1)) return false;
        }
        const auto& lifter = object.lifter;
        if (!std::isfinite(lifter.width) || !std::isfinite(lifter.step_height) ||
            !std::isfinite(lifter.step_spacing) || !std::isfinite(lifter.frequency) ||
            !std::isfinite(lifter.rotation_deg) || !finite_vec(lifter.dump_direction)) return false;
        for (const auto& part : object.contraption.parts) {
            for (const auto& shape : part.shapes) {
                for (const auto& point : shape.points) if (!finite_vec(point)) return false;
            }
            for (const auto& op : part.movement) {
                if (!finite_vec(op.direction_or_axis) || !finite_vec(op.origin) ||
                    !std::isfinite(op.speed) || !std::isfinite(op.distance_or_angle) ||
                    !std::isfinite(op.pause_seconds)) return false;
            }
        }
    }
    for (const auto& camera : scene.cameras) {
        if (!finite_vec(camera.position) || !finite_quat(camera.rotation)) return false;
    }
    return true;
}

bool finite_contraption(const ir_io::ContraptionDef& def) noexcept {
    for (const auto& part : def.parts) {
        for (const auto& shape : part.shapes) {
            for (const auto& point : shape.points) if (!finite_vec(point)) return false;
        }
        for (const auto& op : part.movement) {
            if (!finite_vec(op.direction_or_axis) || !finite_vec(op.origin) ||
                !std::isfinite(op.speed) || !std::isfinite(op.distance_or_angle) ||
                !std::isfinite(op.pause_seconds)) return false;
        }
    }
    return true;
}

bool finite_profile(const ir_io::TrackProfile2D& profile) noexcept {
    if (!std::isfinite(profile.grid_size)) return false;
    for (const auto& segment : profile.segments) {
        if (!std::isfinite(segment.x0) || !std::isfinite(segment.y0) ||
            !std::isfinite(segment.x1) || !std::isfinite(segment.y1)) return false;
    }
    return true;
}

bool finite_ui_profile(const ui_render::TrackProfile& profile) noexcept {
    if (!std::isfinite(profile.grid)) return false;
    for (const auto& segment : profile.segments) {
        if (!std::isfinite(segment.x0) || !std::isfinite(segment.y0) ||
            !std::isfinite(segment.x1) || !std::isfinite(segment.y1)) return false;
    }
    return true;
}

bool finite_mesh(const ir_io::MeshData& mesh) noexcept {
    for (const auto& position : mesh.positions) if (!finite_vec(position)) return false;
    for (const auto& normal : mesh.normals) if (!finite_vec(normal)) return false;
    return std::all_of(mesh.indices.begin(), mesh.indices.end(),
                       [&mesh](std::uint32_t index) { return index < mesh.positions.size(); });
}

std::string mutate_text(std::string value, std::size_t iteration, std::mt19937& rng) {
    if (value.size() > 1024U) return value;
    switch (iteration % 7U) {
    case 0U: value.append("|;:|;:^|triggerthisname:missing|rekindlecount:5001"); break;
    case 1U: value.append("\nNaN Inf 1e309 -1e309 \\x00 $() ; rm -rf /"); break;
    case 2U: value.insert(value.begin(), static_cast<char>(rng() & 0xFFU)); break;
    case 3U: value.append(32U + (rng() % 128U), '^'); break;
    case 4U: if (!value.empty()) value[rng() % value.size()] = static_cast<char>(rng() & 0xFFU); break;
    case 5U: value.append("\n"); value.append(32U, '|'); break;
    default: value.append("\0\0\0", 3U); break;
    }
    return value;
}

std::vector<std::string> make_text_cases(const std::vector<std::string>& seeds,
                                         std::size_t count, bool oversized) {
    std::vector<std::string> cases;
    cases.reserve(count);
    std::mt19937 rng(0x4D524D35U);
    for (std::size_t index = 0U; index < count; ++index) {
        if (oversized && index == 0U) {
            cases.emplace_back(16U * 1024U * 1024U + 1024U, 'x');
            continue;
        }
        cases.push_back(mutate_text(seeds[index % seeds.size()], index, rng));
    }
    return cases;
}

std::vector<std::vector<std::uint8_t>> make_byte_cases(
    const std::vector<std::vector<std::uint8_t>>& seeds, std::size_t count, bool oversized) {
    std::vector<std::vector<std::uint8_t>> cases;
    cases.reserve(count);
    std::mt19937 rng(0x57415645U);
    for (std::size_t index = 0U; index < count; ++index) {
        if (oversized && index == 0U) {
            cases.emplace_back(16U * 1024U * 1024U + 1024U, 0xA5U);
            continue;
        }
        std::vector<std::uint8_t> value = seeds[index % seeds.size()];
        switch (index % 6U) {
        case 0U: value.insert(value.end(), {0U, 0xFFU, 0x7FU, 0x80U}); break;
        case 1U: if (!value.empty()) value[rng() % value.size()] ^= 0xFFU; break;
        case 2U: value.insert(value.begin(), {0x00U, 0x00U, 0x00U, 0x00U}); break;
        case 3U: value.insert(value.end(), 32U, 0xFFU); break;
        case 4U: value.clear(); break;
        default: value.push_back(static_cast<std::uint8_t>(rng() & 0xFFU)); break;
        }
        cases.push_back(std::move(value));
    }
    return cases;
}

template <typename Parser, typename Validator>
void run_text_cases(const std::vector<std::string>& cases, Parser parser, Validator validator,
                    FuzzCounters& counters) {
    for (const auto& input : cases) {
        ++counters.total;
        try {
            const auto parsed = parser(input);
            if (!parsed.has_value()) {
                ++counters.rejected;
            } else {
                ++counters.accepted;
                if (!validator(*parsed)) ++counters.nonfinite;
            }
        } catch (const std::exception&) {
            ++counters.exceptions;
        } catch (...) {
            ++counters.exceptions;
        }
    }
}

template <typename Parser, typename Validator>
void run_byte_cases(const std::vector<std::vector<std::uint8_t>>& cases, Parser parser,
                    Validator validator, FuzzCounters& counters) {
    for (const auto& input : cases) {
        ++counters.total;
        try {
            const auto parsed = parser(input);
            if (!parsed.has_value()) {
                ++counters.rejected;
            } else {
                ++counters.accepted;
                if (!validator(*parsed)) ++counters.nonfinite;
            }
        } catch (const std::exception&) {
            ++counters.exceptions;
        } catch (...) {
            ++counters.exceptions;
        }
    }
}

void run_validator_cases(const std::vector<std::string>& cases, FuzzCounters& counters) {
    const ui_render::ContraptionDslValidator validator;
    for (const auto& input : cases) {
        ++counters.total;
        try {
            const auto result = validator.validate(input);
            if (result.valid) ++counters.accepted;
            else ++counters.rejected;
        } catch (const std::exception&) {
            ++counters.exceptions;
        } catch (...) {
            ++counters.exceptions;
        }
    }
}

std::vector<std::uint8_t> bytes_from_string(std::string_view value) {
    return std::vector<std::uint8_t>(value.begin(), value.end());
}

} // namespace

SuiteResult run_suite5(const BenchContext& context) {
    (void)context;
    SuiteResult result;
    result.name = "suite5_adversarial_fuzz";
    const std::size_t cases_per_parser = context.quick ? 28U : 220U;
    const bool oversized = !context.quick;
    const MemoryStats before = read_memory_stats();
    const auto started = std::chrono::steady_clock::now();
    FuzzCounters counters;

    const std::vector<std::string> legacy_seeds = {
        "beginscene|object:track;startwidth:NaN|endscene",
        "beginscene|object:track;sections:-5|endscene",
        "beginscene|object:ball;secondsperitem:0|endscene",
        "beginscene|object:track;profile:10,0,2,2,0,8,0,10,2|endscene",
        "missing endscene|object:track;name:$(id)", "beginscene\0|object:track|endscene"};
    const std::vector<std::string> dsl_seeds = {
        "contraption\nname:main\nshape:0,0,0 to 1,1,0\n",
        "contraption\nname:trigger\ntype:trigger\ntriggerthisname:missing\n",
        "contraption^name:a^name:a^rekindlecount:5001^speed:NaN^axis:0,0,0",
        "contraption\nname:bad\nshape:0,Inf,0 to 1,1,0\n",
        "contraption\nname:a\nshape:0,0,0 to 1,1,0\ntriggeredby:pink ball\n"};
    const std::vector<std::string> profile_seeds = {
        "10,0,2,2,0,8,0,10,2", "0,0,1,1", "NaN,0,1,1", "10,0,2,2,0",
        "-1,0,0,1,1e309,0,0,1", "10,"};
    const std::vector<std::string> json_seeds = {
        "{}", "[]", "{\"objects\":[{\"type\":7}]}",
        "{\"objects\":[{\"type\":\"track\",\"track\":{\"profile\":\"bad\"}}]}",
        "{\"objects\":[{\"type\":\"track\",\"track\":{\"sections\":1e300}}]}",
        "{{{{[[[[", "{\"metadata\":{\"world_kill_y\":NaN}}"};

    run_text_cases(make_text_cases(legacy_seeds, cases_per_parser, oversized),
                   [](const std::string& input) {
                       std::string error;
                       return ir_io::parse_legacy_scene(input, &error);
                   },
                   [](const ir_io::SceneIR& scene) { return finite_scene(scene); }, counters);
    run_text_cases(make_text_cases(dsl_seeds, cases_per_parser, oversized),
                   [](const std::string& input) {
                       std::string error;
                       return ir_io::parse_contraption_dsl(input, &error);
                   },
                   [](const ir_io::ContraptionDef& def) { return finite_contraption(def); }, counters);
    run_validator_cases(make_text_cases(dsl_seeds, cases_per_parser, oversized), counters);
    run_text_cases(make_text_cases(profile_seeds, cases_per_parser, oversized),
                   [](const std::string& input) { return ir_io::TrackProfile2D::parse(input); },
                   [](const ir_io::TrackProfile2D& profile) { return finite_profile(profile); }, counters);
    run_text_cases(make_text_cases(profile_seeds, cases_per_parser, oversized),
                   [](const std::string& input) {
                       std::string error;
                       return ui_render::TrackProfile::parse(input, &error);
                   },
                   [](const ui_render::TrackProfile& profile) { return finite_ui_profile(profile); }, counters);

    ir_io::SceneIR empty_scene;
    const std::vector<std::uint8_t> valid_binary = ir_io::serialize_scene_binary(empty_scene);
    const auto binary_seeds = std::vector<std::vector<std::uint8_t>>{
        valid_binary, bytes_from_string("MRMB\xFF\xFF\xFF\xFF"),
        {0x4DU, 0x52U, 0x4DU, 0x42U, 0x01U, 0x00U, 0x00U, 0x00U},
        {0xFFU, 0xFFU, 0xFFU, 0xFFU, 0x00U, 0x00U, 0x00U, 0x00U}};
    run_byte_cases(make_byte_cases(binary_seeds, cases_per_parser, oversized),
                   [](const std::vector<std::uint8_t>& input) {
                       std::string error;
                       return ir_io::deserialize_scene_binary(input.data(), input.size(), &error);
                   },
                   [](const ir_io::SceneIR& scene) { return finite_scene(scene); }, counters);
    run_text_cases(make_text_cases(json_seeds, cases_per_parser, oversized),
                   [](const std::string& input) {
                       std::string error;
                       return ir_io::deserialize_scene_json(input, &error);
                   },
                   [](const ir_io::SceneIR& scene) { return finite_scene(scene); }, counters);

    ir_io::MeshData triangle;
    triangle.positions = {{0.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}};
    triangle.normals = {{0.0F, 0.0F, 1.0F}};
    triangle.indices = {0U, 1U, 2U};
    const std::string ascii_stl = ir_io::write_stl_ascii(triangle);
    const std::vector<std::uint8_t> binary_stl = ir_io::write_stl_binary(triangle);
    const auto stl_seeds = std::vector<std::vector<std::uint8_t>>{
        bytes_from_string(ascii_stl), binary_stl, bytes_from_string("solid bad\nendsolid bad\n"),
        std::vector<std::uint8_t>(128U, 0U),
        bytes_from_string("solid nan\n facet normal NaN 0 0\n endfacet\nendsolid\n")};
    run_byte_cases(make_byte_cases(stl_seeds, cases_per_parser, oversized),
                   [](const std::vector<std::uint8_t>& input) {
                       std::string error;
                       return ir_io::read_stl(input.data(), input.size(), &error);
                   },
                   [](const ir_io::MeshData& mesh) { return finite_mesh(mesh); }, counters);

    const auto glb_seeds = std::vector<std::vector<std::uint8_t>>{
        {0x67U, 0x6CU, 0x54U, 0x46U, 0x02U, 0x00U, 0x00U, 0x00U, 0x0CU, 0x00U, 0x00U, 0x00U},
        bytes_from_string("glTF\x02\0\0\0\xF0\xFF\xFF\xFF"),
        {0x00U, 0x00U, 0x00U, 0x00U}, {}, {0x67U, 0x6CU, 0x54U, 0x46U}};
    run_byte_cases(make_byte_cases(glb_seeds, cases_per_parser, oversized),
                   [](const std::vector<std::uint8_t>& input) {
                       std::string error;
                       return ir_io::read_glb(input.data(), input.size(), &error);
                   },
                   [](const ir_io::MeshData& mesh) { return finite_mesh(mesh); }, counters);

    const auto finished = std::chrono::steady_clock::now();
    const double elapsed = std::chrono::duration<double>(finished - started).count();
    const MemoryStats after = read_memory_stats();
    const long long rss_delta = static_cast<long long>(after.rss_mb) -
                                static_cast<long long>(before.rss_mb);

    metric_number(result, "cases", counters.total);
    metric_number(result, "rejected", counters.rejected);
    metric_number(result, "accepted", counters.accepted);
    metric_number(result, "exceptions", counters.exceptions);
    metric_number(result, "nonfinite_accepted", counters.nonfinite);
    metric_number(result, "parser_entrypoint_categories", 8U);
    metric_number(result, "cases_per_parser", cases_per_parser);
    metric_number(result, "throughput_cases_per_s",
                  elapsed > 0.0 ? static_cast<double>(counters.total) / elapsed : 0.0);
    metric_number(result, "rss_delta_mb", rss_delta);
    metric_number(result, "peak_hwm_mb", after.hwm_mb);
    result.passed = counters.exceptions == 0U && counters.nonfinite == 0U;
    result.summary = result.passed ? "deterministic hostile inputs completed without exceptions or non-finite acceptance"
                                   : "fuzz safety invariant failed";
    if (context.quick) result.notes.push_back("quick mode uses deterministic reduced corpus across every parser category");
    return result;
}

} // namespace mrm::bench
