#include "mrm/ir_io/json_ir.hpp"

#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <sstream>
#include <variant>

namespace mrm::ir_io {

static_assert(std::endian::native == std::endian::little, "MRMB binary format requires little-endian host");

namespace {

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

struct JsonValue {
    using Variant = std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject>;
    Variant data;

    bool is_object() const { return std::holds_alternative<JsonObject>(data); }
    bool is_array() const { return std::holds_alternative<JsonArray>(data); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }
    bool is_number() const { return std::holds_alternative<double>(data); }
    bool is_bool() const { return std::holds_alternative<bool>(data); }

    const JsonObject* as_object() const { return std::get_if<JsonObject>(&data); }
    const JsonArray* as_array() const { return std::get_if<JsonArray>(&data); }
    const std::string* as_string() const { return std::get_if<std::string>(&data); }
    double as_double(double def = 0.0) const {
        if (auto* p = std::get_if<double>(&data)) return *p;
        return def;
    }
    bool as_bool(bool def = false) const {
        if (auto* p = std::get_if<bool>(&data)) return *p;
        return def;
    }
};

void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : src_(src) {}

    std::optional<JsonValue> parse(std::string* err) {
        skip_ws();
        auto val = parse_value(0, err);
        if (!val) return std::nullopt;
        skip_ws();
        if (pos_ != src_.size()) {
            if (err) *err = "Trailing characters after JSON root";
            return std::nullopt;
        }
        return val;
    }

private:
    std::string_view src_;
    std::size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) ++pos_;
    }

    std::optional<JsonValue> parse_value(int depth, std::string* err) {
        if (depth > 64) {
            if (err) *err = "JSON nesting depth exceeded";
            return std::nullopt;
        }
        skip_ws();
        if (pos_ >= src_.size()) {
            if (err) *err = "Unexpected end of JSON";
            return std::nullopt;
        }
        char c = src_[pos_];
        if (c == '{') return parse_object(depth + 1, err);
        if (c == '[') return parse_array(depth + 1, err);
        if (c == '"') {
            auto s = parse_string(err);
            if (!s) return std::nullopt;
            return JsonValue{std::move(*s)};
        }
        if (c == 't' && src_.substr(pos_, 4) == "true") { pos_ += 4; return JsonValue{true}; }
        if (c == 'f' && src_.substr(pos_, 5) == "false") { pos_ += 5; return JsonValue{false}; }
        if (c == 'n' && src_.substr(pos_, 4) == "null") { pos_ += 4; return JsonValue{nullptr}; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parse_number(err);
        if (err) *err = "Unexpected JSON token";
        return std::nullopt;
    }

    std::optional<std::string> parse_string(std::string* err) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return std::nullopt;
        ++pos_;
        std::string out;
        while (pos_ < src_.size()) {
            unsigned char c = static_cast<unsigned char>(src_[pos_++]);
            if (c == '"') return out;
            if (c < 0x20) {
                if (err) *err = "Unescaped control char in JSON string";
                return std::nullopt;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    if (err) *err = "Unterminated escape";
                    return std::nullopt;
                }
                char esc = src_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        auto parse_hex4 = [&](uint32_t& cp_out) -> bool {
                            if (pos_ + 4 > src_.size()) return false;
                            auto [ptr, ec] = std::from_chars(src_.data() + pos_, src_.data() + pos_ + 4, cp_out, 16);
                            if (ec != std::errc{} || ptr != src_.data() + pos_ + 4) return false;
                            pos_ += 4;
                            return true;
                        };
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) {
                            if (err) *err = "Invalid \\uXXXX escape";
                            return std::nullopt;
                        }
                        if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            if (err) *err = "Unpaired UTF-16 low surrogate";
                            return std::nullopt;
                        }
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (pos_ + 2 > src_.size() || src_[pos_] != '\\' || src_[pos_ + 1] != 'u') {
                                if (err) *err = "Unpaired UTF-16 high surrogate";
                                return std::nullopt;
                            }
                            pos_ += 2;
                            uint32_t low = 0;
                            if (!parse_hex4(low) || low < 0xDC00 || low > 0xDFFF) {
                                if (err) *err = "Invalid UTF-16 low surrogate";
                                return std::nullopt;
                            }
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        if (err) *err = "Invalid JSON escape";
                        return std::nullopt;
                }
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        if (err) *err = "Unterminated string";
        return std::nullopt;
    }

    std::optional<JsonValue> parse_number(std::string* err) {
        std::size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        while (pos_ < src_.size() && (std::isdigit(static_cast<unsigned char>(src_[pos_])) ||
               src_[pos_] == '.' || src_[pos_] == 'e' || src_[pos_] == 'E' ||
               src_[pos_] == '+' || src_[pos_] == '-')) {
            ++pos_;
        }
        std::string_view token = src_.substr(start, pos_ - start);
        double v = 0.0;
        auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), v);
        if (ec != std::errc{} || ptr != token.data() + token.size() || !std::isfinite(v)) {
            if (err) *err = "Invalid or non-finite number";
            return std::nullopt;
        }
        return JsonValue{v};
    }

    std::optional<JsonValue> parse_array(int depth, std::string* err) {
        ++pos_;
        JsonArray arr;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return JsonValue{std::move(arr)};
        }
        while (pos_ < src_.size()) {
            auto v = parse_value(depth, err);
            if (!v) return std::nullopt;
            arr.push_back(std::move(*v));
            if (arr.size() > kMaxObjects + 1024) {
                if (err) *err = "Array size exceeds safety limit";
                return std::nullopt;
            }
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < src_.size() && src_[pos_] == ']') { ++pos_; return JsonValue{std::move(arr)}; }
            if (err) *err = "Expected ',' or ']' in array";
            return std::nullopt;
        }
        if (err) *err = "Unterminated array";
        return std::nullopt;
    }

    std::optional<JsonValue> parse_object(int depth, std::string* err) {
        ++pos_;
        JsonObject obj;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return JsonValue{std::move(obj)};
        }
        while (pos_ < src_.size()) {
            skip_ws();
            auto key = parse_string(err);
            if (!key) return std::nullopt;
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                if (err) *err = "Expected ':' in object";
                return std::nullopt;
            }
            ++pos_;
            auto val = parse_value(depth, err);
            if (!val) return std::nullopt;
            if (!obj.emplace(std::move(*key), std::move(*val)).second) {
                if (err) *err = "Duplicate JSON key";
                return std::nullopt;
            }
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < src_.size() && src_[pos_] == '}') { ++pos_; return JsonValue{std::move(obj)}; }
            if (err) *err = "Expected ',' or '}' in object";
            return std::nullopt;
        }
        if (err) *err = "Unterminated object";
        return std::nullopt;
    }
};

template <typename T>
bool read_int_in_range(const JsonValue& v, T min_val, T max_val, T& out) {
    if (!v.is_number()) return false;
    double d = v.as_double();
    if (!std::isfinite(d) || std::floor(d) != d) return false;
    if (d < static_cast<double>(min_val) || d > static_cast<double>(max_val)) return false;
    out = static_cast<T>(d);
    return true;
}

