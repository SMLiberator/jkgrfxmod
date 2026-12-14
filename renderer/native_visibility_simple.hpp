#pragma once
// Platform-independent queue and conservative camera-space AABB rejection.
#include "native_visibility_aperture.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace jkgm::native_visibility_simple {
constexpr uint32_t capacity=5000, sector_stride=0x98;
enum class enqueue_result { added, duplicate, invalid };
struct work { uintptr_t sector=0; float distance=0; };
class queue {
    std::array<uint8_t,capacity> scheduled{};
    std::array<work,capacity> items{};
    uintptr_t base=0;
    uint32_t count=0,head=0,tail=0;
public:
    bool reset(uintptr_t table,uint32_t sectors) {
        base=0; count=head=tail=0;
        if(!table || !sectors || sectors>capacity ||
           uint64_t(table)+uint64_t(sectors)*sector_stride>0x7ff00000ULL)return false;
        base=table; count=sectors;
        std::fill_n(scheduled.begin(),count,uint8_t(0));
        return true;
    }
    bool contains(uintptr_t sector) const {
        if(!base || sector<base)return false;
        auto const offset=sector-base;
        if(offset%sector_stride || offset/sector_stride>=count)return false;
        return scheduled[offset/sector_stride]!=0;
    }
    enqueue_result push(uintptr_t sector,float distance) {
        if(!base || sector<base)return enqueue_result::invalid;
        auto const offset=sector-base;
        if(offset%sector_stride || offset/sector_stride>=count)return enqueue_result::invalid;
        auto const i=offset/sector_stride;
        if(scheduled[i])return enqueue_result::duplicate;
        if(tail>=count)return enqueue_result::invalid;
        scheduled[i]=1; items[tail++]={sector,distance};
        return enqueue_result::added;
    }
    bool pop(work &w) {
        if(head==tail)return false;
        w=items[head++]; return true;
    }
};
struct point { float x,y,z; };
struct bounds {
    point lo{},hi{};
    bool ready=false;
    bool add(point v) {
        if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z))return false;
        if(!ready) { lo=hi=v; ready=true; return true; }
        lo.x=std::min(lo.x,v.x); lo.y=std::min(lo.y,v.y); lo.z=std::min(lo.z,v.z);
        hi.x=std::max(hi.x,v.x); hi.y=std::max(hi.y,v.y); hi.z=std::max(hi.z,v.z);
        return true;
    }
};
enum class test_result { accept, reject, native };
// Trivial polygon decisions for the shared perspective aperture. Leave
// near/far crossings and numerically marginal side-plane cases native.
// A common outside bit proves rejection; all strictly inside proves acceptance.
// Mixed outcodes alone do NOT prove polygon/frustum intersection.
template<class VertexAt>
inline test_result polygon_outcodes(uint32_t count,VertexAt vertex_at,
    native_visibility_aperture::aperture const &a) {
    if(count<3 || count>32)return test_result::native;
    auto margin=[](double u,double v) {
        return 1e-5*(1.0+std::abs(u)+std::abs(v));
    };
    unsigned common=15U, combined=0;
    bool boundary=false;
    for(uint32_t i=0;i<count;++i) {
        point const p=vertex_at(i);
        if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))
            return test_result::native;
        if(double(p.y)-a.near_plane<=margin(p.y,a.near_plane) ||
           (a.clip_far && double(a.far_plane)-p.y<=margin(a.far_plane,p.y)))
            return test_result::native;
        unsigned mask=0;
        auto plane=[&](double value,double limit,unsigned bit,bool lower) {
            double const d=lower?value-limit:limit-value;
            double const eps=margin(value,limit);
            if(d < -eps)mask|=bit;
            else if(d<=eps)boundary=true;
        };
        plane(p.x,double(a.left)*p.y,1U,true);
        plane(p.x,double(a.right)*p.y,2U,false);
        plane(p.z,double(a.bottom)*p.y,4U,true);
        plane(p.z,double(a.top)*p.y,8U,false);
        common&=mask; combined|=mask;
    }
    if(common)return test_result::reject;
    if(!combined && !boundary)return test_result::accept;
    return test_result::native;
}
// The caller must have validated the immutable root aperture before using this path.
inline test_result test_prevalidated(bounds const &b,native_visibility_aperture::aperture const &a) {
    if(!b.ready)return test_result::native;
    // Near-plane intersections have special native traversal semantics.
    // Use exact native clipping there, even for portals entirely behind near.
    auto margin=[](double u,double v) {
        return 1e-5*(1.0+std::abs(u)+std::abs(v));
    };
    if(double(b.lo.y)-a.near_plane<=margin(b.lo.y,a.near_plane))
        return test_result::native;
    auto min_slope=[&](float s) {return double(s)*(s>=0?b.lo.y:b.hi.y);};
    auto max_slope=[&](float s) {return double(s)*(s>=0?b.hi.y:b.lo.y);};
    auto below=[&](double u,double v) {return v-u>margin(u,v);};
    if(below(b.hi.x,min_slope(a.left)) || below(max_slope(a.right),b.lo.x) ||
       below(b.hi.z,min_slope(a.bottom)) || below(max_slope(a.top),b.lo.z) ||
       (a.clip_far && below(a.far_plane,b.lo.y)))return test_result::reject;
    return test_result::accept;
}
inline test_result test(bounds const &b,native_visibility_aperture::aperture const &a) {
    if(!native_visibility_aperture::valid(a))return test_result::native;
    return test_prevalidated(b,a);
}
} // namespace jkgm::native_visibility_simple
