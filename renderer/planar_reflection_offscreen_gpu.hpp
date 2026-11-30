#pragma once
// Independent, on-demand GPU mesh acquisition for Things omitted by the
// primary-camera 3DO traversal. The native implementation is in main.cpp,
// alongside the existing validated rdMesh snapshot and revision cache.
// No native draw callback is invoked; no rdCamera state is changed.
#include "gpu_3do_preview.hpp"
#include "planar_reflection_things.hpp"
#include "planar_reflection_culling.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace jkgm {
    struct planar_reflection_offscreen_stats {
        size_t considered=0,posed_things=0,pose_failures=0;
        size_t excluded_by_flags_or_geomode=0;
        size_t native_mesh_nodes=0,empty_or_invalid_meshes=0;
        size_t reused_gpu_meshes=0,new_gpu_snapshots=0;
        size_t source_hashes=0,source_hash_skips=0;
        size_t mesh_radius_culled=0;
        size_t untracked_source_changes=0;
        size_t material_unready=0,incomplete_things=0,ready_nodes=0;
        size_t mesh_memo_hits=0,mesh_memo_entries=0,sector_memo_hits=0;
        size_t shared_pose_hits=0,pose_accessor_calls=0;
        uint64_t pose_ns=0,sector_ns=0,mesh_ns=0,acquire_ns=0;
    };
    struct planar_reflection_offscreen_gpu {
        std::vector<gpu_3do_instance> nodes;
        planar_reflection_offscreen_stats stats{};
    };
    // The caller supplies the eligible Thing count. Realtime captures pass
    // all portal/frustum-visible Things, never an arbitrary nearest-N budget.
    // Diagnostics may still intentionally request a smaller work sample.
    planar_reflection_offscreen_gpu acquire_planar_reflection_offscreen_gpu(
        std::vector<planar_reflection_model_thing> const &candidates,
        size_t max_things,
        gpu_3do_native_frustum const *reflected_frustum=nullptr,
        gpu_3do_matrix34 const *reflected_view=nullptr);
}
