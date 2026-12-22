#pragma once
// Conservative radial bounds for local reflection probes.
#include "gpu_3do_modelview.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <algorithm>
namespace jkgm {
// Invalid/unknown bounds remain intersecting (fail open).
enum class radial_range : uint8_t { inside, intersecting, outside };
// Fast, conservative radial rejection for cube-face world/model batches.
// The AABB is supplied in its normal source coordinates; 'to_capture' is
// exactly the affine camera/model matrix used for rendering. Radius = 0
// means no additional local-probe distance cutoff.
inline bool reflection_probe_bounds_outside_range(
    gpu_3do_matrix34 const &to_capture,
    std::array<float,3> const &lo,std::array<float,3> const &hi,
    float radius,bool *fully_inside=nullptr)
{
    if(fully_inside)*fully_inside=false;
    if(!std::isfinite(radius)||radius<=0.0f ||
       !gpu_3do_matrix_finite(to_capture))return false;
    std::array<float,3> midpoint{},half{};
    for(unsigned i=0;i<3U;++i) {
        if(!std::isfinite(lo[i])||!std::isfinite(hi[i])||lo[i]>hi[i])
            return false;
        midpoint[i]=lo[i]*0.5f+hi[i]*0.5f;
        half[i]=(hi[i]-lo[i])*0.5f;
    }
    auto const p=gpu_3do_native_transform_point(to_capture,midpoint);
    auto const &m=to_capture;
    std::array<double,3> extent{{
        double(std::fabs(m[0]))*half[0]+double(std::fabs(m[3]))*half[1]+double(std::fabs(m[6]))*half[2],
        double(std::fabs(m[1]))*half[0]+double(std::fabs(m[4]))*half[1]+double(std::fabs(m[7]))*half[2],
        double(std::fabs(m[2]))*half[0]+double(std::fabs(m[5]))*half[1]+double(std::fabs(m[8]))*half[2]}};
    double nearest2=0.0;
    for(unsigned i=0;i<3U;++i) {
        if(!std::isfinite(p[i])||!std::isfinite(extent[i]))
            return false;
        double const a=std::fmax(0.0,std::fabs(double(p[i]))-extent[i]);
        nearest2+=a*a;
    }
    double const limit=double(radius)+0.02;
    bool const outside=std::isfinite(nearest2)&&nearest2>limit*limit;
    if(!outside && fully_inside && std::isfinite(nearest2)) {
        // Bound subgroup enclosure rounding using source-coordinate
        // magnitude, and accept strictly inside the authored radius.
        double farthest2=0.0;
        for(unsigned axis=0;axis<3U;++axis) {
            double magnitude=std::fabs(double(m[9U+axis]));
            for(unsigned k=0;k<3U;++k)
                magnitude+=std::fabs(double(m[3U*k+axis]))*
                    (std::max)(std::fabs(double(lo[k])),std::fabs(double(hi[k])));
            double const margin=1.e-5*(1.0+magnitude+double(radius));
            double const far_axis=std::fabs(double(p[axis]))+extent[axis]+margin;
            farthest2+=far_axis*far_axis;
        }
        *fully_inside=std::isfinite(farthest2) &&
            farthest2<double(radius)*double(radius);
    }
    return outside;
}
inline bool reflection_probe_sphere_outside_range(
    std::array<float,3> const &center,float radius,
    std::array<float,3> const &origin,float far_distance,bool *fully_inside=nullptr)
{
    if(fully_inside)*fully_inside=false;
    if(!std::isfinite(radius)||radius<=0.0f ||
       !std::isfinite(far_distance)||far_distance<=0.0f)return false;
    double distance2=0.0;
    for(unsigned i=0;i<3U;++i) {
        if(!std::isfinite(center[i])||!std::isfinite(origin[i]))
            return false;
        double const d=double(center[i])-double(origin[i]);
        distance2+=d*d;
    }
    double const limit=double(far_distance)+double(radius)+0.02;
    bool const outside=std::isfinite(distance2) && distance2>limit*limit;
    if(!outside && fully_inside && std::isfinite(distance2)) {
        double const inner=double(far_distance)-double(radius)-0.02;
        *fully_inside=inner>0.0 && distance2<inner*inner;
    }
    return outside;
}

// Main-view three-state classifiers. Keep the existing boolean capture API.
inline radial_range classify_radial_bounds(
    gpu_3do_matrix34 const &to_camera,
    std::array<float,3> const &lo,std::array<float,3> const &hi,float distance)
{
    bool inside=false;
    if(reflection_probe_bounds_outside_range(to_camera,lo,hi,distance,&inside))
        return radial_range::outside;
    return inside?radial_range::inside:radial_range::intersecting;
}

// World-surface boxes already use world coordinates. Avoid constructing
// and rotating a view-space enclosure: this gives a tighter,
// rotation-independent bound with only three pairs of axis distances.
inline radial_range classify_radial_world_bounds(
    std::array<float,3> const &lo,std::array<float,3> const &hi,
    std::array<float,3> const &origin,float distance)
{
    if(!std::isfinite(distance) || distance<=0.0f)
        return radial_range::intersecting;
    double nearest2=0.0,farthest2=0.0;
    for(unsigned i=0;i<3U;++i) {
        if(!std::isfinite(lo[i]) || !std::isfinite(hi[i]) ||
           !std::isfinite(origin[i]) || lo[i]>hi[i])
            return radial_range::intersecting;
        double const a=double(lo[i])-origin[i],b=double(hi[i])-origin[i];
        double const margin=1.e-5*(1.0+std::abs(double(origin[i]))+
            (std::max)(std::abs(double(lo[i])),std::abs(double(hi[i])))+distance);
        double const nearest=(std::max)(0.0,(std::max)(a,-b)-margin);
        double const farthest=(std::max)(std::abs(a),std::abs(b))+margin;
        nearest2+=nearest*nearest;farthest2+=farthest*farthest;
    }
    double const outer=double(distance)+0.02,inner=double(distance)-0.02;
    if(nearest2>outer*outer)return radial_range::outside;
    if(inner>0.0 && farthest2<inner*inner)return radial_range::inside;
    return radial_range::intersecting;
}

inline radial_range classify_radial_sphere(
    std::array<float,3> const &center,float radius,
    std::array<float,3> const &origin,float distance)
{
    bool inside=false;
    if(reflection_probe_sphere_outside_range(center,radius,origin,distance,&inside))
        return radial_range::outside;
    return inside?radial_range::inside:radial_range::intersecting;
}
} // namespace jkgm
