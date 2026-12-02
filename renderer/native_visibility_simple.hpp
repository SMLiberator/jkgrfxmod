#pragma once
// Platform-independent queue and conservative camera-space AABB rejection.
#include "native_visibility_aperture.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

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
// Bounded, lazy world-space AABB cache. Compare live vertex positions, not
// just the surface address: world reloads and geometry edits cannot cause
// stale bounds. No allocation in the hot path after initialization.
class world_bounds_cache {
    static constexpr size_t slots=8192;
    struct entry {
        uintptr_t surface=0;
        uint32_t count=0;
        std::array<point,32> vertices{};
        bounds box{};
    };
    std::vector<entry> entries;
public:
    bool initialize() {
        if(entries.empty()) {
            try { entries.resize(slots); } catch(...) { return false; }
        }
        return true;
    }
    template<class VertexAt>
    bool get(uintptr_t surface,uint32_t count,VertexAt vertex_at,bounds& out,bool& hit) {
        hit=false;
        if(entries.empty() || !surface || count<3 || count>32)return false;
        auto& e=entries[((surface>>2)*uint32_t(2654435761U))&(slots-1)];
        std::array<point,32> live;
        static_assert(sizeof(point)==12);
        for(uint32_t i=0;i<count;++i) {
            if(!vertex_at(i,live[i]))return false;
        }
        if(e.surface==surface && e.count==count &&
           std::memcmp(e.vertices.data(),live.data(),count*sizeof(point))==0) {
            out=e.box; hit=true; return true;
        }
        bounds b{};
        for(uint32_t i=0;i<count;++i)if(!b.add(live[i]))return false;
        e.surface=surface; e.count=count; e.box=b;
        std::memcpy(e.vertices.data(),live.data(),count*sizeof(point));
        out=b; return true;
    }
};
// Native rdMatrix34, column-major basis followed by translation. Project
// the world AABB to a conservative camera-space interval; never transform
// individual vertices. Expanded intervals absorb float/x87 roundoff.
struct world_to_camera {
    std::array<float,12> m{};
    bool valid() const {
        for(float f:m)if(!std::isfinite(f))return false;
        return true;
    }
    test_result classify(bounds const& b,native_visibility_aperture::aperture const& a) const {
        if(!b.ready)return test_result::native;
        double const low[3]={b.lo.x,b.lo.y,b.lo.z},high[3]={b.hi.x,b.hi.y,b.hi.z};
        double lo[3]{},hi[3]{};
        for(int j=0;j<3;++j) {
            double l=m[9+j],h=l,scale=1+std::abs(l);
            for(int i=0;i<3;++i) {
                double const u=double(m[i*3+j])*low[i],v=double(m[i*3+j])*high[i];
                l+=std::min(u,v); h+=std::max(u,v);
                scale+=std::max(std::abs(u),std::abs(v));
            }
            double const eps=1e-5*scale;
            lo[j]=l-eps; hi[j]=h+eps;
            if(!std::isfinite(lo[j]) || !std::isfinite(hi[j]))return test_result::native;
        }
        auto margin=[](double u,double v){return 1e-5*(1+std::abs(u)+std::abs(v));};
        // Native near/far clip status has special traversal semantics.
        if(lo[1]-a.near_plane<=margin(lo[1],a.near_plane) ||
           (a.clip_far && a.far_plane-hi[1]<=margin(a.far_plane,hi[1])))
            return test_result::native;
        auto min_slope=[&](float k){return double(k)*(k>=0?lo[1]:hi[1]);};
        auto max_slope=[&](float k){return double(k)*(k>=0?hi[1]:lo[1]);};
        auto less=[&](double u,double v){return v-u>margin(u,v);};
        if(less(hi[0],min_slope(a.left)) || less(max_slope(a.right),lo[0]) ||
           less(hi[2],min_slope(a.bottom)) || less(max_slope(a.top),lo[2]))
            return test_result::reject;
        if(less(max_slope(a.left),lo[0]) && less(hi[0],min_slope(a.right)) &&
           less(max_slope(a.bottom),lo[2]) && less(hi[2],min_slope(a.top)))
            return test_result::accept;
        return test_result::native;
    }
};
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
