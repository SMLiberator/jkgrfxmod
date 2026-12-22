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

// For a perspective viewport, x/y<=h and z/y<=v at every visible
// fragment. Thus y<=R/sqrt(1+h*h+v*v) implies radial distance<=R.
// Keep a conservative dead band so boundary precision remains radial.
struct radial_depth_limits {
    float accept=0.0f,reject=0.0f;
    bool enabled() const {return accept>0.0f && reject>accept;}
    std::array<float,3> shader_parameters(float radius) const {
        if(!std::isfinite(radius)||radius<=0.0f)return {};
        // Inverse W is already available in GLSL; no division per fragment.
        return {{radius*radius,enabled()?1.0f/accept:0.0f,
                 enabled()?1.0f/reject:0.0f}};
    }
};
inline radial_depth_limits make_radial_depth_limits(
    float radius,float half_fov,float aspect,double extra_margin=0.0)
{
    if(!std::isfinite(radius)||radius<=0.0f ||
       !std::isfinite(half_fov)||half_fov<=0.0f ||
       !std::isfinite(aspect)||aspect<=0.0f ||
       !std::isfinite(extra_margin)||extra_margin<0.0)return {};
    double const h=(std::max)(double(half_fov),0.0001);
    double const v=h/(std::max)(double(aspect),0.0001);
    double const margin=0.02+1.e-4*radius+extra_margin;
    double const a=(radius-margin)/std::sqrt(1.0+h*h+v*v);
    double const b=radius+margin;
    if(!(a>0.0) || !std::isfinite(b) || b>3.4e38)return {};
    radial_depth_limits const result{float(a),float(b)};
    if(!std::isfinite(1.0f/result.accept)||!std::isfinite(1.0f/result.reject))
        return {};
    return result;
}
// Validate the world-space camera relation before using projected depth
// in place of the world-position radial calculation. Large coordinate
// cancellation is covered by a camera-dependent conservative margin.
inline radial_depth_limits make_radial_world_depth_limits(
    float radius,float half_fov,float aspect,
    gpu_3do_matrix34 const &view,std::array<float,3> const &origin)
{
    if(!gpu_3do_matrix_finite(view))return {};
    double magnitude=0.0;
    for(unsigned i=0;i<3;++i) {
        if(!std::isfinite(origin[i]))return {};
        magnitude+=std::fabs(double(origin[i]))+std::fabs(double(view[9+i]));
        for(unsigned j=0;j<3;++j) {
            double dot=0.0;
            for(unsigned k=0;k<3;++k)dot+=double(view[3*k+i])*view[3*k+j];
            if(std::fabs(dot-(i==j?1.0:0.0))>1.e-4)return {};
        }
    }
    auto const center=gpu_3do_native_transform_point(view,origin);
    double error=0.0;
    for(float c:center) {
        if(!std::isfinite(c))return {};
        error+=std::fabs(double(c));
    }
    return make_radial_depth_limits(radius,half_fov,aspect,
        error+1.e-4*(1.0+magnitude+radius));
}
// Fast, conservative radial rejection for cube-face world/model batches.
// The AABB is supplied in its normal source coordinates; 'to_capture' is
// exactly the affine camera/model matrix used for rendering. Radius = 0
// means no additional local-probe distance cutoff.
inline bool reflection_probe_bounds_outside_range(
    gpu_3do_matrix34 const &to_capture,
    std::array<float,3> const &lo,std::array<float,3> const &hi,
    float radius,bool *fully_inside=nullptr,
    radial_depth_limits const *depth=nullptr,bool *depth_decided=nullptr)
{
    if(fully_inside)*fully_inside=false;
    if(depth_decided)*depth_decided=false;
    if(!std::isfinite(radius)||radius<=0.0f ||
       !gpu_3do_matrix_finite(to_capture))return false;
    std::array<float,3> midpoint{},half{};
    for(unsigned i=0;i<3U;++i) {
        if(!std::isfinite(lo[i])||!std::isfinite(hi[i])||lo[i]>hi[i])
            return false;
        midpoint[i]=lo[i]*0.5f+hi[i]*0.5f;
        half[i]=(hi[i]-lo[i])*0.5f;
    }
    auto const &m=to_capture;
    // Reuse the forward-axis work in the radial fallback, rather than
    // transforming Y again when the depth interval is inconclusive.
    float const y=(m[4]*midpoint[1]+m[7]*midpoint[2]+m[1]*midpoint[0])+m[10];
    double const extent_y=double(std::fabs(m[1]))*half[0]+
        double(std::fabs(m[4]))*half[1]+double(std::fabs(m[7]))*half[2];
    if(depth && depth->enabled() && std::isfinite(y) && std::isfinite(extent_y)) {
        // Only project the forward axis first. If every visible fragment
        // lies in front of accept, even offscreen corners cannot matter.
        double const lo_y=double(y)-extent_y,hi_y=double(y)+extent_y;
        if(lo_y>depth->reject || (fully_inside && hi_y<depth->accept)) {
            double magnitude=std::fabs(double(m[10]));
            for(unsigned k=0;k<3;++k)magnitude+=std::fabs(double(m[3*k+1]))*
                (std::max)(std::fabs(double(lo[k])),std::fabs(double(hi[k])));
            double const margin=1.e-5*(1.0+magnitude+radius);
            if(lo_y-margin>depth->reject) {
                if(depth_decided)*depth_decided=true;
                return true;
            }
            if(fully_inside && hi_y+margin<depth->accept) {
                *fully_inside=true;
                if(depth_decided)*depth_decided=true;
                return false;
            }
        }
    }
    std::array<float,3> const p{{
        (m[3]*midpoint[1]+m[6]*midpoint[2]+m[0]*midpoint[0])+m[9],
        y,
        (m[8]*midpoint[2]+m[5]*midpoint[1]+m[2]*midpoint[0])+m[11]}};
    std::array<double,3> extent{{
        double(std::fabs(m[0]))*half[0]+double(std::fabs(m[3]))*half[1]+double(std::fabs(m[6]))*half[2],
        extent_y,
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
    std::array<float,3> const &lo,std::array<float,3> const &hi,float distance,
    radial_depth_limits const *depth=nullptr,bool *depth_decided=nullptr)
{
    bool inside=false;
    if(reflection_probe_bounds_outside_range(to_camera,lo,hi,distance,&inside,depth,depth_decided))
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
