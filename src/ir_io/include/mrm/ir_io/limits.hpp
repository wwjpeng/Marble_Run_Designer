#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace mrm::ir_io {

// INV-06: Strict parser & asset safety bounds
inline constexpr std::size_t kMaxInputBytes = 16ULL * 1024ULL * 1024ULL; // 16 MB
inline constexpr std::size_t kMaxObjects = 50000ULL;
inline constexpr int32_t kMaxRekindleCount = 1000;
inline constexpr std::size_t kMaxVerticesPerMesh = 500000ULL;

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    bool operator==(const Vec3&) const = default;
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    bool operator==(const Quat&) const = default;
};

inline bool is_finite(float v) noexcept {
    return std::isfinite(v);
}

inline bool is_finite(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool is_finite(const Quat& q) noexcept {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

// INV-07 / Physics Contract #13:
// Legacy Contraption DSL is Z-up; internal Scene IR is right-handed Y-up.
// p_world = (x_dsl, z_dsl, -y_dsl) (proper rotation Rx(-90 deg), det = +1).
inline Vec3 dsl_to_world(const Vec3& p_dsl) noexcept {
    return Vec3{p_dsl.x, p_dsl.z, -p_dsl.y};
}

inline Vec3 world_to_dsl(const Vec3& p_world) noexcept {
    return Vec3{p_world.x, -p_world.z, p_world.y};
}

} // namespace mrm::ir_io
