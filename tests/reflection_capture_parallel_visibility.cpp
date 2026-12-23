#include "renderer/reflection_capture_world_buckets.hpp"
#include "renderer/reflection_capture_parallel_visibility.hpp"
#include "renderer/cpu_render_workers.hpp"
#include <cassert>
#include <atomic>
#include <limits>
#include <memory>
#include <vector>

using namespace jkgm;
static gpu_3do_matrix34 identity() {
    gpu_3do_matrix34 m{};
    m[0]=m[4]=m[8]=1.0f;
    return m;
}
static reflection_capture_cull expected(
    gpu_3do_matrix34 const &modelview,
    gpu_3do_native_frustum const &f,
    float radius,gpu_3do_group const &g)
{
    if(radius>0.0f &&
       reflection_probe_bounds_outside_range(
           modelview,g.bounds_min,g.bounds_max,radius))
        return reflection_capture_cull::range;
    if(gpu_3do_batch_outside_frustum(
        f,modelview,g.bounds_min,g.bounds_max))
        return reflection_capture_cull::frustum;
    return reflection_capture_cull::visible;
}
// Verify the exact ordered visible subsequence and diagnostic counts.
static void check_compact(reflection_capture_parallel_visibility const &baseline,
                          reflection_capture_parallel_visibility const &compact) {
    assert(compact.ready==baseline.ready);
    assert(compact.mesh==baseline.mesh);
    assert(compact.modelview==baseline.modelview);
    assert(compact.groups.empty());
    if(!compact.ready || compact.mesh!=reflection_capture_cull::visible) {
        assert(!compact.compact_ready && compact.visible_groups.empty());
        return;
    }
    assert(compact.compact_ready);
    std::vector<uint32_t> expected_indices;
    size_t range=0,backface=0;
    for(size_t i=0;i<baseline.groups.size();++i) {
        auto const reason=baseline.groups[i];
        if(reason==reflection_capture_cull::visible)expected_indices.push_back(uint32_t(i));
        else if(reason==reflection_capture_cull::range)++range;
        else if(reason==reflection_capture_cull::backface)++backface;
    }
    assert(compact.visible_groups==expected_indices);
    assert(compact.range_rejected==range && compact.backface_rejected==backface);
    assert(compact.group_frustum_tests_avoided==baseline.group_frustum_tests_avoided);
    assert(compact.group_range_tests_avoided==baseline.group_range_tests_avoided);
}
// Surface IDs are deliberately different from immutable mesh indices.
static void check_live_capture_world() {
    world_cache_mesh mesh;
    for(uint32_t id:{12U,2U,9U,7U,5U,4U}) {
        world_cache_surface_range s{};
        s.surface_index=id;
        s.count=6;
        mesh.surfaces.push_back(s);
    }
    reflection_capture_world_buckets groups;
    world_cache_draw_candidate main{};
    main.surface_index=9;
    main.material=0x30000;
    main.cel=1;
    auto portal=[](auto const &s) { return s.surface_index!=2; };
    auto all=[](auto const &) { return true; };
    size_t stages=0;
    auto stage=[&](auto const &s) {
        ++stages;
        if(s.surface_index==4)return; // failed native read must not publish
        auto face=main;
        face.surface_index=s.surface_index;
        face.passable_adjoin=s.surface_index==5;
        if(s.surface_index==7)face.material=0x20000;
        groups.remember(face);
    };
    groups.begin_frame();
    groups.seed(13,{main});
    groups.collect(mesh,portal,stage);
    assert(stages==4 && groups.size()==3 && groups.buckets().size()==2);
    assert(!groups.contains(2) && !groups.contains(4));
    std::vector<size_t> indices;
    groups.flatten(indices);
    assert((indices==std::vector<size_t>{3,0,2}));
    // A second independent view sees one more face and retries the failure.
    groups.collect(mesh,all,stage);
    groups.flatten(indices);
    assert(stages==6 && (indices==std::vector<size_t>{3,0,1,2}));
    // Same world and immutable geometry, new cel, material and solid mode.
    groups.begin_frame();
    assert(!groups.contains(9));
    main.cel=5;
    main.material=0x10000;
    main.geometry_mode=3;
    groups.seed(13,{main});
    groups.collect(mesh,[](auto const &s){return s.surface_index==9;},stage);
    assert(stages==6 && groups.size()==1 && groups.buckets().size()==1);
    assert(groups.buckets()[0].key==std::make_tuple(uintptr_t(0x10000),5,true));
    groups.collect(mesh,[](auto const &){return false;},stage);
    groups.flatten(indices);
    assert(indices.empty() && groups.buckets().empty() && groups.size()==0);
}

