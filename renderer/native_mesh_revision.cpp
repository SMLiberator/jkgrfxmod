#include "native_mesh_revision.hpp"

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
    uint64_t material_generation=1U; // lazy face-material validation
    bool complete=false;
    bool observe_pose_verbs=false;
    // Register only explicit transform setters; mesh setters retain their
    // original source policy. Names other than PYR are optional: report
    // which exist in this JK.dll build rather than assuming coverage.
    constexpr std::array<char const *,8> pose_names{{
        "setmodelnodepyr","setmodelnodepos","setmodelnodeposition",
        "setmodelnoderot","setmodelnoderotation","setmodelnodepivot",
        "setmodelnodescale","setmodelnodeorientation"
    }};
    std::array<handler,8> pose_originals{};
    uint32_t pose_mask=0;
    uint64_t pose_generation=0,pose_pyr_generation=0;
    template<size_t I>
    void __cdecl invoke_pose(void *ctx) {
        pose_originals[I](ctx);
        ++pose_generation;
        if(I==0)++pose_pyr_generation;
    }
    constexpr std::array<handler,8> pose_wrappers{{
        invoke_pose<0>,invoke_pose<1>,invoke_pose<2>,invoke_pose<3>,
        invoke_pose<4>,invoke_pose<5>,invoke_pose<6>,invoke_pose<7>
    }};

    template<size_t I>
    void __cdecl invoke(void *ctx)
    {
        // Call the original JK.dll COG handler exactly once, without
        // touching the interpreter's stack or its returned result.
        originals[I](ctx);
        ++generation; // retain original conservative collision revision
        // O(1) mutation recording, independent of resident GPU mesh
        // cache size. Validate individual cached meshes only when used.
        constexpr unsigned effect=source_effect_for(I);
        if(effect&source_full)++source_generation;
        if(effect&source_materials)++material_generation;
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
                   std::strcmp(name,"setmodelnodemesh")!=0)
                    LOG_INFO("ARTICULATED pose verb unclassified: ",name);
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

    void begin(registrar fn,bool observe_pose)
    {
        observe_pose_verbs=observe_pose;
        pose_mask=0;pose_originals.fill(nullptr);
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
                     " NOTE=global_hints_only;no_argument_or_result_changes");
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
    bool active() {return complete;}
    uint64_t current() {return generation;}
    uint64_t source_current() {return source_generation;}
    uint64_t material_current() {return material_generation;}
}
