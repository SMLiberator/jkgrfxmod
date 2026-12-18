#include "renderer/planar_reflection_native_nodes.hpp"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

int main()
{
    using namespace jkgm;
    std::unordered_map<uintptr_t,uint8_t> bytes;
    auto put=[&](uintptr_t at,auto const &v) {
        auto const *p=reinterpret_cast<uint8_t const *>(&v);
        for(size_t i=0;i<sizeof(v);++i)bytes[at+i]=p[i];
    };
    auto read=[&](uintptr_t at,void *dest,size_t n)->bool {
        auto *p=static_cast<uint8_t*>(dest);
        for(size_t i=0;i<n;++i) {
            auto it=bytes.find(at+i);
            if(it==bytes.end())return false;
            p[i]=it->second;
        }
        return true;
    };
    constexpr uintptr_t thing=0x20000U,rd=thing+0xc4U;
    constexpr uintptr_t model=0x30000U;
    constexpr uintptr_t hierarchy=0x40000U,meshes=0x50000U;
    constexpr uintptr_t pose=0x60000U,cuts=0x70000U;
    auto const code=jkgm_node_matrix_prologue;
    for(size_t i=0;i<code.size();++i)
        bytes[jkgm_node_matrix_address+i]=code[i];
    put(thing+0x0cU,uint32_t(2U)); // Ordinary SithThing.
    put(thing+0x74U,uint32_t(23U));
    gpu_3do_matrix34 const identity{{1,0,0,0,1,0,0,0,1,0,0,0}};
    // resolve_native_thing_node checks the full 48-byte orientation block
    // before replacing its translation with SithThing.position (+0xb8).
    for(size_t i=0;i<12;++i)put(thing+0x88U+i*4U,identity[i]);
    for(size_t i=0;i<3;++i)put(thing+0xb8U+i*4U,identity[9+i]);
    put(rd,uint32_t(1U));
    put(rd+4U,uint32_t(model));
    put(rd+0x44U,uint32_t(thing));
    put(rd+0x20U,uint32_t(pose));
    put(rd+0x28U,uint32_t(cuts));
    put(rd+0x30U,int32_t(1)); // Use GeoSet 1, not model default.
    put(model+0x44U,uint32_t(2));
    put(model+0x50U,uint32_t(0));
    put(model+0x54U,uint32_t(4));
    put(model+0x58U,uint32_t(hierarchy));
    put(model+0x24U,uint32_t(1));
    put(model+0x28U,uint32_t(0x51000U));
    put(model+0x2cU,uint32_t(3));
    put(model+0x30U,uint32_t(meshes));
    for(uint32_t i=0;i<4U;++i) {
        uintptr_t const node=hierarchy+uintptr_t(i)*0xb4U;
        put(node+0x44U,i);
        put(node+0x4cU,i==3U ? 0U : i);
        uint32_t parent=0;
        if(i==1U)parent=uint32_t(hierarchy);
        if(i==2U)parent=uint32_t(hierarchy+0xb4U);
        if(i==3U)parent=uint32_t(hierarchy);
        put(node+0x50U,parent);
        put(cuts+uintptr_t(i)*4U,uint32_t(i==1U?1U:0U));
        gpu_3do_matrix34 m=identity;
        m[9]=float(i*10U);
        for(size_t n=0;n<m.size();++n)
            put(pose+uintptr_t(i)*sizeof(m)+n*sizeof(float),m[n]);
    }
    planar_reflection_model_thing source{};
    source.thing=thing;
    source.model=model;
    source.signature=23U;
    unsigned refreshes=0U;
    auto refresh=[&](uintptr_t r,gpu_3do_matrix34 const &placement,
                     gpu_3do_matrix34 &first)->bool {
        assert(r==rd && placement==identity);
        ++refreshes;
        first=identity;
        return true;
    };
    std::vector<planar_reflection_native_node> nodes;
    assert(collect_planar_reflection_native_nodes(read,source,refresh,nodes));
    assert(refreshes==1U && nodes.size()==2U);
    assert(nodes[0].mesh==meshes && nodes[1].mesh==meshes);
    assert(nodes[0].hierarchy_index==0 && nodes[1].hierarchy_index==3);
    assert(nodes[0].geoset==1U && nodes[1].geoset==1U);
    assert(nodes[0].occurrence==1U && nodes[1].occurrence==2U);
    assert(nodes[1].world_transform[9]==30.0f);
    assert(nodes[0].owner==((uint64_t(thing)<<32)|23U));

    planar_reflection_native_node_scratch scratch;
    assert(collect_planar_reflection_native_nodes(
        read,source,refresh,nodes,false,nullptr,&scratch));
    assert(nodes.size()==2U && nodes.back().world_transform[9]==30.0f);
    put(cuts+4U,uint32_t(0));
    assert(collect_planar_reflection_native_nodes(
        read,source,refresh,nodes,false,nullptr,&scratch));
    assert(nodes.size()==4U && nodes.back().occurrence==2U);
    put(cuts+4U,uint32_t(1));
    put(pose+3U*sizeof(gpu_3do_matrix34),std::numeric_limits<float>::infinity());
    assert(!collect_planar_reflection_native_nodes(
        read,source,refresh,nodes,false,nullptr,&scratch));
    assert(nodes.empty()); // No partial output after failure.
    put(pose+3U*sizeof(gpu_3do_matrix34),identity[0]);
    assert(collect_planar_reflection_native_nodes(
        read,source,refresh,nodes,false,nullptr,&scratch));
    assert(nodes.size()==2U);

    // Auto LOD must ALWAYS acquire authored GeoSet 0, even when JK's
    // per-Thing override still points to another GeoSet. Reflections do
    // not call rdModel3_Draw, so the main hook cannot enforce this for us.
    assert(collect_planar_reflection_native_nodes(
        read,source,refresh,nodes,true));
    assert(nodes.size()==2U && nodes[0].geoset==0U &&
           nodes[1].geoset==0U);
    assert(nodes[0].mesh==0x51000U && nodes[1].mesh==0x51000U);
    assert(nodes[0].hierarchy_index==0U &&
           nodes[1].hierarchy_index==3U);

    // Shared model topology must be read only once per revision, while
    // per-Thing amputations and joint poses remain live on every capture.
    planar_reflection_model_topology_cache topology_cache;
    topology_cache.prepare(0x20000U,10U,true,1U);
    unsigned hierarchy_reads=0U;
    auto counted_read=[&](uintptr_t at,void *dst,size_t n) {
        if(at>=hierarchy && at<hierarchy+4U*0xb4U)
            ++hierarchy_reads;
        return read(at,dst,n);
    };
    auto cached_capture=[&] {
        return collect_planar_reflection_native_nodes(
            counted_read,source,refresh,nodes,false,&topology_cache);
    };
    assert(cached_capture());
    assert(hierarchy_reads>=12U && nodes.size()==2U);
    hierarchy_reads=0U;
    assert(cached_capture());
    assert(hierarchy_reads==0U && nodes.size()==2U);

    // Amputation changes cannot be stored in the shared model cache.
    put(cuts+4U,uint32_t(0));
    assert(cached_capture());
    assert(nodes.size()==4U && nodes.back().occurrence==2U);
    put(cuts+4U,uint32_t(1));
    assert(cached_capture());
    assert(nodes.size()==2U && nodes.back().occurrence==2U);

    // Model mesh-slot replacement changes occurrence numbering. A fresh
    // mutator revision must rebuild both the hierarchy and its ordinals.
    put(hierarchy+0xb4U+0x4cU,uint32_t(0));
    topology_cache.prepare(0x20000U,11U,true,1U);
    put(cuts+4U,uint32_t(0));
    assert(cached_capture());
    assert(nodes.size()==4U && nodes.back().occurrence==3U);
    put(cuts+4U,uint32_t(1));
    assert(cached_capture());
    assert(nodes.size()==2U && nodes.back().occurrence==2U);

    // Broken parent chains must still be rejected when topology rebuilds.
    put(hierarchy+0xb4U+0x50U,uint32_t(hierarchy+2U*0xb4U));
    topology_cache.prepare(0x20000U,12U,true,1U);
    assert(!cached_capture());
    assert(nodes.empty());
    put(hierarchy+0xb4U+0x50U,uint32_t(hierarchy));
    put(hierarchy+0xb4U+0x4cU,uint32_t(1));
    topology_cache.prepare(0x20000U,13U,true,1U);
    assert(cached_capture());
    hierarchy_reads=0U;
    topology_cache.prepare(0x30000U,13U,true,1U);
    assert(cached_capture());
    assert(hierarchy_reads>=12U); // World identity invalidates.

    // A target stamp changes the affected model while the global epoch
    // stays fixed. The same model/hierarchy is hot until its target changes.
    static uintptr_t edited_model=0;
    static uint64_t edited_revision=0;
    auto target_reader=+[](uintptr_t model,uintptr_t)->uint64_t {
        return model==edited_model?edited_revision:0U;
    };
    edited_model=source.model;edited_revision=1U;
    topology_cache.prepare(0x30000U,13U,true,2U,target_reader);
    assert(cached_capture());
    hierarchy_reads=0U;
    topology_cache.prepare(0x30000U,13U,true,3U,target_reader);
    assert(cached_capture());
    assert(hierarchy_reads==0U);
    ++edited_revision;
    assert(cached_capture());
    assert(hierarchy_reads>=12U);
    hierarchy_reads=0U;
    assert(cached_capture());
    assert(hierarchy_reads==0U);

    // No complete mutation tracker: the fallback cannot reuse old topology
    // into a subsequent frame.
    hierarchy_reads=0U;
    topology_cache.prepare(0x30000U,13U,false,1U);
    assert(cached_capture());
    assert(hierarchy_reads>=12U);
    hierarchy_reads=0U;
    topology_cache.prepare(0x30000U,13U,false,2U);
    assert(cached_capture());
    assert(hierarchy_reads>=12U);

    // Baked DFS mesh coverage/order must match the independent camera.
    planar_reflection_model_topology bake_topology{};
    bake_topology.geo=1; bake_topology.count=4;
    bake_topology.meshes_count=3; bake_topology.meshes=uint32_t(meshes);
    bake_topology.nodes.resize(4);
    bake_topology.nodes[0].mesh=0;
    bake_topology.nodes[1].mesh=1;
    bake_topology.nodes[2].mesh=2;
    // Disconnected dummy with no mesh is harmless.
    direct_model_plan baked_plan{1,0,4,{
        {uint32_t(meshes),0,0},{uint32_t(meshes+0x70U),1,1},
        {uint32_t(meshes+0xe0U),2,2}}};
    using outcome=reflection_baked_outcome;
    assert(reflection_baked_topology_matches(baked_plan,bake_topology));
    assert(reflection_baked_topology_outcome(baked_plan,bake_topology)==outcome::compatible);
    bake_topology.nodes[3].mesh=0;
    assert(reflection_baked_topology_outcome(baked_plan,bake_topology)==outcome::mesh_coverage);
    bake_topology.nodes[3].mesh=0xffffffffU;
    std::swap(baked_plan.nodes[1],baked_plan.nodes[2]);
    assert(reflection_baked_topology_outcome(baked_plan,bake_topology)==outcome::draw_order);
    std::swap(baked_plan.nodes[1],baked_plan.nodes[2]);
    baked_plan.nodes[2].mesh=uint32_t(meshes+0x70U);
    assert(reflection_baked_topology_outcome(baked_plan,bake_topology)==outcome::mesh_mapping);
    baked_plan.nodes[2].mesh=uint32_t(meshes+0xe0U);
    baked_plan.geoset=0;
    assert(reflection_baked_topology_outcome(baked_plan,bake_topology)==outcome::topology_identity);
    baked_plan.geoset=1;

    // Repeated incompatible model instances share only exact, deterministic
    // source proofs. Transient cache availability and live Thing failures
    // must be retried even in the same capture.
    reflection_baked_source_memo<int> memo;
    baked_model_pose_identity pose_id{1,2,3,4};
    auto const key=whole_model_source_key(uint32_t(model),1,&pose_id);
    int source_id=123;
    for(auto reason:{outcome::owner_state,outcome::puppet,outcome::amputated,
            outcome::native_topology,outcome::mesh_source_unverified,
            outcome::whole_source_missing,outcome::material_unready,outcome::transform_invalid}) {
        memo.remember(key,baked_plan,nullptr,reason);
        assert(!memo.find(key,baked_plan));
    }
    for(auto reason:{outcome::topology_identity,outcome::mesh_coverage,
            outcome::mesh_mapping,outcome::draw_order,outcome::nonplanar_one_sided}) {
        memo.remember(key,baked_plan,nullptr,reason);
        auto const *failed=memo.find(key,baked_plan);
        assert(failed && !failed->source && failed->outcome==reason);
    }
    auto changed=baked_plan;
    changed.nodes[1].depth+=1;
    assert(!memo.find(key,changed));
    changed=baked_plan;
    changed.nodes[1].mesh+=0x70;
    assert(!memo.find(key,changed));
    changed=baked_plan;
    changed.geoset_address+=8;
    assert(!memo.find(key,changed));
    changed=baked_plan;
    changed.node_count+=1;
    assert(!memo.find(key,changed));
    auto new_key=key;
    ++new_key.back(); // Changed revision/uncertainty stamp.
    assert(!memo.find(new_key,baked_plan));
    memo.clear(); // Revision event or next capture.
    assert(!memo.find(key,baked_plan));
    memo.remember(key,baked_plan,&source_id,outcome::compatible);
    auto const *accepted=memo.find(key,baked_plan);
    assert(accepted && accepted->source==&source_id && accepted->outcome==outcome::compatible);
    memo.remember(key,baked_plan,nullptr,outcome::material_unready);
    assert(memo.find(key,baked_plan)->source==&source_id);
    memo.clear();
    assert(!memo.find(key,baked_plan));

    // Stale/disagreeing native matrix state must clear partial output.
    auto bad_refresh=refresh;
    put(pose,float(77)); // First component mismatch.
    assert(!collect_planar_reflection_native_nodes(
        read,source,bad_refresh,nodes));
    assert(nodes.empty());
    put(pose,identity[0]);

    // Invalid parent cycle is rejected even within an amputated branch.
    put(hierarchy+0xb4U+0x50U,uint32_t(hierarchy+2U*0xb4U));
    assert(!collect_planar_reflection_native_nodes(
        read,source,refresh,nodes));
    assert(nodes.empty());
    put(hierarchy+0xb4U+0x50U,uint32_t(hierarchy));

    // A Thing recycled with a new signature/model cannot yield old nodes.
    source.signature=24;
    assert(!collect_planar_reflection_native_nodes(
        read,source,refresh,nodes));
    source.signature=23;
    put(rd+0x30U,int32_t(3));
    assert(!collect_planar_reflection_native_nodes(
        read,source,refresh,nodes));
    assert(nodes.empty());
    return 0;
}
