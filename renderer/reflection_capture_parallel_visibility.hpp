#pragma once
// Immutable CPU visibility work for secondary reflection cameras.
// Workers may read captured 3DO geometry, transforms, camera matrices and
// portal masks; engine reads, material resolution and GL remain serial.
#include "gpu_3do_preview.hpp"
#include "cpu_render_workers.hpp"
#include "gpu_3do_compat.hpp"
#include "gpu_3do_frustum.hpp"
#include "gpu_3do_modelview.hpp"
#include "reflection_probe_range.hpp"
#include "reflection_capture_batch_order.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace jkgm {
// Independently select the CPU execution strategy and GPU submission route.
// Auto preserves the historical dependency on worker preparation; explicit
// modes support a controlled serial-vs-parallel comparison of the same path.
struct reflection_capture_execution_policy {
    bool workers=false,precompute=false,prepare_batches=false,allow_instancing=false;
};
inline reflection_capture_execution_policy reflection_capture_policy(
    int multithreading_mode,int submission_mode) {
    bool const workers=multithreading_mode>=1;
    bool const batches=submission_mode<0?workers:submission_mode>=1;
    return {workers,workers || batches,batches,
            batches && (submission_mode<0 || submission_mode>=2)};
}
// Shared eligibility guards for the capture collector and its CPU prepass.
// Ownership, portal visibility and static EnvMap rules are separate.
inline bool reflection_capture_model_preeligible(gpu_3do_instance const &inst,
                                                  bool planar) {
    return !inst.shadow_only && !inst.camera_hud &&
           !inst.is_sprite_quad && !inst.is_projected_decal &&
           !(planar?inst.thing_opacity<=0.f:inst.thing_opacity<0.999f) &&
           inst.effective_geometry_mode>=3U && inst.geometry &&
           (!planar || !inst.geometry->groups.empty()) &&
           gpu_3do_matrix_finite(inst.transform);
}
enum class reflection_capture_cull : uint8_t {
    visible=0U,range=2U,frustum=3U,portal=4U,
    backface=5U
};

// Use the exact tests and ordering of the serial Cube/Planar paths.
// Radius is supplied by the capture policy (zero disables clipping).
inline reflection_capture_cull reflection_capture_bounds_reason(
    gpu_3do_matrix34 const &modelview,
    gpu_3do_native_frustum const &frustum,
    float radius,
    std::array<float,3> const &lo,std::array<float,3> const &hi,
    bool *fully_inside=nullptr,bool *range_inside=nullptr,
    bool skip_frustum=false,bool skip_range=false,
    radial_depth_limits const *depth=nullptr)
{
    if(fully_inside)*fully_inside=false;
    if(range_inside)*range_inside=false;
    if(radius>0.0f && !skip_range &&
       reflection_probe_bounds_outside_range(modelview,lo,hi,radius,range_inside,depth))
        return reflection_capture_cull::range;
    // Frustum and radial containment are independent.
    if(!skip_frustum &&
       gpu_3do_batch_outside_frustum(frustum,modelview,lo,hi,fully_inside))
        return reflection_capture_cull::frustum;
    return reflection_capture_cull::visible;
}

