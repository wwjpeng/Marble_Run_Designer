#include "mrm/ir_io/types.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <sstream>

namespace mrm::ir_io {

std::string_view color_to_string(ColorId c) noexcept {
    switch (c) {
        case ColorId::Red: return "red";
        case ColorId::Orange: return "orange";
        case ColorId::Yellow: return "yellow";
        case ColorId::Green: return "green";
        case ColorId::Blue: return "blue";
        case ColorId::White: return "white";
        case ColorId::Purple: return "purple";
        case ColorId::Any: return "any";
    }
    return "any";
}

std::optional<ColorId> parse_color(std::string_view s) noexcept {
    auto trim = [](std::string_view sv) {
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
        return sv;
    };
    s = trim(s);
    std::string lower;
    lower.reserve(s.size());
    for (char ch : s) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));

    if (lower == "red") return ColorId::Red;
    if (lower == "orange") return ColorId::Orange;
    if (lower == "yellow") return ColorId::Yellow;
    if (lower == "green") return ColorId::Green;
    if (lower == "blue") return ColorId::Blue;
    if (lower == "white") return ColorId::White;
    if (lower == "purple") return ColorId::Purple;
    if (lower == "any") return ColorId::Any;
    return std::nullopt;
}

void TrackProfile2D::invert() noexcept {
    for (auto& seg : segments) {
        seg.x0 = grid_size - seg.x0;
        seg.x1 = grid_size - seg.x1;
    }
}

std::string TrackProfile2D::to_string() const {
    auto fmt_f = [](float v) {
        char buf[64];
        auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v);
        return std::string(buf, ptr);
    };
    std::string out = fmt_f(grid_size);
    for (const auto& seg : segments) {
        out += "," + fmt_f(seg.x0) + "," + fmt_f(seg.y0) + "," + fmt_f(seg.x1) + "," + fmt_f(seg.y1);
    }
    return out;
}

std::optional<TrackProfile2D> TrackProfile2D::parse(std::string_view text) {
    if (text.empty() || text.size() > kMaxInputBytes) return std::nullopt;

    std::vector<float> nums;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (std::isspace(static_cast<unsigned char>(text[i])) || text[i] == ',')) {
            ++i;
        }
        if (i >= text.size()) break;
        std::size_t start = i;
        while (i < text.size() && text[i] != ',' && !std::isspace(static_cast<unsigned char>(text[i]))) {
            ++i;
        }
        std::string_view token = text.substr(start, i - start);
        float val = 0.0f;
        auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), val);
        if (ec != std::errc{} || ptr != token.data() + token.size() || !is_finite(val)) {
            return std::nullopt;
        }
        nums.push_back(val);
        if (nums.size() > 1 + kMaxVerticesPerMesh * 2) {
            return std::nullopt;
        }
    }

    if (nums.empty() || nums[0] <= 0.0f) return std::nullopt;
    if ((nums.size() - 1) % 4 != 0) return std::nullopt;

    TrackProfile2D prof;
    prof.grid_size = nums[0];
    for (std::size_t k = 1; k + 3 < nums.size(); k += 4) {
        prof.segments.push_back(Segment2D{nums[k], nums[k + 1], nums[k + 2], nums[k + 3]});
    }
    return prof;
}

std::vector<std::pair<std::string, TrackProfile2D>> TrackProfile2D::builtin_samples() {
    std::vector<std::pair<std::string, TrackProfile2D>> out;
    const std::pair<const char*, const char*> raw[] = {
        {"Standard-U",           "10,0,4,2,0,2,0,8,0,8,0,10,4"},
        {"Wide-U",               "10,0,2,1,0,1,0,9,0,9,0,10,2"},
        {"Deep-Gutter",          "10,0,8,2,0,2,0,8,0,8,0,10,8"},
        {"V-Groove",             "10,0,5,5,0,5,0,10,5"},
        {"Steep-V",              "10,2,8,5,0,5,0,8,8"},
        {"Banked-Left",          "10,0,1,8,3,8,3,10,5"},
        {"Banked-Right",         "10,0,5,2,3,2,3,10,1"},
        {"Discontinuous-Sorter", "10,0,2,2,0,8,0,10,2"},
        {"Dual-Lane",            "10,0,3,0,0,0,0,4.5,0,4.5,0,4.5,3,5.5,3,5.5,0,5.5,0,10,0,10,0,10,3"},
        {"Box-Guide-Rail",       "10,0,5,0,0,0,0,10,0,10,0,10,5"},
        {"Half-Pipe",            "10,0,5,1,2,1,2,3,0.5,3,0.5,7,0.5,7,0.5,9,2,9,2,10,5"},
        {"Covered-Tunnel",       "10,0,0,0,8,0,8,10,8,10,8,10,0,10,0,0,0"},
        {"Flat-Ribbon",          "10,0,0,10,0"},
        {"Narrow-Slot",          "10,3,4,4,0,4,0,6,0,6,0,7,4"},
        {"Asymmetric-Chute",     "10,0,6,2,0,2,0,9,0,9,0,10,2"},
        {"Double-Wall-Trough",   "10,0,6,0,0,0,0,10,0,10,0,10,6,1,6,1,1,9,1,9,6"},
    };
    for (const auto& [name, spec] : raw) {
        if (auto p = parse(spec)) out.emplace_back(name, *p);
    }
    return out;
}

} // namespace mrm::ir_io
