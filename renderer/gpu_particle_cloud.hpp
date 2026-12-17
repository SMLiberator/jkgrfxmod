#pragma once
// Immutable GPU submission snapshot of one native rdParticle cloud.
// JKGM emits camera-facing quads from a per-Thing vertex list. Reproduce
// those quads in GPU-owned geometry; no rdCache triangle submission needed.
#include "gpu_3do_preview.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>
#include <unordered_map>

namespace jkgm {
// Appearance overrides belong to generated type=particle Things, not the
// shared MAT or rdParticle resource. Keep native radius as the longest half-side.
struct particle_variation {
    float min_size=1.0f,max_size=1.0f;
    float min_roll=0.0f,max_roll=0.0f; // degrees
};
inline bool valid_particle_variation(particle_variation const &v) {
    return std::isfinite(v.min_size) && std::isfinite(v.max_size) &&
           std::isfinite(v.min_roll) && std::isfinite(v.max_roll) &&
           v.min_size>=0.01f && v.max_size<=8.0f && v.min_size<=v.max_size &&
           v.min_roll>=-36000.0f && v.max_roll<=36000.0f &&
           v.min_roll<=v.max_roll;
}
inline bool default_particle_variation(particle_variation const &v) {
    return v.min_size==1.f && v.max_size==1.f &&
           v.min_roll==0.f && v.max_roll==0.f;
}
class particle_variation_registry {
    struct entry { uint32_t signature; particle_variation variation; };
    std::unordered_map<uintptr_t,entry> entries;
public:
    bool set(uintptr_t thing,uint32_t signature,particle_variation const &v) {
        if(!thing || !valid_particle_variation(v))return false;
        if(default_particle_variation(v)) { entries.erase(thing);return true; }
        if(entries.size()>=65536U && entries.find(thing)==entries.end())return false;
        entries[thing]={signature,v};
        return true;
    }
    particle_variation get(uintptr_t thing,uint32_t signature) const {
        auto const it=entries.find(thing);
        return it!=entries.end() && it->second.signature==signature
            ?it->second.variation:particle_variation{};
    }
    void clear() {entries.clear();}
};
inline float particle_random_fraction(uint32_t signature,uint32_t slot,uint32_t salt) {
    // Stateless independent samples, stable across camera passes and frames.
    uint32_t x=signature ^ ((slot+1U)*0x9e3779b9U) ^ salt;
    x^=x>>16U;x*=0x7feb352dU;x^=x>>15U;x*=0x846ca68bU;x^=x>>16U;
    return float(x>>8U)*(1.0f/16777216.0f);
}
struct particle_shape { float width_scale=1.f,height_scale=1.f,roll=0.f; };
inline particle_shape sample_particle_shape(unsigned width,unsigned height,
    bool aspect,particle_variation const &v,uint32_t signature,uint32_t slot)
{
    particle_shape r{};
    if(aspect && width && height) {
        float const longest=float(std::max(width,height));
        r.width_scale=float(width)/longest;
        r.height_scale=float(height)/longest;
    }
    float const size=v.min_size==v.max_size?v.min_size:
        v.min_size+(v.max_size-v.min_size)*particle_random_fraction(signature,slot,0xa341316cU);
    r.width_scale*=size;r.height_scale*=size;
    r.roll=v.min_roll==v.max_roll?v.min_roll:
        v.min_roll+(v.max_roll-v.min_roll)*particle_random_fraction(signature,slot,0xc8013ea4U);
    return r;
}
struct gpu_particle_dot {
    std::array<float,3> view_position{};
    uintptr_t material=0;
    int32_t cel=-1;
    float radius=0.0f; // rdParticle +0x34 already is a HALF size
    uint32_t light_mode=0U;
    bool textured=false;
    unsigned width=1,height=1;
    particle_shape shape{};
};
inline std::shared_ptr<gpu_3do_geometry const> make_gpu_particle_cloud(
    std::vector<gpu_particle_dot> const &dots)
{
    if(dots.empty() || dots.size()>256U)return {};
    auto geometry=std::make_shared<gpu_3do_geometry>();
    geometry->vertices.reserve(dots.size()*4U);
    geometry->indices.reserve(dots.size()*6U);
    geometry->groups.reserve(dots.size());
    for(auto const &dot:dots) {
        if(!dot.material || !std::isfinite(dot.radius) ||
           dot.radius<=0.0f || dot.radius>1000.0f ||
           dot.light_mode>3U ||
           (dot.textured && (dot.width==0U || dot.width>4096U ||
                             dot.height==0U || dot.height>4096U)))
            return {};
        for(float v:dot.view_position)if(!std::isfinite(v))return {};
        auto const &shape=dot.shape;
        if(!std::isfinite(shape.width_scale) || !std::isfinite(shape.height_scale) ||
           !std::isfinite(shape.roll) || shape.width_scale<=0.f ||
           shape.height_scale<=0.f || shape.width_scale>8.f || shape.height_scale>8.f)
            return {};
        float const hw=dot.radius*shape.width_scale,hh=dot.radius*shape.height_scale;
        float const wide=hw*1.4142135623730951f;
        std::array<std::array<float,2>,4> point=dot.textured
            ?std::array<std::array<float,2>,4>{{
                {{-hw,-hh}},{{hw,-hh}},{{hw,hh}},{{-hw,hh}}}}
            :std::array<std::array<float,2>,4>{{
                {{-wide,0}},{{0,-hh}},{{wide,0}},{{0,hh}}}};
        if(shape.roll!=0.f) {
            float const rad=shape.roll*0.01745329251994329577f;
            float const c=std::cos(rad),sn=std::sin(rad);
            for(auto &p:point) {
                float const x=p[0],z=p[1];
                p={{x*c-z*sn,x*sn+z*c}};
            }
        }
        float const u0=0.5f, v0=0.5f;
        float const u1=float(dot.width)-0.5f;
        float const v1=float(dot.height)-0.5f;
        std::array<std::array<float,2>,4> const uv{{
            {{u0,v1}},{{u1,v1}},{{u1,v0}},{{u0,v0}}
        }};
        gpu_3do_group group{};
        group.offset=static_cast<uint32_t>(geometry->indices.size());
        group.count=6;
        group.face_type=1U;
        group.material=dot.material;
        group.cel=dot.cel;
        group.solid_color=!dot.textured;
        uint32_t const first=static_cast<uint32_t>(geometry->vertices.size());
        for(int k=0;k<4;++k) {
            gpu_3do_vertex v{};
            v.x=dot.view_position[0]+point[k][0];
            v.y=dot.view_position[1];
            v.z=dot.view_position[2]+point[k][1];
            v.u=uv[k][0];v.v=uv[k][1];
            v.ny=v.lny=-1.0f;
            v.fax=dot.view_position[0];
            v.fay=dot.view_position[1];
            v.faz=dot.view_position[2];
            v.cr=v.cg=v.cb=1.0f;
            v.light_mode=dot.light_mode==0U?0.0f:1.0f;
            geometry->vertices.push_back(v);
        }
        auto const &v0p=geometry->vertices[first];
        group.bounds_min=group.bounds_max={{v0p.x,v0p.y,v0p.z}};
        for(uint32_t k=1;k<4;++k) {
            auto const &v=geometry->vertices[first+k];
            group.bounds_min[0]=std::min(group.bounds_min[0],v.x);
            group.bounds_min[2]=std::min(group.bounds_min[2],v.z);
            group.bounds_max[0]=std::max(group.bounds_max[0],v.x);
            group.bounds_max[2]=std::max(group.bounds_max[2],v.z);
        }
        group.centroid=dot.view_position;
        geometry->indices.insert(geometry->indices.end(),
                                  {first,first+1,first+2,
                                   first,first+2,first+3});
        geometry->groups.push_back(group);
        auto const pair=std::make_pair(group.material,group.cel);
        if(group.solid_color)geometry->solid_material_refs.push_back(pair);
        else geometry->material_refs.push_back(pair);
    }
    auto deduplicate=[](auto &refs) {
        std::sort(refs.begin(),refs.end());
        refs.erase(std::unique(refs.begin(),refs.end()),refs.end());
    };
    deduplicate(geometry->material_refs);
    deduplicate(geometry->solid_material_refs);
    return geometry;
}
} // namespace jkgm
