#include "mrm/physics/GeometryCompiler.hpp"

#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Core/StreamWrapper.h>

#include <algorithm>
#include <cmath>
#include <limits>

#define ENABLE_VHACD_IMPLEMENTATION 1
#include "VHACD.h"

namespace mrm::physics {

namespace {

constexpr float kPi = 3.14159265358979323846f;

JPH::Vec3 ToJPH(const Vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
JPH::Float3 ToFloat3(const Vec3& v) { return JPH::Float3(v.x, v.y, v.z); }

Vec3 EvalHermite(const Vec3& p0, const Vec3& m0, const Vec3& p1, const Vec3& m1, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    float h10 = t3 - 2.0f * t2 + t;
    float h01 = -2.0f * t3 + 3.0f * t2;
    float h11 = t3 - t2;
    return p0 * h00 + m0 * h10 + p1 * h01 + m1 * h11;
}

Vec3 EvalHermiteTangent(const Vec3& p0, const Vec3& m0, const Vec3& p1, const Vec3& m1, float t) {
    float t2 = t * t;
    float dh00 = 6.0f * t2 - 6.0f * t;
    float dh10 = 3.0f * t2 - 4.0f * t + 1.0f;
    float dh01 = -6.0f * t2 + 6.0f * t;
    float dh11 = 3.0f * t2 - 2.0f * t;
    return (p0 * dh00 + m0 * dh10 + p1 * dh01 + m1 * dh11).Normalized();
}

} // namespace

CompiledTrackGeometry GeometryCompiler::CompileTrackSweep(const TrackSweepParams& params) {
    CompiledTrackGeometry out;
    uint32_t sections = std::max(1u, params.sections);
    float grid = params.profile.grid_size > 1e-4f ? params.profile.grid_size : 10.0f;

    Vec3 delta = params.finish_pos - params.start_pos;
    float chord = std::max(0.1f, delta.Length());

    // Build Hermite tangents
    Vec3 m0;
    if (params.start_tangent.has_value() && params.start_tangent->LengthSq() > 1e-8f) {
        m0 = params.start_tangent->Normalized() * chord;
    } else if (params.start_horizontal) {
        Vec3 h{delta.x, 0.0f, delta.z};
        m0 = h.LengthSq() > 1e-6f ? h.Normalized() * chord : Vec3{1.0f, 0.0f, 0.0f} * chord;
    } else {
        m0 = Vec3{0.0f, delta.y >= 0.0f ? chord : -chord, 0.0f};
    }
    Vec3 m1;
    if (params.finish_tangent.has_value() && params.finish_tangent->LengthSq() > 1e-8f) {
        m1 = params.finish_tangent->Normalized() * chord;
    } else if (params.finish_horizontal) {
        Vec3 h{delta.x, 0.0f, delta.z};
        m1 = h.LengthSq() > 1e-6f ? h.Normalized() * chord : Vec3{1.0f, 0.0f, 0.0f} * chord;
    } else {
        m1 = Vec3{0.0f, delta.y >= 0.0f ? chord : -chord, 0.0f};
    }

    // Sample spline frames using Up-aligned / Parallel Transport
    struct Frame {
        Vec3 pos;
        Vec3 tangent;
        Vec3 right;
        Vec3 up;
        float width;
    };
    std::vector<Frame> frames(sections + 1);
    out.section_tangents.resize(sections);

    Vec3 prev_up{0.0f, 1.0f, 0.0f};
    for (uint32_t i = 0; i <= sections; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sections);
        Frame& f = frames[i];
        f.pos = EvalHermite(params.start_pos, m0, params.finish_pos, m1, t);
        f.tangent = EvalHermiteTangent(params.start_pos, m0, params.finish_pos, m1, t);
        f.width = params.start_width + (params.finish_width - params.start_width) * t;

        // Parallel transport / up-aligned
        Vec3 up_cand = prev_up;
        if (std::abs(f.tangent.Dot(up_cand)) > 0.99f) {
            up_cand = Vec3{0.0f, 0.0f, 1.0f};
        }
        f.right = f.tangent.Cross(up_cand).Normalized();
        f.up = f.right.Cross(f.tangent).Normalized();
        prev_up = f.up;

        if (i < sections) {
            float t_mid = (static_cast<float>(i) + 0.5f) / static_cast<float>(sections);
            out.section_tangents[i] = EvalHermiteTangent(params.start_pos, m0, params.finish_pos, m1, t_mid);
        }
    }

