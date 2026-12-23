// math.hpp — vector / angle helpers shared by the HvH features.
//
// Kept dependency-free (no SDK pulls) so the feature .cpp files compile in
// isolation. All angles are in degrees; CS2 yaw is [ -180, 180 ) where
// 0 = south (+Z), 90 = east (+X).

#pragma once
#include <cmath>
#include "bridge.hpp"  // f32/u32/u64 aliases

namespace hvh {

struct Vec3 {
    f32 x{}, y{}, z{};
    f32& operator[](int i) { return (&x)[i]; }
    const f32& operator[](int i) const { return (&x)[i]; }
};

constexpr f32 RAD2DEG = 57.29577951308232f;
constexpr f32 DEG2RAD = 0.017453292519943295f;

// Normalise an angle into (-180, 180].
inline f32 norm_yaw(f32 a) {
    a = std::fmod(a, 360.0f);
    if (a > 180.0f) a -= 360.0f;
    if (a <= -180.0f) a += 360.0f;
    return a;
}

// Smallest absolute difference between two yaws.
inline f32 angle_diff(f32 a, f32 b) {
    f32 d = std::fmod(norm_yaw(a - b), 360.0f);
    if (d < -180.0f) d += 360.0f;
    return d;
}

// Aim angles from `from` to `to`, relative to a current yaw (for silent
// aim we only need the delta the wire should carry).
inline Vec3 aim_angles(const Vec3& from, const Vec3& to) {
    Vec3 d{ to.x - from.x, to.y - from.y, to.z - from.z };
    f32 dist_xy = std::sqrt(d.x * d.x + d.y * d.y);
    f32 pitch = std::atan2f(d.z, dist_xy) * RAD2DEG;
    f32 yaw = std::atan2f(d.y, d.x) * RAD2DEG;
    return { pitch, yaw, 0.0f };
}

// World -> screen projection via a cached view-proj matrix.
// Returns false when the point is behind the camera.
inline bool world_to_screen(const f32 viewproj[16], const Vec3& p, f32& sx, f32& sy, f32 w = 1920, f32 h = 1080) {
    // Column-major 4x4: m[col*4 + row]
    f32 clip[4] = {
        viewproj[0] * p.x + viewproj[4] * p.y + viewproj[8] * p.z + viewproj[12],
        viewproj[1] * p.x + viewproj[5] * p.y + viewproj[9] * p.z + viewproj[13],
        viewproj[2] * p.x + viewproj[6] * p.y + viewproj[10] * p.z + viewproj[14],
        viewproj[3] * p.x + viewproj[7] * p.y + viewproj[11] * p.z + viewproj[15]
    };
    if (clip[3] <= 0.0f) return false;
    sx = ((clip[0] / clip[3]) * 0.5f + 0.5f) * w;
    sy = (0.5f - (clip[1] / clip[3]) * 0.5f) * h;
    return true;
}

// Hitbox height offsets above the origin (CS2 world units). Index order
// matches the ragebot hitbox combo: 0=head 1=neck 2=chest 3=stomach
// 4=pelvis 5=limbs.
inline constexpr f32 HITBOX_HEIGHTS[6] = { 58.0f, 48.0f, 42.0f, 34.0f, 28.0f, 10.0f };

} // namespace hvh
