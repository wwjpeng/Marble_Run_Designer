#include "mrm/ir_io/legacy_parser.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <unordered_set>

namespace mrm::ir_io {

namespace {

std::string_view trim(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    return sv;
}

std::string to_lower(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string fmt_float(float v) {
    char buf[64];
    auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, ptr);
}

template <typename Fn>
void for_each_split(std::string_view sv, char delim, Fn&& fn) {
    std::size_t start = 0;
    while (start <= sv.size()) {
        auto pos = sv.find(delim, start);
        if (pos == std::string_view::npos) {
            if (!fn(sv.substr(start))) return;
            break;
        }
        if (!fn(sv.substr(start, pos - start))) return;
        start = pos + 1;
    }
}

bool parse_float(std::string_view sv, float& out) {
    sv = trim(sv);
    if (sv.empty()) return false;
    float v = 0.0f;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), v);
    if (ec != std::errc{} || ptr != sv.data() + sv.size() || !is_finite(v)) return false;
    out = v;
    return true;
}

bool parse_int32(std::string_view sv, int32_t& out) {
    sv = trim(sv);
    if (sv.empty()) return false;
    int32_t v = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), v);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) return false;
    out = v;
    return true;
}

bool is_zero_vec(const Vec3& v) noexcept {
    return (v.x * v.x + v.y * v.y + v.z * v.z) < 1e-12f;
}

bool parse_vec3_raw(std::string_view sv, Vec3& out) {
    float vals[3]{};
    int idx = 0;
    bool ok = true;
    for_each_split(sv, ',', [&](std::string_view part) {
        if (idx >= 3 || !parse_float(part, vals[idx])) {
            ok = false;
            return false;
        }
        ++idx;
        return true;
    });
    if (!ok || idx != 3) return false;
    out = Vec3{vals[0], vals[1], vals[2]};
    return is_finite(out);
}

bool parse_dsl_point(std::string_view sv, Vec3& out_world) {
    float vals[3]{0.0f, 0.0f, 0.0f};
    int idx = 0;
    bool ok = true;
    for_each_split(sv, ',', [&](std::string_view part) {
        if (idx >= 3 || !parse_float(part, vals[idx])) {
            ok = false;
            return false;
        }
        ++idx;
        return true;
    });
    if (!ok || (idx != 2 && idx != 3)) return false;
    out_world = dsl_to_world(Vec3{vals[0], vals[1], vals[2]});
    return is_finite(out_world);
}

std::optional<Vec3> direction_token_to_world(std::string_view token) {
    std::string low = to_lower(trim(token));
    if (low == "up") return dsl_to_world({0.0f, 0.0f, 1.0f});
    if (low == "down") return dsl_to_world({0.0f, 0.0f, -1.0f});
    if (low == "north") return dsl_to_world({0.0f, 1.0f, 0.0f});
    if (low == "south") return dsl_to_world({0.0f, -1.0f, 0.0f});
    if (low == "east") return dsl_to_world({1.0f, 0.0f, 0.0f});
    if (low == "west") return dsl_to_world({-1.0f, 0.0f, 0.0f});
    Vec3 v_dsl{};
    if (parse_vec3_raw(token, v_dsl) && !is_zero_vec(v_dsl)) return dsl_to_world(v_dsl);
    return std::nullopt;
}

std::optional<std::vector<TriggerSelector>> parse_triggered_by(std::string_view sv) {
    std::vector<TriggerSelector> out;
    bool ok = true;
    for_each_split(sv, ',', [&](std::string_view item) {
        std::string low = to_lower(trim(item));
        if (low.empty()) return true;
        if (low == "contraption") {
            out.push_back(TriggerSelector{TriggerEntityKind::Contraption, ColorId::Any});
            return true;
        }
        auto sp = low.find(' ');
        if (sp == std::string::npos) {
            if (low == "ball") out.push_back({TriggerEntityKind::Ball, ColorId::Any});
            else if (low == "box") out.push_back({TriggerEntityKind::Box, ColorId::Any});
            else { ok = false; return false; }
            return true;
        }
        auto col = parse_color(low.substr(0, sp));
        std::string_view kind_word = trim(std::string_view(low).substr(sp + 1));
        if (!col) { ok = false; return false; }
        if (kind_word == "ball") out.push_back({TriggerEntityKind::Ball, *col});
        else if (kind_word == "box") out.push_back({TriggerEntityKind::Box, *col});
        else { ok = false; return false; }
        return true;
    });
    if (!ok || out.empty()) return std::nullopt;
    return out;
}

