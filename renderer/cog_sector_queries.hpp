#pragma once
// Per-COG position-to-sector iteration; IDs are not assumed to be indices.
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace jkgm {
// Geometric containment for convex sectors. Collision/adjoin flags are
// deliberately irrelevant. Authored boxes are optional rejection hints.
// A point on a shared plane
// can belong to both sectors. Read live geometry, not a stale plane cache.
using cog_sector_point = std::array<float,3>;
inline constexpr double cog_sector_plane_epsilon=1e-5;
// Invalid/degenerate authored boxes are not evidence of exclusion.
// Pad bounds more than the plane tolerance and accommodate float rounding.
inline bool cog_sector_box_reject(cog_sector_point const& p,
    cog_sector_point const& low,cog_sector_point const& high) {
    for(int k=0;k<3;++k) {
        if(!std::isfinite(p[k]) || !std::isfinite(low[k]) ||
           !std::isfinite(high[k]) || !(low[k]<high[k]))return false;
    }
    for(int k=0;k<3;++k) {
        double const margin=1e-4+1e-6*(std::fabs(double(low[k]))+std::fabs(double(high[k])));
        if(double(p[k])<double(low[k])-margin ||
           double(p[k])>double(high[k])+margin)return true;
    }
    return false;
}
// Sample rejects, not accepts: the full geometric test is authoritative
// on all non-rejected queries. Disable a mismatching hint for this world.
struct cog_sector_box_audit {
    uintptr_t world=0,base=0;
    int count=0;
    uint64_t rejects=0,checks=0,mismatches=0;
    bool disabled=false;
    void reset(uintptr_t w,uintptr_t b,int n) {
        if(world!=w || base!=b || count!=n) {
            *this={};world=w;base=b;count=n;
        }
    }
    bool replay(bool profiling) {
        ++rejects;
        if(profiling && (rejects==1 || rejects%128U==0U)) {++checks;return true;}
        return false;
    }
    void mismatch(){++mismatches;disabled=true;}
};
struct cog_sector_plane {
    cog_sector_point vertex{}, normal{};
};
template<class ReadPlane>
bool cog_sector_contains_point(cog_sector_point const& p,int count,ReadPlane read_plane) {
    if(count<=0)return false;
    for(float x:p)if(!std::isfinite(x))return false;
    for(int i=0;i<count;++i) {
        cog_sector_plane plane{};
        if(!read_plane(i,plane))return false;
        double d=0, length_sq=0;
        for(int k=0;k<3;++k) {
            if(!std::isfinite(plane.vertex[k]) || !std::isfinite(plane.normal[k]))return false;
            double const n=plane.normal[k];
            d+=(double(p[k])-plane.vertex[k])*n;
            length_sq+=n*n;
        }
        if(length_sq==0 || (d<0 && d < -cog_sector_plane_epsilon*std::sqrt(length_sq)))return false;
    }
    return true;
}
class cog_sector_queries {
    struct cursor {
        std::array<float,3> position{};
        int last=-1;
        int next_index=0;
    };
    uintptr_t world_=0;
    std::unordered_map<uintptr_t,cursor> queries_;
    template<class Match> static int advance(cursor& q,int count,Match match) {
        for(int i=q.next_index;i<count;++i) {
            int id=match(i,q.position);
            if(id>=0) {q.last=id;q.next_index=i+1;return id;}
        }
        q.last=-1;q.next_index=count;return -1;
    }
public:
    void set_world(uintptr_t world) {
        if(world_!=world){world_=world;queries_.clear();}
    }
    void clear(){set_world(0);}
    template<class Match>
    int first(uintptr_t cog,std::array<float,3> pos,int count,Match match) {
        if(!world_||!cog||count<=0)return -1;
        auto& q=queries_[cog];
        q.position=pos;q.last=-1;q.next_index=0;
        return advance(q,count,match);
    }
    template<class Match>
    int next(uintptr_t cog,int previous,int count,Match match) {
        if(!world_||!cog||previous<0||count<=0)return -1;
        auto it=queries_.find(cog);
        if(it==queries_.end()||it->second.last!=previous)return -1;
        return advance(it->second,count,match);
    }
};

// Lookup by native sector ID. The common ID==index case is O(1);
// sparse IDs use a cached mapping built once per level.
class cog_sector_id_lookup {
    uintptr_t world_=0, base_=0;
    int count_=0;
    bool built_=false;
    std::unordered_map<int,int> ids_;
public:
    template<class IdAt>
    int find(uintptr_t world,uintptr_t base,int count,int id,IdAt id_at) {
        if(!world || !base || count<=0 || id<0)return -1;
        if(world_!=world || base_!=base || count_!=count) {
            world_=world; base_=base; count_=count;
            ids_.clear(); built_=false;
        }
        if(id<count && id_at(id)==id)return id;
        if(!built_) {
            for(int i=0;i<count;++i) {
                int n=id_at(i);
                if(n>=0)ids_.emplace(n,i);
            }
            built_=true;
        }
        auto it=ids_.find(id);
        return it==ids_.end()?-1:it->second;
    }
};
}
