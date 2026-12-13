#include <cassert>
#include <cstddef>
#include <initializer_list>

// This small, pure policy test runs independently of JK.dll and OpenGL.
// The COG interpreter ABI is Windows cdecl; only the policy is exercised.
#ifndef _MSC_VER
#define __cdecl
#endif
#include "renderer/native_mesh_revision.hpp"
#include "renderer/articulated_pose_targets.hpp"
#include <unordered_map>
#include <cstring>

int main()
{
    using namespace mesh_revision;
    static_assert(mutator_count==16U,"Update the mutation policy for new verbs");
    static_assert(source_effect_for(2U)==source_materials,
                  "ChangeModelMaterial edits face material pointers");
    static_assert(source_effect_for(3U)==source_materials,
                  "ReplaceModelMaterial edits face material pointers");
    static_assert(source_effect_for(9U)==source_materials,
                  "ReplaceModelMeshMaterial edits face material pointers");
    static_assert(source_effect_for(0U)==source_full,
                  "SetModelMesh may overwrite an existing rdMesh slot");
    static_assert(source_effect_for(11U)==source_full,
                  "ClearModelMesh can invalidate existing mesh contents");
    static_assert(source_effect_for(12U)==source_full,
                  "OverwriteModel can replace existing source bytes");
    static_assert(source_effect_for(13U)==source_full,
                  "ReloadModel can replace existing source bytes");
    // Source and material generations are independent: SetModelMesh
    // cannot force a material-only scan, and MAT edits cannot force a
    // full-source rehash of every visible mesh.
    assert((source_effect_for(0U)&source_full)!=0U);
    assert((source_effect_for(0U)&source_materials)==0U);
    assert((source_effect_for(2U)&source_materials)!=0U);
    assert((source_effect_for(2U)&source_full)==0U);
    // Clones and appended resources are new cache keys. Pure node swaps
    // and structurally clear model references use per-mesh header validation.
    for(std::size_t index: {1U,4U,5U,6U,7U,8U,14U,15U})
        assert(source_effect_for(index)==source_none);
    assert(source_effect_for(10U)==source_full);
    assert(source_effect_for(99U)==source_none);
    using namespace jkgm::pose_targets;
    std::unordered_map<uintptr_t,uint8_t> memory;
    auto put=[&](uintptr_t a,auto const &v) {
        auto const *p=reinterpret_cast<uint8_t const *>(&v);
        for(size_t i=0;i<sizeof(v);++i)memory[a+i]=p[i];
    };
    auto read=[&](uintptr_t a,void *dst,size_t n) {
        auto *p=static_cast<uint8_t *>(dst);
        for(size_t i=0;i<n;++i) {
            auto it=memory.find(a+i);
            if(it==memory.end())return false;
            p[i]=it->second;
        }
        return true;
    };
    constexpr uint32_t world=0x20000U,model=0x30000U,meshes=0x40000U,ctx=0x50000U;
    put(0x833a10U,world);
    put(world+0x64U,std::array<uint32_t,3>{{1,1,model}});
    put(model+0x20U,uint32_t(0));
    put(model+0x24U,std::array<uint32_t,9>{{3,meshes,0,0,0,0,0,0,1}});
    put(model+0x58U,uint32_t(0));
    for(unsigned k=0;k<3;++k) {
        put(meshes+k*0x70U+0x40U,uint32_t(k<2?0x60000U:0x70000U));
        put(meshes+k*0x70U+0x50U,int32_t(4));
    }
    put(ctx+0x98U,jkgm::cog_vm_fast::value{3,0,0,0});
    put(ctx+0x98U+16U,jkgm::cog_vm_fast::value{3,1,0,0});
    material_model_target target{};
    assert(capture_replace_mesh_material(read,ctx,4,target));
    assert(target.model==model && target.slot==1);
    assert(target.faces.size()==1 && target.faces[0]==0x60000U);
    assert(capture_material_model(read,0,-1,target));
    assert(target.faces.size()==2 && target.faces[0]==0x60000U && target.faces[1]==0x70000U);
    // The same slot is selected in every nonempty GeoSet, rather than
    // scanning all meshes of the destination or all models.
    constexpr uint32_t lod_meshes=0x80000U;
    put(model+0x24U,std::array<uint32_t,9>{{3,meshes,3,lod_meshes,0,0,0,0,2}});
    for(unsigned k=0;k<3;++k) {
        put(lod_meshes+k*0x70U+0x40U,uint32_t(0x90000U+k*0x1000U));
        put(lod_meshes+k*0x70U+0x50U,int32_t(2));
    }
    assert(capture_replace_mesh_material(read,ctx,4,target));
    assert(target.faces.size()==2 && target.faces[0]==0x60000U &&
           target.faces[1]==0x91000U);
    // Native string mesh selectors are covered conservatively at model
    // scope. No assumed string pointer layout is needed.
    put(ctx+0x98U+16U,jkgm::cog_vm_fast::value{4,0x12345678U,0,0});
    assert(capture_replace_mesh_material(read,ctx,4,target));
    assert(target.slot==-1 && target.faces.size()==5);
    assert(capture_mesh_mutation(read,ctx,3U,3U,false,target));
    assert(target.slot==-1 && target.faces.size()==5);
    assert(!capture_replace_mesh_material(read,ctx,3,target));
    assert(!capture_material_model(read,0,3,target));
    put(model+0x20U,uint32_t(1));
    assert(!capture_material_model(read,0,1,target));
    assert(capture_material_model(read,0,1,target,model));
}
