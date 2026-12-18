#pragma once
// Camera-independent native model/pose source for planar reflection captures.
// Read-only except for the caller-supplied engine pose-refresh callback:
// rdModel3_GetMeshMatrix refreshes a Thing's own animation cache, not rdCamera.
// No rdModel3_Draw, no native render traversal, no OpenGL.
#include "planar_reflection_things.hpp"
#include "native_3do_direct_model.hpp"
#include "precise_type3_pose_bulk.hpp"
#include "sprite_decal_geoset.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <type_traits>
#include <map>
#include <unordered_map>
#include <vector>

namespace jkgm {
    struct planar_reflection_native_node {
        uintptr_t thing=0,model=0,mesh=0;
        uint32_t geoset=0,hierarchy_index=0,occurrence=0;
        uint64_t owner=0;
        gpu_3do_matrix34 world_transform{};
    };


    struct planar_reflection_native_node_scratch {
        std::vector<uint32_t> cuts,occurrences;
        std::vector<gpu_3do_matrix34> poses;
    };

    // Immutable hierarchy relationships are shared by every Thing using the
    // same model/geoset. Native COG mutators invalidate this cache via the
    // targeted model/hierarchy revision (not the mesh-source generation).
    struct planar_reflection_model_topology {
        struct node {
            int32_t parent=-1;
            uint32_t mesh=0xffffffffU;
            uint32_t whole_occurrence=0;
        };
        uintptr_t model=0;
        uint64_t target_revision=0;
        uint32_t geo=0,count=0,hierarchy=0,meshes_count=0,meshes=0;
        std::vector<node> nodes;
        // Same verified child/sibling DFS as native rdModel3_Draw.
        // This includes meshless ancestors for amputation semantics, but
        // excludes disconnected dummy nodes even if they have a mesh slot.
        direct_model_plan draw_plan;
        size_t disconnected_mesh_nodes=0;
    };

    template<class Read>
    bool load_planar_reflection_model_topology(
        Read const &read,uintptr_t model,uint32_t geo,uint32_t count,
        uint32_t hierarchy,uint32_t meshes_count,uint32_t meshes,
        planar_reflection_model_topology &result)
    {
        using namespace mots_native_layout;
        planar_reflection_model_topology fresh{};
        fresh.model=model;fresh.geo=geo;fresh.count=count;
        fresh.hierarchy=hierarchy;fresh.meshes_count=meshes_count;
        fresh.meshes=meshes;
        fresh.nodes.resize(count);
        for(uint32_t i=0;i<count;++i) {
            uintptr_t const at=uintptr_t(hierarchy)+uintptr_t(i)*node_stride;
            uint32_t id=0,mesh=0,parent=0;
            if(!thing_node_valid_address(at,0x54U) ||
               !read(at+node_index,&id,4) ||
               !read(at+node_mesh,&mesh,4) ||
               !read(at+node_parent,&parent,4) ||
               id!=i ||
               !mots_native_detail::hierarchy_pointer_to_index(
                   parent,hierarchy,count,fresh.nodes[i].parent) ||
               fresh.nodes[i].parent==int32_t(i))
                return false;
            fresh.nodes[i].mesh=mesh;
        }
        // Retain validation of every parent chain before calling the native
        // pose accessor (it refreshes the complete joint matrix array).
        // Draw coverage/order comes from the authoritative child links,
        // not parent pointers or the order of the native node array.
        std::vector<uint8_t> state(count,0U);
        std::vector<uint32_t> chain;
        for(uint32_t i=0;i<count;++i) {
            if(state[i]==2U)continue;
            chain.clear();
            int32_t at=int32_t(i);
            while(at>=0 && state[uint32_t(at)]==0U) {
                state[uint32_t(at)]=1U;
                chain.push_back(uint32_t(at));
                at=fresh.nodes[uint32_t(at)].parent;
            }
            if(at>=0 && state[uint32_t(at)]==1U)return false;
            for(auto it=chain.rbegin();it!=chain.rend();++it)state[*it]=2U;
        }
        direct_model_identity const key{uint32_t(model),count,hierarchy,geo,meshes,meshes_count};
        if(!build_direct_model_plan(read,key,0U,fresh.draw_plan,
                                    true,true))return false;
        // No-amputation fast path: fixed ordinals in actual native DRAW
        // order. Meshless reachable joints stay in the plan so cuts can
        // prune entire branches without evaluating every parent chain.
        std::vector<uint32_t> occurrence(meshes_count,0U);
        for(auto const &node:fresh.nodes)
            if(node.mesh<meshes_count)++fresh.disconnected_mesh_nodes;
        for(auto const &draw:fresh.draw_plan.nodes) {
            if(draw.node>=count)return false;
            auto &node=fresh.nodes[draw.node];
            uint64_t const expected=node.mesh<meshes_count
                ?uint64_t(meshes)+uint64_t(node.mesh)*0x70U:0U;
            if(draw.mesh!=expected)return false;
            if(draw.mesh) {
                node.whole_occurrence=++occurrence[node.mesh];
                --fresh.disconnected_mesh_nodes;
            }
        }
        result=std::move(fresh);
        return true;
    }

