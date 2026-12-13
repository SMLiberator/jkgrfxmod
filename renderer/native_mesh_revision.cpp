#include "native_mesh_revision.hpp"
#include "articulated_pose_targets.hpp"
#include <unordered_map>
#include <chrono>

#include "base/log.hpp"
#include <array>
#include <cstddef>
#include <cstring>

// The user's JK.dll exposes mesh/material mutations through registered
// COG verbs. Wrap the verb *registration*, not DLL machine-code offsets:
// this preserves original arguments/results and detects modifications
// immediately after the verb handler returns.
namespace mesh_revision {
    constexpr std::array<char const *,mutator_count> names{{
        "setmodelmesh","clonemodel","changemodelmaterial",
        "replacemodelmaterial","appendthingmaterial","appendmodelmaterial",
        "appendthingemptymesh","appendmodelemptymesh","appendmodelnode",
        "replacemodelmeshmaterial","clearmodel","clearmodelmesh",
        "overwritemodel","reloadmodel","setmodelnodemesh","swapmodelmesh"
    }};
    std::array<handler,mutator_count> originals{};
    registrar original_registrar=nullptr;
    uint32_t registered_mask=0U;
    uint64_t generation=1U; // still invalidates precise Type-3 collision caches
    uint64_t source_generation=1U,global_source_generation=1U;
    uint64_t material_generation=1U;
    uint64_t global_material_generation=1U; // unresolved edits only
    uint64_t topology_generation=1U,global_topology_generation=1U;
    std::unordered_map<uintptr_t,uint64_t> topology_by_model,topology_by_hierarchy;
    std::unordered_map<uintptr_t,uint64_t> material_by_faces,source_by_faces;
    uintptr_t verified_dll_base=0;
    uint32_t verified_mask=0;
    mesh_target_stats mesh_stats{};
    bool complete=false;
    bool observe_pose_verbs=false;
    // Register only explicit transform setters; mesh setters retain their
    // original source policy. Names other than PYR are optional: report
    // which exist in this JK.dll build rather than assuming coverage.
    constexpr std::array<char const *,9> pose_names{{
        "setmodelnodepyr","setmodelnodepos","setmodelnodeposition",
        "setmodelnoderot","setmodelnoderotation","setmodelnodepivot",
        "setmodelnodescale","setmodelnodeorientation","setmodelnoderluvecs"
    }};
    std::array<handler,9> pose_originals{};
    pose_reader target_reader=nullptr;
    struct target_entry {
        uint32_t hierarchy=0;
        pose_target_revision state{};
    };
    std::unordered_map<uint32_t,target_entry> pose_targets_by_model;
    pose_target_stats target_stats{};
    uint64_t target_serial=0;
    uint32_t pose_mask=0;
    uint64_t pose_generation=0,pose_pyr_generation=0;
    uint64_t pose_uncertainty=1;
    bool unclassified_pose_verb=false;
    template<size_t I>
    void __cdecl invoke_pose(void *ctx) {
        using namespace jkgm::pose_targets;
        // The standard setter signature is model,node,vector. For RLU
        // capture plausible 3..6-argument forms before the call, choose
        // only the one confirmed by the consumed native stack depth.
        // No stack writes, native helper calls or argument substitution.
        auto const address=reinterpret_cast<uintptr_t>(ctx);
        uint32_t before_depth=0,after_depth=0;
        std::array<node_snapshot,4> candidates{};
        std::array<bool,4> captured{};
        bool const stack_ok=target_reader && depth(target_reader,address,before_depth);
        if(stack_ok) {
            for(unsigned argc=3;argc<=(I==8?6U:3U);++argc)
                captured[argc-3]=capture_arguments(target_reader,address,before_depth,
                                                    argc,candidates[argc-3]);
        }
        pose_originals[I](ctx);
        ++pose_generation;
        if(I==0)++pose_pyr_generation;
        auto &p=target_stats;
        ++p.calls;++p.verb_calls[I];
        if(!stack_ok || !depth(target_reader,address,after_depth) ||
           before_depth<after_depth) {++p.stack_rejects;++pose_uncertainty;return;}
        unsigned const argc=before_depth-after_depth;
        if(I==8 && argc<32U)p.rlu_argc_mask|=uint32_t(1U<<argc);
        if(argc<3U || argc>(I==8?6U:3U)) {++p.stack_rejects;++pose_uncertainty;return;}
        if(!captured[argc-3]) {++p.target_rejects;++pose_uncertainty;return;}
        auto const &before=candidates[argc-3];
        node_snapshot after{};
        if(!recapture(target_reader,before,after)) {++p.after_rejects;++pose_uncertainty;return;}
        ++p.resolved;++p.verb_resolved[I];
        if(before.transform==after.transform) {++p.unchanged;return;}
        ++p.changed;++p.verb_changed[I];
        auto it=pose_targets_by_model.find(before.model);
        if(it==pose_targets_by_model.end()) {
            if(pose_targets_by_model.size()>=8192U) {++p.capacity_rejects;++pose_uncertainty;return;}
            it=pose_targets_by_model.emplace(before.model,target_entry{}).first;
        }
        auto &entry=it->second;
        if(entry.hierarchy!=before.base) {entry={};entry.hierarchy=before.base;}
        entry.state.revision=++target_serial;
        ++entry.state.changes;
        entry.state.last_change_ms=uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    constexpr std::array<handler,9> pose_wrappers{{
        invoke_pose<0>,invoke_pose<1>,invoke_pose<2>,invoke_pose<3>,
        invoke_pose<4>,invoke_pose<5>,invoke_pose<6>,invoke_pose<7>,invoke_pose<8>
    }};
    pose_target_revision targeted_pose(uint32_t model,uint32_t hierarchy) {
        auto const it=pose_targets_by_model.find(model);
        return it!=pose_targets_by_model.end() && it->second.hierarchy==hierarchy?
            it->second.state:pose_target_revision{};
    }
    pose_target_stats take_pose_target_stats() {
        auto const result=target_stats;target_stats={};return result;
    }
    size_t pose_target_count() {return pose_targets_by_model.size();}
    void clear_pose_targets() {
        pose_targets_by_model.clear();target_stats={};++pose_uncertainty;
        material_by_faces.clear();global_material_generation=++material_generation;
        source_by_faces.clear();global_source_generation=++source_generation;
        topology_by_model.clear();topology_by_hierarchy.clear();
        mesh_stats={};global_topology_generation=++topology_generation;
    }

    // Whole-handler fingerprints from supplied JK(4).dll, with PE HIGHLOW
    // relocations normalized back to its preferred base 0x10000000.
    struct handler_signature {
        uint32_t entry,body,bytes,hash;
        std::array<uint16_t,6> reloc{};
        uint8_t reloc_count=0;
    };
    constexpr std::array<handler_signature,mutator_count> signatures{{
        {0x45f9b,0x4e8a0,0x200,0xac1790e2,{{0x1f,0x30,0x49,0x62,0x7b,0x1d0}},6},
        {0x45d34,0x4e870,0x30,0x65e22eed},
        {0x45280,0x4e7b0,0xc0,0x49e917bd,{{0x26,0x3f,0x58}},3},
        {0x48ff0,0x48ff0,0x67,0x144e8df4},
        {0x491b0,0x491b0,0x70,0x4574c761},
        {0x49220,0x49220,0x7b,0xc1fc35ac},
        {0x492a0,0x492a0,0x60,0x2fa7385f},
        {0x49300,0x49300,0x9c,0x2106dbce},
        {0x493a0,0x493a0,0x2b0,0xfb767108},
        {0x49720,0x49720,0xff,0x31dcd9bf},
        {0x49820,0x49820,0x2f,0xfa55cb3e},
        {0x49850,0x49850,0x5b,0xe9b671e9},
        {0x498b0,0x498b0,0x47,0xa6e46278},
        {0x49900,0x49900,0x54,0xa8685657},
        {0x48630,0x48630,0x53,0xfb6d199a},
        {0x483a0,0x483a0,0x1b8,0xb16e5004}
    }};
    bool verified_handler(size_t i,handler fn) {
        if(!target_reader || !verified_dll_base)return false;
        auto const &s=signatures[i];
        auto const at=reinterpret_cast<uintptr_t>(fn);
        if(at!=verified_dll_base+s.entry && at!=verified_dll_base+s.body)return false;
        if(at!=verified_dll_base+s.body) {
            std::array<uint8_t,5> thunk{};
            int32_t displacement=0;
            if(!target_reader(at,thunk.data(),thunk.size()) || thunk[0]!=0xe9)return false;
            std::memcpy(&displacement,thunk.data()+1,4);
            if(uint32_t(at+5U+displacement)!=uint32_t(verified_dll_base+s.body))return false;
        }
        std::array<uint8_t,0x300> body{};
        if(s.bytes>body.size() || !target_reader(verified_dll_base+s.body,body.data(),s.bytes))
            return false;
        uint32_t const delta=uint32_t(verified_dll_base)-0x10000000U;
        for(unsigned k=0;k<s.reloc_count;++k) {
            auto const offset=s.reloc[k];uint32_t word=0;
            if(offset+4U>s.bytes)return false;
            std::memcpy(&word,body.data()+offset,4);word-=delta;
            std::memcpy(body.data()+offset,&word,4);
        }
        uint32_t hash=2166136261U;
        for(unsigned k=0;k<s.bytes;++k)hash=(hash^body[k])*16777619U;
        return hash==s.hash;
    }
    void mark_allocations(std::unordered_map<uintptr_t,uint64_t> &map,
                          uint64_t &global,uint64_t serial,
                          std::vector<uint32_t> const &before,
                          std::vector<uint32_t> const &after) {
        if(map.size()+before.size()+after.size()>65536U) {
            map.clear();global=serial;++mesh_stats.capacity_resets;
        }
        for(auto key:before)if(key)map[key]=serial;
        for(auto key:after)if(key)map[key]=serial;
    }
    void mark_topology(jkgm::pose_targets::material_model_target const &before,
                       jkgm::pose_targets::material_model_target const &after) {
        uint64_t const serial=++topology_generation;
        if(topology_by_model.size()+topology_by_hierarchy.size()>32768U) {
            topology_by_model.clear();topology_by_hierarchy.clear();
            global_topology_generation=serial;++mesh_stats.capacity_resets;
        }
        topology_by_model[before.model]=serial;
        if(before.hierarchy)topology_by_hierarchy[before.hierarchy]=serial;
        if(after.hierarchy)topology_by_hierarchy[after.hierarchy]=serial;
        ++mesh_stats.targeted_topology;
    }
    template<size_t I>
    void __cdecl invoke(void *ctx)
    {
        using namespace jkgm::pose_targets;
        constexpr unsigned effect=source_effect_for(I);
        constexpr bool material=(effect&source_materials)!=0;
        constexpr bool source=(effect&source_full)!=0;
        constexpr bool topology=I==8U || I==10U || I==12U || I==13U || I==14U;
        constexpr bool header_only=I==0U || I==1U || I==4U || I==5U ||
            I==6U || I==7U || I==11U || I==15U;
        constexpr unsigned argc=I==0U||I==9U?4U:
            I==2U||I==3U||I==14U?3U:I==11U||I==12U?2U:I==8U?9U:1U;
        constexpr unsigned returns=I==8U?1U:0U;
        constexpr bool selector=I==0U||I==9U||I==11U;
        material_model_target before{},after{};
        uint32_t before_depth=0,after_depth=0;
        auto const address=reinterpret_cast<uintptr_t>(ctx);
        bool captured=false;
        if constexpr(material||source||topology) {
            captured=(verified_mask&(1U<<I)) && depth(target_reader,address,before_depth) &&
                capture_mesh_mutation(target_reader,address,before_depth,argc,selector,before);
        }
        originals[I](ctx);
        ++mesh_stats.calls[I];++generation; // collision unchanged
        bool resolved=false;
        if constexpr(material||source||topology) {
            resolved=captured && depth(target_reader,address,after_depth) &&
                before_depth+returns==after_depth+argc &&
                capture_material_model(target_reader,before.id,before.slot,after,before.model);
            if constexpr(material)resolved=resolved && before.faces==after.faces;
        }
        if constexpr(material) {
            uint64_t const serial=++material_generation;
            if(resolved) {
                mark_allocations(material_by_faces,global_material_generation,serial,before.faces,after.faces);
                ++mesh_stats.targeted_material;mesh_stats.face_arrays+=after.faces.size();
            } else {
                global_material_generation=serial;++mesh_stats.unknown_material;
            }
        }
        if constexpr(source) {
            uint64_t const serial=++source_generation;
            if(resolved) {
                mark_allocations(source_by_faces,global_source_generation,serial,before.faces,after.faces);
                ++mesh_stats.targeted_source;
            } else {global_source_generation=serial;++mesh_stats.unknown_source;}
        }
        if constexpr(topology) {
            if(resolved)mark_topology(before,after);
            else {global_topology_generation=++topology_generation;++mesh_stats.unknown_topology;}
        } else if constexpr(header_only) {
            // Verified clone, append, slot replacement/swap operations
            // leave existing hierarchy links unchanged. Both topology
            // caches still compare the live mesh base/count on each get.
            if(verified_mask&(1U<<I))++mesh_stats.header_only;
            else {global_topology_generation=++topology_generation;++mesh_stats.unknown_topology;}
        }
    }
    constexpr std::array<handler,mutator_count> wrappers{{
        invoke<0>,invoke<1>,invoke<2>,invoke<3>,
        invoke<4>,invoke<5>,invoke<6>,invoke<7>,
        invoke<8>,invoke<9>,invoke<10>,invoke<11>,
        invoke<12>,invoke<13>,invoke<14>,invoke<15>
    }};

    void __cdecl register_mutator(void *ctx,handler fn,char const *name)
    {
        if(fn && name) {
            if(observe_pose_verbs) {
                for(size_t i=0;i<pose_names.size();++i) {
                    if(std::strcmp(name,pose_names[i])==0) {
                        pose_originals[i]=fn;
                        pose_mask|=uint32_t(1U<<i);
                        original_registrar(ctx,pose_wrappers[i],name);
                        LOG_INFO("ARTICULATED pose verb observed: ",name);
                        return;
                    }
                }
                if(std::strncmp(name,"setmodelnode",12)==0 &&
                   std::strcmp(name,"setmodelnodemesh")!=0) {
                    unclassified_pose_verb=true;
                    LOG_INFO("ARTICULATED pose verb unclassified: ",name);
                }
            }
            for(size_t i=0;i<mutator_count;++i) {
                if(std::strcmp(name,names[i])==0) {
                    originals[i]=fn;
                    registered_mask|=uint32_t(1U<<i);
                    if(verified_handler(i,fn))verified_mask|=uint32_t(1U<<i);
                    original_registrar(ctx,wrappers[i],name);
                    return;
                }
            }
        }
        original_registrar(ctx,fn,name);
    }

    void begin(registrar fn,bool observe_pose,pose_reader read,uintptr_t dll_base)
    {
        observe_pose_verbs=observe_pose;
        target_reader=read;verified_dll_base=dll_base;verified_mask=0;
        pose_mask=0;pose_originals.fill(nullptr);
        unclassified_pose_verb=false;++pose_uncertainty;
        material_by_faces.clear();global_material_generation=++material_generation;
        source_by_faces.clear();global_source_generation=++source_generation;
        topology_by_model.clear();topology_by_hierarchy.clear();
        global_topology_generation=++topology_generation;mesh_stats={};
        original_registrar=fn;
        registered_mask=0U;
        originals.fill(nullptr);
        complete=false;
    }
    void finish()
    {
        complete=registered_mask==((1U<<mutator_count)-1U);
        if(observe_pose_verbs)
            LOG_INFO("ARTICULATED pose verb registration mask=",pose_mask,
                     " targeted_decoder=",target_reader!=nullptr,
                     " NOTE=read_only_stack_and_node_snapshot;no_argument_or_result_changes");
        if(complete) {
            LOG_INFO("GPU 3DO revision tracking: ",mutator_count,
                     " JK.dll model COG verbs wrapped; verified_mask=",verified_mask,
                     " NOTE=targeted_material_source_topology;unresolved_only_global;collision_global");
        } else {
            LOG_WARNING("GPU 3DO revision tracking unavailable: missing JK.dll "
                        "mesh/material verb registrations; full hashing retained");
        }
    }
    uint64_t pose_events() {return pose_generation;}
    uint64_t pose_pyr_events() {return pose_pyr_generation;}
    uint32_t pose_registered_mask() {return pose_mask;}
    bool pose_tracking_ready() {
        return complete && target_reader && !unclassified_pose_verb &&
            (pose_mask&291U)==291U; // PYR, POS, pivot, RLU
    }
    uint64_t pose_uncertainty_epoch() {return pose_uncertainty;}
    bool active() {return complete;}
    uint64_t current() {return generation;}
    uint64_t source_events() {return source_generation;}
    uint64_t source_current(uintptr_t faces) {
        auto const it=source_by_faces.find(faces);
        return it==source_by_faces.end()?global_source_generation:
            (std::max)(global_source_generation,it->second);
    }
    uint64_t material_events() {return material_generation;}
    uint64_t material_current(uintptr_t faces) {
        auto const it=material_by_faces.find(faces);
        return it==material_by_faces.end()?global_material_generation:
            (std::max)(global_material_generation,it->second);
    }
    uint64_t topology_current() {return global_topology_generation;}
    uint64_t topology_target(uintptr_t model,uintptr_t hierarchy) {
        uint64_t result=global_topology_generation;
        auto const m=topology_by_model.find(model);
        if(m!=topology_by_model.end())result=(std::max)(result,m->second);
        auto const h=topology_by_hierarchy.find(hierarchy);
        if(h!=topology_by_hierarchy.end())result=(std::max)(result,h->second);
        return result;
    }
    mesh_target_stats take_mesh_target_stats() {
        auto result=mesh_stats;
        result.retained_faces=material_by_faces.size();
        result.retained_sources=source_by_faces.size();result.verified_mask=verified_mask;
        result.retained_topologies=topology_by_model.size()+topology_by_hierarchy.size();
        mesh_stats={};
        return result;
    }
}