std::string sanitize_legacy_token(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '|' || c == ';' || c == '^' || c == '\n' || c == '\r') out.push_back('_');
        else out.push_back(c);
    }
    return out;
}

} // namespace

std::optional<ContraptionDef> parse_contraption_dsl(std::string_view text, std::string* out_error) {
    if (text.size() > kMaxInputBytes) {
        if (out_error) *out_error = "Contraption DSL exceeds 16MB limit (INV-06)";
        return std::nullopt;
    }

    ContraptionDef def;
    ContraptionPart current;
    bool has_part = false;
    bool saw_header = false;
    std::size_t total_vertices = 0;
    std::unordered_set<std::string> part_names;
    bool failed = false;

    auto fail = [&](std::string msg) {
        if (out_error) *out_error = std::move(msg);
        failed = true;
        return false;
    };

    auto flush_part = [&]() -> bool {
        if (!has_part) return true;
        if (def.parts.size() >= kMaxObjects) return fail("Contraption part count exceeds 50,000 limit (INV-06)");
        if (current.name.empty()) return fail("Contraption part missing 'name'");
        if (!part_names.insert(current.name).second) return fail("Duplicate contraption part name: " + current.name);
        if (current.triggered_by.empty()) {
            current.triggered_by.push_back({TriggerEntityKind::Ball, ColorId::Any});
            current.triggered_by.push_back({TriggerEntityKind::Box, ColorId::Any});
        }
        def.parts.push_back(std::move(current));
        current = ContraptionPart{};
        has_part = false;
        return true;
    };

    for_each_split(text, '\n', [&](std::string_view raw_line) {
        auto line = trim(raw_line);
        if (line.empty() || line.front() == '#') return true;

        std::string low = to_lower(line);
        if (!saw_header) {
            if (low == "contraption") {
                saw_header = true;
                return true;
            }
            return fail("Missing 'contraption' header");
        }

        auto colon = line.find(':');
        if (colon == std::string_view::npos) {
            if (!has_part) return fail("Lifecycle flag before first 'name:'");
            if (low == "onetime") current.lifecycle = LifecycleMode::OneTimeHold;
            else if (low == "reset") current.lifecycle = LifecycleMode::ResetToOrigin;
            else if (low == "destroy") current.lifecycle = LifecycleMode::DestroyOnEnd;
            else return fail("Unknown directive in Contraption DSL: " + std::string(line));
            return true;
        }

        std::string key = to_lower(trim(line.substr(0, colon)));
        std::string_view val = trim(line.substr(colon + 1));

        if (key == "name") {
            if (!flush_part()) return false;
            has_part = true;
            current.name = std::string(val);
            return true;
        }

        if (!has_part) return fail("Property '" + key + "' before first 'name:'");

        if (key == "type") {
            std::string vlow = to_lower(val);
            if (vlow == "trigger") current.type = ContraptionPartType::Trigger;
            else if (vlow == "track") current.type = ContraptionPartType::Track;
            else return fail("Invalid part type: " + std::string(val));
        } else if (key == "activationmethod") {
            std::string vlow = to_lower(val);
            if (vlow == "trigger") current.activation = ActivationMethod::Trigger;
            else if (vlow == "autostart") current.activation = ActivationMethod::Autostart;
            else return fail("Invalid activationmethod: " + std::string(val));
        } else if (key == "triggerthisname") {
            current.trigger_target = std::string(val);
        } else if (key == "triggeredby") {
            auto sel = parse_triggered_by(val);
            if (!sel) return fail("Invalid triggeredby selector: " + std::string(val));
            current.triggered_by = std::move(*sel);
        } else if (key == "shape") {
            std::vector<Vec3> pts;
            std::size_t pos = 0;
            while (pos < val.size()) {
                auto next = val.find(" to ", pos);
                auto token = (next == std::string_view::npos) ? val.substr(pos) : val.substr(pos, next - pos);
                Vec3 p{};
                if (!parse_dsl_point(token, p)) return fail("Invalid shape point in Contraption DSL");
                pts.push_back(p);
                if (next == std::string_view::npos) break;
                pos = next + 4;
            }
            if (pts.size() < 2 || pts.size() > 4) return fail("Shape must have 2, 3, or 4 points");
            total_vertices += pts.size();
            if (total_vertices > kMaxVerticesPerMesh) return fail("Contraption vertex count exceeds 500k limit (INV-06)");
            ContraptionShape sh;
            sh.point_count = static_cast<uint8_t>(pts.size());
            for (std::size_t i = 0; i < pts.size(); ++i) sh.points[i] = pts[i];
            current.shapes.push_back(sh);
        } else if (key == "slide" || key == "rotate" || key == "pause" || key == "rekindle") {
            MovementOp op;
            if (key == "slide") op.type = MovementOpType::Slide;
            else if (key == "rotate") op.type = MovementOpType::Rotate;
            else if (key == "pause") op.type = MovementOpType::Pause;
            else op.type = MovementOpType::Rekindle;

            bool op_ok = true;
            for_each_split(val, ' ', [&](std::string_view param) {
                param = trim(param);
                if (param.empty()) return true;
                auto gt = param.find('>');
                if (gt == std::string_view::npos) { op_ok = false; return fail("Invalid movement param: " + std::string(param)); }
                std::string pk = to_lower(trim(param.substr(0, gt)));
                std::string_view pv = trim(param.substr(gt + 1));

                if (pk == "direction") {
                    auto d = direction_token_to_world(pv);
                    if (!d) { op_ok = false; return fail("Invalid direction: " + std::string(pv)); }
                    op.direction_or_axis = *d;
                } else if (pk == "axis") {
                    Vec3 ax{};
                    if (!parse_vec3_raw(pv, ax) || is_zero_vec(ax)) { op_ok = false; return fail("Invalid or zero axis"); }
                    op.direction_or_axis = dsl_to_world(ax);
                } else if (pk == "origin") {
                    Vec3 orig{};
                    if (!parse_vec3_raw(pv, orig)) { op_ok = false; return fail("Invalid origin"); }
                    op.origin = dsl_to_world(orig);
                } else if (pk == "speed" || pk == "rotationspeed") {
                    if (!parse_float(pv, op.speed) || op.speed <= 0.0f) { op_ok = false; return fail("Invalid or non-positive speed"); }
                } else if (pk == "distance" || pk == "angle") {
                    if (!parse_float(pv, op.distance_or_angle)) { op_ok = false; return fail("Invalid distance/angle"); }
                } else if (pk == "time") {
                    if (!parse_float(pv, op.pause_seconds) || op.pause_seconds < 0.0f) { op_ok = false; return fail("Invalid or negative pause time"); }
                } else if (pk == "rekindlecount") {
                    if (!parse_int32(pv, op.rekindle_count) || op.rekindle_count < 0 || op.rekindle_count > kMaxRekindleCount) {
                        op_ok = false;
                        return fail("rekindlecount out of range [0, 1000] (INV-06)");
                    }
                } else {
                    op_ok = false;
                    return fail("Unknown movement parameter: " + pk);
                }
                return true;
            });
            if (!op_ok) return false;
            current.movement.push_back(op);
        } else {
            return fail("Unknown Contraption DSL key: " + key);
        }
        return true;
    });

    if (failed) return std::nullopt;
    if (!flush_part()) return std::nullopt;
    if (!saw_header || def.parts.empty()) {
        if (out_error && out_error->empty()) *out_error = "No contraption parts parsed";
        return std::nullopt;
    }

    // Referential integrity check for triggerthisname
    for (const auto& p : def.parts) {
        if (!p.trigger_target.empty() && part_names.find(p.trigger_target) == part_names.end()) {
            if (out_error) *out_error = "triggerthisname target not found: " + p.trigger_target;
            return std::nullopt;
        }
    }
    return def;
}

