#include "renderer/gpu_group_validation.hpp"
#include "renderer/modern_gl.hpp"
#include <cassert>
#include <cstring>
using namespace jkgm::modern_gl;
int main() {
    assert((context_candidates(0)==std::array<int,5>{46,45,44,43,33}));
    assert((context_candidates(44)==std::array<int,5>{44,43,33,0,0}));
    assert((context_candidates(33)==std::array<int,5>{33,0,0,0,0}));
    assert(!valid_address(0) && !valid_address(1) && !valid_address(2) && !valid_address(3));
    assert(!valid_address(std::numeric_limits<uintptr_t>::max()));
    assert(stream_capacity(0,16,1024)==1024);
    assert(stream_capacity(0,65537,1048576)==131072);
    assert(stream_capacity(65536,80000,100000)==100000);
    assert(stream_capacity(65536,32,1048576)==65536);
    assert(stream_capacity(0,1001,1000)==0);
    assert(stream_capacity(0,0,1000)==0);
    assert(instance_ssbo_limit(0,80,134217728,2147483647)==0);
    assert(instance_ssbo_limit(1,1,134217728,2147483647)==0);
    assert(instance_ssbo_limit(1,2,134217728,2147483647)==134217728);
    assert(instance_ssbo_limit(1,2,4294967296ULL,2147483647)==2147483632);
    assert(instance_ssbo_limit(1,2,15,2147483647)==0);
    assert(visibility_audit_counts_valid({100,0,39,0,0,0,0,61},100,false));
    assert(!visibility_audit_counts_valid({100,40,39,0,1,50,20,61},100,false));
    assert(!visibility_audit_counts_valid({100,0,39,0,0,0,0,60},100,false));
    assert(visibility_audit_counts_valid({100,40,39,0,1,50,20,61},100));
    assert(visibility_audit_counts_valid({100,40,40,1,1,50,20,60},100));
    assert(!visibility_audit_counts_valid({99,40,39,0,1,50,20,61},100));
    assert(!visibility_audit_counts_valid({100,40,39,0,1,50,20,60},100));
    assert(!visibility_audit_counts_valid({100,40,39,2,1,50,20,61},100));
    assert(!visibility_audit_counts_valid({100,40,39,0,1,50,51,61},100));
    assert(geometry_pool_fits(44,2,44,132));
    assert(!geometry_pool_fits(44,3,44,132));
    assert(!geometry_pool_fits(45,1,44,132));
    assert(!geometry_pool_fits(0,1,0,132));
    assert(!geometry_pool_fits(0,std::numeric_limits<size_t>::max(),44,132));
    assert(geometry_pool_range_valid(3,6,9));
    assert(!geometry_pool_range_valid(3,9,9));
    assert(!geometry_pool_range_valid(0,4,9));
    assert(!geometry_pool_range_valid(0,0,9));
    assert(indirect_batch_profitable(2,2));
    assert(indirect_batch_profitable(100,24));
    assert(!indirect_batch_profitable(1,24));
    assert(!indirect_batch_profitable(100,1));
    assert(!indirect_batch_profitable(0,0));
    uint32_t first=0;
    assert(indirect_mesh_range(206,2,100,9,6,first) && first==103);
    assert(indirect_mesh_range(412,4,100,9,6,first) && first==103);
    assert(!indirect_mesh_range(207,2,100,9,6,first));
    assert(!indirect_mesh_range(198,2,100,9,3,first));
    assert(!indirect_mesh_range(208,2,100,9,6,first));
    assert(!indirect_mesh_range(200,3,100,9,3,first));
    assert(!indirect_mesh_range(200,2,100,9,0,first));
    assert(hiz_level_count(1920,1080)==11);
    assert(hiz_level_count(5,3)==3);
    assert(hiz_level_count(1,1)==1);
    assert(hiz_level_count(0,8)==0);
    assert(hiz_next_size(5)==2 && hiz_next_size(1)==1);
    assert((hiz_footprint(0,5,2)==std::array<int,2>{0,3}));
    assert((hiz_footprint(1,5,2)==std::array<int,2>{2,5}));
    assert((hiz_footprint(0,3,1)==std::array<int,2>{0,3}));
    for(int source=1;source<=257;++source) {
        int const dest=hiz_next_size(source);
        int end=0;
        for(int i=0;i<dest;++i) {
            auto const bounds=hiz_footprint(i,source,dest);
            assert(bounds[0]<=end && bounds[0]>=0 && bounds[1]<=source);
            assert(bounds[1]>bounds[0] && bounds[1]-bounds[0]<=3);
            end=bounds[1];
        }
        assert(end==source);
    }
    {
        gpu_group_job j{};
        j.input={0U,3U,0U,0U};j.output={12U,2U,6U,9U};j.merge[2]=3U;
        assert(gpu_group_command_valid(j,6U,2U,9U,0,3U));
        assert(gpu_group_command_valid(j,6U,5U,9U,0,3U));
        assert(!gpu_group_command_valid(j,6U,1U,9U,0,3U));
        assert(!gpu_group_command_valid(j,6U,6U,9U,0,3U));
        assert(!gpu_group_command_valid(j,9U,5U,9U,0,3U));
        assert(!gpu_group_command_valid(j,6U,5U,10U,0,3U));
        assert(!gpu_group_command_valid(j,6U,5U,9U,1,3U));
        assert(!gpu_group_command_valid(j,6U,5U,9U,0,4U));
        std::vector<float> ids(20U,0.0f);
        ids[12]=1.0f;ids[13]=2.0f;
        assert(gpu_group_membership_valid(j,5U,ids.data(),ids.size(),3U));
        ids[14]=3.0f;
        assert(!gpu_group_membership_valid(j,5U,ids.data(),ids.size(),3U));
        ids[14]=0.5f;
        assert(!gpu_group_membership_valid(j,5U,ids.data(),ids.size(),3U));
        ids[14]=std::numeric_limits<float>::quiet_NaN();
        assert(!gpu_group_membership_valid(j,5U,ids.data(),ids.size(),3U));
        assert(!gpu_group_membership_valid(j,5U,ids.data(),16U,3U));
        assert(gpu_group_membership_valid(j,2U,ids.data(),ids.size(),3U));
    }
    assert(valid_dispatch({2,1,1},{2,1,1}));
    assert(!valid_dispatch({0,1,1},{2,1,1}));
    assert(!valid_dispatch({2,3,1},{2,2,1}));
    assert(!valid_dispatch({1,1,2},{2,2,1}));
    assert(!valid_dispatch({1,1,1},{0,0,0}));
    {
        // Three instances, six texels each; two separate job lists.
        std::vector<gpu_group_candidate> candidates(3);
        for(uint32_t i=0;i<3;++i)candidates[i].meta[0]=i;
        std::vector<std::array<float,4>> texels(18);
        std::vector<gpu_group_texel_span> spans{{0,0,18}};
        gpu_group_job j{};
        j.input={0,3,0,2};j.output={72,0,6,0};j.merge[2]=18;
        std::vector<gpu_group_job> jobs{j};
        assert(gpu_reflection_group_layout(jobs,6U,true,false));
        assert(!gpu_reflection_group_layout(jobs,3U,true,false));
        assert(!gpu_reflection_group_layout(jobs,6U,false,false));
        assert(!gpu_reflection_group_layout(jobs,6U,true,true));
        jobs[0].output[1]=1U;
        assert(!gpu_reflection_group_layout(jobs,6U,true,false));
        jobs[0]=j;jobs[0].merge[1]=1U;
        assert(!gpu_reflection_group_layout(jobs,6U,true,false));
        jobs[0]=j;jobs[0].merge[0]=1U;
        assert(!gpu_reflection_group_layout(jobs,6U,true,false));
        jobs[0]=j;jobs[0].merge[3]=1U;
        assert(!gpu_reflection_group_layout(jobs,6U,true,false));
        jobs[0]=j;
        uint64_t work=0;
        auto check=[&] {return validate_gpu_group_dispatch(candidates,2,
            jobs,texels,20,3,6,true,&spans,work);};
        assert(check()==gpu_group_check::ok && work==6);
        jobs[0].merge[0]=3U; // third plane record stores group bounds
        assert(!gpu_reflection_group_layout(jobs,6U,true,false,3U,false));
        assert(!gpu_reflection_group_layout(jobs,6U,true,false,2U,true));
        assert(gpu_reflection_group_layout(jobs,6U,true,false,3U,true));
        assert(validate_gpu_group_dispatch(candidates,3,jobs,texels,
            20,3,6,true,&spans,work,true)==gpu_group_check::ok && work==24);
        jobs[0].merge[3]=1U;
        assert(!gpu_reflection_group_layout(jobs,6U,true,false,3U,true));
        assert(gpu_reflection_group_layout(jobs,6U,true,false,3U,true,true));
        assert(validate_gpu_group_dispatch(candidates,3,jobs,texels,
            20,3,6,true,&spans,work,true)==gpu_group_check::ok && work==33);
        jobs[0].merge[3]=3U;
        assert(gpu_reflection_group_layout(jobs,6U,true,false,3U,true,true));
        assert(validate_gpu_group_dispatch(candidates,3,jobs,texels,
            20,3,6,true,&spans,work,true)==gpu_group_check::ok && work==15);
        jobs[0].merge[3]=2U;
        assert(!gpu_reflection_group_layout(jobs,6U,true,false,3U,true,true));
        jobs[0].merge[3]=3U;jobs[0].merge[0]=0U;
        assert(!gpu_reflection_group_layout(jobs,6U,true,false,3U,true,true));
        jobs[0]=j;
        jobs[0].input[1]=4;assert(check()==gpu_group_check::layout);
        jobs[0]=j;jobs[0].input[3]=3;assert(check()==gpu_group_check::layout);
        jobs[0]=j;jobs[0].output[0]=68;assert(check()==gpu_group_check::layout);
        jobs[0]=j;jobs[0].merge[2]=19;assert(check()==gpu_group_check::layout);
        jobs[0]=j;candidates[0].meta[0]=3;assert(check()==gpu_group_check::layout);
        candidates[0].meta[0]=0;
        jobs.push_back(j);assert(check()==gpu_group_check::layout);
        jobs.back().output[0]=76;jobs.back().merge[2]=19;
        assert(check()==gpu_group_check::ok);
        jobs.resize(1);
        // CPU seed prefix may occupy part of the first membership texel.
        texels.push_back({{1,0,0,0}});spans[0].count=19;
        jobs[0].output[1]=1;
        assert(check()==gpu_group_check::ok);
        texels.back()[0]=3;assert(check()==gpu_group_check::layout);
        texels.back()[0]=1;
        // A coalesced CPU span may extend past the job when its GPU IDs
        // fit in seed-texel padding, but never into an unstaged job tail.
        texels.push_back({{0,0,0,0}});spans[0].count=20;
        assert(check()==gpu_group_check::ok);
        jobs[0].output[1]=2;assert(check()==gpu_group_check::layout);
        jobs[0].output[1]=1;
        texels.pop_back();spans[0].count=19;
        // Interleaved seed ranks must be strictly increasing and in range.
        texels.pop_back();spans[0].count=18;
        jobs[0]=j;jobs[0].input[1]=2;jobs[0].output[1]=1;
        jobs[0].merge={2,1,18,0};candidates[2].meta[2]=1;
        assert(check()==gpu_group_check::ok);
        candidates[2].meta[2]=3;assert(check()==gpu_group_check::layout);
        jobs[0]=j; jobs[0].input[3]=4097;
        assert(validate_gpu_group_dispatch(candidates,4097,jobs,texels,
            20,3,6,true,&spans,work)==gpu_group_check::workload);
        // Non-MDI main camera keeps baseInstance zero.
        jobs[0]=j;jobs[0].merge[2]=0;jobs[0].output[0]=36;
        texels.resize(10);spans[0].count=9;
        texels.resize(9);
        assert(validate_gpu_group_dispatch(candidates,2,jobs,texels,
            10,3,3,false,&spans,work)==gpu_group_check::ok);
    }
    functions f;
    // Fake loader: no actual GL calls; check core version + pointer gating.
    auto all=[](char const*){return reinterpret_cast<void*>(uintptr_t(0x10000));};
    f.load(46,33,all);
    assert(f.caps.version==33 && !f.caps.compute && !f.caps.indirect);
    f.load(43,43,all);
    assert(f.caps.compute && f.caps.ssbo && f.caps.multi_draw_indirect);
    assert(!f.caps.buffer_storage && !f.caps.direct_state_access && !f.caps.draw_parameters);
    f.load(46,46,all);
    assert(f.caps.compute && f.caps.buffer_storage && f.caps.direct_state_access &&
        f.caps.draw_parameters && f.caps.indirect_count);
    f.load(46,46,[](char const* n) {
        return reinterpret_cast<void*>(uintptr_t(std::strcmp(n,"glMemoryBarrier")==0?1:0x10000));
    });
    assert(!f.caps.compute && !f.caps.ssbo && !f.caps.image_load_store);
    f.load(33,33,all);
    assert(!f.caps.buffer_storage && !f.dispatch_compute && !f.multi_draw_elements_indirect_count);
}