// Native-order runs split at both submission-key and native-translucency
// changes. The latter is an ordering barrier, not necessarily a draw split.
struct reflection_capture_prepared_run {
    gpu_3do_group_submission::capture_key key{};
    size_t first=0U,count=0U;
    bool native_translucent=false;
};
struct reflection_capture_prepared_batches {
    std::vector<reflection_capture_prepared_run> runs;
    std::vector<int> counts;
    // GL element-buffer byte offsets, never dereferenced. The actual
    // uploaded index format is selected on the render thread.
    std::vector<void const *> offsets16,offsets32;
    bool ready=false;
    void reset() {
        ready=false;
        runs.clear();counts.clear();offsets16.clear();offsets32.clear();
    }
    void build(gpu_3do_geometry const &geo,
               std::vector<uint32_t> const &visible,bool force_solid) {
        reset();
        auto const &meta=geo.cached_group_submissions();
        for(auto index:visible) {
            auto const &entry=meta[index];
            auto const &key=entry.capture_keys[force_solid?1U:0U];
            if(runs.empty() || runs.back().key!=key ||
               runs.back().native_translucent!=entry.native_translucent)
                runs.push_back({key,counts.size(),0U,entry.native_translucent});
            ++runs.back().count;
            counts.push_back(static_cast<int>(entry.index_count));
            auto const first=entry.index_offset_bytes/sizeof(uint32_t);
            offsets16.push_back(reinterpret_cast<void const *>(first*sizeof(uint16_t)));
            offsets32.push_back(reinterpret_cast<void const *>(first*sizeof(uint32_t)));
        }
        ready=true;
    }
    // The established sorter changes only opaque spans of >=3 groups.
    // Check the same condition at run granularity. If an inversion exists
    // in such a span, fall back to the established per-group sort.
    template<class IsOpaque>
    bool source_order_valid(IsOpaque is_opaque,
                            reflection_capture_batch_order_stats &stats) const {
        stats={};
        size_t span=0U;
        bool inversion=false,valid=true;
        gpu_3do_group_submission::capture_key previous{};
        auto finish_span=[&] {
            stats.opaque_ranges+=span;
            if(span>=3U) {
                ++stats.sorted_spans;
                if(inversion)valid=false;
            }
            span=0U;inversion=false;
        };
        for(auto const &run:runs) {
            if(run.native_translucent || !is_opaque(run.key)) {
                finish_span();
                stats.source_order_ranges+=run.count;
                continue;
            }
            if(span && run.key<previous)inversion=true;
            previous=run.key;
            span+=run.count;
        }
        finish_span();
        return valid;
    }
};
// Instancing must not replace a mesh's exact visible sequence by the
// union of other instances' ranges. Match the immutable mesh, GeoMode's
// solid override and winding, then compare every selected group index.
inline uint64_t reflection_capture_instance_hash(
    gpu_3do_instance const &inst,std::vector<uint32_t> const &visible,
    bool reversed) {
    uint64_t h=inst.id;
    auto mix=[&](uint64_t v) {h^=v+0x9e3779b97f4a7c15ULL+(h<<6U)+(h>>2U);};
    mix(uint64_t(reinterpret_cast<uintptr_t>(inst.geometry.get())));
    mix(inst.effective_geometry_mode==3U);mix(reversed);
    for(auto index:visible)mix(index);
    return h;
}
inline bool reflection_capture_instance_compatible(
    gpu_3do_instance const &a,std::vector<uint32_t> const &a_visible,bool a_reversed,
    gpu_3do_instance const &b,std::vector<uint32_t> const &b_visible,bool b_reversed) {
    return a.id==b.id && a.geometry==b.geometry && a_reversed==b_reversed &&
        (a.effective_geometry_mode==3U)==(b.effective_geometry_mode==3U) &&
        a_visible==b_visible;
}
// GL 3.3 has no instanced MultiDrawElements. Keep MultiDraw for small
// buckets whenever individual instanced ranges would increase draw calls.
inline bool reflection_capture_instancing_worthwhile(
    size_t members,size_t ranges,size_t material_batches,size_t limit) {
    return members>=2U && limit>0U && material_batches>0U &&
        ((members+limit-1U)/limit)*ranges<members*material_batches;
}
// SSBO records have no uniform-array limit. Keep a bounded maximum to
// avoid very large individual draws on low-power drivers. The caller must
// prove the entire bucket was uploaded before enabling the larger chunk.
inline size_t reflection_capture_instance_chunk_limit(size_t uniform_limit,bool buffered,bool large_batches) {
    return buffered && large_batches?(std::max)(uniform_limit,size_t(1024)):uniform_limit;
}
// Material keys and native translucency are submission state: the
// cube capture uses depth writes and alpha tests, not blending.
inline bool reflection_capture_gpu_group_geometry(gpu_3do_geometry const& geo,bool /*solid*/) {
    auto const& meta=geo.cached_group_submissions();
    // Source polygon warping is no longer a submission restriction:
    // cached triangles use ordinary culling with geometric face planes.
    // Retain rejection of legacy groups that still bypass triangle culling.
    if(meta.empty() || meta.size()>65536U || geo.procedural_sprite)return false;
    for(auto const& e:meta)
        if(!e.index_count || geo.groups[e.group_index].nonplanar)return false;
    return true;
}
// Persistent CPU-side dispatch templates contain only immutable mesh
// metadata. Never retain live material decisions, GL object addresses,
// instance indices, or compute plane/bounds offsets across frames.
struct reflection_gpu_template_range {
    uint32_t group=0,first_index=0,index_count=0,plane_start=0,plane_count=0;
    bool valid=false;
};
struct reflection_gpu_template_run {
    gpu_3do_group_submission::capture_key key{};
    size_t first=0,count=0;
};
struct reflection_gpu_template {
    std::vector<reflection_gpu_template_range> ranges;
    std::vector<reflection_gpu_template_run> runs;
};
class reflection_gpu_template_cache {
    using key_type=std::tuple<uintptr_t,bool,uint32_t,uint32_t,uint32_t>;
    struct entry {
        std::weak_ptr<gpu_3do_geometry const> owner;
        reflection_gpu_template plan;
    };
    std::map<key_type,entry> entries_;
    size_t ranges_=0;
public:
    // Bound retained memory in the 32-bit game. Large meshes still use
    // the original collector. Clear as a unit only at a cache miss.
    static constexpr size_t max_entries=1024U,max_ranges=32768U;
    uint64_t hits=0,misses=0,resets=0,oversize=0;
    size_t retained_ranges() const{return ranges_;}
    size_t entries() const{return entries_.size();}
    void clear() {entries_.clear();ranges_=0;}
    template<class ValidateRange>
    reflection_gpu_template const* get(
        std::shared_ptr<gpu_3do_geometry const> const& geo,bool solid,
        uint32_t stride,uint32_t mesh_first,uint32_t mesh_count,
        ValidateRange validate_range) {
        if(!geo || geo->groups.empty() || geo->groups.size()>max_ranges) {
            ++oversize;return nullptr;
        }
        key_type const key{reinterpret_cast<uintptr_t>(geo.get()),solid,
            stride,mesh_first,mesh_count};
        auto it=entries_.find(key);
        if(it!=entries_.end()) {
            if(!it->second.owner.expired() &&
               !it->second.owner.owner_before(geo) &&
               !geo.owner_before(it->second.owner)) {
                ++hits;return &it->second.plan;
            }
            ranges_-=it->second.plan.ranges.size();entries_.erase(it);
        }
        ++misses;
        if(entries_.size()>=max_entries || geo->groups.size()>max_ranges-ranges_) {
            clear();++resets;
        }
        entry fresh{};
        fresh.owner=geo;
        auto& plan=fresh.plan;
        auto const& meta=geo->cached_group_submissions();
        plan.ranges.reserve(meta.size());
        for(auto const& e:meta) {
            auto const& group=geo->groups[e.group_index];
            auto const& material=e.capture_keys[solid?1U:0U];
            reflection_gpu_template_range range{};
            range.group=e.group_index;
            range.index_count=group.count;
            range.plane_start=group.plane_start;
            range.plane_count=(!(group.face_type&1U) &&
                group.plane_start<=geo->face_planes.size() &&
                group.plane_count<=geo->face_planes.size()-group.plane_start)
                ?group.plane_count:0U;
            range.valid=validate_range(group,range.first_index);
            if(plan.runs.empty() || plan.runs.back().key!=material)
                plan.runs.push_back({material,plan.ranges.size(),0U});
            ++plan.runs.back().count;
            plan.ranges.push_back(range);
        }
        ranges_+=plan.ranges.size();
        return &entries_.emplace(key,std::move(fresh)).first->second.plan;
    }
};
struct reflection_capture_parallel_visibility {
    gpu_3do_matrix34 modelview{};
    std::vector<reflection_capture_cull> groups; // native group indices (noncompact path)
    std::vector<uint32_t> visible_groups; // source order, same indices as cached submissions
    size_t range_rejected=0U,backface_rejected=0U;
    bool compact_ready=false,gpu_deferred=false;
    reflection_capture_prepared_batches batches;
    reflection_capture_cull mesh=reflection_capture_cull::visible;
    bool ready=false,mesh_inside=false,mesh_range_inside=false;
    size_t group_frustum_tests_avoided=0U,group_range_tests_avoided=0U;
};