    // Frame-local provenance for a complete, uncut baked main-view Thing.
    // The renderer advances the serial when it consumes the main snapshot.
    // No pointer from this registry may be used across a second frame.
    struct reflection_baked_frame_stamp {
        uint64_t frame=0,owner=0;
        uint32_t model=0,geoset=0,node_count=0;
        std::array<uint64_t,3> revisions{};
        bool matches(uint64_t capture_frame,uint64_t live_owner,
                     uint32_t live_model,direct_model_plan const &plan,
                     std::array<uint64_t,3> const &live_revisions) const {
            return frame && capture_frame && frame==capture_frame-1U &&
                owner && owner==live_owner && model==live_model &&
                geoset==plan.geoset && node_count==plan.node_count &&
                revisions==live_revisions;
        }
    };

    // Both capture and baked sources now use native root-reachable DFS.
    // Keep the exact coverage/order proof to catch stale or incompatible
    // sources; disconnected dummy nodes are never part of the draw sequence.
    enum class reflection_baked_outcome : uint8_t {
        compatible, owner_flags, decal, owner_state, frozen, faded,
        direct_topology, cuts_unreadable, amputated, puppet, model_unsettled,
        native_identity, native_topology, topology_identity, mesh_coverage,
        mesh_mapping, draw_order, mesh_source_unverified, whole_source_missing,
        nonplanar_one_sided, material_unready, transform_invalid,
        hit_single, hit_merged, count
    };

    inline char const *reflection_baked_outcome_name(reflection_baked_outcome reason) {
        using r=reflection_baked_outcome;
        switch(reason) {
        case r::compatible:return "compatible";
        case r::owner_flags:return "owner_flags";
        case r::decal:return "decal";
        case r::owner_state:return "owner_state";
        case r::frozen:return "frozen";
        case r::faded:return "faded";
        case r::direct_topology:return "direct_topology";
        case r::cuts_unreadable:return "cuts_unreadable";
        case r::amputated:return "amputated";
        case r::puppet:return "puppet";
        case r::model_unsettled:return "model_unsettled";
        case r::native_identity:return "native_identity";
        case r::native_topology:return "native_topology";
        case r::topology_identity:return "topology_identity";
        case r::mesh_coverage:return "mesh_coverage";
        case r::mesh_mapping:return "mesh_mapping";
        case r::draw_order:return "draw_order";
        case r::mesh_source_unverified:return "mesh_source_unverified";
        case r::whole_source_missing:return "whole_source_missing";
        case r::nonplanar_one_sided:return "nonplanar_one_sided";
        case r::material_unready:return "material_unready";
        case r::transform_invalid:return "transform_invalid";
        case r::hit_single:return "hit_single";
        case r::hit_merged:return "hit_merged";
        default:return "unknown";
        }
    }

    inline reflection_baked_outcome reflection_baked_topology_outcome(
        direct_model_plan const &plan,
        planar_reflection_model_topology const &topology)
    {
        using r=reflection_baked_outcome;
        auto const &capture=topology.draw_plan;
        if(plan.geoset!=topology.geo || plan.node_count!=topology.count ||
           capture.geoset!=topology.geo || capture.node_count!=topology.count ||
           topology.nodes.size()!=topology.count)return r::topology_identity;
        auto it=plan.nodes.begin();
        bool matches=true;
        for(auto const &draw:capture.nodes) {
            if(!draw.mesh)continue;
            while(it!=plan.nodes.end() && !it->mesh)++it;
            if(it==plan.nodes.end() || it->node!=draw.node || it->mesh!=draw.mesh) {
                matches=false;break;
            }
            ++it;
        }
        while(it!=plan.nodes.end() && !it->mesh)++it;
        if(matches && it==plan.nodes.end())return r::compatible;

        // Only failed source proofs need the extra classification.
        std::vector<uint32_t> mesh_by_node(topology.count,0U),capture_by_node(topology.count,0U);
        for(auto const &node:plan.nodes) {
            if(!node.mesh)continue;
            if(node.node>=topology.count || mesh_by_node[node.node])return r::mesh_mapping;
            mesh_by_node[node.node]=node.mesh;
        }
        for(auto const &node:capture.nodes) {
            if(!node.mesh)continue;
            if(node.node>=topology.count || capture_by_node[node.node])return r::mesh_mapping;
            capture_by_node[node.node]=node.mesh;
        }
        for(uint32_t i=0;i<topology.count;++i) {
            if(bool(capture_by_node[i])!=bool(mesh_by_node[i]))return r::mesh_coverage;
            if(capture_by_node[i]!=mesh_by_node[i])return r::mesh_mapping;
        }
        return r::draw_order;
    }

