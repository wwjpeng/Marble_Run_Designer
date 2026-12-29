#pragma once

#include "mrm/physics/Types.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <optional>
#include <vector>

namespace mrm::physics {

struct ProfileSegment2D {
    float x0 = 0.0f, y0 = 0.0f;
    float x1 = 0.0f, y1 = 0.0f;
};

struct TrackProfile2D {
    float grid_size = 10.0f;
    std::vector<ProfileSegment2D> segments;
};

struct TrackSweepParams {
    Vec3 start_pos{0.0f, 0.0f, 0.0f};
    Vec3 finish_pos{10.0f, 0.0f, 0.0f};
    float start_width = 1.0f;
    float finish_width = 1.0f;
    bool start_horizontal = true;
    bool finish_horizontal = true;
    std::optional<Vec3> start_tangent;
    std::optional<Vec3> finish_tangent;
    uint32_t sections = 16;
    TrackProfile2D profile;
    float half_thickness = 0.02f; // ±0.02m = 0.04m total thickness (INV-04)
};

struct CompiledTrackGeometry {
    RenderMesh render_mesh;
    JPH::ShapeRefC collision_shape;
    std::vector<Vec3> section_tangents;
};

class GeometryCompiler {
public:
    // 3D Hermite/Bezier spline sweep with Parallel Transport / Up-aligned frame
    // Produces RenderMesh + thickened watertight indexed MeshShape (INV-04)
    static CompiledTrackGeometry CompileTrackSweep(const TrackSweepParams& params);

    // 2-point axis-aligned rect -> BoxShape thickened to >= 0.06m (half_extent >= 0.03m)
    static JPH::ShapeRefC CompileBoxRect(const Vec3& min_pt, const Vec3& max_pt);

    // 3/4-point planar faces -> thickened ±0.03m ConvexHullShape (mConvexRadius = 0.005f)
    static JPH::ShapeRefC CompilePlanarPolygon(const std::vector<Vec3>& pts, float half_thickness = 0.03f);

    // Planar Trigger -> thickened >= 0.08m (±0.04m) so LinearCast CCD never skips
    static JPH::ShapeRefC CompilePlanarTrigger(const Vec3& min_pt, const Vec3& max_pt);

    // Moving concave STL / spiral lifters -> StaticCompoundShape of ConvexHullShapes (INV-03)
    static JPH::ShapeRefC CompileMovingConcaveMesh(const RenderMesh& mesh, uint32_t max_hulls = 64);

    // Static concave mesh -> indexed MeshShape
    static JPH::ShapeRefC CompileStaticMesh(const RenderMesh& mesh);

    // Combine multiple shapes into a StaticCompoundShape
    static JPH::ShapeRefC CompileCompoundShape(const std::vector<JPH::ShapeRefC>& shapes);
};

} // namespace mrm::physics
