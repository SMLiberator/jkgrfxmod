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
    uint64_t source_generation=1U; // lazy full-source validation
    uint64_t material_generation=1U;
    uint64_t global_material_generation=1U; // unresolved edits only
    uint64_t topology_generation=1U;
    std::unordered_map<uintptr_t,uint64_t> material_by_faces;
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
        mesh_stats={};++topology_generation;
    }

    template<size_t I>
    void __cdecl invoke(void *ctx)
    {
        // Call the original JK.dll COG handler exactly once, without
        // touching the interpreter's stack or its returned result.
        using namespace jkgm::pose_targets;
        material_model_target before{};
        uint32_t before_depth=0;
        bool captured=false;
        if constexpr(I==9U) {
            captured=target_reader &&
                depth(target_reader,reinterpret_cast<uintptr_t>(ctx),before_depth) &&
                capture_replace_mesh_material(target_reader,
                    reinterpret_cast<uintptr_t>(ctx),before_depth,before);
        }
        originals[I](ctx);
        ++mesh_stats.calls[I];
        ++generation; // unchanged collision policy
        constexpr unsigned effect=source_effect_for(I);
        if(!(effect&source_materials))++topology_generation;
        if(effect&source_full)++source_generation;
        if(effect&source_materials) {
            uint64_t const revision=++material_generation;
            if constexpr(I==9U) {
                material_model_target after{};
                uint32_t after_depth=0;
                if(captured && depth(target_reader,reinterpret_cast<uintptr_t>(ctx),after_depth) &&
                   before_depth==after_depth+4U &&
                   capture_material_model(target_reader,before.id,before.slot,after) &&
                   before.model==after.model && before.faces==after.faces) {
                    if(material_by_faces.size()+after.faces.size()>65536U) {
                        material_by_faces.clear();
                        global_material_generation=revision;
                        ++mesh_stats.capacity_resets;
                    }
                    for(auto faces:after.faces)material_by_faces[faces]=revision;
                    ++mesh_stats.targeted_material;
                    mesh_stats.face_arrays+=after.faces.size();
                    return;
                }
            }
            // Unknown handler signatures and rejected target decodes must
            // retain material validation until they can be identified safely.
            global_material_generation=revision;
            ++mesh_stats.unknown_material;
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
                    original_registrar(ctx,wrappers[i],name);
                    return;
                }
            }
        }
        original_registrar(ctx,fn,name);
    }

    void begin(registrar fn,bool observe_pose,pose_reader read)
    {
        observe_pose_verbs=observe_pose;
        target_reader=read;
        pose_mask=0;pose_originals.fill(nullptr);
        unclassified_pose_verb=false;++pose_uncertainty;
        material_by_faces.clear();global_material_generation=++material_generation;
        ++topology_generation;mesh_stats={};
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
                     " JK.dll model COG verbs wrapped; GPU uses lazy "
                      "material/source epochs; "
                     "collision generation remains global");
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
    uint64_t source_current() {return source_generation;}
    uint64_t material_events() {return material_generation;}
    uint64_t material_current(uintptr_t faces) {
        auto const it=material_by_faces.find(faces);
        return it==material_by_faces.end()?global_material_generation:
            (std::max)(global_material_generation,it->second);
    }
    uint64_t topology_current() {return topology_generation;}
    mesh_target_stats take_mesh_target_stats() {
        auto result=mesh_stats;
        result.retained_faces=material_by_faces.size();
        mesh_stats={};
        return result;
    }
}