    // Default U-channel profile if empty
    std::vector<ProfileSegment2D> segs = params.profile.segments;
    if (segs.empty()) {
        segs = {
            {0.0f, 2.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, grid, 0.0f},
            {grid, 0.0f, grid, 2.0f}
        };
    }

    JPH::VertexList jph_verts;
    JPH::IndexedTriangleList jph_tris;

    float ht = std::max(0.01f, params.half_thickness);

    for (const auto& seg : segs) {
        float dx = seg.x1 - seg.x0;
        float dy = seg.y1 - seg.y0;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len < 1e-4f) continue;

        // Normalize to [-0.5, 0.5] x [0, 1]
        float u0 = (seg.x0 / grid) - 0.5f;
        float v0 = (seg.y0 / grid);
        float u1 = (seg.x1 / grid) - 0.5f;
        float v1 = (seg.y1 / grid);

        // 2D segment normal (perpendicular in profile plane)
        float nx2 = -(v1 - v0);
        float ny2 = (u1 - u0);
        float nlen = std::sqrt(nx2 * nx2 + ny2 * ny2);
        if (nlen > 1e-6f) {
            nx2 /= nlen;
            ny2 /= nlen;
        }

        // RenderMesh: thin quad strip
        uint32_t render_base = static_cast<uint32_t>(out.render_mesh.vertices.size());
        for (uint32_t i = 0; i <= sections; ++i) {
            const Frame& f = frames[i];
            Vec3 p_a = f.pos + f.right * (u0 * f.width) + f.up * (v0 * f.width);
            Vec3 p_b = f.pos + f.right * (u1 * f.width) + f.up * (v1 * f.width);
            Vec3 n_w = (f.right * nx2 + f.up * ny2).Normalized();
            out.render_mesh.vertices.push_back(p_a);
            out.render_mesh.vertices.push_back(p_b);
            out.render_mesh.normals.push_back(n_w);
            out.render_mesh.normals.push_back(n_w);
        }
        for (uint32_t i = 0; i < sections; ++i) {
            uint32_t r0 = render_base + i * 2;
            uint32_t r1 = render_base + (i + 1) * 2;
            out.render_mesh.indices.push_back(r0);
            out.render_mesh.indices.push_back(r0 + 1);
            out.render_mesh.indices.push_back(r1 + 1);
            out.render_mesh.indices.push_back(r0);
            out.render_mesh.indices.push_back(r1 + 1);
            out.render_mesh.indices.push_back(r1);
        }

        // CollisionProxy: watertight thickened prism (±ht)
        uint32_t col_base = static_cast<uint32_t>(jph_verts.size());
        for (uint32_t i = 0; i <= sections; ++i) {
            const Frame& f = frames[i];
            Vec3 p_a = f.pos + f.right * (u0 * f.width) + f.up * (v0 * f.width);
            Vec3 p_b = f.pos + f.right * (u1 * f.width) + f.up * (v1 * f.width);
            Vec3 off = (f.right * nx2 + f.up * ny2).Normalized() * ht;

            // 4 vertices per section: a+, b+, b-, a-
            jph_verts.push_back(ToFloat3(p_a + off));
            jph_verts.push_back(ToFloat3(p_b + off));
            jph_verts.push_back(ToFloat3(p_b - off));
            jph_verts.push_back(ToFloat3(p_a - off));
        }

        auto add_quad = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t sec_idx) {
            jph_tris.push_back(JPH::IndexedTriangle(a, b, c, 0, sec_idx));
            jph_tris.push_back(JPH::IndexedTriangle(a, c, d, 0, sec_idx));
        };

        for (uint32_t i = 0; i < sections; ++i) {
            uint32_t c0 = col_base + i * 4;
            uint32_t c1 = col_base + (i + 1) * 4;
            // Top (+off)
            add_quad(c0 + 0, c0 + 1, c1 + 1, c1 + 0, i);
            // Bottom (-off)
            add_quad(c0 + 2, c0 + 3, c1 + 3, c1 + 2, i);
            // Side A
            add_quad(c0 + 3, c0 + 0, c1 + 0, c1 + 3, i);
            // Side B
            add_quad(c0 + 1, c0 + 2, c1 + 2, c1 + 1, i);
        }
        // Start & End caps
        add_quad(col_base + 3, col_base + 2, col_base + 1, col_base + 0, 0);
        uint32_t end_c = col_base + sections * 4;
        add_quad(end_c + 0, end_c + 1, end_c + 2, end_c + 3, sections - 1);
    }

    if (!jph_tris.empty()) {
        JPH::MeshShapeSettings mesh_settings(jph_verts, jph_tris);
        mesh_settings.mActiveEdgeCosThresholdAngle = std::cos(5.0f * kPi / 180.0f);
        mesh_settings.mPerTriangleUserData = true;
        auto res = mesh_settings.Create();
        if (res.IsValid()) {
            out.collision_shape = res.Get();
        }
    }
    return out;
}