bool read_float_in_range(const JsonValue& v, float min_val, float max_val, float& out) {
    if (!v.is_number()) return false;
    double d = v.as_double();
    if (!std::isfinite(d) || d < static_cast<double>(min_val) || d > static_cast<double>(max_val)) return false;
    float f = static_cast<float>(d);
    if (!std::isfinite(f)) return false;
    out = f;
    return true;
}

std::string fmt_float(float v) {
    char buf[64];
    auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, ptr);
}

std::string escape_json(std::string_view s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string_view obj_type_to_str(SceneObjectType t) {
    switch (t) {
        case SceneObjectType::BallGenerator: return "ball_generator";
        case SceneObjectType::BoxGenerator: return "box_generator";
        case SceneObjectType::Killer: return "killer";
        case SceneObjectType::Track: return "track";
        case SceneObjectType::Treadmill: return "treadmill";
        case SceneObjectType::StairstepLifter: return "stairstep_lifter";
        case SceneObjectType::VerticalLifter: return "vertical_lifter";
        case SceneObjectType::Contraption: return "contraption";
        case SceneObjectType::ExternalMesh: return "external_mesh";
    }
    return "track";
}

std::optional<SceneObjectType> str_to_obj_type(std::string_view s) {
    if (s == "ball_generator") return SceneObjectType::BallGenerator;
    if (s == "box_generator") return SceneObjectType::BoxGenerator;
    if (s == "killer") return SceneObjectType::Killer;
    if (s == "track") return SceneObjectType::Track;
    if (s == "treadmill") return SceneObjectType::Treadmill;
    if (s == "stairstep_lifter") return SceneObjectType::StairstepLifter;
    if (s == "vertical_lifter") return SceneObjectType::VerticalLifter;
    if (s == "contraption") return SceneObjectType::Contraption;
    if (s == "external_mesh") return SceneObjectType::ExternalMesh;
    return std::nullopt;
}

void write_vec3(std::ostringstream& oss, const Vec3& v) {
    oss << "[" << fmt_float(v.x) << "," << fmt_float(v.y) << "," << fmt_float(v.z) << "]";
}

void write_quat(std::ostringstream& oss, const Quat& q) {
    oss << "[" << fmt_float(q.x) << "," << fmt_float(q.y) << "," << fmt_float(q.z) << "," << fmt_float(q.w) << "]";
}

bool read_vec3(const JsonValue& v, Vec3& out) {
    auto* arr = v.as_array();
    if (!arr || arr->size() != 3) return false;
    return read_float_in_range((*arr)[0], -1e9f, 1e9f, out.x) &&
           read_float_in_range((*arr)[1], -1e9f, 1e9f, out.y) &&
           read_float_in_range((*arr)[2], -1e9f, 1e9f, out.z);
}

bool read_quat(const JsonValue& v, Quat& out) {
    auto* arr = v.as_array();
    if (!arr || arr->size() != 4) return false;
    return read_float_in_range((*arr)[0], -1e6f, 1e6f, out.x) &&
           read_float_in_range((*arr)[1], -1e6f, 1e6f, out.y) &&
           read_float_in_range((*arr)[2], -1e6f, 1e6f, out.z) &&
           read_float_in_range((*arr)[3], -1e6f, 1e6f, out.w);
}

template <typename T>
void bin_write(std::vector<uint8_t>& buf, const T& val) {
    const auto* p = reinterpret_cast<const uint8_t*>(&val);
    buf.insert(buf.end(), p, p + sizeof(T));
}

void bin_write_str(std::vector<uint8_t>& buf, const std::string& s) {
    uint32_t len = static_cast<uint32_t>(s.size());
    bin_write(buf, len);
    buf.insert(buf.end(), s.begin(), s.end());
}

class BinReader {
public:
    BinReader(const uint8_t* data, std::size_t size) : data_(data), size_(size) {}

    template <typename T>
    bool read(T& out) {
        if (pos_ + sizeof(T) > size_) return false;
        std::memcpy(&out, data_ + pos_, sizeof(T));
        pos_ += sizeof(T);
        return true;
    }

    bool read_str(std::string& out, std::size_t max_len = 1024 * 1024) {
        uint32_t len = 0;
        if (!read(len) || len > max_len || pos_ + len > size_) return false;
        out.assign(reinterpret_cast<const char*>(data_ + pos_), len);
        pos_ += len;
        return true;
    }

    std::size_t remaining() const noexcept { return size_ - pos_; }

private:
    const uint8_t* data_;
    std::size_t size_;
    std::size_t pos_ = 0;
};

} // namespace

