#pragma once
// Immutable CPU visibility work for secondary reflection cameras.
// Workers may read captured 3DO geometry, transforms, camera matrices and
// portal masks; engine reads, material resolution and GL remain serial.
#include "gpu_3do_preview.hpp"
#include "cpu_render_workers.hpp"
#include "gpu_3do_compat.hpp"
#include "gpu_3do_frustum.hpp"
#include "gpu_3do_modelview.hpp"
#include "dual_paraboloid_projection.hpp"
#include <array>
#include <cstdint>
#include <vector>

namespace jkgm {
// Assign whole mesh/face jobs without changing output indexing or order.
// Use the same estimate as main-camera weighted visibility. World jobs
// retain their cheap round-robin schedule.
struct reflection_capture_model_schedule {
    std::array<std::vector<size_t>,cpu_render_workers::max_lanes> jobs;
    void build(std::vector<gpu_3do_instance const *> const &models,
               size_t faces,unsigned lanes) {
        for(auto &list:jobs)list.clear();
        std::array<size_t,cpu_render_workers::max_lanes> weights{};
        for(size_t f=0;f<faces;++f) {
            for(size_t i=0;i<models.size();++i) {
                auto const *model=models[i];
                size_t const groups=model && model->geometry
                    ?model->geometry->groups.size():0U;
                auto const lane=cpu_render_workers::weighted_lane(
                    weights,groups+8U,lanes);
                jobs[lane].push_back(f*models.size()+i);
            }
        }
    }
    template<class Fn>
    void for_each(cpu_render_workers const &workers,unsigned lane,
                  size_t count,bool weighted,Fn &&fn) const {
        if(weighted) {
            for(auto job:jobs[lane])fn(job);
        } else workers.for_each_lane_job(lane,count,fn);
    }
};

enum class reflection_capture_cull : uint8_t {
    visible=0U,hemisphere=1U,range=2U,frustum=3U,portal=4U,
    backface=5U
};

// Use the exact tests and ordering of the serial Hemi/Cube/Planar paths.
// Radius is ONLY an explicit Hemi/Cube Thing limit; world and Planar use 0.
inline reflection_capture_cull reflection_capture_bounds_reason(
    gpu_3do_matrix34 const &modelview,
    gpu_3do_native_frustum const &frustum,
    bool paraboloid,float radius,
    std::array<float,3> const &lo,std::array<float,3> const &hi,
    bool *fully_inside=nullptr,bool *range_inside=nullptr,
    bool skip_frustum=false,bool skip_range=false)
{
    if(fully_inside)*fully_inside=false;
    if(range_inside)*range_inside=false;
    if(paraboloid)
        return dual_paraboloid_bounds_outside(modelview,lo,hi,radius)
            ?reflection_capture_cull::hemisphere
            :reflection_capture_cull::visible;
    if(radius>0.0f && !skip_range &&
       reflection_probe_bounds_outside_range(modelview,lo,hi,radius,range_inside))
        return reflection_capture_cull::range;
    // Frustum and radial containment are independent.
    if(!skip_frustum &&
       gpu_3do_batch_outside_frustum(frustum,modelview,lo,hi,fully_inside))
        return reflection_capture_cull::frustum;
    return reflection_capture_cull::visible;
}

struct reflection_capture_parallel_visibility {
    gpu_3do_matrix34 modelview{};
    std::vector<reflection_capture_cull> groups; // native group indices (noncompact path)
    std::vector<uint32_t> visible_groups; // source order, same indices as cached submissions
    size_t range_rejected=0U,backface_rejected=0U;
    bool compact_ready=false;
    reflection_capture_cull mesh=reflection_capture_cull::visible;
    bool ready=false,mesh_inside=false,mesh_range_inside=false;
    size_t group_frustum_tests_avoided=0U,group_range_tests_avoided=0U;
};

inline void prepare_reflection_capture_parallel_visibility(
    gpu_3do_instance const &inst,
    gpu_3do_matrix34 const &view,
    gpu_3do_native_frustum const &frustum,
    bool paraboloid,float thing_radius,
    reflection_capture_parallel_visibility &out,
    bool accept_whole_mesh=false,bool test_backfaces=true,
    bool compact=false)
{
    out.ready=false;
    out.compact_ready=false;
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
    if(geo.cached_group_bounds(lo,hi)) {
        out.mesh=reflection_capture_bounds_reason(
            out.modelview,frustum,paraboloid,thing_radius,lo,hi,
            accept_whole_mesh?&out.mesh_inside:nullptr,
            accept_whole_mesh?&out.mesh_range_inside:nullptr);
        if(out.mesh!=reflection_capture_cull::visible) {
            out.groups.clear();
            out.ready=true;
            return;
        }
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
            out.modelview,frustum,paraboloid,thing_radius,
            group.bounds_min,group.bounds_max,nullptr,nullptr,
            accepted_frustum,accepted_range);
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
            else if(reason==reflection_capture_cull::range ||
                    reason==reflection_capture_cull::hemisphere)
                ++out.range_rejected;
            else if(reason==reflection_capture_cull::backface)
                ++out.backface_rejected;
        } else out.groups[i]=reason;
    }
    out.compact_ready=compact;
    out.ready=true;
}
} // namespace jkgm
