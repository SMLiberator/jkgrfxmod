#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace jkgm {

// Only a hint to a shared source. Never persist native pointers to mesh data,
// a drawable instance, a pose, or ownership of GPU geometry across checks.
struct sun_baked_owner {
    uint64_t owner=0; // Thing address and native signature
    uint32_t model=0,flags=0;
    int32_t geoset=0; // raw rdThing override, including -1 for the model default
    std::array<float,12> placement{};

    bool operator==(sun_baked_owner const &other) const {
        return owner==other.owner && model==other.model && flags==other.flags &&
               geoset==other.geoset && placement==other.placement;
    }
};

class sun_baked_registry {
    struct record {
        sun_baked_owner input;
        uint64_t source=0,seen=0;
    };
    std::vector<record> slots;
    uint64_t serial=0;
public:
    // Native discovery bounds Thing indices to [0,65536). Unseen slots
    // expire without a sweep, even if their addresses are later recycled.
    void begin() {
        if(++serial==0) { slots.clear();serial=1; }
    }
    uint64_t previous(uint32_t index,sun_baked_owner const &input) const {
        if(index>=slots.size())return 0;
        auto const &r=slots[index];
        return r.seen+1==serial && r.input==input ? r.source : 0;
    }
    void remember(uint32_t index,sun_baked_owner const &input,uint64_t source) {
        if(index>=65536U)return;
        if(index>=slots.size())slots.resize(size_t(index)+1);
        slots[index]={input,source,serial};
    }
    size_t bytes() const {return slots.capacity()*sizeof(record);}
};

struct sun_baked_registry_stats {
    size_t candidates=0,hits=0,full_checks=0,cut_misses=0,
           audits=0,mismatches=0,budget_skips=0;
};

// Pass-local only. First use of each source must validate the live model,
// pose stability, topology, mesh/material generations and source residency.
// Other Things may share that proof only with the same model, GeoSet and
// exact active-node cuts. Single-mesh IDs can be shared by unrelated models.
template<class Source>
class sun_baked_source_pass {
    struct proof {
        uint32_t model;
        int32_t geoset;
        std::vector<uint32_t> cuts;
        Source *source;
    };
    std::unordered_map<uint64_t,proof> verified;
public:
    template<class ReadCuts,class Verify>
    Source *resolve(uint64_t previous,sun_baked_owner const &input,
                    uint32_t const *cuts,ReadCuts const &read_cuts,Verify const &verify,
                    bool audit,sun_baked_registry_stats &stats) {
        if(previous)++stats.candidates;
        auto it=verified.find(previous);
        Source *reuse=nullptr;
        if(!stats.mismatches && it!=verified.end() &&
           it->second.model==input.model && it->second.geoset==input.geoset) {
            auto const &expected=it->second.cuts;
            if(read_cuts(uint32_t(expected.size())) &&
               std::equal(expected.begin(),expected.end(),cuts))
                reuse=it->second.source;
            else ++stats.cut_misses;
        }
        if(reuse && !audit) {++stats.hits;return reuse;}

        uint32_t count=0;
        ++stats.full_checks;
        auto *live=verify(count);
        if(reuse) {
            ++stats.audits;
            // Use the authoritative result on every audit. A disagreement
            // disables reuse for the rest of this pass, including nulls.
            if(live!=reuse)++stats.mismatches;
            else ++stats.hits;
        }
        if(live && count && count<=1024U && !stats.mismatches &&
           verified.find(live->id)==verified.end()) {
            // At most 1 MiB of cut words. Overflow stays on the full path.
            if(verified.size()<256U)
                verified.emplace(live->id,proof{input.model,input.geoset,
                    std::vector<uint32_t>(cuts,cuts+count),live});
            else ++stats.budget_skips;
        }
        return live;
    }
};
}
