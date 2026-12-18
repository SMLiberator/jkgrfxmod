#pragma once
// Independent, on-demand GPU mesh acquisition for Things omitted by the
// primary-camera 3DO traversal. The native implementation is in main.cpp,
// alongside the existing validated rdMesh snapshot and revision cache.
// No native draw callback is invoked; no rdCamera state is changed.
#include "gpu_3do_preview.hpp"
#include "sun_baked_registry.hpp"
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
        size_t disconnected_mesh_nodes_skipped=0;
        size_t reused_gpu_meshes=0,new_gpu_snapshots=0;
        size_t source_hashes=0,source_hash_skips=0;
        size_t mesh_radius_culled=0;
        size_t untracked_source_changes=0;
        size_t material_unready=0,incomplete_things=0,ready_nodes=0;
        size_t mesh_memo_hits=0,mesh_memo_entries=0,sector_memo_hits=0;
        size_t pose_accessor_calls=0;
        size_t articulated_pose_attempts=0,articulated_pose_hits=0,articulated_pose_joints=0;
        size_t articulated_cached_pose_hits=0,articulated_limited_pose_hits=0;
        size_t baked_attempts=0,baked_hits=0,baked_memo_hits=0;
        size_t baked_source_checks=0,baked_reject_memo_hits=0;
        size_t baked_main_reuse_hits=0,baked_main_transform_hits=0;
        uint64_t baked_ns=0;
        uint64_t pose_ns=0,sector_ns=0,mesh_ns=0,acquire_ns=0;
        uint64_t pose_accessor_ns=0;
        size_t pose_accessor_failures=0;
        size_t initial_node_capacity=0,final_node_capacity=0;
    };
    // Recycle allocation capacity only, never live scene contents.
    template<class T>
    void recycle_reflection_vector(std::vector<T> &active,
                                   std::vector<T> *pool) noexcept {
        if(!pool)return;
        active.clear();
        if(active.capacity()>pool->capacity())active.swap(*pool);
    }

    template<class T>
    struct reflection_capture_buffer_scope {
        std::vector<T> &active;
        std::vector<T> *pool;
        reflection_capture_buffer_scope(std::vector<T> &value,
                                        std::vector<T> *storage)
            :active(value),pool(storage) {
            if(pool)active.swap(*pool);
        }
        ~reflection_capture_buffer_scope() {
            recycle_reflection_vector(active,pool);
        }
        reflection_capture_buffer_scope(reflection_capture_buffer_scope const &)=delete;
        reflection_capture_buffer_scope &operator=(reflection_capture_buffer_scope const &)=delete;
    };

    struct planar_reflection_offscreen_gpu {
        std::vector<gpu_3do_instance> nodes;
        planar_reflection_offscreen_stats stats{};
        std::vector<gpu_3do_instance> *pool=nullptr;
        explicit planar_reflection_offscreen_gpu(
            std::vector<gpu_3do_instance> *storage=nullptr):pool(storage) {
            if(pool)nodes.swap(*pool);
        }
        planar_reflection_offscreen_gpu(planar_reflection_offscreen_gpu const &)=delete;
        planar_reflection_offscreen_gpu &operator=(planar_reflection_offscreen_gpu const &)=delete;
        planar_reflection_offscreen_gpu(planar_reflection_offscreen_gpu &&other) noexcept
            :nodes(std::move(other.nodes)),stats(other.stats),
             pool(std::exchange(other.pool,nullptr)) {}
        planar_reflection_offscreen_gpu &operator=(planar_reflection_offscreen_gpu &&other) noexcept {
            if(this!=&other) {
                recycle_reflection_vector(nodes,pool);
                nodes=std::move(other.nodes);
                stats=other.stats;
                pool=std::exchange(other.pool,nullptr);
            }
            return *this;
        }
        ~planar_reflection_offscreen_gpu() {
            recycle_reflection_vector(nodes,pool);
        }
    };
    struct sun_baked_acquisition_stats {
        sun_baked_registry_stats registry{};
        size_t considered=0,noncasters=0,motion_or_animation=0,
               unverified=0,source_misses=0,material_unready=0,ready=0;
    };
    // Only independently verified stationary baked geometry. No pose
    // refresh, no draw callback, no retention of stale Thing submissions.
    void acquire_sun_baked_casters(
        std::vector<planar_reflection_model_thing> const &candidates,
        std::unordered_set<uint64_t> const &moving_owners,
        std::vector<gpu_3do_instance> &out,sun_baked_acquisition_stats &stats,
        sun_baked_registry *registry);

    // The caller supplies the eligible Thing count. Realtime captures pass
    // all portal/frustum-visible Things, never an arbitrary nearest-N budget.
    // Diagnostics may still intentionally request a smaller work sample.
    planar_reflection_offscreen_gpu acquire_planar_reflection_offscreen_gpu(
        std::vector<planar_reflection_model_thing> const &candidates,
        size_t max_things,
        gpu_3do_native_frustum const *reflected_frustum=nullptr,
        gpu_3do_matrix34 const *reflected_view=nullptr,
        std::vector<gpu_3do_instance> *recycled_nodes=nullptr,
        bool allow_baked=false,
        std::vector<gpu_3do_articulated_packet> const *main_packets=nullptr);
}