std::string serialize_scene_json(const SceneIR& scene) {
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"format_version\": " << escape_json(scene.format_version) << ",\n";
    oss << "  \"metadata\": {\n";
    oss << "    \"name\": " << escape_json(scene.metadata.name) << ",\n";
    oss << "    \"author\": " << escape_json(scene.metadata.author) << ",\n";
    oss << "    \"created_at\": " << escape_json(scene.metadata.created_at) << ",\n";
    oss << "    \"world_seed\": " << escape_json(std::to_string(scene.metadata.world_seed)) << ",\n";
    oss << "    \"world_kill_y\": " << fmt_float(scene.metadata.world_kill_y) << ",\n";
    oss << "    \"high_precision_physics\": " << (scene.metadata.high_precision_physics ? "true" : "false") << "\n";
    oss << "  },\n";

    oss << "  \"objects\": [\n";
    for (std::size_t i = 0; i < scene.objects.size(); ++i) {
        const auto& obj = scene.objects[i];
        oss << "    {\n";
        oss << "      \"uuid\": " << escape_json(obj.uuid) << ",\n";
        oss << "      \"type\": " << escape_json(obj_type_to_str(obj.type)) << ",\n";
        oss << "      \"position\": "; write_vec3(oss, obj.position); oss << ",\n";
        oss << "      \"rotation\": "; write_quat(oss, obj.rotation); oss << ",\n";
        oss << "      \"scale\": "; write_vec3(oss, obj.scale); oss << ",\n";
        oss << "      \"group_mask\": " << obj.group_mask << ",\n";
        oss << "      \"mesh_asset_id\": " << escape_json(obj.mesh_asset_id) << ",\n";

        oss << "      \"generator\": {\"kind\": " << static_cast<int>(obj.generator.kind)
            << ", \"turned_on\": " << (obj.generator.turned_on ? "true" : "false")
            << ", \"unlimited\": " << (obj.generator.unlimited ? "true" : "false")
            << ", \"count\": " << obj.generator.count
            << ", \"seconds_per_item\": " << fmt_float(obj.generator.seconds_per_item)
            << ", \"size\": " << fmt_float(obj.generator.size)
            << ", \"box_dimensions\": "; write_vec3(oss, obj.generator.box_dimensions);
        oss << ", \"color_mode\": " << static_cast<int>(obj.generator.color_mode)
            << ", \"fixed_color\": " << static_cast<int>(obj.generator.fixed_color) << "},\n";

        oss << "      \"track\": {\"kind\": " << static_cast<int>(obj.track.kind)
            << ", \"start_pos\": "; write_vec3(oss, obj.track.start_pos);
        oss << ", \"finish_pos\": "; write_vec3(oss, obj.track.finish_pos);
        oss << ", \"start_width\": " << fmt_float(obj.track.start_width)
            << ", \"finish_width\": " << fmt_float(obj.track.finish_width)
            << ", \"start_orientation\": " << static_cast<int>(obj.track.start_orientation)
            << ", \"finish_orientation\": " << static_cast<int>(obj.track.finish_orientation)
            << ", \"sections\": " << obj.track.sections
            << ", \"conveyor_speed\": " << fmt_float(obj.track.conveyor_speed)
            << ", \"has_left_wall\": " << (obj.track.has_left_wall ? "true" : "false")
            << ", \"has_right_wall\": " << (obj.track.has_right_wall ? "true" : "false")
            << ", \"wall_stack_count\": " << obj.track.wall_stack_count
            << ", \"motor\": {\"enabled\": " << (obj.track.motor.enabled ? "true" : "false")
            << ", \"reversed\": " << (obj.track.motor.reversed ? "true" : "false")
            << ", \"cogs\": " << obj.track.motor.cogs
            << ", \"frequency\": " << fmt_float(obj.track.motor.frequency) << "}";
        if (!obj.track.cross_section.segments.empty()) {
            oss << ", \"profile\": " << escape_json(obj.track.cross_section.to_string());
        }
        oss << "},\n";

        oss << "      \"lifter\": {\"kind\": " << static_cast<int>(obj.lifter.kind)
            << ", \"width\": " << fmt_float(obj.lifter.width)
            << ", \"steps\": " << obj.lifter.steps
            << ", \"step_height\": " << fmt_float(obj.lifter.step_height)
            << ", \"step_spacing\": " << fmt_float(obj.lifter.step_spacing)
            << ", \"frequency\": " << fmt_float(obj.lifter.frequency)
            << ", \"rotation_deg\": " << fmt_float(obj.lifter.rotation_deg)
            << ", \"dump_direction\": "; write_vec3(oss, obj.lifter.dump_direction); oss << "},\n";

        oss << "      \"contraption\": {\"parts\": [";
        for (std::size_t pi = 0; pi < obj.contraption.parts.size(); ++pi) {
            const auto& pt = obj.contraption.parts[pi];
            oss << "{\"name\": " << escape_json(pt.name)
                << ", \"type\": " << static_cast<int>(pt.type)
                << ", \"activation\": " << static_cast<int>(pt.activation)
                << ", \"trigger_target\": " << escape_json(pt.trigger_target)
                << ", \"lifecycle\": " << static_cast<int>(pt.lifecycle)
                << ", \"shapes\": [";
            for (std::size_t si = 0; si < pt.shapes.size(); ++si) {
                const auto& sh = pt.shapes[si];
                oss << "{\"point_count\": " << static_cast<int>(sh.point_count) << ", \"points\": [";
                for (uint8_t k = 0; k < sh.point_count; ++k) {
                    write_vec3(oss, sh.points[k]);
                    if (k + 1 < sh.point_count) oss << ",";
                }
                oss << "]}" << (si + 1 < pt.shapes.size() ? "," : "");
            }
            oss << "], \"triggered_by\": [";
            for (std::size_t ti = 0; ti < pt.triggered_by.size(); ++ti) {
                oss << "{\"kind\": " << static_cast<int>(pt.triggered_by[ti].kind)
                    << ", \"color\": " << static_cast<int>(pt.triggered_by[ti].color) << "}"
                    << (ti + 1 < pt.triggered_by.size() ? "," : "");
            }
            oss << "], \"movement\": [";
            for (std::size_t mi = 0; mi < pt.movement.size(); ++mi) {
                const auto& op = pt.movement[mi];
                oss << "{\"type\": " << static_cast<int>(op.type)
                    << ", \"direction_or_axis\": "; write_vec3(oss, op.direction_or_axis);
                oss << ", \"origin\": "; write_vec3(oss, op.origin);
                oss << ", \"speed\": " << fmt_float(op.speed)
                    << ", \"distance_or_angle\": " << fmt_float(op.distance_or_angle)
                    << ", \"pause_seconds\": " << fmt_float(op.pause_seconds)
                    << ", \"rekindle_count\": " << op.rekindle_count << "}"
                    << (mi + 1 < pt.movement.size() ? "," : "");
            }
            oss << "]}" << (pi + 1 < obj.contraption.parts.size() ? "," : "");
        }
        oss << "]}\n";
        oss << "    }" << (i + 1 < scene.objects.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"groups\": [\n";
    for (std::size_t gi = 0; gi < 9; ++gi) {
        oss << "    [";
        for (std::size_t ui = 0; ui < scene.groups[gi].size(); ++ui) {
            oss << escape_json(scene.groups[gi][ui]) << (ui + 1 < scene.groups[gi].size() ? "," : "");
        }
        oss << "]" << (gi + 1 < 9 ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"assets\": {";
    std::size_t ai = 0;
    for (const auto& [ak, av] : scene.assets) {
        oss << escape_json(ak) << ": " << escape_json(av) << (++ai < scene.assets.size() ? ", " : "");
    }
    oss << "},\n";

    oss << "  \"cameras\": [\n";
    for (std::size_t i = 0; i < scene.cameras.size(); ++i) {
        const auto& cam = scene.cameras[i];
        oss << "    {\n";
        oss << "      \"name\": " << escape_json(cam.name) << ",\n";
        oss << "      \"is_main\": " << (cam.is_main ? "true" : "false") << ",\n";
        oss << "      \"position\": "; write_vec3(oss, cam.position); oss << ",\n";
        oss << "      \"rotation\": "; write_quat(oss, cam.rotation); oss << "\n";
        oss << "    }" << (i + 1 < scene.cameras.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}\n";
    return oss.str();
}

std::optional<SceneIR> deserialize_scene_json(std::string_view json_text, std::string* out_error) {
    if (json_text.size() > kMaxInputBytes) {
        if (out_error) *out_error = "Input exceeds 16MB limit (INV-06)";
        return std::nullopt;
    }
    JsonParser parser(json_text);
    auto root_opt = parser.parse(out_error);
    if (!root_opt || !root_opt->is_object()) {
        if (out_error && out_error->empty()) *out_error = "JSON root must be an object";
        return std::nullopt;
    }

    const auto& root = *root_opt->as_object();
    SceneIR scene;
    if (auto it = root.find("format_version"); it != root.end() && it->second.is_string()) {
        scene.format_version = *it->second.as_string();
    }

    if (auto it = root.find("metadata"); it != root.end() && it->second.is_object()) {
        const auto& m = *it->second.as_object();
        if (auto k = m.find("name"); k != m.end() && k->second.is_string()) scene.metadata.name = *k->second.as_string();
        if (auto k = m.find("author"); k != m.end() && k->second.is_string()) scene.metadata.author = *k->second.as_string();
        if (auto k = m.find("created_at"); k != m.end() && k->second.is_string()) scene.metadata.created_at = *k->second.as_string();
        if (auto k = m.find("world_seed"); k != m.end() && k->second.is_string()) {
            const auto& s = *k->second.as_string();
            uint64_t seed = 0;
            auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), seed);
            if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
            scene.metadata.world_seed = seed;
        }
        if (auto k = m.find("world_kill_y"); k != m.end()) {
            if (!read_float_in_range(k->second, -1e6f, 1e6f, scene.metadata.world_kill_y)) return std::nullopt;
        }
        if (auto k = m.find("high_precision_physics"); k != m.end() && k->second.is_bool()) {
            scene.metadata.high_precision_physics = k->second.as_bool();
        }
    }

    if (auto it = root.find("objects"); it != root.end() && it->second.is_array()) {
        const auto& arr = *it->second.as_array();
        if (arr.size() > kMaxObjects) {
            if (out_error) *out_error = "Object count exceeds 50,000 limit (INV-06)";
            return std::nullopt;
        }
        for (const auto& item : arr) {
            if (!item.is_object()) return std::nullopt;
            const auto& o = *item.as_object();
            SceneObject obj;
            if (auto k = o.find("uuid"); k != o.end() && k->second.is_string()) obj.uuid = *k->second.as_string();
            auto tk = o.find("type");
            if (tk == o.end() || !tk->second.is_string()) {
                if (out_error) *out_error = "Missing or non-string object type";
                return std::nullopt;
            }
            auto t = str_to_obj_type(*tk->second.as_string());
            if (!t) {
                if (out_error) *out_error = "Unknown object type";
                return std::nullopt;
            }
            obj.type = *t;

            if (auto k = o.find("position"); k != o.end()) { if (!read_vec3(k->second, obj.position)) return std::nullopt;

            }
            if (auto k = o.find("rotation"); k != o.end()) { if (!read_quat(k->second, obj.rotation)) return std::nullopt;
            }
            if (auto k = o.find("scale"); k != o.end()) { if (!read_vec3(k->second, obj.scale)) return std::nullopt;
            }
            if (auto k = o.find("group_mask"); k != o.end()) {
                if (!read_int_in_range<uint16_t>(k->second, 0, 65535, obj.group_mask)) return std::nullopt;
            }
            if (auto k = o.find("mesh_asset_id"); k != o.end() && k->second.is_string()) {
                obj.mesh_asset_id = *k->second.as_string();
            }

            if (auto k = o.find("generator"); k != o.end() && k->second.is_object()) {
                const auto& g = *k->second.as_object();
                int kind_i = 0, cm_i = 0, fc_i = 0;
                if (auto p = g.find("kind"); p != g.end()) { if (!read_int_in_range(p->second, 0, 1, kind_i)) return std::nullopt;
                obj.generator.kind = static_cast<GeneratorKind>(kind_i); }
                if (auto p = g.find("turned_on"); p != g.end() && p->second.is_bool()) obj.generator.turned_on = p->second.as_bool();
                if (auto p = g.find("unlimited"); p != g.end() && p->second.is_bool()) obj.generator.unlimited = p->second.as_bool();
                if (auto p = g.find("count"); p != g.end()) { if (!read_int_in_range<int32_t>(p->second, 0, 1000000, obj.generator.count)) return std::nullopt;
                }
                if (auto p = g.find("seconds_per_item"); p != g.end()) { if (!read_float_in_range(p->second, 1e-4f, 1e6f, obj.generator.seconds_per_item)) return std::nullopt;
                }
                if (auto p = g.find("size"); p != g.end()) { if (!read_float_in_range(p->second, 1e-3f, 1e4f, obj.generator.size)) return std::nullopt;
                }
                if (auto p = g.find("box_dimensions"); p != g.end()) { if (!read_vec3(p->second, obj.generator.box_dimensions)) return std::nullopt;
                }
                if (auto p = g.find("color_mode"); p != g.end()) { if (!read_int_in_range(p->second, 0, 2, cm_i)) return std::nullopt;
                obj.generator.color_mode = static_cast<ColorMode>(cm_i); }
                if (auto p = g.find("fixed_color"); p != g.end()) {
                    if (!read_int_in_range(p->second, 0, 255, fc_i)) return std::nullopt;
                    if (fc_i > 6 && fc_i != 255) return std::nullopt;
                    obj.generator.fixed_color = static_cast<ColorId>(fc_i);
                }
            }

            if (auto k = o.find("track"); k != o.end() && k->second.is_object()) {
                const auto& tr = *k->second.as_object();
                int tk_i = 0, so_i = 0, fo_i = 0;
                if (auto p = tr.find("kind"); p != tr.end()) { if (!read_int_in_range(p->second, 0, 1, tk_i)) return std::nullopt;
                obj.track.kind = static_cast<TrackKind>(tk_i); }
                if (auto p = tr.find("start_pos"); p != tr.end()) { if (!read_vec3(p->second, obj.track.start_pos)) return std::nullopt;
                }
                if (auto p = tr.find("finish_pos"); p != tr.end()) { if (!read_vec3(p->second, obj.track.finish_pos)) return std::nullopt;
                }
                if (auto p = tr.find("start_width"); p != tr.end()) { if (!read_float_in_range(p->second, 1e-3f, 1e4f, obj.track.start_width)) return std::nullopt;
                }
                if (auto p = tr.find("finish_width"); p != tr.end()) { if (!read_float_in_range(p->second, 1e-3f, 1e4f, obj.track.finish_width)) return std::nullopt;
                }
                if (auto p = tr.find("start_orientation"); p != tr.end()) { if (!read_int_in_range(p->second, 0, 1, so_i)) return std::nullopt;
                obj.track.start_orientation = static_cast<TrackOrientation>(so_i); }
                if (auto p = tr.find("finish_orientation"); p != tr.end()) { if (!read_int_in_range(p->second, 0, 1, fo_i)) return std::nullopt;
                obj.track.finish_orientation = static_cast<TrackOrientation>(fo_i); }
                if (auto p = tr.find("sections"); p != tr.end()) { if (!read_int_in_range<int32_t>(p->second, 1, 10000, obj.track.sections)) return std::nullopt;
                }
                if (auto p = tr.find("conveyor_speed"); p != tr.end()) { if (!read_float_in_range(p->second, -1e4f, 1e4f, obj.track.conveyor_speed)) return std::nullopt;
                }
                if (auto p = tr.find("has_left_wall"); p != tr.end() && p->second.is_bool()) obj.track.has_left_wall = p->second.as_bool();
                if (auto p = tr.find("has_right_wall"); p != tr.end() && p->second.is_bool()) obj.track.has_right_wall = p->second.as_bool();
                if (auto p = tr.find("wall_stack_count"); p != tr.end()) { if (!read_int_in_range<int32_t>(p->second, 0, 1000, obj.track.wall_stack_count)) return std::nullopt;
                }
                if (auto p = tr.find("motor"); p != tr.end() && p->second.is_object()) {
                    const auto& m = *p->second.as_object();
                    if (auto mp = m.find("enabled"); mp != m.end() && mp->second.is_bool()) obj.track.motor.enabled = mp->second.as_bool();
                    if (auto mp = m.find("reversed"); mp != m.end() && mp->second.is_bool()) obj.track.motor.reversed = mp->second.as_bool();
                    if (auto mp = m.find("cogs"); mp != m.end()) { if (!read_int_in_range<int32_t>(mp->second, 1, 1000, obj.track.motor.cogs)) return std::nullopt;
                    }
                    if (auto mp = m.find("frequency"); mp != m.end()) { if (!read_float_in_range(mp->second, 0.0f, 1e4f, obj.track.motor.frequency)) return std::nullopt;
                    }
                }
                if (auto p = tr.find("profile"); p != tr.end()) {
                    if (!p->second.is_string()) return std::nullopt;
                    auto prof = TrackProfile2D::parse(*p->second.as_string());
                    if (!prof) {
                        if (out_error) *out_error = "Invalid track profile string";
                        return std::nullopt;
                    }
                    obj.track.cross_section = *prof;
                }
            }

            if (auto k = o.find("lifter"); k != o.end() && k->second.is_object()) {
                const auto& lf = *k->second.as_object();
                int lk_i = 0;
                if (auto p = lf.find("kind"); p != lf.end()) { if (!read_int_in_range(p->second, 0, 1, lk_i)) return std::nullopt;
                obj.lifter.kind = static_cast<LifterKind>(lk_i); }
                if (auto p = lf.find("width"); p != lf.end()) { if (!read_float_in_range(p->second, 1e-3f, 1e4f, obj.lifter.width)) return std::nullopt;
                }
                if (auto p = lf.find("steps"); p != lf.end()) { if (!read_int_in_range<int32_t>(p->second, 1, 1000, obj.lifter.steps)) return std::nullopt;
                }
                if (auto p = lf.find("step_height"); p != lf.end()) { if (!read_float_in_range(p->second, 1e-3f, 1e4f, obj.lifter.step_height)) return std::nullopt;
                }
                if (auto p = lf.find("step_spacing"); p != lf.end()) { if (!read_float_in_range(p->second, 1e-3f, 1e4f, obj.lifter.step_spacing)) return std::nullopt;
                }
                if (auto p = lf.find("frequency"); p != lf.end()) { if (!read_float_in_range(p->second, 0.0f, 1e4f, obj.lifter.frequency)) return std::nullopt;
                }
                if (auto p = lf.find("rotation_deg"); p != lf.end()) { if (!read_float_in_range(p->second, -3600.0f, 3600.0f, obj.lifter.rotation_deg)) return std::nullopt;
                }
                if (auto p = lf.find("dump_direction"); p != lf.end()) { if (!read_vec3(p->second, obj.lifter.dump_direction)) return std::nullopt;
                }
            }

            if (auto k = o.find("contraption"); k != o.end() && k->second.is_object()) {
                const auto& c = *k->second.as_object();
                if (auto pa = c.find("parts"); pa != c.end() && pa->second.is_array()) {
                    for (const auto& pv : *pa->second.as_array()) {
                        if (!pv.is_object()) return std::nullopt;
                        const auto& po = *pv.as_object();
                        ContraptionPart pt;
                        int pt_i = 0, act_i = 0, lc_i = 0;
                        if (auto f = po.find("name"); f != po.end() && f->second.is_string()) pt.name = *f->second.as_string();
                        if (auto f = po.find("type"); f != po.end()) { if (!read_int_in_range(f->second, 0, 1, pt_i)) return std::nullopt;
                        pt.type = static_cast<ContraptionPartType>(pt_i); }
                        if (auto f = po.find("activation"); f != po.end()) { if (!read_int_in_range(f->second, 0, 1, act_i)) return std::nullopt;
                        pt.activation = static_cast<ActivationMethod>(act_i); }
                        if (auto f = po.find("trigger_target"); f != po.end() && f->second.is_string()) pt.trigger_target = *f->second.as_string();
                        if (auto f = po.find("lifecycle"); f != po.end()) { if (!read_int_in_range(f->second, 0, 3, lc_i)) return std::nullopt;
                        pt.lifecycle = static_cast<LifecycleMode>(lc_i); }
                        if (auto f = po.find("shapes"); f != po.end() && f->second.is_array()) {
                            for (const auto& sv : *f->second.as_array()) {
                                if (!sv.is_object()) return std::nullopt;
                                const auto& so = *sv.as_object();
                                ContraptionShape sh;
                                int pc = 0;
                                if (auto pc_it = so.find("point_count"); pc_it != so.end()) {
                                    if (!read_int_in_range(pc_it->second, 2, 4, pc)) return std::nullopt;
                                    sh.point_count = static_cast<uint8_t>(pc);
                                }
                                if (auto pts_it = so.find("points"); pts_it != so.end() && pts_it->second.is_array()) {
                                    const auto& pts = *pts_it->second.as_array();
                                    if (pts.size() != sh.point_count) return std::nullopt;
                                    for (std::size_t idx = 0; idx < pts.size(); ++idx) {
                                        if (!read_vec3(pts[idx], sh.points[idx])) return std::nullopt;
                                    }
                                }
                                pt.shapes.push_back(sh);
                            }
                        }
                        if (auto f = po.find("triggered_by"); f != po.end() && f->second.is_array()) {
                            for (const auto& tv : *f->second.as_array()) {
                                if (!tv.is_object()) return std::nullopt;
                                const auto& to = *tv.as_object();
                                TriggerSelector sel;
                                int sk = 0, sc = 255;
                                if (auto it2 = to.find("kind"); it2 != to.end()) { if (!read_int_in_range(it2->second, 0, 2, sk)) return std::nullopt;
                                sel.kind = static_cast<TriggerEntityKind>(sk); }
                                if (auto it2 = to.find("color"); it2 != to.end()) { if (!read_int_in_range(it2->second, 0, 255, sc)) return std::nullopt;
                                sel.color = static_cast<ColorId>(sc); }
                                pt.triggered_by.push_back(sel);
                            }
                        }
                        if (auto f = po.find("movement"); f != po.end() && f->second.is_array()) {
                            for (const auto& mv : *f->second.as_array()) {
                                if (!mv.is_object()) return std::nullopt;
                                const auto& mo = *mv.as_object();
                                MovementOp op;
                                int mt = 0;
                                if (auto it2 = mo.find("type"); it2 != mo.end()) { if (!read_int_in_range(it2->second, 0, 3, mt)) return std::nullopt;
                                op.type = static_cast<MovementOpType>(mt); }
                                if (auto it2 = mo.find("direction_or_axis"); it2 != mo.end()) { if (!read_vec3(it2->second, op.direction_or_axis)) return std::nullopt;
                                }
                                if (auto it2 = mo.find("origin"); it2 != mo.end()) { if (!read_vec3(it2->second, op.origin)) return std::nullopt;
                                }
                                if (auto it2 = mo.find("speed"); it2 != mo.end()) { if (!read_float_in_range(it2->second, 0.0f, 1e6f, op.speed)) return std::nullopt;
                                }
                                if (auto it2 = mo.find("distance_or_angle"); it2 != mo.end()) { if (!read_float_in_range(it2->second, -1e6f, 1e6f, op.distance_or_angle)) return std::nullopt;
                                }
                                if (auto it2 = mo.find("pause_seconds"); it2 != mo.end()) { if (!read_float_in_range(it2->second, 0.0f, 1e6f, op.pause_seconds)) return std::nullopt;
                                }
                                if (auto it2 = mo.find("rekindle_count"); it2 != mo.end()) { if (!read_int_in_range<int32_t>(it2->second, 0, kMaxRekindleCount, op.rekindle_count)) return std::nullopt;
                                }
                                pt.movement.push_back(op);
                            }
                        }
                        obj.contraption.parts.push_back(std::move(pt));
                    }
                }
            }

            scene.objects.push_back(std::move(obj));
        }
    }

    if (auto it = root.find("groups"); it != root.end() && it->second.is_array()) {
        const auto& ga = *it->second.as_array();
        if (ga.size() != 9) return std::nullopt;
        for (std::size_t gi = 0; gi < 9; ++gi) {
            if (!ga[gi].is_array()) return std::nullopt;
            for (const auto& u : *ga[gi].as_array()) {
                if (!u.is_string()) return std::nullopt;
                scene.groups[gi].push_back(*u.as_string());
            }
        }
    }

    if (auto it = root.find("assets"); it != root.end() && it->second.is_object()) {
        for (const auto& [ak, av] : *it->second.as_object()) {
            if (!av.is_string()) return std::nullopt;
            scene.assets.emplace(ak, *av.as_string());
        }
    }

    if (auto it = root.find("cameras"); it != root.end() && it->second.is_array()) {
        for (const auto& item : *it->second.as_array()) {
            if (!item.is_object()) return std::nullopt;
            const auto& c = *item.as_object();
            CameraSlot cam;
            if (auto k = c.find("name"); k != c.end() && k->second.is_string()) cam.name = *k->second.as_string();
            if (auto k = c.find("is_main"); k != c.end() && k->second.is_bool()) cam.is_main = k->second.as_bool();
            if (auto k = c.find("position"); k != c.end()) { if (!read_vec3(k->second, cam.position)) return std::nullopt;
            }
            if (auto k = c.find("rotation"); k != c.end()) { if (!read_quat(k->second, cam.rotation)) return std::nullopt;
            }
            scene.cameras.push_back(std::move(cam));
        }
    }

    return scene;
}

std::vector<uint8_t> serialize_scene_binary(const SceneIR& scene) {
    std::vector<uint8_t> buf;
    const char magic[4] = {'M', 'R', 'M', 'B'};
    buf.insert(buf.end(), magic, magic + 4);
    uint32_t version = 1;
    bin_write(buf, version);

    bin_write_str(buf, scene.format_version);
    bin_write_str(buf, scene.metadata.name);
    bin_write_str(buf, scene.metadata.author);
    bin_write_str(buf, scene.metadata.created_at);
    bin_write(buf, scene.metadata.world_seed);
    bin_write(buf, scene.metadata.world_kill_y);
    uint8_t hp = scene.metadata.high_precision_physics ? 1 : 0;
    bin_write(buf, hp);

    uint32_t obj_count = static_cast<uint32_t>(scene.objects.size());
    bin_write(buf, obj_count);
    for (const auto& obj : scene.objects) {
        bin_write_str(buf, obj.uuid);
        bin_write(buf, obj.type);
        bin_write(buf, obj.position);
        bin_write(buf, obj.rotation);
        bin_write(buf, obj.scale);
        bin_write(buf, obj.group_mask);
        bin_write_str(buf, obj.mesh_asset_id);

        bin_write(buf, static_cast<uint8_t>(obj.generator.kind));
        bin_write(buf, static_cast<uint8_t>(obj.generator.turned_on ? 1 : 0));
        bin_write(buf, static_cast<uint8_t>(obj.generator.unlimited ? 1 : 0));
        bin_write(buf, obj.generator.count);
        bin_write(buf, obj.generator.seconds_per_item);
        bin_write(buf, obj.generator.size);
        bin_write(buf, obj.generator.box_dimensions);
        bin_write(buf, static_cast<uint8_t>(obj.generator.color_mode));
        bin_write(buf, static_cast<uint8_t>(obj.generator.fixed_color));

        bin_write(buf, static_cast<uint8_t>(obj.track.kind));
        bin_write(buf, obj.track.start_pos);
        bin_write(buf, obj.track.finish_pos);
        bin_write(buf, obj.track.start_width);
        bin_write(buf, obj.track.finish_width);
        bin_write(buf, static_cast<uint8_t>(obj.track.start_orientation));
        bin_write(buf, static_cast<uint8_t>(obj.track.finish_orientation));
        bin_write(buf, obj.track.sections);
        bin_write(buf, obj.track.conveyor_speed);
        bin_write(buf, static_cast<uint8_t>(obj.track.has_left_wall ? 1 : 0));
        bin_write(buf, static_cast<uint8_t>(obj.track.has_right_wall ? 1 : 0));
        bin_write(buf, obj.track.wall_stack_count);
        bin_write(buf, static_cast<uint8_t>(obj.track.motor.enabled ? 1 : 0));
        bin_write(buf, static_cast<uint8_t>(obj.track.motor.reversed ? 1 : 0));
        bin_write(buf, obj.track.motor.cogs);
        bin_write(buf, obj.track.motor.frequency);
        std::string prof_str = obj.track.cross_section.segments.empty() ? "" : obj.track.cross_section.to_string();
        bin_write_str(buf, prof_str);

        bin_write(buf, static_cast<uint8_t>(obj.lifter.kind));
        bin_write(buf, obj.lifter.width);
        bin_write(buf, obj.lifter.steps);
        bin_write(buf, obj.lifter.step_height);
        bin_write(buf, obj.lifter.step_spacing);
        bin_write(buf, obj.lifter.frequency);
        bin_write(buf, obj.lifter.rotation_deg);
        bin_write(buf, obj.lifter.dump_direction);

        uint32_t part_count = static_cast<uint32_t>(obj.contraption.parts.size());
        bin_write(buf, part_count);
        for (const auto& pt : obj.contraption.parts) {
            bin_write_str(buf, pt.name);
            bin_write(buf, static_cast<uint8_t>(pt.type));
            bin_write(buf, static_cast<uint8_t>(pt.activation));
            bin_write_str(buf, pt.trigger_target);
            bin_write(buf, static_cast<uint8_t>(pt.lifecycle));
            uint32_t sh_count = static_cast<uint32_t>(pt.shapes.size());
            bin_write(buf, sh_count);
            for (const auto& sh : pt.shapes) {
                bin_write(buf, sh.point_count);
                for (uint8_t k = 0; k < sh.point_count; ++k) bin_write(buf, sh.points[k]);
            }
            uint32_t tb_count = static_cast<uint32_t>(pt.triggered_by.size());
            bin_write(buf, tb_count);
            for (const auto& tb : pt.triggered_by) {
                bin_write(buf, static_cast<uint8_t>(tb.kind));
                bin_write(buf, static_cast<uint8_t>(tb.color));
            }
            uint32_t mv_count = static_cast<uint32_t>(pt.movement.size());
            bin_write(buf, mv_count);
            for (const auto& mv : pt.movement) {
                bin_write(buf, static_cast<uint8_t>(mv.type));
                bin_write(buf, mv.direction_or_axis);
                bin_write(buf, mv.origin);
                bin_write(buf, mv.speed);
                bin_write(buf, mv.distance_or_angle);
                bin_write(buf, mv.pause_seconds);
                bin_write(buf, mv.rekindle_count);
            }
        }
    }

    for (std::size_t gi = 0; gi < 9; ++gi) {
        uint32_t gc = static_cast<uint32_t>(scene.groups[gi].size());
        bin_write(buf, gc);
        for (const auto& u : scene.groups[gi]) bin_write_str(buf, u);
    }

    uint32_t ac = static_cast<uint32_t>(scene.assets.size());
    bin_write(buf, ac);
    for (const auto& [ak, av] : scene.assets) {
        bin_write_str(buf, ak);
        bin_write_str(buf, av);
    }

    uint32_t cam_count = static_cast<uint32_t>(scene.cameras.size());
    bin_write(buf, cam_count);
    for (const auto& cam : scene.cameras) {
        bin_write_str(buf, cam.name);
        uint8_t is_main = cam.is_main ? 1 : 0;
        bin_write(buf, is_main);
        bin_write(buf, cam.position);
        bin_write(buf, cam.rotation);
    }

    return buf;
}

std::optional<SceneIR> deserialize_scene_binary(const uint8_t* data, std::size_t size, std::string* out_error) {
    if (!data || size < 8 || size > kMaxInputBytes) {
        if (out_error) *out_error = "Invalid binary size";
        return std::nullopt;
    }
    if (std::memcmp(data, "MRMB", 4) != 0) {
        if (out_error) *out_error = "Invalid MRMB magic";
        return std::nullopt;
    }
    BinReader r(data + 4, size - 4);
    uint32_t version = 0;
    if (!r.read(version) || version != 1) {
        if (out_error) *out_error = "Unsupported MRMB version";
        return std::nullopt;
    }

    SceneIR scene;
    if (!r.read_str(scene.format_version)) return std::nullopt;
    if (!r.read_str(scene.metadata.name)) return std::nullopt;
    if (!r.read_str(scene.metadata.author)) return std::nullopt;
    if (!r.read_str(scene.metadata.created_at)) return std::nullopt;
    if (!r.read(scene.metadata.world_seed)) return std::nullopt;
    if (!r.read(scene.metadata.world_kill_y) || !is_finite(scene.metadata.world_kill_y)) return std::nullopt;
    uint8_t hp = 0;
    if (!r.read(hp)) return std::nullopt;
    scene.metadata.high_precision_physics = (hp != 0);

    uint32_t obj_count = 0;
    if (!r.read(obj_count) || obj_count > kMaxObjects || obj_count > r.remaining() / 64) {
        if (out_error) *out_error = "Object count exceeds limit or remaining bytes";
        return std::nullopt;
    }
    scene.objects.reserve(obj_count);
    for (uint32_t i = 0; i < obj_count; ++i) {
        SceneObject obj;
        if (!r.read_str(obj.uuid)) return std::nullopt;
        if (!r.read(obj.type) || static_cast<uint8_t>(obj.type) > static_cast<uint8_t>(SceneObjectType::ExternalMesh)) return std::nullopt;
        if (!r.read(obj.position) || !is_finite(obj.position)) return std::nullopt;
        if (!r.read(obj.rotation) || !is_finite(obj.rotation)) return std::nullopt;
        if (!r.read(obj.scale) || !is_finite(obj.scale)) return std::nullopt;
        if (!r.read(obj.group_mask)) return std::nullopt;
        if (!r.read_str(obj.mesh_asset_id)) return std::nullopt;

        uint8_t u8 = 0;
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.generator.kind = static_cast<GeneratorKind>(u8);
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.generator.turned_on = (u8 != 0);
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.generator.unlimited = (u8 != 0);
        if (!r.read(obj.generator.count) || obj.generator.count < 0) return std::nullopt;
        if (!r.read(obj.generator.seconds_per_item) || !is_finite(obj.generator.seconds_per_item) || obj.generator.seconds_per_item <= 0.0f) return std::nullopt;
        if (!r.read(obj.generator.size) || !is_finite(obj.generator.size) || obj.generator.size <= 0.0f) return std::nullopt;
        if (!r.read(obj.generator.box_dimensions) || !is_finite(obj.generator.box_dimensions)) return std::nullopt;
        if (!r.read(u8) || u8 > 2) return std::nullopt;
        obj.generator.color_mode = static_cast<ColorMode>(u8);
        if (!r.read(u8) || (u8 > 6 && u8 != 255)) return std::nullopt;
        obj.generator.fixed_color = static_cast<ColorId>(u8);

        if (!r.read(u8) || u8 > 1) return std::nullopt;

        obj.track.kind = static_cast<TrackKind>(u8);
        if (!r.read(obj.track.start_pos) || !is_finite(obj.track.start_pos)) return std::nullopt;
        if (!r.read(obj.track.finish_pos) || !is_finite(obj.track.finish_pos)) return std::nullopt;
        if (!r.read(obj.track.start_width) || !is_finite(obj.track.start_width) || obj.track.start_width <= 0.0f) return std::nullopt;
        if (!r.read(obj.track.finish_width) || !is_finite(obj.track.finish_width) || obj.track.finish_width <= 0.0f) return std::nullopt;
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.track.start_orientation = static_cast<TrackOrientation>(u8);
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.track.finish_orientation = static_cast<TrackOrientation>(u8);
        if (!r.read(obj.track.sections) || obj.track.sections < 1 || obj.track.sections > 10000) return std::nullopt;
        if (!r.read(obj.track.conveyor_speed) || !is_finite(obj.track.conveyor_speed)) return std::nullopt;
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.track.has_left_wall = (u8 != 0);
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.track.has_right_wall = (u8 != 0);
        if (!r.read(obj.track.wall_stack_count) || obj.track.wall_stack_count < 0) return std::nullopt;
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.track.motor.enabled = (u8 != 0);
        if (!r.read(u8) || u8 > 1) return std::nullopt;
        obj.track.motor.reversed = (u8 != 0);
        if (!r.read(obj.track.motor.cogs) || obj.track.motor.cogs < 1) return std::nullopt;
        if (!r.read(obj.track.motor.frequency) || !is_finite(obj.track.motor.frequency) || obj.track.motor.frequency < 0.0f) return std::nullopt;
        std::string prof_str;
        if (!r.read_str(prof_str)) return std::nullopt;
        if (!prof_str.empty()) {
            auto prof = TrackProfile2D::parse(prof_str);
            if (!prof) return std::nullopt;
            obj.track.cross_section = *prof;
        }

        if (!r.read(u8) || u8 > 1) return std::nullopt;

        obj.lifter.kind = static_cast<LifterKind>(u8);
        if (!r.read(obj.lifter.width) || !is_finite(obj.lifter.width) || obj.lifter.width <= 0.0f) return std::nullopt;
        if (!r.read(obj.lifter.steps) || obj.lifter.steps < 1) return std::nullopt;
        if (!r.read(obj.lifter.step_height) || !is_finite(obj.lifter.step_height) || obj.lifter.step_height <= 0.0f) return std::nullopt;
        if (!r.read(obj.lifter.step_spacing) || !is_finite(obj.lifter.step_spacing) || obj.lifter.step_spacing <= 0.0f) return std::nullopt;
        if (!r.read(obj.lifter.frequency) || !is_finite(obj.lifter.frequency) || obj.lifter.frequency < 0.0f) return std::nullopt;
        if (!r.read(obj.lifter.rotation_deg) || !is_finite(obj.lifter.rotation_deg)) return std::nullopt;
        if (!r.read(obj.lifter.dump_direction) || !is_finite(obj.lifter.dump_direction)) return std::nullopt;

        uint32_t part_count = 0;
        if (!r.read(part_count) || part_count > kMaxObjects || part_count > r.remaining() / 16) return std::nullopt;
        obj.contraption.parts.reserve(part_count);
        for (uint32_t pi = 0; pi < part_count; ++pi) {
            ContraptionPart pt;
            if (!r.read_str(pt.name)) return std::nullopt;
            if (!r.read(u8) || u8 > 1) return std::nullopt;
            pt.type = static_cast<ContraptionPartType>(u8);
            if (!r.read(u8) || u8 > 1) return std::nullopt;
            pt.activation = static_cast<ActivationMethod>(u8);
            if (!r.read_str(pt.trigger_target)) return std::nullopt;
            if (!r.read(u8) || u8 > 3) return std::nullopt;
            pt.lifecycle = static_cast<LifecycleMode>(u8);

            uint32_t sh_count = 0;
            if (!r.read(sh_count) || sh_count > kMaxVerticesPerMesh || sh_count > r.remaining() / 25) return std::nullopt;
            pt.shapes.reserve(sh_count);
            for (uint32_t si = 0; si < sh_count; ++si) {
                ContraptionShape sh;
                if (!r.read(sh.point_count) || sh.point_count < 2 || sh.point_count > 4) return std::nullopt;
                for (uint8_t k = 0; k < sh.point_count; ++k) {
                    if (!r.read(sh.points[k]) || !is_finite(sh.points[k])) return std::nullopt;
                }
                pt.shapes.push_back(sh);
            }

            uint32_t tb_count = 0;
            if (!r.read(tb_count) || tb_count > 1000 || tb_count > r.remaining() / 2) return std::nullopt;
            pt.triggered_by.reserve(tb_count);
            for (uint32_t ti = 0; ti < tb_count; ++ti) {
                TriggerSelector sel;
                if (!r.read(u8) || u8 > 2) return std::nullopt;
                sel.kind = static_cast<TriggerEntityKind>(u8);
                if (!r.read(u8) || (u8 > 6 && u8 != 255)) return std::nullopt;
                sel.color = static_cast<ColorId>(u8);
                pt.triggered_by.push_back(sel);
            }

            uint32_t mv_count = 0;
            if (!r.read(mv_count) || mv_count > 10000 || mv_count > r.remaining() / 40) return std::nullopt;
            pt.movement.reserve(mv_count);
            for (uint32_t mi = 0; mi < mv_count; ++mi) {
                MovementOp op;
                if (!r.read(u8) || u8 > 3) return std::nullopt;
                op.type = static_cast<MovementOpType>(u8);
                if (!r.read(op.direction_or_axis) || !is_finite(op.direction_or_axis)) return std::nullopt;
                if (!r.read(op.origin) || !is_finite(op.origin)) return std::nullopt;
                if (!r.read(op.speed) || !is_finite(op.speed) || op.speed < 0.0f) return std::nullopt;
                if (!r.read(op.distance_or_angle) || !is_finite(op.distance_or_angle)) return std::nullopt;
                if (!r.read(op.pause_seconds) || !is_finite(op.pause_seconds) || op.pause_seconds < 0.0f) return std::nullopt;
                if (!r.read(op.rekindle_count) || op.rekindle_count < 0 || op.rekindle_count > kMaxRekindleCount) return std::nullopt;
                pt.movement.push_back(op);
            }
            obj.contraption.parts.push_back(std::move(pt));
        }
        scene.objects.push_back(std::move(obj));
    }

    for (std::size_t gi = 0; gi < 9; ++gi) {
        uint32_t gc = 0;
        if (!r.read(gc) || gc > kMaxObjects || gc > r.remaining() / 4) return std::nullopt;
        scene.groups[gi].reserve(gc);
        for (uint32_t ui = 0; ui < gc; ++ui) {
            std::string u;
            if (!r.read_str(u)) return std::nullopt;
            scene.groups[gi].push_back(std::move(u));
        }
    }

    uint32_t ac = 0;
    if (!r.read(ac) || ac > kMaxObjects || ac > r.remaining() / 8) return std::nullopt;
    for (uint32_t ai = 0; ai < ac; ++ai) {
        std::string ak, av;
        if (!r.read_str(ak) || !r.read_str(av)) return std::nullopt;
        scene.assets.emplace(std::move(ak), std::move(av));
    }

    uint32_t cam_count = 0;
    if (!r.read(cam_count) || cam_count > 1000 || cam_count > r.remaining() / 32) return std::nullopt;
    scene.cameras.reserve(cam_count);
    for (uint32_t i = 0; i < cam_count; ++i) {
        CameraSlot cam;
        if (!r.read_str(cam.name)) return std::nullopt;
        uint8_t is_main = 0;
        if (!r.read(is_main)) return std::nullopt;
        cam.is_main = (is_main != 0);
        if (!r.read(cam.position) || !is_finite(cam.position)) return std::nullopt;
        if (!r.read(cam.rotation) || !is_finite(cam.rotation)) return std::nullopt;
        scene.cameras.push_back(std::move(cam));
    }

    return scene;
}

} // namespace mrm::ir_io
