#include "mrm/app/PreviewRenderer.hpp"
#include "mrm/ir_io/types.hpp"

#ifdef MRM_HAS_UI_RENDER
#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/ui_render/VisualTheme.hpp"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

namespace mrm::app {

namespace {

struct RGBA {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

RGBA palette_rgba(physics::ColorId cid) noexcept {
    uint8_t idx = static_cast<uint8_t>(cid);
    if (idx < ir_io::kColorPalette.size()) {
        const auto& c = ir_io::kColorPalette[idx];
        return RGBA{c.r, c.g, c.b, c.a};
    }
    return RGBA{0xF1, 0xF5, 0xF9, 0xFF};
}

// CRC32 & Adler32 for standard uncompressed-deflate PNG writer
uint32_t crc32_update(uint32_t crc, const uint8_t* data, std::size_t len) noexcept {
    crc = ~crc;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

uint32_t adler32_calc(const uint8_t* data, std::size_t len) noexcept {
    uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void write_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void write_png_chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data) {
    write_be32(out, static_cast<uint32_t>(data.size()));
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    uint32_t crc = crc32_update(0, reinterpret_cast<const uint8_t*>(type), 4);
    if (!data.empty()) crc = crc32_update(crc, data.data(), data.size());
    write_be32(out, crc);
}

bool write_png_rgba(const std::filesystem::path& path, uint32_t w, uint32_t h, const std::vector<RGBA>& pixels) {
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<std::size_t>(h) * (1 + static_cast<std::size_t>(w) * 4));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0); // filter type 0 (None)
        const auto* row = reinterpret_cast<const uint8_t*>(&pixels[static_cast<std::size_t>(y) * w]);
        raw.insert(raw.end(), row, row + static_cast<std::size_t>(w) * 4);
    }

    // Zlib stream with uncompressed deflate blocks (max 65535 bytes each)
    std::vector<uint8_t> zlib;
    zlib.push_back(0x78);
    zlib.push_back(0x01);
    std::size_t pos = 0;
    while (pos < raw.size()) {
        std::size_t chunk = std::min<std::size_t>(65535, raw.size() - pos);
        bool last = (pos + chunk == raw.size());
        zlib.push_back(last ? 0x01 : 0x00);
        uint16_t len16 = static_cast<uint16_t>(chunk);
        uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zlib.push_back(static_cast<uint8_t>(len16 & 0xFF));
        zlib.push_back(static_cast<uint8_t>((len16 >> 8) & 0xFF));
        zlib.push_back(static_cast<uint8_t>(nlen16 & 0xFF));
        zlib.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xFF));
        zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos), raw.begin() + static_cast<std::ptrdiff_t>(pos + chunk));
        pos += chunk;
    }
    write_be32(zlib, adler32_calc(raw.data(), raw.size()));

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    write_be32(ihdr, w);
    write_be32(ihdr, h);
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    write_png_chunk(png, "IHDR", ihdr);
    write_png_chunk(png, "IDAT", zlib);
    write_png_chunk(png, "IEND", {});

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return ofs.good();
}

} // namespace

#ifdef MRM_HAS_UI_RENDER
#include "mrm/physics/GeometryCompiler.hpp"
#include "mrm/ui_render/VisualTheme.hpp"

namespace {
physics::Vec3 rotate_vec(const physics::Quat& q, const physics::Vec3& v) noexcept {
    float tx = 2.0f * (q.y * v.z - q.z * v.y);
    float ty = 2.0f * (q.z * v.x - q.x * v.z);
    float tz = 2.0f * (q.x * v.y - q.y * v.x);
    return {
        v.x + q.w * tx + (q.y * tz - q.z * ty),
        v.y + q.w * ty + (q.z * tx - q.x * tz),
        v.z + q.w * tz + (q.x * ty - q.y * tx)
    };
}
} // namespace