JPH::ShapeRefC GeometryCompiler::CompileBoxRect(const Vec3& min_pt, const Vec3& max_pt) {
    Vec3 half{
        std::max(0.03f, 0.5f * std::abs(max_pt.x - min_pt.x)),
        std::max(0.03f, 0.5f * std::abs(max_pt.y - min_pt.y)),
        std::max(0.03f, 0.5f * std::abs(max_pt.z - min_pt.z))
    };
    float min_he = std::min({half.x, half.y, half.z});
    float convex_radius = std::min(0.01f, 0.25f * min_he);
    JPH::BoxShapeSettings settings(ToJPH(half), convex_radius);
    auto res = settings.Create();
    if (!res.IsValid()) return nullptr;
    Vec3 center = (min_pt + max_pt) * 0.5f;
    if (center.LengthSq() > 1e-12f) {
        JPH::RotatedTranslatedShapeSettings rt_settings(ToJPH(center), JPH::Quat::sIdentity(), res.Get());
        auto rt_res = rt_settings.Create();
        return rt_res.IsValid() ? rt_res.Get() : nullptr;
    }
    return res.Get();
}

JPH::ShapeRefC GeometryCompiler::CompilePlanarPolygon(const std::vector<Vec3>& pts, float half_thickness) {
    if (pts.size() < 3) return nullptr;
    Vec3 e1 = pts[1] - pts[0];
    Vec3 e2 = pts[2] - pts[0];
    Vec3 n = e1.Cross(e2).Normalized();
    float ht = std::max(0.03f, half_thickness);

    JPH::Array<JPH::Vec3> hull_pts;
    hull_pts.reserve(pts.size() * 2);
    for (const auto& p : pts) {
        hull_pts.push_back(ToJPH(p + n * ht));
        hull_pts.push_back(ToJPH(p - n * ht));
    }
    JPH::ConvexHullShapeSettings settings(hull_pts, 0.005f);
    auto res = settings.Create();
    return res.IsValid() ? res.Get() : nullptr;
}

JPH::ShapeRefC GeometryCompiler::CompilePlanarTrigger(const Vec3& min_pt, const Vec3& max_pt) {
    Vec3 half{
        std::max(0.04f, 0.5f * std::abs(max_pt.x - min_pt.x)),
        std::max(0.04f, 0.5f * std::abs(max_pt.y - min_pt.y)),
        std::max(0.04f, 0.5f * std::abs(max_pt.z - min_pt.z))
    };
    float min_he = std::min({half.x, half.y, half.z});
    float convex_radius = std::min(0.01f, 0.25f * min_he);
    JPH::BoxShapeSettings settings(ToJPH(half), convex_radius);
    auto res = settings.Create();
    if (!res.IsValid()) return nullptr;
    Vec3 center = (min_pt + max_pt) * 0.5f;
    if (center.LengthSq() > 1e-12f) {
        JPH::RotatedTranslatedShapeSettings rt_settings(ToJPH(center), JPH::Quat::sIdentity(), res.Get());
        auto rt_res = rt_settings.Create();
        return rt_res.IsValid() ? rt_res.Get() : nullptr;
    }
    return res.Get();
}