std::string export_contraption_dsl(const ContraptionDef& def) {
    std::string out = "contraption\n";
    for (const auto& part : def.parts) {
        out += "name: " + sanitize_legacy_token(part.name) + "\n";
        out += "type: " + std::string(part.type == ContraptionPartType::Trigger ? "trigger" : "track") + "\n";
        out += "activationmethod: " + std::string(part.activation == ActivationMethod::Trigger ? "trigger" : "autostart") + "\n";
        if (!part.trigger_target.empty()) {
            out += "triggerthisname: " + sanitize_legacy_token(part.trigger_target) + "\n";
        }
        for (const auto& sh : part.shapes) {
            out += "shape: ";
            for (uint8_t i = 0; i < sh.point_count; ++i) {
                Vec3 p_dsl = world_to_dsl(sh.points[i]);
                if (i > 0) out += " to ";
                out += fmt_float(p_dsl.x) + "," + fmt_float(p_dsl.y) + "," + fmt_float(p_dsl.z);
            }
            out += "\n";
        }
        for (const auto& op : part.movement) {
            if (op.type == MovementOpType::Slide) {
                Vec3 d = world_to_dsl(op.direction_or_axis);
                out += "slide: direction>" + fmt_float(d.x) + "," + fmt_float(d.y) + "," + fmt_float(d.z) +
                       " speed>" + fmt_float(op.speed) + " distance>" + fmt_float(op.distance_or_angle) + "\n";
            } else if (op.type == MovementOpType::Rotate) {
                Vec3 o = world_to_dsl(op.origin);
                Vec3 a = world_to_dsl(op.direction_or_axis);
                out += "rotate: origin>" + fmt_float(o.x) + "," + fmt_float(o.y) + "," + fmt_float(o.z) +
                       " axis>" + fmt_float(a.x) + "," + fmt_float(a.y) + "," + fmt_float(a.z) +
                       " angle>" + fmt_float(op.distance_or_angle) + " rotationspeed>" + fmt_float(op.speed) + "\n";
            } else if (op.type == MovementOpType::Pause) {
                out += "pause: time>" + fmt_float(op.pause_seconds) + "\n";
            } else if (op.type == MovementOpType::Rekindle) {
                out += "rekindle: rekindlecount>" + std::to_string(op.rekindle_count) + "\n";
            }
        }
    }
    return out;
}

