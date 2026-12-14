#pragma once
// Perspective aperture representation and validation for fast sector traversal.
#include <cmath>
#include <cstdint>

namespace jkgm::native_visibility_aperture {
struct aperture {
    uint32_t clip_far=0;
    float near_plane=0,far_plane=0;
    float top=0,bottom=0,left=0,right=0,near_top=0,near_left=0;
    float distance=0;
    bool distance_limited=false;
};
inline bool valid(aperture const &a) {
    return std::isfinite(a.near_plane) && std::isfinite(a.far_plane) &&
        std::isfinite(a.top) && std::isfinite(a.bottom) &&
        std::isfinite(a.left) && std::isfinite(a.right) &&
        std::isfinite(a.near_top) && std::isfinite(a.near_left) &&
        std::isfinite(a.distance) && a.near_plane>0 &&
        (!a.clip_far || a.far_plane>=a.near_plane) &&
        a.left<=a.right && a.bottom<=a.top;
}
} // namespace jkgm::native_visibility_aperture
