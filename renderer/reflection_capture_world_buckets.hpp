#pragma once
#include "world_cache_visibility.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <tuple>
#include <vector>

namespace jkgm {
using reflection_capture_material_key=std::tuple<uintptr_t,int32_t,bool>;
struct reflection_capture_world_bucket {
    reflection_capture_material_key key{};
    std::vector<size_t> surfaces; // indices into the immutable world mesh
};

// Native surface IDs identify live state within one frame. Cache mesh indices
// only in the current capture's groups. A COG may change MAT, cel, GeoMode or
// passability without rebuilding the world geometry.
class reflection_capture_world_buckets {
    struct snapshot {
        uint32_t epoch=0;
        uintptr_t material=0;
        int32_t cel=-1;
        bool solid=false;
    };
    std::vector<snapshot> faces_;
    std::vector<reflection_capture_world_bucket> buckets_;
    size_t selected_=0;
    uint32_t epoch_=0;
    bool seeded_=false;

public:
    void invalidate() { faces_.clear(); buckets_.clear(); seeded_=false; selected_=0; }
    void begin_frame() {
        seeded_=false;
        if(++epoch_==0U) { faces_.clear(); epoch_=1; }
    }
    // Lazily allocate and seed only when at least one camera refreshes.
    void seed(size_t count,std::vector<world_cache_draw_candidate> const &main) {
        if(seeded_)return;
        faces_.resize(count);
        seeded_=true;
        for(auto const &face:main)remember(face);
    }
    bool contains(uint32_t id) const {
        return seeded_ && id<faces_.size() && faces_[id].epoch==epoch_;
    }
    void remember(world_cache_draw_candidate const &face) {
        if(!seeded_ || face.surface_index>=faces_.size())return;
        faces_[face.surface_index]={epoch_,face.passable_adjoin || face.sky_flags
            ?uintptr_t(0):face.material,face.cel,face.geometry_mode==3U};
    }

    // Filter the six-face union before grouping. A missing mask fails open.
    // Keep the original surface order within each sorted material group.
    template<class Visible,class Stage>
    void collect(world_cache_mesh const &mesh,Visible const &visible,Stage const &stage) {
        selected_=0;
        std::map<reflection_capture_material_key,size_t> groups;
        reflection_capture_world_bucket *last=nullptr;
        for(size_t i=0;i<mesh.surfaces.size();++i) {
            auto const &range=mesh.surfaces[i];
            auto const id=range.surface_index;
            if(range.count<3U || id>=faces_.size() || !visible(range))continue;
            if(!contains(id))stage(range);
            auto const &face=faces_[id];
            if(face.epoch!=epoch_ || !face.material)continue;
            reflection_capture_material_key const key{face.material,face.cel,face.solid};
            if(!last || last->key!=key) {
                auto const inserted=groups.try_emplace(key,groups.size());
                auto const slot=inserted.first->second;
                if(slot==buckets_.size())buckets_.emplace_back();
                last=&buckets_[slot];
                if(inserted.second) {
                    last->key=key;
                    last->surfaces.clear();
                }
            }
            last->surfaces.push_back(i);
            ++selected_;
        }
        buckets_.resize(groups.size());
        std::sort(buckets_.begin(),buckets_.end(),
            [](auto const &a,auto const &b){return a.key<b.key;});
    }
    size_t size() const { return selected_; }
    // Both workers and submission visit this dense order. Indices in the
    // world mesh may be sparse and must never index the compact results.
    void flatten(std::vector<size_t> &indices) const {
        indices.clear();
        indices.reserve(selected_);
        for(auto const &bucket:buckets_)
            indices.insert(indices.end(),bucket.surfaces.begin(),bucket.surfaces.end());
    }
    std::vector<reflection_capture_world_bucket> const &buckets() const {
        return buckets_;
    }
};
} // namespace jkgm