std::optional<SceneIR> parse_legacy_scene(std::string_view text, std::string* out_error) {
    if (text.size() > kMaxInputBytes) {
        if (out_error) *out_error = "Legacy scene exceeds 16MB limit (INV-06)";
        return std::nullopt;
    }

    // Skip optional leading # comments or profile: lines before beginscene
    auto begin_pos = text.find("beginscene");
    if (begin_pos == std::string_view::npos) {
        if (out_error) *out_error = "Missing beginscene envelope";
        return std::nullopt;
    }
    text = trim(text.substr(begin_pos));

    SceneIR scene;
    std::size_t obj_idx = 0;
    bool saw_begin = false;
    bool saw_end = false;
    bool failed = false;

    for_each_split(text, '|', [&](std::string_view rec) {
        rec = trim(rec);
        if (rec.empty()) return true;
        std::string low = to_lower(rec);
        if (!saw_begin) {
            if (low == "beginscene") { saw_begin = true; return true; }
            if (out_error) *out_error = "Missing beginscene";
            failed = true;
            return false;
        }
        if (low == "endscene") {
            saw_end = true;
            return false;
        }

        if (scene.objects.size() >= kMaxObjects) {
            if (out_error) *out_error = "Object count exceeds 50,000 limit (INV-06)";
            failed = true;
            return false;
        }

        std::string obj_type_str;
        std::string buildstring;
        Vec3 pos{0.0f, 0.0f, 0.0f};
        Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
        Vec3 start_pos{0.0f, 0.0f, 0.0f};
        Vec3 finish_pos{5.0f, 0.0f, 0.0f};
        TrackParams tr;
        GeneratorParams gen;

        for_each_split(rec, ';', [&](std::string_view field) {
            field = trim(field);
            auto colon = field.find(':');
            if (colon == std::string_view::npos) return true;
            std::string k = to_lower(trim(field.substr(0, colon)));
            std::string_view v = trim(field.substr(colon + 1));

            if (k == "object") obj_type_str = to_lower(v);
            else if (k == "buildstring") buildstring = std::string(v);
            else if (k == "position" || k == "pos") {
                if (!parse_vec3_raw(v, pos)) { failed = true; if (out_error) *out_error = "Invalid position"; return false; }
            } else if (k == "rotation" || k == "rot") {
                float qv[4]{};
                int qi = 0;
                bool qok = true;
                for_each_split(v, ',', [&](std::string_view p) {
                    if (qi >= 4 || !parse_float(p, qv[qi])) { qok = false; return false; }
                    ++qi;
                    return true;
                });
                if (!qok || qi != 4) { failed = true; if (out_error) *out_error = "Invalid rotation"; return false; }
                rot = Quat{qv[0], qv[1], qv[2], qv[3]};
            } else if (k == "startpos") {
                if (!parse_vec3_raw(v, start_pos)) { failed = true; if (out_error) *out_error = "Invalid startpos"; return false; }
            } else if (k == "finishpos") {
                if (!parse_vec3_raw(v, finish_pos)) { failed = true; if (out_error) *out_error = "Invalid finishpos"; return false; }
            } else if (k == "startwidth") {
                if (!parse_float(v, tr.start_width) || tr.start_width <= 0.0f) { failed = true; if (out_error) *out_error = "Invalid startwidth"; return false; }
            } else if (k == "finishwidth") {
                if (!parse_float(v, tr.finish_width) || tr.finish_width <= 0.0f) { failed = true; if (out_error) *out_error = "Invalid finishwidth"; return false; }
            } else if (k == "startorientation") {
                std::string vl = to_lower(v);
                if (vl == "v" || vl == "vertical") tr.start_orientation = TrackOrientation::Vertical;
                else if (vl == "h" || vl == "horizontal") tr.start_orientation = TrackOrientation::Horizontal;
                else { failed = true; if (out_error) *out_error = "Invalid startorientation"; return false; }
            } else if (k == "finishorientation") {
                std::string vl = to_lower(v);
                if (vl == "v" || vl == "vertical") tr.finish_orientation = TrackOrientation::Vertical;
                else if (vl == "h" || vl == "horizontal") tr.finish_orientation = TrackOrientation::Horizontal;
                else { failed = true; if (out_error) *out_error = "Invalid finishorientation"; return false; }
            } else if (k == "sections") {
                if (!parse_int32(v, tr.sections) || tr.sections < 1 || tr.sections > 10000) { failed = true; if (out_error) *out_error = "Invalid sections"; return false; }
            } else if (k == "speed") {
                if (!parse_float(v, tr.conveyor_speed)) { failed = true; if (out_error) *out_error = "Invalid speed"; return false; }
            } else if (k == "crosssection" || k == "profile") {
                auto prof = TrackProfile2D::parse(v);
                if (!prof) { failed = true; if (out_error) *out_error = "Invalid profile"; return false; }
                tr.cross_section = *prof;
            } else if (k == "walls") {
                std::string vl = to_lower(v);
                tr.has_left_wall = (vl == "both" || vl == "left" || vl == "1" || vl == "true");
                tr.has_right_wall = (vl == "both" || vl == "right" || vl == "1" || vl == "true");
            } else if (k == "motor") { tr.motor.enabled = (to_lower(v) == "1" || to_lower(v) == "true"); }
            else if (k == "reversed") { tr.motor.reversed = (to_lower(v) == "1" || to_lower(v) == "true"); }
            else if (k == "cogs") {
                if (!parse_int32(v, tr.motor.cogs) || tr.motor.cogs < 1) { failed = true; if (out_error) *out_error = "Invalid cogs"; return false; }
            } else if (k == "frequency") {
                if (!parse_float(v, tr.motor.frequency) || tr.motor.frequency < 0.0f) { failed = true; if (out_error) *out_error = "Invalid frequency"; return false; }
            } else if (k == "turnedon") { gen.turned_on = (to_lower(v) == "1" || to_lower(v) == "true"); }
            else if (k == "unlimited") { gen.unlimited = (to_lower(v) == "1" || to_lower(v) == "true"); }
            else if (k == "count") {
                if (!parse_int32(v, gen.count) || gen.count < 0) { failed = true; if (out_error) *out_error = "Invalid count"; return false; }
            } else if (k == "secondsperitem") {
                if (!parse_float(v, gen.seconds_per_item) || gen.seconds_per_item <= 0.0f) { failed = true; if (out_error) *out_error = "Invalid secondsperitem"; return false; }
            } else if (k == "size") {
                if (!parse_float(v, gen.size) || gen.size <= 0.0f) { failed = true; if (out_error) *out_error = "Invalid size"; return false; }
            } else if (k == "color") {
                auto c = parse_color(v);
                if (!c) { failed = true; if (out_error) *out_error = "Invalid color"; return false; }
                gen.fixed_color = *c;
            } else if (k == "colormode") {
                std::string vl = to_lower(v);
                if (vl == "random") gen.color_mode = ColorMode::Random;
                else if (vl == "sizemapped") gen.color_mode = ColorMode::SizeMapped;
                else if (vl == "fixed") gen.color_mode = ColorMode::Fixed;
                else { failed = true; if (out_error) *out_error = "Invalid colormode"; return false; }
            }
            return true;
        });
        if (failed) return false;

        if (obj_type_str == "maincamera" || obj_type_str == "customcamera") {
            CameraSlot cam;
            cam.name = (obj_type_str == "maincamera") ? "main" : ("custom_" + std::to_string(scene.cameras.size()));
            cam.is_main = (obj_type_str == "maincamera");
            cam.position = pos;
            cam.rotation = rot;
            scene.cameras.push_back(cam);
            return true;
        }

        SceneObject obj;
        obj.uuid = "legacy_" + std::to_string(++obj_idx);
        obj.position = pos;
        obj.rotation = rot;

        if (obj_type_str == "track") {
            obj.type = SceneObjectType::Track;
            obj.track = tr;
            obj.track.kind = TrackKind::Track;
            obj.track.start_pos = start_pos;
            obj.track.finish_pos = finish_pos;
        } else if (obj_type_str == "treadmill") {
            obj.type = SceneObjectType::Treadmill;
            obj.track = tr;
            obj.track.kind = TrackKind::Treadmill;
            obj.track.start_pos = start_pos;
            obj.track.finish_pos = finish_pos;
        } else if (obj_type_str == "ball") {
            obj.type = SceneObjectType::BallGenerator;
            obj.generator = gen;
            obj.generator.kind = GeneratorKind::Ball;
        } else if (obj_type_str == "box") {
            obj.type = SceneObjectType::BoxGenerator;
            obj.generator = gen;
            obj.generator.kind = GeneratorKind::Box;
        } else if (obj_type_str == "contraption") {
            obj.type = SceneObjectType::Contraption;
            if (!buildstring.empty()) {
                std::replace(buildstring.begin(), buildstring.end(), '^', '\n');
                auto def = parse_contraption_dsl(buildstring, out_error);
                if (!def) { failed = true; return false; }
                obj.contraption = std::move(*def);
            }
        } else {
            return true;
        }

        scene.objects.push_back(std::move(obj));
        return true;
    });

    if (failed || !saw_begin || !saw_end) {
        if (out_error && out_error->empty()) *out_error = "Invalid beginscene/endscene envelope";
        return std::nullopt;
    }
    return scene;
}