    inline bool reflection_baked_topology_matches(
        direct_model_plan const &plan,planar_reflection_model_topology const &topology) {
        return reflection_baked_topology_outcome(plan,topology)==reflection_baked_outcome::compatible;
    }

    inline bool reflection_baked_deterministic_rejection(reflection_baked_outcome reason) {
        using r=reflection_baked_outcome;
        return reason==r::topology_identity || reason==r::mesh_coverage ||
               reason==r::mesh_mapping || reason==r::draw_order ||
               reason==r::nonplanar_one_sided;
    }

    // Capture-local exact proof memo. The caller clears this on source,
    // material, topology or pose-revision events. Never remember transient
    // reads, missing or unwarmed mesh/source caches, MAT residency, or any
    // per-Thing failure: ordinary acquisition can change their availability.
    template<class Source>
    class reflection_baked_source_memo {
    public:
        struct proof {
            Source *source=nullptr;
            reflection_baked_outcome outcome=reflection_baked_outcome::compatible;
            direct_model_plan plan;
        };
    private:
        std::map<std::vector<uint64_t>,proof> entries_;
        static bool same_plan(direct_model_plan const &a,direct_model_plan const &b) {
            return a.geoset==b.geoset && a.geoset_address==b.geoset_address &&
                   a.node_count==b.node_count && a.nodes.size()==b.nodes.size() &&
                   std::equal(a.nodes.begin(),a.nodes.end(),b.nodes.begin(),
                       [](direct_model_node const &x,direct_model_node const &y) {
                           return x.mesh==y.mesh && x.node==y.node && x.depth==y.depth;
                       });
        }
    public:
        void clear() {entries_.clear();}
        proof const *find(std::vector<uint64_t> const &key,direct_model_plan const &plan) const {
            auto const it=entries_.find(key);
            return it!=entries_.end() && same_plan(it->second.plan,plan)?&it->second:nullptr;
        }
        void remember(std::vector<uint64_t> const &key,direct_model_plan const &plan,
                      Source *source,reflection_baked_outcome outcome) {
            if(source?outcome!=reflection_baked_outcome::compatible:
                      !reflection_baked_deterministic_rejection(outcome))return;
            if(entries_.size()<512U || entries_.find(key)!=entries_.end())
                entries_[key]={source,outcome,plan};
        }
    };

    class planar_reflection_model_topology_cache {
        struct model_key {
            uintptr_t model=0;
            uint32_t geo=0;
            bool operator==(model_key const &other) const {
                return model==other.model && geo==other.geo;
            }
        };
        struct model_key_hash {
            size_t operator()(model_key const &key) const {
                return std::hash<uintptr_t>{}(key.model) ^
                    (std::hash<uint32_t>{}(key.geo)+size_t(0x9e3779b9U));
            }
        };
        std::unordered_map<model_key,planar_reflection_model_topology,
            model_key_hash> entries_;
        uintptr_t world_=0;
        uint64_t revision_=0,frame_=0;
        bool reliable_=false;
        using revision_reader=uint64_t(*)(uintptr_t,uintptr_t);
        revision_reader target_reader_=nullptr;
    public:
        void clear() {
            entries_.clear();
            world_=0;revision_=0;frame_=0;reliable_=false;target_reader_=nullptr;
        }
        void prepare(uintptr_t world,uint64_t revision,
                     bool reliable,uint64_t frame,revision_reader target_reader=nullptr) {
            // Without the complete COG mutation hooks, at most reuse
            // topology within a single rendering frame.
            if(world_!=world || revision_!=revision ||
               reliable_!=reliable || target_reader_!=target_reader || (!reliable && frame_!=frame))
                entries_.clear();
            world_=world;revision_=revision;frame_=frame;
            reliable_=reliable;target_reader_=target_reader;
        }
        template<class Read>
        bool get(Read const &read,uintptr_t model,uint32_t geo,
                 uint32_t count,uint32_t hierarchy,
                 uint32_t meshes_count,uint32_t meshes,
                 planar_reflection_model_topology const *&result) {
            result=nullptr;
            model_key const key{model,geo};
            auto found=entries_.find(key);
            uint64_t const target=target_reader_?target_reader_(model,hierarchy):0U;
            if(found!=entries_.end()) {
                auto const &entry=found->second;
                if(entry.count==count && entry.hierarchy==hierarchy &&
                   entry.meshes_count==meshes_count && entry.meshes==meshes && entry.target_revision==target) {
                    result=&entry;
                    return true;
                }
                entries_.erase(found);
            }
            planar_reflection_model_topology fresh{};
            if(!load_planar_reflection_model_topology(
                read,model,geo,count,hierarchy,meshes_count,meshes,fresh))
                return false;
            // Bound memory without flushing all hot models when a large
            // cloned-model city exceeds the cache capacity.
            if(entries_.size()>=4096U)entries_.erase(entries_.begin());
            fresh.target_revision=target;
            result=&entries_.emplace(key,std::move(fresh)).first->second;
            return true;
        }
    };

