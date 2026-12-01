#include "renderer/sector_crossing_gpu.hpp"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

int main()
{
    using namespace jkgm;
    auto geo=std::make_shared<gpu_3do_geometry>();
    gpu_3do_group group{};
    group.count=6;
    group.bounds_min={{-1,-1,-1}};
    group.bounds_max={{1,1,1}};
    geo->groups.push_back(group);
    gpu_3do_instance instance{};
    instance.geometry=geo;
    instance.transform={{1,0,0,0,1,0,0,0,1,0,0,0}};
    instance.ambient=0.3f;
    instance.colormap_tint={{0.5f,0.6f,0.7f}};
    instance.sector_tint={{0.1f,0.2f,0.3f}};
    instance.sector_tint_valid=true;
    instance.owning_sector_valid=true;
    instance.owning_sector_id=11;
    sector_crossing_vec3 center{};
    float radius=0.0f;
    assert(sector_crossing_instance_sphere(instance,center,radius));
    assert(center[0]==0.0f && std::abs(radius-std::sqrt(3.0f))<0.0001f);
    // Non-normalized RLU must expand the conservative sphere correctly.
    instance.transform[0]=3.0f;
    assert(sector_crossing_instance_sphere(instance,center,radius));
    // Tight corner sphere after X scale=3: sqrt(3^2+1^2+1^2).
    assert(std::abs(radius-std::sqrt(11.0f))<0.0001f);
    instance.transform[0]=1.0f;

    sector_crossing_snapshot snapshot{};
    snapshot.world=0x10000U;
    for(int i=0;i<3;++i) {
        sector_crossing_region r{};
        r.id=i==0?11U:(i==1?55U:99U);
        r.native_sector=0x20000U+i*0x98U;
        r.valid=true;r.adjacency_valid=true;
        r.bounds_min={{i==0?-10.0f:0.0f,-5,-5}};
        r.bounds_max={{i==0?0.0f:10.0f,5,5}};
        r.planes.push_back({{{i==0?-1.0f:1.0f,0,0}},0});
        if(i==0)r.adjoining.push_back(1);
        if(i==1)r.adjoining.push_back(0);
        snapshot.index_by_id.emplace(r.id,i);
        snapshot.sectors.push_back(r);
    }
    snapshot.valid_count=snapshot.sectors.size();
    // Unconnected third sector AABB overlaps but never participates.
    std::vector<sector_crossing_plane_range> ranges{{0,1},{1,1},{2,1}};
    std::vector<uint8_t> memory(0x50000U,0);
    auto setFloat=[&](size_t address,float value) {
        std::memcpy(memory.data()+address,&value,4);
    };
    auto setU32=[&](size_t address,uint32_t value) {
        std::memcpy(memory.data()+address,&value,4);
    };
    auto read=[&](uintptr_t addr,void *out,size_t size)->bool {
        if(addr>memory.size() || size>memory.size()-addr)return false;
        std::memcpy(out,memory.data()+addr,size);
        return true;
    };
    for(int i=0;i<3;++i) {
        auto p=size_t(snapshot.sectors[i].native_sector);
        setFloat(p+0x04,i==0?0.1f:0.6f);
        setFloat(p+0x08,0.1f);
        setU32(p+0x0c,0x30000U+i*0x400U);
        setFloat(p+0x10,0.25f);
        setFloat(p+0x14,0.35f);
        setFloat(p+0x18,0.45f);
        auto c=0x30000U+i*0x400U+jk_cmp_tint_offset;
        setFloat(c,1.1f);
        setFloat(c+4,0.9f);
        setFloat(c+8,0.7f);
    }
    // One valid region, even with other invalid native sectors, must
    // skip per-instance bounds/proof/candidate work and native reads.
    auto single=snapshot;
    single.valid_count=1;
    single.sectors[1].valid=false;
    single.sectors[2].valid=false;
    single.index_by_id.erase(55U);
    single.index_by_id.erase(99U);
    sector_crossing_stage_stats single_stats{};
    auto unexpected_read=[](uintptr_t,void *,size_t)->bool {
        assert(false && "single-sector staging must not read native data");
        return false;
    };
    assert(!sector_crossing_stage_instance(
        single,ranges,instance,unexpected_read,true,0U,false,&single_stats));
    assert(single_stats.considered==1U && single_stats.eligible==0U &&
           single_stats.sphere_valid==0U && single_stats.staged==0U);

    auto state=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true);
    assert(state && state->count==2);
    assert(std::abs(state->sectors[0].ambient-0.3f)<0.0001f);
    assert(std::abs(state->sectors[1].ambient-0.8f)<0.0001f);
    assert(state->sectors[0].cmp_tint[0]==0.5f);
    assert(std::abs(state->sectors[1].cmp_tint[0]-1.1f)<0.0001f);
    assert(std::abs(state->sectors[1].sector_tint[0]-0.25f)<0.0001f);
    assert(state->sectors[1].plane_start==1U);
    assert(state->sectors[1].plane_count==1U);
    // Native rdCache skips CMP tint for the identity colormap. Do not
    // globally reinterpret zero as white: non-identity zero means black.
    constexpr uint32_t neighbor_cmp=0x30400U;
    setFloat(neighbor_cmp+jk_cmp_tint_offset,0.0f);
    setFloat(neighbor_cmp+jk_cmp_tint_offset+4U,0.0f);
    setFloat(neighbor_cmp+jk_cmp_tint_offset+8U,0.0f);
    auto identity=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true,neighbor_cmp);
    assert(identity && identity->sectors[1].cmp_tint[0]==1.0f &&
           identity->sectors[1].cmp_tint[2]==1.0f);
    auto nonidentity=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true,0x30000U);
    assert(nonidentity && nonidentity->sectors[1].cmp_tint[0]==0.0f);
    setFloat(neighbor_cmp+jk_cmp_tint_offset,1.1f);
    setFloat(neighbor_cmp+jk_cmp_tint_offset+4U,0.9f);
    setFloat(neighbor_cmp+jk_cmp_tint_offset+8U,0.7f);
    // A submesh wholly in the neighbor's sector must still receive
    // different lighting even though the owning Thing lives in sector 11.
    instance.transform[9]=4.0f;
    auto remote=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true);
    assert(remote && remote->count==2);
    assert(remote->sectors[1].ambient>remote->sectors[0].ambient);
    instance.transform[9]=0.0f;
    {
        auto portals=snapshot;
        std::vector<sector_crossing_vec3> aperture{
            {{0,-0.25f,-0.25f}},{{0,0.25f,-0.25f}},{{0,0.25f,0.25f}},{{0,-0.25f,0.25f}}};
        sector_crossing_portal a{},b{};
        assert(sector_crossing_make_portal(1,{{-1,0,0}},aperture,a));
        assert(sector_crossing_make_portal(0,{{1,0,0}},aperture,b));
        portals.sectors[0].portals={a};
        portals.sectors[1].portals={b};
        portals.sectors[0].portal_geometry_valid=true;
        portals.sectors[1].portal_geometry_valid=true;
        auto const owner_cmp=0x30000U+jk_cmp_tint_offset;
        auto const owner_ptr=portals.sectors[0].native_sector;
        for(int k=0;k<3;++k) {
            setFloat(owner_cmp+4U*k,instance.colormap_tint[k]);
            setFloat(owner_ptr+0x10U+4U*k,instance.sector_tint[k]);
        }
        sector_crossing_stage_stats stats{};
        auto blended=sector_crossing_stage_instance(
            portals,ranges,instance,read,true,0U,false,&stats,true,0.05f);
        assert(blended && blended->portal_width==0.05f &&
               blended->portal_plane[0]==1.0f && stats.portal_staged==1U);
        assert(stats.portal_sphere_eligible==1U && stats.portal_affine_retries==0U);
        instance.transform[9]=-1.02f;
        auto approaching=sector_crossing_stage_instance(
            portals,ranges,instance,read,true,0U,false,&stats,true,0.05f);
        assert(approaching && approaching->portal_width>0.0f);
        assert(stats.portal_eligible_owner_culled==1U);
        instance.transform[9]=0.0f;
        auto const p=portals.sectors[1].native_sector;
        setFloat(p+0x04,0.1f);
        setFloat(p+0x10,instance.sector_tint[0]);
        setFloat(p+0x14,instance.sector_tint[1]);
        setFloat(p+0x18,instance.sector_tint[2]);
        setFloat(neighbor_cmp+jk_cmp_tint_offset,instance.colormap_tint[0]);
        setFloat(neighbor_cmp+jk_cmp_tint_offset+4U,instance.colormap_tint[1]);
        setFloat(neighbor_cmp+jk_cmp_tint_offset+8U,instance.colormap_tint[2]);
        assert(!sector_crossing_stage_instance(
            portals,ranges,instance,read,true,0U,false,&stats,true));
        assert(stats.identical_skipped==1U && stats.graph_uniform_skipped==1U);
        // A chain of same-light sectors must not consume shader slots.
        // Five internal sectors, one distinct exterior lighting boundary.
        auto chain=portals;
        chain.sectors.clear();chain.index_by_id.clear();
        for(uint32_t i=0;i<6;++i) {
            auto s=portals.sectors[i==5?1:0];
            s.id=100U+i;s.native_sector=i==5?p:owner_ptr;
            s.adjoining.clear();s.portals.clear();
            if(i)s.adjoining.push_back(i-1);
            if(i<5)s.adjoining.push_back(i+1);
            chain.index_by_id.emplace(s.id,i);chain.sectors.push_back(s);
        }
        chain.valid_count=chain.sectors.size();
        sector_crossing_portal left{},right{};
        assert(sector_crossing_make_portal(5,{{-1,0,0}},aperture,left));
        assert(sector_crossing_make_portal(4,{{1,0,0}},aperture,right));
        chain.sectors[4].portals={left};chain.sectors[5].portals={right};
        setFloat(p+0x04,0.6f);
        sector_crossing_frame_lighting graph;
        sector_crossing_stage_stats graph_stats{};
        graph.build(chain,read,true,0U,false,&graph_stats);
        graph.build(chain,read,true,0U,false,&graph_stats);
        assert(graph_stats.graph_rebuilds==1U);
        assert(graph.region[0]==graph.region[4] && graph.region[0]!=graph.region[5]);
        assert(graph.boundaries[graph.region[0]].size()==1U);
        auto chain_instance=instance;chain_instance.owning_sector_id=100U;
        std::vector<sector_crossing_plane_range> chain_ranges(6,{0,1});
        auto chain_state=sector_crossing_stage_instance(chain,chain_ranges,
            chain_instance,read,true,0U,false,nullptr,true,0.05f,&graph);
        assert(chain_state && chain_state->count==2U && chain_state->portal_width>0);
        // Live values change: the next frame must split the previously
        // equivalent lighting component, without relying on COG hooks.
        setFloat(p+0x04,0.1f);
        graph.build(chain,read,true,0U,false,&graph_stats);
        assert(graph_stats.graph_rebuilds==2U);
        assert(graph.region[0]==graph.region[5]);
        // More than four overlapping different-light geometry candidates
        // must retain a vertex descriptor, not silently revert to the owner.
        auto overflow=chain;
        overflow.sectors[0].adjoining={1,2,3,4,5};
        for(uint32_t j=1;j<6;++j) {
            auto &s=overflow.sectors[j];
            s.adjoining={0};s.native_sector=p;
            s.bounds_min={{0,-5,-5}};s.bounds_max={{10,5,5}};
            s.planes={{{{1,0,0}},0}};s.portals.clear();
            s.portal_geometry_valid=false;
        }
        setFloat(p+0x04,0.6f);
        sector_crossing_stage_stats overflow_stats{};
        auto overflow_state=sector_crossing_stage_instance(overflow,chain_ranges,
            chain_instance,read,true,0U,false,&overflow_stats,true);
        assert(overflow_state && overflow_state->count==4U &&
            overflow_state->portal_width==0.0f &&
            overflow_stats.fallback_truncated==1U);
        setFloat(owner_cmp,1.1f);setFloat(owner_cmp+4U,0.9f);setFloat(owner_cmp+8U,0.7f);
        setFloat(owner_ptr+0x10,0.25f);setFloat(owner_ptr+0x14,0.35f);setFloat(owner_ptr+0x18,0.45f);
        setFloat(p+0x04,0.6f);
        setFloat(p+0x10,0.25f);setFloat(p+0x14,0.35f);setFloat(p+0x18,0.45f);
        setFloat(neighbor_cmp+jk_cmp_tint_offset,1.1f);
        setFloat(neighbor_cmp+jk_cmp_tint_offset+4U,0.9f);
        setFloat(neighbor_cmp+jk_cmp_tint_offset+8U,0.7f);
    }
    auto noTint=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,false);
    assert(noTint && noTint->sectors[1].sector_tint[0]==0.0f);
    // A neighbor's broad AABB can overlap the owner's interior even when
    // its actual collision half-space starts at X=0. This is the exact
    // false-positive source of multi-sector shader work under test.
    snapshot.sectors[1].bounds_min[0]=-8.0f;
    // A mesh contained in its owner must bypass multi-sector descriptors.
    sector_crossing_stage_stats owner_stats{};
    instance.transform[9]=-4.0f;
    auto owner_fast=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true,0U,false,&owner_stats);
    assert(!owner_fast && owner_stats.owner_culled==1U);
    assert(owner_stats.proof_sphere==1U);
    instance.transform[9]=0.0f;

    // Native interior boxes are authoritative even if the native sector
    // contains extra collision planes. Model bounds must fit wholly inside.
    snapshot.sectors[0].has_interior_box=true;
    snapshot.sectors[0].interior_min={{-8,-4,-4}};
    snapshot.sectors[0].interior_max={{-2,4,4}};
    instance.transform[9]=-5.0f;
    assert(!sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true,0U,false,&owner_stats));
    assert(owner_stats.proof_interior==1U);
    snapshot.sectors[0].has_interior_box=false;
    instance.transform[9]=0.0f;

    // A very long, thin model has a huge sphere touching the neighboring
    // sector's AABB, even though every box corner lies inside its owner.
    // The affine oriented-box support test proves that it cannot cross.
    auto long_geo=std::make_shared<gpu_3do_geometry>();
    gpu_3do_group long_group=group;
    long_group.bounds_min={{-0.1f,-4.0f,-0.1f}};
    long_group.bounds_max={{ 0.1f, 4.0f, 0.1f}};
    long_geo->groups.push_back(long_group);
    gpu_3do_instance long_inst=instance;
    long_inst.geometry=long_geo;
    long_inst.transform[9]=-2.0f;
    assert(!sector_crossing_stage_instance(
        snapshot,ranges,long_inst,read,true,0U,false,&owner_stats));
    assert(owner_stats.proof_oriented_box==1U);

    // Shear rotates its long axis into the portal. Unlike the loose sphere,
    // the oriented proof must now FAIL and retain neighbor lighting.
    long_inst.transform[3]=0.6f;
    auto sheared=sector_crossing_stage_instance(
        snapshot,ranges,long_inst,read,true,0U,false,&owner_stats);
    assert(sheared && sheared->count==2);
    long_inst.transform[3]=0.0f;

    // A normal cube actually intersecting the X=0 portal is never culled.
    instance.transform[9]=-0.25f;
    auto crossing_real=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true,0U,false,&owner_stats);
    assert(crossing_real && crossing_real->count==2);
    instance.transform[9]=0.0f;

    // Fail open on nonfinite plane data and invalid transformed bounds.
    sector_crossing_vec3 test_center{{-4,0,0}};
    auto const valid_proof=sector_crossing_prove_owner_mesh(
        snapshot.sectors[0],instance,test_center,std::sqrt(3.0f));
    assert(valid_proof==sector_crossing_owner_proof::plane_sphere);
    auto const saved_plane=snapshot.sectors[0].planes[0];
    snapshot.sectors[0].planes[0].offset=
        std::numeric_limits<float>::quiet_NaN();
    assert(sector_crossing_prove_owner_mesh(
        snapshot.sectors[0],instance,test_center,std::sqrt(3.0f))==
        sector_crossing_owner_proof::none);
    snapshot.sectors[0].planes[0]=saved_plane;
    snapshot.sectors[1].bounds_min[0]=0.0f;
    // Author-limited sector components contribute separately. Crossing
    // may legitimately exceed the single-source cap after combining them.
    setFloat(snapshot.sectors[1].native_sector+0x04U,3.5f);
    setFloat(snapshot.sectors[1].native_sector+0x08U,3.5f);
    auto bounded=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true,0U,false);
    auto overbright=sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true,0U,true);
    assert(bounded && overbright);
    // Combined sector ambient + extra is capped before the owner delta.
    assert(std::abs(bounded->sectors[1].ambient-1.0f)<0.0001f);
    assert(std::abs(overbright->sectors[1].ambient-2.0f)<0.0001f);
    setFloat(snapshot.sectors[1].native_sector+0x04U,0.6f);
    setFloat(snapshot.sectors[1].native_sector+0x08U,0.1f);
    // Four candidates max and 96 planes per region. Invalid native
    // geometry never produces partial per-Thing shader data.
    ranges[1].count=97;
    assert(!sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true));
    ranges[1].count=1;
    instance.owning_sector_valid=false;
    assert(!sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true));
    instance.owning_sector_valid=true;
    // Skybox ThingFlag 0x20 must bypass sector-crossing color and
    // lighting even when the feature is enabled and sectors overlap.
    instance.skybox_vertex_lighting=true;
    assert(!sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true));
    instance.skybox_vertex_lighting=false;
    instance.camera_hud=true;
    assert(!sector_crossing_stage_instance(
        snapshot,ranges,instance,read,true));
    return 0;
}