ui_render::RenderSceneSnapshot build_render_snapshot(const SceneSession& session) {
    ui_render::RenderSceneSnapshot snap;
    if (!session.has_world()) return snap;
    const auto& phys_snap = session.physics_world().GetSnapshot();
    for (const auto& b : phys_snap.bodies) {
        RGBA c = palette_rgba(b.color_id);
        ui_render::ColorRgba col{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f};
        if (b.kind == physics::EntityKind::Ball) {
            ui_render::BallInstance bi;
            bi.position = {b.pos.x, b.pos.y, b.pos.z};
            bi.rotation = {b.rot.x, b.rot.y, b.rot.z, b.rot.w};
            bi.radius = b.radius > 0.0f ? b.radius : 0.25f;
            bi.color = col;
            bi.entity_id = b.entity_id;
            snap.balls.push_back(bi);
        } else if (b.kind == physics::EntityKind::Box ||
                   b.kind == physics::EntityKind::Motor ||
                   b.kind == physics::EntityKind::Lifter ||
                   b.kind == physics::EntityKind::Contraption ||
                   b.kind == physics::EntityKind::Trigger ||
                   b.kind == physics::EntityKind::Killer) {
            physics::Vec3 off = rotate_vec(b.rot, b.local_center);
            ui_render::BoxInstance bx;
            bx.position = {b.pos.x + off.x, b.pos.y + off.y, b.pos.z + off.z};
            bx.rotation = {b.rot.x, b.rot.y, b.rot.z, b.rot.w};
            bx.half_extents = {
                b.half_extents.x > 0.0f ? b.half_extents.x : 0.25f,
                b.half_extents.y > 0.0f ? b.half_extents.y : 0.25f,
                b.half_extents.z > 0.0f ? b.half_extents.z : 0.25f
            };
            if (b.kind == physics::EntityKind::Trigger) {
                bx.color = {0.133f, 0.827f, 0.933f, 0.25f}; // Translucent cyan #22D3EE
            } else if (b.kind == physics::EntityKind::Killer) {
                bx.color = {0.937f, 0.267f, 0.267f, 0.30f}; // Hazard crimson #EF4444
            } else if (b.kind != physics::EntityKind::Box) {
                bx.color = {0.553f, 0.600f, 0.682f, 1.0f}; // Machined steel #8D99AE
            } else {
                bx.color = col;
            }
            bx.entity_id = b.entity_id;
            snap.boxes.push_back(bx);
        }
    }
    static const SceneSession* cached_session = nullptr;
    static uint64_t cached_rev = 0;
    static std::vector<ui_render::StaticMeshBatch> cached_static_meshes;
    if (cached_session != &session || cached_rev != session.revision()) {
        cached_session = &session;
        cached_rev = session.revision();
        cached_static_meshes.clear();
        uint64_t next_eid = 100000;
        for (const auto& obj : session.scene().objects) {
            if (obj.type == ir_io::SceneObjectType::Track || obj.type == ir_io::SceneObjectType::Treadmill) {
                bool is_tm = (obj.type == ir_io::SceneObjectType::Treadmill);
                physics::TrackSweepParams tsp;
                tsp.start_pos = {obj.track.start_pos.x, obj.track.start_pos.y, obj.track.start_pos.z};
                tsp.finish_pos = {obj.track.finish_pos.x, obj.track.finish_pos.y, obj.track.finish_pos.z};
                tsp.start_width = obj.track.start_width;
                tsp.finish_width = obj.track.finish_width;
                tsp.start_horizontal = (obj.track.start_orientation == ir_io::TrackOrientation::Horizontal);
                tsp.finish_horizontal = (obj.track.finish_orientation == ir_io::TrackOrientation::Horizontal);
                tsp.sections = static_cast<uint32_t>(std::max(1, obj.track.sections));
                tsp.profile.grid_size = obj.track.cross_section.grid_size > 0.0f ? obj.track.cross_section.grid_size : 10.0f;
                if (obj.track.cross_section.segments.empty()) {
                    tsp.profile.segments = {{0, 4, 2, 0}, {2, 0, 8, 0}, {8, 0, 10, 4}};
                } else {
                    for (const auto& s : obj.track.cross_section.segments) tsp.profile.segments.push_back({s.x0, s.y0, s.x1, s.y1});
                }
                auto compiled = physics::GeometryCompiler::CompileTrackSweep(tsp);
                ui_render::StaticMeshBatch batch;
                batch.positions.reserve(compiled.render_mesh.vertices.size() * 3);
                for (const auto& v : compiled.render_mesh.vertices) {
                    batch.positions.push_back(v.x);
                    batch.positions.push_back(v.y);
                    batch.positions.push_back(v.z);
                }
                batch.indices = std::move(compiled.render_mesh.indices);
                batch.color = is_tm ? ui_render::ColorRgba{0.118f, 0.133f, 0.161f, 1.0f}
                                    : ui_render::ColorRgba{0.169f, 0.188f, 0.227f, 1.0f};
                batch.entity_id = next_eid++;
                batch.material_kind = static_cast<uint32_t>(is_tm ? ui_render::theme::MaterialKind::ConveyorBelt : ui_render::theme::MaterialKind::StaticTracks);
                batch.conveyor_speed = is_tm ? obj.track.conveyor_speed : 0.0f;
                cached_static_meshes.push_back(std::move(batch));

                if (obj.track.has_left_wall || obj.track.has_right_wall) {
                    float wall_h = 2.0f * static_cast<float>(std::max(1, obj.track.wall_stack_count));
                    physics::TrackSweepParams wsp = tsp;
                    wsp.profile.grid_size = 10.0f;
                    wsp.profile.segments.clear();
                    if (obj.track.has_left_wall) wsp.profile.segments.push_back({0.0f, 0.0f, 0.0f, wall_h});
                    if (obj.track.has_right_wall) wsp.profile.segments.push_back({10.0f, 0.0f, 10.0f, wall_h});
                    auto wcomp = physics::GeometryCompiler::CompileTrackSweep(wsp);
                    ui_render::StaticMeshBatch wbatch;
                    wbatch.positions.reserve(wcomp.render_mesh.vertices.size() * 3);
                    for (const auto& v : wcomp.render_mesh.vertices) {
                        wbatch.positions.push_back(v.x);
                        wbatch.positions.push_back(v.y);
                        wbatch.positions.push_back(v.z);
                    }
                    wbatch.indices = std::move(wcomp.render_mesh.indices);
                    wbatch.color = {0.322f, 0.357f, 0.420f, 1.0f}; // Brushed aluminum #525B6B
                    wbatch.entity_id = next_eid++;
                    wbatch.material_kind = static_cast<uint32_t>(ui_render::theme::MaterialKind::TrackWalls);
                    cached_static_meshes.push_back(std::move(wbatch));
                }
            }
        }
    }
    snap.static_meshes = cached_static_meshes;

    for (const auto& obj : session.scene().objects) {
        ui_render::SceneObjectSummary sum;
        sum.uuid = obj.uuid;
        sum.name = obj.uuid;
        sum.position = {obj.position.x, obj.position.y, obj.position.z};
        switch (obj.type) {
            case ir_io::SceneObjectType::BallGenerator: sum.kind = ui_render::EntityKind::BallGenerator; break;
            case ir_io::SceneObjectType::BoxGenerator: sum.kind = ui_render::EntityKind::BoxGenerator; break;
            case ir_io::SceneObjectType::Killer: sum.kind = ui_render::EntityKind::Killer; break;
            case ir_io::SceneObjectType::Track: sum.kind = ui_render::EntityKind::Track; break;
            case ir_io::SceneObjectType::Treadmill: sum.kind = ui_render::EntityKind::Treadmill; break;
            case ir_io::SceneObjectType::StairstepLifter: sum.kind = ui_render::EntityKind::StairLifter; break;
            case ir_io::SceneObjectType::VerticalLifter: sum.kind = ui_render::EntityKind::VerticalLifter; break;
            default: sum.kind = ui_render::EntityKind::Contraption; break;
        }
        sum.track_start = {obj.track.start_pos.x, obj.track.start_pos.y, obj.track.start_pos.z};
        sum.track_finish = {obj.track.finish_pos.x, obj.track.finish_pos.y, obj.track.finish_pos.z};
        sum.track_width = obj.track.start_width;
        sum.track_finish_width = obj.track.finish_width;
        sum.track_speed = obj.track.conveyor_speed;
        sum.track_sections = obj.track.sections;
        if (!obj.track.cross_section.segments.empty()) {
            sum.profile_str = obj.track.cross_section.to_string();
        }
        sum.side_walls = obj.track.has_left_wall || obj.track.has_right_wall;
        sum.start_endcap = (obj.track.start_orientation == ir_io::TrackOrientation::Horizontal);
        sum.finish_endcap = (obj.track.finish_orientation == ir_io::TrackOrientation::Horizontal);
        sum.motor_enabled = obj.track.motor.enabled;
        sum.motor_reversed = obj.track.motor.reversed;
        sum.motor_cogs = obj.track.motor.cogs;
        sum.motor_frequency = obj.track.motor.frequency;
        sum.generator_on = obj.generator.turned_on;
        sum.generator_unlimited = obj.generator.unlimited;
        sum.generator_count = obj.generator.count;
        sum.seconds_per_item = obj.generator.seconds_per_item;
        sum.item_size = obj.generator.size;
        sum.color_mode = static_cast<uint8_t>(obj.generator.color_mode);
        sum.fixed_color = static_cast<uint8_t>(obj.generator.fixed_color);
        sum.lifter_height = obj.lifter.step_height;
        sum.lifter_angle = obj.lifter.rotation_deg;
        sum.lifter_steps = obj.lifter.steps;
        snap.editor_objects.push_back(std::move(sum));
    }
    return snap;
}
#endif