    // Merge the immutable source-slot order with the capture's live root
    // traversal. Active *drawable* coverage must match, not merely the
    // main camera's visible slot list. A genuinely empty native mesh has
    // no draw and needs no sampled joint. Never partially reuse a pose.
    template<class Joint,class Empty>
    bool reflection_copy_articulated_pose(direct_model_plan const &plan,
        uint32_t const *cuts,std::vector<uint32_t> const &native_nodes,
        std::vector<uint8_t> const &active,Joint const &joint,Empty const &empty,
        gpu_3do_matrix34 const &root,std::vector<gpu_3do_matrix34> &poses,
        size_t &copied) {
        copied=0;
        if(!plan.node_count || native_nodes.empty() ||
           native_nodes.size()!=active.size() ||
           std::any_of(active.begin(),active.end(),[](uint8_t bit){return bit>1U;}))
            return false;
        poses.resize(plan.node_count);
        size_t slot=0;
        auto advance=[&] {
            while(slot<active.size() && !active[slot])++slot;
        };
        advance();
        size_t count=0;
        bool const complete=visit_direct_model_meshes(plan,cuts,
            [&](direct_model_node const &draw) {
                if(draw.node>=poses.size())return false;
                if(slot<native_nodes.size() && native_nodes[slot]==draw.node) {
                    auto matrix=joint(slot);
                    if(!gpu_3do_matrix_finite(matrix))return false;
                    poses[draw.node]=matrix;
                    ++count;++slot;advance();
                    return true;
                }
                // The source omits empty meshes, but the ordinary capture
                // still visits them before filtering. Supply an unused
                // finite matrix only when their live header proves empty.
                if(!empty(draw.mesh))return false;
                poses[draw.node]=root;
                return true;
            });
        if(!complete || slot!=native_nodes.size() || !count)return false;
        copied=count;return true;
    }