enum class reflection_capture_cpu_route : uint8_t {
    ineligible,whole_mesh_rejected,remaining
};
inline reflection_capture_cpu_route reflection_capture_classify_cpu_route(
    bool eligible,reflection_capture_parallel_visibility const& vis)
{
    if(!eligible)return reflection_capture_cpu_route::ineligible;
    if(vis.ready && vis.mesh!=reflection_capture_cull::visible)
        return reflection_capture_cpu_route::whole_mesh_rejected;
    // Unready and deferred records may still need serial replay.
    return reflection_capture_cpu_route::remaining;
}
inline bool reflection_capture_needs_cpu(size_t index,bool dispatched,
    std::vector<int> const& membership)
{
    return !dispatched || index>=membership.size() || membership[index]<0;
}

inline void prepare_reflection_capture_parallel_visibility(
    gpu_3do_instance const &inst,
    gpu_3do_matrix34 const &view,
    gpu_3do_native_frustum const &frustum,
    float thing_radius,
    reflection_capture_parallel_visibility &out,
    bool accept_whole_mesh=false,bool test_backfaces=true,
    bool compact=false,bool prepare_batches=false,bool defer_gpu_groups=false,
    bool defer_partial_frustum=false,bool defer_partial_radial=false,
    radial_depth_limits const *depth=nullptr)
{
    out.ready=false;
    out.compact_ready=false;
    out.gpu_deferred=false;
    out.batches.reset();
    out.visible_groups.clear();
    // Do not resize from zero on the existing classification path: retain
    // its live size as well as capacity to avoid adding initialization cost.
    if(compact)out.groups.clear();
    out.range_rejected=out.backface_rejected=0U;
    out.mesh_inside=false;
    out.mesh_range_inside=false;
    out.group_frustum_tests_avoided=0U;
    out.group_range_tests_avoided=0U;
    out.mesh=reflection_capture_cull::visible;
    if(!inst.geometry || !gpu_3do_matrix_finite(inst.transform))
        return; // fail open to the original serial collector
    out.modelview=gpu_3do_native_modelview(view,inst.transform);
    if(!gpu_3do_matrix_finite(out.modelview))return;
    auto const &geo=*inst.geometry;
    std::array<float,3> lo{},hi{};
    bool const has_bounds=geo.cached_group_bounds(lo,hi);
    if(has_bounds) {
        out.mesh=reflection_capture_bounds_reason(
            out.modelview,frustum,thing_radius,lo,hi,
            accept_whole_mesh?&out.mesh_inside:nullptr,
            accept_whole_mesh?&out.mesh_range_inside:nullptr,false,false,depth);
        if(out.mesh!=reflection_capture_cull::visible) {
            out.groups.clear();
            out.ready=true;
            return;
        }
    }
    if(defer_gpu_groups && compact && prepare_batches &&
       (out.mesh_inside || (defer_partial_frustum && has_bounds && accept_whole_mesh)) &&
       (thing_radius<=0.0f || out.mesh_range_inside ||
        (defer_partial_radial && has_bounds && accept_whole_mesh &&
         std::isfinite(thing_radius) && thing_radius>0.0f))) {
        out.gpu_deferred=true;out.ready=true;return;
    }
    std::array<float,3> local_eye{};
    bool const has_local_eye=test_backfaces &&
        gpu_3do_local_eye(out.modelview,local_eye);
    if(!compact)out.groups.resize(geo.groups.size());
    for(size_t i=0;i<geo.groups.size();++i) {
        auto const &group=geo.groups[i];
        bool const accepted_frustum=out.mesh_inside && group.count!=0U;
        bool const accepted_range=out.mesh_range_inside && group.count!=0U;
        auto reason=reflection_capture_bounds_reason(
            out.modelview,frustum,thing_radius,
            group.bounds_min,group.bounds_max,nullptr,nullptr,
            accepted_frustum,accepted_range,depth);
        if(accepted_range)++out.group_range_tests_avoided;
        if(accepted_frustum && reason!=reflection_capture_cull::range)
            ++out.group_frustum_tests_avoided;
        if(reason==reflection_capture_cull::visible &&
           has_local_eye && !(group.face_type&0x1U) &&
           group.plane_count>0 &&
           group.plane_start+group.plane_count<=geo.face_planes.size()) {
            bool any_visible=false;
            for(uint32_t p=group.plane_start;
                p<group.plane_start+group.plane_count;++p) {
                auto const &plane=geo.face_planes[p];
                if(gpu_3do_face_facing_camera(
                       local_eye,plane.anchor,plane.normal)) {
                    any_visible=true;
                    break;
                }
            }
            if(!any_visible)reason=reflection_capture_cull::backface;
        }
        if(compact) {
            if(reason==reflection_capture_cull::visible)
                out.visible_groups.push_back(uint32_t(i));
            else if(reason==reflection_capture_cull::range)
                ++out.range_rejected;
            else if(reason==reflection_capture_cull::backface)
                ++out.backface_rejected;
        } else out.groups[i]=reason;
    }
    if(compact && prepare_batches)
        out.batches.build(geo,out.visible_groups,inst.effective_geometry_mode==3U);
    out.compact_ready=compact;
    out.ready=true;
}
} // namespace jkgm