std::string export_legacy_scene(const SceneIR& scene, std::vector<std::string>* out_warnings) {
    std::string out = "beginscene";
    for (const auto& obj : scene.objects) {
        switch (obj.type) {
            case SceneObjectType::Track:
            case SceneObjectType::Treadmill: {
                bool is_tm = (obj.type == SceneObjectType::Treadmill);
                out += std::string("|object:") + (is_tm ? "treadmill" : "track") +
                       ";startpos:" + fmt_float(obj.track.start_pos.x) + "," + fmt_float(obj.track.start_pos.y) + "," + fmt_float(obj.track.start_pos.z) +
                       ";finishpos:" + fmt_float(obj.track.finish_pos.x) + "," + fmt_float(obj.track.finish_pos.y) + "," + fmt_float(obj.track.finish_pos.z) +
                       ";startwidth:" + fmt_float(obj.track.start_width) + ";finishwidth:" + fmt_float(obj.track.finish_width) +
                       ";startorientation:" + (obj.track.start_orientation == TrackOrientation::Vertical ? "V" : "H") +
                       ";finishorientation:" + (obj.track.finish_orientation == TrackOrientation::Vertical ? "V" : "H") +
                       ";sections:" + std::to_string(obj.track.sections);
                if (is_tm) out += ";speed:" + fmt_float(obj.track.conveyor_speed);
                if (!obj.track.cross_section.segments.empty()) out += ";profile:" + obj.track.cross_section.to_string();
                if (obj.track.has_left_wall && obj.track.has_right_wall) out += ";walls:both";
                else if (obj.track.has_left_wall) out += ";walls:left";
                else if (obj.track.has_right_wall) out += ";walls:right";
                if (obj.track.motor.enabled) {
                    out += ";motor:1;reversed:" + std::string(obj.track.motor.reversed ? "1" : "0") +
                           ";cogs:" + std::to_string(obj.track.motor.cogs) + ";frequency:" + fmt_float(obj.track.motor.frequency);
                }
                break;
            }
            case SceneObjectType::BallGenerator:
            case SceneObjectType::BoxGenerator: {
                bool is_box = (obj.type == SceneObjectType::BoxGenerator);
                const char* cm = (obj.generator.color_mode == ColorMode::Random) ? "random"
                               : (obj.generator.color_mode == ColorMode::SizeMapped ? "sizemapped" : "fixed");
                out += std::string("|object:") + (is_box ? "box" : "ball") +
                       ";position:" + fmt_float(obj.position.x) + "," + fmt_float(obj.position.y) + "," + fmt_float(obj.position.z) +
                       ";turnedon:" + (obj.generator.turned_on ? "1" : "0") +
                       ";unlimited:" + (obj.generator.unlimited ? "1" : "0") +
                       ";count:" + std::to_string(obj.generator.count) +
                       ";size:" + fmt_float(obj.generator.size) + ";secondsperitem:" + fmt_float(obj.generator.seconds_per_item) +
                       ";colormode:" + cm + ";color:" + std::string(color_to_string(obj.generator.fixed_color));
                break;
            }
            case SceneObjectType::Contraption: {
                std::string dsl = export_contraption_dsl(obj.contraption);
                std::replace(dsl.begin(), dsl.end(), '\n', '^');
                out += "|object:contraption;position:" + fmt_float(obj.position.x) + "," + fmt_float(obj.position.y) + "," + fmt_float(obj.position.z) +
                       ";buildstring:" + dsl;
                break;
            }
            case SceneObjectType::Killer:
            case SceneObjectType::StairstepLifter:
            case SceneObjectType::VerticalLifter:
            case SceneObjectType::ExternalMesh:
                if (out_warnings) {
                    out_warnings->push_back("Skipped non-legacy object '" + obj.uuid + "' during legacy export");
                }
                break;
        }
    }
    for (const auto& cam : scene.cameras) {
        out += std::string("|object:") + (cam.is_main ? "maincamera" : "customcamera") +
               ";position:" + fmt_float(cam.position.x) + "," + fmt_float(cam.position.y) + "," + fmt_float(cam.position.z) +
               ";rotation:" + fmt_float(cam.rotation.x) + "," + fmt_float(cam.rotation.y) + "," + fmt_float(cam.rotation.z) + "," + fmt_float(cam.rotation.w);
    }
    out += "|endscene";
    return out;
}

} // namespace mrm::ir_io