    // Source pointer and signature are rechecked after discovery: the game
    // can recycle a Thing or switch its model/GeoSet before capture.
    // Failed reads and invalid parent trees never emit partial geometry.
    template<class Read,class Refresh,class SharedPose=std::nullptr_t>
    bool collect_planar_reflection_native_nodes(
        Read const &read,planar_reflection_model_thing const &source,
        Refresh const &refresh,std::vector<planar_reflection_native_node> &out,
        bool source_geoset_zero=false,
        planar_reflection_model_topology_cache *topology_cache=nullptr,
        planar_reflection_native_node_scratch *scratch=nullptr,
        size_t *disconnected_mesh_nodes=nullptr,
        SharedPose const &shared_pose=nullptr)
    {
        out.clear();
        if(disconnected_mesh_nodes)*disconnected_mesh_nodes=0;
        using namespace mots_native_layout;
        if(!thing_node_valid_address(source.thing,0x10cU) ||
           !thing_node_valid_address(source.model,0x5cU) ||
           !validate_native_thing_node_accessor(read))
            return false;
        thing_node_native_input current{};
        if(!resolve_native_thing_node(read,source.thing,0,current) ||
           source.model==0U)return false;

        uint32_t signature=0,linked_model=0,linked_owner=0;
        if(!read(source.thing+0x74U,&signature,4) ||
           !read(current.rd_thing+4U,&linked_model,4) ||
           !read(current.rd_thing+0x44U,&linked_owner,4) ||
           signature!=source.signature ||
           linked_model!=source.model ||
           linked_owner!=source.thing)return false;

        uint32_t count=0,hierarchy=0,meshes_count=0,meshes=0,amputations=0;
        if(!read(source.model+model_num_nodes,&count,4) ||
           !read(source.model+model_hierarchy,&hierarchy,4) ||
           count==0U || count>max_nodes ||
           !thing_node_valid_address(hierarchy,node_stride) ||
           !read(current.rd_thing+rd_amputations,&amputations,4))
            return false;
        // Normal JK LOD is mutable; auto GPU LOD starts at GeoSet 0.
        uint32_t const geo=source_geoset_zero ? 0U :
            read_sprite_decal_active_geoset(
                read,current.rd_thing,source.model);
        if(geo==0xffffffffU ||
           !read(source.model+model_geosets+
                 uintptr_t(geo)*geoset_stride,&meshes_count,4) ||
           !read(source.model+model_geosets+
                 uintptr_t(geo)*geoset_stride+4,&meshes,4) ||
           meshes_count>max_meshes ||
           (meshes_count && !thing_node_valid_address(meshes,mesh_stride)))
            return false;

        planar_reflection_model_topology fresh{};
        planar_reflection_model_topology const *topology=nullptr;
        if(topology_cache) {
            if(!topology_cache->get(read,source.model,geo,count,hierarchy,
                                    meshes_count,meshes,topology))
                return false;
        } else {
            if(!load_planar_reflection_model_topology(
                read,source.model,geo,count,hierarchy,
                meshes_count,meshes,fresh))
                return false;
            topology=&fresh;
        }

        // Amputations are live per-Thing state. Reuse the native DFS cut
        // visitor: root is unconditional and a cut prunes its descendants.
        // No separate per-Thing active-node array or full parent walk.
        std::vector<uint32_t> local_cuts;
        auto &cut=scratch?scratch->cuts:local_cuts;
        if(amputations) {
            cut.resize(count);
            if(scratch) {
                size_t const bytes=size_t(count)*sizeof(uint32_t);
                if(!thing_node_valid_address(amputations,bytes) ||
                   !read(amputations,cut.data(),bytes))return false;
            } else for(uint32_t i=0;i<count;++i) {
                uintptr_t const at=uintptr_t(amputations)+uintptr_t(i)*4U;
                if(!thing_node_valid_address(at,4U) ||
                   !read(at,&cut[i],4U))return false;
            }
        }

        // Reuse a complete validated main-view drawable pose when
        // available. Otherwise refresh/read the entire native array.
        std::vector<gpu_3do_matrix34> local_poses;
        auto &poses=scratch?scratch->poses:local_poses;
        bool reused=false;
        if constexpr(!std::is_same_v<SharedPose,std::nullptr_t>)
            reused=shared_pose(current,*topology,amputations?cut.data():nullptr,poses);
        if(!reused && !precise_type3_read_pose_batch(
               read,current.rd_thing,count,
               [&](gpu_3do_matrix34 &first)->bool {
                   return refresh(current.rd_thing,current.world_placement,
                                  first);
               },poses))
            return false;
        std::vector<uint32_t> local_occurrences;
        auto &occurrences=scratch?scratch->occurrences:local_occurrences;
        if(amputations)occurrences.assign(meshes_count,0U);
        std::vector<planar_reflection_native_node> local_found;
        auto &found=scratch?out:local_found;
        found.reserve(topology->draw_plan.nodes.size());
        bool const complete=visit_direct_model_meshes(topology->draw_plan,
            amputations?cut.data():nullptr,[&](direct_model_node const &draw) {
                uint32_t const i=draw.node;
                auto const &node=topology->nodes[i];
                if(!gpu_3do_matrix_finite(poses[i]) ||
                   !thing_node_valid_address(draw.mesh,sizeof(uint32_t)))return false;
                planar_reflection_native_node entry{};
                entry.thing=source.thing;
                entry.model=source.model;
                entry.mesh=draw.mesh;
                entry.geoset=geo;
                entry.hierarchy_index=i;
                entry.occurrence=amputations
                    ?++occurrences[node.mesh]:node.whole_occurrence;
                entry.owner=(uint64_t(uint32_t(source.thing))<<32)|
                             source.signature;
                entry.world_transform=poses[i];
                found.push_back(entry);
                return true;
            });
        if(!complete) {out.clear();return false;}
        if(!scratch)out=std::move(found);
        if(disconnected_mesh_nodes)*disconnected_mesh_nodes=topology->disconnected_mesh_nodes;
        return true;
    }

} // namespace jkgm
