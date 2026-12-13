#pragma once
// Read-only diagnostic decoder for native x86 COG model/node arguments.
// Do NOT pop arguments or emulate the native setter. Stack/symbol offsets
// are shared with native_cog_vm_fast_hook.hpp. World model table/stride
// inferred from OpenJKDF2 and JKGM's verified world/material/node layout;
// require live ID/header checks and audit independently before reuse.
#include <array>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
#include <utility>
#include "native_cog_vm_fast.hpp"
namespace jkgm::pose_targets {
using reader=bool(*)(uintptr_t,void*,size_t);
inline bool span(uint64_t at,uint64_t bytes) {
    return at>=0x10000U && bytes && at+bytes<=0x80000000ULL;
}
template<class Read,class T>
bool get(Read const &read,uint64_t at,T &v) {
    return span(at,sizeof(v)) && read(uintptr_t(at),&v,sizeof(v));
}
template<class Read>
bool depth(Read const &read,uintptr_t ctx,uint32_t &out) {
    return get(read,uint64_t(ctx)+0x498U,out) && out<=64U;
}
template<class Read>
bool integer_at(Read const &read,uintptr_t ctx,uint32_t slot,int32_t &out) {
    if(slot>=64)return false;
    cog_vm_fast::value v{};
    if(!get(read,uint64_t(ctx)+0x98U+slot*16U,v))return false;
    if(v.type==1U) {
        uint32_t table=0,id=v.bits;
        if(id>=256U) {
            if(!get(read,0x8b5368U,table))return false;
            id-=256U;
        } else if(!get(read,uint64_t(ctx)+0x94U,table))return false;
        uint32_t count=0,records=0;
        if(!get(read,uint64_t(table)+8U,count) || id>=count ||
           !get(read,table,records) ||
           !get(read,uint64_t(records)+uint64_t(id)*28U+4U,v))return false;
    }
    if(v.type==3U) {std::memcpy(&out,&v.bits,4);return true;}
    if(v.type!=2U)return false;
    float x=0;std::memcpy(&x,&v.bits,4);
    // Fractional/coerced arguments are not needed for common model/index
    // IDs. Reject rather than approximate the native x87 conversion.
    if(!std::isfinite(x) || x<-2147483648.0 ||
       double(x)>=2147483648.0 || std::trunc(x)!=x)return false;
    out=int32_t(x);return true;
}
// Verified JK(4).dll: the destination model is the first argument.
// Mesh-name selectors conservatively mark the destination's entire mesh
// set; numeric selectors can narrow to the same slot across all GeoSets.
struct material_model_target {
    int32_t id=-1,slot=-1;
    uint32_t model=0,hierarchy=0;
    std::vector<uint32_t> faces;
};
template<class Read>
bool capture_material_model(Read const &read,int32_t id,int32_t slot,
                            material_model_target &out,uint32_t expected_model=0) {
    if(id<0 || id>0xffff || slot< -1 || slot>=4096)return false;
    uint32_t world=0;
    uint32_t const index=uint32_t(id)&0x7fffU;
    if(!get(read,(id&0x8000)?0x833a14U:0x833a10U,world))return false;
    std::array<uint32_t,3> table{};
    if(!get(read,uint64_t(world)+0x64U,table) || index>=table[0] ||
       table[0]>table[1] || !span(table[2],uint64_t(table[0])*0x84U))return false;
    uint64_t const model=uint64_t(table[2])+uint64_t(index)*0x84U;
    uint32_t actual_id=0;
    std::array<uint32_t,9> geos{};
    // OverwriteModel copies the model header, including the ID. Only the
    // pre-call lookup may establish identity; afterward require the same
    // already verified destination table slot.
    if(!get(read,model+0x20U,actual_id) ||
       (expected_model?model!=expected_model:actual_id!=uint32_t(id)) ||
       !get(read,model+0x24U,geos) || geos[8]>4U)return false;
    material_model_target result{};
    result.id=id;result.slot=slot;result.model=uint32_t(model);
    if(!get(read,model+0x58U,result.hierarchy))return false;
    if(slot>=0 && (!geos[8] || uint32_t(slot)>=geos[0]))return false;
    for(uint32_t g=0;g<geos[8];++g) {
        uint32_t const count=geos[g*2],base=geos[g*2+1];
        if(count>4096U || (count && !span(base,uint64_t(count)*0x70U)))return false;
        // ReplaceModelMeshMaterial assumes matching slot layouts across
        // non-null GeoSets. Do not narrow malformed/different layouts.
        if(slot>=0 && uint32_t(slot)>=count) {
            if(base)return false;
            continue;
        }
        uint32_t const first=slot<0?0U:uint32_t(slot);
        uint32_t const end=slot<0?count:first+1U;
        for(uint32_t k=first;k<end;++k) {
            uint64_t const mesh=uint64_t(base)+uint64_t(k)*0x70U;
            uint32_t face=0;int32_t n=0;
            if(!get(read,mesh+0x40U,face) || !get(read,mesh+0x50U,n) ||
               n<0 || (n && !span(face,uint64_t(n)*0x40U)))return false;
            if(n)result.faces.push_back(face);
        }
    }
    std::sort(result.faces.begin(),result.faces.end());
    result.faces.erase(std::unique(result.faces.begin(),result.faces.end()),result.faces.end());
    out=std::move(result);return true;
}
template<class Read>
bool capture_mesh_mutation(Read const &read,uintptr_t ctx,uint32_t stack_depth,
                           unsigned argc,bool mesh_selector,material_model_target &out) {
    if(!argc || stack_depth<argc || stack_depth>64U)return false;
    int32_t model=-1,slot=-1;
    if(!integer_at(read,ctx,stack_depth-argc,model))return false;
    if(mesh_selector && (!integer_at(read,ctx,stack_depth-argc+1U,slot) ||
                         slot<0 || slot>=4096))slot=-1;
    return capture_material_model(read,model,slot,out);
}
template<class Read>
bool capture_replace_mesh_material(Read const &read,uintptr_t ctx,uint32_t stack_depth,
                                   material_model_target &out) {
    return capture_mesh_mutation(read,ctx,stack_depth,4U,true,out);
}
struct node_snapshot {
    uint32_t model=0,base=0,count=0,index=0;
    int32_t model_id=-1;
    std::array<uint32_t,21> transform{}; // pivot, pos, rot, matrix (+0x60..0xb3)
};
template<class Read>
bool capture_node(Read const &read,int32_t id,int32_t node,node_snapshot &out) {
    if(id<0 || id>0xffff || node<0 || node>=1024)return false;
    uint32_t world=0;
    uint32_t const index=uint32_t(id)&0x7fffU;
    if(!get(read,(id&0x8000)?0x833a14U:0x833a10U,world))return false;
    std::array<uint32_t,3> table{};
    if(!get(read,uint64_t(world)+0x64U,table) || index>=table[0] ||
       table[0]>table[1] || !span(table[2],uint64_t(table[0])*0x84U))return false;
    uint64_t const model=uint64_t(table[2])+uint64_t(index)*0x84U;
    uint32_t actual_id=0;
    std::array<uint32_t,2> hierarchy{};
    if(!get(read,model+0x20U,actual_id) || actual_id!=uint32_t(id) ||
       !get(read,model+0x54U,hierarchy) || hierarchy[0]==0 ||
       hierarchy[0]>1024U || uint32_t(node)>=hierarchy[0] ||
       !span(hierarchy[1],uint64_t(hierarchy[0])*0xb4U))return false;
    uint64_t const address=uint64_t(hierarchy[1])+uint64_t(node)*0xb4U;
    uint32_t actual_node=0;
    node_snapshot result{};
    if(!get(read,address+0x44U,actual_node) || actual_node!=uint32_t(node) ||
       !get(read,address+0x60U,result.transform))return false;
    result.model=uint32_t(model);result.base=hierarchy[1];result.count=hierarchy[0];
    result.index=uint32_t(node);result.model_id=id;
    out=result;return true;
}
template<class Read>
bool capture_arguments(Read const &read,uintptr_t ctx,uint32_t stack_depth,
                       unsigned argc,node_snapshot &out) {
    if(argc<2 || stack_depth<argc || stack_depth>64)return false;
    int32_t model=-1,node=-1;
    return integer_at(read,ctx,stack_depth-argc,model) &&
        integer_at(read,ctx,stack_depth-argc+1U,node) &&
        capture_node(read,model,node,out);
}
template<class Read>
bool recapture(Read const &read,node_snapshot const &before,node_snapshot &after) {
    return capture_node(read,before.model_id,int32_t(before.index),after) &&
        before.model==after.model && before.base==after.base &&
        before.count==after.count && before.index==after.index;
}
}