JPH::ShapeRefC GeometryCompiler::CompileMovingConcaveMesh(const RenderMesh& mesh, uint32_t max_hulls) {
    if (mesh.vertices.empty() || mesh.indices.size() < 3) return nullptr;

    std::vector<float> points;
    points.reserve(mesh.vertices.size() * 3);
    for (const auto& v : mesh.vertices) {
        points.push_back(v.x);
        points.push_back(v.y);
        points.push_back(v.z);
    }

    VHACD::IVHACD::Parameters params;
    params.m_maxConvexHulls = std::max(1u, std::min(128u, max_hulls));
    params.m_maxNumVerticesPerCH = 64;
    params.m_resolution = (max_hulls > 64) ? 400000 : 200000;
    params.m_minimumVolumePercentErrorAllowed = 1.0;
    params.m_shrinkWrap = true;
    params.m_findBestPlane = false;
    params.m_asyncACD = false;

    VHACD::IVHACD* iface = VHACD::CreateVHACD();
    bool ok = iface->Compute(
        points.data(),
        static_cast<uint32_t>(mesh.vertices.size()),
        mesh.indices.data(),
        static_cast<uint32_t>(mesh.indices.size() / 3),
        params
    );

    if (!ok || iface->GetNConvexHulls() == 0) {
        iface->Release();
        return nullptr;
    }

    JPH::StaticCompoundShapeSettings compound_settings;
    uint32_t added_hulls = 0;
    uint32_t n_hulls = iface->GetNConvexHulls();

    for (uint32_t i = 0; i < n_hulls; ++i) {
        VHACD::IVHACD::ConvexHull ch;
        iface->GetConvexHull(i, ch);
        if (ch.m_points.size() < 4) continue;

        Vec3 min_b{1e9f, 1e9f, 1e9f}, max_b{-1e9f, -1e9f, -1e9f};
        JPH::Array<JPH::Vec3> pts;
        pts.reserve(ch.m_points.size());
        for (const auto& p : ch.m_points) {
            Vec3 v{static_cast<float>(p.mX), static_cast<float>(p.mY), static_cast<float>(p.mZ)};
            pts.push_back(ToJPH(v));
            min_b.x = std::min(min_b.x, v.x); min_b.y = std::min(min_b.y, v.y); min_b.z = std::min(min_b.z, v.z);
            max_b.x = std::max(max_b.x, v.x); max_b.y = std::max(max_b.y, v.y); max_b.z = std::max(max_b.z, v.z);
        }

        Vec3 ext = max_b - min_b;
        float min_ext = std::min({ext.x, ext.y, ext.z});
        // Cull slivers (< 0.005m or vol < 1e-6 m^3)
        if (min_ext < 0.005f || (ext.x * ext.y * ext.z) < 1e-6f) continue;

        float convex_radius = std::min(0.01f, 0.25f * min_ext);
        JPH::ConvexHullShapeSettings hull_settings(pts, convex_radius);
        hull_settings.mMaxConvexRadius = convex_radius;
        auto res = hull_settings.Create();
        if (res.IsValid()) {
            compound_settings.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), res.Get());
            ++added_hulls;
        }
    }

    iface->Release();
    if (added_hulls == 0) return nullptr;
    auto res = compound_settings.Create();
    return res.IsValid() ? res.Get() : nullptr;
}

JPH::ShapeRefC GeometryCompiler::CompileStaticMesh(const RenderMesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.size() < 3) return nullptr;
    JPH::VertexList verts;
    verts.reserve(mesh.vertices.size());
    for (const auto& v : mesh.vertices) verts.push_back(ToFloat3(v));

    JPH::IndexedTriangleList tris;
    tris.reserve(mesh.indices.size() / 3);
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        uint32_t i0 = mesh.indices[i], i1 = mesh.indices[i + 1], i2 = mesh.indices[i + 2];
        if (i0 < mesh.vertices.size() && i1 < mesh.vertices.size() && i2 < mesh.vertices.size()) {
            tris.push_back(JPH::IndexedTriangle(i0, i1, i2));
        }
    }

    JPH::MeshShapeSettings settings(verts, tris);
    settings.mActiveEdgeCosThresholdAngle = std::cos(5.0f * kPi / 180.0f);
    auto res = settings.Create();
    return res.IsValid() ? res.Get() : nullptr;
}

JPH::ShapeRefC GeometryCompiler::CompileCompoundShape(const std::vector<JPH::ShapeRefC>& shapes) {
    if (shapes.empty()) return nullptr;
    if (shapes.size() == 1) return shapes[0];
    JPH::StaticCompoundShapeSettings compound;
    uint32_t added = 0;
    for (const auto& s : shapes) {
        if (s) {
            compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), s);
            ++added;
        }
    }
    if (added == 0) return nullptr;
    auto res = compound.Create();
    return res.IsValid() ? res.Get() : nullptr;
}

} // namespace mrm::physics
