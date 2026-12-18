#pragma once
// Native rdModel3_Draw topology and mode helpers for direct GPU submission.
// Layout verified against jkgm(5).exe SHA-256 afb4605c8259075c151ad6b034b98562be87ebe90369d4d9abaee09b396ed50f.
// 0x44623e-0x4462ba and 0x4462e0-0x44635d. No native draw globals.
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <vector>
#include <utility>
#include <unordered_map>
#include <cstring>

namespace jkgm {
// Only verified, stable, non-animated models may use the baked route.
inline bool baked_3do_eligible(bool requested,bool no_animation,bool stable_pose) {
    return requested && no_animation && stable_pose;
}
// Keep revision-stamped baked geometry separate from representative
// impostor poses and legacy skip modes. GeoSet and node/mesh identities
// remain part of the source key; no Thing or world-placement identity.
struct baked_model_pose_identity {
    uint64_t pose=0,layout=0,target=0,uncertainty=0;
};
inline constexpr uint64_t whole_source_baked_pose_key=uint64_t(1)<<33;
inline std::vector<uint64_t> whole_model_source_key(
    uint32_t model,uint32_t geoset,
    baked_model_pose_identity const *pose=nullptr) {
    std::vector<uint64_t> key{model,uint64_t(geoset)|
        (pose?whole_source_baked_pose_key:0U)};
    if(pose) {
        key.push_back(pose->pose);key.push_back(pose->layout);
        key.push_back(pose->target);key.push_back(pose->uncertainty);
    }
    return key;
}
inline size_t whole_model_source_mesh_count(std::vector<uint64_t> const &key) {
    if(key.size()<2U)return 0;
    size_t const prefix=(key[1]&whole_source_baked_pose_key)?6U:2U;
    if(key.size()<prefix || (key.size()-prefix)%2U)return 0;
    return (key.size()-prefix)/2U;
}
struct direct_model_node {
    uint32_t mesh=0,node=0,depth=0;
};
struct direct_model_plan {
    uint32_t geoset=0,geoset_address=0,node_count=0;
    std::vector<direct_model_node> nodes;
};
// Reuse a prepared native model only within its acquiring frame and mesh
// mutation epoch. Compare the already-cached DFS (no native mesh reads), so
// pointer reuse or an updated node-to-mesh mapping cannot silently match.
struct direct_model_prepared_stamp {
    uint32_t model=0;
    uint64_t frame=0,mutation=0;
    direct_model_plan plan;
    bool matches(uint32_t m,uint64_t f,uint64_t r,
                 direct_model_plan const &candidate,
                 uint64_t max_age_frames=0) const {
        if(model!=m || frame>f || f-frame>max_age_frames || mutation!=r ||
           plan.geoset!=candidate.geoset ||
           plan.geoset_address!=candidate.geoset_address ||
           plan.node_count!=candidate.node_count ||
           plan.nodes.size()!=candidate.nodes.size())return false;
        for(size_t i=0;i<plan.nodes.size();++i) {
            auto const &a=plan.nodes[i],&b=candidate.nodes[i];
            if(a.node!=b.node || a.mesh!=b.mesh || a.depth!=b.depth)return false;
        }
        return true;
    }
};
inline bool direct_model_span(uint64_t at,uint64_t size) {
    return at>=0x10000U && size && at+size<=0x80000000ULL;
}
// Capture the structural identity separately so cache hits need no hierarchy walk.
struct direct_model_identity {
    uint32_t model=0,count=0,base=0,geo=0,meshes=0,mesh_count=0;
    bool operator==(direct_model_identity const &o) const {
        return model==o.model && count==o.count && base==o.base &&
               geo==o.geo && meshes==o.meshes && mesh_count==o.mesh_count;
    }
};
template<class Read>
bool read_direct_model_identity(Read const &read,uint32_t rd,
                                direct_model_identity &out,bool force_lod0=false,
                                uint32_t known_model=0) {
    out={};
    uint32_t model=0,count=0,base=0,geo_count=0,meshes=0,mesh_count=0;
    int32_t geo=-1;
    auto u32=[&](uint64_t at,uint32_t &v) {
        return direct_model_span(at,4) && read(uintptr_t(at),&v,4);
    };
    if(!direct_model_span(rd,0x44))return false;
    model=known_model;
    if((!model && !u32(uint64_t(rd)+4,model)) ||
       !direct_model_span(model,0x60))return false;
    // All structural fields occupy one compact native model-header span.
    // Keep the narrow read fallback for partial/sparse readable mappings.
    // Still validate the live header on EVERY cache lookup; no new
    // assumptions about mutations or model-pointer reuse.
    uint32_t header[14]{};
    bool const bulk=read(model+0x24,header,sizeof(header));
    auto field=[&](unsigned offset,uint32_t &value) {
        if(bulk) {value=header[(offset-0x24U)/4U];return true;}
        return u32(model+offset,value);
    };
    if(!field(0x44,geo_count) || geo_count==0 || geo_count>4)return false;
    if(force_lod0)geo=0;
    else {
        if(!read(rd+0x30,&geo,4))return false;
        if(geo==-1) {
            uint32_t shared=0;
            if(!field(0x50,shared))return false;
            std::memcpy(&geo,&shared,4);
        }
    }
    if(geo<0 || uint32_t(geo)>=geo_count ||
       !field(0x54,count) || !field(0x58,base) ||
       count==0 || count>1024 ||
       !direct_model_span(base,uint64_t(count)*0xb4) ||
       !field(0x24+uint32_t(geo)*8,mesh_count) ||
       !field(0x28+uint32_t(geo)*8,meshes) ||
       mesh_count>4096 ||
       (mesh_count && !direct_model_span(meshes,uint64_t(mesh_count)*0x70)))
        return false;
    out={model,count,base,uint32_t(geo),meshes,mesh_count};
    return true;
}
template<class Read>
bool build_direct_model_plan(Read const &read,direct_model_identity const &key,
                             uint32_t cuts,direct_model_plan &out,
                             bool full_topology=false,
                             bool skip_invalid_mesh_slots=false) {
    out={};
    auto const count=key.count,base=key.base,meshes=key.meshes,
        mesh_count=key.mesh_count;
    auto u32=[&](uint64_t at,uint32_t &v) {
        return direct_model_span(at,4) && read(uintptr_t(at),&v,4);
    };
    direct_model_plan plan{};
    plan.geoset=key.geo;
    plan.geoset_address=key.model+0x24+key.geo*8;
    plan.node_count=count;
    std::vector<uint8_t> seen(count,0),seen_indices(count,0);
    // Explicit stack avoids recursion on malformed hierarchy pointers.
    std::vector<std::pair<uint32_t,uint32_t>> pending{{base,0}};
    auto index_of=[&](uint32_t ptr,uint32_t &index) {
        if(ptr<base || (ptr-base)%0xb4!=0)return false;
        index=(ptr-base)/0xb4;
        return index<count;
    };
    while(!pending.empty()) {
        auto const entry=pending.back();
        uint32_t const ptr=entry.first,depth=entry.second;
        pending.pop_back();
        uint32_t slot=0,id=0,mesh=0,n=0,child=0;
        if(!index_of(ptr,slot) || seen[slot] ||
           !u32(ptr+0x44,id) || id>=count || seen_indices[id] ||
           !u32(ptr+0x4c,mesh) || !u32(ptr+0x54,n) || n>count ||
           (n && !u32(ptr+0x58,child)))return false;
        seen[slot]=1;seen_indices[id]=1;
        // Native direct-draw admission remains strict. Independent
        // captures historically skip out-of-range mesh slots (e.g. an
        // authored GeoSet with fewer meshes), preserving their descendants.
        if(mesh!=0xffffffffU && mesh>=mesh_count && !skip_invalid_mesh_slots)return false;
        if(mesh<mesh_count)plan.nodes.push_back({meshes+mesh*0x70,id,depth});
        else if(full_topology)plan.nodes.push_back({0,id,depth});
        // Native root is unconditional. Only child edges consult amputations.
        std::vector<uint32_t> children;
        for(uint32_t i=0;i<n;++i) {
            uint32_t child_slot=0,child_id=0,cut=0,next=0;
            if(!index_of(child,child_slot) || !u32(child+0x44,child_id) ||
               child_id>=count ||
               (!full_topology && (!direct_model_span(cuts,uint64_t(count)*4) ||
                !u32(uint64_t(cuts)+child_id*4,cut))) ||
               !u32(child+0x5c,next))return false;
            if(!cut)children.push_back(child);
            child=next;
        }
        if(pending.size()+children.size()>count)return false;
        for(auto it=children.rbegin();it!=children.rend();++it)
            pending.emplace_back(*it,depth+1);
    }
    out=std::move(plan);
    return true;
}
template<class Read>
bool predict_direct_model_nodes(Read const &read,uint32_t rd,direct_model_plan &out) {
    out={};
    direct_model_identity key{};
    uint32_t cuts=0;
    return read_direct_model_identity(read,rd,key) && read(rd+0x28,&cuts,4) &&
           build_direct_model_plan(read,key,cuts,out);
}
// Cache a complete DFS with depth, not the first Thing's amputated view.
// Every draw uses its own current amputation flags. Reuse only while native
// model revision tracking is reliable; otherwise restrict to one frame.
class direct_model_topology_cache {
    using revision_reader=uint64_t(*)(uintptr_t,uintptr_t);
    struct entry {direct_model_identity key;direct_model_plan plan;uint64_t target=0;};
    std::unordered_map<uint32_t,entry> entries_;
    uint64_t revision_=0,frame_=0;
    bool reliable_=false;
    revision_reader target_reader_=nullptr;
public:
    void clear() {entries_.clear();revision_=frame_=0;reliable_=false;target_reader_=nullptr;}
    void prepare(uint64_t revision,uint64_t frame,bool reliable,revision_reader target_reader=nullptr) {
        if(revision_!=revision || reliable_!=reliable || target_reader_!=target_reader ||
           (!reliable && frame_!=frame))entries_.clear();
        revision_=revision;frame_=frame;reliable_=reliable;target_reader_=target_reader;
    }
    template<class Read>
    direct_model_plan const *get(Read const &read,uint32_t rd,bool &hit,
                                 bool force_lod0=false,uint32_t known_model=0,
                                 direct_model_identity *live_identity=nullptr) {
        hit=false;
        direct_model_identity key{};
        if(!read_direct_model_identity(read,rd,key,force_lod0,known_model))return nullptr;
        if(live_identity)*live_identity=key;
        uint32_t const id=key.model+0x24+key.geo*8;
        auto it=entries_.find(id);
        uint64_t const target=target_reader_?target_reader_(key.model,key.base):0U;
        if(it!=entries_.end() && it->second.key==key && it->second.target==target) {
            hit=true;return &it->second.plan;
        }
        direct_model_plan plan{};
        if(!build_direct_model_plan(read,key,0,plan,true))return nullptr;
        if(entries_.size()>=4096U)entries_.clear();
        auto &fresh=entries_[id];
        fresh={key,std::move(plan),target};
        return &fresh.plan;
    }
};
// A sampled pose covers every root-reachable active node, including meshless
// ancestors. Mesh attachments and GeoSet changes cannot change this coverage.
// The root is unconditional; amputations skip their entire subtrees.
template<class Visit>
bool visit_direct_model_nodes(direct_model_plan const &plan,
                              uint32_t const *cuts,Visit const &visit) {
    uint32_t cut_depth=0;
    for(auto const &node:plan.nodes) {
        if(cut_depth && node.depth>cut_depth)continue;
        cut_depth=0;
        if(node.depth && cuts && cuts[node.node]) {cut_depth=node.depth;continue;}
        if(!visit(node))return false;
    }
    return true;
}
// Submission remains mesh-filtered; this must not determine pose coverage.
template<class Visit>
bool visit_direct_model_meshes(direct_model_plan const &plan,
                               uint32_t const *cuts,Visit const &visit) {
    return visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
        return !node.mesh || visit(node);
    });
}
struct direct_model_modes {int32_t geo=0,light=0,tex=0;};
inline direct_model_modes predict_direct_model_modes(
    direct_model_modes thing,direct_model_modes global,
    uint32_t options,float ambient) {
    return {std::min(thing.geo,global.geo),
            (options&2U) && ambient>=1.0f ? 0 : std::min(thing.light,global.light),
            std::min(thing.tex,global.tex)};
}
}
