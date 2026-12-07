#pragma once
// Renderer-only Thing LOD sidecar. No native structure or save format changes.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <unordered_map>

namespace jkgm {
inline bool valid_lod_bias(float value) {
    return std::isfinite(value) && value>=0.0f;
}
inline bool parse_lod_bias(char const *text,float &out) {
    if(!text)return false;
    char *end=nullptr;
    float const value=std::strtof(text,&end);
    if(end==text || !valid_lod_bias(value))return false;
    while(*end==' ' || *end=='\t' || *end=='\r' || *end=='\n')++end;
    if(*end)return false;
    out=value;
    return true;
}
inline std::atomic<float> &global_lod_bias_storage() {
    static std::atomic<float> value{1.0f};
    return value;
}
inline bool set_global_lod_bias(float value) {
    if(!valid_lod_bias(value))return false;
    global_lod_bias_storage().store(value,std::memory_order_relaxed);
    return true;
}
inline float get_global_lod_bias() {
    return global_lod_bias_storage().load(std::memory_order_relaxed);
}
inline double effective_lod_bias(float local,float global) {
    return valid_lod_bias(local) && valid_lod_bias(global)
        ? double(local)*double(global):1.0;
}
inline float lod_biased_radius(float radius,double bias) {
    if(!std::isfinite(radius) || radius<0.0f ||
       !std::isfinite(bias) || !(bias>0.0))return -1.0f;
    double const scaled=double(radius)/bias;
    double const max_radius=(std::numeric_limits<float>::max)();
    return float(scaled>max_radius?max_radius:scaled);
}
// Accessed on the native game thread only. Render snapshots carry the local
// bias, so the renderer never dereferences native Thing or template pointers.
class thing_lod_bias_registry {
    struct record {
        uint32_t signature=0;
        float bias=1.0f;
        bool is_template=false,static_template=false;
    };
    std::unordered_map<uintptr_t,record> records_;
    uintptr_t world_=0,static_world_=0;
public:
    void prepare_world(uintptr_t world,bool is_static=false) {
        if(!world)return;
        if(is_static) {
            if(static_world_!=world) {
                clear();static_world_=world;
            }
        } else if(world_!=world) {
            for(auto it=records_.begin();it!=records_.end();) {
                if(it->second.static_template)++it;
                else it=records_.erase(it);
            }
            world_=world;
        }
    }
    void clear() {records_.clear();world_=static_world_=0;}
    void erase(uintptr_t address) {records_.erase(address);}
    bool set(uintptr_t address,uint32_t signature,float bias,
             bool is_template=false,bool is_static=false) {
        if(address<0x10000U || !valid_lod_bias(bias))return false;
        records_[address]={signature,bias,is_template,is_template&&is_static};
        return true;
    }
    bool get(uintptr_t address,uint32_t signature,float &bias) const {
        bias=1.0f;
        auto const it=records_.find(address);
        if(it==records_.end() ||
           (!it->second.is_template && it->second.signature!=signature))return false;
        bias=it->second.bias;
        return true;
    }
    float get_owner(uint64_t owner) const {
        float bias=1.0f;
        if(owner)get(uintptr_t(owner>>32U),uint32_t(owner),bias);
        return bias;
    }
};
inline thing_lod_bias_registry &get_thing_lod_bias_registry() {
    static thing_lod_bias_registry registry;
    return registry;
}
} // namespace jkgm