int main() {
    for(int threads=0;threads<=2;++threads)for(int mode=-1;mode<=2;++mode) {
        auto const policy=reflection_capture_policy(threads,mode);
        bool const workers=threads!=0;
        bool const batches=mode<0?workers:mode>=1;
        assert(policy.workers==workers);
        assert(policy.precompute==(workers||batches));
        assert(policy.prepare_batches==batches);
        assert(policy.allow_instancing==(batches && (mode<0||mode==2)));
    }
    // Eligibility is identical before worker dispatch and at draw admission;
    // planar captures alone retain partially faded opaque Things.
    {
        gpu_3do_instance item{};
        item.transform=identity();
        auto mesh=std::make_shared<gpu_3do_geometry>();
        mesh->groups.emplace_back();
        item.geometry=mesh;
        assert(reflection_capture_model_preeligible(item,false));
        assert(reflection_capture_model_preeligible(item,true));
        item.is_sprite_quad=true;
        assert(!reflection_capture_model_preeligible(item,false));
        assert(!reflection_capture_model_preeligible(item,true));
        item.is_sprite_quad=false;item.camera_hud=true;
        assert(!reflection_capture_model_preeligible(item,false));
        assert(!reflection_capture_model_preeligible(item,true));
        item.camera_hud=false;item.thing_opacity=.5f;
        assert(!reflection_capture_model_preeligible(item,false));
        assert(reflection_capture_model_preeligible(item,true));
        item.thing_opacity=0.f;
        assert(!reflection_capture_model_preeligible(item,true));
    }
    check_live_capture_world();
    gpu_3do_native_frustum f{};
    f.near_plane=0.1f;
    f.far_plane=100.0f;
    f.clip_far=1;
    f.far_left=-1.0f;
    f.right=1.0f;
    f.far_top=1.0f;
    f.bottom=-1.0f;
    auto geo=std::make_shared<gpu_3do_geometry>();
    geo->groups.resize(6);
    for(size_t i=0;i<geo->groups.size();++i) {
        auto &g=geo->groups[i];
        g.count=3U;
        float const x=float(i)*5.0f-10.0f;
        g.bounds_min={{x,-1.0f,-1.0f}};
        g.bounds_max={{x+1.0f,1.0f,1.0f}};
    }
    gpu_3do_instance inst{};
    inst.geometry=geo;
    inst.transform=identity();
    inst.transform[10]=10.0f;
    auto const view=identity();
    auto const modelview=gpu_3do_native_modelview(view,inst.transform);
    auto check=[&](float radius,
                   reflection_capture_parallel_visibility const &r) {
        assert(r.ready && r.modelview==modelview);
        std::array<float,3> lo{},hi{};
        assert(geo->cached_group_bounds(lo,hi));
        auto const whole=reflection_capture_bounds_reason(
            modelview,f,radius,lo,hi);
        assert(r.mesh==whole);
        if(whole!=reflection_capture_cull::visible) {
            assert(r.groups.empty());
        } else {
            assert(r.groups.size()==geo->groups.size());
            for(size_t i=0;i<geo->groups.size();++i)
                assert(r.groups[i]==expected(
                    modelview,f,radius,geo->groups[i]));
        }
    };
    // Identical depth-first classification in worker/serial collectors.
    // A shallow box can extend outside the sphere offscreen, yet all
    // visible fragments are inside; a deep box is rejected immediately.
    {
        auto const d=make_radial_depth_limits(10,1,1);
        bool accepted=false,decided=false;
        assert(!reflection_probe_bounds_outside_range(view,{{-20,2,-20}},
            {{20,4,20}},10,&accepted,&d,&decided) && accepted && decided);
        assert(!reflection_probe_bounds_outside_range(view,{{-20,2,-20}},
            {{20,4,20}},10,nullptr,&d,&decided) && decided);
        assert(reflection_capture_bounds_reason(view,f,10,{{-1,11,-1}},
            {{1,12,1}},nullptr,nullptr,false,false,&d)==reflection_capture_cull::range);
        auto sample=inst;
        auto mesh=std::make_shared<gpu_3do_geometry>();
        mesh->groups.resize(3);
        mesh->groups[0].bounds_min={{-6,2,-2}};
        mesh->groups[0].bounds_max={{6,4,2}};
        mesh->groups[1].bounds_min={{-1,9,-1}};
        mesh->groups[1].bounds_max={{1,11,1}};
        mesh->groups[2].bounds_min={{-1,12,-1}};
        mesh->groups[2].bounds_max={{1,13,1}};
        for(auto &g:mesh->groups)g.count=3;
        sample.geometry=mesh;
        sample.transform=identity();
        reflection_capture_parallel_visibility serial{},compact{};
        prepare_reflection_capture_parallel_visibility(sample,view,f,10,serial,
            true,false,false,false,false,false,false,&d);
        prepare_reflection_capture_parallel_visibility(sample,view,f,10,compact,
            true,false,true,true,false,false,false,&d);
        check_compact(serial,compact);
        assert(serial.groups[0]==reflection_capture_cull::visible);
        assert(serial.groups[1]==reflection_capture_cull::visible);
        assert(serial.groups[2]==reflection_capture_cull::range);
    }
    // Check boundary/intersection cases with whole acceptance enabled and
    // reuse the output across capture modes (no stale acceptance/flags).
    {
        reflection_capture_parallel_visibility reused{};
        for(float radius:{0.0f,3.0f,100.0f}) {
            prepare_reflection_capture_parallel_visibility(
                inst,view,f,radius,reused,true);
            check(radius,reused);
        }
    }
    // Reuse the same output across all capture modes, both representations,
    // whole acceptance settings, and fully rejected meshes.
    {
        reflection_capture_parallel_visibility reused{};
        for(float radius:{0.0f,3.0f,12.0f,100.0f})
        for(bool accept:{false,true})for(bool backfaces:{false,true}) {
            reflection_capture_parallel_visibility baseline{};
            prepare_reflection_capture_parallel_visibility(
                inst,view,f,radius,baseline,accept,backfaces);
            prepare_reflection_capture_parallel_visibility(
                inst,view,f,radius,reused,accept,backfaces,true);
            check_compact(baseline,reused);
            prepare_reflection_capture_parallel_visibility(
                inst,view,f,radius,reused,accept,backfaces,false);
            assert(!reused.compact_ready && reused.visible_groups.empty());
            assert(reused.groups==baseline.groups);
        }
        auto missing=inst;
        missing.geometry.reset();
        prepare_reflection_capture_parallel_visibility(
            inst,view,f,0.0f,reused,true,true,true);
        prepare_reflection_capture_parallel_visibility(
            missing,view,f,0.0f,reused,true,true,true);
        assert(!reused.ready && !reused.compact_ready && reused.visible_groups.empty());
    }
    // Immutable templates preserve authored material runs, including
    // invalid ranges (only an eligible invalid range rejects a class).
    {
        reflection_gpu_template_cache cache;
        auto g=std::make_shared<gpu_3do_geometry>();
        g->groups.resize(4);
        g->face_planes.resize(2);
        for(uint32_t i=0;i<4U;++i) {
            auto& group=g->groups[i];
            group.offset=i*3U;group.count=3U;
            group.material=i==2U?2U:1U;
            group.plane_start=0U;group.plane_count=2U;
        }
        g->groups[1].face_type=1U;
        g->groups[3].plane_count=3U;
        unsigned validations=0;
        auto validate=[&](gpu_3do_group const& group,uint32_t& first) {
            ++validations;first=100U+group.offset;return group.offset!=6U;
        };
        auto const* a=cache.get(g,false,2U,100U,12U,validate);
        assert(a && a->ranges.size()==4U && a->runs.size()==4U);
        assert(a->ranges[0].plane_count==2U && a->ranges[1].plane_count==0U);
        assert(!a->ranges[2].valid && a->ranges[3].plane_count==0U);
        assert(a->ranges[3].first_index==109U);
        assert(cache.get(g,false,2U,100U,12U,validate)==a);
        assert(validations==4U && cache.hits==1U && cache.misses==1U);
        assert(cache.get(g,true,2U,100U,12U,validate)!=a);
        assert(cache.get(g,false,4U,100U,12U,validate)!=a);
        assert(cache.get(g,false,2U,101U,12U,validate)!=a);
        assert(validations==16U && cache.entries()==4U && cache.retained_ranges()==16U);
        auto copied=std::make_shared<gpu_3do_geometry>(*g);
        copied->groups[0].material=7U;
        auto const* b=cache.get(copied,false,2U,100U,12U,validate);
        assert(b && std::get<0>(b->runs[0].key)==7U);
        cache.clear();
        assert(cache.entries()==0U && cache.retained_ranges()==0U);
        // Budget reset cannot keep the old template alive or its owner.
        auto large=std::make_shared<gpu_3do_geometry>();
        large->groups.resize(reflection_gpu_template_cache::max_ranges);
        assert(cache.get(large,false,2U,0U,0U,validate));
        assert(cache.get(g,false,2U,100U,12U,validate));
        assert(cache.resets==1U && cache.entries()==1U && cache.retained_ranges()==4U);
    }
    // Compact replay preserves order and failed-dispatch fallback.
    {
        using route=reflection_capture_cpu_route;
        std::vector<reflection_capture_parallel_visibility> vis(7);
        vis[0].ready=true;vis[0].mesh=reflection_capture_cull::frustum;
        vis[1].ready=true;vis[1].gpu_deferred=true;
        vis[2].ready=true;vis[2].mesh=reflection_capture_cull::range;
        vis[3].ready=false;vis[3].mesh=reflection_capture_cull::range;
        vis[4].ready=true;
        vis[5].ready=true;vis[5].gpu_deferred=true;
        vis[6].ready=true;vis[6].gpu_deferred=true;
        std::vector<size_t> remaining;
        size_t rejected=0,ineligible=0;
        for(size_t i=0;i<vis.size();++i) {
            auto const result=reflection_capture_classify_cpu_route(i!=5U,vis[i]);
            if(result==route::remaining)remaining.push_back(i);
            else if(result==route::whole_mesh_rejected)++rejected;
            else ++ineligible;
        }
        assert(rejected==2U && ineligible==1U);
        assert((remaining==std::vector<size_t>{1U,3U,4U,6U}));
        std::vector<int> membership{-1,0,-1,-1,-1,-1,-1};
        std::vector<size_t> replay;
        for(auto i:remaining)if(reflection_capture_needs_cpu(i,true,membership))
            replay.push_back(i);
        assert((replay==std::vector<size_t>{3U,4U,6U}));
        for(auto i:remaining)assert(reflection_capture_needs_cpu(i,false,membership));
        assert(reflection_capture_needs_cpu(6U,true,{}));
    }
    // Partial-frustum deferral must never relax radial containment.
    {
        reflection_capture_parallel_visibility p{};
        prepare_reflection_capture_parallel_visibility(inst,view,f,100.0f,p,
            true,true,true,true,true,false);
        assert(p.ready && !p.mesh_inside && p.mesh_range_inside && !p.gpu_deferred);
        prepare_reflection_capture_parallel_visibility(inst,view,f,100.0f,p,
            true,true,true,true,true,true);
        assert(p.ready && p.gpu_deferred && !p.mesh_inside && p.mesh_range_inside);
        prepare_reflection_capture_parallel_visibility(inst,view,f,10.0f,p,
            true,true,true,true,true,true);
        assert(p.ready && !p.mesh_range_inside && !p.gpu_deferred);
        prepare_reflection_capture_parallel_visibility(inst,view,f,10.0f,p,
            true,true,true,true,true,true,true);
        assert(p.ready && p.gpu_deferred && !p.mesh_inside && !p.mesh_range_inside);
        prepare_reflection_capture_parallel_visibility(inst,view,f,10.0f,p,
            true,true,true,true,true,false,true);
        assert(p.ready && !p.gpu_deferred);
        prepare_reflection_capture_parallel_visibility(inst,view,f,3.0f,p,
            true,true,true,true,true,true,true);
        assert(p.ready && p.mesh==reflection_capture_cull::range && !p.gpu_deferred);
        prepare_reflection_capture_parallel_visibility(inst,view,f,0.0f,p,
            true,true,true,true,true,true);
        assert(p.ready && p.gpu_deferred && !p.mesh_inside);
    }
    // Deferred meshes can replay the ordinary preparation without stale state.
    {
        auto g=std::make_shared<gpu_3do_geometry>();
        g->groups.resize(2);
        for(auto &group:g->groups) {
            group.count=3U;group.material=1U;
            group.bounds_min={{-0.2f,-0.2f,-0.2f}};
            group.bounds_max={{0.2f,0.2f,0.2f}};
        }
        assert(reflection_capture_gpu_group_geometry(*g,false));
        auto copy=*g;copy.groups[1].material=2U;
        assert(reflection_capture_gpu_group_geometry(copy,false));
        copy.groups[1].face_type|=0x2U;
        assert(reflection_capture_gpu_group_geometry(copy,false));
        copy=*g;copy.groups[1].nonplanar=true;
        assert(!reflection_capture_gpu_group_geometry(copy,false));
        gpu_3do_geometry normalized{};
        normalized.groups=g->groups;
        normalized.groups[1].plane_count=0U;
        assert(!std::get<3>(normalized.cached_group_submissions()[1].capture_keys[0]));
        assert(reflection_capture_gpu_group_geometry(normalized,false));
        assert(gpu_3do_append_face_plane_count(1U,1U)==2U);
        assert(gpu_3do_append_face_plane_count(2U,2U)==4U);
        assert(gpu_3do_append_face_plane_count(2U,0U)==0U);
        assert(gpu_3do_append_face_plane_count(0U,1U)==0U);
        assert(gpu_3do_append_face_plane_count(0U,2U)==0U);
        assert(gpu_3do_append_face_plane_count(
            std::numeric_limits<uint32_t>::max(),1U)==0U);
        // A warped quad's authored +Z plane faces away from this eye,
        // but its first emitted triangle faces toward it. Reject only
        // if all actual triangle planes face away.
        std::array<float,3> const a{{0,0,0}},b{{2,0,0}},
            c{{2,2,0.25f}},d{{0,2,0}},eye{{1,-1,-0.05f}};
        gpu_3do_face_plane first{},second{},invalid{};
        assert(gpu_3do_make_triangle_plane(a,b,c,first));
        assert(gpu_3do_make_triangle_plane(a,c,d,second));
        assert(!gpu_3do_make_triangle_plane(a,a,c,invalid));
        assert(!gpu_3do_make_triangle_plane(a,b,
            {{0,0,std::numeric_limits<float>::infinity()}},invalid));
        assert(!gpu_3do_face_facing_camera(eye,a,{{0,0,1}}));
        assert(gpu_3do_face_facing_camera(eye,first.anchor,first.normal));
        assert(!gpu_3do_face_facing_camera(eye,second.anchor,second.normal));
        gpu_3do_geometry warped{};
        warped.face_planes={first,second};
        gpu_3do_group group{};
        group.count=6U;group.plane_count=2U;
        warped.groups.push_back(group);
        assert(gpu_3do_group_has_facing_plane(warped,group,eye,{}));
        assert(!gpu_3do_group_has_facing_plane(warped,group,{{1,1,-1}},{}));
        assert(reflection_capture_gpu_group_geometry(warped,false));
        assert(!std::get<3>(warped.cached_group_submissions()[0].capture_keys[0]));
        auto sample=inst;sample.geometry=g;
        reflection_capture_parallel_visibility deferred{};
        prepare_reflection_capture_parallel_visibility(sample,view,f,0.0f,deferred,true,true,true,true,true);
        assert(deferred.ready && deferred.gpu_deferred && deferred.visible_groups.empty() && !deferred.batches.ready);
        prepare_reflection_capture_parallel_visibility(sample,view,f,0.0f,deferred,true,true,true,true,false);
        assert(deferred.ready && !deferred.gpu_deferred && deferred.batches.ready && deferred.visible_groups.size()==2U);
    }
    // Prepared runs must retain exactly the same ranges, index strides,
    // material/cel/solid keys and native-translucency barriers.
    {
        auto batch_geo=std::make_shared<gpu_3do_geometry>();
        batch_geo->groups.resize(7);
        int const materials[]={2,1,1,3,2,1,1};
        for(size_t i=0;i<batch_geo->groups.size();++i) {
            auto &g=batch_geo->groups[i];
            g.material=materials[i];g.count=uint32_t(3U+i*3U);
            g.offset=uint32_t(i*21U);
            g.bounds_min={{-0.2f,-0.2f,-0.2f}};
            g.bounds_max={{0.2f,0.2f,0.2f}};
        }
        batch_geo->groups[3].face_type=2U;
        auto sample=inst;sample.geometry=batch_geo;
        reflection_capture_parallel_visibility output{};
        for(bool force_solid:{false,true}) {
            sample.effective_geometry_mode=force_solid?3U:4U;
            prepare_reflection_capture_parallel_visibility(
                sample,view,f,0.0f,output,true,true,true,true);
            auto const &b=output.batches;
            assert(b.ready && b.counts.size()==7U && b.runs.size()==5U);
            auto const &meta=batch_geo->cached_group_submissions();
            size_t n=0U;
            for(auto const &run:b.runs) {
                assert(run.first==n);
                for(size_t i=0;i<run.count;++i,++n) {
                    assert(run.key==meta[n].capture_keys[force_solid?1U:0U]);
                    assert(run.native_translucent==meta[n].native_translucent);
                    assert(b.counts[n]==int(meta[n].index_count));
                    assert(reinterpret_cast<uintptr_t>(b.offsets16[n])==
                        uintptr_t(batch_geo->groups[n].offset)*2U);
                    assert(reinterpret_cast<uintptr_t>(b.offsets32[n])==
                        uintptr_t(batch_geo->groups[n].offset)*4U);
                }
            }
            assert(n==7U);
            reflection_capture_batch_order_stats stats{};
            assert(!b.source_order_valid([](auto const &) {return true;},stats));
            assert(stats.opaque_ranges==6U && stats.source_order_ranges==1U &&
                stats.sorted_spans==2U);
            assert(b.source_order_valid([](auto const &) {return false;},stats));
            assert(stats.source_order_ranges==7U && stats.sorted_spans==0U);
            assert(b.source_order_valid([](auto const &key) {
                return std::get<0>(key)==1U;
            },stats));
            prepare_reflection_capture_parallel_visibility(
                sample,view,f,0.0f,output,true,true,true,false);
            assert(!output.batches.ready && output.batches.runs.empty());
        }
    }
    // Exact matching and profitability of capture instancing.
    {
        auto a=inst,b=inst;
        std::vector<uint32_t> const visible{0U,2U,4U};
        assert(reflection_capture_instance_compatible(a,visible,false,b,visible,false));
        assert(reflection_capture_instance_hash(a,visible,false)==
            reflection_capture_instance_hash(b,visible,false));
        assert(!reflection_capture_instance_compatible(a,visible,false,b,visible,true));
        assert(!reflection_capture_instance_compatible(a,visible,false,b,{0U,4U},false));
        b.effective_geometry_mode=3U;a.effective_geometry_mode=4U;
        assert(!reflection_capture_instance_compatible(a,visible,false,b,visible,false));
        b=a;b.geometry=std::make_shared<gpu_3do_geometry>();
        assert(!reflection_capture_instance_compatible(a,visible,false,b,visible,false));
        assert(!reflection_capture_instancing_worthwhile(1U,3U,1U,24U));
        assert(!reflection_capture_instancing_worthwhile(2U,6U,1U,24U));
        assert(reflection_capture_instancing_worthwhile(24U,6U,1U,24U));
        assert(reflection_capture_instancing_worthwhile(25U,6U,1U,24U));
        assert(reflection_capture_instance_chunk_limit(24U,false,true)==24U);
        assert(reflection_capture_instance_chunk_limit(24U,true,false)==24U);
        assert(reflection_capture_instance_chunk_limit(24U,true,true)==1024U);
        for(size_t members=1;members<4097U;++members) {
            auto const limit=reflection_capture_instance_chunk_limit(24U,true,true);
            size_t consumed=0,chunks=0;
            while(consumed<members) {
                size_t n=(std::min)(limit,members-consumed);
                assert(n>0 && n<=limit);
                consumed+=n;++chunks;
            }
            assert(consumed==members && chunks==(members+limit-1U)/limit);
            assert(chunks<=(members+23U)/24U);
        }
    }
    // Exercise all four containment combinations and retained group
    // rejections, reusing the same output across different radii.
    {
        reflection_capture_parallel_visibility reused{};
        for(bool wide:{false,true}) {
            auto shape=std::make_shared<gpu_3do_geometry>();
            shape->groups.resize(2);
            auto &near_group=shape->groups[0];
            auto &far_group=shape->groups[1];
            near_group.count=far_group.count=3U;
            near_group.bounds_min={{-0.2f,-3.0f,-0.2f}};
            near_group.bounds_max={{0.2f,-2.0f,0.2f}};
            far_group.bounds_min={{wide?15.0f:-0.2f,2.0f,-0.2f}};
            far_group.bounds_max={{wide?16.0f:0.2f,3.0f,0.2f}};
            auto sample=inst;
            sample.geometry=shape;
            for(float radius:{10.0f,100.0f}) {
                reflection_capture_parallel_visibility baseline{};
                prepare_reflection_capture_parallel_visibility(
                    sample,view,f,radius,baseline);
                prepare_reflection_capture_parallel_visibility(
                    sample,view,f,radius,reused,true);
                assert(reused.ready && reused.mesh==baseline.mesh);
                assert(reused.groups==baseline.groups);
                assert(reused.mesh_inside==!wide);
                assert(reused.mesh_range_inside==(radius==100.0f));
                assert(reused.group_range_tests_avoided==
                    (radius==100.0f?2U:0U));
                assert(reused.group_frustum_tests_avoided==
                    (wide?0U:(radius==100.0f?2U:1U)));
                assert(reused.groups[0]==reflection_capture_cull::visible);
                assert(reused.groups[1]==(radius==10.0f
                    ?reflection_capture_cull::range
                    :wide?reflection_capture_cull::frustum
                         :reflection_capture_cull::visible));
            }
        }
        bool inside=true;
        std::array<float,3> lo{{0.0f,0.0f,0.0f}},hi=lo;
        assert(!reflection_probe_bounds_outside_range(modelview,lo,hi,10.0f,&inside));
        assert(!inside);
        assert(!reflection_probe_bounds_outside_range(modelview,lo,hi,0.0f,&inside));
        assert(!inside);
        hi[0]=std::numeric_limits<float>::quiet_NaN();
        assert(!reflection_probe_bounds_outside_range(modelview,lo,hi,100.0f,&inside));
        assert(!inside);
    }
    // Round-robin mesh/face jobs must be assigned exactly once, including
    // across six faces and non-default worker counts, with identical output.
    {
        auto small_geo=std::make_shared<gpu_3do_geometry>();
        small_geo->groups.push_back(geo->groups[0]);
        auto small_instance=inst;
        small_instance.geometry=small_geo;
        std::vector<gpu_3do_instance const *> models{&inst,&small_instance,&inst,&small_instance,&inst};
        for(unsigned count=1U;count<=cpu_render_workers::max_background_workers;++count) {
            cpu_render_workers pool(count);
            assert(pool.available());
            for(size_t faces:{1U,2U,6U}) {
                size_t const jobs=faces*models.size();
                std::vector<reflection_capture_parallel_visibility> baseline(jobs),parallel(jobs);
                std::vector<std::atomic<unsigned>> visits(jobs);
                for(auto &v:visits)v.store(0U);
                for(size_t i=0;i<jobs;++i)
                    prepare_reflection_capture_parallel_visibility(
                        *models[i%models.size()],view,f,12.0f,baseline[i],true);
                assert(pool.execute([&](unsigned lane) {
                    pool.for_each_lane_job(lane,jobs,[&](size_t i) {
                        assert(i<jobs);
                        visits[i].fetch_add(1U,std::memory_order_relaxed);
                        prepare_reflection_capture_parallel_visibility(
                            *models[i%models.size()],view,f,12.0f,parallel[i],true,true,true);
                    });
                }));
                for(size_t i=0;i<jobs;++i) {
                    assert(visits[i].load()==1U);
                    assert(parallel[i].ready==baseline[i].ready);
                    assert(parallel[i].mesh==baseline[i].mesh);
                    check_compact(baseline[i],parallel[i]);
                }
                // Modes 1/2 must produce identical prepared packets whether
                // work is partitioned among lanes or executed serially.
                for(size_t i=0;i<jobs;++i)
                    prepare_reflection_capture_parallel_visibility(
                        *models[i%models.size()],view,f,12.0f,baseline[i],true,true,true,true);
                assert(pool.execute([&](unsigned lane) {
                    pool.for_each_lane_job(lane,jobs,[&](size_t i) {
                        prepare_reflection_capture_parallel_visibility(
                            *models[i%models.size()],view,f,12.0f,parallel[i],true,true,true,true);
                    });
                }));
                for(size_t i=0;i<jobs;++i) {
                    auto const &a=baseline[i],&b=parallel[i];
                    assert(a.ready==b.ready && a.mesh==b.mesh);
                    assert(a.modelview==b.modelview && a.visible_groups==b.visible_groups);
                    assert(a.batches.ready==b.batches.ready);
                    assert(a.batches.counts==b.batches.counts);
                    assert(a.batches.offsets16==b.batches.offsets16 &&
                           a.batches.offsets32==b.batches.offsets32);
                    assert(a.batches.runs.size()==b.batches.runs.size());
                    for(size_t k=0;k<a.batches.runs.size();++k) {
                        auto const &x=a.batches.runs[k],&y=b.batches.runs[k];
                        assert(x.key==y.key && x.first==y.first && x.count==y.count &&
                               x.native_translucent==y.native_translucent);
                    }
                }
            }
        }
    }
    // Test unchanged per-face ordering and range and frustum visibility.
    cpu_render_workers workers;
    assert(workers.available());
    struct job {float radius;};
    std::vector<job> jobs{{0.0f},{3.0f},{100.0f},{12.0f}};
    std::vector<reflection_capture_parallel_visibility> results(jobs.size());
    for(int pass=0;pass<4;++pass) {
        assert(workers.execute([&](unsigned lane) {
            for(size_t i=lane;i<jobs.size();i+=cpu_render_workers::lanes)
                prepare_reflection_capture_parallel_visibility(
                    inst,view,f,jobs[i].radius,results[i]);
        }));
        for(size_t i=0;i<jobs.size();++i)
            check(jobs[i].radius,results[i]);
    }
    // Exercise production indexed dispatch with every configured pool size.
    for(unsigned count=1U;count<=cpu_render_workers::max_background_workers;++count) {
        cpu_render_workers pool(count);
        assert(pool.available() && pool.lane_count()==count+1U);
        std::array<std::atomic<unsigned>,37> visits{};
        for(auto &v:visits)v.store(0U);
        for(unsigned pass=0;pass<4U;++pass) {
            assert(pool.execute([&](unsigned lane) {
                pool.for_each_lane_job(lane,visits.size(),[&](size_t job) {
                    visits[job].fetch_add(1U,std::memory_order_relaxed);
                });
                pool.for_each_lane_job(lane,0U,[](size_t) { assert(false); });
            }));
        }
        for(auto &v:visits)assert(v.load()==4U);
    }
    // The serial route must produce identical results if workers fail.
    for(size_t i=0;i<jobs.size();++i) {
        reflection_capture_parallel_visibility serial{};
        prepare_reflection_capture_parallel_visibility(
            inst,view,f,jobs[i].radius,serial);
        assert(serial.ready==results[i].ready);
        assert(serial.mesh==results[i].mesh);
        assert(serial.modelview==results[i].modelview);
        assert(serial.groups==results[i].groups);
    }
    // The same authored face-plane logic used in the main-camera renderer
    // must hold for both serial and worker reflection visibility.
    {
        auto g=std::make_shared<gpu_3do_geometry>();
        g->groups.resize(3);
        g->face_planes.resize(2);
        for(auto &group:g->groups) {
            group.count=3U;
            group.bounds_min={{-0.25f,-0.25f,-0.25f}};
            group.bounds_max={{0.25f,0.25f,0.25f}};
        }
        g->face_planes[0].normal={{0.0f,-1.0f,0.0f}};
        g->face_planes[1].normal={{0.0f,1.0f,0.0f}};
        g->groups[0].plane_start=0U;g->groups[0].plane_count=1U;
        g->groups[1].plane_start=1U;g->groups[1].plane_count=1U;
        g->groups[2].plane_start=1U;g->groups[2].plane_count=1U;
        g->groups[2].face_type=1U; // double sided
        auto test_instance=inst;
        test_instance.geometry=g;
        reflection_capture_parallel_visibility serial{},parallel{};
        prepare_reflection_capture_parallel_visibility(
            test_instance,view,f,0.0f,serial);
        assert(serial.ready && serial.groups.size()==3U);
        assert(serial.groups[0]==reflection_capture_cull::visible);
        assert(serial.groups[1]==reflection_capture_cull::backface);
        assert(serial.groups[2]==reflection_capture_cull::visible);
        reflection_capture_parallel_visibility compact{};
        prepare_reflection_capture_parallel_visibility(
            test_instance,view,f,0.0f,compact,false,true,true);
        check_compact(serial,compact);
        assert((compact.visible_groups==std::vector<uint32_t>{0U,2U}));
        prepare_reflection_capture_parallel_visibility(
            test_instance,view,f,0.0f,compact,false,false,true);
        assert((compact.visible_groups==std::vector<uint32_t>{0U,1U,2U}));
        reflection_capture_parallel_visibility accepted{};
        prepare_reflection_capture_parallel_visibility(
            test_instance,view,f,0.0f,accepted,true);
        assert(accepted.ready && accepted.mesh_inside);
        assert(accepted.group_frustum_tests_avoided==3U);
        assert(accepted.groups==serial.groups);
        prepare_reflection_capture_parallel_visibility(
            test_instance,view,f,100.0f,accepted,true);
        assert(accepted.mesh_inside && accepted.mesh_range_inside);
        assert(accepted.group_frustum_tests_avoided==3U);
        assert(accepted.group_range_tests_avoided==3U);
        assert(accepted.groups==serial.groups);
        prepare_reflection_capture_parallel_visibility(
            test_instance,view,f,10.0f,accepted,true);
        assert(accepted.mesh_inside && !accepted.mesh_range_inside);
        assert(accepted.group_range_tests_avoided==0U);
        assert(accepted.groups==serial.groups);
        prepare_reflection_capture_parallel_visibility(
            test_instance,view,f,0.0f,accepted,true,false);
        assert(accepted.mesh_inside && !accepted.mesh_range_inside);
        assert(accepted.group_range_tests_avoided==0U);
        for(auto reason:accepted.groups)assert(reason==reflection_capture_cull::visible);
        assert(workers.execute([&](unsigned lane) {
            if(lane==0U)prepare_reflection_capture_parallel_visibility(
                test_instance,view,f,0.0f,parallel);
        }));
        assert(parallel.ready && parallel.groups==serial.groups);
    }
    assert(!workers.execute([](unsigned lane) {
        if(lane==1U)throw 1;
    }));
    assert(workers.execute([](unsigned){}));
    auto missing=inst;
    missing.geometry.reset();
    prepare_reflection_capture_parallel_visibility(
        missing,view,f,0.0f,results[0]);
    assert(!results[0].ready);
    auto invalid=inst;
    invalid.transform[0]=std::numeric_limits<float>::quiet_NaN();
    prepare_reflection_capture_parallel_visibility(
        invalid,view,f,0.0f,results[0]);
    assert(!results[0].ready);
    return 0;
}