bool render_preview_png(const std::filesystem::path& out_path,
                        const SceneSession& session,
                        uint32_t width,
                        uint32_t height) {
    if (width < 16 || height < 16 || width > 8192 || height > 8192) return false;
    std::vector<RGBA> fb(static_cast<std::size_t>(width) * height);

    auto blend_px = [&](int x, int y, RGBA c) {
        if (x < 0 || y < 0 || x >= static_cast<int>(width) || y >= static_cast<int>(height)) return;
        auto& dst = fb[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
        float a = c.a / 255.0f;
        dst.r = static_cast<uint8_t>(std::clamp(dst.r * (1.0f - a) + c.r * a, 0.0f, 255.0f));
        dst.g = static_cast<uint8_t>(std::clamp(dst.g * (1.0f - a) + c.g * a, 0.0f, 255.0f));
        dst.b = static_cast<uint8_t>(std::clamp(dst.b * (1.0f - a) + c.b * a, 0.0f, 255.0f));
    };

    auto draw_rect = [&](int x0, int y0, int rw, int rh, RGBA c) {
        for (int y = y0; y < y0 + rh; ++y) {
            for (int x = x0; x < x0 + rw; ++x) blend_px(x, y, c);
        }
    };

    auto draw_line = [&](int x0, int y0, int x1, int y1, RGBA c) {
        int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true) {
            blend_px(x0, y0, c);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    };

    // 1. Studio gradient sky (#CBD5E1 -> #E2E8F0) & ground plane (#DDE3EA)
    uint32_t horizon = height * 45 / 100;
    for (uint32_t y = 0; y < height; ++y) {
        RGBA bg{};
        if (y < horizon) {
            float t = static_cast<float>(y) / static_cast<float>(horizon);
            bg = RGBA{static_cast<uint8_t>(0xCB + t * (0xE2 - 0xCB)),
                      static_cast<uint8_t>(0xD5 + t * (0xE8 - 0xD5)),
                      static_cast<uint8_t>(0xE1 + t * (0xF0 - 0xE1)), 255};
        } else {
            bg = RGBA{0xDD, 0xE3, 0xEA, 255};
        }
        std::fill_n(&fb[static_cast<std::size_t>(y) * width], width, bg);
    }

    // Simple isometric-perspective projection
    auto project = [&](float wx, float wy, float wz) -> std::pair<int, int> {
        float cx = wx - 5.0f;
        float cy = wy - 2.0f;
        float cz = wz - 12.0f;
        float rx = cx * 0.85f - cz * 0.35f;
        float ry = cy + cz * 0.25f;
        float depth = std::max(4.0f, 18.0f - cz * 0.4f);
        int sx = static_cast<int>(width * 0.5f + (rx / depth) * width * 0.7f);
        int sy = static_cast<int>(height * 0.55f - (ry / depth) * height * 0.9f);
        return {sx, sy};
    };

    // 2. 1m / 2m / 10m Perpendicular Square Reference Grid & X/Y/Z Origin Axes
    for (int i = -10; i <= 20; ++i) {
        uint8_t alpha = (i % 10 == 0) ? 115 : ((i % 2 == 0) ? 76 : 45);
        RGBA gc{0x64, 0x74, 0x8B, alpha};
        auto [x0, y0] = project(static_cast<float>(i), 0.0f, -10.0f);
        auto [x1, y1] = project(static_cast<float>(i), 0.0f, 10.0f);
        draw_line(x0, y0, x1, y1, gc);
    }
    for (int j = -10; j <= 10; ++j) {
        uint8_t alpha = (j % 10 == 0) ? 115 : ((j % 2 == 0) ? 76 : 45);
        RGBA gc{0x64, 0x74, 0x8B, alpha};
        auto [x0, y0] = project(-10.0f, 0.0f, static_cast<float>(j));
        auto [x1, y1] = project(20.0f, 0.0f, static_cast<float>(j));
        draw_line(x0, y0, x1, y1, gc);
    }
    auto [ox, oy] = project(0, 0, 0);
    auto [xx, xy] = project(3, 0, 0);
    auto [yx, yy] = project(0, 3, 0);
    auto [zx, zy] = project(0, 0, 3);
    draw_line(ox, oy, xx, xy, {0xEF, 0x44, 0x44, 255}); // X
    draw_line(ox, oy, yx, yy, {0x22, 0xC5, 0x5E, 255}); // Y
    draw_line(ox, oy, zx, zy, {0x3B, 0x82, 0xF6, 255}); // Z

    // 3. Static Tracks (3D ribbon), Walls (#525B6B), Treadmills (#1E2229 + chevrons), Triggers (#22D3EE), Killers (#EF4444)
    for (const auto& obj : session.scene().objects) {
        if (obj.type == ir_io::SceneObjectType::Track || obj.type == ir_io::SceneObjectType::Treadmill) {
            bool is_tm = (obj.type == ir_io::SceneObjectType::Treadmill);
            RGBA tc = is_tm ? RGBA{0x1E, 0x22, 0x29, 255} : RGBA{0x2B, 0x30, 0x3A, 255};
            for (int w = -8; w <= 8; ++w) {
                float off = static_cast<float>(w) * 0.08f;
                auto [sx, sy] = project(obj.track.start_pos.x, obj.track.start_pos.y, obj.track.start_pos.z + off);
                auto [fx, fy] = project(obj.track.finish_pos.x, obj.track.finish_pos.y, obj.track.finish_pos.z + off);
                draw_line(sx, sy, fx, fy, tc);
            }
            if (is_tm) {
                for (int c = 1; c < 6; ++c) {
                    float t = static_cast<float>(c) / 6.0f;
                    float mx = obj.track.start_pos.x + t * (obj.track.finish_pos.x - obj.track.start_pos.x);
                    float my = obj.track.start_pos.y + t * (obj.track.finish_pos.y - obj.track.start_pos.y);
                    float mz = obj.track.start_pos.z + t * (obj.track.finish_pos.z - obj.track.start_pos.z);
                    auto [cx, cy] = project(mx, my + 0.05f, mz);
                    draw_line(cx - 5, cy - 4, cx + 2, cy, {0x64, 0x74, 0x8B, 255});
                    draw_line(cx - 5, cy + 4, cx + 2, cy, {0x64, 0x74, 0x8B, 255});
                }
            }
            if (obj.track.has_left_wall || obj.track.has_right_wall) {
                auto [sx, sy] = project(obj.track.start_pos.x, obj.track.start_pos.y + 0.4f, obj.track.start_pos.z - 0.6f);
                auto [fx, fy] = project(obj.track.finish_pos.x, obj.track.finish_pos.y + 0.4f, obj.track.finish_pos.z - 0.6f);
                for (int t = -2; t <= 2; ++t) draw_line(sx, sy + t, fx, fy + t, {0x52, 0x5B, 0x6B, 255});
            }
        } else if (obj.type == ir_io::SceneObjectType::Contraption) {
            for (const auto& pt : obj.contraption.parts) {
                if (pt.type == ir_io::ContraptionPartType::Trigger) {
                    auto [tx, ty] = project(obj.position.x, obj.position.y, obj.position.z);
                    draw_rect(tx - 20, ty - 14, 40, 28, {0x22, 0xD3, 0xEE, 90});
                }
            }
        } else if (obj.type == ir_io::SceneObjectType::Killer) {
            auto [kx, ky] = project(obj.position.x, obj.position.y, obj.position.z);
            draw_rect(kx - 20, ky - 14, 40, 28, {0xEF, 0x44, 0x44, 140});
        }
    }

    // 4. Shaded 7-color Balls & Boxes from PhysicsWorld snapshot
    if (session.has_world()) {
    for (const auto& b : session.physics_world().GetSnapshot().bodies) {
        if (b.kind != physics::EntityKind::Ball && b.kind != physics::EntityKind::Box) continue;
        if (!std::isfinite(b.pos.x) || !std::isfinite(b.pos.y) || !std::isfinite(b.pos.z)) continue;
        auto [bx, by] = project(b.pos.x, b.pos.y, b.pos.z);
        RGBA c = palette_rgba(b.color_id);
        int rad = 7;
        if (b.kind == physics::EntityKind::Ball) {
            for (int dy = -rad; dy <= rad; ++dy) {
                for (int dx = -rad; dx <= rad; ++dx) {
                    int d2 = dx * dx + dy * dy;
                    if (d2 <= rad * rad) {
                        float shade = 0.7f + 0.3f * (1.0f - std::sqrt(static_cast<float>(d2)) / rad);
                        uint8_t r = static_cast<uint8_t>(c.r * shade);
                        uint8_t g = static_cast<uint8_t>(c.g * shade);
                        uint8_t bl = static_cast<uint8_t>(c.b * shade);
                        // Glossy specular highlight dot
                        if ((dx + rad / 3) * (dx + rad / 3) + (dy + rad / 3) * (dy + rad / 3) <= std::max(2, rad / 3)) {
                            r = g = bl = 255;
                        }
                        blend_px(bx + dx, by + dy, {r, g, bl, 255});
                    }
                }
            }
        } else {
            draw_rect(bx - rad, by - rad, rad * 2, rad * 2, c);
        }
    }
    }

    // 5. #11 Docked HUD & White Hotkey Badges with 3x5 bitmap glyphs
    static constexpr uint16_t kGlyphs[10] = {
        0b110'101'110'101'110, // B
        0b101'101'010'101'101, // X
        0b101'101'110'101'101, // K
        0b111'010'010'010'010, // T
        0b101'101'010'010'010, // Y
        0b110'101'110'101'101, // R
        0b101'101'101'101'010, // V
        0b110'101'110'100'100, // P
        0b111'100'100'100'111, // C
        0b111'100'111'001'111  // S
    };
    draw_rect(12, 60, 170, static_cast<int>(height) - 80, {0x1E, 0x29, 0x3B, 220}); // Left dock
    draw_rect(static_cast<int>(width) - 210, 60, 198, static_cast<int>(height) - 80, {0x1E, 0x29, 0x3B, 220}); // Right dock
    draw_rect(static_cast<int>(width) / 2 - 180, 12, 360, 36, {0x0F, 0x17, 0x2A, 230}); // Top-center transport bar
    for (int i = 0; i < 10; ++i) {
        int by = 76 + i * 38;
        draw_rect(22, by, 150, 28, {0x33, 0x41, 0x55, 255});
        draw_rect(24, by + 2, 24, 24, {0xF8, 0xFA, 0xFC, 255}); // White hotkey badge
        uint16_t g = kGlyphs[i];
        for (int gy = 0; gy < 5; ++gy) {
            for (int gx = 0; gx < 3; ++gx) {
                if ((g >> ((4 - gy) * 3 + (2 - gx))) & 1) {
                    draw_rect(29 + gx * 4, by + 6 + gy * 3, 3, 3, {0x0F, 0x17, 0x2A, 255});
                }
            }
        }
    }

    return write_png_rgba(out_path, width, height, fb);
}

} // namespace mrm::app
