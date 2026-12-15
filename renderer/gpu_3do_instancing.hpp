#pragma once
// Production GPU 3DO instancing eligibility and indexed collection.
#include "gpu_3do_preview.hpp"
#include "gpu_3do_alpha.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>
#if defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
#include <emmintrin.h>
#define JKGM_3DO_SSE2 1
#else
#define JKGM_3DO_SSE2 0
#endif

namespace jkgm {
// Material eligibility bits used by the live indexed collector.
enum class gpu_3do_instancing_rejection : uint32_t {
    missing_geometry, alpha_policy, cutout_face, specular, normal_map,
    surface_map, environment_map, matcap, clearcoat, displacement,
    shadow_only, projected_decal, sprite, transient, saber_trail,
    camera_hud, skybox_lighting, dither, opacity, per_thing_lights,
    crossing_lighting, nonrigid_lighting, invalid_state, local_probe, count
};
// Masked and material-dithered fragments discard by coverage and write
// depth in the opaque pass. Mixed-alpha and blend-only remain separate.
// Per-Thing fades/dither still require the instance eligibility guard.
inline constexpr bool gpu_3do_instancing_opaque_policy(
    gpu_3do_alpha_mode policy) {
    return policy==gpu_3do_alpha_mode::solid ||
           policy==gpu_3do_alpha_mode::masked ||
           policy==gpu_3do_alpha_mode::dithered;
}
inline constexpr uint32_t gpu_3do_instancing_rejection_bit(
    gpu_3do_instancing_rejection r) {
    return 1U<<static_cast<uint32_t>(r);
}
// Fragment basis/position now follow the selected instance. Material
// uniforms can be shared by exact MAT/cel buckets, except captures whose
// binding may differ by Thing. Keep local-eye parallax and every existing
// per-instance lighting/alpha restriction until their state is batched.
inline constexpr uint32_t gpu_3do_instancing_material_policy(
    uint32_t reasons,bool enabled,int effective_reflection_mode) {
    if(!enabled)return reasons;
    using R=gpu_3do_instancing_rejection;
    constexpr uint32_t shared_features=
        gpu_3do_instancing_rejection_bit(R::specular) |
        gpu_3do_instancing_rejection_bit(R::normal_map) |
        gpu_3do_instancing_rejection_bit(R::surface_map) |
        gpu_3do_instancing_rejection_bit(R::environment_map) |
        gpu_3do_instancing_rejection_bit(R::matcap) |
        gpu_3do_instancing_rejection_bit(R::clearcoat);
    reasons &= ~shared_features;
    // Mode 7 uses a single shared capture. Modes 4/5/6 must not use
    // a first-member capture binding, even if the capture isn't ready.
    if(effective_reflection_mode>=4 && effective_reflection_mode<=6)
        reasons |= gpu_3do_instancing_rejection_bit(R::local_probe);
    return reasons;
}
// The map-free alpha shader derives the sun GGX view vector, normal
// basis and shadow coordinates from the selected instance's transform.
// Native point lights still require individual draw-wide uniforms. This
// predicate is supplementary to the existing material and instance guards.
inline constexpr bool gpu_3do_alpha_instancing_specular_allowed(
    bool sun_ggx_enabled,float strength,bool sun_active,bool point_active) {
    return !(strength>0.0f) ||
        (!point_active && (!sun_active || sun_ggx_enabled));
}
inline uint32_t gpu_3do_instancing_float_bits(float x) {
    uint32_t bits=0;
    std::memcpy(&bits,&x,sizeof(bits));
    return bits;
}
// Conservative rigid/model-state prerequisites shared by instancing and
// the ordinary alpha ordering proof. Per-Thing lights affect draw-state
// sharing, not the blend equation.
inline bool gpu_3do_instancing_base_candidate(
    gpu_3do_instance const &inst,uint64_t id,bool has_geometry)
{
    return id!=0 && has_geometry &&
        !inst.shadow_only && !inst.is_projected_decal &&
        !inst.is_sprite_quad && !inst.transient_procedural &&
        !inst.saber_trail_active && !inst.camera_hud &&
        !inst.skybox_vertex_lighting &&
        !inst.thing_dither && inst.thing_opacity==1.0f &&
        !inst.crossing_lighting && !inst.nonrigid_light_transform;
}
// Keep the existing draw-wide light uniform restriction for EVERY instance
// submission, including the buffered alpha planner.
inline bool gpu_3do_instancing_instance_candidate(
    gpu_3do_instance const &inst,uint64_t id,bool has_geometry)
{
    return inst.num_lights==0U &&
        gpu_3do_instancing_base_candidate(inst,id,has_geometry);
}
inline bool gpu_3do_instancing_instance_candidate(gpu_3do_instance const &inst)
{
    return gpu_3do_instancing_instance_candidate(inst,inst.id,!!inst.geometry);
}
inline bool gpu_3do_instancing_conservative_candidate(
    gpu_3do_instance const &inst,gpu_3do_group const &group,
    gpu_3do_alpha_mode policy,bool material_view_dependent)
{
    return gpu_3do_instancing_instance_candidate(inst) &&
        gpu_3do_instancing_opaque_policy(policy) &&
        (group.face_type&0x2U)==0U && !material_view_dependent;
}
inline bool gpu_3do_instancing_capture_state(
    gpu_3do_instance const &inst,bool reversed_winding,
    std::array<uint32_t,11> &state)
{
    if(!std::isfinite(inst.ambient) || !std::isfinite(inst.attenuation) ||
       !std::isfinite(inst.effective_light_mode))return false;
    for(float x:inst.colormap_tint)if(!std::isfinite(x))return false;
    for(float x:inst.sector_tint)if(!std::isfinite(x))return false;
    state[0]=gpu_3do_instancing_float_bits(inst.ambient);
    state[1]=gpu_3do_instancing_float_bits(inst.attenuation);
    state[2]=gpu_3do_instancing_float_bits(inst.effective_light_mode);
    for(size_t i=0;i<3;++i) {
        state[3+i]=gpu_3do_instancing_float_bits(inst.colormap_tint[i]);
        state[6+i]=gpu_3do_instancing_float_bits(inst.sector_tint[i]);
    }
    state[9]=inst.effective_geometry_mode;
    state[10]=uint32_t(reversed_winding) |
        (uint32_t(inst.world_lighting_exempt)<<1U) |
        (uint32_t(inst.sector_tint_valid)<<2U);
    return true;
}
// Three RGBA32F texels store affine rows; directions have w=0, origin w=1.
inline std::array<std::array<float,4>,3> gpu_3do_instance_transform_texels(
    std::array<float,12> const &m) {
    return {{{{m[0],m[3],m[6],m[9]}},
             {{m[1],m[4],m[7],m[10]}},
             {{m[2],m[5],m[8],m[11]}}}};
}
inline bool gpu_3do_instance_buffer_can_fit(
    size_t transforms,size_t membership_texels,size_t max_texels) {
    return transforms<=16777216U && transforms<=max_texels/3U &&
        membership_texels<=max_texels-transforms*3U;
}
// Main-camera collector: classify a mesh once per source instance, then
// address its immutable group slots directly. All slot IDs are frame-local;
// zero is the empty sentinel. Exact material/policy variants get distinct
// slots even when they share the same geometry and group index.
template<class Member>
class gpu_3do_indexed_instancing_collector {
    using mesh_key=std::tuple<uint64_t,uintptr_t,std::array<uint32_t,11>>;
public:
    // Lazily populated after visibility, valid for this collection pass
    // only. Nonzero material means policy is resolved; slot is nonzero
    // only after a visible, eligible anchor has been emitted.
    struct collection_range {
        uintptr_t material=0U;
        gpu_3do_alpha_mode policy=gpu_3do_alpha_mode::solid;
        size_t slot=0U;
    };
    // Material order is preserved for the remaining general collector.
    // Already anchored ranges cannot emit new pending draws, so they can
    // be visited separately without perturbing draw or alpha ordering.
    struct fast_collection_range {
        size_t group_index,slot;
        uint32_t plane_start,plane_count;
    };
    // Each lane belongs to a different already anchored single-plane
    // group. No gathers or horizontal dot products in the hot loop.
    struct fast_plane_block {
        std::array<size_t,4> indices{};
        std::array<float,4> nx{},ny{},nz{},d{};
        struct result { unsigned facing,uncertain; };
        result classify(std::array<float,3> const &eye,float margin) const {
#if JKGM_3DO_SSE2
            __m128 side=_mm_sub_ps(_mm_add_ps(_mm_add_ps(
                _mm_mul_ps(_mm_set1_ps(eye[0]),_mm_loadu_ps(nx.data())),
                _mm_mul_ps(_mm_set1_ps(eye[1]),_mm_loadu_ps(ny.data()))),
                _mm_mul_ps(_mm_set1_ps(eye[2]),_mm_loadu_ps(nz.data()))),
                _mm_loadu_ps(d.data()));
            unsigned const facing=unsigned(_mm_movemask_ps(
                _mm_cmpgt_ps(side,_mm_set1_ps(margin))));
            unsigned const away=unsigned(_mm_movemask_ps(
                _mm_cmplt_ps(side,_mm_set1_ps(-margin))));
            return {facing,15U & ~(facing|away)};
#else
            unsigned facing=0U,uncertain=0U;
            for(unsigned i=0;i<4;++i) {
                float const side=eye[0]*nx[i]+eye[1]*ny[i]+eye[2]*nz[i]-d[i];
                if(side>margin)facing|=1U<<i;
                else if(!(side< -margin))uncertain|=1U<<i;
            }
            return {facing,uncertain};
#endif
        }
    };
    static constexpr bool simd_backfaces_supported=JKGM_3DO_SSE2!=0;
    struct fast_collection_layout {
        std::vector<fast_collection_range> anchored;
        std::vector<size_t> remaining;
        std::vector<fast_plane_block> plane_blocks;
        std::vector<size_t> scalar_indices;
        bool dirty=true,simd_ready=false;
    };
private:
    struct mesh_class {
        std::vector<size_t> heads;
        std::vector<collection_range> layout;
        fast_collection_layout fast;
    };
public:
    struct range_slot {
        uintptr_t material=0U;
        gpu_3do_alpha_mode policy=gpu_3do_alpha_mode::solid;
        size_t next=0U;
        size_t buffer_offset=0U;
        bool eligible=false;
        std::vector<Member> members;
    };
private:
    std::map<mesh_key,size_t> lookup;
    std::vector<mesh_class> classes;
    std::vector<range_slot> slots;
    size_t used_classes=0U,used_slots=0U;
public:
    void reset() {
        lookup.clear();
        used_classes=0U;
        used_slots=0U;
    }
    size_t classify(uint64_t mesh_id,uintptr_t geometry,
                    std::array<uint32_t,11> const &state,size_t group_count) {
        auto const found=lookup.try_emplace(
            mesh_key{mesh_id,geometry,state},used_classes);
        if(found.second) {
            if(classes.size()<=used_classes)classes.emplace_back();
            auto &entry=classes[used_classes++];
            entry.heads.assign(group_count,0U);
            entry.layout.clear();
            entry.fast.dirty=true;
        }
        return found.first->second;
    }
    std::vector<collection_range> &collection_layout(size_t mesh) {
        auto &entry=classes[mesh];
        if(entry.layout.size()!=entry.heads.size())
            entry.layout.resize(entry.heads.size());
        return entry.layout;
    }
    void mark_collection_slot(size_t mesh,size_t group,size_t slot) {
        auto &entry=classes[mesh];
        entry.layout[group].slot=slot;
        entry.fast.dirty=true;
    }
    fast_collection_layout const &fast_layout(size_t mesh,
        gpu_3do_geometry const &geo,std::vector<size_t> const &order,
        bool use_simd=false) {
        auto &entry=classes[mesh];
        auto &fast=entry.fast;
        if(fast.dirty) {
            fast.anchored.clear();
            fast.remaining.clear();
            for(size_t index:order) {
                auto const &group=geo.groups[index];
                auto const &layout=entry.layout[index];
                if(group.count==0U || layout.slot==0U || layout.material==0U) {
                    fast.remaining.push_back(index);
                    continue;
                }
                uint32_t const count=(!(group.face_type&0x1U) &&
                    group.plane_start<=geo.face_planes.size() &&
                    group.plane_count<=geo.face_planes.size()-group.plane_start)
                    ?group.plane_count:0U;
                fast.anchored.push_back({index,layout.slot,group.plane_start,count});
            }
            fast.dirty=false;
            fast.simd_ready=false;
        }
        if(use_simd && simd_backfaces_supported && !fast.simd_ready) {
            fast.plane_blocks.clear();
            fast.scalar_indices.clear();
            auto const &cache=geo.cached_compact_planes();
            if(cache.valid) {
                fast_plane_block block{};
                unsigned lane=0;
                for(size_t i=0;i<fast.anchored.size();++i) {
                    auto const &range=fast.anchored[i];
                    if(range.plane_count!=1U) {
                        fast.scalar_indices.push_back(i);
                        continue;
                    }
                    auto const &plane=cache.planes[range.plane_start];
                    block.indices[lane]=i;
                    block.nx[lane]=plane.nx;
                    block.ny[lane]=plane.ny;
                    block.nz[lane]=plane.nz;
                    block.d[lane]=plane.d;
                    if(++lane==4U) {
                        fast.plane_blocks.push_back(block);
                        lane=0U;
                    }
                }
                for(unsigned i=0;i<lane;++i)
                    fast.scalar_indices.push_back(block.indices[i]);
            }
            fast.simd_ready=true;
        }
        return fast;
    }
    template<class IsEligible>
    size_t find_range(size_t mesh,size_t group,uintptr_t material,
                      gpu_3do_alpha_mode policy,IsEligible &&is_eligible) {
        auto &head=classes[mesh].heads[group];
        for(size_t id=head;id!=0U;id=slots[id-1U].next) {
            auto const &slot=slots[id-1U];
            if(slot.material==material && slot.policy==policy)return id;
        }
        size_t const id=++used_slots;
        if(slots.size()<id)slots.emplace_back();
        auto &slot=slots[id-1U];
        slot.material=material;
        slot.policy=policy;
        slot.next=head;
        slot.eligible=is_eligible();
        slot.members.clear();
        head=id;
        return id;
    }
    // A partition is a submission-only slot; never link it into a mesh
    // layout or change the original opaque/alpha collection membership.
    size_t detached_range(uintptr_t material,gpu_3do_alpha_mode policy) {
        size_t const id=++used_slots;
        if(slots.size()<id)slots.emplace_back();
        auto &slot=slots[id-1U];
        slot.material=material;slot.policy=policy;slot.next=0U;
        slot.buffer_offset=0U;slot.eligible=true;slot.members.clear();
        return id;
    }
    range_slot &range(size_t id) { return slots[id-1U]; }
    range_slot const &range(size_t id) const { return slots[id-1U]; }
    // The renderer visits each source instance once, in ascending order.
    // Fail open for an accidental repeated or out-of-order member, leaving
    // that draw on the ordinary list instead of duplicating a batch owner.
    bool append(size_t id,Member const &member) {
        auto &slot=range(id);
        if(!slot.eligible || (!slot.members.empty() &&
           slot.members.back().instance_index>=member.instance_index))
            return false;
        slot.members.push_back(member);
        return true;
    }
};
} // namespace jkgm
