#pragma once
// CPU-only validation for the shared compute/graphics ABI. No GL calls.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>
namespace jkgm::modern_gl {
struct gpu_group_candidate {
    std::array<float,4> eye{};
    std::array<uint32_t,4> meta{};
};
struct gpu_group_plane {std::array<float,4> anchor{},normal{};};
struct gpu_group_texel_span {size_t source,destination,count;};
struct gpu_group_job {
    std::array<uint32_t,4> input{},output{},merge{};
};
// The reflection shader deliberately ignores seed fields. Reject rather
// than silently accepting a main-camera job or binding its output there.
inline bool gpu_reflection_group_layout(std::vector<gpu_group_job> const& jobs,
    size_t stride,bool mdi,bool bind_model_output,
    size_t plane_count=0U,bool allow_bounds=false,bool allow_radial=false)
{
    if(stride!=6U || !mdi || bind_model_output)return false;
    for(auto const& j:jobs) {
        // 0: frustum only (or no bounds); 1: frustum + radial;
        // 3: radial only. All nonzero modes require a valid bounds record.
        auto const mode=j.merge[3];
        if(j.output[1] || j.merge[1] ||
           (mode && (!allow_radial || !j.merge[0] || (mode!=1U && mode!=3U))) ||
           (j.merge[0] && (!allow_bounds || j.merge[0]>plane_count)))return false;
    }
    return true;
}
// Readback checks are independent of GL and of the compute shader.
// Validate command fields before interpreting any generated membership.
inline bool gpu_group_command_valid(gpu_group_job const& j,
    uint32_t count,uint32_t instances,uint32_t first,int32_t base_vertex,
    uint32_t base_instance)
{
    return count==j.output[2] && first==j.output[3] && base_vertex==0 &&
        base_instance==j.merge[2] && instances>=j.output[1] &&
        uint64_t(instances)<=uint64_t(j.input[1])+j.output[1];
}
inline bool gpu_group_membership_valid(gpu_group_job const& j,
    uint32_t count,float const* ids,size_t floats,size_t instances)
{
    size_t const first=j.output[0];
    if(!ids || !instances || first>floats || count>floats-first)return false;
    for(size_t k=0;k<count;++k) {
        float const id=ids[first+k];
        if(!std::isfinite(id) || id<0.0f || id>=float(instances) ||
           std::floor(id)!=id)return false;
    }
    return true;
}
enum class gpu_group_check {ok,layout,workload};
inline constexpr size_t gpu_group_memory_budget=64U*1024U*1024U;
inline constexpr uint64_t gpu_group_job_work_limit=1048576U;
inline constexpr uint64_t gpu_group_dispatch_work_limit=16777216U;
inline gpu_group_check validate_gpu_group_dispatch(
    std::vector<gpu_group_candidate> const& candidates,size_t plane_count,
    std::vector<gpu_group_job> const& jobs,
    std::vector<std::array<float,4>> const& texels,
    size_t capacity,size_t instances,size_t stride,bool mdi,
    std::vector<gpu_group_texel_span> const* spans,uint64_t& work,
    bool reflection_bounds=false)
{
    using check=gpu_group_check;
    work=0;
    // Bound all arithmetic below even on the 32-bit JK process.
    if(!instances || (stride!=3U && stride!=6U) ||
       capacity>4194304U || instances>capacity/stride ||
       texels.size()>capacity || jobs.empty() || candidates.empty())
        return check::layout;
    if(jobs.size()>65536U || candidates.size()>1048576U ||
       plane_count>1048576U)return check::workload;
    size_t const prefix=instances*stride;
    if(spans) {
        size_t src=0,dst=0;
        for(auto const& s:*spans) {
            if(!s.count || s.source!=src || s.destination<dst ||
               s.source>texels.size() || s.count>texels.size()-s.source ||
               s.destination>capacity || s.count>capacity-s.destination)
                return check::layout;
            src=s.source+s.count;dst=s.destination+s.count;
        }
        if(src!=texels.size() || spans->empty() ||
           spans->front().destination!=0U || spans->front().count<prefix)
            return check::layout;
    } else if(texels.size()!=capacity || texels.size()<prefix)
        return check::layout;
    for(auto const& c:candidates)
        if(c.meta[0]>=instances || c.meta[1]>1U)return check::layout;
    std::vector<std::pair<size_t,size_t>> ranges;
    ranges.reserve(jobs.size());
    for(auto const& j:jobs) {
        size_t const first=j.input[0],n=j.input[1],p=j.input[2],np=j.input[3];
        size_t const seeds=j.output[1],sf=j.merge[0];
        if(!n || first>candidates.size() || n>candidates.size()-first ||
           (np && (p>plane_count || np>plane_count-p)) ||
           j.merge[1]>1U || !j.output[2] || j.output[2]%3U ||
           uint64_t(j.output[3])+j.output[2]>uint64_t(UINT32_MAX)+1U ||
           seeds>capacity*4U || n>capacity*4U-seeds ||
           j.output[0]%4U)return check::layout;
        size_t const total=n+seeds,base=j.output[0]/4U,extent=(total+3U)/4U;
        if(base<prefix || base>capacity || extent>capacity-base ||
           j.merge[2]!=(mdi?base:0U))return check::layout;
        if(total>16384U || np>4096U)return check::workload;
        // Conservative proxy for plane evaluations and candidate count.
        // Not a guarantee of execution time or a count of rank searches.
        // Charge partial bounds jobs for their frustum and radial tests.
        size_t const bounds_cost=reflection_bounds && j.merge[0]
            ?((j.merge[3]&2U)?0U:6U)+((j.merge[3]&1U)?3U:0U):0U;
        uint64_t const cost=uint64_t(n)*((std::max)(size_t(1),np)+bounds_cost)+seeds;
        if(cost>gpu_group_job_work_limit ||
           cost>gpu_group_dispatch_work_limit-work)return check::workload;
        work+=cost;
        ranges.emplace_back(base,base+extent);
        bool const interleaved=j.merge[1]!=0U;
        if(interleaved) {
            if(!seeds || sf>candidates.size() || seeds>candidates.size()-sf)
                return check::layout;
            uint32_t previous=0;
            for(size_t k=0;k<seeds;++k) {
                uint32_t const rank=candidates[sf+k].meta[2];
                if(rank>=total || (k && rank<=previous))return check::layout;
                previous=rank;
            }
        }
        // Prefix jobs preserve the CPU-visible seed IDs, including a
        // partially filled final texel. Interleaved jobs write everything.
        size_t const staged=interleaved?0U:(seeds+3U)/4U;
        size_t source=base;
        if(spans) {
            auto it=std::lower_bound(spans->begin(),spans->end(),base,
                [](gpu_group_texel_span const& s,size_t x) {
                    return s.destination+s.count<=x;
                });
            if(staged) {
                if(it==spans->end() || it->destination>base ||
                   it->destination+it->count<base+staged)return check::layout;
                source=it->source+base-it->destination;
            }
            // Do not overwrite other staged data. Padding in the last
            // seed texel is allowed; it is inside the reserved job range.
            // If the remaining GPU IDs fit entirely inside padding
            // of the last uploaded seed texel, the staging span may
            // legitimately continue into the next ordinary draw range.
            if(staged<extent && it!=spans->end() &&
               it->destination<base+extent) {
                if(it->destination+it->count>base+staged ||
                   !staged)return check::layout;
                ++it;
                if(it!=spans->end() && it->destination<base+extent)
                    return check::layout;
            }
        }
        if(!interleaved)for(size_t k=0;k<seeds;++k) {
            float const id=texels[source+k/4U][k%4U];
            if(!std::isfinite(id) || id<0.0f ||
               id>=float(instances) || std::floor(id)!=id)return check::layout;
        }
    }
    std::sort(ranges.begin(),ranges.end());
    for(size_t i=1;i<ranges.size();++i)
        if(ranges[i].first<ranges[i-1].second)return check::layout;
    return check::ok;
}
} // namespace jkgm::modern_gl
