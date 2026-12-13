#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// Wrap selected JK.dll model/material COG mutators at registration time.
// The original handler and registrar ABI are preserved; callers query whether
// the optimized GPU cache revision fast path remains safe for this session.
namespace mesh_revision {
    constexpr std::size_t mutator_count=16U;

    // A COG model mutation is not necessarily a mutation of an rdMesh.
    // Preserve the original global generation for collision/model consumers,
    // but GPU cached meshes need validation only when actually used after
    // a material or full-source edit; never scan the entire cache.
    enum source_effect : unsigned {
        source_none=0U,
        source_materials=1U,
        source_full=2U
    };
    constexpr unsigned source_effect_for(std::size_t verb)
    {
        // Index order matches the 16 verb names in native_mesh_revision.cpp.
        // Mesh replacement/clearing and node swaps change rdMesh headers or
        // references: these are validated on their next encounter.
        switch(verb) {
            case 2U: case 3U: case 9U:
                return source_materials; // in-place face.material edits
            case 0U: case 11U:
                // Player/model rebuilds can invoke these thousands of
                // times. Advance the source epoch in O(1); only used
                // cached meshes rehash when they are next encountered.
                return source_full; // mesh slot source can change in place
            case 10U: case 12U: case 13U:
                return source_full; // overwrite/reload may alter contents in place
            default:
                return source_none; // clone, append, pointer/header swaps, clears
        }
    }
    using handler = void(__cdecl *)(void *);
    using registrar = void(__cdecl *)(void *,handler,char const *);

    void __cdecl register_mutator(void *ctx,handler fn,char const *name);
    using pose_reader=bool(*)(uintptr_t,void*,size_t);
    void begin(registrar fn,bool observe_pose=false,pose_reader read=nullptr,uintptr_t dll_base=0);
    struct pose_target_revision {
        uint64_t revision=0,changes=0,last_change_ms=0;
    };
    struct pose_target_stats {
        uint64_t calls=0,resolved=0,changed=0,unchanged=0,
            stack_rejects=0,target_rejects=0,after_rejects=0,capacity_rejects=0;
        std::array<uint64_t,9> verb_calls{},verb_resolved{},verb_changed{};
        uint32_t rlu_argc_mask=0;
    };
    pose_target_revision targeted_pose(uint32_t model,uint32_t hierarchy);
    pose_target_stats take_pose_target_stats();
    size_t pose_target_count();
    void clear_pose_targets();
    uint64_t pose_events(); // global diagnostic hint, not a mesh/source epoch
    uint64_t pose_pyr_events();
    uint32_t pose_registered_mask();
    bool pose_tracking_ready();
    uint64_t pose_uncertainty_epoch(); // monotonic, independent of profiling resets
    void finish();
    bool active();
    uint64_t current(); // unchanged global generation for collision caches
    uint64_t source_events(); // capture-local memo lifetime
    uint64_t source_current(uintptr_t faces);
    // Event serial for short-lived acquisition memos, not persistent validity.
    uint64_t material_events();
    uint64_t material_current(uintptr_t faces);
    uint64_t topology_current(); // unresolved topology epoch only
    uint64_t topology_target(uintptr_t model,uintptr_t hierarchy);
    struct mesh_target_stats {
        std::array<uint64_t,mutator_count> calls{};
        uint64_t targeted_material=0,unknown_material=0,face_arrays=0,capacity_resets=0;
        uint64_t targeted_source=0,unknown_source=0,
            targeted_topology=0,unknown_topology=0,header_only=0;
        size_t retained_faces=0,retained_sources=0,retained_topologies=0;
        uint32_t verified_mask=0;
    };
    mesh_target_stats take_mesh_target_stats();
}
