#pragma once
// Pure diagnostic policy. Matches are candidates, never permission to skip:
// native DFS ancestry, first-visit side effects and clipping rounding matter.
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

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
inline bool same_depth(aperture const &a,aperture const &b) {
    return a.clip_far==b.clip_far && a.near_plane==b.near_plane &&
        a.far_plane==b.far_plane && a.distance_limited==b.distance_limited;
}
inline bool exact(aperture const &a,aperture const &b) {
    return same_depth(a,b) && a.top==b.top && a.bottom==b.bottom &&
        a.left==b.left && a.right==b.right &&
        a.near_top==b.near_top && a.near_left==b.near_left &&
        (!a.distance_limited || a.distance==b.distance);
}
inline bool contains(aperture const &outer,aperture const &inner) {
    return same_depth(outer,inner) &&
        (!outer.distance_limited || outer.distance<=inner.distance) &&
        outer.left<=inner.left && outer.right>=inner.right &&
        outer.bottom<=inner.bottom && outer.top>=inner.top &&
        outer.near_left<=inner.near_left && outer.near_top>=inner.near_top;
}
enum class match { none, exact, contained, unavailable };
class completed_cache {
public:
    static constexpr size_t capacity=8192, per_sector=8;
    struct slot {
        uintptr_t sector=0;
        uint32_t epoch=0;
        size_t count=0,next=0;
        std::array<aperture,per_sector> entries{};
    };
private:
    std::vector<slot> slots;
    uint32_t epoch=0;
public:
    bool reset() {
        if(slots.empty()) {
            try { slots.resize(capacity); } catch(...) { return false; }
        }
        if(++epoch==0) { for(auto &s:slots)s.epoch=0; epoch=1; }
        return true;
    }
    slot *lookup(uintptr_t sector) {
        if(!sector || slots.empty())return nullptr;
        size_t const hash=(sector>>3U)*uint32_t(2654435761U);
        for(size_t i=0;i<128;++i) {
            auto &s=slots[(hash+i)&(capacity-1)];
            if(s.epoch!=epoch) {
                s.epoch=epoch; s.sector=sector; s.count=0; s.next=0;
                return &s;
            }
            if(s.sector==sector)return &s;
        }
        return nullptr;
    }
    static match find(slot const *s,aperture const &a) {
        if(!s || !valid(a))return match::unavailable;
        bool contained=false;
        for(size_t i=0;i<s->count;++i) {
            auto const &old=s->entries[i];
            if(exact(old,a))return match::exact;
            if(contains(old,a))contained=true;
        }
        return contained?match::contained:match::none;
    }
    // Return true when a bounded history entry was replaced.
    static bool complete(slot *s,aperture const &a) {
        if(!s || !valid(a))return false;
        for(size_t i=0;i<s->count;++i)
            if(exact(s->entries[i],a))return false;
        if(s->count<per_sector) {
            s->entries[s->count++]=a; return false;
        }
        s->entries[s->next]=a;
        s->next=(s->next+1)%per_sector;
        return true;
    }
};
} // namespace jkgm::native_visibility_aperture
