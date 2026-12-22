#include "base/default_logger.hpp"
#include "base/log.hpp"
#include "base/span.hpp"
#include "common/config.hpp"
#include "common/error_reporter.hpp"
#include "fog.hpp"
#include "game_clock.hpp"
#include "reflection_probe_range.hpp"
#include "postfx.hpp"
#include "renderer.hpp"
#include "runtime_material.hpp"
#include "global_env_capture.hpp"
#include "color_lut_runtime.hpp"
#include "camera_to_mat.hpp"
#include "native_3do_profile.hpp"
#include "native_simulation_profile.hpp"
#include "native_visibility_profile.hpp"
#include "native_thing_view.hpp"
#include "native_cog_vm_fast_hook.hpp"
#include "native_cog_labels.hpp"
#include "native_cog_strings.hpp"
#include "native_collision_fast_hook.hpp"
#include "native_3do_draw_memo.hpp"
#include "native_3do_direct_model.hpp"
#include "gpu_3do_articulated.hpp"
#include "articulated_pose_audit.hpp"
#include "articulated_cached_pose.hpp"
#include <optional>
#include "native_3do_lod_override.hpp"
#include "native_mesh_revision.hpp"
#include "native_sprite_profile.hpp"
#include "native_particle_texture.hpp"
#include "gpu_3do_preview.hpp"
#include "native_occlusion_bridge.hpp"
#include "engine_camera.hpp"
#include "planar_reflection_native_nodes.hpp"
#include "planar_reflection_offscreen_gpu.hpp"
#include "light_intensity_range.hpp"
#include "gpu_polyline.hpp"
#include "saber_trail_history.hpp"
#include "native_saber_damage.hpp"
#include "native_mat_warm_queue.hpp"
#include "native_mat_upload_policy.hpp"
#include "gpu_particle_cloud.hpp"
#include "native_procedural_draw.hpp"
#include "native_screenshot.hpp"
#include "camera_hud_thing.hpp"
#include "gpu_mat_ready_cache.hpp"
#include "gpu_3do_modelview.hpp"
#include "impostor_atlas.hpp"
#include <map>
#include "thing_node_native.hpp"
#include "thing_node_attachment.hpp"
#include "spotlight.hpp"
#include "saber_light.hpp"
#include "saber_light_rgb.hpp"
#include "thing_light_rgb.hpp"
#include "thing_lod_bias.hpp"
#include "saved_static_template.hpp"
#include "thing_attachment_normal.hpp"
#include "native_thingface_friction.hpp"
#include "native_earth_hit_sound.hpp"
#include "compressed_sound_io.hpp"
#include "native_compressed_sound_hook.hpp"
#include "native_spawn_parent_hook.hpp"
#include "native_cog_symbol_extensions.hpp"
#include "mots_native_collision_bridge.hpp"
#include "precise_type3_native.hpp"
#include "precise_type3_pose_bulk.hpp"
#include "mots_collision_snapshot_cache.hpp"
#include "cog_math.hpp"
#include "cog_create_thing.hpp"
#include "cog_thing_joint_node.hpp"
#include "cog_camera_distance.hpp"
#include "cog_camera_axes.hpp"
#include "cog_pyr_math.hpp"
#include "cog_thing_offsets.hpp"
#include "cog_raycast_head.hpp"
#include "cog_raycast_target.hpp"
#include "cog_raycast_native_sphere.hpp"
#include "cog_raycast_results.hpp"
#include "cog_sector_queries.hpp"
#include "hud_ammo_override.hpp"
#include "sprite_orientation.hpp"
#include "sprite_type_registry.hpp"
#include "sprite_variants.hpp"
#include "sprite_instance_info.hpp"
#include "sprite_quad_transform.hpp"
#include "sprite_decal_world.hpp"
#include "sprite_decal_world_cache.hpp"
#include "sprite_decal_static_mesh.hpp"
#include "sprite_decal_auto_align.hpp"
#include "sprite_decal_pose_cache.hpp"
#include "sprite_decal_resource.hpp"
#include "sprite_gpu_quad.hpp"
#include "native_sprite_cel.hpp"
#include "sprite_decal_attachment.hpp"
#include "sprite_decal_follow.hpp"
#include "sprite_decal_moving_receiver.hpp"
#include "sprite_decal_mesh_hit.hpp"
#include "sprite_decal_multimesh.hpp"
#include "sprite_decal_geoset.hpp"
#include "sprite_alpha_tag.hpp"
#include "sprite_flare_projection.hpp"
#include "gpu_3do_frustum.hpp"
#include "gpu_3do_compat.hpp"
#include "gpu_3do_triangulation.hpp"
#include "gpu_3do_cache_signature.hpp"
#include "gpu_mesh_cache_eviction.hpp"
#include "gpu_3do_colormap.hpp"
#include "native_jk_palette_effects.hpp"
#include "native_display_gamma.hpp"
#include "native_sector_palette_bridge.hpp"
#include "native_sector_color_hook.hpp"
#include "thing_sector_tint.hpp"
#include "jk_colormap_layout.hpp"
#include "native_mat_mips.hpp"
#include "engine_material_debug.hpp"
#include "sun.hpp"
#include "sun_skybox_thing.hpp"
#include <Windows.h>
#include <psapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <limits>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <memory>
#include <cstddef>
#include <string>
#include <sstream>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <detours/detours.h>

static std::unique_ptr<jkgm::renderer> the_renderer;
static std::unique_ptr<jkgm::config> the_config;
static bool renderer_hooks_active = false;

static bool native_3do_hooks_active = false;

// JK.dll COG mesh revision tracking lives in native_mesh_revision.cpp.


static bool native_mat_mips_hook_active = false;
static bool native_mesh_collision_hook_active = false;
static bool native_node_attachment_hooks_active = false;
static bool native_thingface_friction_hook_active = false;
static bool native_earth_hit_sound_hook_active = false;

// Function boundaries and prologues independently verified in both the
// user's SHA-locked jk23.exe and standalone jkgm.exe. Not portable to other JKs.
namespace {
    using native_model_func = int (__cdecl *)(void *, void *);
    using native_mesh_func = void (__cdecl *)(void *, void *);
    using native_face_func = int (__cdecl *)(void *, int);
    constexpr uintptr_t native_model_addr = 0x00446060U;
    constexpr uintptr_t native_mesh_addr = 0x00446360U;
    constexpr uintptr_t native_face_addr = 0x004467D0U;
    constexpr unsigned char native_model_bytes[] =
        {0x83,0xec,0x18,0x8b,0x0d,0x18,0xa4,0x73,0x00};
    constexpr unsigned char native_mesh_bytes[] =
        {0x81,0xec,0x90,0x00,0x00,0x00,0x53,0x55};
    constexpr unsigned char native_face_bytes[] =
        {0x83,0xec,0x0c,0x53,0x55,0x56,0x57,0xe8};
    native_model_func RealNativeModel =
        reinterpret_cast<native_model_func>(native_model_addr);
    // Set for the duration of a single rdModel3_Draw invocation. Nested
    // model calls restore their parent Thing's flags on return.
    thread_local uint32_t active_native_model_thing_flags=0U;
    thread_local bool active_native_impostor_owner=false;
    thread_local bool active_native_fast_3do_owner=false;
    // Camera is SithThing type 1, distinct from the active rdCamera.
    // This is a per-Thing choice, never a shared rdMesh/MAT property.
    thread_local bool active_native_model_camera_hud=false;
    thread_local bool active_native_model_ghost=false;
    thread_local bool active_native_model_sector_tint_valid=false;
    thread_local std::array<float,3> active_native_model_sector_tint{};
    thread_local uint32_t active_native_model_sector_id=0;
    thread_local bool active_native_model_sector_id_valid=false;
    // One authoritative SithThing world-space origin for ALL 3DO hierarchy
    // nodes; the rdMesh callback's transform is view-space and node-local.
    thread_local std::array<float,3> active_native_model_world_position{};
    thread_local bool active_native_model_world_position_valid=false;
    thread_local float active_native_model_lod_radius=0.0f;
    thread_local bool active_native_model_lod_radius_valid=false;
    // rdThing->model3 points to a source 3DO filename, used ONLY for
    // diagnostics. Defer the expensive 32-byte VirtualQuery, memcpy and
    // printable-name scan until a diagnostic actually needs the name.
    // Save/restore this lazy state for recursive native model draws.
    thread_local std::array<char,33> active_native_model_filename{{0}};
    thread_local bool active_native_model_filename_ready=false;
    thread_local uintptr_t active_native_model_ptr=0U;
    thread_local uintptr_t active_native_rdthing_ptr=0U;
    thread_local jkgm::thing_opacity_state active_native_thing_opacity{};
    // Defined beside the native SPR registry; only samples Thing state.
    jkgm::thing_opacity_state sample_thing_opacity(void const *thing);
    void clear_thing_opacity();
    jkgm::particle_variation_registry particle_variations;
    jkgm::particle_parameter_registry particle_parameters_registry;
    bool native_particle_layout_verified=false;
    bool native_particle_lifetime_verified=false;
    thread_local uint64_t active_native_shadow_owner=0;
    thread_local float active_native_lod_bias=1.0f;
    thread_local uint64_t active_native_spotlight_family=0;
    thread_local bool active_native_shadow_dynamic=false;
    thread_local uintptr_t active_native_decal_model=0;
    thread_local bool active_native_decal_receiver=false;
    struct native_mesh_frustum_state {
        bool valid=false;
        int32_t project_type=0;
        jkgm::gpu_3do_native_frustum frustum{};
    };
    struct native_static_receiver_state {
        uint32_t owner=0,signature=0,world=0;
    };
    struct native_camera_light_header {
        uintptr_t camera=0;
        float ambient=0,attenuation=0;
        int32_t count=0;
    };
    struct native_camera_light_record {
        enum class status { malformed, inactive, active };
        status state=status::malformed;
        uint32_t id=0;
        int32_t type=0;
        float strength=0.0f,radius=0.0f;
        std::array<float,3> position{};
    };
    struct native_model_mesh_state {
        jkgm::native_draw_memo<jkgm::engine_camera> camera;
        jkgm::native_draw_memo<native_mesh_frustum_state> frustum;
        jkgm::native_draw_memo<std::optional<int32_t>> geo_mode,light_mode;
        jkgm::native_draw_memo<uint32_t> decal_geoset;
        jkgm::native_draw_memo<native_static_receiver_state> static_receiver;
        jkgm::native_draw_memo<native_camera_light_header> light_header;
        jkgm::native_draw_list_memo<native_camera_light_record> light_records;
        jkgm::native_draw_memo<std::array<float,3>> colormap;
        // Only direct multi-node submission shares live lighting records.
        // Native mesh callbacks keep their original live acquisition.
        bool share_direct_lighting=false;
        bool impostor_incomplete=false;
    };
    thread_local native_model_mesh_state *active_model_mesh_state=nullptr;

    // Defined below by the per-frame native memory-query cache. The
    // attachment-family resolver runs earlier in this translation unit.
    bool gpu_span_readable(void const *p,size_t len);

    // Resolve validated SITH_ATTACH_THING ancestry. Use this exact helper
    // for both spotlight registrations and rdModel3 casters, so headlights
    // attached to a node and other separately drawn attached car parts
    // share the same shadow family. The original per-Thing sun owner remains
    // unchanged (sun atlas allocation must not merge different Things).
    uint64_t spotlight_shadow_family_key(uint64_t key)
    {
        uintptr_t owner=uintptr_t(uint32_t(key>>32));
        uint32_t signature=uint32_t(key);
        if(owner<0x10000U || signature==0U)return key;
        uintptr_t visited[16]{};
        unsigned visited_count=0;
        for(unsigned depth=0;depth<16U;++depth) {
            if(!gpu_span_readable(reinterpret_cast<void const *>(owner),0x78U))
                break;
            uint32_t kind=0,current_signature=0,flags=0,parent=0;
            auto const *p=reinterpret_cast<uint8_t const *>(owner);
            std::memcpy(&kind,p+0x0cU,4);
            std::memcpy(&current_signature,p+0x74U,4);
            if(kind==0U || kind>15U || current_signature!=signature)
                break;
            if(visited_count<16U)visited[visited_count++]=owner;
            std::memcpy(&flags,p+0x34U,4);
            if((flags&jkgm::native_attach_thing)==0U)break;
            std::memcpy(&parent,p+0x58U,4);
            if(parent<0x10000U || uintptr_t(parent)==owner ||
               std::find(visited,visited+visited_count,uintptr_t(parent))!=
                   visited+visited_count ||
               !gpu_span_readable(reinterpret_cast<void const *>(
                   uintptr_t(parent)),0x78U))
                break;
            uint32_t parent_kind=0,parent_signature=0;
            std::memcpy(&parent_kind,reinterpret_cast<void const *>(
                uintptr_t(parent)+0x0cU),4);
            std::memcpy(&parent_signature,reinterpret_cast<void const *>(
                uintptr_t(parent)+0x74U),4);
            if(parent_kind==0U || parent_kind>15U ||
               parent_signature==0U)break;
            owner=uintptr_t(parent);
            signature=parent_signature;
        }
        return (uint64_t(uint32_t(owner))<<32)|signature;
    }
    // Pose-based shadow classification: moveType describes how a Thing CAN
    // move, not whether it currently moves. Keep per-Thing poses independently
    // of the currently selected rendering/cascade mode.
    struct native_shadow_pose_state {
        std::array<float,12> pose{};
        uint64_t last_seen=0;
        uint64_t last_moved=0;
    };
    std::unordered_map<uint64_t,native_shadow_pose_state> native_shadow_poses;
    native_mesh_func RealNativeMesh =
        reinterpret_cast<native_mesh_func>(native_mesh_addr);
    native_face_func RealNativeFace =
        reinterpret_cast<native_face_func>(native_face_addr);
    jkgm::native_3do_sample native_totals;

    // Diagnostic-only direct-render pose timings. Independent 120-sample
    // windows avoid changing the existing renderer profile aggregation.
    struct direct_pose_profile_bucket {
        uint64_t visits=0, nodes=0, attempts=0, refreshes=0, failures=0,
                 reused=0, refresh_nodes=0, accessor_ns=0, accessor_peak_ns=0;
        void record(uint32_t node_count,bool stale,bool ok,uint64_t ns) {
            ++visits; nodes+=node_count;
            if(!stale){++reused;return;}
            ++attempts; accessor_ns+=ns;
            accessor_peak_ns=(std::max)(accessor_peak_ns,ns);
            if(ok){++refreshes;refresh_nodes+=node_count;}else ++failures;
        }
    };
    // Optional timing at two verified native CALL sites. The hierarchy
    // wrapper sees only the outer invocation, not its recursive child calls.
    // A thread-local scope limits measurement to direct-render pose refreshes.
    struct direct_native_pose_timing {
        uint64_t builder_ns=0, hierarchy_ns=0, builder_calls=0, hierarchy_calls=0;
    };
    thread_local direct_native_pose_timing *direct_native_pose_scope=nullptr;
    jkgm::cog_vm_fast::patch<5> direct_pose_builder_call{
        0x00445ff9U,{0xe8,0x62,0x91,0xff,0xff}};
    jkgm::cog_vm_fast::patch<5> direct_pose_hierarchy_call{
        0x0043f983U,{0xe8,0x88,0xee,0xff,0xff}};
    void __cdecl profile_direct_pose_builder(void *rd,void *placement) {
        using fn=void(__cdecl *)(void *,void *);
        auto native=reinterpret_cast<fn>(0x0043f160U);
        auto *sample=direct_native_pose_scope;
        if(!sample){native(rd,placement);return;}
        auto const start=std::chrono::steady_clock::now();
        native(rd,placement);
        sample->builder_ns+=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-start).count());
        ++sample->builder_calls;
    }
    void __cdecl profile_direct_pose_hierarchy(void *rd,void *node,void *placement) {
        using fn=void(__cdecl *)(void *,void *,void *);
        auto native=reinterpret_cast<fn>(0x0043e810U);
        auto *sample=direct_native_pose_scope;
        if(!sample){native(rd,node,placement);return;}
        auto const start=std::chrono::steady_clock::now();
        native(rd,node,placement);
        sample->hierarchy_ns+=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-start).count());
        ++sample->hierarchy_calls;
    }
    void uninstall_direct_pose_timing() {
        direct_pose_builder_call.uninstall();
        direct_pose_hierarchy_call.uninstall();
    }
    void install_direct_pose_timing() {
        using jkgm::cog_vm_fast::patch;
        patch<8> const builder{0x0043f160U,{0x83,0xec,0x70,0x8b,0x4c,0x24,0x74,0x56}};
        patch<8> const hierarchy{0x0043e810U,{0x83,0xec,0x3c,0x8d,0x4c,0x24,0x0c,0x53}};
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
           !builder.matches(builder.original) || !hierarchy.matches(hierarchy.original) ||
           !direct_pose_builder_call.matches(direct_pose_builder_call.original) ||
           !direct_pose_hierarchy_call.matches(direct_pose_hierarchy_call.original)) {
            LOG_WARNING("Direct pose stage timing skipped: unsupported executable");
            return;
        }
        auto prepare=[](auto &p,uintptr_t target) {
            p.replacement=p.original;
            uint32_t const rel=uint32_t(target-(p.address+5U));
            std::memcpy(p.replacement.data()+1,&rel,4);
        };
        prepare(direct_pose_builder_call,reinterpret_cast<uintptr_t>(&profile_direct_pose_builder));
        prepare(direct_pose_hierarchy_call,reinterpret_cast<uintptr_t>(&profile_direct_pose_hierarchy));
        if(!direct_pose_hierarchy_call.install() || !direct_pose_builder_call.install()) {
            uninstall_direct_pose_timing();
            LOG_WARNING("Direct pose stage timing installation failed");
            return;
        }
        LOG_INFO("Direct pose stage timing enabled: verified builder and root hierarchy calls");
    }
    struct direct_pose_work_bucket {
        uint64_t refreshes=0, declared=0, reachable=0, drawable=0,
                 active_tracks=0, cursor_tracks=0, cursor_joint_records=0,
                 accessor_ns=0, builder_ns=0, hierarchy_ns=0,
                 builder_calls=0, hierarchy_calls=0, timed_refreshes=0,
                 timed_accessor_ns=0;
    };
    struct direct_pose_profile_window {
        uint64_t frames=0, topology_ns=0, topology_calls=0,
                 cuts_ns=0, matrix_validation_ns=0, stamp_ns=0,
                 early_models=0, early_nodes=0, traversal_ns=0,
                 queue_ns=0, queue_calls=0;
        // Unknown, no puppet/animation pointers, puppet/animation present,
        // camera/HUD. Presence is not proof that a track is playing.
        std::array<direct_pose_profile_bucket,4> owners{};
        // 1, 2-4, 5-12, 13+ hierarchy nodes.
        std::array<direct_pose_profile_bucket,4> sizes{};
        // Estimated fraction of horizontal viewport: <2.5%, <5%, <10%,
        // >=10%, unavailable. This is an authored-sphere estimate only.
        std::array<direct_pose_profile_bucket,5> projected{};
        direct_pose_profile_bucket total{};
        // no puppet, paused, idle, active, unreadable/unverified
        std::array<direct_pose_work_bucket,5> work{};
    };
    direct_pose_profile_window direct_pose_profile;

    // Verified native jk23.exe and jkgm.exe rdroid_SetMipDistances.
    // Four floats at 0x548258 control native MAT mip selection in rdCache.
    using native_set_mip_distances_fn=int (__cdecl *)(float const *);
    constexpr uintptr_t native_set_mip_distances_addr=0x0043AE30U;
    constexpr uintptr_t native_mip_distances_addr=0x00548258U;
    constexpr unsigned char native_set_mip_distances_bytes[]={
        0x8b,0x44,0x24,0x04, 0x8b,0x08,0x89,0x0d,0x58,0x82,0x54,0x00
    };
    native_set_mip_distances_fn RealNativeSetMipDistances=
        reinterpret_cast<native_set_mip_distances_fn>(native_set_mip_distances_addr);

    void force_native_mat_mip_zero()
    {
        jkgm::prefer_native_mat_mip_zero(
            reinterpret_cast<float *>(native_mip_distances_addr));
    }

    int __cdecl HookedNativeSetMipDistances(float const *requested)
    {
        int const result=RealNativeSetMipDistances(requested);
        // Engine level/video changes may reset the mip thresholds.
        force_native_mat_mip_zero();
        return result;
    }


    // Match the current patched JK23 executable at rdModel3_DrawMesh (0x446360).
    struct native_mesh {
        char name[32];
        int mesh_index, geometry_mode, lighting_mode, texture_mode;
        float const *vertices;
        void const *uvs, *vertex_lights, *dynamic_lights;
        uint8_t const *faces;
        void const *normals;
        int num_vertices, num_uvs, num_faces;
        float radius;
    };
    struct native_face {
        uint32_t num, type, geo, light, tex, count;
        int const *pos_indices, *uv_indices;
        void const *material;
        uint32_t cel;
        float uv_x, uv_y, extra_light, normal[3];
    };
    static_assert(sizeof(native_mesh)==0x58 && offsetof(native_mesh,vertices)==0x30 &&
                  offsetof(native_mesh,faces)==0x40 && offsetof(native_mesh,num_faces)==0x50,
                  "Wrong patched JK 3DO mesh layout");
    static_assert(sizeof(native_face)==0x40,"Wrong JK 3DO face stride");

    struct cached_gpu_mesh {
        float const *vertices = nullptr;
        uint8_t const *faces = nullptr;
        float const *rgb = nullptr;
        void const *uvs=nullptr,*normals=nullptr,*vertex_lights=nullptr;
        int num_vertices=0,num_faces=0,num_uvs=0;
        int lighting_mode=0;
        uint64_t source_signature=0,source_checked_frame=0;
        uint64_t material_signature=0; // face references, not model transforms
        uint64_t source_checked_generation=0;
        uint64_t material_checked_generation=0; // face MAT mutation epoch
        uint64_t last_used_frame=0; // primary + planar camera references
        char const *snapshot_failure=nullptr; // memoized failed snapshots
        std::string snapshot_failure_detail;
        uint64_t id=0;
        std::shared_ptr<jkgm::gpu_3do_geometry const> geometry;
        uint64_t ready_checked_frame=0,ready_checked_generation=0;
        bool ready_for_frame=false;
    };
    std::unordered_map<void const *,cached_gpu_mesh> gpu_mesh_cache;
    // Shared by Planar/Shared/Hemi/Cube acquisitions; keyed by native model
    // revision and world, never by a particular reflection camera.
    jkgm::planar_reflection_model_topology_cache gpu_offscreen_model_topology;
    uint64_t gpu_mesh_cache_last_trim_frame=0;
    size_t gpu_mesh_cache_peak=0;
    std::vector<jkgm::gpu_3do_instance> pending_gpu_instances;
    using pending_articulated_model=jkgm::gpu_3do_articulated_packet;
    std::vector<pending_articulated_model> pending_articulated_models;
    size_t pending_articulated_joint_count=0;
    size_t pending_gpu_expanded_count() {
        return pending_gpu_instances.size()+pending_articulated_joint_count;
    }
    struct cached_gpu_sprite_quad {
        jkgm::sprite_decal_resource resource{};
        uint32_t flags=0,geometry_mode=4,lighting_mode=0;
        float face_extra_light=0.0f;
        uint64_t id=0;
        std::shared_ptr<jkgm::gpu_3do_geometry const> geometry;
        uint64_t shadow_id=0;
        std::shared_ptr<jkgm::gpu_3do_geometry const> shadow_geometry;
    };
    // Each shared .SPR can appear simultaneously at different rdThing.wallCel
    // frames. Retain immutable quad geometry per resource AND per active cel.
    // The outer resource key keeps native free hooks able to purge all cels.
    std::unordered_map<uintptr_t,
        std::unordered_map<int32_t,cached_gpu_sprite_quad>> gpu_sprite_quads;
    // One 4-vertex occlusion proxy, only used by the legacy depth program.
    uint64_t gpu_sprite_occlusion_quad_id=0;
    std::shared_ptr<jkgm::gpu_3do_geometry const> gpu_sprite_occlusion_quad;
    struct moving_mesh_occurrence_key {
        uint64_t thing=0;
        uintptr_t mesh=0;
        bool operator==(moving_mesh_occurrence_key const &r) const {
            return thing==r.thing && mesh==r.mesh;
        }
    };
    struct moving_mesh_occurrence_hash {
        size_t operator()(moving_mesh_occurrence_key const &v) const {
            size_t const a=std::hash<uint64_t>{}(v.thing);
            size_t const b=std::hash<uintptr_t>{}(v.mesh);
            return a^(b+size_t(0x9e3779b9U)+(a<<6)+(a>>2));
        }
    };
    std::unordered_map<moving_mesh_occurrence_key,uint32_t,
        moving_mesh_occurrence_hash> moving_mesh_occurrences;
    struct native_moving_decal_receiver {
        uint64_t thing=0;
        uintptr_t model=0,mesh=0;
        uint64_t revision=0;
        uint32_t occurrence=0,geoset=0xffffffffU;
        jkgm::gpu_3do_matrix34 transform{};
    };
    std::vector<native_moving_decal_receiver> native_moving_decal_receivers;
    // Don't add per-mesh sidecar traffic in ordinary gameplay with no
    // moving decals. Late Sprite callbacks can still request several frames
    // of capture to handle draw-order differences.
    uint64_t native_decal_capture_until=0;
    bool native_decal_following=false;
    // Capture fallback draws only for Things with existing decals.
    std::unordered_set<uint64_t> native_decal_active_things;
    void append_moving_sprite_decals();
    void log_renderer_cpu_memory();
    void clear_moving_sprite_decals();
    uint64_t next_gpu_id=1;
    uint64_t gpu_frame_serial=1;
    // Capture-only representative poses. Keys include source geometry IDs
    // and active node indices, not current animation transforms.
    struct whole_impostor_source {
        uint64_t id=0,last_used=0;
        std::shared_ptr<jkgm::gpu_3do_geometry const> geometry;
        // A single drawable mesh can reuse its existing mesh-local atlas.
        // Preserve the representative node-to-root transform, not its world pose.
        jkgm::gpu_3do_matrix34 single_mesh_local{};
        bool single_mesh=false;
        uint64_t owned_bytes=0,ready_frame=0,ready_upload=0;
        bool materials_ready=false;
    };
    std::map<std::vector<uint64_t>,whole_impostor_source> whole_impostor_sources;
    struct main_baked_thing_snapshot {
        jkgm::reflection_baked_frame_stamp stamp;
        // Map nodes are stable and a source used in the immediately
        // preceding frame cannot be age-evicted. Reset clears both caches.
        whole_impostor_source *source=nullptr;
        jkgm::gpu_3do_matrix34 root{},transform{};
    };
    // Native Thing index, guarded by the pointer and signature in stamp.
    // Retain allocation capacity, not previous-frame eligibility.
    std::vector<main_baked_thing_snapshot> main_baked_things;
    std::array<uint64_t,3> baked_frame_revisions() {
        return {mesh_revision::current(),mesh_revision::pose_events(),
                mesh_revision::pose_uncertainty_epoch()};
    }
    // Immutable source identity includes geometry IDs (and baked pose for
    // whole sources). Cache deterministic rejection only, not residency,
    // camera visibility, memory pressure or other transient failures.
    using rejected_source_map=std::map<std::vector<uint64_t>,uint64_t>;
    rejected_source_map rejected_whole_sources,rejected_articulated_sources;
    uint64_t whole_preflight_rejects=0,whole_reject_hits=0,
        articulated_preflight_rejects=0,articulated_reject_hits=0;
    bool source_rejection_hit(rejected_source_map &entries,std::vector<uint64_t> const &key) {
        auto it=entries.find(key);
        if(it==entries.end())return false;
        it->second=gpu_frame_serial;return true;
    }
    void remember_source_rejection(rejected_source_map &entries,
                                   std::vector<uint64_t> const &key) {
        if(entries.size()>=4096U)entries.erase(entries.begin());
        entries.emplace(key,gpu_frame_serial);
    }
    void trim_rejected_sources(rejected_source_map &entries) {
        for(auto it=entries.begin();it!=entries.end();)
            if(gpu_frame_serial-it->second>600U)it=entries.erase(it);
            else ++it;
    }
    std::vector<jkgm::gpu_3do_instance> pending_impostor_models;
    std::unordered_set<uint64_t> pending_early_impostor_owners;
    uint64_t early_impostor_attempts=0,early_impostor_hits=0,early_impostor_nodes=0;
    uint64_t early_impostor_single_hits=0;
    uint64_t baked_geometry_attempts=0,baked_geometry_hits=0,baked_geometry_nodes=0,baked_geometry_sources=0;
    uint64_t baked_geometry_decal_rejects=0;
    uint64_t baked_static_candidates=0,baked_fallback_routes=0,
        baked_warm=0,baked_cached_misses=0;
    enum class early_impostor_block : size_t {
        renderer,revision,source,distance,camera_mat,owner,capacity,count
    };
    std::array<uint64_t,size_t(early_impostor_block::count)> early_impostor_blocked{};
    char const *active_native_debug_model_filename();
    void prepare_whole_impostor(size_t first,std::vector<uint64_t> const &key,
                               void const *placement,bool geometry_only=false,bool publish_impostor=false) {
        using namespace jkgm;
        size_t const end=pending_gpu_instances.size();
        if(end<=first || ((!geometry_only || publish_impostor) && pending_impostor_models.size()>=16384U))return;
        size_t const source_limit=geometry_only?512U:128U;
        bool const single=end-first==1U;
        if(single && whole_model_source_mesh_count(key)!=1U)return;
        auto const &seed=pending_gpu_instances[first];
        if((geometry_only?!active_native_fast_3do_owner:!seed.impostor_owner_eligible) || !seed.shadow_owner ||
           seed.thing_opacity<0.999f)return;
        for(size_t k=first;k<end;++k) {
            auto const &v=pending_gpu_instances[k];
            if(!v.geometry || !v.id || v.shadow_owner!=seed.shadow_owner ||
               (!geometry_only && !v.impostor_owner_eligible) || v.shadow_only || v.camera_hud ||
               v.is_sprite_quad || v.is_projected_decal || v.transient_procedural ||
               v.saber_trail_active || (v.world_lighting_exempt && !(geometry_only && v.skybox_vertex_lighting)) ||
               v.effective_geometry_mode!=4U || v.thing_opacity<0.999f)return;
        }
        gpu_3do_matrix34 root{},inverse{};
        std::memcpy(root.data(),placement,sizeof(root));
        if(!impostor_affine_inverse(root,inverse))return;
        auto found=whole_impostor_sources.find(key);
        if(single) {
            // A complete single-mesh hierarchy already IS a whole model.
            // Reuse its ID and geometry; keep the live node pose on the late
            // path. Only early bypass needs a cached node-to-root transform.
            if(!geometry_only && seed.geometry->indices.size()/3U<
                   unsigned(the_config->impostor_min_mesh_triangles))return;
            if(geometry_only || the_config->impostor_early_model) {
                if(found==whole_impostor_sources.end() &&
                   whole_impostor_sources.size()<source_limit) {
                    whole_impostor_source source{};
                    source.id=seed.id;
                    source.geometry=seed.geometry;
                    source.single_mesh_local=gpu_3do_native_modelview(inverse,seed.transform);
                    gpu_3do_matrix34 inverse_local{};
                    if(impostor_affine_inverse(source.single_mesh_local,inverse_local)) {
                        source.single_mesh=true;
                        found=whole_impostor_sources.emplace(key,std::move(source)).first;
                        if(geometry_only && the_config->profile_renderer)++baked_geometry_sources;
                        if((!geometry_only || publish_impostor) && the_config->profile_renderer)
                            LOG_INFO("IMPOSTOR single source 3do=",active_native_debug_model_filename(),
                                     " id=",found->second.id,
                                     " triangles=",found->second.geometry->indices.size()/3U);
                    }
                }
                if(found!=whole_impostor_sources.end())found->second.last_used=gpu_frame_serial;
            }
            if(geometry_only && !publish_impostor)return;
            pending_impostor_models.push_back(seed);
            pending_gpu_instances[first].impostor_model_slot=
                uint32_t(pending_impostor_models.size());
            return;
        }
        if(found==whole_impostor_sources.end()) {
            if(whole_impostor_sources.size()>=source_limit)return;
            if(source_rejection_hit(rejected_whole_sources,key)) {
                ++whole_reject_hits;return;
            }
            size_t vertices=0,indices=0,groups=0;
            char const *reason=nullptr;
            for(size_t k=first;k<end;++k) {
                auto const &src=*pending_gpu_instances[k].geometry;
                vertices+=src.vertices.size();indices+=src.indices.size();
                groups+=src.groups.size();
                if(vertices>65536U)reason="vertex_limit";
                else if(indices>262144U)reason="index_limit";
                if(reason)break;
            }
            if(reason) {
                ++whole_preflight_rejects;
                remember_source_rejection(rejected_whole_sources,key);
                if(the_config->profile_renderer)
                    LOG_INFO("PERF whole_source_rejected 3do=",active_native_debug_model_filename(),
                        " reason=",reason," vertices=",vertices," indices=",indices,
                        " groups=",groups," baked=",geometry_only);
                return;
            }
            auto merged=std::make_shared<gpu_3do_geometry>();
            merged->vertices.reserve(vertices);merged->indices.reserve(indices);
            merged->groups.reserve(groups);
            for(size_t k=first;k<end;++k) {
                auto const &part=pending_gpu_instances[k];
                auto const &src=*part.geometry;
                if(geometry_only) {
                    merged->material_refs.insert(merged->material_refs.end(),src.material_refs.begin(),src.material_refs.end());
                    merged->solid_material_refs.insert(merged->solid_material_refs.end(),src.solid_material_refs.begin(),src.solid_material_refs.end());
                }
                if(src.vertices.size()>65536U-merged->vertices.size() ||
                   src.indices.size()>262144U-merged->indices.size())return;
                auto const local=gpu_3do_native_modelview(inverse,part.transform);
                gpu_3do_matrix34 inv_local{};
                if(!impostor_affine_inverse(local,inv_local))return;
                impostor_vec3 a{{local[0],local[1],local[2]}},
                    b{{local[3],local[4],local[5]}},c{{local[6],local[7],local[8]}};
                bool const mirror=impostor_dot(a,impostor_cross(b,c))<0.0f;
                uint32_t const vb=uint32_t(merged->vertices.size());
                uint32_t const ib=uint32_t(merged->indices.size());
                auto normal=[&](float x,float y,float z) {
                    return impostor_normalize({{inv_local[0]*x+inv_local[1]*y+inv_local[2]*z,
                        inv_local[3]*x+inv_local[4]*y+inv_local[5]*z,
                        inv_local[6]*x+inv_local[7]*y+inv_local[8]*z}});
                };
                for(auto v:src.vertices) {
                    auto pos=gpu_3do_native_transform_point(local,{{v.x,v.y,v.z}});
                    auto anchor=gpu_3do_native_transform_point(local,{{v.fax,v.fay,v.faz}});
                    auto nn=normal(v.nx,v.ny,v.nz),ln=normal(v.lnx,v.lny,v.lnz);
                    for(float x:pos)if(!std::isfinite(x))return;
                    v.x=pos[0];v.y=pos[1];v.z=pos[2];
                    v.fax=anchor[0];v.fay=anchor[1];v.faz=anchor[2];
                    v.nx=nn[0];v.ny=nn[1];v.nz=nn[2];
                    v.lnx=ln[0];v.lny=ln[1];v.lnz=ln[2];
                    merged->vertices.push_back(v);
                }
                if(src.indices.size()%3U)return;
                for(size_t q=0;q<src.indices.size();q+=3U) {
                    uint32_t x=src.indices[q],y=src.indices[q+1],z=src.indices[q+2];
                    if(x>=src.vertices.size() || y>=src.vertices.size() ||
                       z>=src.vertices.size())return;
                    merged->indices.push_back(vb+x);
                    merged->indices.push_back(vb+(mirror?z:y));
                    merged->indices.push_back(vb+(mirror?y:z));
                }
                for(auto group:src.groups) {
                    if(group.offset>src.indices.size() ||
                       group.count>src.indices.size()-group.offset)return;
                    group.offset+=ib;group.plane_start=group.plane_count=0;
                    group.centroid=gpu_3do_native_transform_point(local,group.centroid);
                    auto lo=group.bounds_min,hi=group.bounds_max;
                    for(unsigned q=0;q<8U;++q) {
                        auto p=gpu_3do_native_transform_point(local,{{
                            q&1U?hi[0]:lo[0],q&2U?hi[1]:lo[1],q&4U?hi[2]:lo[2]}});
                        for(unsigned axis=0;axis<3;++axis) {
                            if(!std::isfinite(p[axis]))return;
                            if(q==0)group.bounds_min[axis]=group.bounds_max[axis]=p[axis];
                            else {
                                group.bounds_min[axis]=(std::min)(group.bounds_min[axis],p[axis]);
                                group.bounds_max[axis]=(std::max)(group.bounds_max[axis],p[axis]);
                            }
                        }
                    }
                    merged->groups.push_back(group);
                }
            }
            if(merged->indices.empty() || (!geometry_only &&
               merged->indices.size()/3U<unsigned(the_config->impostor_min_mesh_triangles)))return;
            if(geometry_only) {
                auto dedup=[](auto &refs) {
                    std::sort(refs.begin(),refs.end());
                    refs.erase(std::unique(refs.begin(),refs.end()),refs.end());
                };
                dedup(merged->material_refs);dedup(merged->solid_material_refs);
            }
            whole_impostor_source source{};
            if(geometry_only) {
                // Bound additional CPU geometry memory in the 32-bit process.
                constexpr uint64_t budget=128ULL*1024U*1024U;
                source.owned_bytes=uint64_t(merged->vertices.capacity())*sizeof(gpu_3do_vertex)+
                    uint64_t(merged->indices.capacity())*sizeof(uint32_t)+
                    uint64_t(merged->groups.capacity())*sizeof(gpu_3do_group)+
                    uint64_t(merged->material_refs.capacity()+merged->solid_material_refs.capacity())*sizeof(std::pair<uintptr_t,int32_t>);
                uint64_t used=0;
                for(auto const &entry:whole_impostor_sources)used+=entry.second.owned_bytes;
                if(source.owned_bytes>budget || used>budget-source.owned_bytes)return;
            }
            source.id=next_gpu_id++;source.geometry=std::move(merged);
            found=whole_impostor_sources.emplace(key,std::move(source)).first;
            if(geometry_only && the_config->profile_renderer)++baked_geometry_sources;
            if((!geometry_only || publish_impostor) && the_config->profile_renderer)
                LOG_INFO("IMPOSTOR whole source id=",found->second.id,
                         " 3do=",active_native_debug_model_filename(),
                         " nodes=",end-first," triangles=",found->second.geometry->indices.size()/3U);
        }
        found->second.last_used=gpu_frame_serial;
        if(geometry_only && !publish_impostor)return;
        gpu_3do_instance proxy{};
        proxy.id=found->second.id;proxy.geometry=found->second.geometry;
        proxy.transform=root;proxy.shadow_owner=seed.shadow_owner;
        proxy.owning_thing_lod_bias=seed.owning_thing_lod_bias;
        proxy.ambient=seed.ambient;proxy.effective_light_mode=seed.effective_light_mode;
        proxy.colormap_tint=seed.colormap_tint;
        proxy.sector_tint=seed.sector_tint;
        proxy.sector_tint_valid=seed.sector_tint_valid;
        proxy.impostor_owner_eligible=true;
        proxy.owning_thing_world_position=seed.owning_thing_world_position;
        proxy.owning_thing_world_position_valid=seed.owning_thing_world_position_valid;
        pending_impostor_models.push_back(std::move(proxy));
        uint32_t const slot=uint32_t(pending_impostor_models.size());
        for(size_t k=first;k<end;++k)pending_gpu_instances[k].impostor_model_slot=slot;
    }
    jkgm::gpu_3do_native_stats gpu_native_stats;
    // Soft-cap sweep is at most once per frame, never per Thing instance.
    // The shared_ptr on pending instances preserves current-frame geometry.
    // Geometry IDs are not reused; GL owns independently expiring uploads.
    void gpu_mesh_cache_make_room()
    {
        if(gpu_mesh_cache.size()<jkgm::gpu_mesh_cache_soft_limit ||
           gpu_mesh_cache_last_trim_frame==gpu_frame_serial)
            return;
        gpu_mesh_cache_last_trim_frame=gpu_frame_serial;
        auto const r=jkgm::trim_gpu_mesh_cache_under_pressure(
            gpu_mesh_cache,gpu_frame_serial);
        if(the_config && the_config->profile_renderer) {
            gpu_native_stats.cache_evictions+=r.evicted;
            gpu_native_stats.cache_trim_deferred+=r.deferred?1U:0U;
        }
    }
    void gpu_mesh_cache_inserted()
    {
        gpu_mesh_cache_peak=(std::max)(gpu_mesh_cache_peak,
                                        gpu_mesh_cache.size());
    }
    // Mutually exclusive signature triggers, including hashes requested
    // by the independent planar camera (shared CPU cache and revision path).
    void gpu_mesh_hash_reason(bool existing,bool header_ready,
                              bool revision_fastpath,
                              uint64_t checked_generation,
                              uint64_t current_generation,
                              bool material_changed=false)
    {
        if(!the_config || !the_config->profile_renderer)return;
        if(!existing)++gpu_native_stats.cache_hash_new;
        else if(!header_ready)++gpu_native_stats.cache_hash_header;
        else if(!revision_fastpath)++gpu_native_stats.cache_hash_fallback;
        else if(material_changed ||
                checked_generation!=current_generation)
            ++gpu_native_stats.cache_hash_revision;
    }
    jkgm::gpu_mat_ready_cache gpu_mat_residency;
    std::atomic<uint64_t> native_mat_upload_generation{1};
    // Debug-only fallback names, capped to avoid filling the performance log
    // with transient meshes. This never runs in normal gameplay.
    std::unordered_set<std::string> gpu_logged_fallbacks;
    // A Camera 3DO that cannot be GPU cached falls into the native
    // (post-processed) execute buffer. Record its failure independently of
    // verbose profiling, so one-line HUD warnings name the real blocker.
    thread_local std::string gpu_last_camera_hud_failure;
    char const *active_native_debug_model_filename()
    {
        if(!active_native_model_filename_ready) {
            active_native_model_filename_ready=true;
            active_native_model_filename.fill(0);
            if(active_native_model_ptr>=0x10000U &&
               gpu_span_readable(
                   reinterpret_cast<void const *>(active_native_model_ptr),
                   32U)) {
                std::memcpy(active_native_model_filename.data(),
                    reinterpret_cast<void const *>(active_native_model_ptr),
                    32U);
                bool printable=active_native_model_filename[0]!=0;
                for(size_t i=0;i<32U && active_native_model_filename[i];++i) {
                    unsigned char const c=static_cast<unsigned char>(
                        active_native_model_filename[i]);
                    if(c<32U || c>126U) {
                        printable=false;
                        break;
                    }
                }
                if(!printable)active_native_model_filename.fill(0);
            }
        }
        return active_native_model_filename[0]
            ?active_native_model_filename.data():"<unknown>";
    }
    std::string gpu_3do_source_detail(native_mesh const &m)
    {
        std::ostringstream out;
        out<<"3do="<<active_native_debug_model_filename()
           <<" model_ptr="<<active_native_model_ptr
           <<" mesh="<<std::string(
                m.name,std::find(m.name,m.name+sizeof(m.name),'\0'))
           <<" mesh_index="<<m.mesh_index
           <<" mesh_faces_ptr="<<reinterpret_cast<uintptr_t>(m.faces)
           <<" rdthing="<<active_native_rdthing_ptr;
        return out.str();
    }
    void gpu_log_fallback(native_mesh const &m,std::string const &reason)
    {
        if(active_native_model_camera_hud)
            gpu_last_camera_hud_failure=reason;
        if(!the_config)return;
        bool const verbose=the_config->profile_renderer_verbose;
        // Ordinary profiling emits a small diagnostic sample once every
        // 120 frames, including recurring failures that occurred long after
        // the initial MAT warm-up. No mesh-name exclusions or hot-path log
        // allocations on other frames.
        bool const sample=the_config->profile_renderer &&
            (gpu_frame_serial%120U)==0U;
        if(!verbose && !sample)return;
        auto const end=std::find(m.name,m.name+sizeof(m.name),'\0');
        std::string const name(m.name,end);
        if(name.empty())return;
        // A mesh name is not unique, even within the same .3do.
        auto const key=std::to_string(active_native_model_ptr)+"|"+
            std::to_string(reinterpret_cast<uintptr_t>(m.faces))+"|"+
            std::to_string(m.mesh_index)+"|"+reason;
        if(sample) {
            static uint64_t sampled_frame=0;
            static std::unordered_set<std::string> sampled;
            if(sampled_frame!=gpu_frame_serial) {
                sampled.clear();
                sampled_frame=gpu_frame_serial;
            }
            if(sampled.size()<12U && sampled.insert(key).second)
                LOG_INFO("GPU 3DO periodic fallback ",
                         gpu_3do_source_detail(m),
                         " reason=",reason," vertices=",m.num_vertices,
                         " faces=",m.num_faces," geo=",m.geometry_mode,
                         " light=",m.lighting_mode);
        }
        if(verbose && gpu_logged_fallbacks.size()<80U &&
           gpu_logged_fallbacks.insert(key).second)
            LOG_INFO("GPU 3DO fallback ",gpu_3do_source_detail(m),
                     " reason=",reason," vertices=",m.num_vertices," faces=",m.num_faces);
    }

    bool gpu_span_readable(void const *p,size_t len) {
        if(!p || len==0 || len>4*1024*1024) return false;
        uintptr_t const start=reinterpret_cast<uintptr_t>(p);
        if(start<0x10000U || start>0x7fffffffU ||
           start+len<start) return false;
        // Native 3DOs repeatedly reference the same readable allocations.
        // Cache only positively validated regions within the current GPU
        // frame; never cache failures and never reuse across frames.
        // Direct-mapped slots bound memory and avoid a map allocation.
        struct readable_region {
            uint64_t frame=0;
            uintptr_t page=0,begin=0,end=0;
        };
        static thread_local std::array<readable_region,2048> regions{};
        uintptr_t const page=start>>12;
        readable_region *entry=&regions[(page*2654435761U)&(regions.size()-1)];
        if(entry->frame==gpu_frame_serial && entry->page==page &&
           start>=entry->begin && start<entry->end) {
            if(the_config && the_config->profile_renderer)
                ++gpu_native_stats.native_span_cache_hits;
            return start+len<=entry->end;
        }
        MEMORY_BASIC_INFORMATION mbi{};
        if(the_config && the_config->profile_renderer)
            ++gpu_native_stats.native_span_queries;
        if(VirtualQuery(p,&mbi,sizeof(mbi))==0 || mbi.State!=MEM_COMMIT ||
           (mbi.Protect&(PAGE_GUARD|PAGE_NOACCESS))) return false;
        auto const begin=reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        auto const end=begin+mbi.RegionSize;
        if(entry && end>begin) {
            *entry={gpu_frame_serial,start>>12,begin,end};
        }
        return start+len<=end;
    }

    // An unflagged 3DO face can still have translucency in its MAT cel.
    // Build a separate draw range for those faces so alpha ordering can be
    // corrected later without ever changing the persistent index buffer.
    bool gpu_3do_face_may_have_alpha(native_face const &face)
    {
        if((face.type&0x2U)!=0) return true;
        if(!face.material) return false;
        using namespace jkgm::engine_material_debug;
        // The snapshot builder runs this for EVERY face. Use the same
        // per-frame native-memory validation as ordinary GPU mesh reads:
        // native MAT/texinfo/texture objects often share memory regions.
        // Preserve the original full-struct readability requirements and
        // conservative alpha fallback on invalid data.
        auto const read_cached=[](uintptr_t ptr,auto &out) {
            if(!gpu_span_readable(reinterpret_cast<void const *>(ptr),
                                  sizeof(out)))return false;
            std::memcpy(&out,reinterpret_cast<void const *>(ptr),sizeof(out));
            return true;
        };
        native_material mat{};
        if(!read_cached(reinterpret_cast<uintptr_t>(face.material),mat) ||
           mat.num_texinfo==0 || mat.num_texinfo>16)
            return true; // uncertain: don't join its faces
        int32_t cel=static_cast<int32_t>(face.cel);
        if(cel<0) cel=static_cast<int32_t>(mat.current_cel);
        cel=std::max(0,std::min(cel,static_cast<int32_t>(mat.num_texinfo)-1));
        native_texinfo info{};
        if(!read_cached(mat.texinfo[cel],info) || !info.texture)
            return true;
        // Only the first native_texture header word is needed for alpha,
        // but validate the complete struct just as read_object did.
        if(!gpu_span_readable(reinterpret_cast<void const *>(
                uintptr_t(info.texture)),sizeof(native_texture)))return true;
        uint32_t texture_flags=0;
        std::memcpy(&texture_flags,reinterpret_cast<void const *>(
                        uintptr_t(info.texture)),sizeof(texture_flags));
        return (texture_flags&1U)!=0;
    }

    // JK23 rdColormap_SetCurrent (0x442760) stores current/identity CMP
    // pointers in 0x73A410/0x73A414. A non-identity CMP uses the three
    // float header tint values at rdColormap+0x24 (32-byte name prefix).
    std::array<float,3> read_gpu_3do_colormap_tint()
    {
        constexpr std::array<float,3> white{{1.0f,1.0f,1.0f}};
        static bool const supported=[] {
            constexpr uint8_t bytes[]{0x8b,0x44,0x24,0x04,0x8b,0x0d,
                0x10,0xa4,0x73,0x00,0x3b,0xc8,0x74,0x05};
            auto const *p=reinterpret_cast<void const *>(0x00442760U);
            return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==
                       0x00400000U && gpu_span_readable(p,sizeof(bytes)) &&
                   std::memcmp(p,bytes,sizeof(bytes))==0;
        }();
        if(!supported) return white;
        uint32_t current=0,identity=0;
        std::memcpy(&current,reinterpret_cast<void const *>(0x0073A410U),4);
        std::memcpy(&identity,reinterpret_cast<void const *>(0x0073A414U),4);
        if(!current || current==identity) return white;
        if(!gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(current)),
                              jkgm::jk_cmp_colors_offset))
            return white;
        std::array<float,3> tint{};
        std::memcpy(tint.data(),
                    reinterpret_cast<uint8_t const *>(uintptr_t(current))+
                        jkgm::jk_cmp_tint_offset,12);
        return jkgm::gpu_3do_cmp_tint(false,tint);
    }

    // When bypassing rdModel3_DrawMesh, its built-in sphere/frustum cull
    // would otherwise disappear: this previously queued *every* mesh,
    // including thousands well outside the camera view.
    native_mesh_frustum_state read_native_mesh_frustum()
    {
        native_mesh_frustum_state result{};
        constexpr uintptr_t camera_global=0x0073A418U;
        if(!gpu_span_readable(reinterpret_cast<void const *>(camera_global),
                              sizeof(uintptr_t))) return {};
        uintptr_t cam_ptr=0;
        std::memcpy(&cam_ptr,reinterpret_cast<void const *>(camera_global),
                    sizeof(cam_ptr));
        if(cam_ptr<0x10000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(cam_ptr),0x4c))
            return {};
        uintptr_t frustum_ptr=0;
        
        std::memcpy(&result.project_type,reinterpret_cast<void const *>(cam_ptr),4);
        std::memcpy(&frustum_ptr,
                    reinterpret_cast<void const *>(cam_ptr+0x48U),sizeof(frustum_ptr));
        if(frustum_ptr<0x10000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(frustum_ptr),
                              sizeof(jkgm::gpu_3do_native_frustum)))
            return {};
        std::memcpy(&result.frustum,reinterpret_cast<void const *>(frustum_ptr),
                    sizeof(result.frustum));
        result.valid=true;
        return result;
    }

    bool gpu_mesh_outside_prepared_frustum(float radius,float const *world,
                                           jkgm::engine_camera const &camera,
                                           native_mesh_frustum_state const &state) {
        if(!state.valid)return false;
        float const dx=world[9]-camera.position[0];
        float const dy=world[10]-camera.position[1];
        float const dz=world[11]-camera.position[2];
        float const x=dx*camera.right[0]+dy*camera.right[1]+dz*camera.right[2];
        float const y=dx*camera.forward[0]+dy*camera.forward[1]+dz*camera.forward[2];
        float const z=dx*camera.up[0]+dy*camera.up[1]+dz*camera.up[2];
        // JK's mesh radius is in local units. Account conservatively for
        // scaled placement matrices and avoid rejecting borderline meshes.
        float max_axis_scale=1.0f;
        for(int axis=0;axis<3;axis++) {
            int const i=axis*3;
            float const scale=std::sqrt(world[i]*world[i]+
                                        world[i+1]*world[i+1]+
                                        world[i+2]*world[i+2]);
            if(std::isfinite(scale)) max_axis_scale=std::max(max_axis_scale,scale);
        }
        return jkgm::gpu_3do_sphere_outside(
            state.frustum,state.project_type==1,x,y,z,radius*max_axis_scale+0.02f);
    }

    bool gpu_mesh_outside_native_frustum(native_mesh const &m,void const *matrix,
                                         jkgm::engine_camera const &camera)
    {
        if(!gpu_span_readable(matrix,12*sizeof(float))) return false;
        // Bind directly to the draw-local snapshot when available.
        // The separate fallback storage lives until this mesh test returns.
        native_mesh_frustum_state fallback;
        auto const &state=active_model_mesh_state
            ?active_model_mesh_state->frustum.get_ref(read_native_mesh_frustum)
            :(fallback=read_native_mesh_frustum());
        if(!state.valid)return false;
        float world[12];
        std::memcpy(world,matrix,sizeof(world));
        return gpu_mesh_outside_prepared_frustum(m.radius,world,camera,state);
    }

    // Local positions are used for per-vertex illumination, so they travel
    // with the cached mesh while the current Thing's lights are uniforms.
    // The inverse works for the reflected/mirrored R/F/U bases JK permits.
    // Retain every intersecting valid native camera light in native order.
    native_camera_light_header read_native_camera_light_header() {
            native_camera_light_header h{};
            constexpr uintptr_t camera_global=0x0073A418U;
            if(!gpu_span_readable(reinterpret_cast<void const *>(camera_global),4))
                return h;
            uintptr_t camera=0;
            std::memcpy(&camera,reinterpret_cast<void const *>(camera_global),4);
            if(camera<0x10000U ||
               !gpu_span_readable(reinterpret_cast<void const *>(camera),0x464U))
                return h;
            h.camera=camera;
            std::memcpy(&h.ambient,reinterpret_cast<void const *>(camera+0x54),4);
            std::memcpy(&h.count,reinterpret_cast<void const *>(camera+0x58),4);
            std::memcpy(&h.attenuation,reinterpret_cast<void const *>(camera+0x45c),4);
            return h;
    }
    bool snapshot_gpu_3do_lighting(native_mesh const &m,
                                    float const *placement,
                                    jkgm::gpu_3do_instance &instance,
                                    bool world_space=false)
    {
        bool const share=active_model_mesh_state &&
            active_model_mesh_state->share_direct_lighting;
        auto const header=share
            ?active_model_mesh_state->light_header.get(read_native_camera_light_header):read_native_camera_light_header();
        uintptr_t const camera=header.camera;
        if(!camera)return false;
        float ambient=header.ambient,attenuation=header.attenuation;
        int32_t count=header.count;
        // Corrupted light metadata may reduce illumination, never geometry.
        if(!std::isfinite(ambient)) {
            ambient=instance.ambient;
            ++gpu_native_stats.light_records_skipped;
        }
        if(!std::isfinite(attenuation) || attenuation<0.0f ||
           attenuation>100.0f) {
            attenuation=0.0f;
            ++gpu_native_stats.light_records_skipped;
        }
        if(count<0 || count>64) {
            count=std::max(0,std::min(count,64));
            ++gpu_native_stats.light_records_skipped;
        }
        instance.ambient=jkgm::clamp_authored_light(
            ambient,the_config && the_config->enable_baked_overbright);
        instance.attenuation=attenuation;
        if(count==0)return true;

        float const rx=placement[0],ry=placement[1],rz=placement[2];
        float const fx=placement[3],fy=placement[4],fz=placement[5];
        float const ux=placement[6],uy=placement[7],uz=placement[8];
        float const cfx=fy*uz-fz*uy,cfy=fz*ux-fx*uz,cfz=fx*uy-fy*ux;
        float const det=rx*cfx+ry*cfy+rz*cfz;
        bool const invertible=std::isfinite(det) && std::fabs(det)>1.e-6f;
        bool nonrigid=!invertible ||
            std::fabs(std::fabs(det)-1.0f)>0.05f;
        float max_axis_scale=1.0f;
        for(int axis=0;axis<3;++axis) {
            int const i=axis*3;
            float const len=placement[i]*placement[i]+
                placement[i+1]*placement[i+1]+
                placement[i+2]*placement[i+2];
            if(!world_space && !std::isfinite(len)) {
                ++gpu_native_stats.light_records_skipped;
                return true; // use baked/ambient lighting on invalid basis
            }
            if(std::fabs(len-1.0f)>0.05f)nonrigid=true;
            max_axis_scale=std::max(max_axis_scale,std::sqrt(len));
        }
        if(!world_space && !invertible) {
            ++gpu_native_stats.light_records_skipped;
            return true; // no inverse for light positions; keep the 3DO
        }
        float const mesh_reach=std::max(0.0f,m.radius)*max_axis_scale;
        std::array<jkgm::gpu_3do_light,64> candidates{};
        unsigned eligible=0,skipped=0;
        // Read native light records once per prepared model draw, not
        // once per mesh. Preserve the original order, ID, type, malformed
        // record accounting and mesh-local sphere/inverse-transform tests.
        auto read_light=[camera](size_t i) {
            using R=native_camera_light_record;
            R record{};
            uintptr_t light=0;
            std::memcpy(&light,
                reinterpret_cast<void const *>(camera+0x5c+4*i),4);
            if(light<0x10000U ||
               !gpu_span_readable(reinterpret_cast<void const *>(light),0x30))
                return record;
            uint32_t enabled=0;
            std::memcpy(&record.id,reinterpret_cast<void const *>(light),4);
            std::memcpy(&record.type,reinterpret_cast<void const *>(light+4),4);
            std::memcpy(&enabled,reinterpret_cast<void const *>(light+8),4);
            std::memcpy(&record.strength,reinterpret_cast<void const *>(light+0x18),4);
            std::memcpy(&record.radius,reinterpret_cast<void const *>(light+0x28),4);
            if(record.id>=64 || !std::isfinite(record.strength) ||
               !std::isfinite(record.radius))return record;
            if(!enabled || record.strength<=0.0f || record.radius<=0.0f) {
                record.state=R::status::inactive;
                return record;
            }
            std::memcpy(record.position.data(),
                reinterpret_cast<void const *>(camera+0x15c+record.id*12),12);
            for(float v:record.position)if(!std::isfinite(v))return record;
            record.state=R::status::active;
            return record;
        };
        auto const *records=share
            ?&active_model_mesh_state->light_records.get(size_t(count),read_light):nullptr;
        for(int i=0;i<count;++i) {
            auto const record=records?(*records)[size_t(i)]:read_light(size_t(i));
            if(record.state==native_camera_light_record::status::malformed) {
                ++skipped;continue;
            }
            if(record.state==native_camera_light_record::status::inactive)continue;
            uint32_t const id=record.id;
            int32_t const type=record.type;
            float const strength=record.strength,radius=record.radius;
            float const dx=record.position[0]-placement[9];
            float const dy=record.position[1]-placement[10];
            float const dz=record.position[2]-placement[11];
            float const distance_sq=dx*dx+dy*dy+dz*dz;
            float const reach=radius+mesh_reach;
            if(!world_space && distance_sq>reach*reach)continue;
            // Unsupported light types cannot be approximated as point
            // sources. Ignore that one light; never reject the whole mesh.
            if(type<0 || type>2) {
                ++skipped;continue;
            }
            jkgm::gpu_3do_light candidate{};
            candidate.local_position=world_space?record.position:std::array<float,3>{
                (dx*cfx+dy*cfy+dz*cfz)/det,
                (rx*(dy*uz-dz*uy)+ry*(dz*ux-dx*uz)+
                 rz*(dx*uy-dy*ux))/det,
                (rx*(fy*dz-fz*dy)+ry*(fz*dx-fx*dz)+
                 rz*(fx*dy-fy*dx))/det
            };
            bool valid=true;
            for(float v:candidate.local_position)
                valid=valid && std::isfinite(v);
            if(!valid) {++skipped;continue;}
            candidate.radius=radius;
            candidate.intensity=strength;
            candidate.native_id=id;
            candidates[eligible]=candidate;
            ++eligible; // <= 64, by validated native camera capacity
        }
        instance.resize_lights(eligible);
        std::copy_n(candidates.begin(),eligible,instance.lights.begin());
        instance.nonrigid_light_transform=!world_space && eligible>0 && nonrigid;
        gpu_native_stats.light_records_skipped+=skipped;
        return true;
    }

    // Memoize readable virtual-memory regions while hashing a mesh. All face
    // corner index arrays generally live in one/few allocation regions; avoid
    // two expensive VirtualQuery calls per face on every animation frame.
    struct gpu_source_readable_regions {
        struct region { uintptr_t begin=0,end=0; };
        std::array<region,16> regions{};
        size_t next=0;
        bool readable(void const *ptr,size_t length) {
            if(!ptr || length==0 || length>4*1024*1024) return false;
            uintptr_t const address=reinterpret_cast<uintptr_t>(ptr);
            if(address<0x10000U || address>0x7fffffffU ||
               address+length<address) return false;
            for(auto const &r:regions) {
                if(address>=r.begin && address+length<=r.end) return true;
            }
            MEMORY_BASIC_INFORMATION info{};
            if(VirtualQuery(ptr,&info,sizeof(info))==0 ||
               info.State!=MEM_COMMIT ||
               (info.Protect&(PAGE_GUARD|PAGE_NOACCESS))) return false;
            uintptr_t const begin=reinterpret_cast<uintptr_t>(info.BaseAddress);
            uintptr_t const end=begin+info.RegionSize;
            if(end<begin || address+length>end) return false;
            regions[next++%regions.size()]={begin,end};
            return true;
        }
    };

    uint64_t elapsed_native_ns(std::chrono::steady_clock::time_point start);

    // COG clear/reload may decommit rdMesh memory within the frame.
    // Revalidate actual pages on the mesh's next use.
    bool gpu_mutation_span_readable(void const *ptr,size_t bytes)
    {
        if(!ptr || bytes==0U)return false;
        uintptr_t const start=reinterpret_cast<uintptr_t>(ptr);
        if(start+bytes<start)return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if(VirtualQuery(ptr,&mbi,sizeof(mbi))==0 ||
           mbi.State!=MEM_COMMIT ||
           (mbi.Protect&(PAGE_GUARD|PAGE_NOACCESS)))
            return false;
        uintptr_t const base=reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if(mbi.RegionSize>std::numeric_limits<uintptr_t>::max()-base)
            return false;
        return start>=base && start+bytes<=base+mbi.RegionSize;
    }

    // On-demand face-MAT comparison for USED cached meshes after a COG
    // material mutation, never a global cache scan.
    bool gpu_mesh_material_signature(native_mesh const &m,uint64_t &value)
    {
        if(m.num_faces<0 || m.num_faces>65536 ||
           (m.num_faces && !gpu_mutation_span_readable(
                m.faces,size_t(m.num_faces)*sizeof(native_face))))
            return false;
        jkgm::gpu_3do_byte_signature h;
        h.add(m.num_faces);
        for(int i=0;i<m.num_faces;++i) {
            native_face f{};
            std::memcpy(&f,m.faces+size_t(i)*sizeof(f),sizeof(f));
            h.add(f.material);
            h.add(f.cel);
        }
        value=h.value;
        return true;
    }

    // A full source hash after SetModelMesh/Clear/Reload must not trust
    // the ordinary positive VirtualQuery memo if the COG handler decommitted
    // an old buffer earlier in the SAME native frame. These checks happen
    // only for meshes actually reached by a camera, never for the cache.
    bool gpu_mesh_dirty_source_readable(native_mesh const &m,
                                        float const *rgb)
    {
        return m.num_vertices>=3 && m.num_vertices<=65536 &&
            m.num_faces>=1 && m.num_faces<=65536 &&
            gpu_mutation_span_readable(
                m.vertices,size_t(m.num_vertices)*3*sizeof(float)) &&
            gpu_mutation_span_readable(
                m.faces,size_t(m.num_faces)*sizeof(native_face)) &&
            (!rgb || gpu_mutation_span_readable(
                rgb,size_t(m.num_vertices)*3*sizeof(float))) &&
            (!m.uvs || m.num_uvs<=0 || m.num_uvs>65536 ||
             gpu_mutation_span_readable(
                m.uvs,size_t(m.num_uvs)*2*sizeof(float))) &&
            (!m.vertex_lights || gpu_mutation_span_readable(
                m.vertex_lights,size_t(m.num_vertices)*sizeof(float))) &&
            (!m.normals || gpu_mutation_span_readable(
                m.normals,size_t(m.num_vertices)*3*sizeof(float)));
    }

    // Called for one USED mesh when a face material mutation epoch changed.
    // MAT edits are frequent and cheap to verify: avoid hashing all vertex,
    // UV, normal and lighting buffers unless this material signature differs.
    bool gpu_mesh_lazy_material_changed(native_mesh const &m,
                                        cached_gpu_mesh &cached,
                                        uint64_t material_generation)
    {
        bool const profiling=the_config && the_config->profile_renderer;
        auto const start=profiling ? std::chrono::steady_clock::now()
                                   : std::chrono::steady_clock::time_point{};
        uint64_t signature=0;
        bool const changed=!gpu_mesh_material_signature(m,signature) ||
                           signature!=cached.material_signature;
        if(!changed)cached.material_checked_generation=material_generation;
        if(profiling) {
            ++gpu_native_stats.mutation_scans;
            ++gpu_native_stats.mutation_scanned;
            if(changed)++gpu_native_stats.mutation_invalidated;
            gpu_native_stats.mutation_ns+=elapsed_native_ns(start);
        }
        return changed;
    }

    // A full source signature once per *unique mesh per frame* detects
    // in-place COG/JK.dll changes without relying on a particular verb list.
    // All array reads are guarded; the old cache never noticed writes when
    // allocations, face/vertex counts, and pointers stayed identical.
    bool gpu_mesh_source_signature(native_mesh const &m,
                                   float const *vertex_rgb,uint64_t &value,
                                   char const **failure=nullptr,
                                   uint64_t *material_value=nullptr) {
        auto const reject=[&](char const *reason) {
            if(failure)*failure=reason;
            return false;
        };
        if(m.num_vertices<3 || m.num_vertices>65536 ||
           m.num_faces<1 || m.num_faces>65536)
            return reject("invalid_mesh_counts");
        if(!gpu_span_readable(m.vertices,size_t(m.num_vertices)*3*sizeof(float)) ||
           !gpu_span_readable(m.faces,size_t(m.num_faces)*sizeof(native_face)) ||
           (vertex_rgb && !gpu_span_readable(
               vertex_rgb,size_t(m.num_vertices)*3*sizeof(float))))
            return reject("unreadable_required_mesh_arrays");

        jkgm::gpu_3do_byte_signature h;
        jkgm::gpu_3do_byte_signature materials;
        materials.add(m.num_faces);
        h.add(m.vertices);h.add(m.faces);h.add(m.uvs);
        h.add(m.vertex_lights);h.add(m.normals);h.add(vertex_rgb);
        h.add(m.num_vertices);h.add(m.num_faces);h.add(m.num_uvs);
        h.add(m.geometry_mode);h.add(m.lighting_mode);
        h.add_bytes(m.vertices,size_t(m.num_vertices)*3*sizeof(float));
        if(vertex_rgb)
            h.add_bytes(vertex_rgb,size_t(m.num_vertices)*3*sizeof(float));

        // Optional arrays must match snapshot_gpu_mesh's fallback rules.
        // A missing/unreadable UV array produces a solid-color face; absent
        // smooth normals use the face normal for non-Gouraud lighting.
        // Hash usable bytes only, but always hash their source pointers and
        // counts above: if an array becomes readable, the signature changes.
        bool const has_uvs=m.uvs && m.num_uvs>0 && m.num_uvs<=65536 &&
            gpu_span_readable(m.uvs,size_t(m.num_uvs)*2*sizeof(float));
        if(has_uvs)
            h.add_bytes(m.uvs,size_t(m.num_uvs)*2*sizeof(float));
        if(m.vertex_lights &&
           gpu_span_readable(m.vertex_lights,
                             size_t(m.num_vertices)*sizeof(float)))
            h.add_bytes(m.vertex_lights,
                        size_t(m.num_vertices)*sizeof(float));
        if(m.normals &&
           gpu_span_readable(m.normals,size_t(m.num_vertices)*3*sizeof(float)))
            h.add_bytes(m.normals,size_t(m.num_vertices)*3*sizeof(float));

        gpu_source_readable_regions readable;
        for(int i=0;i<m.num_faces;i++) {
            native_face f{};
            std::memcpy(&f,m.faces+size_t(i)*sizeof(f),sizeof(f));
            h.add(f.num);h.add(f.type);h.add(f.geo);h.add(f.light);
            h.add(f.count);h.add(f.pos_indices);
            h.add(f.uv_indices);h.add(f.material);h.add(f.cel);
            materials.add(f.material);materials.add(f.cel);
            h.add(f.uv_x);h.add(f.uv_y);h.add(f.extra_light);
            h.add_bytes(f.normal,sizeof(f.normal));
            // Modes 0..2 have no triangles in JK hardware rendering.
            // Their face arrays need not be readable until GeoMode changes.
            if(f.geo<=2U) continue;
            if(f.count<3 || f.count>128)
                return reject("invalid_drawable_face_corner_count");
            size_t const bytes=size_t(f.count)*sizeof(int);
            if(!readable.readable(f.pos_indices,bytes))
                return reject("unreadable_drawable_face_indices");
            h.add_bytes(f.pos_indices,bytes);
            // Invalid optional UVs downgrade this face to solid mode during
            // the snapshot. Do not reject the entire source signature.
            if(has_uvs && f.geo==4U && f.uv_indices &&
               readable.readable(f.uv_indices,bytes))
                h.add_bytes(f.uv_indices,bytes);
        }
        value=h.value;
        if(material_value)*material_value=materials.value;
        return true;
    }

    std::shared_ptr<jkgm::gpu_3do_geometry const>
    snapshot_gpu_mesh(native_mesh const &m, float const *vertex_rgb,
                      char const **failure,std::string *failure_detail=nullptr) {
        auto const reject=[&](char const *reason)
            ->std::shared_ptr<jkgm::gpu_3do_geometry const> {
            if(failure) *failure=reason;
            return {};
        };
        if(m.num_vertices<3 || m.num_vertices>65536 || m.num_faces<1 ||
           m.num_faces>65536 ||
           !gpu_span_readable(m.vertices,size_t(m.num_vertices)*12) ||
           !gpu_span_readable(m.faces,size_t(m.num_faces)*sizeof(native_face)) ||
           (vertex_rgb &&
            !gpu_span_readable(vertex_rgb,size_t(m.num_vertices)*3*sizeof(float))))
            return reject("invalid_mesh_counts_or_memory");
        // Sith stores positions and UVs in separate arrays. Faces index them
        // independently, so split each face corner rather than indexing
        // positions directly: otherwise textured seams get corrupted.
        bool const has_uvs=m.uvs && m.num_uvs>0 &&
            m.num_uvs<=65536 &&
            gpu_span_readable(m.uvs,size_t(m.num_uvs)*2*sizeof(float));
        // The patched JK pipeline forwards per-vertex smooth normals to its
        // G-buffer even when a face does not use Gouraud lighting. The GPU
        // path should use those same normals for SSAO; face normals make AO
        // artificially dark along low-poly boundaries.
        bool const has_smooth_normals=m.normals &&
            gpu_span_readable(m.normals,size_t(m.num_vertices)*12);
        float const *uv_src=has_uvs
            ? static_cast<float const *>(m.uvs) : nullptr;
        auto g=std::make_shared<jkgm::gpu_3do_geometry>();
        for(int f=0;f<m.num_faces;f++) {
            native_face face{};
            std::memcpy(&face,m.faces+size_t(f)*sizeof(face),sizeof(face));
            if(!jkgm::gpu_3do_supports_face_mode(static_cast<int>(face.geo)))
                return reject("invalid_face_mode_or_face_indices");
            // Invisible/point/wireframe faces contribute no hardware
            // geometry, materials, decals or shadow casters. Never let them
            // invalidate the rest of a mixed-GeoMode mesh.
            if(!jkgm::gpu_3do_face_mode_draws_filled(
                   static_cast<int>(face.geo))) continue;
            if(face.count<3 || face.count>128 ||
               !gpu_span_readable(face.pos_indices,size_t(face.count)*4) ||
               !std::isfinite(face.uv_x) || !std::isfinite(face.uv_y))
                return reject("invalid_face_mode_or_face_indices");
            bool const face_uv=face.geo>=4 && uv_src && face.uv_indices &&
                gpu_span_readable(face.uv_indices,size_t(face.count)*4);
            // Native JK switches to solid mode when UVs are absent.
            bool const solid_face=face.geo==3 || !face_uv;
            // Native JK caps face/mesh lighting requests to Gouraud 3.
            // Values above 3 must not prevent GPU caching valid faces.
            if(m.lighting_mode<0 || !std::isfinite(face.extra_light))
                return reject("invalid_mesh_or_face_light_mode");
            // Preserve force-unlit faces as a shader sentinel (4), since
            // they override even a FullyLit per-Thing lighting cap.
            // Clamp authored lighting to Gouraud 3 at both mesh and
            // face levels; the sentinel 4 is reserved solely for JK's
            // force-unlit face flag (0x10), not source mode 4+.
            int const mode=(face.type&0x10U)!=0 ? 4
                : std::min(std::min(m.lighting_mode,3),
                           static_cast<int>(std::min(face.light,3U)));
            if(mode==3 && (!m.vertex_lights || !has_smooth_normals ||
               !gpu_span_readable(m.vertex_lights,size_t(m.num_vertices)*4)))
                return reject("missing_gouraud_normals_or_lights");
            uint32_t const base=static_cast<uint32_t>(g->vertices.size());
            int const anchor_index=face.pos_indices[0];
            if(anchor_index<0 || anchor_index>=m.num_vertices)
                return reject("invalid_anchor_index");
            auto const anchor=m.vertices+size_t(anchor_index)*3;
            for(uint32_t v=0;v<face.count;v++) {
                int const pi=face.pos_indices[v];
                if(pi<0 || pi>=m.num_vertices)
                    return reject("invalid_position_index");
                auto const i=size_t(pi)*3;
                float u=0,vtex=0;
                if(face_uv) {
                    int const uv_idx=face.uv_indices[v];
                    if(uv_idx<0 || uv_idx>=m.num_uvs)
                        return reject("invalid_uv_index");
                    u=uv_src[size_t(uv_idx)*2]+face.uv_x;
                    vtex=uv_src[size_t(uv_idx)*2+1]+face.uv_y;
                }
                // Reuse the saved smooth normal for the AO G-buffer in
                // every lighting mode, while the lighting shader continues
                // to use the flat face normal for diffuse/non-Gouraud modes.
                auto const light_normal=has_smooth_normals
                    ? static_cast<float const *>(m.normals)+i : face.normal;
                float const static_light=mode==3 ? jkgm::clamp_authored_light(
                    static_cast<float const *>(m.vertex_lights)[pi],
                    the_config && the_config->enable_baked_overbright) : 0.0f;
                // jkgm.exe's .rgbx extension stores one immutable float3
                // per source vertex at mesh+0x6c. Native D3D packs each
                // channel as floor(clamp(x,0,1)*255+0.5). Match that
                // rounding before shader interpolation and multiplication.
                float rgb[3]={1.0f,1.0f,1.0f};
                if(vertex_rgb) {
                    for(int channel=0;channel<3;channel++) {
                        float const value=vertex_rgb[i+size_t(channel)];
                        if(!std::isfinite(value))
                            return reject("nonfinite_vertex_rgb");
                        rgb[channel]=std::floor(
                            std::clamp(value,0.0f,1.0f)*255.0f+0.5f)/255.0f;
                    }
                }
                jkgm::gpu_3do_vertex out{
                    m.vertices[i],m.vertices[i+1],m.vertices[i+2],
                    u,vtex,face.normal[0],face.normal[1],face.normal[2],
                    static_light,light_normal[0],light_normal[1],light_normal[2],
                    anchor[0],anchor[1],anchor[2],
                    jkgm::clamp_authored_extra_light(face.extra_light,
                        the_config && the_config->enable_baked_overbright),
                    float(mode),
                    rgb[0],rgb[1],rgb[2]
                };
                for(float vcheck : {out.x,out.y,out.z,out.u,out.v,
                                    out.nx,out.ny,out.nz,out.static_light,
                                    out.lnx,out.lny,out.lnz,
                                    out.fax,out.fay,out.faz,out.face_extra,
                                    out.cr,out.cg,out.cb})
                    if(!std::isfinite(vcheck))
                        return reject("nonfinite_vertex_attribute");
                g->vertices.push_back(out);
            }
            uint32_t const first=static_cast<uint32_t>(g->indices.size());
            // Native rdModel3 can handle outlines that are not convex (and
            // sometimes not perfectly planar). A triangle fan loses those
            // faces. Clip ears in a stable 2D projection instead, preserving
            // each corner's original material UV and native vertex lighting.
            // For invalid outlines, do not invent GPU triangles. The snapshot
            // can omit diagnosed self-intersections individually; other unsafe
            // triangulation errors still reject the mesh.
            std::vector<std::array<float,3>> outline;
            outline.reserve(face.count);
            for(uint32_t v=0;v<face.count;v++) {
                auto const &p=g->vertices[base+v];
                outline.push_back({p.x,p.y,p.z});
            }
            std::array<float,3> effective_normal{{
                face.normal[0],face.normal[1],face.normal[2]}};
            bool const missing_normal=
                (double(face.normal[0])*face.normal[0]+
                 double(face.normal[1])*face.normal[1]+
                 double(face.normal[2])*face.normal[2])<1e-20;
            bool const normal_valid=
                jkgm::gpu_3do_resolve_face_normal(outline,effective_normal);
            if(missing_normal&&normal_valid) {
                // Correct flat lighting, SSAO fallback and shadow face plane
                // together; only an unambiguous oriented area is repaired.
                for(uint32_t v=0;v<face.count;++v) {
                    auto &out=g->vertices[base+v];
                    out.nx=effective_normal[0];
                    out.ny=effective_normal[1];
                    out.nz=effective_normal[2];
                    if(!has_smooth_normals) {
                        out.lnx=effective_normal[0];
                        out.lny=effective_normal[1];
                        out.lnz=effective_normal[2];
                    }
                }
            }
            std::vector<std::array<uint32_t,3>> face_triangles;
            bool nonplanar=false,trimmed_prefix=false;
            char const *tri_reason=nullptr;
            if(!jkgm::gpu_3do_triangulate_face(
                   outline,effective_normal,face_triangles,nonplanar,
                   &tri_reason,&trimmed_prefix)) {
                // Truly zero-width faces produce no filled pixels. Keep
                // caching the remaining mesh faces instead of throwing out
                // an otherwise valid entire 3DO because of one bad face.
                // Self-crossing polygons must NOT take this route.
                if(jkgm::gpu_3do_zero_area_face(outline)) {
                    ++g->zero_area_faces_skipped;
                    if(g->zero_area_faces_skipped==1)
                        g->first_zero_area_face=static_cast<uint32_t>(f);
                    g->vertices.resize(base);
                    continue;
                }
                if(failure_detail) {
                    std::ostringstream details;
                    details<<"face="<<f<<" corners="<<face.count
                           <<" cause="<<(tri_reason?tri_reason:"unknown")
                           <<" normal="<<face.normal[0]<<","
                           <<face.normal[1]<<","<<face.normal[2];
                    for(size_t corner=0;corner<outline.size() && corner<8U;
                        ++corner) {
                        auto const &p=outline[corner];
                        details<<" vertex["<<corner<<"]="<<p[0]<<","
                               <<p[1]<<","<<p[2];
                    }
                    *failure_detail=details.str();
                }
                // A valid but self-crossing authored polygon has no safe
                // filled triangulation. Do not discard its other mesh faces:
                // native fallback for the whole rdMesh is worse than one
                // explicitly diagnosed missing polygon. Memory/index errors
                // and other triangulation failures still reject the mesh.
                if(jkgm::gpu_3do_skip_untriangulable_face(tri_reason)) {
                    ++g->self_intersecting_faces_skipped;
                    if(g->self_intersecting_faces_skipped==1)
                        g->first_self_intersecting_face=static_cast<uint32_t>(f);
                    g->vertices.resize(base);
                    continue;
                }
                return reject("non_simple_or_degenerate_face");
            }
            if(missing_normal&&normal_valid)++g->repaired_zero_normals;
            if(trimmed_prefix)++g->trimmed_repeated_prefix_faces;
            for(auto const &tri:face_triangles) {
                g->indices.push_back(base+tri[0]);
                g->indices.push_back(base+tri[1]);
                g->indices.push_back(base+tri[2]);
            }
            uint32_t const added=static_cast<uint32_t>(g->indices.size())-first;
            std::array<float,3> center{};
            for(uint32_t v=0;v<face.count;v++) {
                auto const &point=g->vertices[base+v];
                center[0]+=point.x/float(face.count);
                center[1]+=point.y/float(face.count);
                center[2]+=point.z/float(face.count);
            }
            // 0x1 means JK must draw both sides. 0x2 enables translucency.
            // Keep translucent faces separately to sort them back-to-front.
            auto const ptr=reinterpret_cast<uintptr_t>(face.material);
            int32_t const cel=static_cast<int32_t>(face.cel);
            uint32_t const flags=face.type&0x3U;
            bool const translucent=(face.type&0x2U)!=0 ||
                (!solid_face && gpu_3do_face_may_have_alpha(face));
            uint32_t const plane_start=static_cast<uint32_t>(g->face_planes.size());
            uint32_t face_plane_count=1U;
            if(nonplanar) {
                // Cull using the exact triangulation's orientations and
                // anchors. Lighting attributes remain authored. If even
                // one triangle is degenerate, leave this face (and any
                // merged range containing it) to GL triangle culling.
                for(auto const &tri:face_triangles) {
                    jkgm::gpu_3do_face_plane plane{};
                    if(!jkgm::gpu_3do_make_triangle_plane(outline[tri[0]],
                           outline[tri[1]],outline[tri[2]],plane)) {
                        g->face_planes.resize(plane_start);
                        break;
                    }
                    g->face_planes.push_back(plane);
                }
                face_plane_count=static_cast<uint32_t>(g->face_planes.size()-plane_start);
            } else {
                g->face_planes.push_back({{anchor[0],anchor[1],anchor[2]},
                                          {effective_normal[0],
                                           effective_normal[1],
                                           effective_normal[2]}});
            }
            std::array<float,3> bounds_lo{{g->vertices[base].x,
                                            g->vertices[base].y,
                                            g->vertices[base].z}};
            auto bounds_hi=bounds_lo;
            for(uint32_t v=1;v<face.count;v++) {
                auto const &p=g->vertices[base+v];
                for(int axis=0;axis<3;axis++) {
                    float const value=axis==0?p.x:(axis==1?p.y:p.z);
                    bounds_lo[axis]=std::min(bounds_lo[axis],value);
                    bounds_hi[axis]=std::max(bounds_hi[axis],value);
                }
            }
            // Ordinary material grouping and GL culling for all emitted
            // triangles. Warped faces now supply individual geometric planes
            // to the same early group test; only invalid plane sets fail open.
            if(!translucent && !g->groups.empty() &&
               g->groups.back().material==ptr &&
               g->groups.back().cel==cel &&
               g->groups.back().face_type==flags &&
               !g->groups.back().nonplanar &&
               g->groups.back().solid_color==solid_face) {
                auto &group=g->groups.back();
                group.count+=added;
                group.plane_count=jkgm::gpu_3do_append_face_plane_count(group.plane_count,face_plane_count);
                for(int axis=0;axis<3;axis++) {
                    group.bounds_min[axis]=std::min(group.bounds_min[axis],
                                                    bounds_lo[axis]);
                    group.bounds_max[axis]=std::max(group.bounds_max[axis],
                                                    bounds_hi[axis]);
                }
            } else {
                g->groups.push_back({first,added,ptr,cel,flags,center,
                                     plane_start,face_plane_count,bounds_lo,bounds_hi,
                                     false,solid_face});
            }
        }
        // Avoid revalidating the same native MAT thousands of times in one
        // frame merely because its faces form many distinct draw groups.
        g->material_refs.reserve(g->groups.size());
        for(auto const &group:g->groups) {
            if(!group.material)continue;
            auto &refs=group.solid_color?g->solid_material_refs:g->material_refs;
            refs.emplace_back(group.material,group.cel);
        }
        auto const deduplicate=[](auto &refs) {
            std::sort(refs.begin(),refs.end());
            refs.erase(std::unique(refs.begin(),refs.end()),refs.end());
        };
        deduplicate(g->material_refs);
        deduplicate(g->solid_material_refs);
        // An all-hidden mesh is a valid cached snapshot, not a failure.
        // The submission path avoids uploading/drawing empty geometry.
        return g;
    }

    // Native source signatures remain address-sensitive for revision and
    // decal validation. The immutable payload key is separate and exact.
    struct shared_mesh_payload {
        uint64_t id=0;
        std::weak_ptr<jkgm::gpu_3do_geometry const> geometry;
    };
    std::map<std::vector<uint8_t>,shared_mesh_payload> shared_mesh_payloads;
    size_t shared_mesh_key_bytes=0;
    uint64_t shared_mesh_hits=0,shared_mesh_builds=0,shared_mesh_uninterned=0,
        shared_mesh_expired=0,shared_mesh_last_sweep=0;
    constexpr size_t shared_mesh_key_budget=16U*1024U*1024U;
    void trim_shared_mesh_payloads() {
        if(shared_mesh_last_sweep==gpu_frame_serial)return;
        shared_mesh_last_sweep=gpu_frame_serial;
        for(auto it=shared_mesh_payloads.begin();it!=shared_mesh_payloads.end();) {
            if(it->second.geometry.expired()) {
                shared_mesh_key_bytes-=it->first.capacity();
                it=shared_mesh_payloads.erase(it);++shared_mesh_expired;
            } else ++it;
        }
    }
    jkgm::gpu_3do_content_key mesh_payload_key(native_mesh const &m,float const *rgb) {
        jkgm::gpu_3do_content_key key;
        auto const array=[&](void const *data,size_t bytes,bool present) {
            key.add(uint8_t(present));
            if(present)key.add_bytes(data,bytes);
        };
        if(m.num_vertices<3 || m.num_vertices>65536 || m.num_faces<1 ||
           m.num_faces>65536 || !gpu_span_readable(m.vertices,size_t(m.num_vertices)*12U) ||
           !gpu_span_readable(m.faces,size_t(m.num_faces)*sizeof(native_face)) ||
           (rgb && !gpu_span_readable(rgb,size_t(m.num_vertices)*12U))) {
            key.valid=false;return key;
        }
        key.add(m.num_vertices);key.add(m.num_faces);key.add(m.num_uvs);
        key.add(m.geometry_mode);key.add(m.lighting_mode);
        key.add(uint8_t(the_config && the_config->enable_baked_overbright));
        size_t const xyz=size_t(m.num_vertices)*12U;
        array(m.vertices,xyz,true);array(rgb,xyz,rgb!=nullptr);
        bool const uv=m.uvs && m.num_uvs>0 && m.num_uvs<=65536 &&
            gpu_span_readable(m.uvs,size_t(m.num_uvs)*8U);
        array(m.uvs,uv?size_t(m.num_uvs)*8U:0U,uv);
        bool const lights=m.vertex_lights && gpu_span_readable(m.vertex_lights,size_t(m.num_vertices)*4U);
        bool const normals=m.normals && gpu_span_readable(m.normals,xyz);
        array(m.vertex_lights,size_t(m.num_vertices)*4U,lights);
        array(m.normals,xyz,normals);
        gpu_source_readable_regions readable;
        for(int i=0;key.valid && i<m.num_faces;++i) {
            native_face face{};
            std::memcpy(&face,m.faces+size_t(i)*sizeof(face),sizeof(face));
            key.add(face.num);key.add(face.type);key.add(face.geo);key.add(face.light);
            key.add(face.count);key.add(reinterpret_cast<uintptr_t>(face.material));key.add(face.cel);
            key.add(face.uv_x);key.add(face.uv_y);key.add(face.extra_light);
            key.add_bytes(face.normal,sizeof(face.normal));
            if(!jkgm::gpu_3do_supports_face_mode(static_cast<int>(face.geo))) {
                key.valid=false;break;
            }
            if(!jkgm::gpu_3do_face_mode_draws_filled(static_cast<int>(face.geo)))continue;
            if(face.count<3 || face.count>128) {key.valid=false;break;}
            size_t const bytes=size_t(face.count)*4U;
            if(!readable.readable(face.pos_indices,bytes)){key.valid=false;break;}
            key.add_bytes(face.pos_indices,bytes);
            bool const face_uv=face.geo>=4 && uv && face.uv_indices &&
                readable.readable(face.uv_indices,bytes);
            array(face.uv_indices,bytes,face_uv);
            key.add(uint8_t(face_uv && gpu_3do_face_may_have_alpha(face)));
        }
        return key;
    }
    std::shared_ptr<jkgm::gpu_3do_geometry const> acquire_shared_mesh_payload(
        native_mesh const &m,float const *rgb,uint64_t &id,char const **failure,
        std::string *failure_detail=nullptr) {
        if(gpu_frame_serial-shared_mesh_last_sweep>=128U ||
           shared_mesh_key_bytes>=shared_mesh_key_budget*3U/4U)
            trim_shared_mesh_payloads();
        auto key=mesh_payload_key(m,rgb);
        if(key.valid) {
            auto const it=shared_mesh_payloads.find(key.bytes);
            if(it!=shared_mesh_payloads.end()) {
                if(auto geometry=it->second.geometry.lock()) {
                    id=it->second.id;++shared_mesh_hits;return geometry;
                }
                shared_mesh_key_bytes-=it->first.capacity();
                shared_mesh_payloads.erase(it);++shared_mesh_expired;
            }
        }
        auto geometry=snapshot_gpu_mesh(m,rgb,failure,failure_detail);
        if(!geometry)return {};
        id=next_gpu_id++;++shared_mesh_builds;
        if(key.valid && key.bytes.capacity()<=shared_mesh_key_budget-shared_mesh_key_bytes &&
           shared_mesh_payloads.size()<8192U) {
            auto inserted=shared_mesh_payloads.emplace(std::move(key.bytes),shared_mesh_payload{id,geometry});
            if(inserted.second)shared_mesh_key_bytes+=inserted.first->first.capacity();
        } else ++shared_mesh_uninterned;
        return geometry;
    }
    // Native JK must warm MATs before a GPU-cached 3DO can draw them.
    // The experimental in-frame rdMaterial_AddToTextureCache call crashed
    // inside the std3D texture uploader during level loading.
    template<class Geometry>
    bool gpu_mesh_materials_ready(Geometry const &g,
                                  bool all_solid=false,
                                  std::string *detail=nullptr)
    {
        using namespace jkgm::engine_material_debug;
        auto const fail=[&](char const *reason,uintptr_t address,int cel,
                            native_material const *mat=nullptr,
                            native_texture const *tex=nullptr) {
            if(detail) {
                std::ostringstream out;
                out<<"stage="<<reason<<" mat_ptr="<<address<<" cel="<<cel;
                if(mat) {
                    auto const end=std::find(
                        mat->name,mat->name+sizeof(mat->name),'\0');
                    out<<" mat="<<std::string(mat->name,end)
                       <<" id="<<mat->id<<" type="<<mat->tex_type
                       <<" texinfos="<<mat->num_texinfo;
                }
                if(tex) {
                    out<<" mip_count="<<tex->header[6]
                       <<" alpha0_loaded="<<tex->alpha_mips[0].texture_loaded
                       <<" alpha0_handle="<<tex->alpha_mips[0].texture_handle
                       <<" opaque0_loaded="<<tex->opaque_mips[0].texture_loaded
                       <<" opaque0_handle="<<tex->opaque_mips[0].texture_handle;
                }
                *detail=out.str();
            }
            return false;
        };
        if(!matches_tested_executable())
            return fail("unsupported_executable",0,-1);
        auto const solid_ready=[&](auto const &refs) {
            for(auto const &ref:refs) {
                native_material mat{};
                if(!read_object(ref.first,mat))
                    return fail("unreadable_solid_mat",ref.first,ref.second);
                if(mat.num_texinfo==0 || mat.num_texinfo>16)
                    return fail("solid_mat_invalid_cel_count",
                                ref.first,ref.second,&mat);
                int32_t cel=ref.second<0
                    ?static_cast<int32_t>(mat.current_cel):ref.second;
                cel=std::clamp(cel,0,static_cast<int>(mat.num_texinfo)-1);
                native_texinfo info{};
                if(!read_object(mat.texinfo[cel],info))
                    return fail("unreadable_solid_texinfo",
                                ref.first,cel,&mat);
                uint32_t color=0;
                std::memcpy(&color,info.header+4,sizeof(color));
                if(color>=256U)
                    return fail("invalid_palette_index",
                                ref.first,cel,&mat);
            }
            return true;
        };
        if(!solid_ready(g.solid_material_refs))return false;
        if(all_solid)return solid_ready(g.material_refs);
        auto const upload_generation=
            native_mat_upload_generation.load(std::memory_order_relaxed);
        // Discover every missing MAT in this mesh in ONE inspection rather
        // than serializing discovery over many frames while GPU-only rendering
        // leaves the entire mesh invisible.
        bool missing_native_texture=false;
        for(auto const &ref:g.material_refs) {
            native_material mat{};
            if(!read_object(ref.first,mat))
                return fail("unreadable_mat",ref.first,ref.second);
            if((mat.tex_type&2U)==0)continue; // pure solid color
            if(mat.num_texinfo==0 || mat.num_texinfo>16)
                return fail("invalid_cel_count",ref.first,ref.second,&mat);
            int32_t cel=ref.second<0
                ?static_cast<int32_t>(mat.current_cel):ref.second;
            cel=std::max(0,std::min(cel,static_cast<int32_t>(mat.num_texinfo)-1));
            // Re-read current_cel every check: COG can animate MATs.
            if(gpu_mat_residency.contains(gpu_frame_serial,upload_generation,
                                          ref.first,static_cast<uint32_t>(cel))) {
                if(the_config && the_config->profile_renderer)
                    ++gpu_native_stats.ready_cache_hits;
                continue;
            }
            native_texinfo info{};
            if(!read_object(mat.texinfo[cel],info))
                return fail("unreadable_texinfo",ref.first,cel,&mat);
            if((info.header[0]&8U)==0) {
                gpu_mat_residency.mark_ready(gpu_frame_serial,upload_generation,
                                              ref.first,static_cast<uint32_t>(cel));
                continue; // no texture for this cel
            }
            native_texture tex{};
            if(!read_object(info.texture,tex))
                return fail("unreadable_texture",ref.first,cel,&mat);
            unsigned const mips=std::min(tex.header[6],4U);
            if(mips==0)return fail("zero_mip_count",ref.first,cel,&mat,&tex);
            bool present=false;
            for(unsigned i=0;i<mips;i++) {
                auto const &a=tex.alpha_mips[i],&o=tex.opaque_mips[i];
                present|=(a.texture_loaded && a.texture_handle>0) ||
                         (o.texture_loaded && o.texture_handle>0);
            }
            if(!present) {
                if(the_config && the_config->enable_gpu_mat_warmup)
                    jkgm::get_native_mat_warm_queue().request(
                        ref.first,static_cast<int32_t>(cel));
                // Retain first missing-MAT detail, but queue the remaining
                // independent materials before returning false.
                if(!missing_native_texture)
                    fail("unloaded_native_texture",ref.first,cel,&mat,&tex);
                missing_native_texture=true;
                continue;
            }
            gpu_mat_residency.mark_ready(gpu_frame_serial,upload_generation,
                                          ref.first,static_cast<uint32_t>(cel));
        }
        return !missing_native_texture;
    }

    uint64_t elapsed_native_ns(std::chrono::steady_clock::time_point start)
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now()-start).count());
    }
    auto direct_pose_clock(bool profiling) {
        return profiling?std::chrono::steady_clock::now():
                         std::chrono::steady_clock::time_point{};
    }
    // Native pose generation remains authoritative; prepare only the draw state.
    struct direct_model_draw_state {
        uint32_t rd=0,model=0;
        jkgm::direct_model_modes modes;
        float ambient=1.0f;
        bool rejected=false;
    };
    bool direct_model_read(uintptr_t at,void *dst,size_t bytes) {
        if(!jkgm::direct_model_span(at,bytes) ||
           !gpu_span_readable(reinterpret_cast<void const *>(at),bytes))return false;
        std::memcpy(dst,reinterpret_cast<void const *>(at),bytes);
        return true;
    }
    template<class T> bool direct_model_read_value(uintptr_t at,T &v) {
        return direct_model_read(at,&v,sizeof(v));
    }
    bool prepare_direct_model(direct_model_draw_state &a,void *thing,void *placement) {
        a.rd=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(thing));
        uint32_t flags=0,cam=0,options=0,frustum=0;
        int32_t cull=0;
        float radius=0,ambient=0;
        jkgm::direct_model_modes local{},global{};
        if(!direct_model_read_value(a.rd+4,a.model) ||
           !direct_model_read_value(0x889e44U,flags) ||
           !direct_model_read_value(0x73a418U,cam) ||
           !direct_model_read_value(a.rd+0x40,cull) ||
           !direct_model_read_value(a.model+0x5c,radius) ||
           !std::isfinite(radius) || radius<0)return false;
        // Use the same verified native math helpers as rdModel3_Draw.
        // Calling these read-only helpers avoids float-rounding differences
        // at frustum boundaries without invoking any rendering or pose update.
        if(flags&2U) {
            constexpr uintptr_t transform=0x4423a0U,clip=0x4758d0U;
            constexpr uint8_t transform_sig[]={0x8b,0x44,0x24,0x0c,0x8b,0x4c,0x24,0x08};
            constexpr uint8_t clip_sig[]={0x83,0xec,0x0c,0x8b,0x54,0x24,0x14};
            // These executable helpers are immutable for this session.
            // Verify once, like the native joint-matrix accessor below.
            static bool const helpers_verified=[&] {
                uint8_t tb[sizeof(transform_sig)]{},cb[sizeof(clip_sig)]{};
                return direct_model_read(transform,tb,sizeof(tb)) &&
                       direct_model_read(clip,cb,sizeof(cb)) &&
                       std::memcmp(tb,transform_sig,sizeof(tb))==0 &&
                       std::memcmp(cb,clip_sig,sizeof(cb))==0;
            }();
            if(!helpers_verified ||
               !direct_model_read_value(cam+0x48,frustum) ||
               !gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(frustum)),0x30) ||
               !gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(cam)+8),48) ||
               !gpu_span_readable(placement,48))return false;
            using transform_fn=void(__cdecl *)(float *,float const *,void const *);
            using clip_fn=int(__cdecl *)(void const *,float const *,float);
            float pos[3]{};
            reinterpret_cast<transform_fn>(transform)(pos,
                static_cast<float const *>(placement)+9,
                reinterpret_cast<void const *>(uintptr_t(cam)+8));
            for(float v:pos)if(!std::isfinite(v))return false;
            cull=reinterpret_cast<clip_fn>(clip)(
                reinterpret_cast<void const *>(uintptr_t(frustum)),pos,radius);
        }
        if(cull<0 || cull>2)return false;
        a.rejected=cull==2;
        if(a.rejected)return true;
        static_assert(sizeof(jkgm::direct_model_modes)==12,"native mode layout");
        if(!(direct_model_read(a.rd+0x34,&local,sizeof(local)) ||
             (direct_model_read_value(a.rd+0x34,local.geo) &&
              direct_model_read_value(a.rd+0x38,local.light) &&
              direct_model_read_value(a.rd+0x3c,local.tex))) ||
           !direct_model_read_value(0x889de8U,global.geo) ||
           !direct_model_read_value(0x889de0U,global.light) ||
           !direct_model_read_value(0x889e3cU,global.tex) ||
           !direct_model_read_value(0x889e40U,options) ||
           !direct_model_read_value(cam+0x54,ambient) || !std::isfinite(ambient))
            return false;
        a.modes=jkgm::predict_direct_model_modes(local,global,options,ambient);
        a.ambient=jkgm::clamp_authored_light(ambient,the_config->enable_baked_overbright);
        return true;
    }
    // Read the actual embedded rdThing owner, not the shadow-family owner.
    // Unreadable or unusual owners are kept in an explicit unknown bucket.
    size_t direct_pose_owner_class(uint32_t rd) {
        if(active_native_model_camera_hud)return 3;
        uint32_t owner=0,kind=0,signature=0,anim=0,puppet=0,rd_puppet=0;
        if(!direct_model_read_value(rd+0x44U,owner) ||
           owner<0x10000U || uintptr_t(owner)+0xc4U!=rd ||
           !direct_model_read_value(owner+0x0cU,kind) || kind==0 || kind>15 ||
           !direct_model_read_value(owner+0x74U,signature) || !signature ||
           !direct_model_read_value(owner+0x128U,anim) ||
           !direct_model_read_value(owner+0x12cU,puppet) ||
           !direct_model_read_value(rd+0x14U,rd_puppet))return 0;
        return anim||puppet||rd_puppet?2:1;
    }
    size_t direct_pose_projected_class() {
        if(active_native_model_camera_hud ||
           !active_native_model_world_position_valid ||
           !active_native_model_lod_radius_valid)return 4;
        // Diagnostic only: reuse the active camera within the render frame.
        static uint64_t camera_frame=0;
        static bool sampled=false;
        static jkgm::engine_camera camera{};
        if(!sampled || camera_frame!=gpu_frame_serial) {
            camera=jkgm::read_active_render_camera();
            camera_frame=gpu_frame_serial;sampled=true;
        }
        if(!camera.valid)return 4;
        float depth=0;
        for(size_t k=0;k<3;++k)
            depth+=(active_native_model_world_position[k]-camera.position[k])*camera.forward[k];
        float const radius=active_native_model_lod_radius;
        float const tan_half=std::tan(camera.fov*0.5f*3.14159265358979f/180.0f);
        if(!std::isfinite(depth)||!std::isfinite(tan_half)||tan_half<=0 ||
           !std::isfinite(radius)||radius<=0)return 4;
        if(depth<=radius)return 3;
        float const fraction=radius/(depth*tan_half);
        return fraction<0.025f?0:fraction<0.05f?1:fraction<0.1f?2:3;
    }
    void record_direct_pose(uint32_t rd,uint32_t nodes,bool stale,bool ok,uint64_t ns) {
        auto &p=direct_pose_profile;
        p.total.record(nodes,stale,ok,ns);
        p.owners[direct_pose_owner_class(rd)].record(nodes,stale,ok,ns);
        p.sizes[nodes==1?0:nodes<=4?1:nodes<=12?2:3].record(nodes,stale,ok,ns);
        p.projected[direct_pose_projected_class()].record(nodes,stale,ok,ns);
    }
    // Read only after the timed accessor has returned. Status and keyframe
    // offsets verified in JKGM(5) at 0x43f1a2, 0x43f1ab and 0x43f30b.
    // Cursor records are a workload estimate, NOT actual advanced cursors.
    void record_direct_pose_work(uint32_t rd,jkgm::direct_model_plan const &plan,
                                 uint64_t ns,direct_native_pose_timing const &timing) {
        uint32_t puppet=0,paused=0;
        uint64_t active=0,cursor=0,joints=0;
        size_t cls=4;
        if(direct_model_read_value(rd+0x14U,puppet)) {
            if(!puppet)cls=0;
            else if(direct_model_read_value(puppet,paused)) {
                if(paused)cls=1;
                else {
                    bool valid=true;
                    for(unsigned i=0;i<4U && valid;++i) {
                        uintptr_t const track=uintptr_t(puppet)+8U+i*0x134U;
                        uint32_t status=0,key=0,count=0;
                        valid=direct_model_read_value(track,status) &&
                              direct_model_read_value(track+0x128U,key);
                        if(!valid || !status)continue;
                        if(!key || !direct_model_read_value(key+0x38U,count)) {
                            valid=false;break;
                        }
                        ++cursor;joints+=count;
                        if(status&2U)++active;
                    }
                    if(valid)cls=active?3:2;
                }
            }
        }
        auto &b=direct_pose_profile.work[cls];
        ++b.refreshes;b.declared+=plan.node_count;b.reachable+=plan.nodes.size();
        for(auto const &node:plan.nodes)if(node.mesh)++b.drawable;
        if(cls!=4){b.active_tracks+=active;b.cursor_tracks+=cursor;b.cursor_joint_records+=joints;}
        b.accessor_ns+=ns;
        if(timing.builder_calls==1U && timing.hierarchy_calls==1U) {
            ++b.timed_refreshes;b.timed_accessor_ns+=ns;
            b.builder_ns+=timing.builder_ns;b.hierarchy_ns+=timing.hierarchy_ns;
        }
        b.builder_calls+=timing.builder_calls;b.hierarchy_calls+=timing.hierarchy_calls;
    }
    jkgm::direct_model_topology_cache direct_model_topologies;
    // Shared source cache for profiler and GPU parity path.
    struct articulated_profile_source {
        std::shared_ptr<jkgm::articulated_3do_source const> geometry;
        uint64_t last_used=0,bytes=0;
        uint64_t ready_frame=0,ready_upload=0;
        bool materials_ready=false;
    };
    std::map<std::vector<uint64_t>,articulated_profile_source> articulated_sources;
    // Draw-local validation results. Never retained beyond this native
    // model invocation: cache entries can be replaced by later callbacks.
    struct articulated_prepared_mesh {
        native_mesh header{};
        cached_gpu_mesh *cache=nullptr;
        uintptr_t native_address=0;
    };
    struct articulated_prepared_queue {
        std::array<uint16_t,1024> by_node{};
        std::vector<articulated_prepared_mesh> meshes;
        // Borrow only during the current model invocation. Persistent
        // memo parts own detached native-header/cache snapshots.
        std::vector<articulated_prepared_mesh> const *memo_meshes=nullptr;
        uint64_t memo_mutation_epoch=0;
        articulated_profile_source *source_cache=nullptr;
        articulated_prepared_mesh const *find(uint32_t node) const {
            if(node>=by_node.size() || !by_node[node])return nullptr;
            auto const &parts=memo_meshes?*memo_meshes:meshes;
            const size_t i=size_t(by_node[node]-1U);
            return i<parts.size()?&parts[i]:nullptr;
        }
    };
    struct articulated_model_source_memo {
        jkgm::direct_model_prepared_stamp stamp;
        std::vector<uint64_t> source_key;
        uint64_t source_id=0;
        std::array<uint16_t,1024> by_node{};
        std::vector<articulated_prepared_mesh> parts;
        // Copy the small native metadata, not the actual vertices or indices.
        // No pointer into gpu_mesh_cache survives a model invocation: the
        // native cache may evict or replace entries under pressure.
        std::vector<cached_gpu_mesh> snapshots;
    };
    std::map<uint64_t,articulated_model_source_memo> articulated_model_memos;
    uint64_t articulated_model_memo_frame=~uint64_t(0);
    bool native_mesh_overlaps_shadow_light(native_mesh const &,void const *);
    bool assemble_gpu_3do_instance(jkgm::gpu_3do_instance &,native_mesh const &,void const *,int32_t,bool,bool,bool=false);
    bool submit_gpu_3do_instance(void const *,native_mesh const &,void const *,int32_t,
                                 bool,bool,uint64_t,uint64_t,
                                 std::shared_ptr<jkgm::gpu_3do_geometry const> const &);
    uint64_t articulated_source_bytes=0;
    struct articulated_profile_totals {
        uint64_t attempts=0,revision_rejects=0,cache_rejects=0,single_rejects=0,
            build_rejects=0,budget_rejects=0,pose_rejects=0,hits=0,builds=0,
            ready=0,declared=0,joints=0,active_joints=0,groups=0,
            mirrored=0,nonuniform=0,pose_bytes=0,mesh_records=0,
            acquire_ns=0,build_ns=0,pose_ns=0,total_ns=0,
            evictions=0,fast_models=0,fast_meshes=0,fast_queue_ns=0,
            whole_models=0,whole_joints=0,whole_light_rejects=0,whole_other_rejects=0,
            whole_cached_slot_models=0,whole_skipped_inactive_slots=0,
            whole_context_rejects=0,
            whole_owner_key_rejects=0,
            whole_owner_eligibility_rejects=0,
            whole_layout_rejects=0,
            whole_camera_rejects=0,
            whole_material_rejects=0,
            whole_revision_rejects=0,
            whole_capacity_rejects=0,
            whole_assembly_rejects=0,
            whole_joint_light_rejects=0,
            whole_lit_models=0,whole_lit_joints=0,whole_light_records=0,
            whole_queue_ns=0,expanded_joints=0,expand_ns=0,
            model_memo_hits=0,model_memo_misses=0,model_memo_invalidations=0,
            model_memo_audits=0,model_memo_mismatches=0,model_memo_hit_ns=0,
            model_memo_cross_frame_hits=0,model_memo_expirations=0,
            model_memo_capacity_skips=0;
    } articulated_profile;
    constexpr uint64_t articulated_profile_budget=64ULL*1024U*1024U;
    // Native evaluation acquires the anchor. Guarded reuse is renderer
    // only: never write rdThing joint matrices or its native frame stamp.
    struct articulated_local_entry {
        uint64_t source_id=0,last_used=0;
        jkgm::gpu_3do_matrix34 placement{};
        std::vector<jkgm::articulated_3do_joint> joints;
        std::vector<uint64_t> active;
        jkgm::pose_audit_state audit;
        std::vector<jkgm::articulated_3do_joint> audit_anchor;
        uint64_t bytes() const {
            return (uint64_t(joints.capacity())+uint64_t(audit_anchor.capacity()))*
                       sizeof(jkgm::articulated_3do_joint)+
                   uint64_t(active.capacity())*sizeof(uint64_t);
        }
    };
    uint64_t prepared_anchor_sequence=0;
    struct idle_pose_entry {
        uint64_t last_used=0,stable_since=0,anchor_version=0;
        jkgm::cached_draw_pose_stamp draw_stamp{};
        std::vector<jkgm::gpu_3do_matrix34> draw_local;
        std::vector<uint64_t> draw_cuts;
        std::vector<uint32_t> draw_nodes;
        jkgm::idle_draw_inputs idle_inputs{};
        std::vector<jkgm::procedural_rotation> draw_procedural;
        bool draw_valid=false;
        uint64_t bytes() const {
            return uint64_t(draw_local.capacity())*48U+
                   uint64_t(draw_cuts.capacity())*8U+
                   uint64_t(draw_nodes.capacity())*4U+
                   uint64_t(draw_procedural.capacity())*12U;
        }
    };
    std::map<uint64_t,idle_pose_entry> idle_pose_entries;
    uint64_t idle_pose_bytes=0;
    constexpr uint64_t idle_pose_budget=8ULL*1024U*1024U;
    struct limited_pose_entry {
        idle_pose_entry pose;
        std::array<uint32_t,6> identity{};
        uint32_t owner_puppet=0,model_hierarchy=0;
        uint64_t sampled_at_us=0;
        unsigned sampled_fps=0;
    };
    std::map<uint64_t,limited_pose_entry> limited_pose_entries;
    uint64_t limited_pose_bytes=0;
    struct limited_pose_totals {
        uint64_t attempts=0,bypasses=0,refreshes=0,due=0,no_anchor=0,
            guard_rejects=0,native_current=0,queue_fallbacks=0,budget_rejects=0,
            lookup_ns=0,acquire_ns=0,restored_joints=0,
            retained_in_interval=0,refreshed_native_stale=0,
            refresh_skipped_native_current=0,
            captured_world_parity_rejects=0,
            early_attempts=0,early_hits=0,early_due=0,early_guards=0,
            early_source_misses=0,early_queue_rejects=0,
            early_local_builds=0,early_local_hits=0,
            early_world_builds=0,early_world_hits=0,early_ns=0,
            transition_checks=0,transition_joint_checks=0,
            transition_alias_candidates=0,transition_packet_mismatches=0,
            transition_without_packet=0;
        double transition_max_packet_translation=0,transition_max_packet_basis=0;
    } limited_pose_profile;
    std::unordered_set<uint64_t> positive_3do_admissions;
    std::map<uint64_t,articulated_local_entry> articulated_local_poses;
    std::vector<jkgm::articulated_3do_joint> articulated_local_rebuilt;
    uint64_t articulated_local_bytes=0;
    constexpr uint64_t articulated_local_budget=16ULL*1024U*1024U;
    struct articulated_local_totals {
        uint64_t attempts=0,accepted=0,owner_rejects=0,inverse_rejects=0,
            budget_rejects=0,parity_rejects=0,allocations=0,reuses=0,
            evictions=0,joints=0,extract_ns=0,restore_ns=0,
            moved_samples=0,moved_local_matches=0;
        double max_basis_error=0,max_translation_error=0,max_moved_local_delta=0;
    } articulated_local_profile;
    struct cached_draw_pose_totals {
        uint64_t attempts=0,candidates=0,bypasses=0,acquired=0,
            no_anchor=0,puppet_rejects=0,tracking_rejects=0,gap_rejects=0,
            stamp_rejects=0,cut_rejects=0,matrix_rejects=0,budget_rejects=0,
            already_native=0,verified=0,verify_mismatches=0,
            queue_fallbacks=0,lookup_ns=0,acquire_ns=0,restore_ns=0,
            restored_joints=0,idle_acquired=0,idle_candidates=0,idle_bypasses=0,
            idle_verified=0,idle_verify_mismatches=0,procedural_rejects=0,
            idle_busy=0,idle_paused=0,idle_frozen=0,idle_unreadable=0,idle_resize=0,
            procedural_samples=0,event_logs=0,event_logs_suppressed=0;
        double max_verify_error=0;
    } cached_draw_pose_profile;
    // One reusable scratch buffer per thread, held until all consumers of
    // this direct invocation finish. Nested draws use the native path.
    thread_local std::vector<jkgm::gpu_3do_matrix34> cached_draw_world;
    thread_local bool cached_draw_world_busy=false;
    struct prepared_pose_totals {
        uint64_t deferred=0,materialized=0,restored_joints=0,local_builds=0,local_hits=0,
            world_hits=0,world_builds=0,world_joints=0,budget_rejects=0,prepare_ns=0,restore_ns=0,
            source_memo_evictions=0;
    } prepared_pose_profile;
    struct prepared_pose_memo {
        uint64_t version=0,source=0,last_used=0,bytes=0;
        std::shared_ptr<std::vector<jkgm::articulated_3do_joint> const> local;
        std::shared_ptr<std::vector<uint16_t> const> active_slots;
        std::vector<uint8_t> active;
        std::shared_ptr<jkgm::articulated_3do_draw_state const> world;
    };
    std::map<uint64_t,prepared_pose_memo> prepared_pose_memos;
    uint64_t prepared_pose_bytes=0;
    constexpr uint64_t prepared_pose_budget=8ULL*1024U*1024U;
    void clear_prepared_pose_memos() {prepared_pose_memos.clear();prepared_pose_bytes=0;}
    struct cached_draw_scratch {
        bool held=false,deferred=false,materialized=false,sparse=false;
        size_t node_count=0;
        uint64_t version=0;
        unsigned kind=0;
        jkgm::gpu_3do_matrix34 placement{};
        std::vector<jkgm::gpu_3do_matrix34> const *local=nullptr;
        std::vector<uint32_t> const *nodes=nullptr;
        bool defer(size_t count,uint64_t anchor,jkgm::gpu_3do_matrix34 const &root,
                   std::vector<jkgm::gpu_3do_matrix34> const &matrices,
                   std::vector<uint32_t> const &coverage,bool packed,unsigned route) {
            if(cached_draw_world_busy || !anchor || coverage.empty())return false;
            held=deferred=cached_draw_world_busy=true;
            node_count=count;version=anchor;placement=root;kind=route;
            local=&matrices;nodes=&coverage;sparse=packed;
            ++prepared_pose_profile.deferred;return true;
        }
        bool materialize() {
            if(!deferred || materialized)return true;
            auto const start=std::chrono::steady_clock::now();
            cached_draw_world.resize(node_count);
            for(size_t k=0;k<nodes->size();++k) {
                size_t const node=(*nodes)[k],index=sparse?k:node;
                if(node>=node_count || index>=local->size())return false;
                auto &world=cached_draw_world[node];
                world=jkgm::gpu_3do_restore_world_joint(placement,(*local)[index]);
                if(!jkgm::gpu_3do_matrix_finite(world))return false;
            }
            materialized=true;
            ++prepared_pose_profile.materialized;
            prepared_pose_profile.restored_joints+=nodes->size();
            prepared_pose_profile.restore_ns+=elapsed_native_ns(start);
            return true;
        }
        bool acquire(size_t n) {
            if(cached_draw_world_busy)return false;
            cached_draw_world.resize(n);
            cached_draw_world_busy=held=true;
            return true;
        }
        ~cached_draw_scratch() {if(held)cached_draw_world_busy=false;}
    };
    static_assert(sizeof(jkgm::gpu_3do_matrix34)==48,"native joint stride");
    struct articulated_model_observation {
        uint64_t frame=0,hints=0,mesh_epoch=0,last_change_ms=0;
        uint64_t pose_hash=0,layout_hash=0,pose_revision=0,layout_revision=0;
        uint32_t targeted_hierarchy=0;
        mesh_revision::pose_target_revision targeted{};
        bool valid=false;
    };
    std::map<uint32_t,articulated_model_observation> articulated_model_observations;
    uint64_t articulated_model_revision_serial=0;
    uint64_t articulated_audit_last_events=0,articulated_audit_last_pyr=0;
    struct articulated_mutation_totals {
        uint64_t scans=0,scan_hits=0,read_failures=0,model_initial=0,
            model_pose_changes=0,model_layout_changes=0,pose_with_hint=0,
            pose_without_hint=0,pose_with_mesh_epoch=0,mesh_epoch_same_pose=0,
            no_puppet=0,paused=0,idle=0,busy=0,unknown=0,
            activity_changes=0,mask_changes=0,source_changes=0,
            local_changes=0,settling=0,armed=0,predicted=0,matches=0,mismatches=0,
            model_waits=0,model_invalidations=0,audit_ns=0,model_scan_ns=0,
            target_matches=0,target_misses=0,target_misses_mesh_epoch=0,
            target_only=0,target_changes_observed=0,target_change_intervals=0,
            target_identity_changes=0;
        double max_mismatch=0;
    } articulated_mutation_profile;
    bool articulated_mutation_audit_enabled() {
        return the_config && the_config->experimental_articulated_3do_local_pose &&
            the_config->experimental_articulated_3do_mutation_audit;
    }
    // Cache eligibility and required mutation tracking are production
    // settings; diagnostic local-pose roundtrips and profiling are optional.
    bool cached_draw_pose_enabled() {
        return the_config && the_config->use_gpu_cache &&
            the_config->experimental_articulated_3do &&
            the_config->experimental_articulated_3do_whole_model &&
            the_config->experimental_articulated_3do_cached_pose;
    }
    bool model_pose_tracking_requested() {
        return the_config && the_config->use_gpu_cache &&
            (the_config->experimental_baked_3do || cached_draw_pose_enabled() ||
             articulated_mutation_audit_enabled());
    }
    uint64_t articulated_audit_ms() {
        return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    // Read authored node transforms, not evaluated Thing matrices. Layout
    // follows the existing JKGM 0xb4 node/0x60 pivot layout and OpenJKDF2's
    // pos/rot/posRotMatrix fields. Keep this diagnostic until verified
    // against the live native setters. Mesh index (+0x4c) is excluded.
    articulated_model_observation const *observe_articulated_model(
        uint32_t model,uint64_t now) {
        using namespace jkgm;
        auto &p=articulated_mutation_profile;
        auto const hints=mesh_revision::pose_events();
        auto it=articulated_model_observations.find(model);
        auto const mesh_epoch=mesh_revision::topology_target(model,
            it==articulated_model_observations.end()?0U:it->second.targeted_hierarchy);
        if(it!=articulated_model_observations.end() && it->second.frame==gpu_frame_serial &&
           it->second.hints==hints && it->second.mesh_epoch==mesh_epoch) {
            ++p.scan_hits;return it->second.valid?&it->second:nullptr;
        }
        if(it==articulated_model_observations.end()) {
            if(articulated_model_observations.size()>=4096U) {++p.read_failures;return nullptr;}
            it=articulated_model_observations.emplace(model,articulated_model_observation{}).first;
        }
        auto &entry=it->second;
        auto const start=std::chrono::steady_clock::now();
        ++p.scans;
        uint32_t header[2]{};
        bool ok=direct_model_read(uintptr_t(model)+0x54U,header,sizeof(header)) &&
            header[0]>0 && header[0]<=1024U &&
            direct_model_span(header[1],uint64_t(header[0])*0xb4U);
        uint64_t pose=14695981039346656037ULL,layout=pose;
        layout=pose_audit_hash_word(layout,header[0]);
        layout=pose_audit_hash_word(layout,header[1]);
        for(uint32_t n=0;ok && n<header[0];++n) {
            uint32_t fields[29]{};
            ok=direct_model_read(uintptr_t(header[1])+uintptr_t(n)*0xb4U+0x40U,
                                 fields,sizeof(fields));
            if(!ok)break;
            // flags, index, type, parent, child count, child, sibling;
            // never hash the mesh slot. Connectivity has its own revision.
            for(unsigned k:{0U,1U,2U,4U,5U,6U,7U})
                layout=pose_audit_hash_word(layout,fields[k]);
            for(unsigned k=8;k<29;++k)
                pose=pose_audit_hash_word(pose,fields[k]);
        }
        if(ok) {
            // Independent full-model fingerprint remains authoritative.
            // Audit targeted stamps against consecutive observations of
            // the same model/hierarchy allocation, not global verb hints.
            auto const target=mesh_revision::targeted_pose(model,header[1]);
            if(entry.valid && entry.targeted_hierarchy==header[1] &&
               entry.layout_hash==layout) {
                bool const target_changed=target.revision!=entry.targeted.revision;
                bool const pose_changed=entry.pose_hash!=pose;
                if(target_changed) {
                    ++p.target_change_intervals;
                    if(target.changes>=entry.targeted.changes)
                        p.target_changes_observed+=target.changes-entry.targeted.changes;
                }
                if(pose_changed && target_changed)++p.target_matches;
                else if(pose_changed) {
                    ++p.target_misses;
                    if(entry.mesh_epoch!=mesh_epoch)++p.target_misses_mesh_epoch;
                } else if(target_changed)++p.target_only;
            } else if(entry.valid)++p.target_identity_changes;
            entry.targeted_hierarchy=header[1];entry.targeted=target;
            if(!entry.valid) {
                ++p.model_initial;
                entry.pose_revision=++articulated_model_revision_serial;
                entry.layout_revision=++articulated_model_revision_serial;
                entry.last_change_ms=now;
            } else {
                if(entry.pose_hash!=pose) {
                    ++p.model_pose_changes;
                    if(entry.hints!=hints)++p.pose_with_hint;
                    else ++p.pose_without_hint;
                    if(entry.mesh_epoch!=mesh_epoch)++p.pose_with_mesh_epoch;
                    entry.pose_revision=++articulated_model_revision_serial;
                    entry.last_change_ms=now;
                } else if(entry.mesh_epoch!=mesh_epoch)++p.mesh_epoch_same_pose;
                if(entry.layout_hash!=layout) {
                    ++p.model_layout_changes;
                    entry.layout_revision=++articulated_model_revision_serial;
                    entry.last_change_ms=now;
                }
            }
            entry.pose_hash=pose;entry.layout_hash=layout;
        } else ++p.read_failures;
        entry.valid=ok;entry.frame=gpu_frame_serial;entry.hints=hints;entry.mesh_epoch=mesh_epoch;
        p.model_scan_ns+=elapsed_native_ns(start);
        return ok?&entry:nullptr;
    }
    // Native track ABI already used by record_direct_pose_work. Treat
    // any nonzero unpaused track status as busy (including transitions).
    // A signature change is an immediate conservative invalidation.
    bool observe_articulated_activity(uint32_t rd,uint64_t &signature,bool &busy) {
        using namespace jkgm;
        auto &p=articulated_mutation_profile;
        uint32_t puppet=0,paused=0;
        signature=14695981039346656037ULL;busy=false;
        if(!rd || !direct_model_read_value(rd+0x14U,puppet)) {++p.unknown;return false;}
        signature=pose_audit_hash_word(signature,puppet);
        if(!puppet) {++p.no_puppet;return true;}
        if(!direct_model_read_value(puppet,paused)) {++p.unknown;return false;}
        signature=pose_audit_hash_word(signature,paused);
        for(unsigned i=0;i<4U;++i) {
            uintptr_t const track=uintptr_t(puppet)+8U+i*0x134U;
            uint32_t status=0,key=0;
            if(!direct_model_read_value(track,status) ||
               !direct_model_read_value(track+0x128U,key)) {++p.unknown;return false;}
            signature=pose_audit_hash_word(signature,status);
            signature=pose_audit_hash_word(signature,key);
            if(status && !paused)busy=true;
        }
        if(busy)++p.busy;else if(paused)++p.paused;else ++p.idle;
        return true;
    }
    // Native bytes from supplied JKGM(5) executable SHA256
    // afb4605c8259075c151ad6b034b98562be87ebe90369d4d9abaee09b396ed50f.
    bool idle_draw_abi_matches() {
        using jkgm::cog_vm_fast::patch;
        static bool const ok=[] {
            patch<8> const builder{0x43f160U,{0x83,0xec,0x70,0x8b,0x4c,0x24,0x74,0x56}};
            patch<7> const proc{0x43f8c5U,{0x8b,0x4b,0x24,0x8b,0x54,0x24,0x2c}};
            patch<5> const rotate{0x43f909U,{0xe8,0x12,0x23,0x00,0x00}};
            patch<8> const grow{0x449010U,{0x50,0x51,0x52,0x8b,0x5a,0x54,0x8b,0x79}};
            return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==0x00400000U &&
                builder.matches(builder.original) && proc.matches(proc.original) &&
                rotate.matches(rotate.original) && grow.matches(grow.original);
        }();
        return ok;
    }
    bool cached_draw_inputs(uint32_t rd,jkgm::direct_model_plan const &plan,
        jkgm::idle_draw_inputs &inputs,jkgm::procedural_read_buffer &rotations,
        bool count_rejects=true) {
        using namespace jkgm;
        inputs={};
        uint32_t rd_puppet=0,owner_puppet=0,freeze=0;
        auto const owner=uintptr_t(active_native_shadow_owner>>32U);
        if(!active_native_fast_3do_owner || !owner ||
           !direct_model_read_value(rd+0x14U,rd_puppet) ||
           !direct_model_read_value(rd+0x18U,freeze) ||
           !direct_model_read_value(owner+0x12cU,owner_puppet))return false;
        auto &p=cached_draw_pose_profile;
        if(freeze){if(count_rejects)++p.idle_frozen;return false;}
        if(!rd_puppet)return !owner_puppet;
        if(!idle_draw_abi_matches())return false;
        auto const result=read_idle_draw_inputs(direct_model_read,rd,owner_puppet,
                                                plan.node_count,inputs,rotations);
        if(result==idle_draw_result::ok)return true;
        if(count_rejects)switch(result) {
            case idle_draw_result::busy:++p.idle_busy;break;
            case idle_draw_result::paused:++p.idle_paused;break;
            case idle_draw_result::frozen:++p.idle_frozen;break;
            case idle_draw_result::resize:++p.idle_resize;break;
            default:++p.idle_unreadable;break;
        }
        return false;
    }
    // Sparse event diagnostics only: never format a model name on a
    // successful cache hit. Limit output per profiling window so a large
    // population settling at once does not drown the aggregate counters.
    void log_articulated_pose_event(char const *event,uint32_t model,uint32_t rd,
        int node=-1,double delta=0,bool mismatch=false) {
        if(!the_config->profile_renderer || !the_config->profile_articulated_3do)return;
        auto &p=cached_draw_pose_profile;
        if(!mismatch && p.event_logs>=32U) {++p.event_logs_suppressed;return;}
        // Reserve another 32 entries for actual mismatches, even when
        // ordinary transitions have already exhausted their allowance.
        if(p.event_logs>=64U) {++p.event_logs_suppressed;return;}
        ++p.event_logs;
        LOG_INFO("PERF articulated_pose_event event=",event,
            " 3do=",active_native_debug_model_filename(),
            " model_ptr=",model," rdthing=",rd,
            " owner_key=",active_native_shadow_owner,
            " frame=",gpu_frame_serial," native_node=",node," delta=",delta);
    }
    // Sample each admission reason per model per 120-frame window, not
    // every instance of a cloned car or every repeated mesh rejection.
    void log_3do_admission(uint32_t model,uint32_t rd,unsigned reason,char const *label) {
        if(!the_config->profile_renderer || !the_config->profile_articulated_3do)return;
        static uint64_t window=~uint64_t(0);
        static std::unordered_set<uint64_t> seen;
        auto const current=gpu_frame_serial/120U;
        if(current!=window){seen.clear();window=current;}
        if(seen.size()>=64U || !seen.insert((uint64_t(model)<<32U)|reason).second)return;
        LOG_INFO("PERF 3do_admission 3do=",active_native_debug_model_filename(),
            " model_ptr=",model," rdthing=",rd," owner_key=",active_native_shadow_owner,
            " frame=",gpu_frame_serial," reason=",label);
    }
    // Positive reports have separate per-level deduplication, independent
    // of the capped rejection sample. No shader/debug tint dependency.
    void log_positive_3do_admission(uint32_t model,uint32_t rd,unsigned route,char const *label) {
        if(!the_config || !the_config->profile_renderer || !the_config->profile_articulated_3do || !model)return;
        if(positive_3do_admissions.size()>=32768U ||
           !positive_3do_admissions.insert((uint64_t(model)<<32U)|route).second)return;
        LOG_INFO("PERF 3do_admission_success 3do=",active_native_debug_model_filename(),
            " model_ptr=",model," rdthing=",rd," owner_key=",active_native_shadow_owner,
            " frame=",gpu_frame_serial," thing_flags=",active_native_model_thing_flags,
            " route=",label);
    }
    // Audit-only native head and turret writers. Never change the original
    // call, procedural values or renderer cache eligibility. Verified on
    // JKGM(5): Thing+0xc4 rdThing, +0x128 PUP class, +0x74 signature.
    struct procedural_identity {
        uint32_t owner=0,signature=0,model=0,array=0,count=0,pup=0;
        bool operator==(procedural_identity const &b) const {
            return owner==b.owner && signature==b.signature && model==b.model &&
                array==b.array && count==b.count && pup==b.pup;
        }
    };
    struct procedural_writer_sample {
        procedural_identity id{};
        std::array<int32_t,4> nodes{{-1,-1,-1,-1}};
        std::array<jkgm::procedural_rotation,4> values{};
        unsigned slots=0;
    };
    struct procedural_event_entry {
        procedural_identity id{};
        std::vector<jkgm::procedural_rotation> expected;
        std::array<uint64_t,16> dirty{};
        uint64_t frame=0,revision=0,last_change_ms=0;
    };
    std::map<uint32_t,procedural_event_entry> procedural_event_entries;
    struct procedural_event_totals {
        uint64_t head_calls=0,aim_calls=0,resolved=0,changed_calls=0,
            unchanged_calls=0,changed_joints=0,tracked_changes=0,
            read_rejects=0,identity_rejects=0,prewrite_misses=0,
            audit_samples=0,audit_initial=0,audit_matches=0,audit_misses=0,
            audit_dirty_matches=0,audit_read_rejects=0,audit_capacity=0,
            identity_resets=0,hook_ns=0,audit_ns=0;
    } procedural_event_profile;
    bool procedural_event_hooks=false;
    bool procedural_event_enabled() {
        return articulated_mutation_audit_enabled() && the_config->profile_renderer &&
            the_config->profile_articulated_3do;
    }
    bool read_procedural_identity(uint32_t owner,procedural_identity &id) {
        uint32_t type=0;
        id={};id.owner=owner;
        if(!owner || !direct_model_read_value(uintptr_t(owner)+0x74U,id.signature) ||
           !direct_model_read_value(uintptr_t(owner)+0xc4U,type) ||
           !direct_model_read_value(uintptr_t(owner)+0x128U,id.pup))return false;
        if(type!=1U)return true;
        return direct_model_read_value(uintptr_t(owner)+0xc8U,id.model) &&
            direct_model_read_value(uintptr_t(owner)+0xe8U,id.array) &&
            (!id.array || (direct_model_read_value(uintptr_t(id.model)+0x54U,id.count) &&
                           id.count<=1024U));
    }
    bool capture_procedural_writer(uint32_t owner,bool aim,procedural_writer_sample &out) {
        out={};
        if(!read_procedural_identity(owner,out.id))return false;
        auto const &id=out.id;
        if(!id.pup || !id.array || !id.count)return true;
        if(aim) {
            out.slots=2;
            if(!direct_model_read(uintptr_t(id.pup)+0x105cU,out.nodes.data(),8U))return false;
        } else {
            out.slots=4;
            if(!direct_model_read(uintptr_t(id.pup)+0x1044U,out.nodes.data(),8U) ||
               !direct_model_read(uintptr_t(id.pup)+0x1054U,out.nodes.data()+2,8U))return false;
        }
        for(unsigned i=0;i<out.slots;++i) {
            int32_t const n=out.nodes[i];
            if(n<0 || uint32_t(n)>=id.count){out.nodes[i]=-1;continue;}
            bool duplicate=false;
            for(unsigned j=0;j<i;++j)if(out.nodes[j]==n)duplicate=true;
            if(duplicate){out.nodes[i]=-1;continue;}
            if(!direct_model_read(uintptr_t(id.array)+uint32_t(n)*12U,
                                  out.values[i].data(),12U))return false;
        }
        return true;
    }
    void finish_procedural_writer(procedural_writer_sample const &before,bool aim) {
        auto &p=procedural_event_profile;
        procedural_writer_sample after{};
        if(!capture_procedural_writer(before.id.owner,aim,after)){++p.read_rejects;return;}
        if(!(before.id==after.id) || before.nodes!=after.nodes ||
           before.slots!=after.slots){++p.identity_rejects;return;}
        ++p.resolved;
        auto it=procedural_event_entries.find(before.id.owner+0xc4U);
        auto *entry=it!=procedural_event_entries.end() && it->second.id==before.id
            ? &it->second : nullptr;
        bool changed=false,tracked=false;
        for(unsigned i=0;i<before.slots;++i) {
            if(before.nodes[i]<0)continue;
            unsigned const n=unsigned(before.nodes[i]);
            if(entry && n<entry->expected.size() && entry->expected[n]!=before.values[i])
                ++p.prewrite_misses;
            if(before.values[i]==after.values[i])continue;
            changed=true;++p.changed_joints;
            if(entry && n<entry->expected.size()) {
                entry->expected[n]=after.values[i];
                entry->dirty[n/64U]|=uint64_t(1)<<(n%64U);
                tracked=true;++p.tracked_changes;
            }
        }
        if(changed)++p.changed_calls;else ++p.unchanged_calls;
        if(tracked){++entry->revision;entry->last_change_ms=articulated_audit_ms();}
    }
    using procedural_head_fn=void(__cdecl *)(void *,void const *);
    using procedural_aim_fn=void(__cdecl *)(void *);
    procedural_head_fn real_procedural_head=reinterpret_cast<procedural_head_fn>(0x004ed4e0U);
    procedural_aim_fn real_procedural_aim=reinterpret_cast<procedural_aim_fn>(0x004ed600U);
    void __cdecl hooked_procedural_head(void *owner,void const *angles) {
        if(!procedural_event_enabled()){real_procedural_head(owner,angles);return;}
        auto const start=std::chrono::steady_clock::now();
        auto &p=procedural_event_profile;++p.head_calls;
        procedural_writer_sample before{};
        bool const ok=capture_procedural_writer(uint32_t(reinterpret_cast<uintptr_t>(owner)),false,before);
        p.hook_ns+=elapsed_native_ns(start);
        real_procedural_head(owner,angles);
        auto const finish=std::chrono::steady_clock::now();
        if(ok)finish_procedural_writer(before,false);else ++p.read_rejects;
        p.hook_ns+=elapsed_native_ns(finish);
    }
    void __cdecl hooked_procedural_aim(void *owner) {
        if(!procedural_event_enabled()){real_procedural_aim(owner);return;}
        auto const start=std::chrono::steady_clock::now();
        auto &p=procedural_event_profile;++p.aim_calls;
        procedural_writer_sample before{};
        bool const ok=capture_procedural_writer(uint32_t(reinterpret_cast<uintptr_t>(owner)),true,before);
        p.hook_ns+=elapsed_native_ns(start);
        real_procedural_aim(owner);
        auto const finish=std::chrono::steady_clock::now();
        if(ok)finish_procedural_writer(before,true);else ++p.read_rejects;
        p.hook_ns+=elapsed_native_ns(finish);
    }
    void install_procedural_event_audit() {
        if(!procedural_event_enabled())return;
        using jkgm::cog_vm_fast::patch;
        patch<8> const head{0x004ed4e0U,{0x8b,0x4c,0x24,0x04,0x8b,0x54,0x24,0x08}};
        patch<8> const aim{0x004ed600U,{0x8b,0x54,0x24,0x04,0x56,0x57,0x8b,0x82}};
        patch<7> const head_load{0x004ed52cU,{0x8b,0x99,0xe8,0x00,0x00,0x00,0x85}};
        patch<7> const aim_load{0x004ed620U,{0x8b,0xb2,0xe8,0x00,0x00,0x00,0x8b}};
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
           !head.matches(head.original) || !aim.matches(aim.original) ||
           !head_load.matches(head_load.original) || !aim_load.matches(aim_load.original)) {
            LOG_WARNING("ARTICULATED procedural event audit unsupported executable");return;
        }
        LONG error=DetourTransactionBegin();
        if(error!=NO_ERROR)return;
        error=DetourUpdateThread(GetCurrentThread());
        if(error==NO_ERROR)error=DetourAttach(&(PVOID &)real_procedural_head,hooked_procedural_head);
        if(error==NO_ERROR)error=DetourAttach(&(PVOID &)real_procedural_aim,hooked_procedural_aim);
        if(error!=NO_ERROR){DetourTransactionAbort();LOG_WARNING("ARTICULATED procedural event audit attach failed ",error);return;}
        error=DetourTransactionCommit();
        procedural_event_hooks=error==NO_ERROR;
        LOG_INFO("ARTICULATED procedural event audit ready=",procedural_event_hooks,
            " NOTE=head_and_turret_native_writers;read_only;not_authoritative");
    }
    void uninstall_procedural_event_audit() {
        if(!procedural_event_hooks)return;
        if(DetourTransactionBegin()!=NO_ERROR)return;
        LONG error=DetourUpdateThread(GetCurrentThread());
        if(error==NO_ERROR)error=DetourDetach(&(PVOID &)real_procedural_head,hooked_procedural_head);
        if(error==NO_ERROR)error=DetourDetach(&(PVOID &)real_procedural_aim,hooked_procedural_aim);
        if(error!=NO_ERROR){DetourTransactionAbort();return;}
        if(DetourTransactionCommit()==NO_ERROR)procedural_event_hooks=false;
    }
    void audit_procedural_events(uint32_t rd,uint32_t model,jkgm::direct_model_plan const &plan) {
        if(!procedural_event_hooks || !procedural_event_enabled() ||
           !active_native_fast_3do_owner || rd<0x100c4U)return;
        auto const start=std::chrono::steady_clock::now();
        auto &p=procedural_event_profile;
        uint32_t puppet=0,cuts=0,allocation=0;
        procedural_identity id{};
        if(!direct_model_read_value(rd+0x14U,puppet) || !puppet)return;
        if(!read_procedural_identity(rd-0xc4U,id) || id.model!=model ||
           id.count!=plan.node_count || !id.count || !id.array ||
           !direct_model_read_value(rd+0x28U,cuts) || cuts<0x10008U ||
           !direct_model_read_value(cuts-8U,allocation) ||
           (allocation&0x7fffU)<8U || ((allocation&0x7fffU)-8U)/4U<id.count) {
            ++p.audit_read_rejects;return;
        }
        jkgm::procedural_read_buffer current{};
        if(!direct_model_read(id.array,current.data(),size_t(id.count)*12U)){
            ++p.audit_read_rejects;return;
        }
        ++p.audit_samples;
        auto it=procedural_event_entries.find(rd);
        if(it!=procedural_event_entries.end() && !(it->second.id==id)) {
            procedural_event_entries.erase(it);it=procedural_event_entries.end();++p.identity_resets;
        }
        if(it==procedural_event_entries.end()) {
            // Diagnostic only, bounded to 2048 identities (24 MiB maximum).
            if(procedural_event_entries.size()>=2048U){++p.audit_capacity;return;}
            procedural_event_entry entry{};
            entry.id=id;entry.frame=gpu_frame_serial;
            entry.expected.assign(current.begin(),current.begin()+id.count);
            procedural_event_entries.emplace(rd,std::move(entry));++p.audit_initial;
        } else {
            auto &entry=it->second;entry.frame=gpu_frame_serial;
            bool match=true;
            for(auto const &node:plan.nodes) {
                unsigned const n=node.node;
                if(n>=id.count)continue;
                bool const dirty=(entry.dirty[n/64U]&(uint64_t(1)<<(n%64U)))!=0;
                if(current[n]!=entry.expected[n]) {
                    ++p.audit_misses;match=false;
                    log_articulated_pose_event("procedural_event_miss",model,rd,int(n),0,true);
                } else if(dirty)++p.audit_dirty_matches;
            }
            if(match)++p.audit_matches;
            std::copy_n(current.begin(),id.count,entry.expected.begin());
            entry.dirty.fill(0);
        }
        p.audit_ns+=elapsed_native_ns(start);
    }
    void report_procedural_event_audit(uint64_t frames) {
        if(!procedural_event_hooks || !procedural_event_enabled())return;
        auto const &p=procedural_event_profile;
        LOG_INFO("PERF procedural_pose_events frames=",frames,
            " head_calls=",p.head_calls," aim_calls=",p.aim_calls," resolved=",p.resolved,
            " changed_calls=",p.changed_calls," unchanged_calls=",p.unchanged_calls,
            " changed_joints=",p.changed_joints," tracked_changes=",p.tracked_changes,
            " read_rejects=",p.read_rejects," identity_rejects=",p.identity_rejects,
            " prewrite_misses=",p.prewrite_misses," audit_samples=",p.audit_samples,
            " audit_initial=",p.audit_initial," audit_matches=",p.audit_matches,
            " audit_misses=",p.audit_misses," audit_dirty_matches=",p.audit_dirty_matches,
            " audit_read_rejects=",p.audit_read_rejects," audit_capacity=",p.audit_capacity,
            " identity_resets=",p.identity_resets," retained=",procedural_event_entries.size(),
            " hook_us_avg=",double(p.hook_ns)/1000.0/double(frames),
            " audit_us_avg=",double(p.audit_ns)/1000.0/double(frames),
            " NOTE=two_verified_writers;expected_values_vs_reachable_nodes;no_cache_policy_change");
        procedural_event_profile={};
        for(auto it=procedural_event_entries.begin();it!=procedural_event_entries.end();) {
            if(gpu_frame_serial-it->second.frame>600U)it=procedural_event_entries.erase(it);
            else ++it;
        }
    }
    // KEY mutation audit. Native JKGM(5) puppet header is 8 bytes,
    // followed by four 0x134-byte tracks. Exclude callback pointers
    // (including our own temporary relay) and builder-owned cursor indices.
    // The latter are derived scratch, not playback inputs.
    using key_track_words=std::array<uint32_t,11>;
    struct key_event_snapshot {
        uint32_t paused=0;
        std::array<key_track_words,4> tracks{};
    };
    struct key_event_identity {
        uint32_t puppet=0,rd=0,model=0,owner=0,signature=0;
        bool operator==(key_event_identity const &b) const {
            return puppet==b.puppet && rd==b.rd && model==b.model &&
                owner==b.owner && signature==b.signature;
        }
    };
    struct key_event_difference {
        uint32_t tracks=0,fields=0;
        bool changed() const {return fields!=0;}
    };
    key_event_difference compare_key_events(key_event_snapshot const &a,key_event_snapshot const &b) {
        key_event_difference d{};
        if(a.paused!=b.paused)d.fields|=1U<<11U;
        for(unsigned t=0;t<4;++t)
            for(unsigned w=0;w<11;++w)
                if(a.tracks[t][w]!=b.tracks[t][w]) {
                    d.tracks|=1U<<t;d.fields|=1U<<w;
                }
        return d;
    }
    struct key_event_entry {
        key_event_identity id{};
        key_event_snapshot expected{};
        uint64_t frame=0,revision=0,last_change_ms=0;
        uint32_t pending_tracks=0,pending_fields=0;
        bool valid=true,dirty=false;
    };
    std::map<uint32_t,key_event_entry> key_event_entries;
    struct key_event_totals {
        uint64_t update_calls=0,advance_calls=0,lifecycle_calls=0,nested_calls=0,
            untracked_calls=0,resolved=0,changed=0,unchanged=0,read_rejects=0,
            identity_rejects=0,prewrite_misses=0,changed_tracks=0,
            cursor_changes=0,weight_changes=0,status_changes=0,key_changes=0,
            priority_changes=0,control_changes=0,
            samples=0,initial=0,matches=0,misses=0,dirty_matches=0,
            audit_read_rejects=0,capacity=0,identity_resets=0,reentrant_samples=0,
            no_tracks=0,frozen_puppets=0,advancing_puppets=0,fading_puppets=0,
            paused_puppets=0,unknown_puppets=0,
            allocated_tracks=0,contributing_tracks=0,frozen_tracks=0,
            advancing_tracks=0,fading_tracks=0,unknown_tracks=0,
            marker_zero_relays=0,marker_other_relays=0,hook_ns=0,audit_ns=0;
    } key_event_profile;
    bool key_event_hooks=false;
    bool key_event_tracking_requested() {
        return cached_draw_pose_enabled() || procedural_event_enabled();
    }
    bool key_event_enabled() {return key_event_hooks && key_event_tracking_requested();}
    // Read the currently attached identity before reading the puppet.
    // A recycled or detached pointer must never become a valid prediction.
    bool read_key_event_identity(uint32_t rd,key_event_identity &id) {
        id={};id.rd=rd;
        uint32_t type=0;
        if(!rd || !direct_model_read_value(rd,type) || type!=1U ||
           !direct_model_read_value(rd+4U,id.model) ||
           !direct_model_read_value(rd+0x14U,id.puppet) || !id.puppet ||
           !direct_model_read_value(rd+0x44U,id.owner) || !id.owner ||
           uintptr_t(id.owner)+0xc4U!=rd ||
           !direct_model_read_value(uintptr_t(id.owner)+0x74U,id.signature) ||
           !id.signature)return false;
        return true;
    }
    bool read_key_event_snapshot(key_event_identity const &id,key_event_snapshot &out) {
        key_event_identity current{};
        if(!read_key_event_identity(id.rd,current) || !(current==id))return false;
        std::array<uint32_t,0x4d8U/4U> raw;
        if(!direct_model_read(id.puppet,raw.data(),sizeof(raw)) || raw[1]!=id.rd)return false;
        out={};out.paused=raw[0];
        // status, auxiliary flags, priorities, speed, noise, blend, fade,
        // current/previous cursor, KEY pointer. Compare exact input bits.
        constexpr unsigned offsets[]={0,4,8,12,16,20,24,28,0x120,0x124,0x128};
        for(unsigned t=0;t<4;++t) {
            auto const *track=raw.data()+2U+t*(0x134U/4U);
            if(!track[0] && !track[0x128U/4U])continue;
            for(unsigned w=0;w<11;++w)out.tracks[t][w]=track[offsets[w]/4U];
        }
        return true;
    }
    void record_key_event_change(key_event_difference d) {
        auto &p=key_event_profile;
        if(!d.changed()){++p.unchanged;return;}
        ++p.changed;
        for(unsigned t=0;t<4;++t)if(d.tracks&(1U<<t))++p.changed_tracks;
        if(d.fields&((1U<<8U)|(1U<<9U)))++p.cursor_changes;
        if(d.fields&(1U<<6U))++p.weight_changes;
        if(d.fields&1U)++p.status_changes;
        if(d.fields&(1U<<10U))++p.key_changes;
        if(d.fields&((1U<<2U)|(1U<<3U)))++p.priority_changes;
        if(d.fields&((1U<<1U)|(1U<<4U)|(1U<<5U)|(1U<<7U)|(1U<<11U)))++p.control_changes;
    }
    enum class key_event_kind {update,advance,lifecycle};
    struct key_event_scope;
    thread_local key_event_scope *key_event_stack=nullptr;
    struct key_event_scope {
        key_event_scope *previous=nullptr;
        uint32_t puppet=0;
        key_event_identity id{};
        key_event_snapshot before{};
        bool active=false,captured=false;
        key_event_scope(void *native,key_event_kind kind) {
            if(!key_event_enabled())return;
            auto const start=std::chrono::steady_clock::now();
            auto &p=key_event_profile;
            if(kind==key_event_kind::update)++p.update_calls;
            else if(kind==key_event_kind::advance)++p.advance_calls;
            else ++p.lifecycle_calls;
            puppet=uint32_t(reinterpret_cast<uintptr_t>(native));
            for(auto *scope=key_event_stack;scope;scope=scope->previous)
                if(scope->puppet==puppet){++p.nested_calls;return;}
            previous=key_event_stack;key_event_stack=this;active=true;
            auto it=key_event_entries.find(puppet);
            if(it==key_event_entries.end() || !it->second.valid)++p.untracked_calls;
            else {
                id=it->second.id;
                if(!read_key_event_snapshot(id,before)) {
                    ++p.read_rejects;it->second.valid=false;
                } else {
                    captured=true;
                    auto &e=it->second;
                    auto const d=compare_key_events(e.expected,before);
                    if(d.changed()){
                        ++p.prewrite_misses;
                        e.pending_tracks|=d.tracks;e.pending_fields|=d.fields;
                    }
                }
            }
            p.hook_ns+=elapsed_native_ns(start);
        }
        key_event_scope(key_event_scope const &)=delete;
        key_event_scope &operator=(key_event_scope const &)=delete;
        ~key_event_scope() {
            if(!active)return;
            key_event_stack=previous;
            if(!captured)return;
            auto const start=std::chrono::steady_clock::now();
            auto &p=key_event_profile;
            // A native callback may reset the level, replace the model or
            // remove a puppet. Never retain a map iterator across the call.
            auto it=key_event_entries.find(puppet);
            if(it==key_event_entries.end() || !it->second.valid || !(it->second.id==id))
                ++p.identity_rejects;
            else {
                key_event_snapshot after{};
                if(!read_key_event_snapshot(id,after)){++p.read_rejects;it->second.valid=false;}
                else {
                    ++p.resolved;
                    auto const d=compare_key_events(before,after);
                    record_key_event_change(d);
                    auto &e=it->second;
                    if(d.changed()){++e.revision;e.last_change_ms=articulated_audit_ms();e.dirty=true;}
                    e.expected=after;
                }
            }
            p.hook_ns+=elapsed_native_ns(start);
        }
    };
    // All these routines have verified cdecl signatures in the supplied
    // binary. Preserve return values, arguments and callback ordering.
    template<uintptr_t Address,key_event_kind Kind,class R,class... Args>
    struct key_event_hook {
        using fn=R(__cdecl *)(void *,Args...);
        static inline fn real=reinterpret_cast<fn>(Address);
        static R __cdecl invoke(void *puppet,Args... args) {
            key_event_scope scope(puppet,Kind);
            return real(puppet,args...);
        }
        static LONG attach(){return DetourAttach(&(PVOID &)real,invoke);}
        static LONG detach(){return DetourDetach(&(PVOID &)real,invoke);}
    };
    using key_update_hook=key_event_hook<0x43f020U,key_event_kind::update,int,float>;
    using key_pause_hook=key_event_hook<0x43ea20U,key_event_kind::lifecycle,void,int>;
    using key_add_hook=key_event_hook<0x43ea30U,key_event_kind::lifecycle,int,void *,int,int>;
    using key_remove_hook=key_event_hook<0x43eb20U,key_event_kind::lifecycle,int,int>;
    using key_status_hook=key_event_hook<0x43eb80U,key_event_kind::lifecycle,int,int,int>;
    using key_play_hook=key_event_hook<0x43ebd0U,key_event_kind::lifecycle,int,int>;
    using key_fade_in_hook=key_event_hook<0x43ec00U,key_event_kind::lifecycle,int,int,float>;
    using key_fade_out_hook=key_event_hook<0x43ec60U,key_event_kind::lifecycle,int,int,float>;
    using key_speed_hook=key_event_hook<0x43ecc0U,key_event_kind::lifecycle,void,int,float>;
    using key_noise_hook=key_event_hook<0x43ece0U,key_event_kind::lifecycle,void,int,float>;
    using key_priority_hook=key_event_hook<0x43ed20U,key_event_kind::lifecycle,void,int,int,int>;
    using key_reset_hook=key_event_hook<0x43f110U,key_event_kind::lifecycle,void,int>;
    using key_hook_op=LONG(*)();
    constexpr key_hook_op key_event_attach_ops[]={key_update_hook::attach,key_pause_hook::attach,
        key_add_hook::attach,key_remove_hook::attach,key_status_hook::attach,key_play_hook::attach,
        key_fade_in_hook::attach,key_fade_out_hook::attach,key_speed_hook::attach,key_noise_hook::attach,
        key_priority_hook::attach,key_reset_hook::attach};
    constexpr key_hook_op key_event_detach_ops[]={key_update_hook::detach,key_pause_hook::detach,
        key_add_hook::detach,key_remove_hook::detach,key_status_hook::detach,key_play_hook::detach,
        key_fade_in_hook::detach,key_fade_out_hook::detach,key_speed_hook::detach,key_noise_hook::detach,
        key_priority_hook::detach,key_reset_hook::detach};
    void install_key_event_audit(bool advance_hook_ready) {
        if(!key_event_tracking_requested())return;
        // AdvanceTrack is already intercepted by the KEY callback relay.
        // Use that wrapper, not a second detour of the same entry point.
        using jkgm::cog_vm_fast::patch;
        patch<8> const signatures[]={
            {0x43f020U,{0x51,0x55,0x8b,0x6c,0x24,0x0c,0x57,0x33}},
            {0x43ea20U,{0x8b,0x4c,0x24,0x04,0x8b,0x44,0x24,0x08}},
            {0x43ea30U,{0x53,0x8b,0x5c,0x24,0x08,0x55,0x56,0x8d}},
            {0x43eb20U,{0x8b,0x44,0x24,0x08,0x56,0x8d,0x0c,0xc0}},
            {0x43eb80U,{0x8b,0x44,0x24,0x08,0x8d,0x0c,0xc0,0x8d}},
            {0x43ebd0U,{0x8b,0x44,0x24,0x08,0x8d,0x0c,0xc0,0x8d}},
            {0x43ec00U,{0x8b,0x44,0x24,0x08,0xd9,0x44,0x24,0x0c}},
            {0x43ec60U,{0x8b,0x44,0x24,0x08,0xd9,0x44,0x24,0x0c}},
            {0x43ecc0U,{0x8b,0x44,0x24,0x08,0xd9,0x44,0x24,0x0c}},
            {0x43ece0U,{0x8b,0x44,0x24,0x08,0xd9,0x44,0x24,0x0c}},
            {0x43ed20U,{0x8b,0x44,0x24,0x08,0x8d,0x0c,0xc0,0x8d}},
            {0x43f110U,{0x8b,0x44,0x24,0x08,0x56,0x57,0x8d,0x0c}}
        };
        patch<8> const builder{0x43f160U,{0x83,0xec,0x70,0x8b,0x4c,0x24,0x74,0x56}};
        if(!advance_hook_ready || reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x400000U ||
           !builder.matches(builder.original)){
            LOG_WARNING("ARTICULATED KEY event audit unavailable: advance relay or ABI");return;
        }
        for(auto const &sig:signatures)if(!sig.matches(sig.original)){
            LOG_WARNING("ARTICULATED KEY event audit unsupported writer address=",sig.address);return;
        }
        LONG error=DetourTransactionBegin();
        if(error!=NO_ERROR)return;
        error=DetourUpdateThread(GetCurrentThread());
        for(auto op:key_event_attach_ops)if(error==NO_ERROR)error=op();
        if(error!=NO_ERROR){DetourTransactionAbort();LOG_WARNING("ARTICULATED KEY event audit attach failed ",error);return;}
        error=DetourTransactionCommit();
        key_event_hooks=error==NO_ERROR;
        LOG_INFO("ARTICULATED KEY event audit ready=",key_event_hooks,
                 " NOTE=update_and_lifecycle_writers;existing_advance_relay;read_only");
    }
    void uninstall_key_event_audit() {
        if(!key_event_hooks || DetourTransactionBegin()!=NO_ERROR)return;
        LONG error=DetourUpdateThread(GetCurrentThread());
        for(auto op:key_event_detach_ops)if(error==NO_ERROR)error=op();
        if(error!=NO_ERROR){DetourTransactionAbort();return;}
        if(DetourTransactionCommit()==NO_ERROR)key_event_hooks=false;
    }
    void classify_key_event_snapshot(key_event_snapshot const &state) {
        auto &p=key_event_profile;
        bool any=false,contributing=false,advancing=false,fading=false,unknown=false;
        for(auto const &track:state.tracks) {
            uint32_t const status=track[0];
            if(!status && !track[10])continue;
            any=true;++p.allocated_tracks;
            bool const contributes=(status&2U)!=0 && track[10]!=0;
            if(contributes){++p.contributing_tracks;contributing=true;}
            // Conservative potential stability; no cache eligibility change.
            bool const uncertain=!status || !track[10] || (status&~0x1ffU)!=0;
            if(uncertain){unknown=true;++p.unknown_tracks;}
            if(status&0xcU){fading=true;++p.fading_tracks;}
            if(status && !(status&0x10U)){advancing=true;++p.advancing_tracks;}
            if(contributes && (status&0x10U) && !(status&0xcU) && !uncertain)
                ++p.frozen_tracks;
        }
        // Exclusive puppet categories, with fading taking precedence over
        // advancing. Track counts above are independent and may overlap.
        if(state.paused)++p.paused_puppets;
        else if(unknown)++p.unknown_puppets;
        else if(fading)++p.fading_puppets;
        else if(advancing)++p.advancing_puppets;
        else if(contributing)++p.frozen_puppets;
        else if(!any)++p.no_tracks;
        else ++p.unknown_puppets;
    }
    void audit_key_events(uint32_t rd,uint32_t model) {
        if(!key_event_enabled() || !active_native_fast_3do_owner)return;
        auto const start=std::chrono::steady_clock::now();
        auto &p=key_event_profile;
        uint32_t puppet=0;
        if(!direct_model_read_value(rd+0x14U,puppet) || !puppet)return;
        for(auto *scope=key_event_stack;scope;scope=scope->previous)
            if(scope->puppet==puppet){++p.reentrant_samples;return;}
        key_event_identity id{};
        key_event_snapshot current{};
        if(!read_key_event_identity(rd,id) || id.model!=model || id.puppet!=puppet ||
           !read_key_event_snapshot(id,current)){++p.audit_read_rejects;return;}
        ++p.samples;
        if(procedural_event_enabled())classify_key_event_snapshot(current);
        auto it=key_event_entries.find(puppet);
        if(it!=key_event_entries.end() && (!(it->second.id==id) || !it->second.valid)) {
            key_event_entries.erase(it);it=key_event_entries.end();++p.identity_resets;
        }
        if(it==key_event_entries.end()){
            if(key_event_entries.size()>=8192U){++p.capacity;return;}
            key_event_entry e{};e.id=id;e.expected=current;e.frame=gpu_frame_serial;
            key_event_entries.emplace(puppet,e);++p.initial;
        } else {
            auto &e=it->second;
            auto const d=compare_key_events(e.expected,current);
            if(d.changed())++p.misses;
            else {++p.matches;if(e.dirty)++p.dirty_matches;}
            if(procedural_event_enabled() && (d.changed() || e.pending_fields)) {
                auto &logs=cached_draw_pose_profile;
                if(logs.event_logs<64U) {
                    ++logs.event_logs;
                    LOG_INFO("PERF articulated_key_event event=key_state_miss 3do=",
                        active_native_debug_model_filename()," model_ptr=",model,
                        " rdthing=",rd," owner_key=",active_native_shadow_owner,
                        " frame=",gpu_frame_serial," puppet=",puppet,
                        " tracks=",d.tracks," fields=",d.fields,
                        " prewrite_tracks=",e.pending_tracks," prewrite_fields=",e.pending_fields);
                } else ++logs.event_logs_suppressed;
            }
            e.expected=current;e.frame=gpu_frame_serial;e.dirty=false;
            e.pending_tracks=0;e.pending_fields=0;
        }
        p.audit_ns+=elapsed_native_ns(start);
    }
    void report_key_event_audit(uint64_t frames) {
        if(!key_event_enabled())return;
        auto const &p=key_event_profile;
        LOG_INFO("PERF key_pose_events frames=",frames," update_calls=",p.update_calls,
            " advance_calls=",p.advance_calls," lifecycle_calls=",p.lifecycle_calls,
            " nested_calls=",p.nested_calls," untracked_calls=",p.untracked_calls,
            " resolved=",p.resolved," changed=",p.changed," unchanged=",p.unchanged,
            " changed_tracks=",p.changed_tracks," cursor_changes=",p.cursor_changes,
            " weight_changes=",p.weight_changes," status_changes=",p.status_changes,
            " key_changes=",p.key_changes," priority_changes=",p.priority_changes,
            " control_changes=",p.control_changes," read_rejects=",p.read_rejects,
            " identity_rejects=",p.identity_rejects," prewrite_misses=",p.prewrite_misses,
            " audit_samples=",p.samples," audit_initial=",p.initial," audit_matches=",p.matches,
            " audit_misses=",p.misses," audit_dirty_matches=",p.dirty_matches,
            " audit_read_rejects=",p.audit_read_rejects," audit_capacity=",p.capacity,
            " identity_resets=",p.identity_resets," reentrant_samples=",p.reentrant_samples,
            " no_tracks=",p.no_tracks," frozen_puppets=",p.frozen_puppets,
            " advancing_puppets=",p.advancing_puppets," fading_puppets=",p.fading_puppets,
            " paused_puppets=",p.paused_puppets," unknown_puppets=",p.unknown_puppets,
            " allocated_tracks=",p.allocated_tracks," contributing_tracks=",p.contributing_tracks,
            " frozen_tracks=",p.frozen_tracks," advancing_tracks=",p.advancing_tracks,
            " fading_tracks=",p.fading_tracks," unknown_tracks=",p.unknown_tracks,
            " marker_zero_relays=",p.marker_zero_relays," marker_other_relays=",p.marker_other_relays,
            " retained=",key_event_entries.size(),
            " hook_us_avg=",double(p.hook_ns)/1000.0/double(frames),
            " audit_us_avg=",double(p.audit_ns)/1000.0/double(frames),
            " NOTE=observed_puppets_only;exclusive_puppet_categories;track_categories_overlap;no_cache_policy_change");
        key_event_profile={};
    }
    // KEY coverage and guarded frozen-pose reuse. The audit-only
    // coverage path remains available when production reuse is disabled.
    // JKGM(5) 43f1b4..43f25b: KEY count +38, records +3c,
    // stride 2c, node index +20, entry count +24, entries +28.
    // 43f2f9..43f355: KEY type +2c & hierarchy type +48 selects
    // signed high/low priority, status&2 contributes, records indexed
    // by hierarchy node ID. Cursor scratch has 64 slots per track.
    bool frozen_pose_cache_requested() {
        return cached_draw_pose_enabled();
    }
    struct key_coverage {
        std::array<uint32_t,16> header{};
        std::array<uint64_t,2> resource{};
        uint64_t mask=0,frame=0;
        bool valid=false;
    };
    std::map<uint32_t,key_coverage> key_coverage_cache;
    struct key_coverage_totals {
        uint64_t attempts=0,coverage_hits=0,coverage_builds=0,coverage_rejects=0,
            no_frozen=0,unknown=0,still_live=0,stable=0,fully_frozen=0,
            masked_live=0,masked_tracks=0,anchors=0,input_resets=0,
            audit_matches=0,audit_mismatches=0,read_rejects=0,
            capacity=0,skipped_native=0,unobserved=0,prefilter_ns=0,ns=0,
            verify_attempts=0,verify_settling=0,verify_stamp_rejects=0,
            verify_input_rejects=0,verify_matrix_rejects=0,verify_candidates=0,
            verify_matches=0,verify_mismatches=0,verify_joints=0,
            audit_cross_mesh_epoch_matches=0,verify_cross_mesh_epoch_candidates=0,
            verify_lookup_ns=0,verify_restore_ns=0,verify_compare_ns=0,
            resource_rejects=0,cursor_rejects=0,resource_changes=0,
            resource_bytes=0,bypasses=0,queue_fallbacks=0,
            native_confirm_waits=0,periodic_refreshes=0;
        double max_error=0,verify_max_error=0;
    } key_coverage_profile;
    // Coverage-only diagnostics can share within a frame. For actual reuse
    // never trust a retained KEY address (including same-frame address reuse).
    // Read current headers, records and entry payloads, with a bounded cost.
    // Two independent word fingerprints are a content guard, not a lifetime
    // hook; no retained resource is ever dereferenced by a cached draw.
    bool read_key_coverage(uint32_t key,key_coverage &out,
        uint32_t const *cursor_indices=nullptr,float cursor=0.0f) {
        auto &p=key_coverage_profile;
        std::array<uint32_t,16> header{};
        if(!direct_model_read(key,header.data(),sizeof(header)))return false;
        auto it=key_coverage_cache.find(key);
        if(!cursor_indices && it!=key_coverage_cache.end() &&
           it->second.frame==gpu_frame_serial && it->second.header==header) {
            ++p.coverage_hits;out=it->second;return out.valid;
        }
        if(it==key_coverage_cache.end() && key_coverage_cache.size()>=4096U)
            key_coverage_cache.clear();
        key_coverage fresh{};fresh.header=header;fresh.frame=gpu_frame_serial;
        uint32_t const count=header[0x38U/4U],base=header[0x3cU/4U];
        // The native cursor array is limited to 64 entries. Reject
        // extended/noncanonical KEY layouts, not just truncated masks.
        bool ok=count<=64U;
        std::array<uint32_t,64U*11U> records{};
        if(ok && count)ok=direct_model_read(base,records.data(),size_t(count)*44U);
        constexpr size_t resource_limit=512U*1024U;
        size_t resource_bytes=sizeof(header)+size_t(count)*44U;
        fresh.resource={14695981039346656037ULL,0x9e3779b97f4a7c15ULL};
        auto mix=[&](uint32_t const *words,size_t n) {
            for(size_t i=0;i<n;++i) {
                fresh.resource[0]=(fresh.resource[0]^words[i])*1099511628211ULL;
                fresh.resource[1]^=uint64_t(words[i])+0x9e3779b97f4a7c15ULL+
                    (fresh.resource[1]<<6U)+(fresh.resource[1]>>2U);
            }
        };
        if(ok && cursor_indices) {
            mix(header.data(),header.size());mix(records.data(),size_t(count)*11U);
        }
        std::vector<uint32_t> payload;
        for(unsigned n=0;ok && n<count;++n) {
            auto const *node=records.data()+11U*n;
            uint32_t const entries=node[9];
            if(!entries)continue;
            if(node[8]!=n || entries>65536U ||
               !jkgm::direct_model_span(node[10],uint64_t(entries)*56U) ||
               !gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(node[10])),
                                  size_t(entries)*56U)){ok=false;break;}
            if(cursor_indices) {
                size_t const bytes=size_t(entries)*56U;
                if(bytes>resource_limit-resource_bytes) {
                    ++p.resource_rejects;ok=false;break;
                }
                payload.resize(bytes/4U);
                if(!direct_model_read(node[10],payload.data(),bytes)) {
                    ++p.resource_rejects;ok=false;break;
                }
                resource_bytes+=bytes;
                mix(payload.data(),payload.size());
                uint32_t const index=cursor_indices[n];
                if(index>=entries) {++p.cursor_rejects;ok=false;break;}
                float entry_frame=0;
                std::memcpy(&entry_frame,&payload[size_t(index)*14U],4U);
                // The builder's per-node indices may lag while a track is
                // masked; they must never be ahead of its playback cursor.
                // Leave them untouched: native evaluation catches up from
                // the last index, and native track reset/wrap clears them.
                if(!std::isfinite(entry_frame) || entry_frame>cursor) {
                    ++p.cursor_rejects;ok=false;break;
                }
            }
            fresh.mask|=uint64_t(1)<<n;
        }
        if(cursor_indices)p.resource_bytes+=resource_bytes;
        fresh.valid=ok;
        key_coverage_cache[key]=fresh;out=fresh;
        if(ok)++p.coverage_builds;else ++p.coverage_rejects;
        return ok;
    }
    struct key_effective_state {
        uint32_t contributing=0,effective=0,halted=0,overridden=0;
        uint64_t relevant=0;
        std::array<uint64_t,4> coverage{};
        std::array<uint32_t,4> types{};
        std::array<std::array<uint64_t,2>,4> resources{};
        std::array<key_track_words,4> inputs{};
        bool operator==(key_effective_state const &b) const {
            return contributing==b.contributing && effective==b.effective &&
                halted==b.halted && overridden==b.overridden && relevant==b.relevant &&
                coverage==b.coverage && types==b.types && resources==b.resources &&
                inputs==b.inputs;
        }
    };
    enum class key_coverage_result {stable,live,no_frozen,unknown};
    key_coverage_result classify_key_coverage(key_event_identity const &id,
        key_event_snapshot const &snapshot,
        uint32_t model,jkgm::direct_model_plan const &plan,key_effective_state &out) {
        out={};
        if(snapshot.paused || !plan.node_count || plan.node_count>64U)
            return key_coverage_result::unknown;
        bool frozen=false;
        for(auto const &t:snapshot.tracks)
            if(t[10] && (t[0]&2U) && (t[0]&0x10U) && !(t[0]&0xcU))frozen=true;
        if(!frozen)return key_coverage_result::no_frozen;
        // Include all reachable nodes (also non-drawable ancestors and
        // amputated branches). Conservative: disconnected slots omitted.
        uint32_t header[2]{};
        if(!direct_model_read(model+0x54U,header,sizeof(header)) ||
           header[0]!=plan.node_count ||
           !jkgm::direct_model_span(header[1],uint64_t(header[0])*0xb4U))
            return key_coverage_result::unknown;
        std::array<uint32_t,64> node_types{};
        for(auto const &node:plan.nodes) {
            if(node.node>=plan.node_count)return key_coverage_result::unknown;
            uint32_t fields[2]{};
            if(!direct_model_read(uintptr_t(header[1])+node.node*0xb4U+0x44U,
                                  fields,sizeof(fields)) || fields[0]!=node.node)
                return key_coverage_result::unknown;
            node_types[node.node]=fields[1];out.relevant|=uint64_t(1)<<node.node;
        }
        for(unsigned t=0;t<4;++t) {
            auto const &a=snapshot.tracks[t];
            uint32_t const status=a[0];
            if(!status && !a[10])continue;
            // Unrecognized flags, null active resource or malformed
            // weights/priorities are not eligible for a stability claim.
            if(!status || !a[10] || (status&~0x1ffU))return key_coverage_result::unknown;
            float weight=0;std::memcpy(&weight,&a[6],4);
            if(!std::isfinite(weight) || weight<0.0f || weight>1.0f ||
               a[2]>0x7fffffffU || a[3]>0x7fffffffU)
                return key_coverage_result::unknown;
            key_coverage key{};
            std::array<uint32_t,64> indices{};
            uint32_t const *cursor_indices=nullptr;
            float cursor=0.0f;
            if(frozen_pose_cache_requested()) {
                float speed=0.0f,previous=0.0f;
                std::memcpy(&speed,&a[4],4U);
                std::memcpy(&cursor,&a[8],4U);
                std::memcpy(&previous,&a[9],4U);
                // Verified track layout: 8-byte puppet header, 0x134-byte
                // tracks, 64 derived cursor indices at +0x20..+0x11f.
                // Never cache reverse, invalid or unreadable cursor state.
                if(!std::isfinite(speed) || speed<0.0f ||
                   !std::isfinite(cursor) || cursor<0.0f ||
                   !std::isfinite(previous) || previous<0.0f ||
                   !direct_model_read(uintptr_t(id.puppet)+8U+t*0x134U+0x20U,
                                      indices.data(),sizeof(indices))) {
                    ++key_coverage_profile.cursor_rejects;
                    return key_coverage_result::unknown;
                }
                cursor_indices=indices.data();
            }
            if(!read_key_coverage(a[10],key,cursor_indices,cursor))
                return key_coverage_result::unknown;
            out.resources[t]=key.resource;
            out.coverage[t]=key.mask & out.relevant;
            out.types[t]=key.header[0x2cU/4U];
            if(status&2U)out.contributing|=1U<<t;
            if((status&0x10U) && !(status&0xcU))out.halted|=1U<<t;
        }
        for(unsigned t=0;t<4;++t) {
            if(!(out.contributing&(1U<<t)))continue;
            uint64_t remaining=out.coverage[t];
            for(unsigned n=0;n<plan.node_count;++n) {
                uint64_t const bit=uint64_t(1)<<n;
                if(!(remaining&bit))continue;
                uint32_t const priority=snapshot.tracks[t][
                    (out.types[t]&node_types[n])?3:2];
                for(unsigned d=0;d<4;++d) {
                    if(d==t || !(out.contributing&out.halted&(1U<<d)) ||
                       !(out.coverage[d]&bit) ||
                       snapshot.tracks[d][6]!=0x3f800000U)continue;
                    uint32_t const higher=snapshot.tracks[d][
                        (out.types[d]&node_types[n])?3:2];
                    if(higher>priority){remaining&=~bit;break;}
                }
            }
            if(remaining)out.effective|=1U<<t;
            else out.overridden|=1U<<t;
        }
        if(!out.effective || (out.effective&~out.halted))
            return key_coverage_result::live;
        // Ignore cursor movement in proven overridden tracks only.
        // Keep status, KEY, priorities and weight for EVERY track, so
        // composition/fades always cause a fresh anchor. Speed and fade
        // rate alone do not affect current geometry.
        for(unsigned t=0;t<4;++t) {
            out.inputs[t]=snapshot.tracks[t];
            auto &a=out.inputs[t];
            a[4]=a[7]=0;
            if(!(out.effective&(1U<<t)))a[8]=a[9]=0;
        }
        return key_coverage_result::stable;
    }
    struct key_stability_entry {
        key_event_identity id{};
        key_effective_state effective{};
        uint64_t frame=0,pose=0,layout=0,mesh=0,acquired_ms=0,last_native_frame=0,anchor_version=0;
        bool native_confirmed=false;
        jkgm::cached_draw_pose_stamp stamp{};
        uint32_t rotation_ptr=0,cut_ptr=0,matrix_ptr=0,owner_puppet=0;
        std::vector<uint32_t> cuts;
        std::vector<jkgm::procedural_rotation> rotations;
        std::vector<jkgm::gpu_3do_matrix34> local;
        std::vector<uint32_t> nodes;
    };
    std::map<uint64_t,key_stability_entry> key_stability_entries;
    void audit_key_stability(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,void const *placement,uint32_t matrices,
        bool freshly_evaluated) {
        using namespace jkgm;
        if(!key_event_enabled() || key_event_stack || !active_native_fast_3do_owner ||
           !active_native_shadow_owner)return;
        auto const start=std::chrono::steady_clock::now();
        auto &p=key_coverage_profile;
        auto const owner=active_native_shadow_owner;
        // Only compare genuine fresh native matrices. Never compare the
        // previously cached renderer pose or a stale native frame.
        if(!freshly_evaluated){++p.skipped_native;return;}

        // The independent KEY event audit already captured this puppet
        // immediately before native evaluation. Use it for the cheap
        // candidate filter; re-read actual inputs only for candidates.
        uint32_t puppet=0;
        if(!direct_model_read_value(rd+0x14U,puppet) || !puppet) {
            key_stability_entries.erase(owner);p.prefilter_ns+=elapsed_native_ns(start);return;
        }
        auto const seen=key_event_entries.find(puppet);
        if(seen==key_event_entries.end() || !seen->second.valid ||
           seen->second.frame!=gpu_frame_serial || seen->second.id.rd!=rd ||
           seen->second.id.model!=model) {
            ++p.unobserved;key_stability_entries.erase(owner);
            p.prefilter_ns+=elapsed_native_ns(start);return;
        }
        bool frozen=false;
        for(auto const &t:seen->second.expected.tracks)
            if(t[10] && (t[0]&2U) && (t[0]&0x10U) && !(t[0]&0xcU))frozen=true;
        if(!frozen){
            ++p.no_frozen;key_stability_entries.erase(owner);
            p.prefilter_ns+=elapsed_native_ns(start);return;
        }
        p.prefilter_ns+=elapsed_native_ns(start);
        ++p.attempts;
        struct timer {uint64_t &ns;std::chrono::steady_clock::time_point start;
            ~timer(){ns+=elapsed_native_ns(start);}} elapsed{p.ns,std::chrono::steady_clock::now()};
        key_event_identity id{};
        key_event_snapshot snapshot{};
        uint32_t freeze=0;
        if(!read_key_event_identity(rd,id) || id.model!=model ||
           !read_key_event_snapshot(id,snapshot) ||
           !direct_model_read_value(rd+0x18U,freeze) || freeze) {
            ++p.unknown;key_stability_entries.erase(owner);return;
        }
        key_effective_state effective{};
        auto const result=classify_key_coverage(id,snapshot,model,plan,effective);
        if(result!=key_coverage_result::stable) {
            if(result==key_coverage_result::unknown)++p.unknown;
            else ++p.still_live;
            key_stability_entries.erase(owner);return;
        }
        ++p.stable;
        uint32_t const masked=effective.overridden&~effective.halted;
        if(masked){++p.masked_live;for(unsigned t=0;t<4;++t)if(masked&(1U<<t))++p.masked_tracks;}
        else ++p.fully_frozen;
        // Exact procedural and cut inputs, native authored model revision
        // (independent fingerprint), placement-relative native matrices.
        // Unrelated mesh epochs must not reset a frozen cache anchor.
        // Keep the full model fingerprint, targeted revision and uncertainty
        // epoch. The legacy coverage-only audit retains its mesh guard.
        auto const *observed=observe_articulated_model(model,articulated_audit_ms());
        uint32_t rotation_ptr=0,cut_ptr=0,allocation=0,stamp=0,frame=0;
        key_stability_entry current{};
        current.anchor_version=++prepared_anchor_sequence;
        current.id=id;current.effective=effective;current.frame=gpu_frame_serial;
        current.last_native_frame=gpu_frame_serial;
        current.acquired_ms=articulated_audit_ms();
        current.cuts.resize(plan.node_count);current.rotations.resize(plan.node_count);
        if(!observed ||
           !direct_model_read_value(rd+0x1cU,stamp) ||
           !direct_model_read_value(0x5703d8U,frame) || stamp!=frame ||
           !direct_model_read_value(rd+0x24U,rotation_ptr) ||
           !direct_model_read_value(rd+0x28U,cut_ptr) || cut_ptr<0x10008U ||
           !direct_model_read_value(cut_ptr-8U,allocation) ||
           (allocation&0x7fffU)<8U || ((allocation&0x7fffU)-8U)/4U<plan.node_count ||
           !direct_model_read(cut_ptr,current.cuts.data(),size_t(plan.node_count)*4U) ||
           !direct_model_read(rotation_ptr,current.rotations.data(),size_t(plan.node_count)*12U)) {
            ++p.read_rejects;key_stability_entries.erase(owner);return;
        }
        current.pose=observed->pose_revision;current.layout=observed->layout_revision;
        current.mesh=mesh_revision::current();
        current.stamp={current.pose,current.layout,observed->targeted.revision,
            frozen_pose_cache_requested()?0U:current.mesh,
            mesh_revision::pose_uncertainty_epoch(),rd,model,plan.geoset,plan.node_count};
        current.rotation_ptr=rotation_ptr;current.cut_ptr=cut_ptr;current.matrix_ptr=matrices;
        if(!direct_model_read_value(uintptr_t(id.owner)+0x12cU,current.owner_puppet)) {
            ++p.read_rejects;key_stability_entries.erase(owner);return;
        }
        gpu_3do_matrix34 world_placement{};
        std::memcpy(world_placement.data(),placement,48U);
        gpu_3do_inverse_basis inverse{};
        if(!gpu_3do_invert_placement(world_placement,inverse)){
            ++p.read_rejects;key_stability_entries.erase(owner);return;
        }
        bool const ok=visit_direct_model_nodes(plan,current.cuts.data(),
            [&](direct_model_node const &node) {
                gpu_3do_matrix34 world{},local{};
                if(!direct_model_read(uintptr_t(matrices)+node.node*48U,world.data(),48U) ||
                   !gpu_3do_extract_local_joint(world_placement,inverse,world,local))return false;
                current.nodes.push_back(node.node);
                current.local.push_back(local);return true;
            });
        if(!ok || current.local.empty()){
            ++p.read_rejects;key_stability_entries.erase(owner);return;
        }
        auto it=key_stability_entries.find(owner);
        if(it!=key_stability_entries.end()) {
            auto const &old=it->second;
            if(old.id==current.id && old.effective==current.effective &&
               (old.frame==current.frame || old.frame+1U==current.frame) &&
               old.stamp==current.stamp &&
               old.rotation_ptr==current.rotation_ptr && old.cut_ptr==current.cut_ptr &&
               old.matrix_ptr==current.matrix_ptr && old.owner_puppet==current.owner_puppet &&
               old.cuts==current.cuts && old.rotations==current.rotations &&
               old.nodes==current.nodes && old.local.size()==current.local.size()) {
                double error=0;
                for(size_t n=0;n<old.local.size();++n)for(unsigned k=0;k<12;++k)
                    error=std::max(error,std::abs(double(old.local[n][k])-current.local[n][k]));
                p.max_error=std::max(p.max_error,error);
                if(error>1e-4) {
                    ++p.audit_mismatches;
                    log_articulated_pose_event("key_coverage_pose_mismatch",model,rd,-1,error,true);
                    it->second=std::move(current);
                } else {
                    ++p.audit_matches;
                    if(old.mesh!=current.mesh)++p.audit_cross_mesh_epoch_matches;
                    // Arm actual reuse only after two distinct fresh-native
                    // frames agree; keep the original native-derived anchor.
                    if(old.last_native_frame!=current.frame)it->second.native_confirmed=true;
                    it->second.last_native_frame=current.frame;
                    it->second.frame=current.frame;
                }
                return;
            }
            if(old.effective.resources!=current.effective.resources)++p.resource_changes;
            ++p.input_resets;it->second=std::move(current);++p.anchors;return;
        }
        if(key_stability_entries.size()>=2048U){++p.capacity;return;}
        if(masked && the_config->profile_renderer && the_config->profile_articulated_3do) {
            auto &logs=cached_draw_pose_profile;
            if(logs.event_logs<32U) {
                ++logs.event_logs;
                LOG_INFO("PERF key_coverage_event event=masked_live_anchor 3do=",
                    active_native_debug_model_filename()," rdthing=",rd,
                    " owner_key=",owner," frame=",gpu_frame_serial,
                    " effective=",effective.effective," overridden=",effective.overridden,
                    " halted=",effective.halted," masked_live=",masked);
            } else ++logs.event_logs_suppressed;
        }
        key_stability_entries.emplace(owner,std::move(current));++p.anchors;
    }
    void report_key_coverage(uint64_t frames) {
        if(!key_event_enabled())return;
        auto const &p=key_coverage_profile;
        LOG_INFO("PERF key_coverage frames=",frames," attempts=",p.attempts,
            " coverage_hits=",p.coverage_hits," coverage_builds=",p.coverage_builds,
            " coverage_rejects=",p.coverage_rejects," no_frozen=",p.no_frozen,
            " unknown=",p.unknown," still_live=",p.still_live," stable=",p.stable,
            " fully_frozen=",p.fully_frozen," masked_live=",p.masked_live,
            " masked_tracks=",p.masked_tracks," anchors=",p.anchors,
            " input_resets=",p.input_resets," audit_matches=",p.audit_matches,
            " audit_mismatches=",p.audit_mismatches," max_error=",p.max_error,
            " cross_mesh_epoch_matches=",p.audit_cross_mesh_epoch_matches,
            " read_rejects=",p.read_rejects," capacity=",p.capacity,
            " skipped_native=",p.skipped_native," unobserved=",p.unobserved,
            " retained_keys=",key_coverage_cache.size(),
            " retained_anchors=",key_stability_entries.size(),
            " prefilter_us_avg=",double(p.prefilter_ns)/1000.0/double(frames),
            " candidate_us_avg=",double(p.ns)/1000.0/double(frames),
            " NOTE=frame_scoped_KEY_coverage;strict_frozen_full_weight_dominator;fresh_native_only;no_cache_policy_change");
        if(frozen_pose_cache_requested()) {
            LOG_INFO("PERF frozen_cached_pose frames=",frames,
                " verify_only=",the_config->experimental_articulated_3do_cached_pose_verify,
                " verify_enabled=",the_config->experimental_articulated_3do_cached_pose_verify,
                " attempts=",p.verify_attempts," settling=",p.verify_settling,
                " stamp_rejects=",p.verify_stamp_rejects," input_rejects=",p.verify_input_rejects,
                " matrix_rejects=",p.verify_matrix_rejects," candidates=",p.verify_candidates,
                " verified=",p.verify_matches," verify_mismatches=",p.verify_mismatches,
                " restored_joints=",p.verify_joints," max_verify_error=",p.verify_max_error,
                " cross_mesh_epoch_candidates=",p.verify_cross_mesh_epoch_candidates,
                " lookup_us_avg=",double(p.verify_lookup_ns)/1000.0/double(frames),
                " restore_us_avg=",double(p.verify_restore_ns)/1000.0/double(frames),
                " compare_us_avg=",double(p.verify_compare_ns)/1000.0/double(frames),
                " bypasses=",p.bypasses," queue_fallbacks=",p.queue_fallbacks,
                " native_confirm_waits=",p.native_confirm_waits,
                " periodic_refreshes=",p.periodic_refreshes,
                " resource_rejects=",p.resource_rejects," resource_changes=",p.resource_changes,
                " resource_bytes=",p.resource_bytes," cursor_rejects=",p.cursor_rejects,
                " NOTE=renderer_only;native_confirmed_anchor;periodic_native_refresh;KEY_payload_guard;cursor_indices_read_only;model_fingerprint_guard;no_global_mesh_stamp;no_native_stamp_writes");
        }
        key_coverage_profile={};
    }
    // Production cache expiry must not depend on profiling samples.
    void trim_key_pose_caches() {
        for(auto it=key_event_entries.begin();it!=key_event_entries.end();)
            if(gpu_frame_serial-it->second.frame>600U)it=key_event_entries.erase(it);
            else ++it;
        for(auto it=key_coverage_cache.begin();it!=key_coverage_cache.end();)
            if(gpu_frame_serial-it->second.frame>600U)it=key_coverage_cache.erase(it);else ++it;
        for(auto it=key_stability_entries.begin();it!=key_stability_entries.end();)
            if(gpu_frame_serial-it->second.frame>600U)it=key_stability_entries.erase(it);else ++it;
    }
    void invalidate_cached_draw(idle_pose_entry &e) {
        e.draw_valid=false;
        e.stable_since=0;
    }
    bool read_cached_draw_stamp(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,jkgm::cached_draw_pose_stamp &stamp,
        char const **reason=nullptr,bool *observed_stamp=nullptr,bool require_model_settled=true) {
        if(observed_stamp)*observed_stamp=false;
        auto fail=[&](char const *why){if(reason)*reason=why;return false;};
        if(!mesh_revision::pose_tracking_ready())return fail("tracking_unavailable");
        auto const now=articulated_audit_ms();
        auto const *o=observe_articulated_model(model,now);
        if(!o)return fail("observation_unavailable");
        stamp={o->pose_revision,o->layout_revision,o->targeted.revision,
               mesh_revision::current(),mesh_revision::pose_uncertainty_epoch(),
               rd,model,plan.geoset,plan.node_count};
        if(observed_stamp)*observed_stamp=true;
        if(now<o->last_change_ms || (require_model_settled && now-o->last_change_ms<3000U))
            return fail("model_settling");
        if(reason)*reason="ok";
        return true;
    }
    // Validate a native-derived frozen anchor before the native accessor.
    // Verification and functional modes use the same resource/input guards.
    bool prepare_frozen_cached_draw(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,uint32_t const *cuts,
        void const *placement,cached_draw_scratch &scratch) {
        using namespace jkgm;
        if(!key_event_enabled() || key_event_stack || !cached_draw_pose_enabled() ||
           !frozen_pose_cache_requested() ||
           !active_native_fast_3do_owner || !active_native_shadow_owner)return false;
        auto it=key_stability_entries.find(active_native_shadow_owner);
        if(it==key_stability_entries.end())return false;
        auto &p=key_coverage_profile;++p.verify_attempts;
        auto const start=std::chrono::steady_clock::now();
        auto const &old=it->second;
        auto reject=[&](uint64_t &counter) {
            ++counter;p.verify_lookup_ns+=elapsed_native_ns(start);
            key_stability_entries.erase(it);return false;
        };
        uint64_t const now_ms=articulated_audit_ms();
        if((old.frame!=gpu_frame_serial && old.frame+1U!=gpu_frame_serial) ||
           now_ms<old.acquired_ms)return reject(p.verify_input_rejects);
        // Only reuse a previous-frame anchor. No baked-cache settling timer.
        if(old.frame==gpu_frame_serial) {
            ++p.verify_settling;p.verify_lookup_ns+=elapsed_native_ns(start);return false;
        }
        bool const verify=the_config->experimental_articulated_3do_cached_pose_verify;
        if(!verify && !old.native_confirmed) {
            ++p.native_confirm_waits;p.verify_lookup_ns+=elapsed_native_ns(start);return false;
        }
        // Periodically force real native preparation even in bypass mode.
        // This exercises native cursor catch-up and re-audits the fixed anchor.
        if(!verify && gpu_frame_serial-old.last_native_frame>=120U) {
            ++p.periodic_refreshes;p.verify_lookup_ns+=elapsed_native_ns(start);return false;
        }
        cached_draw_pose_stamp stamp{};
        if(!read_cached_draw_stamp(rd,model,plan,stamp,nullptr,nullptr,false))
            return reject(p.verify_stamp_rejects);
        bool const cross_mesh_epoch=stamp.mesh!=old.mesh;
        stamp.mesh=0;
        if(!(stamp==old.stamp))return reject(p.verify_stamp_rejects);
        key_event_identity id{};key_event_snapshot snapshot{};
        uint32_t header[6]{},owner_puppet=0,allocation=0;
        if(!read_key_event_identity(rd,id) || !(id==old.id) ||
           !read_key_event_snapshot(id,snapshot) ||
           !direct_model_read(rd+0x14U,header,sizeof(header)) ||
           header[0]!=id.puppet || header[1] ||
           header[3]!=old.matrix_ptr || header[4]!=old.rotation_ptr ||
           header[5]!=old.cut_ptr || header[5]<0x10008U ||
           !direct_model_read_value(uintptr_t(id.owner)+0x12cU,owner_puppet) ||
           owner_puppet!=old.owner_puppet ||
           !direct_model_read_value(header[5]-8U,allocation) ||
           (allocation&0x7fffU)<8U || ((allocation&0x7fffU)-8U)/4U<plan.node_count ||
           old.cuts.size()!=plan.node_count || old.rotations.size()!=plan.node_count)
            return reject(p.verify_input_rejects);
        key_effective_state effective{};
        if(classify_key_coverage(id,snapshot,model,plan,effective)!=key_coverage_result::stable)
            return reject(p.verify_input_rejects);
        if(effective.resources!=old.effective.resources)++p.resource_changes;
        if(!(effective==old.effective))return reject(p.verify_input_rejects);
        procedural_read_buffer rotations;
        std::array<uint32_t,64> current_cuts{};
        if(plan.node_count>current_cuts.size() ||
           !direct_model_read(header[4],rotations.data(),size_t(plan.node_count)*12U) ||
           !direct_model_read(header[5],current_cuts.data(),size_t(plan.node_count)*4U) ||
           !std::equal(old.rotations.begin(),old.rotations.end(),rotations.begin()) ||
           !std::equal(old.cuts.begin(),old.cuts.end(),current_cuts.begin()) ||
           !std::equal(old.cuts.begin(),old.cuts.end(),cuts))
            return reject(p.verify_input_rejects);
        gpu_3do_matrix34 world_placement{};
        std::memcpy(world_placement.data(),placement,48U);
        gpu_3do_inverse_basis inverse{};
        if(!gpu_3do_invert_placement(world_placement,inverse))
            return reject(p.verify_matrix_rejects);
        p.verify_lookup_ns+=elapsed_native_ns(start);
        if(!verify && the_config->experimental_articulated_3do_persistent_palette &&
           the_config->experimental_articulated_3do_whole_model) {
            size_t k=0;
            bool const matches=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
                return k<old.nodes.size() && old.nodes[k++]==node.node;
            });
            if(!matches || k!=old.nodes.size() || old.local.size()!=k)
                return reject(p.verify_matrix_rejects);
            if(scratch.defer(plan.node_count,old.anchor_version,world_placement,old.local,old.nodes,true,2U)) {
                ++p.verify_candidates;
                if(cross_mesh_epoch)++p.verify_cross_mesh_epoch_candidates;
                return true;
            }
        }
        if(!scratch.acquire(plan.node_count))return false;
        auto const restore=std::chrono::steady_clock::now();
        size_t index=0;
        bool const ok=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
            if(index>=old.local.size() || index>=old.nodes.size() || old.nodes[index]!=node.node)return false;
            auto &world=cached_draw_world[node.node];
            world=gpu_3do_restore_world_joint(world_placement,old.local[index++]);
            return gpu_3do_matrix_finite(world);
        });
        p.verify_restore_ns+=elapsed_native_ns(restore);
        if(!ok || index!=old.local.size()){
            ++p.verify_matrix_rejects;key_stability_entries.erase(it);return false;
        }
        ++p.verify_candidates;p.verify_joints+=index;
        if(cross_mesh_epoch)++p.verify_cross_mesh_epoch_candidates;
        return true;
    }
    void compare_frozen_cached_verification(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,uint32_t const *cuts,uint32_t matrices) {
        using namespace jkgm;
        auto const start=std::chrono::steady_clock::now();
        auto &p=key_coverage_profile;
        double error=0;int failed_node=-1;
        bool const ok=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
            gpu_3do_matrix34 native{};
            bool const match=direct_model_read(uintptr_t(matrices)+node.node*48U,native.data(),48U) &&
                cached_pose_world_matches(cached_draw_world[node.node],native,error);
            if(!match)failed_node=int(node.node);
            return match;
        });
        p.verify_max_error=std::max(p.verify_max_error,error);
        if(ok)++p.verify_matches;
        else {
            ++p.verify_mismatches;
            key_stability_entries.erase(active_native_shadow_owner);
            log_articulated_pose_event("frozen_cached_verify_mismatch",model,rd,failed_node,error,true);
        }
        p.verify_compare_ns+=elapsed_native_ns(start);
    }
    bool cached_draw_cuts_match(idle_pose_entry const &e,
        uint32_t const *cuts,size_t nodes) {
        if(e.draw_cuts.size()!=(nodes+63U)/64U)return false;
        for(size_t w=0;w<e.draw_cuts.size();++w)
            if(e.draw_cuts[w]!=jkgm::cached_pose_cut_word(cuts,nodes,w))return false;
        return true;
    }
    // A renderer pose anchor is independent of GPU geometry acquisition.
    // Confirm the same native node-local matrices over a settling interval;
    // never anchor from a renderer-restored pose.
    // Compare active skeleton coverage, not the nodes that currently have meshes.
    bool cached_draw_nodes_match(idle_pose_entry const &e,
        jkgm::direct_model_plan const &plan,uint32_t const *cuts) {
        size_t index=0;
        bool const ok=jkgm::visit_direct_model_nodes(plan,cuts,[&](jkgm::direct_model_node const &node) {
            if(index>=e.draw_nodes.size() || e.draw_nodes[index]!=node.node)return false;
            ++index;return true;
        });
        return ok && index==e.draw_nodes.size();
    }
    void acquire_cached_draw(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,uint32_t const *cuts,
        void const *native_placement,uint32_t matrices) {
        using namespace jkgm;
        if(!cached_draw_pose_enabled() || !active_native_shadow_owner)return;
        auto it=idle_pose_entries.find(active_native_shadow_owner);
        auto discard=[&] {
            if(it!=idle_pose_entries.end()) {
                idle_pose_bytes-=it->second.bytes();
                idle_pose_entries.erase(it);it=idle_pose_entries.end();
            }
        };
        idle_draw_inputs inputs{};
        procedural_read_buffer rotations;
        cached_draw_pose_stamp stamp{};
        if(!cached_draw_inputs(rd,plan,inputs,rotations,false) ||
           !read_cached_draw_stamp(rd,model,plan,stamp,nullptr,nullptr,false)) {
            discard();return;
        }
        auto &p=cached_draw_pose_profile;
        auto const begin=std::chrono::steady_clock::now();
        auto const now=articulated_audit_ms();
        gpu_3do_matrix34 placement{};
        std::memcpy(placement.data(),native_placement,sizeof(placement));
        gpu_3do_inverse_basis inverse{};
        if(!gpu_3do_invert_placement(placement,inverse)){discard();++p.matrix_rejects;return;}
        bool const same=it!=idle_pose_entries.end() && it->second.stable_since &&
            it->second.draw_stamp==stamp && it->second.idle_inputs==inputs &&
            (it->second.last_used==gpu_frame_serial || it->second.last_used+1U==gpu_frame_serial) &&
            cached_draw_cuts_match(it->second,cuts,plan.node_count) &&
            cached_draw_nodes_match(it->second,plan,cuts) &&
            (!inputs.puppet || procedural_inputs_match(plan,rotations,it->second.draw_procedural));
        if(same) {
            auto &e=it->second;
            double error=0;
            bool const match=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
                gpu_3do_matrix34 world{},local{};
                std::memcpy(world.data(),reinterpret_cast<void const *>(uintptr_t(matrices)+node.node*48U),48U);
                if(!gpu_3do_extract_local_joint(placement,inverse,world,local))return false;
                for(unsigned i=0;i<12;++i)
                    error=std::max(error,std::abs(double(local[i])-e.draw_local[node.node][i]));
                return error<=1e-4;
            });
            if(match) {
                bool const distinct=e.last_used!=gpu_frame_serial;
                e.last_used=gpu_frame_serial;
                if(!e.draw_valid && distinct && now>=e.stable_since && now-e.stable_since>=3000U) {
                    e.draw_valid=true;
                    if(inputs.puppet)++p.idle_acquired;
                    ++p.acquired;
                    log_articulated_pose_event(inputs.puppet?"idle_acquired":"acquired",model,rd);
                }
                p.acquire_ns+=elapsed_native_ns(begin);return;
            }
        }
        discard();
        if(idle_pose_entries.size()>=8192U){++p.budget_rejects;return;}
        idle_pose_entry fresh{};
        fresh.anchor_version=++prepared_anchor_sequence;
        fresh.draw_stamp=stamp;fresh.idle_inputs=inputs;
        fresh.stable_since=now;fresh.last_used=gpu_frame_serial;
        fresh.draw_local.resize(plan.node_count);
        fresh.draw_cuts.resize((plan.node_count+63U)/64U);
        for(size_t w=0;w<fresh.draw_cuts.size();++w)
            fresh.draw_cuts[w]=cached_pose_cut_word(cuts,plan.node_count,w);
        bool const ok=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
            gpu_3do_matrix34 world{};
            std::memcpy(world.data(),reinterpret_cast<void const *>(uintptr_t(matrices)+node.node*48U),48U);
            fresh.draw_nodes.push_back(node.node);
            return gpu_3do_extract_local_joint(placement,inverse,world,fresh.draw_local[node.node]);
        });
        if(!ok || fresh.draw_nodes.empty()){++p.matrix_rejects;return;}
        if(inputs.puppet) {
            fresh.draw_procedural.reserve(plan.nodes.size());
            for(auto const &node:plan.nodes)fresh.draw_procedural.push_back(rotations[node.node]);
        }
        if(fresh.bytes()>idle_pose_budget-idle_pose_bytes){++p.budget_rejects;return;}
        idle_pose_bytes+=fresh.bytes();
        idle_pose_entries.emplace(active_native_shadow_owner,std::move(fresh));
        p.acquire_ns+=elapsed_native_ns(begin);
    }
    bool prepare_cached_draw(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,uint32_t const *cuts,
        void const *native_placement,cached_draw_scratch &scratch) {
        using namespace jkgm;
        auto &p=cached_draw_pose_profile;
        ++p.attempts;
        auto const start=std::chrono::steady_clock::now();
        auto const it=idle_pose_entries.find(active_native_shadow_owner);
        idle_draw_inputs inputs{};
        procedural_read_buffer rotations;
        if(!cached_draw_inputs(rd,plan,inputs,rotations)) {
            if(it!=idle_pose_entries.end() && it->second.draw_valid) {
                log_articulated_pose_event("puppet_inputs_ineligible",model,rd);
                invalidate_cached_draw(it->second);
            }
            ++p.puppet_rejects;return false;
        }
        if(it==idle_pose_entries.end() || !it->second.draw_valid) {
            ++p.no_anchor;return false;
        }
        auto &e=it->second;
        auto reject=[&](uint64_t &counter,char const *reason,int node=-1) {
            ++counter;invalidate_cached_draw(e);
            p.lookup_ns+=elapsed_native_ns(start);
            log_articulated_pose_event(reason,model,rd,node);
            return false;
        };
        if(!mesh_revision::pose_tracking_ready())return reject(p.tracking_rejects,"tracking_changed");
        if(e.last_used!=gpu_frame_serial && e.last_used+1U!=gpu_frame_serial)
            return reject(p.gap_rejects,"visibility_gap");
        cached_draw_pose_stamp now{};
        char const *stamp_reason="unknown";bool observed_stamp=false;
        bool const stamp_read=read_cached_draw_stamp(rd,model,plan,now,&stamp_reason,&observed_stamp);
        if(!stamp_read || !(now==e.draw_stamp) || e.draw_local.size()!=plan.node_count) {
            auto const &old=e.draw_stamp;
            auto &logs=cached_draw_pose_profile;
            if(logs.event_logs<32U) {
                ++logs.event_logs;
                LOG_INFO("PERF articulated_stamp_reject 3do=",active_native_debug_model_filename(),
                    " rdthing=",rd," owner_key=",active_native_shadow_owner," frame=",gpu_frame_serial,
                    " stamp_read=",stamp_read," observed=",observed_stamp," reason=",stamp_reason,
                    " model_pose=",observed_stamp && now.model_pose!=old.model_pose,
                    " layout=",observed_stamp && now.layout!=old.layout," target=",observed_stamp && now.target!=old.target,
                    " mesh=",observed_stamp && now.mesh!=old.mesh," uncertainty=",observed_stamp && now.uncertainty!=old.uncertainty,
                    " rd=",observed_stamp && now.rd!=old.rd," model=",observed_stamp && now.model!=old.model,
                    " geoset=",observed_stamp && now.geoset!=old.geoset," nodes=",observed_stamp && now.nodes!=old.nodes,
                    " palette_size=",e.draw_local.size()!=plan.node_count);
            } else ++logs.event_logs_suppressed;
            return reject(p.stamp_rejects,"stamp_changed");
        }
        if(!cached_draw_nodes_match(e,plan,cuts))return reject(p.stamp_rejects,"node_coverage_changed");
        if(!cached_draw_cuts_match(e,cuts,plan.node_count))return reject(p.cut_rejects,"cuts_changed");
        if(!(inputs==e.idle_inputs))
            return reject(p.procedural_rejects,"procedural_identity_changed");
        if(inputs.puppet && !procedural_inputs_match(plan,rotations,e.draw_procedural)) {
            int changed_node=-1;
            if(e.draw_procedural.size()==plan.nodes.size())
                for(size_t k=0;k<plan.nodes.size();++k) {
                    auto const n=plan.nodes[k].node;
                    if(n<plan.node_count && rotations[n]!=e.draw_procedural[k]) {
                        changed_node=int(n);break;
                    }
                }
            return reject(p.procedural_rejects,"procedural_rotation_changed",changed_node);
        }
        gpu_3do_matrix34 placement{};
        std::memcpy(placement.data(),native_placement,sizeof(placement));
        gpu_3do_inverse_basis inverse{};
        if(!gpu_3do_invert_placement(placement,inverse))return reject(p.matrix_rejects,"invalid_placement");
        p.lookup_ns+=elapsed_native_ns(start);
        if(the_config->experimental_articulated_3do_persistent_palette &&
           the_config->experimental_articulated_3do_whole_model &&
           !the_config->experimental_articulated_3do_cached_pose_verify &&
           scratch.defer(plan.node_count,e.anchor_version,placement,e.draw_local,e.draw_nodes,false,1U)) {
            ++p.candidates;if(inputs.puppet)++p.idle_candidates;
            return true;
        }
        if(!scratch.acquire(plan.node_count))return false;
        auto const restore=std::chrono::steady_clock::now();
        uint64_t restored=0;
        bool const ok=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
            auto &world=cached_draw_world[node.node];
            world=gpu_3do_restore_world_joint(placement,e.draw_local[node.node]);
            ++restored;return gpu_3do_matrix_finite(world);
        });
        p.restore_ns+=elapsed_native_ns(restore);
        if(!ok){
            ++p.matrix_rejects;invalidate_cached_draw(e);
            log_articulated_pose_event("restore_failed",model,rd);return false;
        }
        ++p.candidates;p.restored_joints+=restored;
        if(inputs.puppet)++p.idle_candidates;
        return true;
    }
    unsigned animation_fps_limit() {
        if(!cached_draw_pose_enabled() || the_config->experimental_articulated_3do_cached_pose_verify ||
           the_config->experimental_3do_animation_fps_limit<=0)return 0;
        return unsigned(std::min(1000,the_config->experimental_3do_animation_fps_limit));
    }
    uint64_t limited_pose_now_us() {
        return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    bool limited_pose_is_due(limited_pose_entry const &entry,unsigned fps) {
        return jkgm::fps_limited_sample_due(limited_pose_now_us(),
            entry.sampled_at_us,fps,entry.sampled_fps);
    }
    void erase_limited_pose(uint64_t owner) {
        auto it=limited_pose_entries.find(owner);
        if(it!=limited_pose_entries.end()) {
            limited_pose_bytes-=it->second.pose.bytes();
            limited_pose_entries.erase(it);
        }
    }
    // KEY cursor and procedural rotation changes are intentionally sampled.
    // Allocation and structural identity changes are never sampled.
    bool limited_pose_identity(uint32_t rd,jkgm::direct_model_plan const &plan,
        std::array<uint32_t,6> &identity,uint32_t &owner_puppet) {
        using namespace jkgm;
        auto const owner=uintptr_t(active_native_shadow_owner>>32U);
        if(!owner || !direct_model_read_value(owner+0x12cU,owner_puppet) ||
           !direct_model_read(uintptr_t(rd)+0x14U,identity.data(),sizeof(identity)) ||
           identity[1])return false;
        identity[2]=0; // native frame stamp, not identity
        if(!direct_model_span(identity[3],uint64_t(plan.node_count)*48U))return false;
        if(!identity[0])return !owner_puppet;
        if(!idle_draw_abi_matches())return false;
        uint32_t allocation=0;
        if(identity[5]<0x10008U || !direct_model_read_value(identity[5]-8U,allocation))return false;
        allocation&=0x7fffU;
        return allocation>=8U && (allocation-8U)/4U>=plan.node_count &&
            direct_model_span(identity[4],uint64_t(plan.node_count)*12U) &&
            direct_model_span(identity[5],uint64_t(plan.node_count)*4U);
    }
    bool prepare_limited_pose(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,uint32_t const *cuts,
        void const *native_placement,cached_draw_scratch &scratch,unsigned fps) {
        using namespace jkgm;
        auto &p=limited_pose_profile;
        auto const start=std::chrono::steady_clock::now();
        ++p.attempts;
        auto const owner=active_native_shadow_owner;
        auto const it=limited_pose_entries.find(owner);
        auto finish=[&](bool ok){p.lookup_ns+=elapsed_native_ns(start);return ok;};
        if(it==limited_pose_entries.end()){++p.no_anchor;return finish(false);}
        auto &e=it->second;
        auto &pose=e.pose;
        if(limited_pose_is_due(e,fps)){++p.due;return finish(false);}
        std::array<uint32_t,6> identity{};
        uint32_t owner_puppet=0;
        uint32_t hierarchy=0;
        auto reject=[&] {
            ++p.guard_rejects;erase_limited_pose(owner);return finish(false);
        };
        // Deliberately sampled FPS mode is not a strict frozen-pose cache:
        // model COG pose setters and KEY cursors may change between slots.
        // Do not resample because of an occluded/invisible frame gap either.
        // Pose allocation, hierarchy ownership, and amputation coverage
        // remain guards. Mesh topology/source generations are not pose epochs.
        if(!limited_pose_identity(rd,plan,identity,owner_puppet) ||
           identity!=e.identity || owner_puppet!=e.owner_puppet ||
           !e.model_hierarchy ||
           !direct_model_read_value(uintptr_t(model)+0x58U,hierarchy) ||
           hierarchy!=e.model_hierarchy ||
           !fps_limited_structure_epochs_match(pose.draw_stamp,
               rd,model,plan.geoset,plan.node_count,
               mesh_revision::pose_uncertainty_epoch()) ||
           !cached_draw_cuts_match(pose,cuts,plan.node_count) ||
           !cached_draw_nodes_match(pose,plan,cuts))return reject();
        gpu_3do_matrix34 placement{};
        std::memcpy(placement.data(),native_placement,sizeof(placement));
        gpu_3do_inverse_basis inverse{};
        if(!gpu_3do_invert_placement(placement,inverse))return reject();
        if(the_config->experimental_articulated_3do_persistent_palette &&
           the_config->experimental_articulated_3do_whole_model &&
           scratch.defer(plan.node_count,pose.anchor_version,placement,pose.draw_local,pose.draw_nodes,false,3U)) {
            pose.last_used=gpu_frame_serial;return finish(true);
        }
        if(!scratch.acquire(plan.node_count))return finish(false);
        uint64_t restored=0;
        bool const ok=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
            auto &world=cached_draw_world[node.node];
            world=gpu_3do_restore_world_joint(placement,pose.draw_local[node.node]);
            ++restored;return gpu_3do_matrix_finite(world);
        });
        if(!ok)return reject();
        pose.last_used=gpu_frame_serial;
        p.restored_joints+=restored;
        return finish(true);
    }
    // FPS-limited diagnostics only: compare a scheduled live refresh with
    // the previous renderer-owned sample BEFORE acquire_limited_pose replaces
    // that sample. No additional native accessor calls or cache mutations.
    // A translation resembling another joint is only a lead, not proof of a
    // slot permutation: real KEY animation can also move joints nearby.
    void audit_limited_pose_transition(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,void const *native_placement,
        uint32_t matrices,
        std::shared_ptr<jkgm::articulated_3do_draw_state const> const &articulated) {
        using namespace jkgm;
        if(!the_config->profile_renderer || !the_config->profile_articulated_3do ||
           !active_native_shadow_owner)return;
        auto const old=limited_pose_entries.find(active_native_shadow_owner);
        if(old==limited_pose_entries.end() ||
           !limited_pose_is_due(old->second,animation_fps_limit()))return;
        auto const &sample=old->second.pose;
        if(sample.draw_stamp.rd!=rd || sample.draw_stamp.model!=model ||
           sample.draw_stamp.nodes!=plan.node_count ||
           sample.draw_local.size()!=plan.node_count ||
           !native_placement || !gpu_span_readable(native_placement,48U) ||
           !direct_model_span(matrices,uint64_t(plan.node_count)*48U) ||
           !gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(matrices)),
                              size_t(plan.node_count)*48U))return;
        auto &stats=limited_pose_profile;
        ++stats.transition_checks;
        if(!articulated || !articulated->source)++stats.transition_without_packet;
        gpu_3do_matrix34 placement{};
        std::memcpy(placement.data(),native_placement,sizeof(placement));
        if(!gpu_3do_matrix_finite(placement))return;
        struct old_joint {
            uint32_t node=0;
            std::array<double,3> position{};
        };
        std::vector<old_joint> old_joints;
        old_joints.reserve(sample.draw_nodes.size());
        for(uint32_t node:sample.draw_nodes) {
            if(node>=sample.draw_local.size())continue;
            auto const world=gpu_3do_restore_world_joint(placement,sample.draw_local[node]);
            if(!gpu_3do_matrix_finite(world))continue;
            old_joints.push_back({node,{{world[9],world[10],world[11]}}});
        }
        auto distance=[](std::array<double,3> const &a,
                         std::array<double,3> const &b) {
            const double dx=a[0]-b[0],dy=a[1]-b[1],dz=a[2]-b[2];
            return std::sqrt(dx*dx+dy*dy+dz*dz);
        };
        static uint64_t detailed_logs=0;
        uint64_t logged_this_model=0;
        for(auto const &node:plan.nodes) {
            if(!node.mesh)continue;
            auto const self=std::find_if(old_joints.begin(),old_joints.end(),
                [&](old_joint const &j){return j.node==node.node;});
            if(self==old_joints.end())continue;
            gpu_3do_matrix34 native{};
            std::memcpy(native.data(),reinterpret_cast<void const *>(
                uintptr_t(matrices)+size_t(node.node)*48U),48U);
            if(!gpu_3do_matrix_finite(native))continue;
            ++stats.transition_joint_checks;
            const std::array<double,3> now{{native[9],native[10],native[11]}};
            const double own=distance(now,self->position);
            uint32_t nearest_node=node.node;
            double nearest=std::numeric_limits<double>::infinity();
            for(auto const &other:old_joints) {
                if(other.node==node.node)continue;
                double const d=distance(now,other.position);
                if(d<nearest){nearest=d;nearest_node=other.node;}
            }
            double packet_basis=0,packet_translation=0;
            int slot=-1;
            uint64_t mesh_id=0;
            if(articulated && articulated->source) {
                auto const &source=*articulated->source;
                auto const found=std::find(source.native_nodes.begin(),
                                           source.native_nodes.end(),node.node);
                if(found!=source.native_nodes.end()) {
                    size_t const k=size_t(found-source.native_nodes.begin());
                    slot=int(k);
                    if(k<source.mesh_ids.size())mesh_id=source.mesh_ids[k];
                    if(k<articulated->pose.joints.size() &&
                       k<articulated->pose.active.size() &&
                       articulated->pose.active[k]) {
                        auto const packet=unpack_articulated_3do_joint(
                            articulated->pose.joints[k]);
                        for(unsigned j=0;j<12;++j) {
                            double const e=std::abs(double(native[j])-packet[j]);
                            if(j<9)packet_basis=std::max(packet_basis,e);
                            else packet_translation=std::max(packet_translation,e);
                        }
                    }
                }
            }
            stats.transition_max_packet_translation=std::max(
                stats.transition_max_packet_translation,packet_translation);
            stats.transition_max_packet_basis=std::max(
                stats.transition_max_packet_basis,packet_basis);
            bool const alias=nearest_node!=node.node && own>0.75 &&
                nearest<0.2 && nearest*3.0<own;
            bool const packet_mismatch=packet_basis>0.005 ||
                packet_translation>0.025;
            if(alias)++stats.transition_alias_candidates;
            if(packet_mismatch)++stats.transition_packet_mismatches;
            if((alias || packet_mismatch) && detailed_logs<96U &&
               logged_this_model<4U) {
                ++detailed_logs;++logged_this_model;
                LOG_INFO("PERF fps_refresh_joint_anomaly 3do=",
                    active_native_debug_model_filename(),
                    " model_ptr=",model," rdthing=",rd,
                    " owner_key=",active_native_shadow_owner,
                    " frame=",gpu_frame_serial," native_node=",node.node,
                    " source_slot=",slot," mesh_id=",mesh_id,
                    " candidate_other_node=",nearest_node,
                    " prior_own_distance=",own," prior_other_distance=",nearest,
                    " packet_basis_error=",packet_basis,
                    " packet_translation_error=",packet_translation,
                    " old_sample_fps=",old->second.sampled_fps,
                    " old_sample_age_us=",limited_pose_now_us()-old->second.sampled_at_us,
                    " kind=",alias?(packet_mismatch?"alias_and_packet":"alias_candidate")
                                :"packet_mismatch",
                    " NOTE=refresh_boundary_only;no_extra_native_evaluation");
            }
        }
    }
    void acquire_limited_pose(uint32_t rd,uint32_t model,
        jkgm::direct_model_plan const &plan,uint32_t const *cuts,
        void const *native_placement,uint32_t matrices,unsigned fps) {
        using namespace jkgm;
        auto &p=limited_pose_profile;
        auto const start=std::chrono::steady_clock::now();
        auto const owner=active_native_shadow_owner;
        // A transient native draw or compact-queue failure must NOT
        // reacquire an unscheduled live pose. Retain the sampled anchor
        // until its actual per-Thing minimum interval has elapsed.
        const auto old=limited_pose_entries.find(owner);
        if(old!=limited_pose_entries.end() && !limited_pose_is_due(old->second,fps)) {
            ++p.retained_in_interval;
            p.acquire_ns+=elapsed_native_ns(start);
            return;
        }
        erase_limited_pose(owner);
        limited_pose_entry fresh{};
        auto &pose=fresh.pose;
        auto reject=[&] {++p.guard_rejects;p.acquire_ns+=elapsed_native_ns(start);};
        if(!limited_pose_identity(rd,plan,fresh.identity,fresh.owner_puppet) ||
           fresh.identity[3]!=matrices ||
           !direct_model_read_value(uintptr_t(model)+0x58U,fresh.model_hierarchy) ||
           !fresh.model_hierarchy ||
           !read_cached_draw_stamp(rd,model,plan,pose.draw_stamp,nullptr,nullptr,false)) {
            reject();return;
        }
        gpu_3do_matrix34 placement{};
        std::memcpy(placement.data(),native_placement,sizeof(placement));
        gpu_3do_inverse_basis inverse{};
        if(!gpu_3do_invert_placement(placement,inverse)){reject();return;}
        pose.last_used=gpu_frame_serial;
        pose.anchor_version=++prepared_anchor_sequence;
        fresh.sampled_fps=fps;
        fresh.sampled_at_us=limited_pose_now_us();
        pose.draw_local.resize(plan.node_count);
        pose.draw_cuts.resize((plan.node_count+63U)/64U);
        for(size_t w=0;w<pose.draw_cuts.size();++w)
            pose.draw_cuts[w]=cached_pose_cut_word(cuts,plan.node_count,w);
        bool const ok=visit_direct_model_nodes(plan,cuts,[&](direct_model_node const &node) {
            gpu_3do_matrix34 world{};
            std::memcpy(world.data(),reinterpret_cast<void const *>(uintptr_t(matrices)+node.node*48U),48U);
            gpu_3do_matrix34 &local=pose.draw_local[node.node];
            if(!gpu_3do_extract_local_joint(placement,inverse,world,local))
                return false;
            // A sampled renderer pose must preserve the native world
            // translation as well as its orientation. This is checked
            // only on scheduled acquisition, never on cache hits.
            const auto reconstructed=gpu_3do_restore_world_joint(placement,local);
            double maximum_error=0;
            if(!cached_pose_world_matches(reconstructed,world,maximum_error)) {
                ++p.captured_world_parity_rejects;
                log_articulated_pose_event("fps_sample_world_parity_mismatch",
                    model,rd,int(node.node),maximum_error,true);
                return false;
            }
            pose.draw_nodes.push_back(node.node);
            return true;
        });
        if(!ok || pose.draw_nodes.empty()){reject();return;}
        if(limited_pose_entries.size()>=8192U || pose.bytes()>idle_pose_budget-limited_pose_bytes) {
            ++p.budget_rejects;p.acquire_ns+=elapsed_native_ns(start);return;
        }
        // Profiling-only source-model fingerprint. It is intentionally
        // independent of GL palette selection and mesh revision events, so
        // actors with unusual hierarchies or local bases can be identified
        // even when a glitch occurs without any SetModelNodeMesh call.
        if(the_config->profile_renderer && the_config->profile_articulated_3do) {
            static std::unordered_set<uint32_t> logged_models;
            if(logged_models.size()<128U && logged_models.insert(model).second) {
                size_t drawable=0;
                std::unordered_set<uint32_t> unique_meshes;
                for(auto const &node:plan.nodes)if(node.mesh) {
                    ++drawable;unique_meshes.insert(node.mesh);
                }
                size_t mirrored=0,nonorthogonal=0;
                double scale_delta=0.0,axis_dot=0.0;
                for(uint32_t node:pose.draw_nodes) {
                    if(node>=pose.draw_local.size())continue;
                    auto const &m=pose.draw_local[node];
                    auto const length=[&](unsigned base) {
                        double const a=m[base],b=m[base+1],c=m[base+2];
                        return std::sqrt(a*a+b*b+c*c);
                    };
                    double const a=length(0),b=length(3),c=length(6);
                    scale_delta=std::max(scale_delta,std::max(
                        std::abs(a-1.0),std::max(std::abs(b-1.0),std::abs(c-1.0))));
                    auto const dot=[&](unsigned x,unsigned y) {
                        return std::abs(double(m[x])*m[y]+double(m[x+1])*m[y+1]+
                                        double(m[x+2])*m[y+2]);
                    };
                    double const cross=std::max(dot(0,3),std::max(dot(0,6),dot(3,6)));
                    axis_dot=std::max(axis_dot,cross);
                    if(std::abs(a-1.0)>1e-3 || std::abs(b-1.0)>1e-3 ||
                       std::abs(c-1.0)>1e-3 || cross>1e-3)++nonorthogonal;
                    double const det=double(m[0])*(double(m[4])*m[8]-double(m[5])*m[7])-
                        double(m[3])*(double(m[1])*m[8]-double(m[2])*m[7])+
                        double(m[6])*(double(m[1])*m[5]-double(m[2])*m[4]);
                    if(det<0.0)++mirrored;
                }
                LOG_INFO("PERF fps_model_layout 3do=",
                    active_native_debug_model_filename()," model_ptr=",model,
                    " rdthing=",rd," owner_key=",owner,
                    " geoset=",plan.geoset," declared_nodes=",plan.node_count,
                    " reachable_nodes=",pose.draw_nodes.size(),
                    " drawable_nodes=",drawable," unique_mesh_addresses=",unique_meshes.size(),
                    " repeated_mesh_nodes=",drawable-unique_meshes.size(),
                    " nonorthogonal_local_joints=",nonorthogonal,
                    " mirrored_local_joints=",mirrored,
                    " max_axis_length_delta=",scale_delta,
                    " max_axis_dot=",axis_dot,
                    " NOTE=first_valid_sample_per_model;not_inferred_glitch");
            }
        }
        limited_pose_bytes+=pose.bytes();
        limited_pose_entries.emplace(owner,std::move(fresh));
        ++p.refreshes;p.acquire_ns+=elapsed_native_ns(start);
    }
    void trim_articulated_local_poses() {
        for(auto it=prepared_pose_memos.begin();it!=prepared_pose_memos.end();)
            if(gpu_frame_serial-it->second.last_used>120U) {
                prepared_pose_bytes-=it->second.bytes;it=prepared_pose_memos.erase(it);
            } else ++it;
        for(auto it=limited_pose_entries.begin();it!=limited_pose_entries.end();) {
            if(gpu_frame_serial-it->second.pose.last_used>600U) {
                limited_pose_bytes-=it->second.pose.bytes();it=limited_pose_entries.erase(it);
            } else ++it;
        }
        for(auto it=idle_pose_entries.begin();it!=idle_pose_entries.end();) {
            if(gpu_frame_serial-it->second.last_used>600U) {
                idle_pose_bytes-=it->second.bytes();it=idle_pose_entries.erase(it);
            } else ++it;
        }
        for(auto it=articulated_model_observations.begin();it!=articulated_model_observations.end();) {
            if(gpu_frame_serial-it->second.frame>600U)it=articulated_model_observations.erase(it);
            else ++it;
        }
        for(auto it=articulated_local_poses.begin();it!=articulated_local_poses.end();) {
            if(gpu_frame_serial-it->second.last_used>600U) {
                articulated_local_bytes-=it->second.bytes();
                it=articulated_local_poses.erase(it);
                ++articulated_local_profile.evictions;
            } else ++it;
        }
    }
    // Only publish reconstructed matrices if ALL active joints pass.
    // Deferred draw packets own their usual world-space snapshot; no
    // renderer consumer borrows this mutable cache or changes GL layout.
    void test_articulated_local_pose(jkgm::articulated_3do_source const &source,
        void const *native_placement,jkgm::articulated_3do_pose &pose,
        uint32_t model,uint32_t rd,jkgm::direct_model_plan const &plan) {
        using namespace jkgm;
        auto &p=articulated_local_profile;
        ++p.attempts;
        auto const owner=active_native_shadow_owner;
        if(!owner || !active_native_fast_3do_owner) {++p.owner_rejects;return;}
        auto it=articulated_local_poses.find(owner);
        auto discard=[&] {
            if(it!=articulated_local_poses.end()) {
                articulated_local_bytes-=it->second.bytes();
                articulated_local_poses.erase(it);
                it=articulated_local_poses.end();
            }
        };
        gpu_3do_matrix34 placement{};
        if(!native_placement || !gpu_span_readable(native_placement,sizeof(placement))) {
            discard();++p.inverse_rejects;return;
        }
        std::memcpy(placement.data(),native_placement,sizeof(placement));
        auto const begin=std::chrono::steady_clock::now();
        gpu_3do_inverse_basis inverse{};
        if(!gpu_3do_invert_placement(placement,inverse)) {
            discard();++p.inverse_rejects;return;
        }
        size_t const count=pose.joints.size(),words=(count+63U)/64U;
        bool const audit_enabled=articulated_mutation_audit_enabled();
        if(it!=articulated_local_poses.end() &&
           (it->second.source_id!=source.id || it->second.joints.size()!=count ||
            it->second.audit_anchor.size()!=(audit_enabled?count:0U))) {
            if(audit_enabled)++articulated_mutation_profile.source_changes;
            discard();
        }
        bool const reused=it!=articulated_local_poses.end();
        if(!reused) {
            if(articulated_local_poses.size()>=8192U) {++p.budget_rejects;return;}
            articulated_local_entry fresh;
            fresh.source_id=source.id;
            fresh.joints.resize(count);fresh.active.resize(words);
            if(audit_enabled)fresh.audit_anchor.resize(count);
            if(fresh.bytes()>articulated_local_budget-articulated_local_bytes) {
                ++p.budget_rejects;return;
            }
            articulated_local_bytes+=fresh.bytes();
            it=articulated_local_poses.emplace(owner,std::move(fresh)).first;
            ++p.allocations;
        } else ++p.reuses;
        auto &entry=it->second;
        bool moved=reused && entry.last_used+1U==gpu_frame_serial &&
            entry.placement!=placement;
        double local_delta=0,previous_delta=0,anchor_delta=0;
        int anchor_node=-1;
        bool same_mask=true;
        bool const contiguous=reused &&
            (entry.last_used==gpu_frame_serial || entry.last_used+1U==gpu_frame_serial);
        for(size_t k=0;k<count;++k) {
            uint64_t const bit=uint64_t(1)<<(k%64U);
            bool const was_active=(entry.active[k/64U]&bit)!=0;
            bool const active=pose.active[k]!=0;
            if(was_active!=active)same_mask=false;
            if(!active) {
                entry.active[k/64U]&=~bit;
                entry.joints[k]={};
                continue;
            }
            auto const world=unpack_articulated_3do_joint(pose.joints[k]);
            gpu_3do_matrix34 local{};
            if(!gpu_3do_extract_local_joint(placement,inverse,world,local)) {
                discard();++p.inverse_rejects;return;
            }
            if((moved || (audit_enabled && contiguous)) && was_active) {
                auto const old=unpack_articulated_3do_joint(entry.joints[k]);
                for(unsigned i=0;i<12;++i)
                    previous_delta=std::max(previous_delta,std::abs(double(local[i])-old[i]));
                if(moved)local_delta=previous_delta;
            }
            if(audit_enabled && entry.audit.anchored && was_active) {
                auto const anchor=unpack_articulated_3do_joint(entry.audit_anchor[k]);
                for(unsigned i=0;i<12;++i) {
                    double const delta=std::abs(double(local[i])-anchor[i]);
                    if(delta>anchor_delta) {
                        anchor_delta=delta;
                        anchor_node=k<source.native_nodes.size()?int(source.native_nodes[k]):-1;
                    }
                }
            }
            entry.joints[k]=pack_articulated_3do_joint(local);
            entry.active[k/64U]|=bit;
            ++p.joints;
        }
        p.extract_ns+=elapsed_native_ns(begin);
        auto const restore=std::chrono::steady_clock::now();
        articulated_local_rebuilt.resize(count);
        bool parity=true;
        for(size_t k=0;k<count;++k) {
            if(!(entry.active[k/64U]&(uint64_t(1)<<(k%64U)))) {
                articulated_local_rebuilt[k]={};continue;
            }
            auto const native=unpack_articulated_3do_joint(pose.joints[k]);
            auto const rebuilt=gpu_3do_restore_world_joint(placement,
                unpack_articulated_3do_joint(entry.joints[k]));
            if(!gpu_3do_matrix_finite(rebuilt)) {parity=false;break;}
            for(unsigned i=0;i<12;++i) {
                double const error=std::abs(double(rebuilt[i])-native[i]);
                auto &peak=i<9?p.max_basis_error:p.max_translation_error;
                peak=std::max(peak,error);
                double const limit=(i<9?1e-5:1e-4)+
                    4.0*std::numeric_limits<float>::epsilon()*std::abs(double(native[i]));
                if(error>limit)parity=false;
            }
            articulated_local_rebuilt[k]=pack_articulated_3do_joint(rebuilt);
        }
        if(parity) {
            if(audit_enabled) {
                auto const audit_begin=std::chrono::steady_clock::now();
                auto &a=articulated_mutation_profile;
                uint64_t const now=articulated_audit_ms();
                auto const *observed=observe_articulated_model(model,now);
                uint64_t activity=0;bool busy=false;
                bool known=observe_articulated_activity(rd,activity,busy) && observed;
                // Exact snapshots protect reuse; this signature only resets
                // settling when any relevant procedural input changes.
                if(cached_draw_pose_enabled() && !busy) {
                    idle_draw_inputs inputs{};
                    procedural_read_buffer rotations;
                    if(!cached_draw_inputs(rd,plan,inputs,rotations,false))known=false;
                    else if(inputs.puppet) {
                        ++cached_draw_pose_profile.procedural_samples;
                        activity=pose_audit_hash_word(activity,inputs.owner_puppet);
                        activity=pose_audit_hash_word(activity,inputs.rotations);
                        activity=pose_audit_hash_word(activity,inputs.matrices);
                        activity=pose_audit_hash_word(activity,inputs.cuts);
                        for(auto const &node:plan.nodes)
                            for(auto word:rotations[node.node])
                                activity=pose_audit_hash_word(activity,word);
                    }
                }
                bool const model_settled=observed && now>=observed->last_change_ms &&
                    now-observed->last_change_ms>=3000U;
                if(!model_settled)++a.model_waits;
                if(contiguous && !same_mask)++a.mask_changes;
                if(contiguous && previous_delta>1e-4)++a.local_changes;
                if(entry.audit.initialized && entry.audit.activity_signature!=activity)
                    ++a.activity_changes;
                if(entry.audit.initialized && observed &&
                   (entry.audit.pose_revision!=observed->pose_revision ||
                    entry.audit.layout_revision!=observed->layout_revision))++a.model_invalidations;
                auto const outcome=entry.audit.observe(now,
                    observed?observed->pose_revision:0U,
                    observed?observed->layout_revision:0U,activity,known,busy,
                    contiguous,same_mask,previous_delta,anchor_delta,model_settled);
                switch(outcome) {
                    case pose_audit_outcome::armed:
                        std::copy(entry.joints.begin(),entry.joints.end(),entry.audit_anchor.begin());
                        ++a.armed;break;
                    case pose_audit_outcome::matched:++a.predicted;++a.matches;break;
                    case pose_audit_outcome::mismatch:
                        ++a.predicted;++a.mismatches;
                        a.max_mismatch=std::max(a.max_mismatch,anchor_delta);
                        log_articulated_pose_event("anchor_mismatch",model,rd,anchor_node,anchor_delta,true);
                        break;
                    default:++a.settling;break;
                }
                a.audit_ns+=elapsed_native_ns(audit_begin);
            }
            std::copy(articulated_local_rebuilt.begin(),articulated_local_rebuilt.end(),
                      pose.joints.begin());
            entry.placement=placement;entry.last_used=gpu_frame_serial;
            ++p.accepted;
            // Diagnostic only: changing placement does not prove a Thing
            // is unanimated. Test with a known fixed local pose in motion.
            if(moved && same_mask) {
                ++p.moved_samples;
                p.max_moved_local_delta=std::max(p.max_moved_local_delta,local_delta);
                if(local_delta<=1e-4)++p.moved_local_matches;
            }
        } else {discard();++p.parity_rejects;}
        p.restore_ns+=elapsed_native_ns(restore);
    }
    uint64_t articulated_owned_bytes(jkgm::articulated_3do_source const &s) {
        return uint64_t(s.vertices.capacity())*sizeof(jkgm::gpu_3do_vertex)+
            uint64_t(s.indices.capacity())*sizeof(uint32_t)+
            uint64_t(s.vertex_joints.capacity()+s.group_joints.capacity())*sizeof(uint16_t)+
            uint64_t(s.groups.capacity())*sizeof(jkgm::gpu_3do_group)+
            uint64_t(s.face_planes.capacity())*sizeof(jkgm::gpu_3do_face_plane)+
            uint64_t(s.native_nodes.capacity()+s.joint_index_offsets.capacity())*sizeof(uint32_t)+
            uint64_t(s.mesh_ids.capacity())*sizeof(uint64_t)+
            uint64_t(s.mesh_geometry.capacity())*sizeof(std::shared_ptr<jkgm::gpu_3do_geometry const>)+
            uint64_t(s.material_refs.capacity()+s.solid_material_refs.capacity())*
                sizeof(std::pair<uintptr_t,int32_t>);
    }
    // A memo pins its world packet's source. Release only the source
    // selected for reclamation; unrelated pose anchors survive pressure.
    void evict_prepared_memos_for_source(uint64_t source) {
        for(auto it=prepared_pose_memos.begin();it!=prepared_pose_memos.end();) {
            if(it->second.source==source) {
                prepared_pose_bytes-=it->second.bytes;
                it=prepared_pose_memos.erase(it);
                ++prepared_pose_profile.source_memo_evictions;
            } else ++it;
        }
    }
    void trim_articulated_profile_sources() {
        for(auto it=articulated_sources.begin();it!=articulated_sources.end();) {
            if(gpu_frame_serial-it->second.last_used>600U) {
                evict_prepared_memos_for_source(it->second.geometry->id);
                articulated_source_bytes-=it->second.bytes;
                it=articulated_sources.erase(it);
            } else ++it;
        }
    }
    bool make_articulated_source_room(uint64_t bytes) {
        if(bytes>articulated_profile_budget)return false;
        while(bytes>articulated_profile_budget-articulated_source_bytes) {
            // A memo-owned packet is reclaimable only if the memo itself
            // is the sole packet owner. Never count a queued packet as a
            // reclaimable pin, and never evict a current-frame source.
            std::unordered_map<uint64_t,size_t> memo_pins;
            for(auto const &item:prepared_pose_memos)
                if(item.second.world && item.second.world.use_count()==1)
                    ++memo_pins[item.second.source];
            auto victim=articulated_sources.end();
            for(auto it=articulated_sources.begin();it!=articulated_sources.end();++it) {
                if(it->second.last_used==gpu_frame_serial)continue;
                auto const pin=memo_pins.find(it->second.geometry->id);
                auto const reclaimable=pin==memo_pins.end()?0U:pin->second;
                if(size_t(it->second.geometry.use_count())!=1U+reclaimable)continue;
                if(victim==articulated_sources.end() ||
                   it->second.last_used<victim->second.last_used)victim=it;
            }
            if(victim==articulated_sources.end())return false;
            evict_prepared_memos_for_source(victim->second.geometry->id);
            if(victim->second.geometry.use_count()!=1)return false;
            articulated_source_bytes-=victim->second.bytes;
            articulated_sources.erase(victim);
            ++articulated_profile.evictions;
        }
        return true;
    }
    std::shared_ptr<jkgm::articulated_3do_draw_state const> profile_articulated_source(jkgm::direct_model_plan const &plan,
                                    uint32_t const *cuts,uint32_t model,
                                    uint32_t matrices,
                                    articulated_prepared_queue *prepared=nullptr,
                                    void const *local_placement=nullptr,uint32_t local_rd=0,
                                    void const *cached_placement=nullptr,unsigned cached_kind=0,
                                    cached_draw_scratch *cached=nullptr) {
        using namespace jkgm;
        auto &p=articulated_profile;
        ++p.attempts;
        if(!mesh_revision::active()) {++p.revision_rejects;return {};}
        auto const start=std::chrono::steady_clock::now();
        // Match the native queue's RGB extension probe, even when a cached
        // pointer was null. Do not confuse new vertex tint with old geometry.
        static bool const rgb_extension=[] {
            constexpr uint8_t sig[]={0xc7,0x43,0x6c,0,0,0,0};
            auto const *at=reinterpret_cast<void const *>(0x009001C0U);
            return gpu_span_readable(at,sizeof(sig)) &&
                   std::memcmp(at,sig,sizeof(sig))==0;
        }();
        auto it=articulated_sources.end();
        bool model_memo_hit=false,model_memo_auditing=false;
        uint64_t audit_source_id=0;
        std::vector<uint64_t> audit_source_key;
        uint64_t const memo_id=(uint64_t(model)<<32)|uint64_t(plan.geoset);
        uint64_t const mesh_epoch=mesh_revision::current();
        // Cross-frame reuse is bounded by a full native validation at most
        // 64 rendered frames apart. The actual mutable source remains owned
        // by articulated_sources; the memo carries only detached snapshots.
        // Global registered mesh mutator epoch is intentionally conservative:
        // any mesh COG edit forces full source validation on the next draw.
        constexpr uint64_t model_memo_max_age_frames=64U;
        constexpr size_t model_memo_max_entries=512U;
        if(prepared) {
            if(gpu_frame_serial<articulated_model_memo_frame ||
               gpu_frame_serial-articulated_model_memo_frame>=64U) {
                // Bound pinned metadata and avoid retaining unloaded models.
                // This sweep never runs more than once per 64 frames.
                for(auto stale=articulated_model_memos.begin();
                    stale!=articulated_model_memos.end();) {
                    if(stale->second.stamp.frame>gpu_frame_serial ||
                       gpu_frame_serial-stale->second.stamp.frame>model_memo_max_age_frames)
                        stale=articulated_model_memos.erase(stale);
                    else ++stale;
                }
                articulated_model_memo_frame=gpu_frame_serial;
            }
            auto memo=articulated_model_memos.find(memo_id);
            if(memo==articulated_model_memos.end())++p.model_memo_misses;
            else if(!memo->second.stamp.matches(model,gpu_frame_serial,mesh_epoch,plan,
                                                model_memo_max_age_frames)) {
                if(memo->second.stamp.frame<=gpu_frame_serial &&
                   gpu_frame_serial-memo->second.stamp.frame>model_memo_max_age_frames)
                    ++p.model_memo_expirations;
                else ++p.model_memo_invalidations;
                articulated_model_memos.erase(memo);
            } else {
                auto const begin=direct_pose_clock(the_config->profile_renderer);
                it=articulated_sources.find(memo->second.source_key);
                if(it==articulated_sources.end() ||
                   it->second.geometry->id!=memo->second.source_id) {
                    articulated_model_memos.erase(memo);
                    it=articulated_sources.end();
                    ++p.model_memo_invalidations;
                } else if(the_config->profile_renderer &&
                          (p.model_memo_hits+p.model_memo_audits+1U)%256U==0U) {
                    // A sampled full validation can reject the memo too:
                    // detach it *before* checking native mesh headers.
                    model_memo_auditing=true;
                    audit_source_id=memo->second.source_id;
                    audit_source_key=memo->second.source_key;
                    articulated_model_memos.erase(memo);
                    ++p.model_memo_audits;
                    it=articulated_sources.end();
                } else {
                    prepared->by_node=memo->second.by_node;
                    prepared->memo_meshes=&memo->second.parts;
                    prepared->memo_mutation_epoch=mesh_epoch;
                    prepared->source_cache=&it->second;
                    model_memo_hit=true;
                    ++p.model_memo_hits;++p.hits;
                    if(memo->second.stamp.frame!=gpu_frame_serial)
                        ++p.model_memo_cross_frame_hits;
                    p.acquire_ns+=elapsed_native_ns(start);
                    if(the_config->profile_renderer)
                        p.model_memo_hit_ns+=elapsed_native_ns(begin);
                }
            }
        }
        if(!model_memo_hit) {
        std::vector<uint64_t> key;
        std::vector<articulated_3do_part> parts;
        key.reserve(3U+plan.nodes.size()*2U);
        parts.reserve(plan.nodes.size());
        if(prepared)prepared->meshes.reserve(plan.nodes.size());
        // Geometry layout and immutable mesh IDs identify the combined
        // source. Native model identity, placement and pose do not.
        key.push_back(0U);key.push_back(plan.geoset);key.push_back(plan.node_count);
        // ALL root-reachable drawable nodes, including amputated subtrees.
        // Reuse validated immutable mesh snapshots; no camera-frustum
        // filtering, no native reads of stale cut-node matrices.
        bool complete=true;
        for(auto const &node:plan.nodes) {
            if(!node.mesh)continue;
            native_mesh m{};
            if(!direct_model_read(node.mesh,&m,sizeof(m))) {complete=false;break;}
            if(m.num_vertices<=0 || m.num_faces<=0) {
                if(prepared) {
                    prepared->meshes.push_back({m,nullptr,uintptr_t(node.mesh)});
                    prepared->by_node[node.node]=uint16_t(prepared->meshes.size());
                }
                continue;
            }
            if(m.geometry_mode!=4) {complete=false;break;}
            auto const found=gpu_mesh_cache.find(
                reinterpret_cast<void const *>(uintptr_t(node.mesh)));
            if(found==gpu_mesh_cache.end()) {complete=false;break;}
            auto &e=found->second;
            float const *rgb=nullptr;
            if((rgb_extension && !direct_model_read_value(node.mesh+0x6cU,rgb)) ||
               !e.id || !e.geometry || e.source_checked_generation!=mesh_revision::source_current(uintptr_t(m.faces)) ||
               e.material_checked_generation!=mesh_revision::material_current(uintptr_t(m.faces)) ||
               e.vertices!=m.vertices || e.faces!=m.faces || e.rgb!=rgb ||
               e.uvs!=m.uvs || e.normals!=m.normals ||
               e.vertex_lights!=m.vertex_lights ||
               e.num_vertices!=m.num_vertices || e.num_faces!=m.num_faces ||
               e.num_uvs!=m.num_uvs || e.lighting_mode!=m.lighting_mode) {
                complete=false;break;
            }
            if(prepared) {
                prepared->meshes.push_back({m,&e,uintptr_t(node.mesh)});
                prepared->by_node[node.node]=uint16_t(prepared->meshes.size());
            }
            if(e.geometry->groups.empty())continue;
            key.push_back(node.node);key.push_back(e.id);
            parts.push_back({node.node,e.geometry.get()});
        }
        p.acquire_ns+=elapsed_native_ns(start);
        if(!complete) {
            ++p.cache_rejects;p.total_ns+=elapsed_native_ns(start);
            log_3do_admission(model,local_rd,1U,"articulated_geometry_not_ready");
            return {};
        }
        if(parts.size()<2U) {
            ++p.single_rejects;p.total_ns+=elapsed_native_ns(start);
            return {};
        }
        it=articulated_sources.find(key);
        if(it==articulated_sources.end()) {
            if(source_rejection_hit(rejected_articulated_sources,key)) {
                ++articulated_reject_hits;p.total_ns+=elapsed_native_ns(start);return {};
            }
            articulated_3do_limits totals{};
            if(auto const *reason=articulated_3do_preflight(parts,totals)) {
                ++articulated_preflight_rejects;++p.build_rejects;
                remember_source_rejection(rejected_articulated_sources,key);
                if(the_config->profile_renderer)
                    LOG_INFO("PERF articulated_source_rejected 3do=",active_native_debug_model_filename(),
                        " model_ptr=",model," reason=",reason,
                        " vertices_before_limit=",totals.vertices,
                        " indices_before_limit=",totals.indices,
                        " groups_before_limit=",totals.groups," planes_before_limit=",totals.planes);
                p.total_ns+=elapsed_native_ns(start);return {};
            }
            auto const build_start=std::chrono::steady_clock::now();
            articulated_profile_source entry{};
            auto geometry=std::make_shared<articulated_3do_source>();
            bool const built=build_articulated_3do_source(parts,plan.node_count,*geometry);
            p.build_ns+=elapsed_native_ns(build_start);
            if(!built) {
                ++p.build_rejects;
                remember_source_rejection(rejected_articulated_sources,key);
                if(the_config->profile_renderer)
                    LOG_INFO("PERF articulated_source_rejected 3do=",active_native_debug_model_filename(),
                        " model_ptr=",model," reason=invalid_immutable_geometry");
                p.total_ns+=elapsed_native_ns(start);return {};
            }
            geometry->id=next_gpu_id++;
            for(size_t k=4;k<key.size();k+=2)geometry->mesh_ids.push_back(key[k]);
            if(geometry->mesh_ids.size()!=geometry->native_nodes.size()) {++p.build_rejects;return {};}
            // Store original joint-local immutable snapshots once per
            // source, not once per Thing. IDs distinguish geometry revisions.
            for(size_t k=0;k<geometry->native_nodes.size();++k) {
                auto const node=geometry->native_nodes[k];
                auto const n=std::find_if(plan.nodes.begin(),plan.nodes.end(),
                    [node](direct_model_node const &v){return v.node==node;});
                if(n==plan.nodes.end()){++p.build_rejects;return {};}
                auto const mesh=reinterpret_cast<void const *>(uintptr_t(n->mesh));
                auto const found=gpu_mesh_cache.find(mesh);
                if(found==gpu_mesh_cache.end() || found->second.id!=geometry->mesh_ids[k]){
                    ++p.build_rejects;return {};
                }
                geometry->mesh_geometry.push_back(found->second.geometry);
            }
            entry.geometry=geometry;
            entry.bytes=articulated_owned_bytes(*geometry)+
                uint64_t(key.capacity())*sizeof(uint64_t);
            if(!make_articulated_source_room(entry.bytes)) {
                ++p.budget_rejects;p.total_ns+=elapsed_native_ns(start);return {};
            }
            auto inserted=articulated_sources.emplace(std::move(key),std::move(entry));
            it=inserted.first;
            articulated_source_bytes+=it->second.bytes;
            ++p.builds;
        } else ++p.hits;
        if(prepared) {
            // The full validation is authoritative. Audit a retained memo
            // against the validated source before replacing its snapshots.
            if(model_memo_auditing &&
               (audit_source_id!=it->second.geometry->id ||
                audit_source_key!=it->first))
                ++p.model_memo_mismatches;
            articulated_model_source_memo memo{};
            memo.stamp={model,gpu_frame_serial,mesh_epoch,plan};
            memo.source_id=it->second.geometry->id;
            memo.source_key=it->first;
            memo.by_node=prepared->by_node;
            memo.parts=prepared->meshes;
            memo.snapshots.reserve(memo.parts.size());
            for(auto &part:memo.parts) {
                if(!part.cache)continue;
                memo.snapshots.push_back(*part.cache);
                part.cache=&memo.snapshots.back();
            }
            if(articulated_model_memos.size()<model_memo_max_entries ||
               articulated_model_memos.count(memo_id))
                articulated_model_memos[memo_id]=std::move(memo);
            else ++p.model_memo_capacity_skips;
        }
        } // Complete native mesh validation was needed for this model.
        it->second.last_used=gpu_frame_serial;
        if(prepared)prepared->source_cache=&it->second;
        auto const &source=*it->second.geometry;
        auto const pose_start=std::chrono::steady_clock::now();
        if(cached && cached->deferred) {
            auto &stats=prepared_pose_profile;
            auto const owner=active_native_shadow_owner;
            auto memo=prepared_pose_memos.find(owner);
            if(memo!=prepared_pose_memos.end() &&
               (memo->second.version!=cached->version || memo->second.source!=source.id)) {
                prepared_pose_bytes-=memo->second.bytes;
                prepared_pose_memos.erase(memo);memo=prepared_pose_memos.end();
            }
            if(memo==prepared_pose_memos.end()) {
                prepared_pose_memo fresh{};
                fresh.version=cached->version;fresh.source=source.id;
                auto local=std::make_shared<std::vector<articulated_3do_joint>>(source.native_nodes.size());
                fresh.active.resize(source.native_nodes.size(),0);
                for(size_t k=0;k<cached->nodes->size();++k) {
                    auto const node=(*cached->nodes)[k];
                    auto const slot=std::find(source.native_nodes.begin(),source.native_nodes.end(),node);
                    if(slot==source.native_nodes.end())continue;
                    size_t const index=cached->sparse?k:node;
                    if(index>=cached->local->size()){++p.pose_rejects;return {};}
                    size_t const j=size_t(slot-source.native_nodes.begin());
                    (*local)[j]=pack_articulated_3do_joint((*cached->local)[index]);
                    fresh.active[j]=1;
                }
                fresh.local=std::move(local);
                auto slots=std::make_shared<std::vector<uint16_t>>();
                if(!articulated_3do_build_active_slots(fresh.active,*slots)) {
                    ++p.pose_rejects;return {};
                }
                fresh.active_slots=std::move(slots);
                fresh.bytes=uint64_t(source.native_nodes.size())*(2U*sizeof(articulated_3do_joint)+2U);
                if(fresh.bytes>prepared_pose_budget-prepared_pose_bytes || prepared_pose_memos.size()>=8192U) {
                    ++stats.budget_rejects;return {};
                }
                prepared_pose_bytes+=fresh.bytes;
                memo=prepared_pose_memos.emplace(owner,std::move(fresh)).first;
                ++stats.local_builds;
            } else ++stats.local_hits;
            auto &entry=memo->second;
            entry.last_used=gpu_frame_serial;
            if(entry.world && entry.world->cached_placement==cached->placement)++stats.world_hits;
            else {
                auto result=std::make_shared<articulated_3do_draw_state>();
                result->source=it->second.geometry;
                result->cached_owner=owner;
                result->cached_placement=cached->placement;
                result->cached_local_joints=entry.local;
                result->cached_active_slots=entry.active_slots;
                result->pose.active=entry.active;
                result->pose.joints.resize(entry.active.size());
                for(size_t j=0;j<entry.active.size();++j) {
                    if(!entry.active[j])continue;
                    auto const world=gpu_3do_restore_world_joint(cached->placement,
                        unpack_articulated_3do_joint((*entry.local)[j]));
                    if(!gpu_3do_matrix_finite(world)){++p.pose_rejects;return {};}
                    result->pose.joints[j]=pack_articulated_3do_joint(world);
                    ++stats.world_joints;
                }
                entry.world=std::move(result);++stats.world_builds;
            }
            auto const &pose=entry.world->pose;
            ++p.ready;p.declared+=plan.node_count;p.joints+=pose.joints.size();
            uint64_t const live=std::count(pose.active.begin(),pose.active.end(),uint8_t(1));
            p.active_joints+=live;p.mesh_records+=live;p.groups+=source.groups.size();
            p.pose_bytes+=uint64_t(pose.joints.size())*sizeof(articulated_3do_joint);
            auto const ns=elapsed_native_ns(pose_start);
            stats.prepare_ns+=ns;p.pose_ns+=ns;p.total_ns+=elapsed_native_ns(start);
            return entry.world;
        }
        std::vector<uint8_t> active(plan.node_count,0);
        visit_direct_model_meshes(plan,cuts,[&](direct_model_node const &node) {
            active[node.node]=1;return true;
        });
        articulated_3do_pose pose;
        uint64_t mirrors=0,nonuniform=0;
        bool const ok=build_articulated_3do_pose(source,active,
            [&](uint32_t node,gpu_3do_matrix34 &matrix) {
                // Entire native array already validated by the direct path.
                std::memcpy(matrix.data(),reinterpret_cast<void const *>(
                    uintptr_t(matrices)+node*48U),48U);
                if(!gpu_3do_matrix_finite(matrix))return false;
                double const det=double(matrix[0])*(double(matrix[4])*matrix[8]-double(matrix[5])*matrix[7])-
                    double(matrix[3])*(double(matrix[1])*matrix[8]-double(matrix[2])*matrix[7])+
                    double(matrix[6])*(double(matrix[1])*matrix[5]-double(matrix[2])*matrix[4]);
                if(det<0.0)++mirrors;
                if(!gpu_3do_normal_basis_fast_path(matrix))++nonuniform;
                return true;
            },pose);
        p.pose_ns+=elapsed_native_ns(pose_start);
        p.total_ns+=elapsed_native_ns(start);
        if(!ok) {++p.pose_rejects;return {};}
        ++p.ready;p.declared+=plan.node_count;p.joints+=pose.joints.size();
        uint64_t const live=std::count(pose.active.begin(),pose.active.end(),uint8_t(1));
        p.active_joints+=live;p.mesh_records+=live;p.groups+=source.groups.size();
        p.mirrored+=mirrors;p.nonuniform+=nonuniform;
        p.pose_bytes+=uint64_t(pose.joints.size())*sizeof(articulated_3do_joint);
        if(!the_config->experimental_articulated_3do)return {};
        if(local_placement && the_config->experimental_articulated_3do_local_pose)
            test_articulated_local_pose(source,local_placement,pose,model,local_rd,plan);
        auto result=std::make_shared<articulated_3do_draw_state>();
        result->source=it->second.geometry;
        result->pose=std::move(pose);
        // Owner is only an identity, not permission to use a local GPU palette.
        // The latter still requires cached_local_joints and its own checks.
        result->cached_owner=active_native_shadow_owner;
        if(cached_kind && cached_placement && active_native_shadow_owner &&
           the_config->experimental_articulated_3do_persistent_palette) {
            // Read the validated anchor, not an inverse of reconstructed world matrices.
            auto const owner=active_native_shadow_owner;
            auto const idle=idle_pose_entries.find(owner);
            auto const limited=limited_pose_entries.find(owner);
            auto const frozen=key_stability_entries.find(owner);
            auto const *local=cached_kind==1U && idle!=idle_pose_entries.end()?&idle->second.draw_local:
                cached_kind==3U && limited!=limited_pose_entries.end()?&limited->second.pose.draw_local:nullptr;
            std::vector<articulated_3do_joint> joints(source.native_nodes.size());
            bool valid=true;
            for(size_t k=0;k<joints.size();++k) {
                if(!result->pose.active[k])continue;
                uint32_t const node=source.native_nodes[k];
                gpu_3do_matrix34 const *matrix=nullptr;
                if(local && node<local->size())matrix=&(*local)[node];
                else if(cached_kind==2U && frozen!=key_stability_entries.end()) {
                    auto const &entry=frozen->second;
                    auto const at=std::find(entry.nodes.begin(),entry.nodes.end(),node);
                    if(at!=entry.nodes.end() && size_t(at-entry.nodes.begin())<entry.local.size())
                        matrix=&entry.local[size_t(at-entry.nodes.begin())];
                }
                if(!matrix || !gpu_3do_matrix_finite(*matrix)){valid=false;break;}
                joints[k]=pack_articulated_3do_joint(*matrix);
            }
            if(valid) {
                std::memcpy(result->cached_placement.data(),cached_placement,48U);
                if(gpu_3do_matrix_finite(result->cached_placement)) {
                    result->cached_owner=owner;
                    result->cached_local_joints=std::make_shared<std::vector<articulated_3do_joint> const>(std::move(joints));
                }
            }
        }
        return result;
    }
    // Same culling, residency and instance assembly as queue_gpu_3do_mesh,
    // but source identity and revision checks were completed once by
    // profile_articulated_source. No second native header read/cache lookup.
    // A rejection rolls back the model through the normal direct path.
    bool queue_prepared_articulated_mesh(articulated_prepared_mesh const &part,
                                        void const *mesh,void const *matrix) {
        using namespace jkgm;
        auto const &m=part.header;
        bool const profiling=the_config->profile_renderer;
        if(pending_gpu_expanded_count()>=16384U)return false;
        if(m.num_vertices<=0 || m.num_faces<=0) {
            if(profiling)++gpu_native_stats.empty_mesh_native;
            return true;
        }
        if(profiling)++gpu_native_stats.attempted;
        auto const camera=native_draw_read(active_model_mesh_state,
            &native_model_mesh_state::camera,[] {
                if(the_config->profile_renderer)++native_totals.mesh_camera_reads;
                return read_active_render_camera();
            });
        if(!camera.valid)return false;
        bool const shadow_enabled=the_config->enable_sun_shadows ||
            (the_config->enable_spotlights && the_config->enable_spotlight_shadows);
        bool const near_shadow=shadow_enabled &&
            native_mesh_overlaps_shadow_light(m,matrix);
        if(gpu_mesh_outside_native_frustum(m,matrix,camera) && !near_shadow) {
            if(profiling)++gpu_native_stats.culled;
            return true;
        }
        auto *entry=part.cache;
        if(!entry || !entry->geometry || !entry->id ||
           entry->source_checked_generation!=mesh_revision::source_current(uintptr_t(m.faces)) ||
           entry->material_checked_generation!=mesh_revision::material_current(uintptr_t(m.faces)))return false;
        entry->last_used_frame=gpu_frame_serial;
        if(profiling)++gpu_native_stats.cache_hits;
        if(entry->geometry->groups.empty())return true;
        auto const upload=native_mat_upload_generation.load(std::memory_order_relaxed);
        if(gpu_mat_mesh_needs_recheck(entry->ready_checked_frame,
            entry->ready_checked_generation,gpu_frame_serial,upload)) {
            auto const begin=direct_pose_clock(profiling);
            if(profiling) {
                ++gpu_native_stats.ready_checks;
                gpu_native_stats.ready_material_refs+=entry->geometry->material_refs.size();
            }
            entry->ready_for_frame=gpu_mesh_materials_ready(*entry->geometry);
            entry->ready_checked_frame=gpu_frame_serial;
            entry->ready_checked_generation=upload;
            if(profiling)gpu_native_stats.ready_ns+=elapsed_native_ns(begin);
        }
        if(!entry->ready_for_frame) {
            if(profiling)++gpu_native_stats.material_native;
            return false;
        }
        return submit_gpu_3do_instance(mesh,m,matrix,4,false,
            thing_casts_sun_shadows(active_native_model_thing_flags),
            entry->id,entry->source_signature,entry->geometry);
    }
    // Native submission now admits a model as ONE packet. No ordinary
    // mesh queue or per-joint instance construction on a successful admission.
    // The original draw collector still needs joint-local compatibility
    // views; those are materialized at the frame boundary below.
    bool queue_articulated_model(
        std::shared_ptr<jkgm::articulated_3do_draw_state const> const &state,
        articulated_prepared_queue const &prepared,
        jkgm::direct_model_plan const &plan,uint32_t model,uint32_t rd,
        void const *placement,bool verified_placement,unsigned cached_kind) {
        using namespace jkgm;
        uint32_t const geoset=plan.geoset;
        auto &p=articulated_profile;
        auto const started=direct_pose_clock(the_config->profile_renderer);
        // Preserve the aggregate and record the first failed predicate.
        auto reject=[&](uint64_t &reason) {
            ++p.whole_other_rejects;++reason;return false;
        };
        if(!state || !state->source || !prepared.source_cache ||
           !active_model_mesh_state)return reject(p.whole_context_rejects);
        if(!active_native_shadow_owner)return reject(p.whole_owner_key_rejects);
        if(!active_native_fast_3do_owner)return reject(p.whole_owner_eligibility_rejects);
        auto const &source=*state->source;
        auto const &pose=state->pose;
        // A COG mutation between preparation and queueing must never reuse
        // detached mesh headers, even when the immutable source is shared.
        if(prepared.memo_meshes &&
           prepared.memo_mutation_epoch!=mesh_revision::current())
            return reject(p.whole_revision_rejects);
        bool const memo_validated=bool(prepared.memo_meshes);
        if(source.native_nodes.size()!=pose.joints.size() ||
           pose.active.size()!=pose.joints.size() ||
           source.mesh_geometry.size()!=pose.joints.size() ||
           source.mesh_ids.size()!=pose.joints.size())return reject(p.whole_layout_rejects);
        // Sample this Thing's actual native light list. A nonempty list
        // no longer disqualifies a packet; masks preserve joint selection.
        auto const header=active_model_mesh_state->light_header.get(read_native_camera_light_header);
        if(!header.camera) {++p.whole_light_rejects;return false;}
        auto const camera=active_model_mesh_state->camera.get([] {
            if(the_config->profile_renderer)++native_totals.mesh_camera_reads;
            return jkgm::read_active_render_camera();
        });
        if(!camera.valid)return reject(p.whole_camera_rejects);
        auto const &frustum=active_model_mesh_state->frustum.get_ref(read_native_mesh_frustum);
        auto &cache=*prepared.source_cache;
        auto const upload=native_mat_upload_generation.load(std::memory_order_relaxed);
        if(gpu_mat_mesh_needs_recheck(cache.ready_frame,cache.ready_upload,gpu_frame_serial,upload)) {
            auto const begin=direct_pose_clock(the_config->profile_renderer);
            if(the_config->profile_renderer) {
                ++gpu_native_stats.ready_checks;
                gpu_native_stats.ready_material_refs+=source.material_refs.size();
            }
            cache.materials_ready=gpu_mesh_materials_ready(source);
            cache.ready_frame=gpu_frame_serial;cache.ready_upload=upload;
            if(the_config->profile_renderer)gpu_native_stats.ready_ns+=elapsed_native_ns(begin);
        }
        if(!cache.materials_ready)return reject(p.whole_material_rejects);
        pending_articulated_model packet{};
        packet.insertion=pending_gpu_instances.size();
        packet.common.articulated=state;
        packet.visible.reserve(pose.joints.size());
        bool const sun=the_config->enable_sun_shadows;
        bool const spots=the_config->enable_spotlights && the_config->enable_spotlight_shadows;
        uint64_t culled=0;
        auto const admit_slot=[&](size_t k) {
            if(k>=pose.joints.size() || !pose.active[k])return false;
            auto const *part=prepared.find(source.native_nodes[k]);
            if(!part || !part->cache || part->cache->id!=source.mesh_ids[k] ||
               (!memo_validated &&
                (part->cache->source_checked_generation!=mesh_revision::source_current(uintptr_t(part->header.faces)) ||
                 part->cache->material_checked_generation!=mesh_revision::material_current(uintptr_t(part->header.faces)))))
                return false;
            auto matrix=unpack_articulated_3do_joint(pose.joints[k]);
            bool const outside=!sun && gpu_mesh_outside_prepared_frustum(
                part->header.radius,matrix.data(),camera,frustum);
            if(outside && !(spots && native_mesh_overlaps_shadow_light(part->header,matrix.data()))) {
                ++culled;return true;
            }
            packet.visible.push_back(uint16_t(k));
            return true;
        };
        if(state->cached_active_slots) {
            if(the_config->profile_renderer) {
                ++p.whole_cached_slot_models;
                p.whole_skipped_inactive_slots+=
                    pose.joints.size()-state->cached_active_slots->size();
            }
            // An immutable prepared set skips the full source-slot scan.
            // Topology, source identity and cut bits were already checked
            // by the owner early-cache guard before reaching this packet.
            for(uint16_t k:*state->cached_active_slots)
                if(!admit_slot(k))return reject(p.whole_revision_rejects);
        } else {
            for(size_t k=0;k<pose.joints.size();++k)
                if(pose.active[k] && !admit_slot(k))
                    return reject(p.whole_revision_rejects);
        }
        if(packet.visible.size()>16384U-std::min<size_t>(16384U,pending_gpu_expanded_count()))
            return reject(p.whole_capacity_rejects);
        if(!packet.visible.empty()) {
            auto const slot=packet.visible.front();
            auto const *part=prepared.find(source.native_nodes[slot]);
            auto matrix=unpack_articulated_3do_joint(pose.joints[slot]);
            if(!assemble_gpu_3do_instance(packet.common,part->header,matrix.data(),4,false,
                thing_casts_sun_shadows(active_native_model_thing_flags),true))return reject(p.whole_assembly_rejects);
            if(packet.common.num_lights) {
                packet.light_masks.resize(pose.joints.size(),0);
                for(auto k:packet.visible) {
                    auto const *joint=prepared.find(source.native_nodes[k]);
                    auto const joint_matrix=unpack_articulated_3do_joint(pose.joints[k]);
                    packet.light_masks[k]=articulated_world_light_mask(
                        packet.common.lights,joint_matrix,joint->header.radius);
                }
                compact_articulated_world_lights(packet);
                if(packet.common.num_lights) {
                    ++p.whole_lit_models;
                    p.whole_light_records+=packet.common.num_lights;
                    for(auto k:packet.visible) {
                        uint64_t mask=packet.light_masks[k];
                        if(!mask)continue;
                        ++p.whole_lit_joints;
                        if(the_config->profile_renderer) {
                            ++gpu_native_stats.lit_instances;
                            // Logical joint-light references; the packet
                            // keeps only the shared physical records above.
                            while(mask) {
                                ++gpu_native_stats.selected_light_records;
                                mask&=mask-1;
                            }
                        }
                    }
                }
            }
            // Preserve the same occurrence numbering as the ordinary mesh
            // path, including repeated native mesh identities in a hierarchy.
            if(active_native_decal_receiver && active_native_decal_model) {
                packet.decal_model=active_native_decal_model;
                packet.geoset=geoset;
                packet.occurrences.reserve(packet.visible.size());
                packet.decal_mesh_addresses.reserve(packet.visible.size());
                packet.decal_mesh_revisions.reserve(packet.visible.size());
                for(auto k:packet.visible) {
                    auto const *part=prepared.find(source.native_nodes[k]);
                    packet.decal_mesh_addresses.push_back(part->native_address);
                    packet.decal_mesh_revisions.push_back(part->cache->source_signature);
                    packet.occurrences.push_back(++moving_mesh_occurrences[
                        {active_native_shadow_owner,part->native_address}]);
                }
            }
            for(auto k:packet.visible)
                prepared.find(source.native_nodes[k])->cache->last_used_frame=gpu_frame_serial;
            auto const count=packet.visible.size();
            // Borrow the complete palette, not packet.visible, in realtime
            // captures. Native-current arrays from an unrelated caller may
            // have been evaluated with a different root; don't stamp those.
            if(verified_placement && the_config->experimental_articulated_3do_direct &&
               the_config->enable_reflections && the_config->enable_reflection_capture &&
               !the_config->experimental_impostors && !the_config->experimental_auto_3do_lod &&
               mesh_revision::active() && mesh_revision::pose_tracking_ready() &&
               !active_native_model_ghost && !active_native_model_camera_hud) {
                articulated_capture_pose_stamp stamp{};
                auto const owner=uintptr_t(active_native_shadow_owner>>32U);
                if(direct_model_read_value(owner+4U,stamp.thing_index) &&
                   stamp.thing_index<65536U &&
                   direct_model_read_value(owner+0x12cU,stamp.owner_puppet) &&
                   direct_model_read_value(uintptr_t(model)+0x58U,stamp.hierarchy) &&
                   direct_model_read(uintptr_t(rd)+0x14U,stamp.rd_identity.data(),
                                     sizeof(stamp.rd_identity))) {
                    stamp.rd_identity[2]=0U;
                    std::memcpy(stamp.root.data(),placement,sizeof(stamp.root));
                    if(gpu_3do_matrix_finite(stamp.root)) {
                        stamp.frame=gpu_frame_serial;stamp.owner=active_native_shadow_owner;
                        stamp.model=model;stamp.geoset=geoset;stamp.node_count=plan.node_count;
                        stamp.pose_events=mesh_revision::pose_events();
                        stamp.uncertainty=mesh_revision::pose_uncertainty_epoch();
                        stamp.topology=mesh_revision::topology_target(model,stamp.hierarchy);
                        stamp.cached_kind=cached_kind;
                        packet.capture_pose=stamp;
                    }
                }
            }
            pending_articulated_models.emplace_back(std::move(packet));
            pending_articulated_joint_count+=count;
            p.whole_joints+=count;
            if(the_config->profile_renderer) {
                gpu_native_stats.queued+=count;
                gpu_native_stats.cache_hits+=count;
                gpu_native_stats.attempted+=count+culled;
                gpu_native_stats.culled+=culled;
            }
        }
        ++p.whole_models;
        if(the_config->profile_renderer)p.whole_queue_ns+=elapsed_native_ns(started);
        return true;
    }
    void expand_articulated_models() {
        using namespace jkgm;
        if(pending_articulated_models.empty())return;
        auto const started=direct_pose_clock(the_config->profile_renderer);
        std::vector<gpu_3do_instance> expanded;
        expanded.reserve(pending_gpu_expanded_count());
        size_t cursor=0;
        for(auto const &packet:pending_articulated_models) {
            // Retain original submission order for alpha ties and receivers.
            while(cursor<packet.insertion && cursor<pending_gpu_instances.size())
                expanded.emplace_back(std::move(pending_gpu_instances[cursor++]));
            auto const &state=*packet.common.articulated;
            auto const &src=*state.source;
            for(size_t i=0;i<packet.visible.size();++i) {
                auto const k=packet.visible[i];
                auto inst=packet.common;
                // The main renderer received expanded per-mesh records, not
                // compact articulated references. Preserve pose reuse status.
                using route=gpu_3do_preparation_route;
                if(inst.preparation_debug_route==route::live_articulated)
                    inst.preparation_debug_route=route::live_per_mesh;
                else if(inst.preparation_debug_route==route::cached_articulated)
                    inst.preparation_debug_route=route::cached_per_mesh;
                inst.id=src.mesh_ids[k];
                inst.geometry=src.mesh_geometry[k];
                inst.transform=unpack_articulated_3do_joint(state.pose.joints[k]);
                inst.articulated_joint=k;
                if(!packet.light_masks.empty())
                    localize_articulated_world_lights(inst,packet.light_masks[k]);
                if(packet.decal_model) {
                    gpu_3do_decal_receiver_state receiver{};
                    receiver.decal_receiver_thing=inst.shadow_owner;
                    receiver.decal_receiver_model=packet.decal_model;
                    receiver.decal_receiver_mesh=packet.decal_mesh_addresses[i];
                    receiver.decal_receiver_revision=packet.decal_mesh_revisions[i];
                    receiver.decal_receiver_geoset=packet.geoset;
                    receiver.decal_receiver_occurrence=packet.occurrences[i];
                    inst.decal_receiver=std::make_shared<gpu_3do_decal_receiver_state const>(receiver);
                }
                expanded.emplace_back(std::move(inst));
            }
        }
        while(cursor<pending_gpu_instances.size())
            expanded.emplace_back(std::move(pending_gpu_instances[cursor++]));
        articulated_profile.expanded_joints+=pending_articulated_joint_count;
        pending_gpu_instances.swap(expanded);
        pending_articulated_models.clear();
        pending_articulated_joint_count=0;
        if(the_config->profile_renderer)articulated_profile.expand_ns+=elapsed_native_ns(started);
    }
    void capture_static_sprite_decal_mesh(void *mesh,void *placement);
    // RealNativeModel initializes these globals before the pose builder and
    // callbacks. GPU queueing still consumes some of them (e.g. static
    // decal receiver ownership). Only the native per-model light list is
    // omitted: our GPU lighting reads the camera directly.
    native_static_receiver_state read_native_static_receiver();
    void set_direct_model_global(uintptr_t at,uint32_t value) {
        std::memcpy(reinterpret_cast<void *>(at),&value,4);
    }
    // This opt-in first stage avoids pose refresh and mesh submission.
    // Early replacements use optional impostor sun casters instead of mesh
    // casters, omit reflection captures and projected decal receivers, and
    // still require original nodes for CameraToMat.
    // Reuse the same source key as the late whole-model collector.
    // Shared by the primary baked path and independent sun acquisition.
    // Validate current mesh headers/revisions and live hierarchy cuts before
    // looking up the immutable combined source. Never sample a native pose here.
    bool verified_whole_shadow_source_key(jkgm::direct_model_plan const &plan,
        uint32_t const *cuts,uint32_t model,
        jkgm::baked_model_pose_identity const *baked_pose,
        std::vector<uint64_t> &key,uint32_t &final_mesh,uint64_t &nodes) {
        using namespace jkgm;
        key=whole_model_source_key(model,plan.geoset,baked_pose);
        key.reserve(key.size()+size_t(plan.node_count)*2U);
        final_mesh=0;nodes=0;
        bool const complete=visit_direct_model_meshes(plan,cuts,
            [&](direct_model_node const &node) {
                final_mesh=node.mesh;
                ++nodes;
                auto const *mesh=reinterpret_cast<void const *>(uintptr_t(node.mesh));
                native_mesh m{};
                if(!direct_model_read(node.mesh,&m,sizeof(m)))return false;
                if(m.num_vertices<=0 || m.num_faces<=0)return true;
                if(m.geometry_mode!=4)return false;
                auto const cached=gpu_mesh_cache.find(mesh);
                if(cached==gpu_mesh_cache.end())return false;
                auto &entry=cached->second;
                if(!entry.geometry || !entry.id ||
                   entry.source_checked_generation!=mesh_revision::source_current(uintptr_t(m.faces)) ||
                   entry.material_checked_generation!=mesh_revision::material_current(uintptr_t(m.faces)) ||
                   entry.vertices!=m.vertices || entry.faces!=m.faces ||
                   entry.uvs!=m.uvs || entry.normals!=m.normals ||
                   entry.vertex_lights!=m.vertex_lights ||
                   entry.num_vertices!=m.num_vertices || entry.num_faces!=m.num_faces ||
                   entry.num_uvs!=m.num_uvs || entry.lighting_mode!=m.lighting_mode)
                    return false;
                if(entry.rgb) {
                    float const *rgb=nullptr;
                    if(!direct_model_read_value(node.mesh+0x6cU,rgb) ||
                       rgb!=entry.rgb)return false;
                }
                if(entry.geometry->groups.empty())return true;
                entry.last_used_frame=gpu_frame_serial;
                key.push_back(node.node);key.push_back(entry.id);
                return true;
            });
        if(!complete || !whole_model_source_mesh_count(key))return false;
        return true;
    }
    template<class PrepareAux>
    bool try_early_whole_impostor(jkgm::direct_model_plan const &plan,
                                  uint32_t const *cuts,uint32_t model,
                                  void const *placement,uint32_t &last_mesh,
                                  uint64_t &mesh_count,float ambient,int light_mode,
                                  bool &source_rejected,
                                  PrepareAux const &prepare_aux,
                                  bool geometry_only=false,
                                  jkgm::baked_model_pose_identity const *baked_pose=nullptr,
                                  bool *source_found=nullptr) {
        using namespace jkgm;
        if(source_found)*source_found=false;
        if(!geometry_only && !the_config->impostor_early_model)return false;
        if(geometry_only && the_config->profile_renderer)++baked_geometry_attempts;
        // Receiver snapshots depend on original mesh identity. Keep the
        // normal acquisition path when a projected decal needs that data.
        if(geometry_only && the_config->enable_decals &&
           (gpu_frame_serial<=native_decal_capture_until ||
            native_decal_active_things.count(active_native_shadow_owner))) {
            if(the_config->profile_renderer)++baked_geometry_decal_rejects;
            return false;
        }
        auto blocked=[](early_impostor_block reason) {
            if(the_config->profile_renderer)++early_impostor_blocked[size_t(reason)];
            return false;
        };
        using block=early_impostor_block;
        if(!the_renderer)return blocked(block::renderer);
        if(!mesh_revision::active())return blocked(block::revision);
        if(whole_impostor_sources.empty() && rejected_whole_sources.empty())return blocked(block::source);
        // The native occlusion lookup already ran before this hook's
        // direct model path. Visible early proxies retain the Thing identity
        // and authored bound inputs for asynchronous query collection.
        // Keep the ordinary main-view range policy, including native Thing
        // exemptions. Out-of-range models may still be needed by secondary
        // passes; leave their normal acquisition path intact.
        float const distance=get_render_distance();
        if(render_distance_for_thing(distance,true,active_native_model_thing_flags)>0.0f &&
           active_native_model_world_position_valid && active_native_model_lod_radius_valid) {
            auto const camera=read_active_render_camera();
            if(camera.valid && reflection_probe_sphere_outside_range(
                   active_native_model_world_position,active_native_model_lod_radius,
                   camera.position,distance))return blocked(block::distance);
        }
        if(get_camera_to_mat_controls().has_requests())return blocked(block::camera_mat);
        bool const skybox=geometry_only && thing_uses_skybox_vertex_lights(active_native_model_thing_flags,false);
        if(!thing_casts_sun_shadows(active_native_model_thing_flags) && !skybox)return blocked(block::owner);
        if(pending_gpu_expanded_count()>=16384U || pending_impostor_models.size()>=16384U)
            return blocked(block::capacity);
        if(!geometry_only && the_config->profile_renderer)++early_impostor_attempts;
        std::vector<uint64_t> key;
        uint32_t final_mesh=0;
        uint64_t nodes=0;
        if(!verified_whole_shadow_source_key(plan,cuts,model,baked_pose,
                                             key,final_mesh,nodes))return false;
        if(source_rejection_hit(rejected_whole_sources,key)) {
            ++whole_reject_hits;
            // For baked sources, allow the ordinary articulated/per-mesh
            // route immediately instead of forcing another merge warmup.
            if(source_found)*source_found=true;
            return false;
        }
        auto const source=whole_impostor_sources.find(key);
        if(source==whole_impostor_sources.end())return false;
        if(source_found)*source_found=true;
        gpu_3do_instance proxy{};
        proxy.id=source->second.id;
        proxy.geometry=source->second.geometry;
        std::memcpy(proxy.transform.data(),placement,sizeof(proxy.transform));
        if(source->second.single_mesh)
            proxy.transform=gpu_3do_native_modelview(proxy.transform,
                                                    source->second.single_mesh_local);
        proxy.shadow_owner=active_native_shadow_owner;
        proxy.owning_thing_lod_bias=active_native_lod_bias;
        proxy.spotlight_shadow_family=active_native_spotlight_family;
        proxy.impostor_owner_eligible=active_native_impostor_owner;
        proxy.impostor_early_proxy=!geometry_only;
        proxy.ghost_thing=active_native_model_ghost;
        proxy.skybox_vertex_lighting=skybox;
        proxy.world_lighting_exempt=skybox;
        proxy.casts_sun_shadows=geometry_only && !proxy.ghost_thing && !skybox; // real geometry uses normal depth passes
        if(!geometry_only && the_config->impostor_shading) {
            proxy.ambient=ambient;
            proxy.effective_light_mode=float((std::max)(0,(std::min)(light_mode,3)));
            proxy.colormap_tint=read_gpu_3do_colormap_tint();
        }
        proxy.owning_thing_world_position=active_native_model_world_position;
        proxy.owning_thing_world_position_valid=active_native_model_world_position_valid;
        proxy.owning_thing_lod_radius=active_native_model_lod_radius;
        proxy.owning_thing_lod_radius_valid=active_native_model_lod_radius_valid;
        if(!skybox) {
            proxy.owning_sector_id=active_native_model_sector_id;
            proxy.owning_sector_valid=active_native_model_sector_id_valid;
            proxy.sector_tint=active_native_model_sector_tint;
            proxy.sector_tint_valid=active_native_model_sector_tint_valid;
        }
        if(geometry_only) {
            if(!the_renderer->can_use_baked_geometry(proxy))return false;
            // Same MAT residency checks as ordinary cached geometry.
            if(!gpu_3do_matrix_finite(proxy.transform))return false;
            auto &cached_source=source->second;
            auto const upload=native_mat_upload_generation.load(std::memory_order_relaxed);
            if(gpu_mat_mesh_needs_recheck(cached_source.ready_frame,cached_source.ready_upload,gpu_frame_serial,upload)) {
                cached_source.materials_ready=gpu_mesh_materials_ready(*proxy.geometry);
                cached_source.ready_frame=gpu_frame_serial;cached_source.ready_upload=upload;
            }
            if(!cached_source.materials_ready)return false;
            proxy.thing_opacity=active_native_thing_opacity.opacity;
            proxy.thing_dither=active_native_thing_opacity.dither;
            std::array<float,3> lo{},hi{};
            if(!proxy.geometry->cached_group_bounds(lo,hi))return false;
            native_mesh aggregate{};
            for(unsigned k=0;k<3;++k) {
                float const extent=(std::max)(std::fabs(lo[k]),std::fabs(hi[k]));
                aggregate.radius+=extent*extent;
            }
            aggregate.radius=std::sqrt(aggregate.radius);
            if(!std::isfinite(aggregate.radius))return false;
            // Sample live Thing lighting, in the combined model's local
            // space, retaining the full native light capacity.
            if(light_mode<0)return false;
            proxy.effective_light_mode=float((std::min)(light_mode,3));
            if(!skybox)proxy.colormap_tint=read_gpu_3do_colormap_tint();
            proxy.ambient=ambient;
            if(!snapshot_gpu_3do_lighting(aggregate,proxy.transform.data(),proxy))return false;
            prepare_aux();
            proxy.dynamic_sun_caster=active_native_shadow_dynamic;
            source->second.last_used=gpu_frame_serial;
            // Share complete uncut baked Things, not camera-specific draws.
            if(the_config->experimental_reflection_baked_3do &&
               the_config->enable_reflections && the_config->enable_reflection_capture &&
               !the_config->experimental_impostors && !skybox && !proxy.ghost_thing &&
               baked_pose && active_native_shadow_owner &&
               std::none_of(cuts,cuts+plan.node_count,[](uint32_t cut){return cut!=0U;})) {
                uint32_t index=0;
                auto const owner=uintptr_t(active_native_shadow_owner>>32U);
                if(direct_model_read_value(owner+4U,index) && index<65536U) {
                    if(index>=main_baked_things.size())main_baked_things.resize(size_t(index)+1U);
                    auto &entry=main_baked_things[index];
                    entry.stamp={gpu_frame_serial,active_native_shadow_owner,model,
                                 plan.geoset,plan.node_count,baked_frame_revisions()};
                    entry.source=&source->second;
                    std::memcpy(entry.root.data(),placement,sizeof(entry.root));
                    entry.transform=proxy.transform;
                }
            }
            // Publish the SAME model-space source for atlas discovery and
            // main-view replacement. Keep real geometry available to other
            // passes and while the atlas is still incomplete or rejected.
            if(proxy.impostor_owner_eligible && the_config->experimental_impostors && the_config->impostor_whole_model &&
               pending_impostor_models.size()<16384U) {
                pending_impostor_models.push_back(proxy);
                proxy.impostor_model_slot=uint32_t(pending_impostor_models.size());
            }
            pending_gpu_instances.push_back(std::move(proxy));
            last_mesh=final_mesh;mesh_count=nodes;
            if(the_config->profile_renderer) {
                ++baked_geometry_hits;baked_geometry_nodes+=nodes;
                ++gpu_native_stats.queued;
            }
            return true;
        }
        if(the_renderer->impostor_source_rejected(proxy)) {
            source_rejected=true;
            return false;
        }
        if(!the_renderer->can_use_early_impostor(proxy))return false;
        // Reuse the source Thing's normal motion/animation classification
        // without refreshing hierarchy poses or submitting native meshes.
        if(the_config->enable_sun_shadows && the_config->impostor_sun_shadows)
            prepare_aux();
        proxy.dynamic_sun_caster=active_native_shadow_dynamic;
        // Keep a merged representative-geometry instance as a fail-open
        // draw if presentation-time validation fails after native traversal.
        // One slot retains the normal whole-model decision and statistics.
        source->second.last_used=gpu_frame_serial;
        pending_impostor_models.push_back(proxy);
        if(the_config->enable_decals)
            pending_early_impostor_owners.insert(proxy.shadow_owner);
        proxy.impostor_model_slot=uint32_t(pending_impostor_models.size());
        pending_gpu_instances.push_back(std::move(proxy));
        last_mesh=final_mesh;mesh_count=nodes;
        if(the_config->profile_renderer) {
            ++early_impostor_hits;early_impostor_nodes+=nodes;
            if(source->second.single_mesh)++early_impostor_single_hits;
        }
        return true;
    }
    template<class PrepareAux>
    bool try_direct_model_draw(void *thing,void *placement,int &result,
                               bool allow_whole,bool &retry_authored,
                               jkgm::gpu_3do_preparation_route &debug_route,
                               PrepareAux const &prepare_aux) {
        retry_authored=false;
        bool const profiling=the_config->profile_renderer;
        if(profiling)++native_totals.direct_attempts;
        jkgm::native_draw_scope<native_model_mesh_state> direct_scope(
            active_model_mesh_state,true);
        direct_model_draw_state state{};
        auto const prep_start=profiling?std::chrono::steady_clock::now():
                                       std::chrono::steady_clock::time_point{};
        bool const prepared=prepare_direct_model(state,thing,placement);
        if(profiling)native_totals.direct_prepare_ns+=elapsed_native_ns(prep_start);
        if(!prepared)return false;
        uint32_t const model=state.model;
        if(state.rejected) {
            set_direct_model_global(0x73c320U,state.rd);
            set_direct_model_global(0x73c210U,model);
            set_direct_model_global(0x73c1ecU,2U);
            result=0;
            if(profiling)++native_totals.direct_rejected;
            return true;
        }
        auto const topology_start=direct_pose_clock(profiling);
        direct_model_topologies.prepare(mesh_revision::topology_current(),gpu_frame_serial,
                                         mesh_revision::active(),mesh_revision::topology_target);
        bool hit=false;
        bool const auto_lod=the_config->experimental_auto_3do_lod;
        bool const whole_requested=allow_whole && the_renderer &&
            the_config->experimental_impostors &&
            the_config->impostor_whole_model && !auto_lod &&
            active_native_impostor_owner && active_native_thing_opacity.opacity>=0.999f &&
            !active_native_model_camera_hud && state.modes.geo==4;
        bool const baked_enabled=the_config->experimental_baked_3do;
        bool const baked_requested=allow_whole && the_renderer &&
            baked_enabled && !auto_lod &&
            (!the_config->experimental_impostors || the_config->impostor_whole_model) &&
            active_native_fast_3do_owner && active_native_thing_opacity.opacity>=0.999f &&
            !active_native_model_camera_hud && state.modes.geo==4;
        bool no_animation=false,eligible_idle_puppet=false;
        if(baked_requested) {
            uint32_t puppet=0,rd_puppet=0,freeze=0;
            auto const owner=uintptr_t(active_native_shadow_owner>>32U);
            if(direct_model_read_value(owner+0x12cU,puppet) &&
               direct_model_read_value(state.rd+0x14U,rd_puppet) &&
               direct_model_read_value(state.rd+0x18U,freeze) && !freeze) {
                // An animation class is not an evaluated KEY pose.
                no_animation=!puppet && !rd_puppet;
                if(rd_puppet && idle_draw_abi_matches()) {
                    bool idle_topology_hit=false;
                    auto const *idle_plan=direct_model_topologies.get(
                        direct_model_read,state.rd,idle_topology_hit,false,model);
                    jkgm::idle_draw_inputs inputs{};
                    jkgm::procedural_read_buffer rotations;
                    if(idle_plan && jkgm::read_idle_draw_inputs(direct_model_read,
                        state.rd,puppet,idle_plan->node_count,inputs,rotations)==jkgm::idle_draw_result::ok) {
                        // No track may contribute and every root-reachable
                        // procedural rotation must be zero (+/-0 accepted).
                        // Shared model transforms are handled by the model
                        // fingerprint; never bake a per-Thing pose.
                        no_animation=jkgm::idle_draw_authored_rotations(*idle_plan,rotations);
                        eligible_idle_puppet=no_animation;
                        if(!no_animation)log_3do_admission(model,state.rd,3U,"baked_procedural_rotation");
                    }
                }
            }
            if(!no_animation)log_3do_admission(model,state.rd,4U,"baked_animation_or_unverified_puppet");
        }
        // A model with no puppet may still be posed through model COG verbs.
        // Keep the authoritative fingerprint, targeted revision and settling
        // interval. Unrelated global mesh epochs do not identify baked poses.
        jkgm::baked_model_pose_identity baked_pose{};
        bool static_ready=false;
        if(baked_requested && no_animation) {
            uint32_t freeze=0;
            auto const now=articulated_audit_ms();
            auto const *obs=mesh_revision::pose_tracking_ready()?
                observe_articulated_model(model,now):nullptr;
            static_ready=direct_model_read_value(state.rd+0x18U,freeze) && !freeze &&
                obs && now>=obs->last_change_ms && now-obs->last_change_ms>=3000U &&
                !jkgm::get_camera_to_mat_controls().has_requests() &&
                !(the_config->enable_decals &&
                  (gpu_frame_serial<=native_decal_capture_until ||
                   native_decal_active_things.count(active_native_shadow_owner)));
            if(static_ready)
                baked_pose={obs->pose_revision,obs->layout_revision,obs->targeted.revision,
                            mesh_revision::pose_uncertainty_epoch()};
        }
        bool bake_whole=jkgm::baked_3do_eligible(baked_requested,no_animation,static_ready);
        // With baked optimization enabled, animated/posed models retain
        // their live articulated route, not an early representative pose.
        bool whole=whole_requested && (!baked_enabled || bake_whole);
        auto const *baked_identity=bake_whole?&baked_pose:nullptr;
        if(profiling && baked_identity)++baked_static_candidates;
        if(baked_requested && no_animation && !static_ready)
            log_3do_admission(model,state.rd,5U,"baked_model_settling_or_compatibility");
        bool const force_lod0=auto_lod || (whole && !bake_whole);
        retry_authored=whole && !bake_whole;
        auto const authored_lod0=[&] {
            jkgm::direct_model_identity identity{};
            return jkgm::read_direct_model_identity(
                direct_model_read,state.rd,identity,false,model) && identity.geo==0U;
        };
        auto const *cached=direct_model_topologies.get(
            direct_model_read,state.rd,hit,force_lod0,model);
        if(profiling) {
            direct_pose_profile.topology_ns+=elapsed_native_ns(topology_start);
            ++direct_pose_profile.topology_calls;
        }
        if(!cached)return false;
        if(profiling) {
            if(hit)++native_totals.direct_topology_hits;
            else ++native_totals.direct_topology_misses;
        }
        auto const &plan=*cached;
        uint32_t matrices=0,cuts_ptr=0;
        std::array<uint32_t,1024> cuts;
        auto const cuts_start=direct_pose_clock(profiling);
        // The root is unconditional. A single-node hierarchy never
        // consults amputation flags, so avoid the pointer read and copy.
        bool cuts_ok=true;
        if(plan.node_count==1U)cuts[0]=0U;
        else cuts_ok=direct_model_read_value(state.rd+0x28,cuts_ptr) &&
                direct_model_read(cuts_ptr,cuts.data(),size_t(plan.node_count)*4);
        if(profiling)direct_pose_profile.cuts_ns+=elapsed_native_ns(cuts_start);
        if(!cuts_ok)return false;
        if(!gpu_span_readable(placement,48))return false;
        uint32_t early_last_mesh=0;
        uint64_t early_mesh_count=0;
        bool source_rejected=false,baked_source_found=false;
        if((whole || bake_whole) && try_early_whole_impostor(plan,cuts.data(),model,placement,
                                              early_last_mesh,early_mesh_count,state.ambient,
                                              state.modes.light,source_rejected,prepare_aux,
                                              bake_whole,baked_identity,&baked_source_found)) {
            set_direct_model_global(0x73c320U,state.rd);
            set_direct_model_global(0x73c210U,model);
            set_direct_model_global(0x73c1ecU,1U);
            set_direct_model_global(0x73a420U,plan.geoset_address);
            set_direct_model_global(0x73a5d8U,uint32_t(state.modes.geo));
            set_direct_model_global(0x73c218U,uint32_t(state.modes.light));
            set_direct_model_global(0x73a9e4U,uint32_t(state.modes.tex));
            if(early_mesh_count)set_direct_model_global(0x73c1e8U,early_last_mesh);
            uint32_t drawn=0;
            if(direct_model_read_value(0x73c32cU,drawn))
                set_direct_model_global(0x73c32cU,drawn+1U);
            result=1;
            if(bake_whole && eligible_idle_puppet)
                log_3do_admission(model,state.rd,6U,"baked_idle_puppet_hit");
            log_positive_3do_admission(model,state.rd,bake_whole?1U:2U,bake_whole?"baked":"early_impostor");
            debug_route=bake_whole ? jkgm::gpu_3do_preparation_route::baked
                                  : jkgm::gpu_3do_preparation_route::none;
            if(profiling) {
                ++native_totals.direct_drawn;
                ++direct_pose_profile.early_models;
                direct_pose_profile.early_nodes+=plan.node_count;
                if(force_lod0)++native_totals.model_lod0_forced;
            }
            return true;
        }
        // A known baked source that cannot submit this frame needs no
        // repeated warmup. Let the articulated/cached-pose path try instead.
        // Missing sources still use complete ordinary mesh snapshots once
        // they are ready, so a combined packet cannot starve baked warmup.
        if(baked_enabled) {
            if(bake_whole && baked_source_found) {
                log_3do_admission(model,state.rd,7U,"baked_existing_source_unavailable");
                bake_whole=false;whole=false;baked_identity=nullptr;
                if(profiling)++baked_cached_misses;
            }
            if(profiling) {
                if(bake_whole)++baked_warm;
                else ++baked_fallback_routes;
            }
        }
        // A rejected source does not need another GeoSet 0 submission.
        if(source_rejected && !baked_enabled && !bake_whole && !authored_lod0())return false;
        // FPS-limited animation is explicitly sampled, not an ordinary
        // stable-pose cache: KEY cursor changes between sample slots are
        // expected. Reuse the native-confirmed local palette and compact
        // source before native matrix validation, KEY/procedural audits, or
        // hierarchy pose evaluation. Mutations and incompatible passes still
        // return to the original live renderer path.
        const unsigned early_limit=animation_fps_limit();
        if(early_limit && the_config->experimental_3do_animation_early_submit &&
           allow_whole && !whole && !bake_whole && !auto_lod &&
           the_config->experimental_articulated_3do &&
           the_config->experimental_articulated_3do_whole_model &&
           state.modes.geo==4 && !active_native_model_camera_hud &&
           active_native_fast_3do_owner && active_native_shadow_owner &&
           !jkgm::get_camera_to_mat_controls().has_requests() &&
           !(the_config->enable_decals &&
             (gpu_frame_serial<=native_decal_capture_until ||
              native_decal_active_things.count(active_native_shadow_owner)))) {
            using namespace jkgm;
            auto &lp=limited_pose_profile;
            ++lp.early_attempts;
            const auto early_start=direct_pose_clock(profiling);
            // This scope must outlive all pointers borrowed from model and
            // owner caches, including the compact queue's native metadata.
            const auto owner=active_native_shadow_owner;
            auto limited=limited_pose_entries.find(owner);
            bool accepted=false;
            if(limited!=limited_pose_entries.end()) {
                auto &sample=limited->second;
                auto &pose=sample.pose;
                if(limited_pose_is_due(sample,early_limit)) {
                    ++lp.early_due;
                } else {
                    std::array<uint32_t,6> identity{};
                    uint32_t puppet=0,hierarchy=0;
                    // These are structural/resource guards, not KEY cursor
                    // checks. A scheduled sample itself refreshes the pose.
                    // Targeted COG revisions make a full model fingerprint
                    // unnecessary on every intermediate rendering frame.
                    const bool stable=
                        mesh_revision::pose_tracking_ready() &&
                        sample.model_hierarchy &&
                        direct_model_read_value(uintptr_t(model)+0x58U,hierarchy) &&
                        hierarchy==sample.model_hierarchy &&
                        limited_pose_identity(state.rd,plan,identity,puppet) &&
                        identity==sample.identity &&
                        puppet==sample.owner_puppet &&
                        fps_limited_structure_epochs_match(pose.draw_stamp,
                            state.rd,model,plan.geoset,plan.node_count,
                            mesh_revision::pose_uncertainty_epoch()) &&
                        pose.draw_local.size()==plan.node_count &&
                        cached_draw_cuts_match(pose,cuts.data(),plan.node_count) &&
                        // Hierarchy/active-node membership is structural;
                        // drawable mesh assignments are never part of it.
                        cached_draw_nodes_match(pose,plan,cuts.data());
                    if(!stable) {
                        ++lp.early_guards;
                        erase_limited_pose(owner);
                    } else {
                        const uint64_t model_id=(uint64_t(model)<<32)|plan.geoset;
                        const auto model_it=articulated_model_memos.find(model_id);
                        const auto source_it=model_it==articulated_model_memos.end()
                            ?articulated_sources.end()
                            :articulated_sources.find(model_it->second.source_key);
                        if(model_it==articulated_model_memos.end() ||
                           !model_it->second.stamp.matches(
                               model,gpu_frame_serial,mesh_revision::current(),plan,64U) ||
                           source_it==articulated_sources.end() ||
                           !source_it->second.geometry ||
                           source_it->second.geometry->id!=model_it->second.source_id) {
                            ++lp.early_source_misses;
                        } else {
                            auto const &source=*source_it->second.geometry;
                            auto ready=prepared_pose_memos.find(owner);
                            if(ready!=prepared_pose_memos.end() &&
                               (ready->second.version!=pose.anchor_version ||
                                ready->second.source!=source.id)) {
                                prepared_pose_bytes-=ready->second.bytes;
                                ready=prepared_pose_memos.erase(ready);
                            }
                            if(ready==prepared_pose_memos.end()) {
                                prepared_pose_memo entry{};
                                entry.version=pose.anchor_version;
                                entry.source=source.id;
                                auto local=std::make_shared<
                                    std::vector<articulated_3do_joint>>(
                                        source.native_nodes.size());
                                entry.active.resize(source.native_nodes.size(),0);
                                bool valid=!source.native_nodes.empty();
                                for(size_t k=0;valid && k<source.native_nodes.size();++k) {
                                    const auto node=source.native_nodes[k];
                                    if(node>=pose.draw_local.size()) {valid=false;break;}
                                    // Amputated nodes are inactive even though
                                    // the immutable source retains all meshes.
                                    if(std::find(pose.draw_nodes.begin(),
                                                 pose.draw_nodes.end(),node)==
                                       pose.draw_nodes.end())continue;
                                    if(!gpu_3do_matrix_finite(pose.draw_local[node])) {
                                        valid=false;break;
                                    }
                                    (*local)[k]=pack_articulated_3do_joint(
                                        pose.draw_local[node]);
                                    entry.active[k]=1;
                                }
                                entry.local=std::move(local);
                                auto slots=std::make_shared<std::vector<uint16_t>>();
                                if(!articulated_3do_build_active_slots(entry.active,*slots))
                                    valid=false;
                                if(valid)entry.active_slots=std::move(slots);
                                entry.bytes=uint64_t(source.native_nodes.size())*
                                    (2U*sizeof(articulated_3do_joint)+2U);
                                if(valid && entry.bytes<=
                                        prepared_pose_budget-prepared_pose_bytes &&
                                   prepared_pose_memos.size()<8192U) {
                                    prepared_pose_bytes+=entry.bytes;
                                    ready=prepared_pose_memos.emplace(owner,std::move(entry)).first;
                                    ++lp.early_local_builds;
                                }
                            } else ++lp.early_local_hits;
                            if(ready!=prepared_pose_memos.end()) {
                                gpu_3do_matrix34 world_placement{};
                                std::memcpy(world_placement.data(),placement,48U);
                                if(gpu_3do_matrix_finite(world_placement)) {
                                    auto &cache=ready->second;
                                    cache.last_used=gpu_frame_serial;
                                    if(cache.world &&
                                       cache.world->cached_placement==world_placement)
                                        ++lp.early_world_hits;
                                    else {
                                        auto world=std::make_shared<
                                            articulated_3do_draw_state>();
                                        world->source=source_it->second.geometry;
                                        // Ordinary CPU world-space joints stay
                                        // present for culling, light selection,
                                        // capture parity and compatibility.
                                        // When requested, the GL path can
                                        // instead reuse an immutable local
                                        // palette with Thing placement in the
                                        // vertex shader. The GL admission
                                        // checks view-space parity and can
                                        // return to these world joints.
                                        world->cached_placement=world_placement;
                                        // Diagnostic identity remains available when
                                        // persistent GPU palettes are disabled.
                                        world->cached_owner=owner;
                                        if(the_config->experimental_articulated_3do_persistent_palette) {
                                            world->cached_local_joints=cache.local;
                                        }
                                        world->cached_active_slots=cache.active_slots;
                                        world->pose.active=cache.active;
                                        world->pose.joints.resize(cache.active.size());
                                        bool finite=true;
                                        for(size_t k=0;k<cache.active.size();++k) {
                                            if(!cache.active[k])continue;
                                            const auto joint=gpu_3do_restore_world_joint(
                                                world_placement,
                                                unpack_articulated_3do_joint(
                                                    (*cache.local)[k]));
                                            if(!gpu_3do_matrix_finite(joint)) {
                                                finite=false;break;
                                            }
                                            world->pose.joints[k]=
                                                pack_articulated_3do_joint(joint);
                                        }
                                        if(finite) {
                                            cache.world=std::move(world);
                                            ++lp.early_world_builds;
                                        }
                                    }
                                    if(cache.world &&
                                       cache.world->cached_placement==world_placement) {
                                        articulated_prepared_queue prepared_queue{};
                                        prepared_queue.by_node=model_it->second.by_node;
                                        prepared_queue.memo_meshes=&model_it->second.parts;
                                        prepared_queue.memo_mutation_epoch=mesh_revision::current();
                                        prepared_queue.source_cache=
                                            &source_it->second;
                                        prepare_aux();
                                        // Ordinary direct submission installs
                                        // these native globals before the mesh
                                        // assembler runs. The early route must
                                        // do the same, not after its packet is
                                        // already queued.
                                        set_direct_model_global(0x73c320U,state.rd);
                                        set_direct_model_global(0x73c210U,model);
                                        set_direct_model_global(0x73c1ecU,1U);
                                        set_direct_model_global(0x73a420U,plan.geoset_address);
                                        set_direct_model_global(0x73a5d8U,uint32_t(state.modes.geo));
                                        set_direct_model_global(0x73c218U,uint32_t(state.modes.light));
                                        set_direct_model_global(0x73a9e4U,uint32_t(state.modes.tex));
                                        direct_scope.state.geo_mode={
                                            true,std::optional<int32_t>(state.modes.geo)};
                                        direct_scope.state.light_mode={
                                            true,std::optional<int32_t>(state.modes.light)};
                                        direct_scope.state.decal_geoset={true,plan.geoset};
                                        direct_scope.state.share_direct_lighting=
                                            plan.nodes.size()>1U;
                                        accepted=queue_articulated_model(
                                            cache.world,prepared_queue,plan,model,state.rd,
                                            placement,true,3U);
                                        if(!accepted)++lp.early_queue_rejects;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if(profiling)lp.early_ns+=elapsed_native_ns(early_start);
            if(accepted) {
                auto &pose=limited_pose_entries.find(owner)->second.pose;
                pose.last_used=gpu_frame_serial;
                ++lp.early_hits;++lp.bypasses;
                if(profiling) {
                    ++native_totals.direct_drawn;
                    ++direct_pose_profile.early_models;
                    direct_pose_profile.early_nodes+=plan.node_count;
                }
                // Native last-mesh state is geometric, not the last pose node.
                uint32_t last_mesh=0;
                visit_direct_model_meshes(plan,cuts.data(),
                    [&](direct_model_node const &n) {
                        last_mesh=n.mesh;return true;
                    });
                if(last_mesh)set_direct_model_global(0x73c1e8U,last_mesh);
                set_direct_model_global(0x73c320U,state.rd);
                set_direct_model_global(0x73c210U,model);
                set_direct_model_global(0x73c1ecU,1U);
                set_direct_model_global(0x73a420U,plan.geoset_address);
                set_direct_model_global(0x73a5d8U,uint32_t(state.modes.geo));
                set_direct_model_global(0x73c218U,uint32_t(state.modes.light));
                set_direct_model_global(0x73a9e4U,uint32_t(state.modes.tex));
                uint32_t drawn=0;
                if(direct_model_read_value(0x73c32cU,drawn))
                    set_direct_model_global(0x73c32cU,drawn+1U);
                log_positive_3do_admission(
                    model,state.rd,3U,"early_limited_articulated");
                debug_route=gpu_3do_preparation_route::cached_articulated;
                result=1;
                return true;
            }
        }
        auto validate_matrices=[&] {
            auto const begin=direct_pose_clock(profiling);
            bool const valid=direct_model_read_value(state.rd+0x20,matrices) &&
                jkgm::direct_model_span(matrices,uint64_t(plan.node_count)*48) &&
                gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(matrices)),
                                  size_t(plan.node_count)*48);
            if(profiling)direct_pose_profile.matrix_validation_ns+=elapsed_native_ns(begin);
            return valid;
        };
        if(!validate_matrices())return false;
        audit_procedural_events(state.rd,model,plan);
        audit_key_events(state.rd,model);
        // Native accessor refreshes the full joint array on a stale frame.
        // Its entry is already used by the independent capture and collision
        // paths; validate the same executable signature before invoking it.
        static bool const accessor_verified=[] {
            auto const *p=reinterpret_cast<void const *>(jkgm::jkgm_node_matrix_address);
            auto const &sig=jkgm::jkgm_node_matrix_prologue;
            return gpu_span_readable(p,sig.size()) &&
                   std::memcmp(p,sig.data(),sig.size())==0;
        }();
        if(!accessor_verified)return false;
        set_direct_model_global(0x73c320U,state.rd);
        set_direct_model_global(0x73c210U,model);
        set_direct_model_global(0x73c1ecU,1U);
        set_direct_model_global(0x73a420U,plan.geoset_address);
        uint32_t pose_frame=0,frame=0;
        auto const stamp_start=direct_pose_clock(profiling);
        bool const stamp_ok=direct_model_read_value(state.rd+0x1c,pose_frame) &&
                            direct_model_read_value(0x5703d8U,frame);
        if(profiling)direct_pose_profile.stamp_ns+=elapsed_native_ns(stamp_start);
        if(!stamp_ok)return false;
        bool const refreshed_pose=pose_frame!=frame;
        // Cache is deliberately independent of whole-packet light
        // eligibility. Both whole and ordinary mesh queue consume the
        // same renderer-owned world transforms.
        bool const reuse_allowed=cached_draw_pose_enabled() && !whole && !bake_whole &&
            !auto_lod && state.modes.geo==4 && !active_native_model_camera_hud &&
            active_native_fast_3do_owner && plan.node_count>1U &&
            std::count_if(plan.nodes.begin(),plan.nodes.end(),
                [](jkgm::direct_model_node const &node){return node.mesh!=0U;})>1;
        cached_draw_scratch cached_scratch;
        bool const verify=reuse_allowed && the_config->experimental_articulated_3do_cached_pose_verify;
        // A current native frame stamp means some other engine consumer
        // has already evaluated the pose. Prefer those genuine matrices.
        bool const candidate=reuse_allowed && (refreshed_pose || verify) &&
            prepare_cached_draw(state.rd,model,plan,cuts.data(),placement,cached_scratch);
        if(reuse_allowed && !refreshed_pose && !verify)++cached_draw_pose_profile.already_native;
        bool const idle_bypass=candidate && refreshed_pose && !verify;
        // Frozen candidates share the renderer-owned matrix path, but keep
        // independent counters and anchor retention. Native-current wins.
        bool const frozen_candidate=reuse_allowed && refreshed_pose &&
            !candidate && prepare_frozen_cached_draw(state.rd,model,plan,
                cuts.data(),placement,cached_scratch);
        bool const frozen_bypass=frozen_candidate && !verify;
        unsigned const limit=animation_fps_limit();
        bool const limit_allowed=limit && !whole && !bake_whole && !auto_lod &&
            state.modes.geo==4 && !active_native_model_camera_hud &&
            active_native_fast_3do_owner && active_native_shadow_owner;
        // The limiter controls the *rendered* pose even when another native
        // system has already computed current-frame joint matrices. Use the
        // saved renderer-owned pose wherever structurally valid instead of
        // showing live animation just because the native stamp is current.
        bool const limited_bypass=limit_allowed && !idle_bypass &&
            !frozen_bypass && prepare_limited_pose(state.rd,model,plan,cuts.data(),placement,cached_scratch,limit);
        if(limit_allowed && !refreshed_pose && !limited_bypass)
            ++limited_pose_profile.native_current;
        bool const bypass=idle_bypass || frozen_bypass || limited_bypass;
        auto const frozen_owner=active_native_shadow_owner;
        if(refreshed_pose && !bypass) {
            using accessor_fn=int(__cdecl *)(void *,float const *,unsigned,float *);
            float root[12]{};
            direct_native_pose_timing timing{};
            auto *const previous_scope=direct_native_pose_scope;
            if(profiling && direct_pose_builder_call.active && direct_pose_hierarchy_call.active)
                direct_native_pose_scope=&timing;
            auto const pose_start=direct_pose_clock(profiling);
            bool const pose_ok=reinterpret_cast<accessor_fn>(jkgm::jkgm_node_matrix_address)(
                thing,static_cast<float const *>(placement),0U,root)!=0;
            if(profiling) {
                uint64_t const ns=elapsed_native_ns(pose_start);
                direct_native_pose_scope=previous_scope;
                record_direct_pose(state.rd,plan.node_count,true,pose_ok,ns);
                if(pose_ok) {
                    ++native_totals.direct_pose_refreshes;
                    record_direct_pose_work(state.rd,plan,ns,timing);
                }
            }
            if(!pose_ok || !validate_matrices())return false;
        } else if(profiling && !bypass)record_direct_pose(state.rd,plan.node_count,false,true,0);
        if(frozen_candidate && verify)
            compare_frozen_cached_verification(state.rd,model,plan,cuts.data(),matrices);
        audit_key_stability(state.rd,model,plan,placement,matrices,refreshed_pose && !bypass);
        if(candidate && verify) {
            auto &p=cached_draw_pose_profile;
            double error=0;
            int failed_node=-1;
            bool const ok=jkgm::visit_direct_model_meshes(plan,cuts.data(),
                [&](jkgm::direct_model_node const &node) {
                    jkgm::gpu_3do_matrix34 native{};
                    std::memcpy(native.data(),reinterpret_cast<void const *>(
                        uintptr_t(matrices)+node.node*48U),48U);
                    bool const match=jkgm::cached_pose_world_matches(cached_draw_world[node.node],native,error);
                    if(!match)failed_node=int(node.node);
                    return match;
                });
            p.max_verify_error=std::max(p.max_verify_error,error);
            auto const idle_it=idle_pose_entries.find(active_native_shadow_owner);
            bool const idle=idle_it!=idle_pose_entries.end() && idle_it->second.idle_inputs.puppet;
            if(ok){++p.verified;if(idle)++p.idle_verified;}
            else {
                ++p.verify_mismatches;if(idle)++p.idle_verify_mismatches;
                log_articulated_pose_event("verify_mismatch",model,state.rd,failed_node,error,true);
                auto it=idle_pose_entries.find(active_native_shadow_owner);
                if(it!=idle_pose_entries.end())invalidate_cached_draw(it->second);
            }
        }
        if(bypass) {
            // Never publish to the native joint array or stamp. Gameplay
            // queries and native fallback remain able to request a fresh
            // evaluation. All queued transforms are copied by value.
            if(!cached_scratch.deferred)
                matrices=uint32_t(reinterpret_cast<uintptr_t>(cached_draw_world.data()));
        }
        std::shared_ptr<jkgm::articulated_3do_draw_state const> articulated;
        articulated_prepared_queue prepared_queue;
        // Preserve the established frozen/impostor paths, including their
        // source completeness checks and GeoSet decisions.
        bool const whole_articulated=the_config->experimental_articulated_3do &&
            the_config->experimental_articulated_3do_whole_model && !whole && !bake_whole;
        bool const fast_queue=the_config->experimental_articulated_3do &&
            the_config->experimental_articulated_3do_fast_queue && !whole && !bake_whole;
        if(((profiling && the_config->profile_articulated_3do) ||
            the_config->experimental_articulated_3do) &&
           state.modes.geo==4 && !active_native_model_camera_hud &&
           the_config->use_gpu_cache && !auto_lod)
            articulated=profile_articulated_source(plan,cuts.data(),model,matrices,
                (fast_queue || whole_articulated)?&prepared_queue:nullptr,
                whole_articulated && !bypass?placement:nullptr,state.rd,
                whole_articulated && bypass?placement:nullptr,
                idle_bypass?1U:frozen_bypass?2U:limited_bypass?3U:0U,
                 bypass?&cached_scratch:nullptr);
        if(reuse_allowed && !bypass)
            acquire_cached_draw(state.rd,model,plan,cuts.data(),placement,matrices);
        if(limit_allowed && !bypass) {
            if(refreshed_pose)
                audit_limited_pose_transition(state.rd,model,plan,placement,
                    matrices,articulated);
            // A preexisting current-frame native matrix array may have
            // been evaluated by gameplay/collision under a different
            // placement. Do not derive a reusable local pose from matrices
            // whose root placement this renderer did not supply.
            if(refreshed_pose) {
                ++limited_pose_profile.refreshed_native_stale;
                acquire_limited_pose(state.rd,model,plan,cuts.data(),placement,matrices,limit);
            } else ++limited_pose_profile.refresh_skipped_native_current;
        }
        bool const use_prepared=fast_queue && bool(articulated);
        prepare_aux();
        set_direct_model_global(0x73a5d8U,uint32_t(state.modes.geo));
        set_direct_model_global(0x73c218U,uint32_t(state.modes.light));
        set_direct_model_global(0x73a9e4U,uint32_t(state.modes.tex));
        direct_scope.state.geo_mode={true,std::optional<int32_t>(state.modes.geo)};
        direct_scope.state.light_mode={true,std::optional<int32_t>(state.modes.light)};
        direct_scope.state.decal_geoset={true,plan.geoset};
        // Direct nodes share the same native camera/sector context.
        // Reuse raw light records, not the per-mesh transformed results.
        direct_scope.state.share_direct_lighting=plan.nodes.size()>1U;
        // Submit with the existing cache/material/lighting logic. Roll back
        // both pending draws AND their occurrence counters if any mesh needs
        // native warmup or cannot be represented. Cache warmup is retained.
        size_t const first=pending_gpu_instances.size();
        uint64_t meshes=0;
        uint32_t last_mesh=0;
        std::vector<uint64_t> whole_key;
        if(whole || bake_whole) {
            whole_key=jkgm::whole_model_source_key(model,plan.geoset,baked_identity);
            whole_key.reserve(whole_key.size()+size_t(plan.node_count)*2U);
        }
        auto const queue_start=profiling?std::chrono::steady_clock::now():
                                        std::chrono::steady_clock::time_point{};
        // Recheck the anchor identity after auxiliary setup before borrowing it.
        if(cached_scratch.deferred) {
            auto const owner=active_native_shadow_owner;
            bool valid=false;
            if(cached_scratch.kind==1U) {
                auto const it=idle_pose_entries.find(owner);
                valid=it!=idle_pose_entries.end() && it->second.draw_valid &&
                    it->second.anchor_version==cached_scratch.version;
            } else if(cached_scratch.kind==2U) {
                auto const it=key_stability_entries.find(owner);
                valid=it!=key_stability_entries.end() && it->second.anchor_version==cached_scratch.version;
            } else {
                auto const it=limited_pose_entries.find(owner);
                valid=it!=limited_pose_entries.end() && it->second.pose.anchor_version==cached_scratch.version;
            }
            if(!valid)return false;
            if(the_config->enable_decals &&
               direct_scope.state.static_receiver.get_ref(read_native_static_receiver).owner) {
                if(!cached_scratch.materialize())return false;
                matrices=uint32_t(reinterpret_cast<uintptr_t>(cached_draw_world.data()));
            }
        }
        bool const submitted_whole=whole_articulated && articulated &&
            queue_articulated_model(articulated,prepared_queue,plan,model,state.rd,
                placement,bypass || refreshed_pose,
                idle_bypass?1U:frozen_bypass?2U:limited_bypass?3U:0U);
        if(cached_scratch.deferred && !submitted_whole) {
            if(!cached_scratch.materialize())return false;
            matrices=uint32_t(reinterpret_cast<uintptr_t>(cached_draw_world.data()));
        }
        if(whole_articulated && articulated && !submitted_whole)
            log_3do_admission(model,state.rd,2U,"articulated_packet_rejected");
        bool const queued=submitted_whole && cached_scratch.deferred?[&] {
            // Deferred palettes include meshless joints; actual draw counts
            // and native last-mesh state must still follow drawable meshes.
            return jkgm::visit_direct_model_meshes(plan,cuts.data(),
                [&](jkgm::direct_model_node const &node) {
                    last_mesh=node.mesh;++meshes;return true;
                });
        }():submitted_whole?jkgm::visit_direct_model_meshes(plan,cuts.data(),
            [&](jkgm::direct_model_node const &node) {
                last_mesh=node.mesh;++meshes;return true;
            }):jkgm::visit_direct_model_meshes(plan,cuts.data(),
            [&](jkgm::direct_model_node const &node) {
                auto *mesh=reinterpret_cast<void *>(uintptr_t(node.mesh));
                auto *matrix=reinterpret_cast<void *>(uintptr_t(matrices)+node.node*48U);
                size_t const before=pending_gpu_instances.size();
                auto const mesh_begin=direct_pose_clock(profiling);
                auto const *part=use_prepared?prepared_queue.find(node.node):nullptr;
                // A complete source guarantees every reachable mesh was
                // validated. Never mix a cache-mutating queue call with
                // borrowed cache pointers inside this prepared invocation.
                bool const ok=use_prepared
                    ?part && queue_prepared_articulated_mesh(*part,mesh,matrix)
                    :jkgm::queue_gpu_3do_mesh(mesh,matrix);
                if(profiling && use_prepared)++articulated_profile.fast_meshes;
                if(profiling) {
                    direct_pose_profile.queue_ns+=elapsed_native_ns(mesh_begin);
                    ++direct_pose_profile.queue_calls;
                }
                if(!ok)return false;
                // Tag only exact unmodified cached mesh draws.
                if(articulated && !whole_articulated && pending_gpu_instances.size()==before+1U) {
                    auto &inst=pending_gpu_instances.back();
                    auto const &src=*articulated->source;
                    auto const found=std::find(src.native_nodes.begin(),src.native_nodes.end(),node.node);
                    if(found!=src.native_nodes.end()) {
                        size_t const slot=size_t(found-src.native_nodes.begin());
                        if(slot<src.mesh_ids.size() && src.mesh_ids[slot]==inst.id &&
                           articulated->pose.active[slot] && !inst.transient_procedural &&
                           !inst.saber_trail_active && !inst.shadow_only &&
                           inst.transform==jkgm::unpack_articulated_3do_joint(articulated->pose.joints[slot])) {
                            inst.articulated=articulated;
                            inst.articulated_joint=uint32_t(slot);
                        }
                    }
                }
                if((whole || bake_whole) && pending_gpu_instances.size()>before) {
                    whole_key.push_back(node.node);
                    whole_key.push_back(pending_gpu_instances.back().id);
                }
                last_mesh=node.mesh;
                ++meshes;
                return true;
            });
        if(profiling) {
            uint64_t const ns=elapsed_native_ns(queue_start);
            native_totals.direct_queue_ns+=ns;
            direct_pose_profile.traversal_ns+=ns;
            if(use_prepared && !submitted_whole)articulated_profile.fast_queue_ns+=ns;
        }
        auto rollback=[&] {
            for(size_t i=pending_gpu_instances.size();i>first;--i) {
                auto const &inst=pending_gpu_instances[i-1];
                if(!inst.receiver_state().decal_receiver_occurrence)continue;
                auto it=moving_mesh_occurrences.find(
                    {inst.receiver_state().decal_receiver_thing,inst.receiver_state().decal_receiver_mesh});
                if(it!=moving_mesh_occurrences.end() && --it->second==0)
                    moving_mesh_occurrences.erase(it);
            }
            pending_gpu_instances.resize(first);
            if(profiling)++native_totals.direct_rollbacks;
        };
        if(!queued) {
            rollback();
            if(limit_allowed) {
                if(limited_bypass)++limited_pose_profile.queue_fallbacks;
                erase_limited_pose(active_native_shadow_owner);
            }
            if(frozen_bypass) {
                ++key_coverage_profile.queue_fallbacks;
                key_stability_entries.erase(frozen_owner);
                log_articulated_pose_event("frozen_queue_fallback",model,state.rd);
            }
            if(idle_bypass) {
                ++cached_draw_pose_profile.queue_fallbacks;
                log_articulated_pose_event("queue_fallback",model,state.rd);
                auto it=idle_pose_entries.find(active_native_shadow_owner);
                if(it!=idle_pose_entries.end())invalidate_cached_draw(it->second);
            }
            return false;
        }
        if(frozen_bypass) {
            ++key_coverage_profile.bypasses;
            // Extend only the continuity stamp, never re-acquire from
            // reconstructed matrices. Do not keep an iterator over queue calls.
            auto it=key_stability_entries.find(frozen_owner);
            if(it!=key_stability_entries.end() && it->second.id.rd==state.rd &&
               it->second.id.model==model && it->second.frame+1U==gpu_frame_serial)
                it->second.frame=gpu_frame_serial;
        }
        if(idle_bypass) {
            ++cached_draw_pose_profile.bypasses;
            auto it=idle_pose_entries.find(active_native_shadow_owner);
            if(it!=idle_pose_entries.end()) {
                it->second.last_used=gpu_frame_serial;
                if(it->second.idle_inputs.puppet)++cached_draw_pose_profile.idle_bypasses;
            }
        }
        if(limited_bypass)++limited_pose_profile.bypasses;
        if(profiling && use_prepared && !submitted_whole)++articulated_profile.fast_models;
        // A representative pose must contain every active drawable node.
        // A native mesh-frustum rejection is not an empty hierarchy node.
        if(whole && !bake_whole) {
            size_t const before=pending_impostor_models.size();
            if(!direct_scope.state.impostor_incomplete && !source_rejected)
                prepare_whole_impostor(first,whole_key,placement);
            bool const eligible=pending_impostor_models.size()>before &&
                !the_renderer->impostor_source_rejected(pending_impostor_models.back());
            if(!eligible) {
                // Retry authored distance LOD if the candidate is rejected.
                // Incomplete but eligible atlases retain GeoSet 0.
                pending_impostor_models.resize(before);
                for(size_t k=first;k<pending_gpu_instances.size();++k)
                    pending_gpu_instances[k].impostor_model_slot=0;
                if(!authored_lod0()) {
                    rollback();
                    return false;
                }
            }
        }
        if(bake_whole && mesh_revision::active() && !direct_scope.state.impostor_incomplete)
            prepare_whole_impostor(first,whole_key,placement,true,whole);
        // Commit static captures only after the whole model succeeded.
        // Static receiver eligibility belongs to the Thing, not the node.
        // For other Things (or disabled decals), avoid the second DFS and
        // preserve only the final native current-mesh global.
        bool static_capture=false;
        if(meshes && the_config->enable_decals) {
            auto const begin=profiling?std::chrono::steady_clock::now():
                                       std::chrono::steady_clock::time_point{};
            static_capture=direct_scope.state.static_receiver.get_ref(
                read_native_static_receiver).owner!=0;
            if(profiling) {
                native_totals.mesh_decal_ns+=elapsed_native_ns(begin);
                if(!static_capture)native_totals.static_decal_capture_skipped+=meshes;
            }
        }
        if(static_capture) {
            jkgm::visit_direct_model_meshes(plan,cuts.data(),
                [&](jkgm::direct_model_node const &node) {
                    auto const begin=profiling?std::chrono::steady_clock::now():
                                               std::chrono::steady_clock::time_point{};
                    capture_static_sprite_decal_mesh(
                        reinterpret_cast<void *>(uintptr_t(node.mesh)),
                        reinterpret_cast<void *>(uintptr_t(matrices)+node.node*48U));
                    if(profiling) {
                        ++native_totals.static_decal_capture_calls;
                        native_totals.mesh_decal_ns+=elapsed_native_ns(begin);
                    }
                    set_direct_model_global(0x73c1e8U,node.mesh);
                    return true;
                });
        } else if(meshes) {
            set_direct_model_global(0x73c1e8U,last_mesh);
        }
        uint32_t drawn=0;
        if(direct_model_read_value(0x73c32cU,drawn))
            set_direct_model_global(0x73c32cU,drawn+1U);
        result=1;
        // Count a pose as cached only when native pose evaluation was bypassed.
        // Compact packet admission and the main-view expansion decision are separate.
        using route=jkgm::gpu_3do_preparation_route;
        debug_route=bypass
            ? (submitted_whole?route::cached_articulated:route::cached_per_mesh)
            : (submitted_whole?route::live_articulated:route::live_per_mesh);
        if(meshes)log_positive_3do_admission(model,state.rd,
            bypass?(submitted_whole?3U:4U):(submitted_whole?5U:6U),
            bypass?(submitted_whole?"cached_articulated":"cached_per_mesh"):
                   (submitted_whole?"live_articulated":"live_per_mesh"));
        if(profiling) {
            ++native_totals.direct_drawn;
            if(force_lod0)++native_totals.model_lod0_forced;
            native_totals.direct_meshes+=meshes;
        }
        return true;
    }
    int __cdecl HookedNativeModel(void *thing, void *placement)
    {
        auto const profiling=the_config && the_config->profile_renderer;
        auto const start=profiling ? std::chrono::steady_clock::now()
                                   : std::chrono::steady_clock::time_point{};
        uint32_t flags=0;
        uint64_t owner_key=0;
        // rdThing.pThing is +0x44. Read the linked SithThing TYPE even
        // when sun/spotlight shadows are disabled. A type=camera Thing
        // with a 3DO render type is our post-composited HUD layer.
        bool camera_hud=false;
        uintptr_t const native_rd=reinterpret_cast<uintptr_t>(thing);
        uint32_t native_model_ptr=0;
        if(gpu_span_readable(reinterpret_cast<void const *>(
               native_rd+4U),sizeof(native_model_ptr))) {
            std::memcpy(&native_model_ptr,reinterpret_cast<void const *>(
                native_rd+4U),sizeof(native_model_ptr));
        }
        uint32_t hud_owner=0,native_type=0,owner_signature=0;
        bool embedded_model_owner=false,owner_header_valid=false;
        if(gpu_span_readable(reinterpret_cast<void const *>(
                native_rd+0x44U),4)) {
            std::memcpy(&hud_owner,reinterpret_cast<void const *>(
                native_rd+0x44U),4);
            if(hud_owner>=0x10000U &&
               gpu_span_readable(reinterpret_cast<void const *>(hud_owner),0xc8U)) {
                owner_header_valid=true;
                uint32_t native_render_type=0;
                std::memcpy(&native_type,reinterpret_cast<void const *>(
                    uintptr_t(hud_owner)+0x0cU),4);
                std::memcpy(&native_render_type,reinterpret_cast<void const *>(
                    uintptr_t(hud_owner)+0xc4U),4);
                camera_hud=jkgm::is_camera_hud_model(
                    native_type,native_render_type);
                embedded_model_owner=native_render_type==1U &&
                    uintptr_t(hud_owner)+0xc4U==native_rd;
                std::memcpy(&owner_signature,reinterpret_cast<void const *>(
                    uintptr_t(hud_owner)+0x74U),4);
            }
        }
        // Snapshot the linked SithThing's own sector while its rdModel3
        // draw context is active; sibling Things using the same 3DO can
        // have entirely different sector tints.
        std::array<float,3> own_sector_tint{};
        bool own_sector_tint_valid=false;
        uint32_t own_sector_id=0;
        bool own_sector_id_valid=false;
        std::array<float,3> own_world_position{};
        bool own_world_position_valid=false;
        float const render_distance=jkgm::get_render_distance();
        if(!camera_hud && the_config && the_config->use_gpu_cache &&
           hud_owner>=0x10000U) {
            auto const read=[](uintptr_t addr,void *out,size_t len) {
                if(!gpu_span_readable(reinterpret_cast<void const *>(addr),len))
                    return false;
                std::memcpy(out,reinterpret_cast<void const *>(addr),len);
                return true;
            };
            // Unlike rdMesh, the linked
            // SithThing position is WORLD-space and common to every node.
            // World position is shared by ALL animated hierarchy meshes.
            // Capture once for Thing occlusion or automatic LOD.
            if(render_distance>0.0f ||
               the_config->experimental_3do_occlusion_culling ||
               the_config->experimental_auto_3do_lod ||
               the_config->experimental_baked_3do ||
               (the_config->enable_reflections &&
                the_config->enable_reflection_capture &&
                the_config->enable_reflection_probes)) {
                own_world_position_valid=read(
                    uintptr_t(hud_owner)+0xb8U,
                    own_world_position.data(),sizeof(own_world_position));
                if(own_world_position_valid)
                    for(float coordinate:own_world_position)
                        if(!std::isfinite(coordinate)) {
                            own_world_position_valid=false;break;
                        }
            }
        }
        bool moving=true; // Unverified owners cannot safely enter static cache.
        bool const shadow_enabled=the_config &&
            (the_config->enable_sun_shadows ||
             (the_config->enable_spotlights &&
              the_config->enable_spotlight_shadows));
        uintptr_t decal_model=0;
        bool decal_receiver=false;
        // Always capture the linked Thing's flags for skybox vertex-lighting
        // selection, even if both shadows and decals are turned off. The
        // ownership check prevents unrelated rdThings from inheriting 0x20.
        auto const read=[](uintptr_t address,void *dst,size_t n) {
            if(!gpu_span_readable(reinterpret_cast<void const *>(address),n))
                return false;
            std::memcpy(dst,reinterpret_cast<void const *>(address),n);
            return true;
        };
        uintptr_t const rd=reinterpret_cast<uintptr_t>(thing);
        bool have_thing_flags=false;
        // Reuse the validated owner span and identity read for HUD detection.
        // Preserve the narrow-read fallback for unusual memory spans.
        if(owner_header_valid) {
            if(rd>=0x10000U && rd<=0x7ffff000U &&
               hud_owner<=0x7ffff000U && uintptr_t(hud_owner)+0xc4U==rd &&
               native_type>0U && native_type<=15U && owner_signature!=0U) {
                std::memcpy(&flags,reinterpret_cast<void const *>(uintptr_t(hud_owner)),4);
                have_thing_flags=true;
            }
        } else {
            have_thing_flags=jkgm::read_native_model_thing_flags(read,rd,flags);
            if(have_thing_flags)
                read(uintptr_t(hud_owner)+0x74U,&owner_signature,4U);
        }
        float own_lod_radius=0.0f;
        bool own_lod_radius_valid=false;
        if(the_config && the_config->use_gpu_cache &&
           (render_distance>0.0f || the_config->experimental_auto_3do_lod ||
            the_config->experimental_baked_3do ||
            the_config->experimental_3do_occlusion_culling) &&
           !camera_hud && own_world_position_valid &&
           have_thing_flags && hud_owner>=0x10000U &&
           uintptr_t(hud_owner)+0xc4U==rd &&
           native_model_ptr>=0x10000U) {
            uint32_t owner_model=0;
            float authored_radius=0.0f;
            std::array<float,9> owner_basis{};
            if(read(uintptr_t(hud_owner)+0xc8U,&owner_model,4U) &&
               owner_model==native_model_ptr &&
               read(uintptr_t(native_model_ptr)+0x5cU,
                    &authored_radius,sizeof(authored_radius)) &&
               read(uintptr_t(hud_owner)+0x88U,
                    owner_basis.data(),sizeof(owner_basis))) {
                // Identical authored Thing-centered sphere used in the
                // native occlusion and reflected camera paths.
                float const scale=
                    jkgm::planar_reflection_radius_scale(owner_basis);
                float const scaled=authored_radius*scale;
                if(std::isfinite(scaled) && scaled>0.0f) {
                    own_lod_radius=scaled;
                    own_lod_radius_valid=true;
                }
            }
        }
        // When auxiliary passes need the main snapshot, defer rejection
        // to its visible collector. Otherwise skip verified whole models
        // before native hierarchy posing. Unknown bounds fail open.
        if(!shadow_enabled && the_config && !the_config->enable_decals &&
           !the_config->enable_reflection_capture && !camera_hud &&
           own_lod_radius_valid && own_world_position_valid &&
           jkgm::render_distance_for_thing(render_distance,have_thing_flags,flags)>0.0f) {
            auto const camera=jkgm::read_active_render_camera();
            if(camera.valid && jkgm::reflection_probe_sphere_outside_range(
                   own_world_position,own_lod_radius,camera.position,render_distance)) {
                if(profiling) {
                    auto const elapsed=elapsed_native_ns(start);
                    ++native_totals.model_calls;
                    native_totals.model_ns+=elapsed;
                    native_totals.model_hook_ns+=elapsed;
                    native_totals.model_prepare_ns+=elapsed;
                }
                return 0;
            }
        }
        // Whole articulated packets require stable Thing identity even
        // in isolated runs without occlusion, shadows, impostors or decals.
        bool const articulated_owner_needed=the_config &&
            the_config->use_gpu_cache && the_config->experimental_articulated_3do &&
            the_config->experimental_articulated_3do_whole_model;
        if(render_distance>0.0f || shadow_enabled || (the_config && the_config->enable_decals) ||
           articulated_owner_needed ||
           (the_config && (the_config->experimental_impostors || the_config->experimental_baked_3do)) ||
           (the_config && the_config->experimental_3do_occlusion_culling) ||
           (the_config && the_config->experimental_auto_3do_lod) ||
           (the_config && the_config->enable_reflections &&
            the_config->enable_reflection_capture &&
            the_config->enable_reflection_probes)) {
            if(have_thing_flags) {
                if(owner_signature)
                    owner_key=(uint64_t(hud_owner)<<32)|owner_signature;
            }
        }
        // Native CPU occlusion: reuse CONFIRMED asynchronous GPU negatives.
        // This runs at exactly the same stage as JK's own sphere-frustum
        // short-circuit (before any joint-matrix or mesh callback work).
        // Record eligible models even when skipped so GPU queries continue
        // refreshing them; otherwise they could become permanently invisible.
        // This is an experiment: do not silently disable CPU occlusion
        // because shadows, planar reflections or moving decals are enabled.
        // Any auxiliary-pass regressions must be measured and fixed instead
        // of hiding the experiment behind feature-level gates.
        bool const native_occlusion_enabled=the_config &&
            the_config->use_gpu_cache &&
            the_config->experimental_3do_occlusion_culling;
        auto const occlusion_test_start=profiling && native_occlusion_enabled
            ?std::chrono::steady_clock::now()
            :std::chrono::steady_clock::time_point{};
        if(native_occlusion_enabled && owner_key && have_thing_flags &&
           !camera_hud && !(flags&0x20U) &&
           own_world_position_valid && native_model_ptr>=0x10000U) {
            uint32_t owner_type=native_type;
            if(own_lod_radius_valid &&
               (owner_header_valid || read(uintptr_t(hud_owner)+0x0cU,&owner_type,4U)) &&
               // Exclude player/HUD from this first experiment. The player
               // owns additional first-person and saber-specific callbacks.
               owner_type>1U && owner_type!=10U) {
                // Reuse the same authored sphere as automatic LOD.
                jkgm::gpu_thing_occlusion_bound bound{};
                bound.center=own_world_position;
                bound.radius=own_lod_radius;
                bound.valid=true;
                if(jkgm::gpu_thing_occlusion_bound_valid(bound)) {
                    jkgm::native_occlusion_candidate candidate{};
                    candidate.owner=owner_key;
                    candidate.model=native_model_ptr;
                    candidate.bound=bound;
                    auto &bridge=jkgm::get_native_occlusion_bridge();
                    // Do not gate native occlusion on decal-follow state.
                    // Keep the experiment measurable across feature setups.
                    {
                        jkgm::native_occlusion_result hidden{};
                        uintptr_t published_world=0;
                        if(profiling)++native_totals.model_occlusion_lookups;
                        if(bridge.lookup(owner_key,native_model_ptr,
                                         bound,hidden,published_world)) {
                            if(profiling)
                                ++native_totals.model_occlusion_lookup_hits;
                            uint32_t current_world=0;
                            if(jkgm::engine_material_debug::read_object(
                                   jkgm::engine_material_debug::current_world_global,
                                   current_world) &&
                               current_world==published_world) {
                                auto const camera=
                                    jkgm::read_active_render_camera();
                                if(jkgm::gpu_thing_occlusion_camera_compatible(
                                       camera,hidden.camera) &&
                                   !jkgm::gpu_thing_occlusion_camera_inside(
                                       bound,camera)) {
                                    // Register only SKIPPED Things; ordinary
                                    // ones already reach the GPU instance
                                    // query collector. No per-visible-Thing
                                    // mutex/map insertion on the hot path.
                                    bridge.register_candidate(candidate);
                                    if(profiling) {
                                        ++native_totals.model_occlusion_tests;
                                        native_totals.model_occlusion_ns+=
                                            elapsed_native_ns(occlusion_test_start);
                                        ++native_totals.model_calls;
                                        ++native_totals.model_occlusion_skipped;
                                        auto const elapsed=elapsed_native_ns(start);
                                        native_totals.model_ns+=elapsed;
                                        native_totals.model_hook_ns+=elapsed;
                                        native_totals.model_prepare_ns+=elapsed;
                                    }
                                    return 0;
                                }
                            }
                        }
                    }
                }
            }
        }
        if(profiling && native_occlusion_enabled) {
            ++native_totals.model_occlusion_tests;
            native_totals.model_occlusion_ns+=
                elapsed_native_ns(occlusion_test_start);
        }
        // Visibility rejection above needs bounds and identity, not
        // sector lighting, decals or shadow motion history.
        if(!camera_hud && the_config && the_config->use_gpu_cache &&
           hud_owner>=0x10000U) {
            bool const crossing=the_config->enable_sector_crossing_lighting;
            bool const tint=crossing ||
                (the_config->experimental_impostors && the_config->impostor_shading);
            uint32_t sector=0;
            if(tint && read(uintptr_t(hud_owner)+0x5cU,&sector,4U)) {
                if(jkgm::jk_tint_native_ptr(sector)) {
                    own_sector_tint_valid=jkgm::read_jk_sector_tint(
                        read,sector,own_sector_tint);
                    if(crossing)own_sector_id_valid=read(sector,&own_sector_id,4U);
                }
            }
        }
        auto const previous_model_filename=active_native_model_filename;
        bool const previous_model_filename_ready=
            active_native_model_filename_ready;
        uintptr_t const previous_model_ptr=active_native_model_ptr;
        uintptr_t const previous_rdthing_ptr=active_native_rdthing_ptr;
        auto const previous_thing_opacity=active_native_thing_opacity;
        active_native_thing_opacity=
            uintptr_t(hud_owner)+0xc4U==native_rd
                ?sample_thing_opacity(reinterpret_cast<void const *>(
                    uintptr_t(hud_owner))) : jkgm::thing_opacity_state{};
        active_native_model_ptr=native_model_ptr;
        active_native_model_filename_ready=false;
        active_native_rdthing_ptr=native_rd;
        uint32_t const previous_flags=active_native_model_thing_flags;
        bool const previous_impostor_owner=active_native_impostor_owner;
        bool const previous_fast_3do_owner=active_native_fast_3do_owner;
        bool const previous_camera_hud=active_native_model_camera_hud;
        bool const previous_ghost=active_native_model_ghost;
        bool const previous_sector_tint_valid=active_native_model_sector_tint_valid;
        auto const previous_sector_tint=active_native_model_sector_tint;
        uint32_t const previous_sector_id=active_native_model_sector_id;
        bool const previous_sector_id_valid=active_native_model_sector_id_valid;
        auto const previous_world_position=active_native_model_world_position;
        bool const previous_world_position_valid=
            active_native_model_world_position_valid;
        float const previous_lod_radius=active_native_model_lod_radius;
        bool const previous_lod_radius_valid=
            active_native_model_lod_radius_valid;
        uint64_t const previous_owner=active_native_shadow_owner;
        float const previous_lod_bias=active_native_lod_bias;
        uint64_t const previous_family=active_native_spotlight_family;
        bool const previous_moving=active_native_shadow_dynamic;
        uintptr_t const previous_decal_model=active_native_decal_model;
        bool const previous_decal_receiver=active_native_decal_receiver;
        active_native_decal_model=0;
        active_native_decal_receiver=false;
        active_native_model_thing_flags=flags;
        // Skybox (0x20) is a shading policy, not a hierarchy limitation.
        active_native_fast_3do_owner=embedded_model_owner && have_thing_flags && owner_key &&
            uint32_t(owner_key>>32U)==hud_owner && (flags&(0x2U|0x10U|0x80000U))==0U;
        active_native_impostor_owner=active_native_fast_3do_owner && !(flags&0x20U);
        active_native_model_camera_hud=camera_hud;
        // The narrow-read fallback validates the embedded owner too.
        if(have_thing_flags && !owner_header_valid)
            read(uintptr_t(hud_owner)+0x0cU,&native_type,4U);
        active_native_model_ghost=have_thing_flags && native_type==8U;
        active_native_model_sector_tint_valid=own_sector_tint_valid;
        active_native_model_sector_tint=own_sector_tint;
        active_native_model_sector_id=own_sector_id;
        active_native_model_sector_id_valid=own_sector_id_valid;
        active_native_model_world_position=own_world_position;
        active_native_model_world_position_valid=own_world_position_valid;
        active_native_model_lod_radius=own_lod_radius;
        active_native_model_lod_radius_valid=own_lod_radius_valid;
        active_native_shadow_owner=owner_key;
        active_native_lod_bias=the_config &&
            (the_config->experimental_auto_3do_lod || the_config->experimental_impostors)
            ?jkgm::get_thing_lod_bias_registry().get_owner(owner_key):1.0f;
        active_native_spotlight_family=owner_key &&
            the_config && the_config->enable_spotlights &&
            the_config->enable_spotlight_shadows
            ? spotlight_shadow_family_key(owner_key) : owner_key;
        active_native_shadow_dynamic=true;
        // Auxiliary state is needed for mesh and impostor sun casters.
        // One closure serves the early/direct paths and native fallback,
        // including a retry with authored GeoSets after direct rollback.
        bool auxiliary_prepared=false;
        auto prepare_aux=[&] {
            if(auxiliary_prepared)return;
            auxiliary_prepared=true;
            auto const aux_start=profiling?std::chrono::steady_clock::now():
                                           std::chrono::steady_clock::time_point{};
            if(owner_key) {
                uint32_t const owner=hud_owner;
                if(the_config && the_config->enable_decals &&
                   native_model_ptr>=0x10000U && native_model_ptr<0x7ff00000U) {
                    decal_model=native_model_ptr;
                    decal_receiver=true;
                }
                // Verified JK23 SithThing layout: orient +0x88, position
                // +0xb8, linked animation class +0x128, puppet +0x12c.
                // rdThing.puppet is +0x14 relative to embedded rdThing.
                std::array<uint8_t,0xa8> state{};
                // Moving-decal ownership only needs the native Thing
                // signature, movement/collision class and rdModel. Avoid
                // the expensive sun motion-history tracking when shadow
                // rendering is disabled.
                if(shadow_enabled &&
                   read(uintptr_t(owner)+0x88U,
                        state.data(),state.size())) {
                    std::array<float,12> pose{};
                    std::memcpy(pose.data(),state.data(),9*sizeof(float));
                    std::memcpy(pose.data()+9,state.data()+0x30U,
                                3*sizeof(float));
                    uint32_t animation_class=0,puppet=0,rd_puppet=0;
                    std::memcpy(&animation_class,state.data()+0xa0U,4);
                    std::memcpy(&puppet,state.data()+0xa4U,4);
                    std::memcpy(&rd_puppet,state.data()+0x50U,4);
                    bool finite=true;
                    for(float v:pose)finite=finite && std::isfinite(v);
                    if(finite) {
                        auto const stamp=gpu_frame_serial;
                        auto found=native_shadow_poses.find(owner_key);
                        bool changed=false;
                        if(found==native_shadow_poses.end()) {
                            native_shadow_pose_state record{};
                            record.pose=pose;
                            record.last_seen=stamp;
                            found=native_shadow_poses.emplace(
                                owner_key,std::move(record)).first;
                        } else if(found->second.last_seen!=stamp) {
                            for(size_t n=0;n<pose.size();++n)
                                if(std::fabs(found->second.pose[n]-pose[n])>
                                   0.0001f) {
                                    changed=true;
                                    break;
                                }
                            found->second.pose=pose;
                            found->second.last_seen=stamp;
                            if(changed)found->second.last_moved=stamp;
                        }
                        // A one-frame tail prevents rapidly changing
                        // static/dynamic membership on tiny pose jitter.
                        bool const recent_motion=changed ||
                            (found->second.last_moved!=0 &&
                             stamp-found->second.last_moved<=1U);
                        moving=animation_class!=0 || puppet!=0 ||
                               rd_puppet!=0 || recent_motion;
                        // Bound long sessions with rapidly recycled Things.
                        static uint64_t last_pruned=~uint64_t(0);
                        if((stamp%1024U)==0U && stamp!=last_pruned &&
                           native_shadow_poses.size()>4096) {
                            last_pruned=stamp;
                            for(auto it=native_shadow_poses.begin();
                                it!=native_shadow_poses.end();) {
                                if(stamp>it->second.last_seen+1024U)
                                    it=native_shadow_poses.erase(it);
                                else ++it;
                            }
                        }
                    }
                }
            }
            // A nominally static collide=3 Thing may still be moved/animated
            // by COG. When the sun pose tracker already detects that motion,
            // allow it to receive moving decals too.
            if(decal_model && shadow_enabled && moving)
                decal_receiver=true;
            active_native_decal_model=decal_model;
            active_native_decal_receiver=decal_receiver;
            active_native_shadow_dynamic=moving;
            if(profiling) {
                ++native_totals.model_aux_prepares;
                native_totals.model_aux_ns+=elapsed_native_ns(aux_start);
            }
        };
        auto const engine_start=profiling ? std::chrono::steady_clock::now()
                                          : std::chrono::steady_clock::time_point{};
        if(profiling)native_totals.model_prepare_ns+=uint64_t(
            std::chrono::duration_cast<std::chrono::nanoseconds>(engine_start-start).count());
        uint64_t const mesh_before=profiling?native_totals.mesh_ns:0;
        // Only the native fallback/audit needs a temporary GeoSet write.
        // The direct model topology selects source GeoSet 0 itself.
        auto begin_native_lod0=[&] {
            jkgm::native_3do_lod0_plan lod0{};
            if(the_config && the_config->use_gpu_cache &&
               the_config->experimental_auto_3do_lod) {
                lod0=jkgm::prepare_native_3do_lod0_override(
                    read,native_rd,native_model_ptr);
                if(lod0.valid) {
                    int32_t const zero=0;
                    std::memcpy(reinterpret_cast<void *>(lod0.selection_address),
                                &zero,sizeof(zero));
                    if(profiling)++native_totals.model_lod0_forced;
                }
            }
            return lod0;
        };
        auto end_native_lod0=[](jkgm::native_3do_lod0_plan const &lod0) {
            if(lod0.valid)
                std::memcpy(reinterpret_cast<void *>(lod0.selection_address),
                    &lod0.previous,sizeof(lod0.previous));
        };
        auto draw_native=[&] {
            prepare_aux();
            jkgm::native_draw_scope<native_model_mesh_state> scope(
                active_model_mesh_state,the_config!=nullptr);
            auto const lod0=begin_native_lod0();
            int const result=RealNativeModel(thing,placement);
            if(result)log_positive_3do_admission(native_model_ptr,native_rd,7U,"native_fallback");
            end_native_lod0(lod0);
            return result;
        };
        int result=0;
        auto debug_route=jkgm::gpu_3do_preparation_route::live_per_mesh;
        size_t const debug_first_mesh=pending_gpu_instances.size();
        size_t const debug_first_packet=pending_articulated_models.size();
        if(the_config && the_config->use_gpu_cache) {
            bool retry_authored=false;
            bool drawn=try_direct_model_draw(thing,placement,result,true,retry_authored,debug_route,prepare_aux);
            if(!drawn && retry_authored)
                drawn=try_direct_model_draw(thing,placement,result,false,retry_authored,debug_route,prepare_aux);
            if(!drawn) {
                if(profiling)++native_totals.direct_fallbacks;
                debug_route=jkgm::gpu_3do_preparation_route::live_per_mesh;
                result=draw_native();
            }
        } else {
            result=draw_native();
        }
        uint64_t const engine_ns=profiling?elapsed_native_ns(engine_start):0;
        if(the_config && the_config->debug_3do_preparation && result!=0 &&
           !camera_hud && !(flags&0x20U)) {
            // Attach to the actual queued instances/packets, not Thing IDs.
            // No owner lookup, bounds read or separate debug geometry pass.
            for(size_t i=debug_first_mesh;i<pending_gpu_instances.size();++i)
                pending_gpu_instances[i].preparation_debug_route=debug_route;
            for(size_t i=debug_first_packet;i<pending_articulated_models.size();++i)
                pending_articulated_models[i].common.preparation_debug_route=debug_route;
        }
        active_native_model_thing_flags=previous_flags;
        active_native_impostor_owner=previous_impostor_owner;
        active_native_fast_3do_owner=previous_fast_3do_owner;
        active_native_model_camera_hud=previous_camera_hud;
        active_native_model_ghost=previous_ghost;
        active_native_model_sector_tint_valid=previous_sector_tint_valid;
        active_native_model_sector_tint=previous_sector_tint;
        active_native_model_sector_id=previous_sector_id;
        active_native_model_sector_id_valid=previous_sector_id_valid;
        active_native_model_world_position=previous_world_position;
        active_native_model_world_position_valid=previous_world_position_valid;
        active_native_model_lod_radius=previous_lod_radius;
        active_native_model_lod_radius_valid=previous_lod_radius_valid;
        active_native_model_filename=previous_model_filename;
        active_native_model_filename_ready=previous_model_filename_ready;
        active_native_model_ptr=previous_model_ptr;
        active_native_rdthing_ptr=previous_rdthing_ptr;
        active_native_thing_opacity=previous_thing_opacity;
        active_native_shadow_owner=previous_owner;
        active_native_lod_bias=previous_lod_bias;
        active_native_spotlight_family=previous_family;
        active_native_shadow_dynamic=previous_moving;
        active_native_decal_model=previous_decal_model;
        active_native_decal_receiver=previous_decal_receiver;
        if(profiling) {
            // The native model timer includes nested mesh-hook work.
            // Report that overlap explicitly rather than attributing it
            // to hierarchy traversal. This is approximate if a model
            // recursively calls another model, but does not change rendering.
            uint64_t const nested_mesh_ns=native_totals.mesh_ns-mesh_before;
            uint64_t const total_ns=elapsed_native_ns(start);
            native_totals.model_engine_ns+=engine_ns;
            native_totals.model_engine_self_ns+=
                engine_ns>nested_mesh_ns?engine_ns-nested_mesh_ns:0;
            native_totals.model_hook_ns+=
                total_ns>engine_ns?total_ns-engine_ns:0;
            native_totals.model_ns+=total_ns;
            ++native_totals.model_calls;
            if(result!=0)++native_totals.model_drawn;
        }
        return result;
    }
    // The global mesh_revision counter advances on edits to ANY 3DO.
    // Native-fallback decals must instead track their receiving rdMesh's
    // identity: pointer/count changes indicate a replaced mesh, while
    // unrelated model edits must not invalidate an existing decal.
    uint64_t native_decal_mesh_structure_signature(void const *mesh)
    {
        if(!mesh || !gpu_span_readable(mesh,sizeof(native_mesh)))return 0;
        native_mesh m{};
        std::memcpy(&m,mesh,sizeof(m));
        if(m.num_vertices<3 || m.num_vertices>65536 ||
           m.num_faces<1 || m.num_faces>65536)return 0;
        jkgm::gpu_3do_byte_signature hash;
        hash.add(m.vertices);
        hash.add(m.faces);
        hash.add(m.num_vertices);
        hash.add(m.num_faces);
        return hash.value;
    }
    // This executable's rdModel3_DrawMesh back-face check dereferences
    // mesh->vertices[face->pos_indices[0]].y before rdModel3_DrawFace.
    // Invalid indices can reach the native fallback when a GPU snapshot is
    // rejected. Diagnose and skip only a PROVEN corrupt face index rather
    // than crashing on the original engine's unchecked read.
    bool native_fallback_bad_first_vertex(void const *mesh,std::string &detail)
    {
        if(!gpu_span_readable(mesh,sizeof(native_mesh)))return false;
        native_mesh m{};
        std::memcpy(&m,mesh,sizeof(m));
        if(m.num_faces<=0 || m.num_faces>65536 || m.num_vertices<=0 ||
           m.num_vertices>65536 || !m.faces ||
           !gpu_span_readable(m.faces,
               size_t(m.num_faces)*sizeof(native_face)))return false;
        for(int i=0;i<m.num_faces;++i) {
            native_face f{};
            std::memcpy(&f,m.faces+size_t(i)*sizeof(f),sizeof(f));
            int32_t first=-1;
            bool const readable=f.pos_indices &&
                gpu_span_readable(f.pos_indices,sizeof(first));
            if(readable)
                std::memcpy(&first,f.pos_indices,sizeof(first));
            if(readable && first>=0 && first<m.num_vertices)continue;
            auto const end=std::find(m.name,m.name+sizeof(m.name),'\0');
            std::ostringstream out;
            out<<"3do="<<active_native_debug_model_filename()
               <<" mesh="<<std::string(m.name,end)
               <<" mesh_ptr="<<mesh
               <<" face="<<i<<" of "<<m.num_faces
               <<" first_vertex="<<first<<" of "<<m.num_vertices
               <<" index_ptr="<<static_cast<void const *>(f.pos_indices)
               <<" reason="<<(readable?"out_of_bounds":"unreadable_index");
            detail=out.str();
            return true;
        }
        return false;
    }

    void capture_static_sprite_decal_mesh(void *mesh,void *placement);
    uint32_t native_draw_decal_geoset()
    {
        return jkgm::native_draw_read(active_model_mesh_state,
            &native_model_mesh_state::decal_geoset,[] {
                auto read=[](uintptr_t p,void *dst,size_t bytes) {
                    if(!gpu_span_readable(reinterpret_cast<void const *>(p),bytes))
                        return false;
                    std::memcpy(dst,reinterpret_cast<void const *>(p),bytes);
                    return true;
                };
                return jkgm::read_sprite_decal_draw_geoset(
                    read,active_native_decal_model);
            });
    }
    void __cdecl HookedNativeMesh(void *mesh, void *placement)
    {
        auto const profiling=the_config && the_config->profile_renderer;
        auto const start=profiling ? std::chrono::steady_clock::now()
                                   : std::chrono::steady_clock::time_point{};
        if(the_config && the_config->enable_decals) {
            bool const known_nonstatic=active_model_mesh_state &&
                active_model_mesh_state->static_receiver.ready &&
                !active_model_mesh_state->static_receiver.value.owner;
            if(!known_nonstatic) {
                capture_static_sprite_decal_mesh(mesh,placement);
                if(profiling) {
                    ++native_totals.static_decal_capture_calls;
                    native_totals.mesh_decal_ns+=elapsed_native_ns(start);
                }
            } else if(profiling)++native_totals.static_decal_capture_skipped;
        }
        auto const queue_begin=profiling ? std::chrono::steady_clock::now()
                                        : std::chrono::steady_clock::time_point{};
        bool const queued=jkgm::queue_gpu_3do_mesh(mesh,placement);
        // Actors and some vehicles can legitimately use native rendering
        // (unsupported face/lighting mode or MAT warm-up). Retain just the
        // mesh identity and transform; extract geometry only if a nearby
        // SPR decal needs a receiver at frame end.
        if(!queued && the_config && the_config->enable_decals &&
           (gpu_frame_serial<=native_decal_capture_until ||
            (native_decal_following &&
             native_decal_active_things.count(active_native_shadow_owner))) &&
           active_native_decal_receiver && active_native_shadow_owner &&
           active_native_decal_model && mesh && placement &&
           native_moving_decal_receivers.size()<16384U &&
           gpu_span_readable(placement,12U*sizeof(float))) {
            native_moving_decal_receiver item{};
            item.thing=active_native_shadow_owner;
            item.model=active_native_decal_model;
            item.mesh=reinterpret_cast<uintptr_t>(mesh);
            item.revision=native_decal_mesh_structure_signature(mesh);
            item.geoset=native_draw_decal_geoset();
            item.occurrence=++moving_mesh_occurrences[
                {item.thing,item.mesh}];
            std::memcpy(item.transform.data(),placement,12U*sizeof(float));
            if(item.revision!=0 &&
               jkgm::gpu_3do_matrix_finite(item.transform))
                native_moving_decal_receivers.push_back(std::move(item));
        }
        // Inspect native RLU matrices BEFORE GPU eligibility filters can
        // discard a mesh. A zero in the renderer-side RLU diagnostic does
        // not establish that Sith never supplied a scaled node.
        if(profiling && the_config->profile_renderer_verbose &&
           gpu_frame_serial%120U==0U) {
            static thread_local uint64_t sample_frame=0;
            static thread_local unsigned sample_logged=0;
            if(sample_frame!=gpu_frame_serial) {
                sample_frame=gpu_frame_serial;
                sample_logged=0;
            }
            if(sample_logged<12U &&
               gpu_span_readable(mesh,sizeof(native_mesh)) &&
               gpu_span_readable(placement,12U*sizeof(float))) {
                std::array<float,12> native_transform{};
                std::memcpy(native_transform.data(),placement,
                            12U*sizeof(float));
                float axes[3]{};
                bool finite=true;
                for(int i=0;i<3;++i) {
                    int const j=3*i;
                    axes[i]=std::sqrt(native_transform[j]*
                                      native_transform[j]+
                                      native_transform[j+1]*
                                      native_transform[j+1]+
                                      native_transform[j+2]*
                                      native_transform[j+2]);
                    finite=finite && std::isfinite(axes[i]);
                }
                if(finite) {
                    float const det=jkgm::gpu_3do_transform_determinant(
                        native_transform);
                    if(std::fabs(axes[0]-1.0f)>0.005f ||
                       std::fabs(axes[1]-1.0f)>0.005f ||
                       std::fabs(axes[2]-1.0f)>0.005f || det<0.0f) {
                        native_mesh m{};
                        std::memcpy(&m,mesh,sizeof(m));
                        auto const name_end=std::find(
                            m.name,m.name+sizeof(m.name),'\0');
                        std::string name(m.name,name_end);
                        ++sample_logged;
                        LOG_INFO("SUN native RLU mesh=",name,
                                 " owner=",active_native_shadow_owner,
                                 " dynamic=",active_native_shadow_dynamic?1:0,
                                 " casts=",jkgm::thing_casts_sun_shadows(
                                     active_native_model_thing_flags)?1:0,
                                 " GPU=",queued?1:0,
                                 " vertices=",m.num_vertices,
                                 " faces=",m.num_faces,
                                 " axes=",std::to_string(axes[0]),",",
                                 std::to_string(axes[1]),",",
                                 std::to_string(axes[2]),
                                 " det=",std::to_string(det));
                    }
                }
            }
        }
        // A mesh can be ineligible for visible GPU caching (its MAT cel is
        // not resident, unsupported native lighting, etc.) yet still have
        // valid immutable geometry for the directional depth pass. In that
        // case preserve the exact native render below and append a separate
        // shadow-only GPU instance. Previously this was possible ONLY with
        // use_gpu_cache=false, leaving some characters without shadows.
        // Moving Things always need the existing sidecar. Static 3DO
        // architecture can still require a sidecar for genuinely native
        // rendering. Excess point lights no longer cause fallback.
        // Do not double-snapshot ordinary MAT/geometry warm-up fallbacks.
        if(the_config && jkgm::sun_shadow_native_sidecar_needed(
               queued,active_native_model_camera_hud,
               the_config->use_gpu_cache,the_config->enable_sun_shadows,
               active_native_shadow_dynamic,false,
               active_native_shadow_owner,active_native_model_thing_flags)) {
            size_t const prior=pending_gpu_instances.size();
            uint64_t const geo_before=gpu_native_stats.geometry_native;
            uint64_t const snapshot_before=gpu_native_stats.snapshot_native;
            uint64_t const source_before=
                gpu_native_stats.snapshot_source_rejected;
            uint64_t const face_before=
                gpu_native_stats.snapshot_face_rejected;
            uint64_t const tri_before=
                gpu_native_stats.snapshot_triangulation_rejected;
            uint64_t const lighting_before=gpu_native_stats.lighting_native;
            jkgm::queue_gpu_3do_mesh(mesh,placement,true);
            bool const captured=pending_gpu_instances.size()>prior;
            char const *shadow_failure=captured?"captured":
                gpu_native_stats.geometry_native>geo_before?"geometry_mode":
                gpu_native_stats.snapshot_source_rejected>source_before
                    ?"source_unreadable":
                gpu_native_stats.snapshot_face_rejected>face_before
                    ?"snapshot_face":
                gpu_native_stats.snapshot_triangulation_rejected>tri_before
                    ?"triangulation":
                gpu_native_stats.snapshot_native>snapshot_before
                    ?"snapshot_other":
                gpu_native_stats.lighting_native>lighting_before
                    ?"camera_or_lighting":"other_early_exit";
            if(profiling && the_config->profile_renderer_verbose &&
               gpu_frame_serial%120U==0U) {
                static thread_local uint64_t sample_frame=0;
                static thread_local unsigned sample_logged=0;
                if(sample_frame!=gpu_frame_serial) {
                    sample_frame=gpu_frame_serial;
                    sample_logged=0;
                }
                if(sample_logged<12U &&
                   gpu_span_readable(mesh,sizeof(native_mesh))) {
                    native_mesh m{};
                    std::memcpy(&m,mesh,sizeof(m));
                    auto const name_end=std::find(
                        m.name,m.name+sizeof(m.name),'\0');
                    std::string const name(m.name,name_end);
                    LOG_INFO("SUN native fallback sidecar mesh=",name,
                             " owner=",active_native_shadow_owner,
                                                          " captured=",captured?1:0,
                             " reason=",shadow_failure,
                             " vertices=",m.num_vertices,
                             " faces=",m.num_faces);
                    ++sample_logged;
                }
            }
        }
        if(!queued && active_native_model_camera_hud &&
           gpu_span_readable(mesh,sizeof(native_mesh))) {
            // Ignore empty hierarchy nodes; they were responsible for some
            // misleading "HUD fallback" warnings despite drawing no faces.
            // Only report unique drawable failures, capped per session.
            native_mesh hud_mesh{};
            std::memcpy(&hud_mesh,mesh,sizeof(hud_mesh));
            if(hud_mesh.num_faces>0 && hud_mesh.num_vertices>0) {
                static std::unordered_set<std::string> logged;
                auto const end=std::find(hud_mesh.name,
                                         hud_mesh.name+sizeof(hud_mesh.name),'\0');
                std::string const name(hud_mesh.name,end);
                std::string const reason=gpu_last_camera_hud_failure.empty()
                    ? "unspecified_early_exit" : gpu_last_camera_hud_failure;
                std::string const key=name+"|"+reason;
                if(logged.size()<16U && logged.insert(key).second)
                    LOG_WARNING("Camera Thing HUD 3DO native fallback ",
                                gpu_3do_source_detail(hud_mesh),
                                " reason=",reason,
                                " geo=",hud_mesh.geometry_mode,
                                " light=",hud_mesh.lighting_mode,
                                " verts=",hud_mesh.num_vertices,
                                " faces=",hud_mesh.num_faces,
                                " uv=",hud_mesh.num_uvs,
                                " (cannot bypass postFX while native)");
            }
        }
        if(profiling)
            native_totals.mesh_queue_ns+=elapsed_native_ns(queue_begin);
        if(!queued) {
            std::string invalid_first_vertex;
            if(native_fallback_bad_first_vertex(mesh,invalid_first_vertex)) {
                // An invalid face cannot be rendered by native JK either.
                // Rate-limit repeated COG/animation failures, but record
                // enough identity to locate the damaged 3DO or GeoSet.
                static std::unordered_set<std::string> reported;
                if(reported.size()<32U &&
                   reported.insert(invalid_first_vertex).second)
                    LOG_WARNING("Native rdModel3_DrawMesh fallback skipped "
                                "corrupt face index: ",invalid_first_vertex);
            } else {
                auto const fallback_begin=profiling
                    ?std::chrono::steady_clock::now()
                    :std::chrono::steady_clock::time_point{};
                RealNativeMesh(mesh,placement);
                // Native fallback can touch the same engine globals.
                if(active_model_mesh_state)*active_model_mesh_state={};
                if(profiling) {
                    native_totals.mesh_native_ns+=
                        elapsed_native_ns(fallback_begin);
                    ++native_totals.mesh_native_calls;
                }
            }
        }
        else {
            // First side effect of rdModel3_DrawMesh, normally set at 0x446371.
            *reinterpret_cast<void **>(0x0073C1E8U)=mesh;
            if(profiling)++native_totals.mesh_gpu_calls;
        }
        if(profiling) {
            native_totals.mesh_ns+=elapsed_native_ns(start);
            ++native_totals.mesh_calls;
        }
    }
    int __cdecl HookedNativeFace(void *face, int lightFlags)
    {
        auto const start = std::chrono::steady_clock::now();
        int const result = RealNativeFace(face, lightFlags);
        native_totals.face_ns += elapsed_native_ns(start);
        ++native_totals.face_calls;
        if(result != 0) ++native_totals.face_emitted;
        return result;
    }
    bool attach_native_3do_hooks(bool profiling)
    {
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)) != 0x00400000U ||
           std::memcmp(reinterpret_cast<void const *>(native_model_addr),
                       native_model_bytes, sizeof(native_model_bytes)) != 0 ||
           std::memcmp(reinterpret_cast<void const *>(native_mesh_addr),
                       native_mesh_bytes, sizeof(native_mesh_bytes)) != 0 ||
           std::memcmp(reinterpret_cast<void const *>(native_face_addr),
                       native_face_bytes, sizeof(native_face_bytes)) != 0) {
            LOG_WARNING("Native 3DO mesh hook skipped: unrecognized executable");
            return false;
        }
        LONG error = DetourTransactionBegin();
        if(error != NO_ERROR) return false;
        error = DetourUpdateThread(GetCurrentThread());
        // Always attach the parent rdThing hook alongside the mesh hook.
        // Camera-type HUD classification is a rendering contract, not an
        // optional side effect of profiling, decals or shadows.
        if(error == NO_ERROR)
            error = DetourAttach(&(PVOID &)RealNativeModel, HookedNativeModel);
        if(error == NO_ERROR)
            error = DetourAttach(&(PVOID &)RealNativeMesh, HookedNativeMesh);
        if(error == NO_ERROR && profiling)
            error = DetourAttach(&(PVOID &)RealNativeFace, HookedNativeFace);
        if(error != NO_ERROR) {
            DetourTransactionAbort();
            LOG_WARNING("Native 3DO mesh hook attach failed: ", error);
            return false;
        }
        error = DetourTransactionCommit();
        if(error != NO_ERROR) {
            LOG_WARNING("Native 3DO mesh hook commit failed: ", error);
            return false;
        }
        LOG_INFO("Native 3DO mesh interception attached; profiling=", profiling);
        LOG_INFO("ARTICULATED_3DO config enabled=",the_config->experimental_articulated_3do,
                 " fast_queue=",the_config->experimental_articulated_3do_fast_queue,
                 " whole_model=",the_config->experimental_articulated_3do_whole_model,
                 " direct=",the_config->experimental_articulated_3do_direct,
                 " local_pose=",the_config->experimental_articulated_3do_local_pose,
                 " mutation_audit=",the_config->experimental_articulated_3do_mutation_audit,
                 " cached_pose=",the_config->experimental_articulated_3do_cached_pose,
                 " frozen_verify_only=",the_config->experimental_articulated_3do_cached_pose_verify,
                 " cached_pose_verify=",the_config->experimental_articulated_3do_cached_pose_verify,
                 " animation_fps_limit=",animation_fps_limit(),
                 " animation_early_submit=",the_config->experimental_3do_animation_early_submit,
                 " profile=",the_config->profile_articulated_3do,
                 " whole_owner_needed=",the_config->use_gpu_cache &&
                     the_config->experimental_articulated_3do &&
                     the_config->experimental_articulated_3do_whole_model,
                 " NOTE=requested_switches;owner_independent_of_occlusion");
        LOG_INFO("GPU 3DO instance layout inline_lights=",jkgm::gpu_3do_inline_light_storage?1:0,
                 " instance_bytes=",sizeof(jkgm::gpu_3do_instance),
                 " light_record_bytes=",sizeof(jkgm::gpu_3do_light),
                 " light_storage_bytes=",sizeof(decltype(jkgm::gpu_3do_instance::lights)),
                 " max_lights=",jkgm::gpu_3do_max_lights,
                 " sprite_proxy_bytes=",sizeof(jkgm::gpu_3do_sprite_proxy_state),
                 " decal_receiver_bytes=",sizeof(jkgm::gpu_3do_decal_receiver_state));
        return true;
    }
    void detach_native_3do_hooks()
    {
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        if(the_config->profile_renderer)
            DetourDetach(&(PVOID &)RealNativeFace, HookedNativeFace);
        DetourDetach(&(PVOID &)RealNativeMesh, HookedNativeMesh);
        DetourDetach(&(PVOID &)RealNativeModel, HookedNativeModel);
        DetourTransactionCommit();
    }
} // namespace


// Bound shadow-only mesh snapshots to light-local geometry rather than
// copying every native Thing in the level. This AABB/sphere check is
// deliberately conservative; the renderer performs per-group culling later.
// Cached once per native render frame to avoid walking COG Things per mesh.
namespace {
bool native_mesh_overlaps_shadow_light(native_mesh const &mesh,
                                       void const *matrix)
{
    if(!the_config)return false;
    // Sun shadows cover the whole loaded world, so conservatively retain
    // every native model snapshot when that pass is enabled. The renderer
    // then clips each group to the directional map's bounds.
    if(the_config->enable_sun_shadows)return true;
    if(!the_config->enable_spotlights ||
       !the_config->enable_spotlight_shadows)
        return false;
    static uint64_t cached_frame=std::numeric_limits<uint64_t>::max();
    static std::vector<jkgm::spotlight_instance> lights;
    if(cached_frame!=gpu_frame_serial) {
        cached_frame=gpu_frame_serial;
        lights=jkgm::collect_spotlights_for_frame();
    }
    if(lights.empty())return false;
    if(!gpu_span_readable(matrix,12*sizeof(float)))return false;
    float m[12]{};
    std::memcpy(m,matrix,sizeof(m));
    for(float value:m)if(!std::isfinite(value))return false;
    float scale=1.0f;
    for(int i=0;i<9;i+=3)
        scale=std::max(scale,std::sqrt(m[i]*m[i]+m[i+1]*m[i+1]+m[i+2]*m[i+2]));
    float const radius=std::max(0.1f,mesh.radius*scale+0.5f);
    for(auto const &light:lights) {
        if(!(light.range>0.0f && light.width>0.0f &&
             light.height>0.0f))continue;
        bool overlap=true;
        for(int axis=0;axis<3;++axis) {
            float const far_point=light.origin[axis]+
                                  light.forward[axis]*light.range;
            float const extent=std::fabs(light.right[axis])*light.width*0.5f+
                               std::fabs(light.up[axis])*light.height*0.5f;
            float const lo=std::min(light.origin[axis],far_point-extent)-radius;
            float const hi=std::max(light.origin[axis],far_point+extent)+radius;
            if(m[9+axis]<lo || m[9+axis]>hi) {
                overlap=false;break;
            }
        }
        if(overlap)return true;
    }
    return false;
}

// Shared metadata/lighting assembly for an ordinary mesh or a compact model.
bool assemble_gpu_3do_instance(jkgm::gpu_3do_instance &inst,native_mesh const &m,
                               void const *matrix,int32_t current_geo_mode,
                               bool shadow_only,bool casts_sun_shadows,
                               bool shared_world_lights)
{
    // Copied once per owning Thing in rdModel3_Draw, not per mesh callback.
    inst.thing_opacity=active_native_thing_opacity.opacity;
    inst.thing_dither=active_native_thing_opacity.dither;
    inst.shadow_only=shadow_only;
    inst.effective_geometry_mode=static_cast<uint32_t>(
        jkgm::gpu_3do_effective_geo_mode(current_geo_mode,m.geometry_mode));
    inst.camera_hud=active_native_model_camera_hud;
    inst.camera_hud_world_depth=jkgm::camera_hud_uses_world_depth(
        inst.camera_hud,active_native_model_thing_flags);
    inst.skybox_vertex_lighting=jkgm::thing_uses_skybox_vertex_lights(
        active_native_model_thing_flags,inst.camera_hud);
    inst.ghost_thing=active_native_model_ghost;
    inst.casts_sun_shadows=casts_sun_shadows && !inst.ghost_thing;
    // Receiving sunlight/SSAO is distinct from writing shadow depth.
    // SithThing flag 0x20 and Camera HUDs remain light-exempt.
    inst.world_lighting_exempt=!casts_sun_shadows;
    inst.shadow_owner=active_native_shadow_owner;
    inst.owning_thing_lod_bias=active_native_lod_bias;
    inst.impostor_owner_eligible=active_native_impostor_owner;
    inst.spotlight_shadow_family=active_native_spotlight_family;
    inst.dynamic_sun_caster=active_native_shadow_dynamic;
    // Snapshot ONCE from rdModel3_Draw; every hierarchy node inherits
    // identical Thing radius/center even if animated node matrices differ.
    inst.owning_thing_world_position=active_native_model_world_position;
    inst.owning_thing_world_position_valid=
        active_native_model_world_position_valid;
    inst.owning_thing_lod_radius=active_native_model_lod_radius;
    inst.owning_thing_lod_radius_valid=active_native_model_lod_radius_valid;
    // Depth-only casters need no native MAT residency, point lights,
    // colormap or per-Thing lighting cap. Preserve the native render call.
    std::memcpy(inst.transform.data(),matrix,sizeof(float)*12);
    for(float v:inst.transform)if(!std::isfinite(v))return false;
    if(!shadow_only && !inst.camera_hud) {
        // Skybox ThingFlag 0x20 retains its authored JK lighting, but
        // never inherits the owning sector's CMP/sector color effects.
        // Keep the instance's neutral colormap/tint/sector defaults.
        if(!inst.skybox_vertex_lighting) {
            inst.colormap_tint=active_model_mesh_state &&
                active_model_mesh_state->share_direct_lighting
                ?active_model_mesh_state->colormap.get(read_gpu_3do_colormap_tint)
                :read_gpu_3do_colormap_tint();
            inst.sector_tint=active_native_model_sector_tint;
            inst.sector_tint_valid=active_native_model_sector_tint_valid;
            inst.owning_sector_id=active_native_model_sector_id;
            inst.owning_sector_valid=active_native_model_sector_id_valid;
        }
        // curLightingMode (rdModel3_Draw's effective Thing/global cap):
        // the verified rdModel3 global block is +0x48 from original JK.
        // This is sampled per instance because COG can change it each frame.
        constexpr uintptr_t effective_light_mode_addr=0x0073C218U;
        auto const light_mode=jkgm::native_draw_read(active_model_mesh_state,
            &native_model_mesh_state::light_mode,[&]() -> std::optional<int32_t> {
                if(!gpu_span_readable(reinterpret_cast<void const *>(effective_light_mode_addr),4))
                    return std::nullopt;
                int32_t value=0;
                std::memcpy(&value,reinterpret_cast<void const *>(effective_light_mode_addr),4);
                return value;
            });
        if(!light_mode)return false;
        int32_t const lighting_cap=*light_mode;
        if(lighting_cap<0) {
            if(the_config->profile_renderer) ++gpu_native_stats.lighting_native;
            gpu_log_fallback(m,"unsupported_thing_lighting_mode");
            return false;
        }
        inst.effective_light_mode=
            static_cast<float>(std::min(lighting_cap,3));
        if(!snapshot_gpu_3do_lighting(m,inst.transform.data(),inst,shared_world_lights)) {
            if(the_config->profile_renderer) ++gpu_native_stats.lighting_native;
            gpu_log_fallback(m,"unsupported_dynamic_lighting_or_light_count");
            return false;
        }
    }
    return true;
}
bool submit_gpu_3do_instance(void const *mesh,native_mesh const &m,
                             void const *matrix,int32_t current_geo_mode,
                             bool shadow_only,bool casts_sun_shadows,
                             uint64_t id,uint64_t source_signature,
                             std::shared_ptr<jkgm::gpu_3do_geometry const> const &geometry)
{
    jkgm::gpu_3do_instance inst;
    inst.id=id;
    inst.geometry=geometry;
    if(!assemble_gpu_3do_instance(inst,m,matrix,current_geo_mode,shadow_only,casts_sun_shadows))
        return false;
    // Register identity only for a successfully enqueued visible mesh;
    // native fallback/invalid lighting must not consume node occurrences.
    if(!shadow_only && active_native_decal_receiver &&
       active_native_shadow_owner && active_native_decal_model) {
        jkgm::gpu_3do_decal_receiver_state receiver{};
        receiver.decal_receiver_thing=active_native_shadow_owner;
        receiver.decal_receiver_model=active_native_decal_model;
        receiver.decal_receiver_mesh=reinterpret_cast<uintptr_t>(mesh);
        receiver.decal_receiver_geoset=native_draw_decal_geoset();
        receiver.decal_receiver_revision=source_signature;
        receiver.decal_receiver_occurrence=++moving_mesh_occurrences[
            {active_native_shadow_owner,reinterpret_cast<uintptr_t>(mesh)}];
        inst.decal_receiver=std::make_shared<jkgm::gpu_3do_decal_receiver_state const>(receiver);
    }
    if(!shadow_only && !inst.camera_hud &&
       the_config->profile_renderer &&
       inst.nonrigid_light_transform)
        ++gpu_native_stats.nonrigid_lit_cached;
    if(the_config->profile_renderer) {
        if(inst.num_lights)++gpu_native_stats.lit_instances;
        gpu_native_stats.selected_light_records+=inst.num_lights;
    }
    pending_gpu_instances.emplace_back(std::move(inst));
    if(the_config->profile_renderer) ++gpu_native_stats.queued;
    return !shadow_only;
}
}

bool jkgm::queue_gpu_3do_mesh(void const *mesh,void const *matrix,
                              bool force_shadow_only)
{
    if(active_native_model_camera_hud)
        gpu_last_camera_hud_failure.clear();
    // The exact RGB/smooth-normal JK patch has an additional float3*
    // at rdMesh+0x6c, beyond the original 0x58-byte layout. Its loader
    // at 0x9001c0 explicitly zeroes that field before allocating 12 bytes
    // per source vertex (initially white). Verify the patch once.
    static bool const has_rgb_mesh_extension=[] {
        constexpr uintptr_t code=0x009001C0U;
        constexpr uint8_t init_bytes[]={0xc7,0x43,0x6c,0,0,0,0};
        return gpu_span_readable(reinterpret_cast<void const *>(code),
                                 sizeof(init_bytes)) &&
               std::memcmp(reinterpret_cast<void const *>(code),init_bytes,
                           sizeof(init_bytes))==0;
    }();
    if(force_shadow_only && active_native_model_camera_hud)
        return false; // HUD meshes may never be depth-only sun casters.
    bool const shadow_enabled=the_config &&
        ((the_config->enable_spotlights && the_config->enable_spotlight_shadows) ||
         the_config->enable_sun_shadows);
    // Camera-HUD Things cannot enter the shadow atlases. Respect the
    // global cache switch and the independent diagnostic HUD bypass switch:
    // when disabled they render through native JK (and receive postFX).
    if(active_native_model_camera_hud &&
       (!the_config || !the_config->use_gpu_cache ||
        !the_config->enable_gpu_camera_hud)) {
        gpu_last_camera_hud_failure="native_HUD_renderer_selected";
        return false;
    }
    bool const shadow_only=!active_native_model_camera_hud &&
        the_config && shadow_enabled &&
        (force_shadow_only || !the_config->use_gpu_cache);
    bool const casts_sun_shadows=!active_native_model_camera_hud &&
        jkgm::thing_casts_sun_shadows(active_native_model_thing_flags);
    // Excluded/invisible Things never enter either shadow map; they still
    // render normally through JK or the visible GPU 3DO path.
    if(shadow_only && (!casts_sun_shadows || active_native_model_ghost))return false;
    if(!the_config || (!the_config->use_gpu_cache && !shadow_only) ||
       !mesh || !matrix || pending_gpu_expanded_count()>=16384 ||
       // Single VirtualQuery per candidate, including the optional RGB
       // field; thousands of calls happen on busy scenes.
       !gpu_span_readable(mesh,has_rgb_mesh_extension?0x70U:sizeof(native_mesh)) ||
       !gpu_span_readable(matrix,sizeof(float)*12)) {
        if(active_native_model_camera_hud)
            gpu_last_camera_hud_failure="mesh_or_placement_not_readable";
        return false;
    }
    native_mesh m{};
    std::memcpy(&m,mesh,sizeof(m));
    // Empty 3DO hierarchy nodes still reach the native mesh callback,
    // but the GPU path cannot submit a draw for them. Count them explicitly
    // to distinguish engine traversal overhead from OpenGL draw calls.
    if(m.num_vertices<=0 || m.num_faces<=0) {
        if(the_config->profile_renderer)
            ++gpu_native_stats.empty_mesh_native;
        // JK has no faces or positions to draw for an empty hierarchy node.
        // Avoid revalidating it as broken geometry on every frame.
        return !shadow_only;
    }
    float const *vertex_rgb=nullptr;
    if(has_rgb_mesh_extension) {
        auto const *bytes=static_cast<uint8_t const *>(mesh);
        std::memcpy(&vertex_rgb,bytes+0x6cU,sizeof(vertex_rgb));
    }
    // Native JK caps GeoMode at 4. In hardware mode 0..2 draw nothing;
    // only filled modes 3/4 need a cached GPU draw.
    if(the_config->profile_renderer) ++gpu_native_stats.attempted;
    // rdModel3_Draw at 0x44612c-0x446144 stores the *effective* Thing/
    // global GeoMode in this JK23-specific native global before it visits
    // any hierarchy meshes. Our hook otherwise ignores COG GeoMode changes.
    constexpr uintptr_t effective_geo_mode=0x0073A5D8U;
    auto const geo_mode=jkgm::native_draw_read(active_model_mesh_state,
        &native_model_mesh_state::geo_mode,[&]() -> std::optional<int32_t> {
            if(!gpu_span_readable(reinterpret_cast<void const *>(effective_geo_mode),
                                  sizeof(int32_t)))return std::nullopt;
            int32_t value=0;
            std::memcpy(&value,reinterpret_cast<void const *>(effective_geo_mode),4);
            return value;
        });
    if(!geo_mode) {
        if(active_native_model_camera_hud)
            gpu_last_camera_hud_failure="effective_geo_mode_unavailable";
        return false;
    }
    int32_t const current_geo_mode=*geo_mode;
    if(!jkgm::gpu_3do_supports_geo_mode(
           current_geo_mode,m.geometry_mode)) {
        if(the_config->profile_renderer) {
            ++gpu_native_stats.geometry_native;
            if(current_geo_mode<0)
                ++gpu_native_stats.geo_thing_not_full;
            else ++gpu_native_stats.geo_mesh_not_full;
        }
        gpu_log_fallback(m,"geometry_mode_unsupported");
        return false; // Unsupported mode: keep the native path.
    }
    // These modes are valid but do not draw in JK's hardware renderer.
    // Swapping modes with COG will be reflected on the next visible call.
    if(!jkgm::gpu_3do_geo_mode_draws_filled(
           current_geo_mode,m.geometry_mode))
        return !shadow_only;
    auto const camera=jkgm::native_draw_read(active_model_mesh_state,
        &native_model_mesh_state::camera,[] {
            if(the_config->profile_renderer)++native_totals.mesh_camera_reads;
            return jkgm::read_active_render_camera();
        });
    if(!camera.valid) {
        if(the_config->profile_renderer) ++gpu_native_stats.lighting_native;
        gpu_log_fallback(m,"camera_unavailable");
        return false;
    }
    // In shadow-only mode JK must still draw the model normally. Outside
    // camera view, only keep a mesh if it can intersect a current spotlight;
    // this also permits off-camera objects to cast shadows.
    bool const near_shadow=shadow_enabled &&
        native_mesh_overlaps_shadow_light(m,matrix);
    if(shadow_only && !near_shadow)return false;
    if(gpu_mesh_outside_native_frustum(m,matrix,camera) &&
       !near_shadow) {
        if(active_model_mesh_state && ((the_config->experimental_impostors &&
           the_config->impostor_whole_model) || the_config->experimental_baked_3do))
            active_model_mesh_state->impostor_incomplete=true;
        if(the_config->profile_renderer) ++gpu_native_stats.culled;
        return !shadow_only;
    }
    auto it=gpu_mesh_cache.find(mesh);
    if(it!=gpu_mesh_cache.end()) {
        it->second.last_used_frame=gpu_frame_serial;
        if(the_config->profile_renderer)++gpu_native_stats.cache_hits;
    } else if(the_config->profile_renderer)
        ++gpu_native_stats.cache_misses;
    bool snapshot_attempted_this_call=false;
    // Read immutable-looking header fields on each instance, but hash all
    // underlying vertex/UV/face content only when the mutation epoch changes
    // (or once per frame when native mutation tracking is unavailable).
    bool const header_unchanged=it!=gpu_mesh_cache.end() &&
        it->second.vertices==m.vertices && it->second.faces==m.faces &&
        it->second.rgb==vertex_rgb && it->second.uvs==m.uvs &&
        it->second.normals==m.normals &&
        it->second.vertex_lights==m.vertex_lights &&
        it->second.num_vertices==m.num_vertices &&
        it->second.num_faces==m.num_faces &&
        it->second.num_uvs==m.num_uvs &&
        it->second.lighting_mode==m.lighting_mode;
    bool const revision_fastpath=mesh_revision::active();
    uint64_t const current_generation=mesh_revision::source_current(uintptr_t(m.faces));
    uint64_t const material_generation=mesh_revision::material_current(uintptr_t(m.faces));
    bool const dirty_full_source=revision_fastpath && header_unchanged &&
        it->second.source_checked_generation!=current_generation;
    bool should_hash=!header_unchanged ||
        (revision_fastpath
          ? dirty_full_source
          : it->second.source_checked_frame!=gpu_frame_serial);
    bool material_changed=false;
    if(!should_hash && revision_fastpath &&
       it->second.material_checked_generation!=material_generation) {
        material_changed=gpu_mesh_lazy_material_changed(
            m,it->second,material_generation);
        if(material_changed)should_hash=true;
    }
    if(should_hash) {
        gpu_mesh_hash_reason(it!=gpu_mesh_cache.end(),header_unchanged,
                             revision_fastpath,
                             it!=gpu_mesh_cache.end()
                                 ?it->second.source_checked_generation:0U,
                             current_generation,material_changed);
        bool const profiling=the_config->profile_renderer;
        auto const start=profiling ? std::chrono::steady_clock::now()
                                   : std::chrono::steady_clock::time_point{};
        uint64_t signature=0,material_signature=0;
        char const *source_failure=nullptr;
        bool const readable=
            (!dirty_full_source ||
             gpu_mesh_dirty_source_readable(m,vertex_rgb)) &&
            gpu_mesh_source_signature(
                m,vertex_rgb,signature,&source_failure,&material_signature);
        if(!readable && !source_failure)
            source_failure="unreadable_changed_mesh_source";
        if(profiling) {
            ++gpu_native_stats.source_checks;
            gpu_native_stats.source_ns+=elapsed_native_ns(start);
        }
        if(!readable) {
            if(profiling) {
                ++gpu_native_stats.snapshot_native;
                ++gpu_native_stats.snapshot_source_rejected;
            }
            gpu_log_fallback(m,source_failure ?
                std::string("invalid_mesh_source_memory/")+source_failure :
                "invalid_mesh_source_memory");
            return false;
        }
                if(!header_unchanged || it->second.source_signature!=signature) {
            char const *failure="unknown_snapshot_error";
            std::string failure_detail;
            snapshot_attempted_this_call=true;
            uint64_t payload_id=0;
             auto geom=acquire_shared_mesh_payload(m,vertex_rgb,payload_id,&failure,&failure_detail);
            // SetModelMesh may replace this SAME native mesh thousands
            // of times. Only a NEW cache key can increase cache size;
            // replacing an entry must not trigger an O(cache-size) trim.
            if(it==gpu_mesh_cache.end())gpu_mesh_cache_make_room();
            if(profiling && header_unchanged)
                ++gpu_native_stats.source_invalidations;
            cached_gpu_mesh updated{};
            updated.vertices=m.vertices;
            updated.faces=m.faces;
            updated.rgb=vertex_rgb;
            updated.uvs=m.uvs;
            updated.normals=m.normals;
            updated.vertex_lights=m.vertex_lights;
            updated.num_vertices=m.num_vertices;
            updated.num_faces=m.num_faces;
            updated.num_uvs=m.num_uvs;
            updated.lighting_mode=m.lighting_mode;
            updated.source_signature=signature;
            updated.material_signature=material_signature;
            updated.source_checked_frame=gpu_frame_serial;
            updated.source_checked_generation=current_generation;
            updated.material_checked_generation=material_generation;
            updated.last_used_frame=gpu_frame_serial;
            if(geom) {
                if(geom->self_intersecting_faces_skipped>0) {
                    // Log once per authored model/mesh, not once per frame
                    // or Thing instance; retain the other valid faces.
                    static std::unordered_set<std::string> warned;
                    auto const key=std::to_string(active_native_model_ptr)+
                        "|" + std::to_string(m.mesh_index);
                    if(warned.size()<80U && warned.insert(key).second)
                        LOG_WARNING("GPU 3DO self-intersecting face omitted ",
                                    gpu_3do_source_detail(m),
                                    " first_face=",geom->first_self_intersecting_face,
                                    " omitted_faces=",geom->self_intersecting_faces_skipped,
                                    " retained_groups=",geom->groups.size(),
                                    " reason=self_intersecting_outline");
                }
                updated.id=payload_id;
                updated.geometry=std::move(geom);
                if(profiling) ++gpu_native_stats.snapshots;
            }
            else {
                // Avoid repeating expensive failed triangulation/validation
                // on every Thing instance and every subsequent frame.
                updated.snapshot_failure=failure;
                updated.snapshot_failure_detail=std::move(failure_detail);
                gpu_log_fallback(m,failure);
            }
            gpu_mesh_cache[mesh]=std::move(updated);
            gpu_mesh_cache_inserted();
            it=gpu_mesh_cache.find(mesh);
        }
        else {
            it->second.source_checked_frame=gpu_frame_serial;
            it->second.source_checked_generation=current_generation;
            it->second.material_checked_generation=material_generation;
        }
    }
    if(!it->second.geometry) {
        if(the_config->profile_renderer) {
            ++gpu_native_stats.snapshot_native;
            if(!snapshot_attempted_this_call)
                ++gpu_native_stats.failed_snapshot_reuses;
            char const *reason=it->second.snapshot_failure;
            if(reason && std::strcmp(reason,"non_simple_or_degenerate_face")==0)
                ++gpu_native_stats.snapshot_triangulation_rejected;
            else if(reason && (
                    std::strcmp(reason,"invalid_face_mode_or_face_indices")==0 ||
                    std::strcmp(reason,"textured_face_missing_uv")==0 ||
                    std::strcmp(reason,"invalid_mesh_or_face_light_mode")==0 ||
                    std::strcmp(reason,"missing_gouraud_normals_or_lights")==0 ||
                    std::strcmp(reason,"invalid_anchor_index")==0 ||
                    std::strcmp(reason,"invalid_position_index")==0 ||
                    std::strcmp(reason,"invalid_uv_index")==0))
                ++gpu_native_stats.snapshot_face_rejected;
            else ++gpu_native_stats.snapshot_other_rejected;
        }
        gpu_log_fallback(m,it->second.snapshot_failure ?
                         it->second.snapshot_failure : "unknown_snapshot_error");
        if(the_config->profile_renderer &&
           (gpu_frame_serial%120U)==0U &&
           !it->second.snapshot_failure_detail.empty()) {
            static uint64_t sampled_frame=0;
            static unsigned sampled_count=0;
            if(sampled_frame!=gpu_frame_serial) {
                sampled_frame=gpu_frame_serial;
                sampled_count=0;
            }
            if(sampled_count++<4U) {
                auto const end=std::find(m.name,m.name+sizeof(m.name),'\0');
                LOG_INFO("GPU 3DO triangulation detail ",
                         gpu_3do_source_detail(m)," ",
                         it->second.snapshot_failure_detail);
            }
        }
        return false;
    }
    // Report tolerated zero-area faces with full source/mesh identity.
    // Sampling occurs at submission, not snapshot creation, so it also
    // covers meshes cached long before the 120-frame diagnostic window.
    if(the_config->profile_renderer && (gpu_frame_serial%120U)==0U &&
       it->second.geometry->zero_area_faces_skipped>0) {
        static uint64_t frame=0;
        static unsigned count=0;
        if(frame!=gpu_frame_serial) { frame=gpu_frame_serial; count=0; }
        if(count++<8U)
            LOG_INFO("GPU 3DO zero-area faces omitted ",
                     gpu_3do_source_detail(m),
                     " count=",it->second.geometry->zero_area_faces_skipped,
                     " first_face=",it->second.geometry->first_zero_area_face);
    }
    if(the_config->profile_renderer &&
       (gpu_frame_serial%120U)==0U &&
       (it->second.geometry->repaired_zero_normals ||
        it->second.geometry->trimmed_repeated_prefix_faces)) {
        static uint64_t repair_frame=0;
        static std::unordered_set<uint64_t> reported;
        if(repair_frame!=gpu_frame_serial) {
            repair_frame=gpu_frame_serial;
            reported.clear();
        }
        if(reported.size()<8U&&reported.insert(it->second.id).second)
            LOG_INFO("GPU 3DO repaired authored faces ",
                     gpu_3do_source_detail(m),
                     " missing_normals=",it->second.geometry->repaired_zero_normals,
                     " repeated_closing_prefixes=",
                     it->second.geometry->trimmed_repeated_prefix_faces);
    }
    // Models with no filled-area faces need no GL buffers or MATs.
    if(it->second.geometry->groups.empty()) return !shadow_only;
    // If a cel has never been encountered, let JK handle this call to warm
    // its native material cache. We can switch to GPU rendering next frame.
    // Many instances share this mesh. Check MAT handles once per mesh per
    // frame, refreshing next frame so animated cels still get a warm-up.
    bool const solid_thing=
        jkgm::gpu_3do_effective_geo_mode(current_geo_mode,m.geometry_mode)==3;
    // A shared mesh can be solid for one Thing and textured for another.
    // Do not reuse texture residency checks for a solid-color instance.
    if(!shadow_only && solid_thing &&
       !gpu_mesh_materials_ready(*it->second.geometry,true)) {
        if(the_config->profile_renderer)++gpu_native_stats.material_native;
        gpu_log_fallback(m,"solid_MAT_palette_metadata_unavailable");
        return false;
    }
    auto const upload_generation=
        native_mat_upload_generation.load(std::memory_order_relaxed);
    if(!shadow_only && !solid_thing &&
       jkgm::gpu_mat_mesh_needs_recheck(
           it->second.ready_checked_frame,
           it->second.ready_checked_generation,
           gpu_frame_serial,upload_generation)) {
        bool const profiling=the_config->profile_renderer;
        auto const start=profiling ? std::chrono::steady_clock::now()
                                   : std::chrono::steady_clock::time_point{};
        if(profiling) {
            ++gpu_native_stats.ready_checks;
            gpu_native_stats.ready_material_refs+=
                it->second.geometry->material_refs.size();
        }
        it->second.ready_for_frame=gpu_mesh_materials_ready(*it->second.geometry);
        if(profiling) gpu_native_stats.ready_ns+=elapsed_native_ns(start);
        it->second.ready_checked_frame=gpu_frame_serial;
        it->second.ready_checked_generation=upload_generation;
    }
    if(!shadow_only && !solid_thing && !it->second.ready_for_frame) {
        if(the_config->profile_renderer) ++gpu_native_stats.material_native;
        gpu_log_fallback(m,"native_MAT_cel_not_yet_resident");
        // Report the FIRST concrete problematic MAT, never just the mesh
        // name. Safe read-only diagnostics; do not invoke native uploader.
        if(the_config->profile_renderer && (gpu_frame_serial%120U)==0U) {
            static uint64_t detail_frame=0;
            static std::unordered_set<std::string> detail_names;
            if(detail_frame!=gpu_frame_serial) {
                detail_frame=gpu_frame_serial;
                detail_names.clear();
            }
            std::string const identity=gpu_3do_source_detail(m);
            if(detail_names.size()<12U &&
               detail_names.insert(identity).second) {
                std::string reason;
                bool const ready=gpu_mesh_materials_ready(
                    *it->second.geometry,false,&reason);
                LOG_INFO("GPU 3DO MAT readiness ",identity,
                         " ready_on_retry=",ready?1:0,
                         " detail=",reason);
            }
        }
        return false;
    }
    return submit_gpu_3do_instance(mesh,m,matrix,current_geo_mode,
        shadow_only,casts_sun_shadows,it->second.id,it->second.source_signature,
        it->second.geometry);
}
// Read-only offscreen 3DO geometry acquisition, completely independent of
// native rdModel3_Draw traversal and the main camera's portal visibility.
namespace {
    // Bounded profile-only aggregation; no model filename participates in
    // admission or proof identity. Print the highest rejection counts first.
    struct reflection_baked_model_profile {
        std::array<char,33> name{};
        uint64_t attempts=0,reject_memo_hits=0;
        std::array<uint64_t,size_t(jkgm::reflection_baked_outcome::count)> outcomes{};
        uint64_t hits() const {
            using r=jkgm::reflection_baked_outcome;
            return outcomes[size_t(r::hit_single)]+outcomes[size_t(r::hit_merged)];
        }
    };
    std::unordered_map<uint32_t,reflection_baked_model_profile> reflection_baked_model_profiles;
    uint64_t reflection_baked_profile_overflow=0;

    void record_reflection_baked_model(uint32_t model,jkgm::reflection_baked_outcome outcome,
                                       bool reject_memo_hit) {
        auto it=reflection_baked_model_profiles.find(model);
        if(it==reflection_baked_model_profiles.end()) {
            if(reflection_baked_model_profiles.size()>=512U) {
                ++reflection_baked_profile_overflow;return;
            }
            it=reflection_baked_model_profiles.emplace(model,reflection_baked_model_profile{}).first;
            auto &name=it->second.name;
            if(!direct_model_read(model,name.data(),32U))name.fill(0);
            for(size_t k=0;k<32U && name[k];++k) {
                auto const ch=static_cast<unsigned char>(name[k]);
                if(ch<32U || ch>126U) {name.fill(0);break;}
            }
        }
        auto &entry=it->second;
        ++entry.attempts;
        ++entry.outcomes[size_t(outcome)];
        if(reject_memo_hit)++entry.reject_memo_hits;
    }

    void report_reflection_baked_models() {
        if(reflection_baked_model_profiles.empty() && !reflection_baked_profile_overflow)return;
        using r=jkgm::reflection_baked_outcome;
        using entry=std::pair<uint32_t,reflection_baked_model_profile const *>;
        std::vector<entry> order;
        order.reserve(reflection_baked_model_profiles.size());
        for(auto const &p:reflection_baked_model_profiles)order.emplace_back(p.first,&p.second);
        std::sort(order.begin(),order.end(),[](entry const &a,entry const &b) {
            auto const ar=a.second->attempts-a.second->hits(),br=b.second->attempts-b.second->hits();
            return ar!=br?ar>br:a.second->attempts>b.second->attempts;
        });
        size_t const reported=(std::min)(order.size(),size_t(12));
        for(size_t i=0;i<reported;++i) {
            auto const &p=*order[i].second;
            std::ostringstream reasons;
            for(size_t j=size_t(r::owner_flags);j<size_t(r::hit_single);++j)
                if(p.outcomes[j])reasons<<" "<<jkgm::reflection_baked_outcome_name(r(j))<<"="<<p.outcomes[j];
            LOG_INFO("PERF reflection_baked_model frame=",gpu_frame_serial,
                " 3do=",p.name[0]?p.name.data():"<unknown>",
                " model_ptr=",order[i].first," attempts=",p.attempts,
                " hit_single=",p.outcomes[size_t(r::hit_single)],
                " hit_merged=",p.outcomes[size_t(r::hit_merged)],
                " rejects=",p.attempts-p.hits()," reject_memo_hits=",p.reject_memo_hits,
                reasons.str());
        }
        if(order.size()>reported || reflection_baked_profile_overflow)
            LOG_INFO("PERF reflection_baked_model_summary frame=",gpu_frame_serial,
                " models=",order.size()," reported=",reported,
                " overflow_attempts=",reflection_baked_profile_overflow,
                " NOTE=top_rejection_counts;realtime_capture_window");
        reflection_baked_model_profiles.clear();reflection_baked_profile_overflow=0;
    }
}

// Independent realtime and on-demand capture acquisition.
// Each matching hierarchy pose comes from the EXISTING native joint accessor.
jkgm::planar_reflection_offscreen_gpu
jkgm::acquire_planar_reflection_offscreen_gpu(
    std::vector<planar_reflection_model_thing> const &candidates,
    size_t max_things,
    gpu_3do_native_frustum const *reflected_frustum,
    gpu_3do_matrix34 const *reflected_view,
    std::vector<gpu_3do_instance> *recycled_nodes,
    bool allow_baked,
    std::vector<gpu_3do_articulated_packet> const *main_packets)
{
    planar_reflection_offscreen_gpu out{recycled_nodes};
    out.stats.initial_node_capacity=out.nodes.capacity();
    if(!the_config || !the_config->use_gpu_cache ||
       !engine_material_debug::matches_tested_executable() ||
       max_things==0U)return out;
    bool const profiling=the_config->profile_renderer;
    using clock=std::chrono::steady_clock;
    auto const started=profiling?clock::now():clock::time_point{};
    // This memo never survives an acquisition. The native pose accessor
    // updates joint matrices only; COG and simulation do not run here.
    // Flush on tracked source/MAT/upload changes nevertheless.
    struct validated_mesh {
        uint64_t id=0;
        std::shared_ptr<gpu_3do_geometry const> geometry;
        float radius=0.0f;
        uint32_t effective_geo=0;
    };
    // cur_geo is 3 or 4, and native pointers are 32-bit aligned.
    std::unordered_map<uint64_t,validated_mesh> validated;
    struct sector_sample {
        float ambient=0.0f;
        std::array<float,3> tint{};
        bool tint_valid=false;
    };
    std::unordered_map<uint32_t,sector_sample> sectors;
    uint64_t source_epoch=mesh_revision::source_events();
    uint64_t material_epoch=mesh_revision::material_events();
    auto upload_epoch=native_mat_upload_generation.load(std::memory_order_relaxed);
    auto const read=[](uintptr_t at,void *dst,size_t bytes)->bool {
        if(!thing_node_valid_address(at,bytes) ||
           !gpu_span_readable(reinterpret_cast<void const *>(at),bytes))
            return false;
        std::memcpy(dst,reinterpret_cast<void const *>(at),bytes);
        return true;
    };
    // Reuse only topology; every Thing still reads live signatures,
    // amputations and its current animated joint pose.
    uint32_t capture_world=0U;
    bool const valid_world=engine_material_debug::read_object(
        engine_material_debug::current_world_global,capture_world);
    gpu_offscreen_model_topology.prepare(
        valid_world?capture_world:0U,mesh_revision::topology_current(),
        valid_world && mesh_revision::active(),gpu_frame_serial,mesh_revision::topology_target);
    // The animation accessor updates rdThing's cached matrices, but does
    // not submit geometry, touch the live rdCamera or change GL state.
    using node_matrix_fn=int(__cdecl *)(void *,float const *,unsigned,float *);
    auto const accessor=reinterpret_cast<node_matrix_fn>(
        jkgm_node_matrix_address);
    planar_reflection_native_node_scratch pose_scratch;
    static bool const rgb_extension=[] {
        constexpr uintptr_t code=0x009001C0U;
        constexpr uint8_t prefix[]={0xc7,0x43,0x6c,0,0,0,0};
        return gpu_span_readable(reinterpret_cast<void const *>(code),
                                 sizeof(prefix)) &&
               std::memcmp(reinterpret_cast<void const *>(code),prefix,
                           sizeof(prefix))==0;
    }();
    std::vector<planar_reflection_native_node> native_nodes;
    std::vector<gpu_3do_instance> reusable_nodes;
    // Consume immutable sources prepared by the MAIN camera, never bake
    // from a reflection. Complete same-frame Thing snapshots can share
    // their source proof and unchanged world transform after live checks.
    bool const capture_baked=allow_baked && the_config->experimental_baked_3do &&
        the_config->experimental_reflection_baked_3do &&
        !the_config->experimental_auto_3do_lod && !the_config->experimental_impostors &&
        mesh_revision::active() && mesh_revision::pose_tracking_ready() &&
        !whole_impostor_sources.empty() && validate_native_thing_node_accessor(read) &&
        !get_camera_to_mat_controls().has_requests();
    if(capture_baked)
        direct_model_topologies.prepare(mesh_revision::topology_current(),gpu_frame_serial,
                                         mesh_revision::active(),mesh_revision::topology_target);
    // Successful and deterministic negative source proofs may be shared
    // during this capture. Every Thing still checks its own live state.
    reflection_baked_source_memo<whole_impostor_source> baked_sources;
    // A source must first pass the existing independent capture proof,
    // including root coverage and nonplanar face compatibility.
    std::unordered_map<whole_impostor_source *,direct_model_identity> capture_proven_sources;
    std::unordered_set<uint32_t> baked_models;
    if(capture_baked)
        for(auto const &entry:whole_impostor_sources)
            if(entry.first.size()>=6U &&
               (entry.first[1]&whole_source_baked_pose_key))
                baked_models.insert(uint32_t(entry.first[0]));
    uint64_t proof_source=mesh_revision::source_events(),
             proof_material=mesh_revision::material_events(),
             proof_pose=mesh_revision::pose_events(),
             proof_topology=mesh_revision::topology_current(),
             proof_uncertainty=mesh_revision::pose_uncertainty_epoch(),
             proof_global=mesh_revision::current();
    std::array<uint32_t,1024> baked_cuts{};
    auto const now=articulated_audit_ms();
    using baked_outcome=reflection_baked_outcome;
    auto try_baked=[&](planar_reflection_model_thing const &thing,
                       uint32_t flags,gpu_3do_matrix34 &transform,
                       baked_outcome &outcome)->whole_impostor_source * {
        auto reject=[&](baked_outcome reason)->whole_impostor_source * {
            outcome=reason;return nullptr;
        };
        if(!thing.signature || (flags&0x20U))return reject(baked_outcome::owner_flags);
        uint64_t const owner=(uint64_t(uint32_t(thing.thing))<<32U)|thing.signature;
        if(the_config->enable_decals &&
           (gpu_frame_serial<=native_decal_capture_until ||
            native_decal_active_things.count(owner)))return reject(baked_outcome::decal);
        thing_node_native_input current{};
        uint32_t signature=0,linked_model=0,linked_owner=0,puppet=0,rd_puppet=0,freeze=0;
        if(!resolve_native_thing_node(read,thing.thing,0,current) ||
           !read(thing.thing+0x74U,&signature,4U) || signature!=thing.signature ||
           !read(current.rd_thing+4U,&linked_model,4U) || linked_model!=thing.model ||
           !read(current.rd_thing+0x44U,&linked_owner,4U) || linked_owner!=thing.thing ||
           !read(thing.thing+0x12cU,&puppet,4U) ||
           !read(current.rd_thing+0x14U,&rd_puppet,4U) ||
           !read(current.rd_thing+0x18U,&freeze,4U))return reject(baked_outcome::owner_state);
        if(freeze)return reject(baked_outcome::frozen);
        if(!(sample_thing_opacity(reinterpret_cast<void const *>(thing.thing)).opacity>=0.999f))
            return reject(baked_outcome::faded);
        bool hit=false;
        direct_model_identity native{};
        auto const *plan=direct_model_topologies.get(
            direct_model_read,uint32_t(current.rd_thing),hit,false,thing.model,&native);
        if(!plan || !plan->node_count || plan->node_count>baked_cuts.size())
            return reject(baked_outcome::direct_topology);
        // Do not change root-cut semantics or reuse partially amputated
        // captures in this initial experiment. Null cut arrays mean no cuts.
        uint32_t cut_ptr=0;
        if(!read(current.rd_thing+0x28U,&cut_ptr,4U))return reject(baked_outcome::cuts_unreadable);
        if(cut_ptr) {
            if(!read(cut_ptr,baked_cuts.data(),size_t(plan->node_count)*4U))
                return reject(baked_outcome::cuts_unreadable);
            if(std::any_of(baked_cuts.begin(),baked_cuts.begin()+plan->node_count,
                           [](uint32_t cut){return cut!=0U;}))return reject(baked_outcome::amputated);
        } else std::fill_n(baked_cuts.begin(),plan->node_count,0U);
        // Same verified idle-puppet exception as main-view baked admission:
        // no contributing KEY track and no per-Thing procedural rotation.
        if(puppet || rd_puppet) {
            idle_draw_inputs inputs{};
            procedural_read_buffer rotations;
            if(!rd_puppet || !idle_draw_abi_matches() ||
               read_idle_draw_inputs(direct_model_read,uint32_t(current.rd_thing),
                    puppet,plan->node_count,inputs,rotations)!=idle_draw_result::ok ||
               !idle_draw_authored_rotations(*plan,rotations))return reject(baked_outcome::puppet);
        }
        auto const src=mesh_revision::source_events(),mat=mesh_revision::material_events(),
                   pose=mesh_revision::pose_events(),topo=mesh_revision::topology_current(),
                   uncertain=mesh_revision::pose_uncertainty_epoch(),global=mesh_revision::current();
        if(src!=proof_source || mat!=proof_material || pose!=proof_pose ||
           topo!=proof_topology || uncertain!=proof_uncertainty || global!=proof_global) {
            baked_sources.clear();
            capture_proven_sources.clear();
            proof_source=src;proof_material=mat;proof_pose=pose;
            proof_topology=topo;proof_uncertainty=uncertain;proof_global=global;
        }
        main_baked_thing_snapshot const *shared=nullptr;
        whole_impostor_source *cached=nullptr;
        if(thing.index<main_baked_things.size()) {
            auto const &entry=main_baked_things[thing.index];
            if(entry.stamp.matches(gpu_frame_serial,owner,thing.model,*plan,{global,pose,uncertain})) {
                auto const proven=capture_proven_sources.find(entry.source);
                if(proven!=capture_proven_sources.end() && proven->second==native) {
                    cached=entry.source;
                    shared=&entry;
                }
            }
        }
        if(!cached) {
            auto const *obs=observe_articulated_model(thing.model,now);
            if(!obs || now<obs->last_change_ms || now-obs->last_change_ms<3000U)
                return reject(baked_outcome::model_unsettled);
            baked_model_pose_identity const identity{
                obs->pose_revision,obs->layout_revision,obs->targeted.revision,uncertain};
            auto proof_key=whole_model_source_key(thing.model,plan->geoset,&identity);
            proof_key.push_back(obs->mesh_epoch);
            auto const *memo=baked_sources.find(proof_key,*plan);
            if(memo) {
                if(!memo->source) {
                    ++out.stats.baked_reject_memo_hits;
                    return reject(memo->outcome);
                }
                cached=memo->source;
                ++out.stats.baked_memo_hits;
            } else {
                ++out.stats.baked_source_checks;
                auto reject_source=[&](baked_outcome reason)->whole_impostor_source * {
                    baked_sources.remember(proof_key,*plan,nullptr,reason);
                    return reject(reason);
                };
                // Both paths now follow native root DFS. Retain the coverage
                // and order proof against stale or incompatible cached sources.
                planar_reflection_model_topology const *topology=nullptr;
                if(!gpu_offscreen_model_topology.get(read,thing.model,native.geo,native.count,
                                      native.base,native.mesh_count,native.meshes,topology))
                    return reject(baked_outcome::native_topology);
                auto const compatible=reflection_baked_topology_outcome(*plan,*topology);
                if(compatible!=baked_outcome::compatible)return reject_source(compatible);
                std::vector<uint64_t> key;
                uint32_t final_mesh=0;uint64_t nodes=0;
                if(!verified_whole_shadow_source_key(*plan,baked_cuts.data(),thing.model,
                                                    &identity,key,final_mesh,nodes))
                    return reject(baked_outcome::mesh_source_unverified);
                auto const source=whole_impostor_sources.find(key);
                if(source==whole_impostor_sources.end() || !source->second.id ||
                   !source->second.geometry)return reject(baked_outcome::whole_source_missing);
                cached=&source->second;
                // Combined geometry drops native face-plane metadata. Ordinary
                // one-sided planar faces retain raster culling, but a one-sided
                // nonplanar group can depend on that original CPU plane test.
                if(!cached->single_mesh &&
                   std::any_of(cached->geometry->groups.begin(),cached->geometry->groups.end(),
                       [](gpu_3do_group const &g){return g.nonplanar && !(g.face_type&1U);}))
                    return reject_source(baked_outcome::nonplanar_one_sided);
                baked_sources.remember(proof_key,*plan,cached,baked_outcome::compatible);
                capture_proven_sources.emplace(cached,native);
            }
        }
        auto const upload=native_mat_upload_generation.load(std::memory_order_relaxed);
        if(gpu_mat_mesh_needs_recheck(cached->ready_frame,cached->ready_upload,gpu_frame_serial,upload)) {
            cached->materials_ready=gpu_mesh_materials_ready(*cached->geometry);
            cached->ready_frame=gpu_frame_serial;cached->ready_upload=upload;
        }
        if(!cached->materials_ready)return reject(baked_outcome::material_unready);
        bool const same_placement=shared && shared->root==current.world_placement;
        if(same_placement)transform=shared->transform;
        else {
            transform=current.world_placement;
            if(cached->single_mesh)
                transform=gpu_3do_native_modelview(transform,cached->single_mesh_local);
        }
        if(!gpu_3do_matrix_finite(transform))return reject(baked_outcome::transform_invalid);
        if(shared) {
            ++out.stats.baked_main_reuse_hits;
            if(same_placement)++out.stats.baked_main_transform_hits;
        }
        cached->last_used=gpu_frame_serial;
        outcome=cached->single_mesh?baked_outcome::hit_single:baked_outcome::hit_merged;
        return cached;
    };
    // Frame-owned palette references: index once per capture, without
    // copying/refcounting matrices or retaining pointers beyond this call.
    // A duplicate native Thing index is ambiguous and cannot be reused.
    std::vector<uint32_t> shared_pose_slots;
    if(allow_baked && main_packets && !main_packets->empty() &&
       the_config->experimental_articulated_3do && mesh_revision::active() &&
       mesh_revision::pose_tracking_ready() &&
       !the_config->experimental_auto_3do_lod && !the_config->experimental_impostors) {
        for(size_t k=0;k<main_packets->size();++k) {
            auto const &stamp=(*main_packets)[k].capture_pose;
            if(!stamp.frame || stamp.frame+1U!=gpu_frame_serial || stamp.thing_index>=65536U)
                continue;
            if(stamp.thing_index>=shared_pose_slots.size())
                shared_pose_slots.resize(size_t(stamp.thing_index)+1U,0U);
            auto &slot=shared_pose_slots[stamp.thing_index];
            slot=slot?0xffffffffU:uint32_t(k+1U);
        }
    }
    for(size_t i=0;i<candidates.size() && i<max_things;++i) {
        auto const &thing=candidates[i];
        ++out.stats.considered;
        // Discovery and capture occur independently of the main-camera
        // traversal. Re-read actual hide state before acquiring poses:
        // SetThingCurGeoMode(0..2) hides filled geometry, whereas ordinary
        // frustum clipping must NOT remove models from a reflection.
        uint32_t flags=0;
        int32_t native_geo=0;
        if(!read(thing.thing,&flags,4U) ||
           !read(thing.thing+0xf8U,&native_geo,4U)) {
            ++out.stats.pose_failures;
            continue;
        }
        // LEVELGEO (0x8) is valid visible 3DO scenery. Only native
        // hide/destroy flags and non-filled geometry suppress capture.
        if((flags&(0x2U|0x10U|0x80000U))!=0U ||
           native_geo<3) {
            ++out.stats.excluded_by_flags_or_geomode;
            continue;
        }
        int const cur_geo=std::min(native_geo,4);
        whole_impostor_source *baked=nullptr;
        gpu_3do_matrix34 baked_transform{};
        if(capture_baked && cur_geo==4 && baked_models.count(uint32_t(thing.model))) {
            ++out.stats.baked_attempts;
            auto const began=profiling?clock::now():clock::time_point{};
            auto outcome=baked_outcome::compatible;
            auto const previous_reject_memo=out.stats.baked_reject_memo_hits;
            baked=try_baked(thing,flags,baked_transform,outcome);
            if(profiling) {
                out.stats.baked_ns+=elapsed_native_ns(began);
                record_reflection_baked_model(thing.model,outcome,
                    out.stats.baked_reject_memo_hits!=previous_reject_memo);
            }
        }
        auto const pose_started=profiling?clock::now():clock::time_point{};
        auto const refresh=[&](uintptr_t rdthing,
                               gpu_3do_matrix34 const &root,
                               gpu_3do_matrix34 &first)->bool {
            ++out.stats.pose_accessor_calls;
            auto const begin=profiling?clock::now():clock::time_point{};
            bool const ok=accessor(reinterpret_cast<void *>(rdthing),
                                   root.data(),0U,first.data())!=0;
            if(profiling)out.stats.pose_accessor_ns+=elapsed_native_ns(begin);
            if(!ok)++out.stats.pose_accessor_failures;
            return ok;
        };
        gpu_3do_articulated_packet const *shared_packet=nullptr;
        if(!baked && cur_geo==4 && thing.index<shared_pose_slots.size()) {
            uint32_t const slot=shared_pose_slots[thing.index];
            if(slot && slot!=0xffffffffU)shared_packet=&(*main_packets)[slot-1U];
        }
        auto const reuse_pose=[&](thing_node_native_input const &current,
                                  planar_reflection_model_topology const &topology,
                                  uint32_t const *cuts,
                                  std::vector<gpu_3do_matrix34> &poses)->bool {
            if(!shared_packet)return false;
            ++out.stats.articulated_pose_attempts;
            auto const &stamp=shared_packet->capture_pose;
            uint64_t const owner=(uint64_t(uint32_t(thing.thing))<<32U)|thing.signature;
            if(!stamp.matches(gpu_frame_serial,owner,thing.model,topology.hierarchy,
                              topology.geo,topology.count,mesh_revision::pose_events(),
                              mesh_revision::pose_uncertainty_epoch(),topology.target_revision,
                              current.world_placement))return false;
            uint32_t puppet=0;
            std::array<uint32_t,6> identity{};
            if(!read(thing.thing+0x12cU,&puppet,4U) ||
               !read(current.rd_thing+0x14U,identity.data(),sizeof(identity)))return false;
            identity[2]=0U;
            if(puppet!=stamp.owner_puppet || identity!=stamp.rd_identity)return false;
            auto const &state=shared_packet->common.articulated;
            if(!state || !state->source || state->pose.joints.size()!=state->pose.active.size())
                return false;
            size_t copied=0;
            if(!reflection_copy_articulated_pose(topology.draw_plan,cuts,
                   state->source->native_nodes,state->pose.active,
                   [&](size_t k){return unpack_articulated_3do_joint(state->pose.joints[k]);},
                   [&](uint32_t mesh) {
                       native_mesh header{};
                       return read(mesh,&header,sizeof(header)) &&
                              (header.num_faces==0 || header.num_vertices==0);
                   },current.world_placement,poses,copied))
                return false;
            ++out.stats.articulated_pose_hits;
            out.stats.articulated_pose_joints+=copied;
            if(stamp.cached_kind)++out.stats.articulated_cached_pose_hits;
            if(stamp.cached_kind==3U)++out.stats.articulated_limited_pose_hits;
            return true;
        };
        size_t disconnected_mesh_nodes=0;
        if(!baked && !collect_planar_reflection_native_nodes(
               read,thing,refresh,native_nodes,
               the_config->experimental_auto_3do_lod,
               &gpu_offscreen_model_topology,
               &pose_scratch,&disconnected_mesh_nodes,reuse_pose)) {
            ++out.stats.pose_failures;
            continue;
        }
        if(!baked) {
            if(profiling)out.stats.pose_ns+=elapsed_native_ns(pose_started);
            ++out.stats.posed_things;
            out.stats.native_mesh_nodes+=native_nodes.size();
            out.stats.disconnected_mesh_nodes_skipped+=disconnected_mesh_nodes;
        }
        auto const sector_started=profiling?clock::now():clock::time_point{};
        auto const thing_fade=sample_thing_opacity(
            reinterpret_cast<void const *>(thing.thing));
        // Ambient/extra/tint belong to the Thing's sector, not its mesh
        // nodes. Snapshot once for the complete hierarchy.
        {
            auto const source_now=mesh_revision::source_events();
            auto const material_now=mesh_revision::material_events();
            auto const upload_now=native_mat_upload_generation.load(std::memory_order_relaxed);
            if(source_now!=source_epoch || material_now!=material_epoch ||
               upload_now!=upload_epoch) {
                validated.clear();
                sectors.clear();
                source_epoch=source_now;material_epoch=material_now;
                upload_epoch=upload_now;
            }
        }
        sector_sample sector{};
        auto const found_sector=sectors.find(thing.sector);
        if(found_sector!=sectors.end()) {
            sector=found_sector->second;
            ++out.stats.sector_memo_hits;
        } else {
            float sector_ambient=0.0f,sector_extra=0.0f;
            bool const ambient_valid=
                read(uintptr_t(thing.sector)+0x04U,&sector_ambient,4U) &&
                read(uintptr_t(thing.sector)+0x08U,&sector_extra,4U) &&
                std::isfinite(sector_ambient) && std::isfinite(sector_extra);
            if(ambient_valid)sector.ambient=std::clamp(
                std::max(sector_ambient,sector_extra),0.0f,2.0f);
            sector.tint_valid=
                read(uintptr_t(thing.sector)+0x10U,
                     sector.tint.data(),sizeof(sector.tint)) &&
                std::isfinite(sector.tint[0]) &&
                std::isfinite(sector.tint[1]) &&
                std::isfinite(sector.tint[2]);
            if(ambient_valid && sector.tint_valid)
                sectors.emplace(thing.sector,sector);
        }
        if(profiling)out.stats.sector_ns+=elapsed_native_ns(sector_started);
        auto const mesh_started=profiling?clock::now():clock::time_point{};
        auto &complete_thing_nodes=reusable_nodes;
        complete_thing_nodes.clear();
        complete_thing_nodes.reserve(baked?1U:native_nodes.size());
        auto append_instance=[&](planar_reflection_native_node const &source,
                                  validated_mesh const &prepared) {
            gpu_3do_instance instance{};
            instance.thing_opacity=thing_fade.opacity;
            instance.thing_dither=thing_fade.dither;
            instance.id=prepared.id;
            instance.geometry=prepared.geometry;
            instance.transform=source.world_transform;
            instance.shadow_owner=source.owner;
            instance.owning_thing_world_position=thing.position;
            instance.owning_thing_world_position_valid=true;
            instance.effective_geometry_mode=prepared.effective_geo;
            instance.skybox_vertex_lighting=thing_uses_skybox_vertex_lights(
                flags,false);
            instance.world_lighting_exempt=instance.skybox_vertex_lighting;
            instance.casts_sun_shadows=false;
            instance.ambient=sector.ambient;
            if(the_config->enable_sector_crossing_lighting && sector.tint_valid) {
                instance.sector_tint=sector.tint;
                instance.sector_tint_valid=true;
            }
            instance.num_lights=0;
            complete_thing_nodes.emplace_back(std::move(instance));
        };
        if(baked) {
            planar_reflection_native_node source{};
            source.owner=(uint64_t(uint32_t(thing.thing))<<32U)|thing.signature;
            source.world_transform=baked_transform;
            validated_mesh prepared{};
            prepared.id=baked->id;prepared.geometry=baked->geometry;
            prepared.effective_geo=4U;
            append_instance(source,prepared);
            // Keep whole-model bounds for each face's ordinary capture
            // culling. No individual native mesh radius check is needed.
            out.nodes.emplace_back(std::move(complete_thing_nodes.front()));
            ++out.stats.ready_nodes;
            ++out.stats.baked_hits;
            if(profiling)out.stats.mesh_ns+=elapsed_native_ns(mesh_started);
            continue;
        }
        bool incomplete=false;
        for(auto const &source:native_nodes) {
            uint64_t const memo_key=(uint64_t(source.mesh)<<1) |
                                    uint64_t(cur_geo==4);
            {
                auto const found=validated.find(memo_key);
                if(found!=validated.end()) {
                    auto const &prepared=found->second;
                    if(reflected_frustum && reflected_view &&
                       planar_reflection_mesh_outside_frustum(
                           *reflected_frustum,*reflected_view,
                           source.world_transform,prepared.radius)) {
                        ++out.stats.mesh_radius_culled;
                        continue;
                    }
                    ++out.stats.mesh_memo_hits;
                    // Preserve logical mesh reuse counters. The first
                    // validation already stamped the native cache entry.
                    if(profiling)++gpu_native_stats.cache_hits;
                    ++out.stats.source_hash_skips;
                    ++out.stats.reused_gpu_meshes;
                    append_instance(source,prepared);
                    continue;
                }
            }
            if(!gpu_span_readable(reinterpret_cast<void const *>(source.mesh),
                                  rgb_extension?0x70U:sizeof(native_mesh))) {
                ++out.stats.empty_or_invalid_meshes;
                incomplete=true;
                continue;
            }
            native_mesh mesh{};
            std::memcpy(&mesh,reinterpret_cast<void const *>(source.mesh),
                        sizeof(mesh));
            // Empty hierarchy meshes and modes 0..2 intentionally have no
            // filled triangles. Other invalid mesh data fails the Thing.
            if(mesh.num_faces==0 || mesh.num_vertices==0 ||
               (gpu_3do_supports_geo_mode(cur_geo,mesh.geometry_mode) &&
                !gpu_3do_geo_mode_draws_filled(cur_geo,mesh.geometry_mode)))
                continue;
            if(mesh.num_faces<0 || mesh.num_vertices<3 ||
               !gpu_3do_supports_geo_mode(cur_geo,mesh.geometry_mode)) {
                ++out.stats.empty_or_invalid_meshes;
                incomplete=true;
                continue;
            }
            // JK rdModel3_DrawMesh performs this sphere test before
            // validating or drawing a mesh. The offscreen camera now does
            // the same after the Thing-level sphere test, using the CURRENT
            // animated joint placement. Do not pay for source hashing or
            // material resolution for a mesh wholly outside its frustum.
            if(reflected_frustum && reflected_view &&
               planar_reflection_mesh_outside_frustum(
                   *reflected_frustum,*reflected_view,
                   source.world_transform,mesh.radius)) {
                ++out.stats.mesh_radius_culled;
                continue;
            }
            float const *rgb=nullptr;
            if(rgb_extension)
                std::memcpy(&rgb,reinterpret_cast<uint8_t const *>(
                    source.mesh)+0x6cU,sizeof(rgb));
            void const *const key=reinterpret_cast<void const *>(source.mesh);
            auto it=gpu_mesh_cache.find(key);
            if(it!=gpu_mesh_cache.end()) {
                it->second.last_used_frame=gpu_frame_serial;
                if(the_config->profile_renderer)++gpu_native_stats.cache_hits;
            } else if(the_config->profile_renderer)
                ++gpu_native_stats.cache_misses;
            // Exactly the ordinary GPU 3DO source-validation policy: compare
            // native header fields on every encounter, but hash vertex/UV/
            // face arrays after tracked revisions. Without native hooks,
            // hash once per frame.
            // Offscreen and primary-camera 3DOs share the SAME cache.
            bool const header_unchanged=it!=gpu_mesh_cache.end() &&
                it->second.vertices==mesh.vertices &&
                it->second.faces==mesh.faces &&
                it->second.rgb==rgb &&
                it->second.uvs==mesh.uvs &&
                it->second.normals==mesh.normals &&
                it->second.vertex_lights==mesh.vertex_lights &&
                it->second.num_vertices==mesh.num_vertices &&
                it->second.num_faces==mesh.num_faces &&
                it->second.num_uvs==mesh.num_uvs &&
                it->second.lighting_mode==mesh.lighting_mode;
            bool const revision_fastpath=mesh_revision::active();
            uint64_t const generation=mesh_revision::source_current(uintptr_t(mesh.faces));
            uint64_t const material_generation=mesh_revision::material_current(uintptr_t(mesh.faces));
            bool const cached_geometry_ready=header_unchanged &&
                it->second.geometry!=nullptr;
            bool const dirty_full_source=revision_fastpath &&
                cached_geometry_ready &&
                it->second.source_checked_generation!=generation;
            bool should_hash=!cached_geometry_ready ||
                (revision_fastpath
                 ? dirty_full_source
                 : it->second.source_checked_frame!=gpu_frame_serial);
            bool material_changed=false;
            if(!should_hash && revision_fastpath &&
               it->second.material_checked_generation!=material_generation) {
                material_changed=gpu_mesh_lazy_material_changed(
                    mesh,it->second,material_generation);
                if(material_changed)should_hash=true;
            }
            uint64_t signature=it!=gpu_mesh_cache.end()
                ?it->second.source_signature:0U;
            uint64_t material_signature=it!=gpu_mesh_cache.end()
                ?it->second.material_signature:0U;
            if(should_hash) {
                gpu_mesh_hash_reason(it!=gpu_mesh_cache.end(),
                                     cached_geometry_ready,
                                     revision_fastpath,
                                     it!=gpu_mesh_cache.end()
                                         ?it->second.source_checked_generation:0U,
                                     generation,material_changed);
                ++out.stats.source_hashes;
                if((dirty_full_source &&
                    !gpu_mesh_dirty_source_readable(mesh,rgb)) ||
                   !gpu_mesh_source_signature(
                       mesh,rgb,signature,nullptr,&material_signature)) {
                    ++out.stats.empty_or_invalid_meshes;
                    incomplete=true;
                    continue;
                }
                            } else ++out.stats.source_hash_skips;
            bool const same=cached_geometry_ready &&
                it->second.source_signature==signature;
            if(same && should_hash) {
                it->second.source_checked_frame=gpu_frame_serial;
                it->second.source_checked_generation=generation;
                it->second.material_checked_generation=material_generation;
            }
            if(!same) {
                // A source replacement at an existing key needs no
                // cache-pressure sweep; only insertions increase size.
                if(it==gpu_mesh_cache.end())gpu_mesh_cache_make_room();
                char const *failure=nullptr;
                uint64_t payload_id=0;
                 auto geometry=acquire_shared_mesh_payload(mesh,rgb,payload_id,&failure);
                if(!geometry) {
                    ++out.stats.empty_or_invalid_meshes;
                    incomplete=true;
                    continue;
                }
                cached_gpu_mesh entry{};
                entry.vertices=mesh.vertices;
                entry.faces=mesh.faces;
                entry.rgb=rgb;
                entry.uvs=mesh.uvs;
                entry.normals=mesh.normals;
                entry.vertex_lights=mesh.vertex_lights;
                entry.num_vertices=mesh.num_vertices;
                entry.num_faces=mesh.num_faces;
                entry.num_uvs=mesh.num_uvs;
                entry.lighting_mode=mesh.lighting_mode;
                entry.source_signature=signature;
                entry.material_signature=material_signature;
                entry.source_checked_frame=gpu_frame_serial;
                entry.source_checked_generation=generation;
                entry.material_checked_generation=material_generation;
                entry.last_used_frame=gpu_frame_serial;
                entry.id=payload_id;
                entry.geometry=std::move(geometry);
                gpu_mesh_cache[key]=std::move(entry);
                gpu_mesh_cache_inserted();
                it=gpu_mesh_cache.find(key);
                ++out.stats.new_gpu_snapshots;
            } else ++out.stats.reused_gpu_meshes;
            if(it==gpu_mesh_cache.end() || !it->second.geometry ||
               it->second.geometry->groups.empty())
                continue;
            bool const solid=gpu_3do_effective_geo_mode(
                cur_geo,mesh.geometry_mode)==3;
            // Request native MAT warm-up through the existing safe queue.
            // Never upload texture memory from inside the offscreen probe.
            if(!gpu_mesh_materials_ready(*it->second.geometry,solid)) {
                ++out.stats.material_unready;
                incomplete=true;
                continue;
            }
            validated_mesh prepared{};
            prepared.id=it->second.id;
            prepared.geometry=it->second.geometry;
            prepared.radius=mesh.radius;
            prepared.effective_geo=static_cast<uint32_t>(
                gpu_3do_effective_geo_mode(cur_geo,mesh.geometry_mode));
            {
                validated.emplace(memo_key,prepared);
                ++out.stats.mesh_memo_entries;
            }
            append_instance(source,prepared);
        }
        if(incomplete) {
            ++out.stats.incomplete_things;
        } else {
            out.stats.ready_nodes+=complete_thing_nodes.size();
            for(auto &node:complete_thing_nodes)
                out.nodes.emplace_back(std::move(node));
        }
        if(profiling)out.stats.mesh_ns+=elapsed_native_ns(mesh_started);
    }
    out.stats.final_node_capacity=out.nodes.capacity();
    if(profiling)out.stats.acquire_ns=elapsed_native_ns(started);
    return out;
}

void jkgm::acquire_sun_baked_casters(
    std::vector<planar_reflection_model_thing> const &candidates,
    std::unordered_set<uint64_t> const &moving_owners,
    std::vector<gpu_3do_instance> &out,sun_baked_acquisition_stats &stats,
    sun_baked_registry *registry)
{
    out.clear();stats={};
    if(!the_config || !the_config->use_gpu_cache ||
       !the_config->experimental_baked_3do ||
       the_config->experimental_auto_3do_lod || the_config->experimental_impostors ||
       !mesh_revision::active() || !mesh_revision::pose_tracking_ready() ||
       !engine_material_debug::matches_tested_executable() ||
       get_camera_to_mat_controls().has_requests())return;
    direct_model_topologies.prepare(mesh_revision::topology_current(),gpu_frame_serial,
                                     mesh_revision::active(),mesh_revision::topology_target);
    auto const read=[](uintptr_t at,void *dst,size_t bytes)->bool {
        return direct_model_read(at,dst,bytes);
    };
    auto const now=articulated_audit_ms();
    // consume_gpu_3do_instances advanced the serial after the main snapshot.
    uint64_t const stamp=gpu_frame_serial?gpu_frame_serial-1U:0U;
    std::vector<uint64_t> key;
    std::array<uint32_t,1024> cuts{};
    sun_baked_source_pass<whole_impostor_source> sources;
    for(auto const &thing:candidates) {
        ++stats.considered;
        if(!thing_casts_sun_shadows(thing.thing_flags) ||
           thing.current_geometry_mode!=4U) {++stats.noncasters;continue;}
        uint64_t const owner=(uint64_t(uint32_t(thing.thing))<<32)|thing.signature;
        if(!owner || !thing.signature || moving_owners.count(owner)) {
            ++stats.motion_or_animation;continue;
        }
        // Recheck embedded owner, live model and flags after discovery.
        thing_node_native_input current{};
        uint32_t signature=0,linked_model=0,linked_owner=0,flags=0,type=0;
        uint32_t animation_class=0,puppet=0,rd_puppet=0,freeze=0;
        int32_t geo=0;
        if(!resolve_native_thing_node(read,thing.thing,0,current) ||
           current.rd_thing!=thing.thing+0xc4U ||
           !read(thing.thing+0x74U,&signature,4U) || signature!=thing.signature ||
           !read(current.rd_thing+4U,&linked_model,4U) || linked_model!=thing.model ||
           !read(current.rd_thing+0x44U,&linked_owner,4U) || linked_owner!=thing.thing ||
           !read(thing.thing,&flags,4U) || (flags&(0x2U|0x10U|0x80000U)) ||
           !thing_casts_sun_shadows(flags) ||
           !read(thing.thing+0x0cU,&type,4U) || !type || reflection_excluded_thing_type(type) ||
           !read(thing.thing+0xf8U,&geo,4U) || geo!=4 ||
           !read(thing.thing+0x128U,&animation_class,4U) ||
           !read(thing.thing+0x12cU,&puppet,4U) ||
           !read(current.rd_thing+0x14U,&rd_puppet,4U) ||
           !read(current.rd_thing+0x18U,&freeze,4U) ||
           !gpu_3do_matrix_finite(current.world_placement)) {
            ++stats.unverified;continue;
        }
        // Do not refresh animated, frozen, or procedural puppet poses in a
        // second camera. They retain the main snapshot for this experiment.
        if(animation_class || puppet || rd_puppet || freeze) {
            ++stats.motion_or_animation;continue;
        }
        auto const fade=sample_thing_opacity(reinterpret_cast<void const *>(thing.thing));
        if(!(fade.opacity>=0.999f)) {++stats.unverified;continue;}
        // Same root-motion history as the main camera. A changed offscreen
        // root is never silently treated as a stationary cached pose.
        auto motion=native_shadow_poses.find(owner);
        if(motion==native_shadow_poses.end()) {
            if(native_shadow_poses.size()>=65536U) {++stats.unverified;continue;}
            native_shadow_pose_state state{};
            state.pose=current.world_placement;state.last_seen=stamp;
            motion=native_shadow_poses.emplace(owner,std::move(state)).first;
        } else {
            bool changed=false;
            for(size_t k=0;k<12U;++k)
                if(std::fabs(motion->second.pose[k]-current.world_placement[k])>0.0001f) {
                    changed=true;break;
                }
            motion->second.pose=current.world_placement;
            motion->second.last_seen=stamp;
            if(changed)motion->second.last_moved=stamp;
        }
        if(motion->second.last_moved && stamp>=motion->second.last_moved &&
           stamp-motion->second.last_moved<=1U) {
            ++stats.motion_or_animation;continue;
        }
        auto read_cuts=[&](uint32_t count) {
            if(count==1U) {cuts[0]=0U;return true;}
            uint32_t ptr=0;
            return count && count<=cuts.size() &&
                direct_model_read_value(current.rd_thing+0x28U,ptr) &&
                direct_model_read(ptr,cuts.data(),size_t(count)*4U);
        };
        auto verify=[&](uint32_t &count)->whole_impostor_source * {
            auto const *obs=observe_articulated_model(thing.model,now);
            if(!obs || now<obs->last_change_ms || now-obs->last_change_ms<3000U) {
                ++stats.unverified;return nullptr;
            }
            baked_model_pose_identity const identity{
                obs->pose_revision,obs->layout_revision,obs->targeted.revision,
                mesh_revision::pose_uncertainty_epoch()};
            bool hit=false;
            auto const *plan=direct_model_topologies.get(
                direct_model_read,current.rd_thing,hit,false,thing.model);
            if(!plan || !read_cuts(plan->node_count)) {
                ++stats.unverified;return nullptr;
            }
            count=plan->node_count;
            uint32_t final_mesh=0;uint64_t nodes=0;
            if(!verified_whole_shadow_source_key(*plan,cuts.data(),thing.model,&identity,
                                                key,final_mesh,nodes)) {
                ++stats.source_misses;return nullptr;
            }
            auto source=whole_impostor_sources.find(key);
            if(source==whole_impostor_sources.end() || !source->second.geometry ||
               !source->second.id) {++stats.source_misses;return nullptr;}
            return &source->second;
        };
        // All mutable per-Thing checks above and material checks below are
        // common to both paths. Never share an animated or moving pose.
        sun_baked_owner input{};
        whole_impostor_source *resolved=nullptr;
        bool const track=registry &&
            direct_model_read_value(current.rd_thing+0x30U,input.geoset);
        if(track) {
            input.owner=owner;input.model=thing.model;input.flags=flags;
            input.placement=current.world_placement;
            resolved=sources.resolve(registry->previous(thing.index,input),input,
                cuts.data(),read_cuts,verify,the_config->experimental_sun_baked_registry_audit,
                stats.registry);
        } else {
            if(registry)++stats.registry.full_checks;
            uint32_t count=0;
            resolved=verify(count);
        }
        if(!resolved)continue;
        auto &cached=*resolved;
        auto const upload=native_mat_upload_generation.load(std::memory_order_relaxed);
        if(gpu_mat_mesh_needs_recheck(cached.ready_frame,cached.ready_upload,gpu_frame_serial,upload)) {
            cached.materials_ready=gpu_mesh_materials_ready(*cached.geometry);
            cached.ready_frame=gpu_frame_serial;cached.ready_upload=upload;
        }
        if(!cached.materials_ready) {++stats.material_unready;continue;}
        gpu_3do_instance instance{};
        instance.id=cached.id;instance.geometry=cached.geometry;
        instance.transform=current.world_placement;
        if(cached.single_mesh)
            instance.transform=gpu_3do_native_modelview(instance.transform,cached.single_mesh_local);
        if(!gpu_3do_matrix_finite(instance.transform)) {++stats.unverified;continue;}
        instance.shadow_owner=owner;
        instance.owning_thing_world_position=thing.position;
        instance.owning_thing_world_position_valid=true;
        instance.thing_opacity=fade.opacity;instance.thing_dither=fade.dither;
        instance.effective_geometry_mode=4U;
        instance.casts_sun_shadows=true;instance.dynamic_sun_caster=false;
        instance.shadow_only=true;
        cached.last_used=gpu_frame_serial;
        if(track)registry->remember(thing.index,input,cached.id);
        out.emplace_back(std::move(instance));++stats.ready;
    }
}

jkgm::gpu_3do_native_stats jkgm::consume_gpu_3do_native_stats()
{
    auto sample=gpu_native_stats;
    sample.cache_entries=gpu_mesh_cache.size();
    sample.cache_peak=gpu_mesh_cache_peak;
    gpu_native_stats={};
    // Aggregate across scenes/frames rather than logging thousands of
    // repeated fallback meshes. Distinguish unsupported render modes from
    // fixable geometry snapshot failures using the exact native reason.
    if(the_config && the_config->profile_renderer) {
        static unsigned frames=0;
        static gpu_3do_native_stats window{};
        ++frames;
        window.geometry_native+=sample.geometry_native;
        window.geo_thing_not_full+=sample.geo_thing_not_full;
        window.geo_mesh_not_full+=sample.geo_mesh_not_full;
        window.snapshot_native+=sample.snapshot_native;
        window.snapshot_source_rejected+=sample.snapshot_source_rejected;
        window.snapshot_face_rejected+=sample.snapshot_face_rejected;
        window.snapshot_triangulation_rejected+=
            sample.snapshot_triangulation_rejected;
        window.snapshot_other_rejected+=sample.snapshot_other_rejected;
        window.material_native+=sample.material_native;
        window.lighting_native+=sample.lighting_native;
        window.light_records_skipped+=sample.light_records_skipped;
        window.nonrigid_lit_cached+=sample.nonrigid_lit_cached;
        if(frames>=120U) {
            if(the_config->profile_renderer_verbose ||
               window.geo_thing_not_full || window.geo_mesh_not_full ||
               window.snapshot_source_rejected || window.snapshot_face_rejected ||
               window.snapshot_triangulation_rejected || window.snapshot_other_rejected ||
               window.material_native || window.lighting_native ||
               window.light_records_skipped || window.nonrigid_lit_cached)
                LOG_INFO("PERF GPU fallback taxonomy frames=",frames,
                     " geometry_thing=",window.geo_thing_not_full,
                     " geometry_mesh=",window.geo_mesh_not_full,
                     " snapshot_source=",window.snapshot_source_rejected,
                     " snapshot_face=",window.snapshot_face_rejected,
                     " snapshot_triangulation=",
                     window.snapshot_triangulation_rejected,
                     " snapshot_other=",window.snapshot_other_rejected,
                     " material=",window.material_native,
                     " lighting=",window.lighting_native,
                     " malformed_lights_skipped=",window.light_records_skipped,
                     " nonrigid_lit_GPU=",window.nonrigid_lit_cached);
            frames=0;
            window={};
        }
    }
    return sample;
}
std::vector<jkgm::gpu_3do_instance> jkgm::consume_gpu_3do_instances(
    std::vector<gpu_3do_articulated_packet> *direct_packets)
{
    std::vector<gpu_3do_instance> out;
    if(direct_packets)direct_packets->clear();
    // Resolve decals from ordinary instances AND compact packet receivers
    // before ownership transfer. Projected decals append ordinary draws;
    // packet insertion offsets still refer to the original geometry order.
    bool const direct=direct_packets && pending_early_impostor_owners.empty();
    if(!direct)expand_articulated_models();
    append_moving_sprite_decals();
    if(the_config && the_config->profile_renderer && gpu_frame_serial%120U==0U)
        log_renderer_cpu_memory();
    if(direct) {
        direct_packets->swap(pending_articulated_models);
        pending_articulated_joint_count=0;
    }
    // Static SPRs can be submitted before their receiving Thing. Resolve
    // receiver-specific fragments only after the full native snapshot exists.
    if(!pending_early_impostor_owners.empty()) {
        pending_gpu_instances.erase(std::remove_if(pending_gpu_instances.begin(),
            pending_gpu_instances.end(),[](gpu_3do_instance const &inst) {
                return inst.is_projected_decal && pending_early_impostor_owners.count(
                    inst.receiver_state().decal_receiver_thing)!=0U;
            }),pending_gpu_instances.end());
    }
    pending_early_impostor_owners.clear();
    out.swap(pending_gpu_instances);
    moving_mesh_occurrences.clear();
    native_moving_decal_receivers.clear();
    ++gpu_frame_serial;
    return out;
}
std::vector<jkgm::gpu_3do_instance> jkgm::consume_gpu_impostor_models()
{
    std::vector<gpu_3do_instance> out;
    out.swap(pending_impostor_models);
    if(gpu_frame_serial%120U==0U) {
        if(the_config && the_config->profile_renderer)report_reflection_baked_models();
        else {reflection_baked_model_profiles.clear();reflection_baked_profile_overflow=0;}
        if(the_config && the_config->experimental_articulated_3do)
            trim_articulated_profile_sources();
        trim_articulated_local_poses();
        trim_key_pose_caches();
        trim_rejected_sources(rejected_whole_sources);
        trim_rejected_sources(rejected_articulated_sources);
        if(the_config && the_config->profile_renderer)
            LOG_INFO("PERF geometry_construction frame=",gpu_frame_serial,
                " articulated_preflight_rejects=",articulated_preflight_rejects,
                " articulated_reject_hits=",articulated_reject_hits,
                " articulated_rejected_sources=",rejected_articulated_sources.size(),
                " whole_preflight_rejects=",whole_preflight_rejects,
                " whole_reject_hits=",whole_reject_hits,
                " whole_rejected_sources=",rejected_whole_sources.size());
        articulated_preflight_rejects=articulated_reject_hits=0;
        whole_preflight_rejects=whole_reject_hits=0;
        if(the_config && the_config->profile_renderer && the_config->impostor_early_model) {
            LOG_INFO("IMPOSTOR early window attempts=",early_impostor_attempts,
                     " hits=",early_impostor_hits," native_nodes_skipped=",early_impostor_nodes,
                     " single_mesh_hits=",early_impostor_single_hits);
            auto count=[](early_impostor_block reason) {
                return early_impostor_blocked[size_t(reason)];
            };
            using block=early_impostor_block;
            if(the_config->profile_renderer_verbose)
                LOG_INFO("IMPOSTOR early blocked renderer=",count(block::renderer),
                     " revision=",count(block::revision)," source=",count(block::source),
                     " distance=",count(block::distance),
                     " camera_mat=",count(block::camera_mat)," owner=",count(block::owner),
                     " capacity=",count(block::capacity));
        }
        if(the_config && the_config->profile_renderer) {
            auto const r=mesh_revision::take_mesh_target_stats();
            LOG_INFO("PERF mesh_revision_targets frame=",gpu_frame_serial,
                " setmodelmesh=",r.calls[0]," clonemodel=",r.calls[1],
                " changemodelmaterial=",r.calls[2]," replacemodelmaterial=",r.calls[3],
                " appendthingmaterial=",r.calls[4]," appendmodelmaterial=",r.calls[5],
                " appendthingemptymesh=",r.calls[6]," appendmodelemptymesh=",r.calls[7],
                " appendmodelnode=",r.calls[8]," replacemodelmeshmaterial=",r.calls[9],
                " clearmodel=",r.calls[10]," clearmodelmesh=",r.calls[11],
                " overwritemodel=",r.calls[12]," reloadmodel=",r.calls[13],
                " setmodelnodemesh=",r.calls[14]," swapmodelmesh=",r.calls[15],
                " targeted_material=",r.targeted_material," unresolved_material=",r.unknown_material,
                " face_arrays=",r.face_arrays," retained_faces=",r.retained_faces,
                " targeted_source=",r.targeted_source," unresolved_source=",r.unknown_source,
                " retained_sources=",r.retained_sources," verified_mask=",r.verified_mask,
                " targeted_topology=",r.targeted_topology," unresolved_topology=",r.unknown_topology,
                " header_only=",r.header_only," retained_topologies=",r.retained_topologies,
                " capacity_resets=",r.capacity_resets);
        }
        if(the_config && the_config->profile_renderer && the_config->experimental_baked_3do)
            LOG_INFO("PERF baked_3do",
                " attempts=",baked_geometry_attempts," hits=",baked_geometry_hits,
                " native_nodes_skipped=",baked_geometry_nodes," sources_built=",baked_geometry_sources,
                " decal_rejects=",baked_geometry_decal_rejects,
                " cached_sources=",whole_impostor_sources.size(),
                " baked_static_candidates=",baked_static_candidates,
                " baked_fallback_routes=",baked_fallback_routes,
                " baked_warm=",baked_warm,
                " baked_cached_misses=",baked_cached_misses);
        baked_geometry_attempts=baked_geometry_hits=baked_geometry_nodes=baked_geometry_sources=0;
        baked_geometry_decal_rejects=0;
        baked_static_candidates=baked_fallback_routes=
            baked_warm=baked_cached_misses=0;
        early_impostor_attempts=early_impostor_hits=early_impostor_nodes=early_impostor_single_hits=0;
        early_impostor_blocked.fill(0);
        for(auto it=whole_impostor_sources.begin();it!=whole_impostor_sources.end();) {
            if(gpu_frame_serial-it->second.last_used>600U)it=whole_impostor_sources.erase(it);
            else ++it;
        }
    }
    return out;
}
void jkgm::reset_gpu_3do_instances()
{
    reflection_baked_model_profiles.clear();reflection_baked_profile_overflow=0;
    pending_impostor_models.clear();
    pending_early_impostor_owners.clear();
    early_impostor_attempts=early_impostor_hits=early_impostor_nodes=early_impostor_single_hits=0;
    early_impostor_blocked.fill(0);
    main_baked_things.clear();
    whole_impostor_sources.clear();
    rejected_whole_sources.clear();rejected_articulated_sources.clear();
    whole_preflight_rejects=whole_reject_hits=0;
    articulated_preflight_rejects=articulated_reject_hits=0;
    baked_geometry_attempts=baked_geometry_hits=baked_geometry_nodes=baked_geometry_sources=0;
    baked_geometry_decal_rejects=0;
    baked_static_candidates=baked_fallback_routes=
        baked_warm=baked_cached_misses=0;
    pending_gpu_instances.clear();
    pending_articulated_models.clear();pending_articulated_joint_count=0;
    moving_mesh_occurrences.clear();
    native_moving_decal_receivers.clear();
    native_decal_following=false;
    native_decal_capture_until=0;
    clear_moving_sprite_decals();
    gpu_mesh_cache.clear(); // level/renderer reset, never memory-pressure eviction
    shared_mesh_payloads.clear();shared_mesh_key_bytes=0;
    shared_mesh_hits=shared_mesh_builds=shared_mesh_uninterned=shared_mesh_expired=shared_mesh_last_sweep=0;
    gpu_offscreen_model_topology.clear(); // levels can recycle model pointers
    direct_model_topologies.clear();
    clear_prepared_pose_memos();prepared_pose_profile={};
    articulated_sources.clear();articulated_source_bytes=0;articulated_profile={};
    articulated_model_memos.clear();
    articulated_model_memo_frame=~uint64_t(0);
    articulated_local_poses.clear();articulated_local_bytes=0;articulated_local_profile={};
    idle_pose_entries.clear();idle_pose_bytes=0;
    limited_pose_entries.clear();limited_pose_bytes=0;limited_pose_profile={};
    positive_3do_admissions.clear();
    cached_draw_pose_profile={};
    procedural_event_entries.clear();procedural_event_profile={};
    key_event_entries.clear();key_event_profile={};
    key_coverage_cache.clear();key_stability_entries.clear();key_coverage_profile={};
    articulated_model_observations.clear();articulated_mutation_profile={};
    mesh_revision::clear_pose_targets();
    articulated_audit_last_events=mesh_revision::pose_events();
    articulated_audit_last_pyr=mesh_revision::pose_pyr_events();
    std::vector<jkgm::articulated_3do_joint>().swap(articulated_local_rebuilt);
    direct_pose_profile={};
    clear_thing_opacity(); // levels may recycle Thing pointers/signatures
    particle_variations.clear();
    gpu_mesh_cache_peak=0;
    gpu_mesh_cache_last_trim_frame=0;
    gpu_sprite_quads.clear();
    gpu_sprite_occlusion_quad.reset();
    gpu_sprite_occlusion_quad_id=0;
    gpu_mat_residency.clear();
    ++gpu_frame_serial;
    gpu_native_stats={};
}

void jkgm::notify_native_mat_texture_uploaded()
{
    native_mat_upload_generation.fetch_add(1,std::memory_order_relaxed);
}

jkgm::native_3do_sample jkgm::consume_native_3do_sample()
{
    auto result = native_totals;
    native_totals = {};
    if(the_config && the_config->profile_renderer) {
        auto &p=direct_pose_profile;
        if(++p.frames>=120U) {
            auto const avg=[&](uint64_t ns){return double(ns)/1000.0/double(p.frames);};
            auto const &t=p.total;
            LOG_INFO("PERF direct_pose frames=",p.frames,
                     " visits=",t.visits," refresh_attempts=",t.attempts,
                     " refreshes=",t.refreshes," failures=",t.failures,
                     " already_current=",t.reused," nodes=",t.nodes,
                     " refreshed_hierarchy_nodes=",t.refresh_nodes,
                     " early_models=",p.early_models," early_nodes=",p.early_nodes,
                     " accessor_us_avg=",avg(t.accessor_ns),
                     " accessor_us_per_attempt=",t.attempts?double(t.accessor_ns)/1000.0/double(t.attempts):0.0,
                     " accessor_peak_us=",double(t.accessor_peak_ns)/1000.0,
                     " NOTE=direct_path_only;counts_are_window_totals;nodes_are_declared_hierarchy_size");
            LOG_INFO("PERF direct_pose_stages frames=",p.frames,
                     " topology_calls=",p.topology_calls," topology_us_avg=",avg(p.topology_ns),
                     " cuts_us_avg=",avg(p.cuts_ns)," matrix_validation_us_avg=",avg(p.matrix_validation_ns),
                     " stamp_us_avg=",avg(p.stamp_ns)," traversal_queue_us_avg=",avg(p.traversal_ns),
                     " mesh_queue_us_avg=",avg(p.queue_ns)," mesh_queue_calls=",p.queue_calls,
                     " traversal_other_est_us_avg=",avg(p.traversal_ns>p.queue_ns?p.traversal_ns-p.queue_ns:0),
                     " NOTE=CPU_wall;mesh_queue_nested_in_traversal;other_includes_timer_overhead");
            auto const emit=[&](char const *group,char const *bucket,direct_pose_profile_bucket const &b) {
                if(!b.visits)return;
                LOG_INFO("PERF direct_pose_bucket group=",group," bucket=",bucket,
                         " visits=",b.visits," nodes=",b.nodes," attempts=",b.attempts,
                         " refreshes=",b.refreshes," failures=",b.failures," already_current=",b.reused,
                         " refreshed_hierarchy_nodes=",b.refresh_nodes,
                         " accessor_us_avg=",avg(b.accessor_ns),
                         " accessor_us_per_attempt=",b.attempts?double(b.accessor_ns)/1000.0/double(b.attempts):0.0,
                         " accessor_peak_us=",double(b.accessor_peak_ns)/1000.0);
            };
            char const *const owners[]={"unknown","no_puppet_pointers","puppet_or_animation_present","camera_hud"};
            char const *const sizes[]={"1","2_4","5_12","13_plus"};
            char const *const projected[]={"lt_2.5pct","2.5_5pct","5_10pct","ge_10pct","unknown"};
            for(size_t i=0;i<p.owners.size();++i)emit("owner",owners[i],p.owners[i]);
            for(size_t i=0;i<p.sizes.size();++i)emit("nodes",sizes[i],p.sizes[i]);
            for(size_t i=0;i<p.projected.size();++i)emit("projected_width_est",projected[i],p.projected[i]);
            char const *const work_names[]={"no_puppet","paused","idle","active","unknown"};
            for(size_t i=0;i<p.work.size();++i) {
                auto const &b=p.work[i];
                if(!b.refreshes)continue;
                LOG_INFO("PERF direct_pose_work class=",work_names[i]," frames=",p.frames,
                    " refreshes=",b.refreshes," declared_nodes=",b.declared,
                    " reachable_nodes=",b.reachable," disconnected_nodes=",
                    b.declared>=b.reachable?b.declared-b.reachable:0,
                    " reachable_drawable_nodes=",b.drawable," active_tracks=",b.active_tracks,
                    " cursor_tracks=",b.cursor_tracks," cursor_joint_records_est=",b.cursor_joint_records,
                    " accessor_us_avg=",avg(b.accessor_ns),
                    " timed_refreshes=",b.timed_refreshes,
                    " builder_calls=",b.builder_calls," hierarchy_calls=",b.hierarchy_calls,
                    " timed_accessor_us_avg=",avg(b.timed_accessor_ns),
                    " builder_us_avg=",avg(b.builder_ns),
                    " hierarchy_us_avg=",avg(b.hierarchy_ns),
                    " builder_local_other_us_avg=",avg(b.builder_ns>=b.hierarchy_ns?b.builder_ns-b.hierarchy_ns:0),
                    " accessor_other_us_avg=",avg(b.timed_accessor_ns>=b.builder_ns?b.timed_accessor_ns-b.builder_ns:0),
                    " NOTE=successful_direct_refreshes_only;topology_before_amputation;local_other_includes_cursor_blend_matrix_and_timing_overhead");
            }
            if(the_config->profile_articulated_3do || the_config->experimental_articulated_3do) {
                auto const &a=articulated_profile;
                LOG_INFO("PERF articulated_3do frames=",p.frames,
                    " attempts=",a.attempts," ready=",a.ready,
                    " cache_hits=",a.hits," builds=",a.builds,
                    " revision_rejects=",a.revision_rejects," cache_rejects=",a.cache_rejects,
                    " single_rejects=",a.single_rejects," build_rejects=",a.build_rejects,
                    " budget_rejects=",a.budget_rejects," pose_rejects=",a.pose_rejects,
                    " declared_nodes=",a.declared," palette_joints=",a.joints,
                    " active_joints=",a.active_joints," source_groups=",a.groups,
                    " mirrored_joints=",a.mirrored," nonuniform_joints=",a.nonuniform,
                    " pose_bytes=",a.pose_bytes," theoretical_mesh_records=",a.mesh_records,
                    " acquire_us_avg=",avg(a.acquire_ns)," build_us_avg=",avg(a.build_ns),
                    " pose_us_avg=",avg(a.pose_ns)," total_us_avg=",avg(a.total_ns),
                    " budget_evictions=",a.evictions,
                    " fast_models=",a.fast_models," fast_meshes=",a.fast_meshes,
                    " fast_queue_us_avg=",avg(a.fast_queue_ns),
                    " whole_models=",a.whole_models," whole_joints=",a.whole_joints,
                    " cached_slot_models=",a.whole_cached_slot_models,
                    " skipped_inactive_slots=",a.whole_skipped_inactive_slots,
                    " whole_light_rejects=",a.whole_light_rejects," whole_other_rejects=",a.whole_other_rejects,
                    " whole_context_rejects=",a.whole_context_rejects,
                    " whole_owner_key_rejects=",a.whole_owner_key_rejects,
                    " whole_owner_eligibility_rejects=",a.whole_owner_eligibility_rejects,
                    " whole_layout_rejects=",a.whole_layout_rejects,
                    " whole_camera_rejects=",a.whole_camera_rejects,
                    " whole_material_rejects=",a.whole_material_rejects,
                    " whole_revision_rejects=",a.whole_revision_rejects,
                    " whole_capacity_rejects=",a.whole_capacity_rejects,
                    " whole_assembly_rejects=",a.whole_assembly_rejects,
                    " whole_joint_light_rejects=",a.whole_joint_light_rejects,
                    " whole_lit_models=",a.whole_lit_models,
                    " whole_lit_joints=",a.whole_lit_joints,
                    " whole_light_records=",a.whole_light_records,
                    " whole_queue_us_avg=",avg(a.whole_queue_ns),
                    " expanded_joints=",a.expanded_joints," expand_us_avg=",avg(a.expand_ns),
                    " cached_sources=",articulated_sources.size(),
                    " cached_payload_bytes=",articulated_source_bytes,
                    " NOTE=whole_packet_and_compatibility_expansion;queue_timings_nested_in_traversal;counts_window_totals;expansion_at_frame_boundary;early_skips_excluded");
                LOG_INFO("PERF articulated_model_memo frames=",p.frames,
                    " hits=",a.model_memo_hits," misses=",a.model_memo_misses,
                    " cross_frame_hits=",a.model_memo_cross_frame_hits,
                    " expirations=",a.model_memo_expirations,
                    " invalidations=",a.model_memo_invalidations,
                    " audits=",a.model_memo_audits,
                    " source_mismatches=",a.model_memo_mismatches,
                    " capacity_skips=",a.model_memo_capacity_skips,
                    " hit_us_avg=",avg(a.model_memo_hit_ns),
                    " retained=",articulated_model_memos.size(),
                    " NOTE=cross_frame_up_to_64;native_mesh_headers_and_cache_lookups_bypassed;global_mutator_epoch_conservative;full_validation_on_miss_and_expiry");
                if(the_config->experimental_articulated_3do_local_pose) {
                    auto const &l=articulated_local_profile;
                    LOG_INFO("PERF articulated_local_pose frames=",p.frames,
                        " attempts=",l.attempts," accepted=",l.accepted,
                        " owner_rejects=",l.owner_rejects," inverse_rejects=",l.inverse_rejects,
                        " budget_rejects=",l.budget_rejects," parity_rejects=",l.parity_rejects,
                        " allocations=",l.allocations," allocation_reuses=",l.reuses,
                        " evictions=",l.evictions," joints=",l.joints,
                        " extract_us_avg=",avg(l.extract_ns)," restore_us_avg=",avg(l.restore_ns),
                        " max_basis_error=",l.max_basis_error,
                        " max_translation_error=",l.max_translation_error,
                        " moved_samples=",l.moved_samples," moved_local_matches=",l.moved_local_matches,
                        " max_moved_local_delta=",l.max_moved_local_delta,
                        " retained_things=",articulated_local_poses.size(),
                        " retained_payload_bytes=",articulated_local_bytes,
                        " NOTE=live_samples_only;placement_relative;roundtrip_audit;packed_active_mask");
                }
                if(cached_draw_pose_enabled()) {
                    auto const &c=cached_draw_pose_profile;
                    LOG_INFO("PERF articulated_cached_pose frames=",p.frames,
                        " attempts=",c.attempts," acquired=",c.acquired,
                        " candidates=",c.candidates," bypasses=",c.bypasses,
                        " already_native=",c.already_native," no_anchor=",c.no_anchor,
                        " puppet_rejects=",c.puppet_rejects," tracking_rejects=",c.tracking_rejects,
                        " gap_rejects=",c.gap_rejects," stamp_rejects=",c.stamp_rejects,
                        " cut_rejects=",c.cut_rejects," matrix_rejects=",c.matrix_rejects,
                        " budget_rejects=",c.budget_rejects," queue_fallbacks=",c.queue_fallbacks,
                        " verified=",c.verified," verify_mismatches=",c.verify_mismatches,
                        " max_verify_error=",c.max_verify_error," restored_joints=",c.restored_joints,
                        " lookup_us_avg=",avg(c.lookup_ns)," acquire_us_avg=",avg(c.acquire_ns),
                        " restore_us_avg=",avg(c.restore_ns),
                        " verify_mode=",the_config->experimental_articulated_3do_cached_pose_verify,
                        " tracking_ready=",mesh_revision::pose_tracking_ready(),
                        " idle_acquired=",c.idle_acquired," idle_candidates=",c.idle_candidates,
                        " idle_bypasses=",c.idle_bypasses," idle_verified=",c.idle_verified,
                        " idle_verify_mismatches=",c.idle_verify_mismatches,
                        " procedural_rejects=",c.procedural_rejects,
                        " idle_busy=",c.idle_busy," idle_paused=",c.idle_paused,
                        " idle_frozen=",c.idle_frozen," idle_unreadable=",c.idle_unreadable,
                        " idle_resize=",c.idle_resize," procedural_samples=",c.procedural_samples,
                        " event_logs=",c.event_logs," event_logs_suppressed=",c.event_logs_suppressed,
                        " idle_abi_ready=",idle_draw_abi_matches(),
                        " idle_retained=",idle_pose_entries.size()," idle_bytes=",idle_pose_bytes,
                        " NOTE=renderer_only;no_native_stamp_writes;exact_reachable_procedural_guard;fingerprint_guard;geometry_independent");
                }
                if(articulated_mutation_audit_enabled()) {
                    auto const &a=articulated_mutation_profile;
                    auto const events=mesh_revision::pose_events(),pyr=mesh_revision::pose_pyr_events();
                    LOG_INFO("PERF articulated_mutation_audit frames=",p.frames,
                        " pose_verb_calls=",events-articulated_audit_last_events,
                        " pyr_calls=",pyr-articulated_audit_last_pyr,
                        " verb_mask=",mesh_revision::pose_registered_mask(),
                        " model_scans=",a.scans," model_scan_hits=",a.scan_hits,
                        " model_read_failures=",a.read_failures," model_initial=",a.model_initial,
                        " model_pose_changes=",a.model_pose_changes," model_layout_changes=",a.model_layout_changes,
                        " pose_with_hint=",a.pose_with_hint," pose_without_hint=",a.pose_without_hint,
                        " pose_with_mesh_epoch=",a.pose_with_mesh_epoch," mesh_epoch_same_pose=",a.mesh_epoch_same_pose,
                        " no_puppet=",a.no_puppet," paused=",a.paused," idle=",a.idle,
                        " busy=",a.busy," unknown=",a.unknown,
                        " activity_changes=",a.activity_changes," mask_changes=",a.mask_changes,
                        " source_changes=",a.source_changes," local_changes=",a.local_changes,
                        " model_invalidations=",a.model_invalidations," model_waits=",a.model_waits,
                        " settling=",a.settling," armed=",a.armed,
                        " predicted_reuses=",a.predicted," matches=",a.matches," mismatches=",a.mismatches,
                        " max_mismatch=",a.max_mismatch," model_scan_us_avg=",avg(a.model_scan_ns),
                        " event_logs=",cached_draw_pose_profile.event_logs,
                        " event_logs_suppressed=",cached_draw_pose_profile.event_logs_suppressed,
                        " audit_us_avg=",avg(a.audit_ns)," retained_models=",articulated_model_observations.size(),
                        " NOTE=live_samples_plus_model_guard;3000ms_wall_clock;stable_anchor;model_fingerprint_not_targeted_hook");
                    auto const target=mesh_revision::take_pose_target_stats();
                    LOG_INFO("PERF articulated_pose_targets frames=",p.frames,
                        " calls=",target.calls," resolved=",target.resolved,
                        " changed=",target.changed," unchanged=",target.unchanged,
                        " stack_rejects=",target.stack_rejects," target_rejects=",target.target_rejects,
                        " after_rejects=",target.after_rejects," capacity_rejects=",target.capacity_rejects,
                        " pyr_calls=",target.verb_calls[0]," pyr_resolved=",target.verb_resolved[0],
                        " pyr_changed=",target.verb_changed[0],
                        " pos_calls=",target.verb_calls[1]," pos_resolved=",target.verb_resolved[1],
                        " pos_changed=",target.verb_changed[1],
                        " pivot_calls=",target.verb_calls[5]," pivot_resolved=",target.verb_resolved[5],
                        " pivot_changed=",target.verb_changed[5],
                        " rlu_calls=",target.verb_calls[8]," rlu_resolved=",target.verb_resolved[8],
                        " rlu_changed=",target.verb_changed[8]," rlu_argc_mask=",target.rlu_argc_mask,
                        " model_matches=",a.target_matches," model_misses=",a.target_misses,
                        " misses_with_mesh_epoch=",a.target_misses_mesh_epoch,
                        " target_only=",a.target_only," observed_changes=",a.target_changes_observed,
                        " change_intervals=",a.target_change_intervals,
                        " identity_changes=",a.target_identity_changes,
                        " tracked_models=",mesh_revision::pose_target_count(),
                        " NOTE=read_only_decoder;per_node_before_after;fingerprint_authoritative;no_pose_reuse");
                    articulated_audit_last_events=events;articulated_audit_last_pyr=pyr;
                }
                trim_articulated_profile_sources();
            }
            if(animation_fps_limit() && the_config->profile_articulated_3do) {
                auto const &l=limited_pose_profile;
                LOG_INFO("PERF animation_fps_limit frames=",p.frames," limit=",animation_fps_limit(),
                    " attempts=",l.attempts," bypasses=",l.bypasses," refreshes=",l.refreshes,
                    " due=",l.due," no_anchor=",l.no_anchor," guard_rejects=",l.guard_rejects,
                    " native_current=",l.native_current," queue_fallbacks=",l.queue_fallbacks,
                    " retained_in_interval=",l.retained_in_interval,
                    " sampled_with_native_stale=",l.refreshed_native_stale,
                    " capture_skipped_native_current=",l.refresh_skipped_native_current,
                    " captured_world_parity_rejects=",l.captured_world_parity_rejects,
                    " transition_checks=",l.transition_checks,
                    " transition_joints=",l.transition_joint_checks,
                    " transition_alias_candidates=",l.transition_alias_candidates,
                    " transition_packet_mismatches=",l.transition_packet_mismatches,
                    " transition_no_packet=",l.transition_without_packet,
                    " transition_max_packet_translation=",l.transition_max_packet_translation,
                    " transition_max_packet_basis=",l.transition_max_packet_basis,
                    " budget_rejects=",l.budget_rejects," restored_joints=",l.restored_joints,
                    " lookup_us_avg=",double(l.lookup_ns)/1000.0/p.frames,
                    " acquire_us_avg=",double(l.acquire_ns)/1000.0/p.frames,
                    " retained=",limited_pose_entries.size()," bytes=",limited_pose_bytes,
                    " NOTE=renderer_only;native_current_preferred;exact_cache_precedes_limiter");
                LOG_INFO("PERF animation_fps_early frames=",p.frames,
                    " attempts=",l.early_attempts," hits=",l.early_hits,
                    " due=",l.early_due," guard_invalidations=",l.early_guards,
                    " source_misses=",l.early_source_misses,
                    " queue_rejects=",l.early_queue_rejects,
                    " local_builds=",l.early_local_builds,
                    " local_hits=",l.early_local_hits,
                    " world_builds=",l.early_world_builds,
                    " world_hits=",l.early_world_hits,
                    " cpu_us_avg=",double(l.early_ns)/1000.0/p.frames,
                    " NOTE=early_compact_articulated;local_GPU_palette_if_enabled_and_parity_checked;CPU_world_for_culling;no_native_pose_or_KEY_cursor_revalidation_between_samples");
            }
            limited_pose_profile={};
            report_procedural_event_audit(p.frames);
            report_key_event_audit(p.frames);
            report_key_coverage(p.frames);
            cached_draw_pose_profile={};
            articulated_mutation_profile={};
            articulated_local_profile={};
             if(the_config->profile_articulated_3do) {
                auto const &s=prepared_pose_profile;
                LOG_INFO("PERF articulated_prepared_pose",
                    " deferred=",s.deferred," materialized=",s.materialized,
                    " materialized_joints=",s.restored_joints," local_builds=",s.local_builds,
                    " local_hits=",s.local_hits," world_hits=",s.world_hits," world_builds=",s.world_builds,
                    " world_joints=",s.world_joints," budget_rejects=",s.budget_rejects,
                    " source_memo_evictions=",s.source_memo_evictions,
                    " prepare_us_total=",double(s.prepare_ns)/1000.0,
                    " restore_us_total=",double(s.restore_ns)/1000.0,
                    " retained=",prepared_pose_memos.size()," bytes=",prepared_pose_bytes);
             }
             prepared_pose_profile={};
             articulated_profile={};
            p={};
        }
    } else {direct_pose_profile={};articulated_profile={};articulated_local_profile={};limited_pose_profile={};
        cached_draw_pose_profile={};
        procedural_event_entries.clear();procedural_event_profile={};
        // These KEY maps are production inputs, not profiling state.
        // Level reset and periodic expiry own their lifetime.
        key_event_profile={};key_coverage_profile={};
        articulated_mutation_profile={};
        articulated_audit_last_events=mesh_revision::pose_events();
        articulated_audit_last_pyr=mesh_revision::pose_pyr_events();}
    return result;
}
bool jkgm::native_3do_available()
{
    return native_3do_hooks_active && the_config->profile_renderer;
}


// Extended JK23 SPR orientation: intercept only the native sprite draw routine,
// then adjust the already constructed 4 camera-space vertices immediately before
// clipping. This retains JK's existing MAT/UV/lighting/cel handling and does
// not intercept primitives belonging to level surfaces, models, or particles.
namespace {
    using native_sprite_fn = int (__cdecl *)(void *,void *);
    using native_sprite_mid_fn = void (__cdecl *)();
    constexpr uintptr_t sprite_draw_addr=0x0046CF40U;
    // Verified against jkgm(5).exe rdSprite_Draw: copy rdThing+0x2c
    // into rdProcEntry+0x30. The two structures have different offsets.
    constexpr uintptr_t sprite_native_cel_copy_addr=0x0046D359U;
    constexpr uint8_t sprite_native_cel_copy_bytes[]{
        0x8b,0x51,0x2c,0x8b,0x4f,0x60,0x89,0x56,0x30
    };
    constexpr uintptr_t sprite_preclip_addr=0x0046D182U;
    // JK23: rdCache_AddProcFace records a completed proc-face at
    // [0x86ede0 + 0x6c*index]. The cache converter's 0x43b6f9 cmp
    // immediately follows selection of the native 90/255 alpha.
    constexpr uintptr_t sprite_addproc_addr=0x0043B240U;
    constexpr uintptr_t sprite_alpha_mid_addr=0x0043B6F9U;
    // Verified directly against the supported patched JK23 executables:
    // rdCache_DrawRenderList (0x43C590) is not CALLED by the inlined cache
    // converter. Both the old address 0x5753E8 (triangle count) and
    // 0x6353F8 (triangle buffer) were incorrect for the vertex marker.
    // Hook the actual std3D_AddRenderListVertices submission instead.
    constexpr uintptr_t sprite_hw_upload_addr=0x00429C60U;
    constexpr uintptr_t sprite_hw_buffer_addr=0x0063A400U;
    constexpr uintptr_t sprite_hw_vertex_count_addr=0x005F53F0U;
    // The supported patched executables redirect this function to
    // the extended vertex upload implementation through a rel32 JMP.
    constexpr uint8_t sprite_hw_upload_bytes[]={
        0xe9,0x1d,0x72,0x4d,0x00
    };
    constexpr uintptr_t sprite_proc_count_addr=0x0086EDC0U;
    constexpr uintptr_t sprite_proc_base_addr=0x0086EDE0U;
    constexpr size_t sprite_proc_stride=0x6cU;
    constexpr uint8_t sprite_addproc_bytes[]={
        0x55,0x8b,0xec,0x83,0xec,0x18,0xa1,0xc0,0xed,0x86,0x00
    };
    constexpr uint8_t sprite_alpha_mid_bytes[]={
        0x81,0xf9,0xff,0x00,0x00,0x00
    };
    // Preserve frustum bounds when SetSpriteInfo enlarges an individual Thing.
    constexpr uintptr_t sprite_frustum_addr=0x004758D0U;
    constexpr uint8_t sprite_frustum_bytes[]={
        0x83,0xec,0x0c,0x8b,0x54,0x24,0x14,0x8b
    };
    // rdSprite_NewEntry writes type to +0x20; sithSprite_Load overwrites it
    // with the World SPRITES array index. Capture the authored argument.
    using native_sprite_newentry_fn=int(__cdecl *)(
        void *,char const *,int,char const *,float,float,int,int,int,float,
        void const *);
    using native_sprite_free_fn=void(__cdecl *)(void *);
    constexpr uintptr_t sprite_newentry_addr=0x0046CC70U;
    constexpr uintptr_t sprite_free_addr=0x0046CE70U;
    constexpr uintptr_t sprite_freeentry_addr=0x0046CEE0U;
    constexpr uint8_t sprite_newentry_bytes[]={
        0x8b,0x44,0x24,0x08,0x83,0xec,0x10,0x85,0xc0
    };
    constexpr uint8_t sprite_free_bytes[]={
        0x56,0x8b,0x74,0x24,0x08,0x85,0xf6,0x74,0x62
    };
    constexpr uint8_t sprite_freeentry_bytes[]={
        0x56,0x8b,0x74,0x24,0x08,0x8b,0x86,0x9c,0x00,0x00,0x00
    };
    jkgm::sprite_type_registry sprite_types;
    jkgm::sprite_instance_registry sprite_instances;
    jkgm::thing_opacity_registry thing_opacity_instances;
    void clear_thing_opacity() {thing_opacity_instances.clear();}
    // Thing pointer + engine signature survives slot reuse without leaking
    // a fade onto the next owner of the same SithThing allocation.
    jkgm::thing_opacity_state sample_thing_opacity(void const *thing)
    {
        if(!thing || !gpu_span_readable(thing,0xc8U))return {};
        auto const *p=static_cast<uint8_t const *>(thing);
        uint32_t type=0,rd_type=0,signature=0;
        std::memcpy(&type,p+0x0cU,4U);
        std::memcpy(&rd_type,p+0xc4U,4U);
        if(!jkgm::thing_opacity_supported_type(type,rd_type))return {};
        std::memcpy(&signature,p+0x74U,4U);
        return thing_opacity_instances.sample(thing,signature,jkgm::game_clock_ms());
    }
    std::unordered_set<uint64_t> sprite_decal_diagnostic_keys;
    native_sprite_newentry_fn RealNativeSpriteNewEntry=
        reinterpret_cast<native_sprite_newentry_fn>(sprite_newentry_addr);
    native_sprite_free_fn RealNativeSpriteFree=
        reinterpret_cast<native_sprite_free_fn>(sprite_free_addr);
    native_sprite_free_fn RealNativeSpriteFreeEntry=
        reinterpret_cast<native_sprite_free_fn>(sprite_freeentry_addr);

    // JK23: sithSprite_Load reads ONE 11-field line. Extended SPRs keep
    // that native first resource, with additional variants loaded once and
    // selected when sithThing_SetThingBasedOn creates each Thing.
    constexpr uintptr_t sprite_load_addr=0x004F2620U;
    constexpr uintptr_t sprite_free_world_addr=0x004F25A0U;
    constexpr uintptr_t sprite_clone_thing_addr=0x004CDB70U;
    constexpr uintptr_t sprite_world_loading_ptr=0x00833A18U;
    constexpr uintptr_t sprite_config_arg_count=0x008607E0U;
    constexpr uintptr_t sprite_config_arg_first=0x008607E8U;
    constexpr uint8_t sprite_load_bytes[]={
        0xa1,0xd8,0x2f,0x85,0x00,0x81,0xec,0xc4,0x00,0x00,0x00
    };
    constexpr uint8_t sprite_free_world_bytes[]={
        0x56,0x8b,0x74,0x24,0x08,0x8b,0x46,0x74
    };
    constexpr uint8_t sprite_clone_thing_bytes[]={
        0x83,0xec,0x0c,0x53,0x8b,0x5c,0x24,0x14
    };
    constexpr size_t native_sprite_entry_size=0xACU;
    using sprite_load_fn=void *(__cdecl *)(char const *);
    using sprite_free_world_fn=void (__cdecl *)(void *);
    using sprite_clone_thing_fn=void *(__cdecl *)(void *,void const *);
    using sprite_conf_open_fn=int (__cdecl *)(char const *);
    using sprite_conf_read_fn=int (__cdecl *)();
    using sprite_conf_close_fn=void (__cdecl *)();
    sprite_load_fn RealSithSpriteLoad=
        reinterpret_cast<sprite_load_fn>(sprite_load_addr);
    sprite_free_world_fn RealSithSpriteFreeWorld=
        reinterpret_cast<sprite_free_world_fn>(sprite_free_world_addr);
    sprite_clone_thing_fn RealSithThingClone=
        reinterpret_cast<sprite_clone_thing_fn>(sprite_clone_thing_addr);
    sprite_conf_open_fn SpriteConfigOpen=
        reinterpret_cast<sprite_conf_open_fn>(0x00431210U);
    sprite_conf_read_fn SpriteConfigRead=
        reinterpret_cast<sprite_conf_read_fn>(0x00431880U);
    sprite_conf_close_fn SpriteConfigClose=
        reinterpret_cast<sprite_conf_close_fn>(0x004315D0U);

    struct sprite_variant_group {
        void *world=nullptr;
        std::vector<std::unique_ptr<std::array<uint8_t,native_sprite_entry_size>>> owned;
        std::vector<void *> choices; // first = the normal world-owned sprite
    };
    std::unordered_map<void *,sprite_variant_group> sprite_variant_groups;
    std::unordered_map<void *,void *> sprite_variant_roots;
    std::mt19937 sprite_variant_rng{
        static_cast<uint32_t>(GetTickCount()^GetCurrentProcessId()^0xC053F123U)
    };

    bool read_sprite_variant_fields(jkgm::sprite_variant_spec &out)
    {
        if(!gpu_span_readable(reinterpret_cast<void const *>(
                sprite_config_arg_count),4))return false;
        uint32_t count=0;
        std::memcpy(&count,reinterpret_cast<void const *>(
                    sprite_config_arg_count),4);
        if(count<11 || count>64)return false;
        std::array<std::string,11> fields;
        for(size_t i=0;i<fields.size();++i) {
            uint32_t address=0;
            auto const ptr=sprite_config_arg_first+i*8U;
            if(!gpu_span_readable(reinterpret_cast<void const *>(ptr),4))
                return false;
            std::memcpy(&address,reinterpret_cast<void const *>(ptr),4);
            if(!gpu_span_readable(reinterpret_cast<void const *>(
                    uintptr_t(address)),128))
                return false;
            auto const *value=reinterpret_cast<char const *>(uintptr_t(address));
            size_t len=0;
            while(len<128 && value[len])++len;
            if(len==128)return false;
            fields[i].assign(value,len);
        }
        return jkgm::parse_sprite_variant(fields,out);
    }

    void release_sprite_variants(void *world)
    {
        for(auto it=sprite_variant_groups.begin();
            it!=sprite_variant_groups.end();) {
            if(world && it->second.world!=world) {++it;continue;}
            for(size_t n=1;n<it->second.choices.size();++n) {
                void *variant=it->second.choices[n];
                sprite_variant_roots.erase(variant);
                sprite_types.forget(variant);
                RealNativeSpriteFreeEntry(variant);
            }
            sprite_variant_roots.erase(it->first);
            it=sprite_variant_groups.erase(it);
        }
    }

    void *__cdecl HookedSithSpriteLoad(char const *name)
    {
        // Native Open/Close can reuse the conffile token backing 'name'.
        // Capture the request before letting the native parser run.
        std::string const sprite_name=name?name:"";
        void *base=RealSithSpriteLoad(name);
        if(!base || !name || sprite_variant_groups.count(base) ||
           !gpu_span_readable(base,native_sprite_entry_size))
            return base;
        // Missing names may resolve to default.spr. Do not manufacture
        // variants for an unrelated fallback resource.
        char const *loaded=static_cast<char const *>(base);
        if(_stricmp(loaded,sprite_name.c_str())!=0)return base;
        uint32_t world_address=0;
        if(!gpu_span_readable(reinterpret_cast<void const *>(
               sprite_world_loading_ptr),4))return base;
        std::memcpy(&world_address,reinterpret_cast<void const *>(
                    sprite_world_loading_ptr),4);
        if(!jkgm::decal_native_address_ok(world_address))return base;

        char path[160]{};
        int const n=std::snprintf(path,sizeof(path),"misc\\spr\\%s",sprite_name.c_str());
        if(n<=0 || static_cast<size_t>(n)>=sizeof(path) ||
           !SpriteConfigOpen(path))return base;
        std::vector<jkgm::sprite_variant_spec> specs;
        specs.reserve(8);
        constexpr size_t max_entries=64;
        bool malformed=false;
        while(SpriteConfigRead()) {
            jkgm::sprite_variant_spec entry{};
            if(!read_sprite_variant_fields(entry)) {
                malformed=true;
                break;
            }
            specs.emplace_back(std::move(entry));
            if(specs.size()>=max_entries)break;
        }
        SpriteConfigClose();
        if(malformed) {
            if(the_config && the_config->profile_renderer)
                LOG_WARNING("SPR multi-entry rejected invalid line: ",sprite_name);
            return base;
        }
        if(specs.size()<2)return base;

        sprite_variant_group group{};
        group.world=reinterpret_cast<void *>(uintptr_t(world_address));
        group.choices.push_back(base);
        // Native rdSprite_NewEntry loads shared MATs and owns its own
        // UV/face arrays. Every extra resource is created exactly once.
        for(size_t i=1;i<specs.size();++i) {
            auto entry=std::make_unique<
                std::array<uint8_t,native_sprite_entry_size>>();
            entry->fill(0);
            auto const &v=specs[i];
            float const offset[3]{v.offset[0],v.offset[1],v.offset[2]};
            if(!RealNativeSpriteNewEntry(entry->data(),sprite_name.c_str(),int(v.type),
                  v.material.c_str(),v.width,v.height,v.geometry,
                  v.lighting,v.texture,v.extra_light,offset)) {
                // Failed partial allocations must also be released.
                sprite_types.forget(entry->data());
                RealNativeSpriteFreeEntry(entry->data());
                continue;
            }
            // The trampoline bypasses HookedSpriteNewEntry, so manually
            // retain each alternative's authored mode for rendering.
            sprite_types.remember(entry->data(),v.type,
                                  reinterpret_cast<char const *>(entry->data()));
            group.choices.push_back(entry->data());
            group.owned.emplace_back(std::move(entry));
        }
        if(group.choices.size()<2)return base;
        sprite_variant_roots[base]=base;
        for(size_t i=1;i<group.choices.size();++i)
            sprite_variant_roots[group.choices[i]]=base;
        if(the_config && the_config->profile_renderer_verbose)
            LOG_INFO("SPR variants name=",sprite_name,
                     " entries=",group.choices.size(),
                     " shared_resources=1");
        sprite_variant_groups.emplace(base,std::move(group));
        return base;
    }

    void __cdecl HookedSithSpriteFreeWorld(void *world)
    {
        jkgm::get_color_lut_controls().release_world(uint32_t(reinterpret_cast<uintptr_t>(world)));
        RealSithSpriteFreeWorld(world);
        release_sprite_variants(world);
    }

    // Native JKGM v2.3 addresses verified against jkgm(5).exe.
    // sithThing_ParseArg handles both JKL template parameters and ordinary
    // placed Thing parameters. sithTemplate_Parse copies its temporary Thing
    // after parsing; intercept its result so no stack-Thing colors escape.
    constexpr uintptr_t light_rgb_parse_addr=0x004CEE70U;
    constexpr uintptr_t light_rgb_template_addr=0x004DE1C0U;
    constexpr uint8_t light_rgb_parse_bytes[]{
        0x8b,0x0d,0xf0,0x26,0x83,0x00,0x53,0x8b
    };
    constexpr uint8_t light_rgb_template_bytes[]{
        0xa1,0xe8,0x07,0x86,0x00,0x81,0xec,0xb0,0x02,0x00,0x00
    };
    struct native_thing_parameter {
        char const *key;
        char const *value;
    };
    static_assert(sizeof(native_thing_parameter)==8U,
                  "JKGM stdConffile Arg must have two 32-bit pointers");
    using native_thing_parse_fn=int(__cdecl *)(native_thing_parameter*,void*);
    using native_template_parse_fn=void *(__cdecl *)(void*);
    native_thing_parse_fn RealThingParseArg=reinterpret_cast<
        native_thing_parse_fn>(light_rgb_parse_addr);
    native_template_parse_fn RealThingTemplateParse=reinterpret_cast<
        native_template_parse_fn>(light_rgb_template_addr);
    bool thing_light_rgb_hooks_active=false;
    bool thing_light_clone_hook_active=false;
    struct pending_template_color {
        bool active=false;
        bool explicit_color=false;
        bool explicit_lod_bias=false;
        float lod_bias=1.0f;
        jkgm::particle_parameters particle{};
        jkgm::thing_light_rgb::rgb color=jkgm::thing_light_rgb::white;
    };
    thread_local pending_template_color active_light_rgb_template{};
    double light_rgb_clock_now() {
        return jkgm::game_clock_now();
    }
    uint32_t light_rgb_thing_signature(void const *ptr) {
        uint32_t signature=0U;
        if(ptr && gpu_span_readable(ptr,0x78U))
            std::memcpy(&signature,static_cast<uint8_t const *>(ptr)+0x74U,4U);
        return signature;
    }
    // Template RGB may be authored in Static.jkl, then inherited through
    // several JKL templates. Follow native pTemplate pointers rather than
    // relying solely on every intermediate template having a sidecar entry.
    bool light_rgb_template_ancestor(uintptr_t thing,
                                     jkgm::thing_light_rgb::rgb &color,
                                     double now,
                                     uintptr_t *matched_source=nullptr) {
        auto &registry=jkgm::thing_light_rgb::get_registry();
        uintptr_t cursor=thing;
        for(unsigned depth=0;depth<32U;++depth) {
            if(cursor<0x10000U ||
               !gpu_span_readable(reinterpret_cast<void const *>(cursor),
                                  0x7cU))
                break;
            uint32_t parent=0U;
            std::memcpy(&parent,reinterpret_cast<void const *>(cursor+0x78U),
                        sizeof(parent));
            if(parent<0x10000U || uintptr_t(parent)==cursor)break;
            if(registry.get(parent,light_rgb_thing_signature(
                                reinterpret_cast<void const *>(uintptr_t(parent))),
                            color,now)) {
                if(matched_source)*matched_source=uintptr_t(parent);
                return true;
            }
            cursor=parent;
        }
        return false;
    }
    // rgb=(r/g/b) with finite 0..1 floats. lightrgb=(0/0/0)
    // intentionally means white, as does any achromatic color.
    bool light_rgb_parse_parameter(char const *value,
                                   jkgm::thing_light_rgb::rgb &rgb) {
        if(!value || !gpu_span_readable(value,2U))return false;
        // Use strtof and check every delimiter explicitly. MSVC treats
        // sscanf as unsafe (C4996), while sscanf_s can reject %n; neither
        // gives us reliable validation of the entire "(r/g/b)" input.
        char const *cursor=value;
        auto whitespace=[&]() {
            while(*cursor==' ' || *cursor=='\t' ||
                  *cursor=='\r' || *cursor=='\n')++cursor;
        };
        whitespace();
        if(*cursor!='(')return false;
        ++cursor;
        std::array<float,3> channels{};
        for(unsigned i=0;i<3U;++i) {
            whitespace();
            char *end=nullptr;
            channels[i]=std::strtof(cursor,&end);
            if(end==cursor)return false;
            cursor=end;
            whitespace();
            if(*cursor!=(i<2U?'/':')'))return false;
            ++cursor;
        }
        whitespace();
        if(*cursor!='\0')return false;
        return jkgm::thing_light_rgb::normalize(channels,rgb);
    }
    bool lod_bias_template_ancestor(uintptr_t thing,float &bias) {
        auto &registry=jkgm::get_thing_lod_bias_registry();
        uintptr_t cursor=thing;
        for(unsigned depth=0;depth<32U;++depth) {
            if(cursor<0x10000U ||
               !gpu_span_readable(reinterpret_cast<void const *>(cursor),0x7cU))break;
            uint32_t parent=0U;
            std::memcpy(&parent,reinterpret_cast<void const *>(cursor+0x78U),4U);
            if(parent<0x10000U || uintptr_t(parent)==cursor)break;
            if(registry.get(parent,light_rgb_thing_signature(
                reinterpret_cast<void const *>(uintptr_t(parent))),bias))return true;
            cursor=parent;
        }
        return false;
    }
    // Resolve sparse authored overrides in nearest-parent order. The native
    // pTemplate field is already used by the LightRGB/LOD parser and clone
    // bridge. A renderer reset must NOT discard template parameters.
    jkgm::particle_parameters particle_parameters_for(uintptr_t thing,
        uint32_t signature,bool include_self=true)
    {
        jkgm::particle_parameters result{};
        if(particle_parameters_registry.empty())return result;
        if(include_self)
            particle_parameters_registry.get(thing,signature,result);
        uintptr_t cursor=thing;
        for(unsigned depth=0;depth<32U &&
                result.authored!=jkgm::particle_parameters::all;++depth) {
            if(cursor<0x10000U ||
               !gpu_span_readable(reinterpret_cast<void const *>(cursor),0x7cU))break;
            uint32_t parent=0U;
            std::memcpy(&parent,reinterpret_cast<void const *>(cursor+0x78U),4);
            if(parent<0x10000U || uintptr_t(parent)==cursor)break;
            jkgm::particle_parameters inherited{};
            if(particle_parameters_registry.get(parent,light_rgb_thing_signature(
                    reinterpret_cast<void const *>(uintptr_t(parent))),inherited))
                result.inherit_missing(inherited);
            cursor=parent;
        }
        return result;
    }
    bool particle_parameter_key(char const *key,jkgm::particle_parameter &field)
    {
        if(!key)return false;
        auto const match=[&](char const *name,size_t n) {
            return gpu_span_readable(key,n) && _strnicmp(key,name,n)==0;
        };
        if(match("sizerange",10U))field=jkgm::particle_parameter::size;
        else if(match("rollrange",10U))field=jkgm::particle_parameter::roll;
        else if(match("stretch",8U))field=jkgm::particle_parameter::stretch;
        else if(match("stretchlimit",13U))field=jkgm::particle_parameter::limit;
        else if(match("opacitycurve",13U))field=jkgm::particle_parameter::opacity_curve;
        else if(match("scalecurve",11U))field=jkgm::particle_parameter::scale_curve;
        else if(match("curvepeak",10U))field=jkgm::particle_parameter::curve_peak;
        else if(match("curvetension",13U))field=jkgm::particle_parameter::curve_tension;
        else return false;
        return true;
    }
    bool particle_parse_parameter_value(char const *value,jkgm::particle_parameter key,
        jkgm::particle_parameters &parameters)
    {
        if(!value)return false;
        char buffer[64]{};
        for(size_t i=0;i<sizeof(buffer);++i) {
            if(!gpu_span_readable(value+i,1U))return false;
            buffer[i]=value[i];
            if(!buffer[i])return jkgm::parse_particle_parameter(buffer,key,parameters);
        }
        return false;
    }
    int __cdecl HookedThingParseArg(native_thing_parameter *arg,void *thing)
    {
        jkgm::particle_parameter particle_key{};
        if(native_particle_layout_verified && arg && thing &&
           gpu_span_readable(arg,sizeof(*arg)) &&
           particle_parameter_key(arg->key,particle_key)) {
            auto const address=reinterpret_cast<uintptr_t>(thing);
            uint32_t const signature=light_rgb_thing_signature(thing);
            auto parameters=active_light_rgb_template.active?
                active_light_rgb_template.particle:jkgm::particle_parameters{};
            if(!active_light_rgb_template.active)
                particle_parameters_registry.get(address,signature,parameters);
            if(!particle_parse_parameter_value(arg->value,particle_key,parameters)) {
                LOG_WARNING("JKGM particle parameter rejected: ",arg->key);
                return 0;
            }
            if(active_light_rgb_template.active)
                active_light_rgb_template.particle=parameters;
            else if(!particle_parameters_registry.set(address,signature,parameters)) {
                LOG_WARNING("JKGM particle parameter registry full");
                return 0;
            }
            return 1;
        }
        if(arg && thing && gpu_span_readable(arg,sizeof(*arg)) &&
           arg->key && gpu_span_readable(arg->key,8U) &&
           _stricmp(arg->key,"lodbias")==0) {
            float bias=1.0f;
            if(!arg->value || !gpu_span_readable(arg->value,1U) ||
               !jkgm::parse_lod_bias(arg->value,bias)) {
                LOG_WARNING("JKGM lodbias rejected: expected finite nonnegative float");
                return 0;
            }
            if(active_light_rgb_template.active) {
                active_light_rgb_template.explicit_lod_bias=true;
                active_light_rgb_template.lod_bias=bias;
            } else {
                jkgm::get_thing_lod_bias_registry().set(
                    reinterpret_cast<uintptr_t>(thing),
                    light_rgb_thing_signature(thing),bias);
            }
            return 1;
        }
        if(arg && thing && gpu_span_readable(arg,sizeof(*arg)) &&
           arg->key && gpu_span_readable(arg->key,9U) &&
           _stricmp(arg->key,"lightrgb")==0) {
            jkgm::thing_light_rgb::rgb rgb{};
            if(!light_rgb_parse_parameter(arg->value,rgb)) {
                LOG_WARNING("JKGM lightrgb rejected: expected (r/g/b), "
                            "finite channels 0..1");
                return 0;
            }
            if(the_config && the_config->profile_renderer_verbose)
                LOG_INFO("THING LIGHT RGB argument: template=",
                         active_light_rgb_template.active,
                         " rgb=",rgb[0],"/",rgb[1],"/",rgb[2]);
            if(active_light_rgb_template.active) {
                active_light_rgb_template.explicit_color=true;
                active_light_rgb_template.color=rgb;
            } else {
                jkgm::thing_light_rgb::get_registry().set(
                    reinterpret_cast<uintptr_t>(thing),
                    light_rgb_thing_signature(thing),false,rgb,
                    0.0,light_rgb_clock_now());
            }
            return 1;
        }
        return RealThingParseArg(arg,thing);
    }
    void *__cdecl HookedThingTemplateParse(void *world)
    {
        auto const previous=active_light_rgb_template;
        active_light_rgb_template={};
        active_light_rgb_template.active=true;
        void *result=RealThingTemplateParse(world);
        auto const pending=active_light_rgb_template;
        active_light_rgb_template=previous;
        if(!result || !gpu_span_readable(result,0x7cU))return result;
        auto &registry=jkgm::thing_light_rgb::get_registry();
        // The authoritative static-JKL distinction is the SithWorld flag,
        // not an inferred 0x8000 template index (which is only a hint).
        // Also validate against the native static-world global for JKGM.
        uint32_t template_index=0U,world_flags=0U,static_world=0U;
        std::memcpy(&template_index,
                    static_cast<uint8_t const *>(result)+4U,4U);
        if(world && gpu_span_readable(world,sizeof(world_flags)))
            std::memcpy(&world_flags,world,sizeof(world_flags));
        if(gpu_span_readable(reinterpret_cast<void const *>(
                 jkgm::engine_material_debug::static_world_global),4U))
            std::memcpy(&static_world,reinterpret_cast<void const *>(
                jkgm::engine_material_debug::static_world_global),4U);
        bool const static_template=(world_flags&1U)!=0U ||
            (static_world!=0U && static_world==uintptr_t(world));
        if(static_template)
            registry.prepare_static_world(reinterpret_cast<uintptr_t>(world));
        else registry.prepare_world(reinterpret_cast<uintptr_t>(world));
        auto &lod_registry=jkgm::get_thing_lod_bias_registry();
        lod_registry.prepare_world(reinterpret_cast<uintptr_t>(world),static_template);
        if(native_particle_layout_verified) {
            particle_parameters_registry.prepare_world(
                reinterpret_cast<uintptr_t>(world),static_template);
            auto parameters=pending.particle;
            parameters.inherit_missing(particle_parameters_for(
                reinterpret_cast<uintptr_t>(result),0U,false));
            if(!particle_parameters_registry.set(reinterpret_cast<uintptr_t>(result),
                    0U,parameters,true,static_template))
                LOG_WARNING("JKGM particle template parameter registry full");
        }
        float bias=pending.lod_bias;
        if(pending.explicit_lod_bias ||
           lod_bias_template_ancestor(reinterpret_cast<uintptr_t>(result),bias))
            lod_registry.set(reinterpret_cast<uintptr_t>(result),0U,bias,true,static_template);
        else lod_registry.erase(reinterpret_cast<uintptr_t>(result));
        jkgm::thing_light_rgb::rgb rgb{};
        bool have=pending.explicit_color;
        if(have)rgb=pending.color;
        else have=light_rgb_template_ancestor(
            reinterpret_cast<uintptr_t>(result),rgb,light_rgb_clock_now());
        if(have)
            registry.set(reinterpret_cast<uintptr_t>(result),0U,true,rgb,
                         0.0,light_rgb_clock_now(),static_template);
        if(the_config && the_config->profile_renderer_verbose) {
            static unsigned count=0U;
            if((have || (static_template && count<8U)) && count++<96U)
                LOG_INFO("THING LIGHT RGB template: static=",static_template,
                         " world_flags=",world_flags,
                         " idx=",template_index,
                         " explicit=",pending.explicit_color,
                         " color=",have ? rgb[0]:1.f,"/",
                                  have ? rgb[1]:1.f,"/",
                                  have ? rgb[2]:1.f);
        }
        return result;
    }

    void *__cdecl HookedSithThingClone(void *thing,void const *source)
    {
        void *result=RealSithThingClone(thing,source);
        if(thing && source && !active_light_rgb_template.active) {
            auto &lod_registry=jkgm::get_thing_lod_bias_registry();
            float bias=1.0f;
            auto const source_address=reinterpret_cast<uintptr_t>(source);
            if(lod_registry.get(source_address,light_rgb_thing_signature(source),bias) ||
               lod_bias_template_ancestor(source_address,bias))
                lod_registry.set(reinterpret_cast<uintptr_t>(thing),
                    light_rgb_thing_signature(thing),bias);
            else lod_registry.erase(reinterpret_cast<uintptr_t>(thing));
            auto &registry=jkgm::thing_light_rgb::get_registry();
            auto const now=light_rgb_clock_now();
            jkgm::thing_light_rgb::rgb color{};
            uintptr_t rgb_source=reinterpret_cast<uintptr_t>(source);
            bool have=registry.get(rgb_source,
                light_rgb_thing_signature(source),color,now);
            if(!have)have=light_rgb_template_ancestor(
                rgb_source,color,now,&rgb_source);
            // inherit() snapshots the exact interpolated color rather than
            // renormalizing a partially faded hue.
            if(have)registry.inherit(
                reinterpret_cast<uintptr_t>(thing),
                light_rgb_thing_signature(thing),rgb_source,now);
            else registry.erase(reinterpret_cast<uintptr_t>(thing));
        }
        if(!thing || !source || !gpu_span_readable(thing,0xCCU))
            return result;
        auto *rd=static_cast<uint8_t *>(thing)+0xC4U;
        uint32_t kind=0,source_sprite=0;
        std::memcpy(&kind,rd,4);
        if(kind!=4U)return result; // RD_THING_SPRITE3
        std::memcpy(&source_sprite,rd+4,4);
        auto const root=sprite_variant_roots.find(
            reinterpret_cast<void *>(uintptr_t(source_sprite)));
        if(root==sprite_variant_roots.end())return result;
        auto const group=sprite_variant_groups.find(root->second);
        if(group==sprite_variant_groups.end() ||
           group->second.choices.size()<2)return result;
        size_t const choice=jkgm::choose_sprite_variant(
            group->second.choices.size(),sprite_variant_rng);
        uint32_t const selected=static_cast<uint32_t>(
            reinterpret_cast<uintptr_t>(group->second.choices[choice]));
        std::memcpy(rd+4,&selected,4);
        return result;
    }


    int __cdecl HookedSpriteNewEntry(
        void *sprite,char const *name,int authored_type,char const *material,
        float width,float height,int geometry,int light,int tex,float extra,
        void const *offset)
    {
        int const ok=RealNativeSpriteNewEntry(
            sprite,name,authored_type,material,width,height,geometry,light,tex,
            extra,offset);
        if(ok && gpu_span_readable(sprite,32))
            sprite_types.remember(sprite,static_cast<uint32_t>(authored_type),
                                  static_cast<char const *>(sprite));
        else sprite_types.forget(sprite);
        return ok;
    }
    void __cdecl HookedSpriteFreeEntry(void *sprite)
    {
        gpu_sprite_quads.erase(reinterpret_cast<uintptr_t>(sprite));
        sprite_types.forget(sprite);
        RealNativeSpriteFreeEntry(sprite);
    }
    void __cdecl HookedSpriteFree(void *sprite)
    {
        gpu_sprite_quads.erase(reinterpret_cast<uintptr_t>(sprite));
        sprite_types.forget(sprite);
        RealNativeSpriteFree(sprite);
    }

    constexpr uint8_t sprite_draw_bytes[]={
        0xa1,0x18,0xa4,0x73,0x00,0x8b,0x4c,0x24,0x08
    };
    constexpr uint8_t sprite_preclip_bytes[]={
        0x8b,0x4c,0x24,0x10,0x89,0x46,0x10,0x85,0xc9
    };
    native_sprite_fn RealNativeSprite=
        reinterpret_cast<native_sprite_fn>(sprite_draw_addr);
    native_sprite_mid_fn RealSpritePreclip=
        reinterpret_cast<native_sprite_mid_fn>(sprite_preclip_addr);
    bool native_sprite_hook_active=false;
    jkgm::native_sprite_sample native_sprite_totals{};
    bool sprite_variant_hooks_active=false;
    bool sprite_frustum_hook_active=false;
    bool sprite_alpha_hook_active=false;
    using sprite_hw_upload_fn=int(__cdecl *)(void const *,uint32_t);
    sprite_hw_upload_fn RealSpriteHWUpload=
        reinterpret_cast<sprite_hw_upload_fn>(sprite_hw_upload_addr);
    struct sprite_flare_proc_source {
        std::array<float,3> position{};
        std::array<float,3> camera_offset{};
        bool valid=false;
    };
    // Indexed by native rdProcEntry slot; captures the originating Thing
    // before JK's cache converter loses its rdThing association.
    thread_local std::array<sprite_flare_proc_source,1024> sprite_flare_proc_sources{};
    struct sprite_flare_span {
        uint32_t start=0,count=0;
        sprite_flare_proc_source source{};
    };
    // Only used while the native render cache is converting a face list.
    // Reset when that vertex batch is submitted to D3D; no stale Thing refs.
    thread_local std::vector<sprite_flare_span> pending_sprite_flare_spans;
    // Bounded stage-by-stage flare diagnostics. Logging occurs only with
    // profile_renderer and only a handful of times for the process lifetime.
    // A successful DetourAttach is not evidence that a flare reaches OpenGL.
    unsigned flare_draw_trace_count=0;
    unsigned flare_face_trace_count=0;
    unsigned flare_alpha_trace_count=0;
    unsigned flare_flush_trace_count=0;
    unsigned flare_bad_face_trace_count=0;
    using sprite_addproc_fn=int(__cdecl *)(int,unsigned int,int);
    sprite_addproc_fn RealSpriteAddProc=
        reinterpret_cast<sprite_addproc_fn>(sprite_addproc_addr);
    native_sprite_mid_fn RealSpriteAlphaMid=
        reinterpret_cast<native_sprite_mid_fn>(sprite_alpha_mid_addr);
    using sprite_frustum_fn=int(__cdecl *)(void *,void const *,float);
    sprite_frustum_fn RealSpriteFrustum=
        reinterpret_cast<sprite_frustum_fn>(sprite_frustum_addr);
    void const *sprite_proc_entry(uint32_t index)
    {
        if(index>=1024U) return nullptr;
        auto const addr=sprite_proc_base_addr+
                        static_cast<uintptr_t>(index)*sprite_proc_stride;
        return reinterpret_cast<void const *>(addr);
    }

    // Level-global resources can be shared by many Things. In profiling mode,
    // report a few actual rendered instances per .SPR, not just definitions:
    // this distinguishes a type parsed as zero from Things with differing axes.
    std::unordered_map<std::string,int> sprite_trace_counts;
    void trace_sprite_skip(char const *name,uint32_t type,char const *reason)
    {
        if(!the_config || !the_config->profile_renderer_verbose ||
           sprite_trace_counts.size()>=128U) return;
        std::string const key(name);
        int &seen=sprite_trace_counts[key];
        if(seen++<3) LOG_WARNING("SPR pose name=",key," type=",type,
                                  " applied=no reason=",reason);
    }
    void trace_native_sprite(char const *name,uint32_t type,
                             jkgm::sprite_axes const &thing_axes,
                             jkgm::sprite_axes const &camera_axes,
                             jkgm::sprite_axes const &final_axes,
                             bool updated)
    {
        if(!the_config || !the_config->profile_renderer_verbose ||
           sprite_trace_counts.size()>=128U) return;
        std::string key(name);
        int &seen=sprite_trace_counts[key];
        if(seen++>=3) return;
        std::ostringstream entry;
        entry << "SPR pose name=" << key << " type=" << type
              << " mode=" << type
              << " applied=" << (updated ? "yes" : "no")
              << " thingUp=(" << thing_axes.up[0] << ","
                                  << thing_axes.up[1] << ","
                                  << thing_axes.up[2] << ")"
              << " cameraLook=(" << camera_axes.look[0] << ","
                                     << camera_axes.look[1] << ","
                                     << camera_axes.look[2] << ")"
              << " finalRight=(" << final_axes.right[0] << ","
                                     << final_axes.right[1] << ","
                                     << final_axes.right[2] << ")"
              << " finalUp=(" << final_axes.up[0] << ","
                                  << final_axes.up[1] << ","
                                  << final_axes.up[2] << ")";
        LOG_INFO(entry.str());
    }
    struct sprite_draw_context {
        void const *thing=nullptr;
        void const *orientation=nullptr;
    };
    // JK renders on its main thread. Recursion still preserves the outer call.
    thread_local sprite_draw_context sprite_draw_active{};
    thread_local bool suppress_native_decal_face=false;

    void transform_native_sprite_quad(float width,float height,float roll)
    {
        constexpr uintptr_t native_quad_addr=0x0082EA00U;
        if(width==1.0f && height==1.0f && roll==0.0f) return;
        if(!gpu_span_readable(reinterpret_cast<void const *>(native_quad_addr),
                              12*sizeof(float))) return;
        jkgm::transform_sprite_camera_quad(
            reinterpret_cast<float *>(native_quad_addr),width,height,roll);
    }

    jkgm::sprite_instance_info current_sprite_info(void const *rd_thing)
    {
        auto const *rd=static_cast<uint8_t const *>(rd_thing);
        if(!rd||!gpu_span_readable(rd,0x48)) return {};
        void const *thing=nullptr;
        std::memcpy(&thing,rd+0x44,sizeof(thing)); // rdThing.pThing
        if(!thing || !gpu_span_readable(thing,0x78)) return {};
        uint32_t signature=0;
        std::memcpy(&signature,static_cast<uint8_t const *>(thing)+0x74,4);
        return sprite_instances.sample(thing,signature,jkgm::game_clock_ms());
    }

    int __cdecl HookedSpriteFrustum(void *frustum,void const *center,float radius)
    {
        if(sprite_draw_active.thing && std::isfinite(radius) && radius>=0.0f) {
            auto const info=current_sprite_info(sprite_draw_active.thing);
            // Native radius is based on .SPR dimensions, not this instance.
            radius*=std::max(1.0f,std::max(info.width,info.height));
        }
        return RealSpriteFrustum(frustum,center,radius);
    }

    float current_sprite_roll(void const *rd_thing)
    {
        auto const *rd=static_cast<uint8_t const *>(rd_thing);
        if(!rd || !gpu_span_readable(rd,0x48)) return 0.0f;
        void const *thing=nullptr;
        std::memcpy(&thing,rd+0x44,sizeof(thing));
        if(!thing || !gpu_span_readable(thing,0x78)) return 0.0f;
        uint32_t signature=0;
        std::memcpy(&signature,static_cast<uint8_t const *>(thing)+0x74,4);
        return sprite_instances.sample_roll(thing,signature,jkgm::game_clock_ms());
    }

    // Called from a naked, register/FPU-preserving mid-function Detours thunk.
    // The original native quad is in this JK23-specific fixed buffer.
    void __cdecl update_native_sprite_vertices()
    {
        auto const *rd_thing=static_cast<uint8_t const *>(sprite_draw_active.thing);
        if(!rd_thing || !sprite_draw_active.orientation ||
           !gpu_span_readable(rd_thing,8) ||
           !gpu_span_readable(sprite_draw_active.orientation,12*sizeof(float)))
            return;
        void const *sprite=nullptr;
        std::memcpy(&sprite,rd_thing+4,sizeof(sprite));
        if(!gpu_span_readable(sprite,0xACU)) return;
        auto const *p=static_cast<uint8_t const *>(sprite);
        // +0x20 holds the world SPR index, not the authored type by draw.
        char sprite_name[33]{};
        std::memcpy(sprite_name,p,32);
        sprite_name[32]=0;
        auto const info=current_sprite_info(rd_thing);
        float const roll=current_sprite_roll(rd_thing);
        uint32_t type=0;
        if(!sprite_types.lookup(sprite,reinterpret_cast<char const *>(p),type)) {
            if(the_config && the_config->profile_renderer_verbose &&
               sprite_trace_counts.size()<128U) {
                std::string const key(sprite_name);
                int &seen=sprite_trace_counts[key];
                if(seen++==0) LOG_WARNING(
                    "SPR pose name=",key," has no captured authored type; native fallback");
            }
            transform_native_sprite_quad(info.width,info.height,roll);
            return;
        }
        if(!jkgm::sprite_needs_custom_axes(type)) {
            if(the_config && the_config->profile_renderer_verbose &&
               sprite_trace_counts.size()<128U) {
                auto const key=std::string(sprite_name);
                int &seen=sprite_trace_counts[key];
                if(seen++==0) LOG_INFO("SPR pose name=",key,
                    " loaded_type=",type,
                    " (native camera-facing mode)");
            }
            transform_native_sprite_quad(info.width,info.height,roll);
            return;
        }

        float size[4]{}; // width, height, widthHalf, heightHalf
        float offset[3]{};
        std::memcpy(size,p+0x4CU,sizeof(size));
        std::memcpy(offset,p+0xA0U,sizeof(offset));
        if(!std::isfinite(size[2])||!std::isfinite(size[3]) ||
           size[2]<=0.0f||size[3]<=0.0f ||
           size[2]>8192.0f||size[3]>8192.0f)
        {
            trace_sprite_skip(sprite_name,type,"invalid width or height");
            return;
        }
        for(float v:offset) if(!std::isfinite(v)) {
            trace_sprite_skip(sprite_name,type,"invalid local offset");
            return;
        }

        jkgm::gpu_3do_matrix34 thing{},view{};
        std::memcpy(thing.data(),sprite_draw_active.orientation,
                    thing.size()*sizeof(float));
        if(!jkgm::gpu_3do_matrix_finite(thing)) {
            trace_sprite_skip(sprite_name,type,"nonfinite Thing matrix");
            return;
        }
        constexpr uintptr_t native_camera_ptr_addr=0x0073A418U;
        if(!gpu_span_readable(reinterpret_cast<void const *>(
                    native_camera_ptr_addr),sizeof(void *))) {
            trace_sprite_skip(sprite_name,type,"native camera pointer unreadable");
            return;
        }
        void const *camera=nullptr;
        std::memcpy(&camera,reinterpret_cast<void const *>(
                    native_camera_ptr_addr),sizeof(camera));
        if(!gpu_span_readable(camera,8+view.size()*sizeof(float))) {
            trace_sprite_skip(sprite_name,type,"camera matrix unreadable");
            return;
        }
        std::memcpy(view.data(),static_cast<uint8_t const *>(camera)+8,
                    view.size()*sizeof(float));
        if(!jkgm::gpu_3do_matrix_finite(view)) {
            trace_sprite_skip(sprite_name,type,"nonfinite camera matrix");
            return;
        }

        // Diagnostic receiver discovery, one time per world/resource in
        // renderer profiling builds only. The native world/surface layout
        // beyond the validated header must not be used for rendering until
        // this reports plausible counts for real maps.
        if(type==jkgm::sprite_project_decal && the_config &&
           the_config->profile_renderer) {
            auto const read=[](uintptr_t address,void *dst,size_t bytes)->bool {
                if(!gpu_span_readable(reinterpret_cast<void const *>(address),bytes))
                    return false;
                std::memcpy(dst,reinterpret_cast<void const *>(address),bytes);
                return true;
            };
            uint32_t world_address=0;
            if(read(jkgm::engine_material_debug::current_world_global,
                    &world_address,sizeof(world_address)) &&
               world_address>=0x10000U) {
                uint64_t const key=(uint64_t(world_address)<<32) |
                    uint32_t(reinterpret_cast<uintptr_t>(sprite));
                if(sprite_decal_diagnostic_keys.size()<1024U &&
                   sprite_decal_diagnostic_keys.insert(key).second) {
                    jkgm::sprite_axes const axes{
                        {{thing[0],thing[1],thing[2]}},
                        {{thing[3],thing[4],thing[5]}},
                        {{thing[6],thing[7],thing[8]}}
                    };
                    jkgm::decal_projector projector{};
                    bool const valid=jkgm::make_sprite_decal_projector(
                        axes,{{thing[9],thing[10],thing[11]}},
                        {{offset[0],offset[1],offset[2]}},
                        size[0],size[1],info.width,info.height,roll,
                        projector);
                    if(!valid) {
                        LOG_WARNING("SPR decal probe name=",sprite_name,
                                    " failed to build projector");
                    } else {
                        auto const scan=jkgm::project_decal_world_surfaces(
                            read,world_address,projector,2048U);
                        jkgm::sprite_decal_resource resource{};
                        bool const resource_ok=jkgm::read_sprite_decal_resource(
                            read,reinterpret_cast<uintptr_t>(sprite),resource);
                        jkgm::sprite_decal_mesh prepared{};
                        bool const mesh_ready=resource_ok &&
                            jkgm::make_sprite_decal_gpu_mesh(
                                scan,projector,resource.material,
                                resource.texcoords,info.opacity,prepared);
                        LOG_INFO("SPR decal probe name=",sprite_name,
                                 " world=",world_address,
                                 " valid_world=",scan.valid_world,
                                 " surfaces=",scan.surfaces_seen,
                                 " receivers=",scan.receivers,
                                 " clipped_tris=",scan.triangles.size(),
                                 " malformed=",scan.invalid_surfaces,
                                 " skipped_portals=",scan.skipped_portals,
                                 " skipped_sky=",scan.skipped_sky,
                                 " skipped_material=",scan.skipped_material,
                                 " skipped_backfaces=",scan.skipped_backfaces,
                                 " missed_volume=",scan.skipped_projection,
                                 " truncated=",scan.truncated,
                                 " mat_valid=",resource_ok,
                                 " gpu_mesh_ready=",mesh_ready);
                    }
                }
            }
        }

        // Invert only the orthogonal camera basis to recover WORLD axes.
        // Sith rdMatrix34 is {Right,Look,Up,Translation}, each a vec3.
        jkgm::sprite_axes thing_axes{
            {{thing[0],thing[1],thing[2]}},
            {{thing[3],thing[4],thing[5]}},
            {{thing[6],thing[7],thing[8]}}
        };
        jkgm::sprite_axes camera_axes{
            {{view[0],view[3],view[6]}},
            {{view[1],view[4],view[7]}},
            {{view[2],view[5],view[8]}}
        };
        jkgm::sprite_axes final_axes{};
        if(!jkgm::compute_sprite_axes(type,thing_axes,camera_axes,final_axes)) {
            trace_sprite_skip(sprite_name,type,"degenerate Thing orientation axes");
            return;
        }

        for(int axis=0;axis<3;axis++) {
            thing[axis]=final_axes.right[axis];
            thing[axis+3]=final_axes.look[axis];
            thing[axis+6]=final_axes.up[axis];
        }
        auto const modelview=jkgm::gpu_3do_native_modelview(view,thing);
        if(!jkgm::gpu_3do_matrix_finite(modelview)) {
            trace_sprite_skip(sprite_name,type,"nonfinite modelview");
            return;
        }
        // Native sprite buffer at 0x82EA00: four float3s, camera-space.
        constexpr uintptr_t native_quad_addr=0x0082EA00U;
        if(!gpu_span_readable(reinterpret_cast<void const *>(native_quad_addr),
                              12*sizeof(float))) {
            trace_sprite_skip(sprite_name,type,"quad buffer unreadable");
            return;
        }
        float transformed[12]{};
        for(int i=0;i<4;i++) {
            float const x=offset[0]+((i==1||i==2)?size[2]:-size[2]);
            float const z=offset[2]+((i>=2)?size[3]:-size[3]);
            auto const v=jkgm::gpu_3do_native_transform_point(
                modelview,{{x,offset[1],z}});
            for(int j=0;j<3;j++) {
                if(!std::isfinite(v[j])) return;
                transformed[i*3+j]=v[j];
            }
        }
        std::memcpy(reinterpret_cast<void *>(native_quad_addr),transformed,
                    sizeof(transformed));
        transform_native_sprite_quad(info.width,info.height,roll);
        trace_native_sprite(sprite_name,type,thing_axes,camera_axes,final_axes,true);
    }

    // Detours preserves the displaced mid-function instructions in the
    // trampoline. Do not return: jump back with the original register state.
    __declspec(naked) void __cdecl SpritePreclipThunk()
    {
        __asm {
            pushfd
            pushad
            call update_native_sprite_vertices
            popad
            popfd
            jmp dword ptr [RealSpritePreclip]
        }
    }

    // JKGM rdPolyline_Draw (0x448D60) creates five view-space faces:
    // three sides and two caps. Capture the native GENERATOR output, not
    // its Direct3D triangles. The face detour replaces rdCache submission,
    // so successful GPU blades never reach the legacy renderer.
    using native_polyline_draw_fn=int(__cdecl *)(void *,void *);
    using native_polyline_face_fn=void(__cdecl *)(void *,void *,void *,void *);
    native_polyline_draw_fn RealNativePolylineDraw=
        reinterpret_cast<native_polyline_draw_fn>(
            jkgm::native_procedural_draw::rdpolyline_draw);
    native_polyline_face_fn RealNativePolylineFace=
        reinterpret_cast<native_polyline_face_fn>(
            jkgm::native_procedural_draw::rdpolyline_draw_face);
    bool native_polyline_hook_active=false;
    thread_local jkgm::gpu_polyline_capture *active_gpu_polyline=nullptr;
    unsigned polyline_gpu_logged=0,polyline_native_logged=0;
    jkgm::saber_trail_history gpu_saber_trails;
    uintptr_t saber_trail_world=0;
    uint64_t saber_blade_draw_frame=0;
    std::unordered_map<uint64_t,unsigned> saber_blade_draw_counts;
    unsigned saber_trail_read_warned=0,saber_trail_swing_logged=0,
             saber_trail_fan_logged=0;

    bool polyline_native_swing_state(void const *rdthing,
                                     jkgm::native_saber_damage_state &state)
    {
        auto const read=[](uintptr_t at,void *dst,size_t bytes) {
            if(!at || !gpu_span_readable(
                   reinterpret_cast<void const *>(at),bytes))return false;
            std::memcpy(dst,reinterpret_cast<void const *>(at),bytes);
            return true;
        };
        return jkgm::read_native_saber_damage(
            read,reinterpret_cast<uintptr_t>(rdthing),state);
    }

    // JKGM actor saber light: sithRender emits one existing rdLight at
    // SithThing.actorParams.saberBladePos (+0x198) with the native light
    // strength (+0x1a4). Color it by native light ID, never add a second
    // point source or tint unrelated Thing lights.
    void capture_saber_light_rgb(void const *rdthing,
                                 jkgm::gpu_polyline_capture const &capture)
    {
        if(capture.failed || capture.faces.size()!=5U ||
           capture.faces[0].material<0x10000U ||
           !jkgm::engine_material_debug::matches_tested_executable())
            return;
        jkgm::native_saber_damage_state saber{};
        if(!polyline_native_swing_state(rdthing,saber) || !saber.owner)
            return;
        uint32_t const owner=uint32_t(saber.owner>>32);
        auto const read=[](uintptr_t ptr,void *dst,size_t bytes)->bool {
            if(ptr<0x10000U || !gpu_span_readable(
                 reinterpret_cast<void const *>(ptr),bytes))return false;
            std::memcpy(dst,reinterpret_cast<void const *>(ptr),bytes);
            return true;
        };
        // actorParams overlaps unrelated Thing-type unions. Never read
        // saberBladePos from non-Actor/non-Player procedural polylines.
        uint32_t kind=0U;
        if(!read(uintptr_t(owner)+0x0cU,&kind,4U) ||
           (kind!=2U && kind!=10U))return;
        std::array<float,3> pos{};
        float strength=0;
        if(!read(uintptr_t(owner)+jkgm::saber_light::native_blade_position_offset,
                 pos.data(),sizeof(pos)) ||
           !read(uintptr_t(owner)+jkgm::saber_light::native_intensity_offset,
                 &strength,sizeof(strength)) ||
           !std::isfinite(strength) || strength<=0.0f)return;
        using namespace jkgm::engine_material_debug;
        native_material mat{};
        if(!read_object(capture.faces[0].material,mat) ||
           mat.num_texinfo==0U || mat.num_texinfo>16U)return;
        int const cel=std::clamp(capture.faces[0].cel<0
            ?int(mat.current_cel):capture.faces[0].cel,
            0,int(mat.num_texinfo)-1);
        native_texinfo info{};
        if(!read_object(mat.texinfo[cel],info))return;
        uint32_t palette_index=0;
        std::memcpy(&palette_index,info.header+4U,4U);
        if(palette_index>=256U)return;
        uint32_t cmp=0;
        if(!read_object(0x0073A414U,cmp))return; // identity CMP
        uint8_t rgb[3]{};
        if(!read_bytes(uintptr_t(cmp)+jkgm::jk_cmp_colors_offset+
                       palette_index*3U,rgb,sizeof(rgb)))return;
        auto const color=jkgm::saber_light_rgb::from_palette(
            rgb[0],rgb[1],rgb[2]);
        if(!jkgm::saber_light_rgb::colored(color))return;

        uint32_t camera=0;
        int32_t count=0;
        if(!read(0x0073A418U,&camera,4U) ||
           !read(uintptr_t(camera)+0x58U,&count,4U) ||
           count<=0 || count>64)return;
        std::array<jkgm::saber_light_rgb::camera_light,64> lights{};
        size_t found=0U;
        for(int i=0;i<count;++i) {
            uint32_t source=0U,idx=0U,enabled=0U;
            float power=0.0f;
            if(!read(uintptr_t(camera)+0x5cU+uintptr_t(i)*4U,
                     &source,4U) ||
               !read(source,&idx,4U) || idx>=64U ||
               !read(uintptr_t(source)+8U,&enabled,4U) ||
               !read(uintptr_t(source)+0x18U,&power,4U))
                return;
            if(!enabled || !std::isfinite(power) || power<=0.0f)continue;
            auto &light=lights[found++];
            light.id=idx;light.intensity=power;
            if(!read(uintptr_t(camera)+0x15cU+uintptr_t(idx)*12U,
                     light.position.data(),12U))return;
        }
        uint32_t native_id=0;
        if(!jkgm::saber_light_rgb::find_unique_native_light(
               lights.data(),found,pos,strength,native_id))return;
        jkgm::saber_light_rgb::get_registry().add(native_id,color);
        if(the_config && the_config->profile_renderer_verbose) {
            static uint64_t last_window=~uint64_t(0);
            static unsigned count_in_window=0;
            uint64_t const window=gpu_frame_serial/120U;
            if(last_window!=window) {
                last_window=window;
                count_in_window=0;
            }
            if(count_in_window++<2U)
                LOG_INFO("GPU SABER RGB: native_light_id=",native_id,
                         " solid_color_index=",palette_index,
                         " rgb=",color[0],",",color[1],",",color[2],
                         " intensity=",strength);
        }
    }

    void __cdecl HookedNativePolylineFace(
        void *rdthing,void *face,void *vertices,void *meshinfo)
    {
        auto *capture=active_gpu_polyline;
        if(!capture) {
            RealNativePolylineFace(rdthing,face,vertices,meshinfo);
            return;
        }
        if(capture->failed)return;
        // Exact rdFace and rdMeshinfo fields read at 0x449220..0x449244.
        // The meshinfo holds the base pointer for THIS face's 3D points
        // (the face generator offsets it for its three side/cap sets).
        auto read=[](uintptr_t at,void *out,size_t bytes) {
            if(!at || !gpu_span_readable(
               reinterpret_cast<void const *>(at),bytes))return false;
            std::memcpy(out,reinterpret_cast<void const *>(at),bytes);
            return true;
        };
        uint32_t n=0,geo=0,type=0,material=0,pos_indices=0,uv_indices=0;
        uint32_t pos_ptr=0,uv_ptr=0;
        uintptr_t const f=reinterpret_cast<uintptr_t>(face);
        uintptr_t const mi=reinterpret_cast<uintptr_t>(meshinfo);
        bool ok=read(f+0x14U,&n,4U) && n>=3U && n<=5U &&
            read(f+0x08U,&geo,4U) && (geo==3U || geo==4U) &&
            read(f+0x04U,&type,4U) &&
            read(f+0x20U,&material,4U) && material>=0x10000U &&
            read(f+0x18U,&pos_indices,4U) &&
            read(f+0x1cU,&uv_indices,4U) &&
            read(mi+0x0cU,&pos_ptr,4U) &&
            read(mi+0x10U,&uv_ptr,4U) &&
            pos_ptr>=0x10000U && pos_indices>=0x10000U;
        if(!ok ||
           !gpu_span_readable(reinterpret_cast<void const *>(
               uintptr_t(pos_indices)),size_t(n)*sizeof(int32_t)) ||
           (geo==4U &&
            (uv_ptr<0x10000U || uv_indices<0x10000U ||
             !gpu_span_readable(reinterpret_cast<void const *>(
                 uintptr_t(uv_indices)),size_t(n)*sizeof(int32_t))))) {
            capture->failed=true;return;
        }
        jkgm::gpu_polyline_face result{};
        result.count=n;result.geo=geo;result.face_type=type;
        result.material=material;
        // rdPolyline_DrawFace receives the original rdFace; JK's
        // rdPrimit3_ClipFace adds texVertOffset to source UVs later.
        // Our capture bypasses that clipper, so preserve the live offset.
        if(!read(f+jkgm::native_procedural_draw::
                 polyline_face_uv_offset_offset,
                 result.uv_offset.data(),sizeof(float)*2U) ||
           !std::isfinite(result.uv_offset[0]) ||
           !std::isfinite(result.uv_offset[1])) {
            capture->failed=true;
            return;
        }
        int32_t cel=-1;
        read(reinterpret_cast<uintptr_t>(rdthing)+0x2cU,&cel,4U);
        result.cel=cel;
        for(uint32_t i=0;i<n;++i) {
            int32_t pos=0,uv=0;
            if(!read(uintptr_t(pos_indices)+i*4U,&pos,4U) ||
               pos<0 || pos>31 ||
               !read(uintptr_t(pos_ptr)+uintptr_t(pos)*12U,
                     result.position[i].data(),12U)) {
                capture->failed=true;return;
            }
            if(geo==4U &&
               (!read(uintptr_t(uv_indices)+i*4U,&uv,4U) ||
                uv<0 || uv>31 ||
                !read(uintptr_t(uv_ptr)+uintptr_t(uv)*8U,
                      result.uv[i].data(),8U))) {
                capture->failed=true;return;
            }
        }
        if(capture->faces.size()>=5U){capture->failed=true;return;}
        capture->faces.emplace_back(result);
    }

    int __cdecl HookedNativePolylineDraw(void *rdthing,void *orientation)
    {
        // Capture all five faces in native camera coordinates, then submit
        // them as GPU 3DO-compatible geometry. No native Face/rdCache call
        // occurs on success. Unsupported material residency temporarily
        // replays the unmodified native draw to warm the MAT safely.
        jkgm::gpu_3do_matrix34 view{},inverse{};
        bool const eligible=the_config && the_config->use_gpu_cache &&
            pending_gpu_expanded_count()<16384U &&
            jkgm::read_active_rd_camera_view(view) &&
            jkgm::gpu_polyline_inverse_view(view,inverse);
        if(!eligible || active_gpu_polyline)
            return RealNativePolylineDraw(rdthing,orientation);
        jkgm::gpu_polyline_capture captured{};
        auto *previous=active_gpu_polyline;
        active_gpu_polyline=&captured;
        int const generated=RealNativePolylineDraw(rdthing,orientation);
        active_gpu_polyline=previous;
        auto geom=jkgm::make_gpu_polyline_geometry(captured);
        // rdPolyline_Draw builds the saber in camera space with
        // rdMatrix_Multiply34(camera.orient, orientation). Its translation
        // is the REAL hilt; cap face ordering is not a reliable substitute.
        // Do this only for trails: ordinary GPU polylines remain unchanged.
        jkgm::gpu_3do_matrix34 native_orientation{};
        std::array<float,3> native_hilt_camera{};
        bool const orientation_readable=orientation &&
            gpu_span_readable(orientation,sizeof(native_orientation));
        if(orientation_readable)
            std::memcpy(native_orientation.data(),orientation,
                        sizeof(native_orientation));
        bool const have_native_hilt=orientation_readable &&
            jkgm::gpu_3do_matrix_finite(native_orientation);
        if(have_native_hilt) {
            auto const native_modelview=
                jkgm::gpu_3do_native_modelview(view,native_orientation);
            native_hilt_camera={{native_modelview[9],
                                 native_modelview[10],
                                 native_modelview[11]}};
        }
        std::string failure;
        bool saber_fan_built=false;
        if(generated && geom &&
           gpu_mesh_materials_ready(*geom,false,
               the_config->profile_renderer?&failure:nullptr)) {
            if(the_config->gpu_pixel_lighting)
                capture_saber_light_rgb(rdthing,captured);
            if(the_config->enable_saber_trails) {
                jkgm::native_saber_damage_state saber_state{};
                bool const found_saber=
                    polyline_native_swing_state(rdthing,saber_state);
                if(!found_saber && the_config->profile_renderer &&
                   saber_trail_read_warned++<8U)
                    LOG_WARNING("GPU SABER TRAIL: native owner/flags unreadable");
                uint64_t const owner=saber_state.owner;
                if(found_saber && owner) {
                    uint32_t world=0;
                    uintptr_t const global=
                        jkgm::engine_material_debug::current_world_global;
                    if(gpu_span_readable(
                           reinterpret_cast<void const *>(global),4U))
                        std::memcpy(&world,
                            reinterpret_cast<void const *>(global),4U);
                    if(saber_trail_world!=world) {
                        gpu_saber_trails.set_world(world);
                        saber_trail_world=world;
                    }
                    if(saber_blade_draw_frame!=gpu_frame_serial) {
                        saber_blade_draw_counts.clear();
                        saber_blade_draw_frame=gpu_frame_serial;
                    }
                    unsigned const blade=saber_blade_draw_counts[owner]++;
                    // Dual sabers draw the same rdPolyline twice per frame.
                    if(blade<2U) {
                        std::array<float,3> base{},tip{},past{};
                        if(have_native_hilt &&
                           jkgm::gpu_polyline_blade_pose(
                               captured,inverse,base,tip,
                               &native_hilt_camera)) {
                            auto const now=std::chrono::duration<double>(
                                std::chrono::steady_clock::now().
                                    time_since_epoch()).count();
                            bool const active=saber_state.swing;
                            if(active && the_config->profile_renderer &&
                               saber_trail_swing_logged++<8U)
                                LOG_INFO("GPU SABER TRAIL: JKFLAG_SABERDAMAGE=1",
                                         " owner=",owner," blade=",blade);
                            jkgm::saber_trail_key const key{
                                owner,static_cast<uint8_t>(blade)};
                            if(gpu_saber_trails.advance(key,now,active,
                                base,tip,the_config->saber_trail_delay,past)) {
                                double length2=0.0;
                                for(int n=0;n<3;++n)
                                    length2+=double(tip[n]-base[n])*
                                             double(tip[n]-base[n]);
                                float const length=float(std::sqrt(length2));
                                std::array<float,3> delayed_world{};
                                for(int n=0;n<3;++n)
                                    delayed_world[n]=base[n]+past[n]*length;
                                // Keep the historical tip in its TRUE 3D
                                // position. Only the two blade meshes are
                                // camera-facing; their joining triangle is not.
                                auto const delayed_cam=
                                    jkgm::gpu_3do_native_transform_point(
                                        view,delayed_world);
                                auto trail=jkgm::make_gpu_polyline_geometry(
                                    captured,&delayed_cam,&native_hilt_camera);
                                // make_gpu_polyline_geometry() also returns
                                // an unchanged saber when the SideMat faces
                                // were not supported. Never log it as a fan.
                                bool const appended=trail &&
                                    trail->indices.size()>geom->indices.size();
                                if(appended) {
                                    geom=std::move(trail);
                                    saber_fan_built=true;
                                    if(the_config->profile_renderer &&
                                       saber_trail_fan_logged++<12U) {
                                        std::array<float,3> b{},t{};
                                        // These are the TRUE native hilt/tip
                                        // centers, not side0's mainly hilt
                                        // vertices. Camera XZ is the screen
                                        // plane in JK's native view.
                                        jkgm::gpu_polyline_cap_pose_camera(
                                            captured,b,t,&native_hilt_camera);
                                        float a[3]{},d[3]{},cross[3]{};
                                        float sep2=0,blade2=0;
                                        for(int n=0;n<3;++n) {
                                            a[n]=t[n]-b[n];
                                            d[n]=delayed_cam[n]-b[n];
                                            blade2+=a[n]*a[n];
                                            float diff=delayed_cam[n]-t[n];
                                            sep2+=diff*diff;
                                        }
                                        cross[0]=a[1]*d[2]-a[2]*d[1];
                                        cross[1]=a[2]*d[0]-a[0]*d[2];
                                        cross[2]=a[0]*d[1]-a[1]*d[0];
                                        float const area_xz=std::abs(cross[1])*.5f;
                                        float const area3d=std::sqrt(
                                            cross[0]*cross[0]+cross[1]*cross[1]+
                                            cross[2]*cross[2])*.5f;
                                        LOG_INFO("GPU SABER TRAIL: fan emitted",
                                                 " owner=",owner," blade=",blade,
                                                 " area_view_xz=",area_xz,
                                                 " area_3d=",area3d,
                                                 " blade_length=",std::sqrt(blade2),
                                                 " tip_separation=",std::sqrt(sep2),
                                                 " triangles=",geom->indices.size()/3U,
                                                 " native_side_counts=",
                                                 captured.faces[0].count,",",
                                                 captured.faces[1].count,",",
                                                 captured.faces[2].count);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            jkgm::gpu_3do_instance inst{};
            inst.id=next_gpu_id++;
            inst.geometry=std::move(geom);
            inst.transient_procedural=true;
            inst.saber_trail_active=saber_fan_built;
            inst.transform=inverse;
            inst.effective_light_mode=0.0f;
            inst.ambient=1.0f;
            inst.casts_sun_shadows=false;
            inst.world_lighting_exempt=true;
            pending_gpu_instances.emplace_back(std::move(inst));
            if(the_config->profile_renderer && polyline_gpu_logged++<8U)
                LOG_INFO("GPU POLYLINE five_face=1 submitted=1");
            return generated;
        }
        if(the_config->profile_renderer && polyline_native_logged++<8U)
            LOG_INFO("GPU POLYLINE capture unavailable faces=",
                     captured.faces.size()," failed=",captured.failed,
                     " material=",failure," native_warmup=1");
        return RealNativePolylineDraw(rdthing,orientation);
    }

    bool request_native_polyline_hooks()
    {
        if(!the_config || !the_config->use_gpu_cache)return false;
        // Exact uploaded executable, not OpenJKDF2. Guard both functions
        // AND rdThing's polyline call-site before placing any detour.
        auto const read=[](uintptr_t a,void *dst,size_t n) {
            if(!gpu_span_readable(reinterpret_cast<void const *>(a),n))
                return false;
            std::memcpy(dst,reinterpret_cast<void const *>(a),n);
            return true;
        };
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
           !jkgm::native_procedural_draw::verified(read)) {
            LOG_WARNING("GPU polyline hook disabled: JKGM signature mismatch");
            return false;
        }
        LONG err=DetourAttach(&(PVOID &)RealNativePolylineFace,
                              HookedNativePolylineFace);
        if(err!=NO_ERROR) {
            LOG_WARNING("GPU polyline face hook failed: ",err);
            return false;
        }
        err=DetourAttach(&(PVOID &)RealNativePolylineDraw,
                         HookedNativePolylineDraw);
        if(err!=NO_ERROR) {
            DetourDetach(&(PVOID &)RealNativePolylineFace,
                         HookedNativePolylineFace);
            LOG_WARNING("GPU polyline draw hook failed: ",err);
            return false;
        }
        LOG_INFO("GPU polyline: native five-face geometry generator captured");
        return true;
    }

    // Native rdParticle_Draw produces exactly the same camera-facing quads
    // for PAR resources and procedurally initialized particle Things. We
    // keep its entire simulation, culling, lighting and CEL behavior intact.
    // Solid-color MATs go through the untouched native rdCache path.
    using native_particle_draw_fn=int(__cdecl *)(void *,void *);
    using native_particle_clip_fn=int(__cdecl *)(void const *,void *,int);
    // Exact entry points in the uploaded JKGM executable (SHA-256:
    // afb4605c8259075c151ad6b034b98562be87ebe90369d4d9abaee09b396ed50f).
    // OpenJKDF2 addresses 0x46C750/0x46FAE0 fall INSIDE unrelated
    // functions here; detouring them corrupts level initialization.
    constexpr uintptr_t particle_draw_addr=0x0046C9A0U;
    constexpr uintptr_t particle_clip_addr=0x0046FD00U;
    constexpr uint8_t particle_draw_bytes[]={
        0xa1,0x18,0xa4,0x73,0x00,0x83,0xec,0x44,
        0x83,0xc0,0x08,0x8d,0x54,0x24,0x08,0x53
    };
    constexpr uint8_t particle_clip_bytes[]={
        0x8b,0x44,0x24,0x0c,0x8b,0x54,0x24,0x08,
        0x83,0xec,0x08,0x89,0x15,0x98,0xec,0x82,0x00
    };
    // Verified direct call in JKGM rdParticle_Draw -> rdClip_Face3S.
    // Guarding the call-site catches a layout drift even if a later build
    // happens to preserve the individual function prologues.
    constexpr uintptr_t particle_clip_call_addr=0x0046CB7BU;
    constexpr uint8_t particle_clip_call_bytes[]={
        0xe8,0x80,0x31,0x00,0x00
    };
    native_particle_draw_fn RealNativeParticleDraw=
        reinterpret_cast<native_particle_draw_fn>(particle_draw_addr);
    native_particle_clip_fn RealNativeParticleClip=
        reinterpret_cast<native_particle_clip_fn>(particle_clip_addr);
    bool native_particle_hook_active=false;
    bool particle_owns_addproc_hook=false;
    constexpr uintptr_t particle_init_addr=0x004f2010U;
    using native_particle_init_fn=void (__cdecl *)(void *);
    native_particle_init_fn RealNativeParticleInit=
        reinterpret_cast<native_particle_init_fn>(particle_init_addr);
    bool native_particle_init_hook_active=false;

    void __cdecl HookedNativeParticleInit(void *thing)
    {
        auto *owner=static_cast<uint8_t *>(thing);
        uint32_t type=0,rd_type=0,flags=0;
        if(owner && gpu_span_readable(owner,0x15cU)) {
            std::memcpy(&type,owner+0x0cU,4);
            std::memcpy(&rd_type,owner+0xc4U,4);
            std::memcpy(&flags,owner+0x130U,4);
        }
        // rdType==5 here is the authored PAR duplication path, not a
        // generated cloud. Leave it entirely alone.
        bool const redistribute=type==11U && rd_type!=5U &&
            (flags&jkgm::particle_uniform_volume)!=0U;
        RealNativeParticleInit(thing);
        if(!redistribute)return;
        uint32_t cloud=0,signature=0;
        std::memcpy(&rd_type,owner+0xc4U,4);
        std::memcpy(&cloud,owner+0xc8U,4);
        std::memcpy(&signature,owner+0x74U,4);
        if(rd_type!=5U || !gpu_span_readable(
                reinterpret_cast<void const *>(uintptr_t(cloud)),0x40U))return;
        auto const *p=reinterpret_cast<uint8_t const *>(uintptr_t(cloud));
        uint32_t count=0,positions=0;
        std::memcpy(&count,p+0x24U,4);
        std::memcpy(&positions,p+0x28U,4);
        if(!count || count>256U || positions<0x10000U)return;
        auto *destination=reinterpret_cast<void *>(uintptr_t(positions));
        size_t const bytes=size_t(count)*12U;
        MEMORY_BASIC_INFORMATION region{};
        if(!VirtualQuery(destination,&region,sizeof(region)) ||
           region.State!=MEM_COMMIT || (region.Protect&PAGE_GUARD) ||
           ((region.Protect&0xffU)!=PAGE_READWRITE &&
            (region.Protect&0xffU)!=PAGE_WRITECOPY &&
            (region.Protect&0xffU)!=PAGE_EXECUTE_READWRITE &&
            (region.Protect&0xffU)!=PAGE_EXECUTE_WRITECOPY) ||
           uintptr_t(positions)+bytes>reinterpret_cast<uintptr_t>(region.BaseAddress)+region.RegionSize)
            return;
        float lo=0,hi=0,pitch=0,yaw=0;
        std::memcpy(&lo,owner+0x144U,4);std::memcpy(&hi,owner+0x148U,4);
        std::memcpy(&pitch,owner+0x14cU,4);std::memcpy(&yaw,owner+0x150U,4);
        if(!std::isfinite(pitch) || !std::isfinite(yaw))return;
        bool const full_sphere=(pitch==0.f || std::abs(pitch)>=180.f) &&
                               (yaw==0.f || std::abs(yaw)>=180.f);
        std::array<std::array<float,3>,256> points{};
        std::memcpy(points.data(),destination,bytes);
        for(uint32_t i=0;i<count;++i)
            if(!jkgm::redistribute_particle_point(points[i],lo,hi,full_sphere,signature,i))
                return;
        std::memcpy(destination,points.data(),bytes);
    }

    struct particle_draw_context {
        uint32_t material=0;
        bool textured=false,has_clipped_face=false;
        void const *clipped_vertices=nullptr;
        unsigned clipped_count=0;
        jkgm::particle_clip_bounds quad{};
        float width_scale=1.f,height_scale=1.f;
        float fade_scale=1.f,opacity=1.f;
    };
    thread_local particle_draw_context particle_draw_active{};

    // Forward declared because native textured-particle support below also
    // needs the same genuine per-CEL MAT dimensions.
    bool particle_texture_dimensions(uint32_t material,uint32_t wall_cel,
                                     unsigned &width,unsigned &height);
    // Use the same audited rdThing owner link as the ordinary sprite route.
    // rdParticle can also belong to static PAR geometry: require Sith type 11
    // and the exact embedded renderData address before extending its appearance.
    bool particle_thing_identity(void const *thing,uint32_t &signature)
    {
        if(!thing || !gpu_span_readable(thing,0xc8U))return false;
        auto const *p=static_cast<uint8_t const *>(thing);
        uint32_t type=0,rd_type=0;
        std::memcpy(&type,p+0x0cU,4U);
        std::memcpy(&rd_type,p+0xc4U,4U);
        if(type!=11U || rd_type!=5U)return false;
        std::memcpy(&signature,p+0x74U,4U);
        return true;
    }
    uintptr_t particle_thing_owner(void const *rdthing,uint32_t &signature)
    {
        if(!rdthing || !gpu_span_readable(rdthing,0x48U))return 0U;
        uint32_t owner=0;
        std::memcpy(&owner,static_cast<uint8_t const *>(rdthing)+0x44U,4U);
        if(owner<0x10000U || uintptr_t(owner)+0xc4U!=uintptr_t(rdthing) ||
           !particle_thing_identity(reinterpret_cast<void const *>(uintptr_t(owner)),signature))
            return 0U;
        return uintptr_t(owner);
    }
    struct particle_cloud_appearance {
        jkgm::particle_lifetime_sample lifetime{};
        jkgm::particle_modifier_sample modifiers{};
        bool animate_roll=false;
    };
    // Evaluate both modifier channels and the independent Thing opacity only
    // once per cloud. Reuse the exact policy for native MAT warm-up/fallback.
    template<class Read>
    particle_cloud_appearance sample_particle_cloud_appearance(Read const &read,
        uintptr_t owner,uint32_t signature,uint32_t count,uint32_t flags,
        jkgm::particle_parameters const &parameters,bool allow_roll)
    {
        particle_cloud_appearance result{};
        if(!owner)return result;
        float const thing_opacity=thing_opacity_instances.size()!=0U?
            thing_opacity_instances.sample(reinterpret_cast<void const *>(owner),
                signature,jkgm::game_clock_ms()).opacity:1.f;
        bool const wants_roll=allow_roll && (flags&jkgm::particle_animated_roll) &&
            !(flags&jkgm::particle_velocity_axis) && parameters.roll_range>0.f;
        bool const needs_progress=parameters.curves_vary();
        bool const have_lifetime=native_particle_lifetime_verified &&
            (wants_roll || needs_progress) && jkgm::read_particle_native_lifetime(
                read,owner,count,needs_progress,result.lifetime);
        result.animate_roll=wants_roll && have_lifetime;
        if(!needs_progress || have_lifetime)
            result.modifiers=jkgm::sample_particle_modifiers(parameters,
                result.lifetime.progress,flags,thing_opacity);
        else
            result.modifiers={thing_opacity,1.f};
        return result;
    }
    unsigned gpu_particle_logs=0,gpu_particle_reject_logs=0;
    bool submit_gpu_particle_cloud(void *rdthing,void *orientation)
    {
        if(!the_config || !the_config->use_gpu_cache ||
           !rdthing || !orientation ||
           pending_gpu_expanded_count()>=16384U ||
           !gpu_span_readable(rdthing,8U) ||
           !gpu_span_readable(orientation,sizeof(float)*12U))
            return false;
        auto const read=[](uintptr_t address,void *out,size_t n) {
            if(address<0x10000U ||
               !gpu_span_readable(reinterpret_cast<void const *>(address),n))
                return false;
            std::memcpy(out,reinterpret_cast<void const *>(address),n);
            return true;
        };
        uint32_t cloud=0;
        std::memcpy(&cloud,static_cast<uint8_t const *>(rdthing)+4,4);
        uint32_t count=0,positions=0,cels=0,mat=0,light_mode=0;
        float radius=0.0f;
        if(!read(uintptr_t(cloud)+0x24U,&count,4) ||
           count==0U || count>256U ||
           !read(uintptr_t(cloud)+0x28U,&positions,4) ||
           !read(uintptr_t(cloud)+0x2cU,&cels,4) ||
           !read(uintptr_t(cloud)+0x34U,&radius,4) ||
           !read(uintptr_t(cloud)+0x38U,&mat,4) ||
           !read(uintptr_t(cloud)+0x40U,&light_mode,4) ||
           light_mode>3U || !std::isfinite(radius) ||
           radius<=0.0f || radius>1000.0f ||
           !gpu_span_readable(
               reinterpret_cast<void const *>(uintptr_t(positions)),
               size_t(count)*12U) ||
           !gpu_span_readable(
               reinterpret_cast<void const *>(uintptr_t(cels)),
               size_t(count)*4U))
            return false;
        uint32_t tex_type=0;
        if(!read(uintptr_t(mat),&tex_type,4))return false;
        bool const textured=(tex_type&2U)!=0U;
        uint32_t signature=0;
        uintptr_t const owner=particle_thing_owner(rdthing,signature);
        bool const aspect=owner && textured;
        uint32_t flags=0U;
        if(owner && native_particle_layout_verified)
            read(owner+0x130U,&flags,4U);
        jkgm::particle_parameters const parameters=owner && native_particle_layout_verified?
            particle_parameters_for(owner,signature):jkgm::particle_parameters{};
        auto const appearance=sample_particle_cloud_appearance(
            read,owner,signature,count,flags,parameters,true);
        auto const &lifetime=appearance.lifetime;
        auto const &modifiers=appearance.modifiers;
        if(modifiers.opacity==0.f || modifiers.scale==0.f)return true;
        auto variation=jkgm::particle_flag_variation(flags,parameters);
        auto const cog_variation=owner?particle_variations.get(owner,signature):
                                   jkgm::particle_variation{};
        // Non-default explicit COG appearance overrides both template ranges.
        if(!jkgm::default_particle_variation(cog_variation))variation=cog_variation;
        bool const varied=!jkgm::default_particle_variation(variation);
        jkgm::particle_native_motion motion{};
        bool const align=(flags&jkgm::particle_velocity_axis)!=0U &&
            jkgm::read_particle_native_motion(read,owner,flags,motion);
        jkgm::gpu_3do_matrix34 view{},inverse{},placement{};
        if(!jkgm::read_active_rd_camera_view(view) ||
           !jkgm::gpu_polyline_inverse_view(view,inverse))
            return false;
        std::memcpy(placement.data(),orientation,sizeof(placement));
        if(!jkgm::gpu_3do_matrix_finite(placement))return false;
        auto const modelview=jkgm::gpu_3do_native_modelview(view,placement);
        auto const translation=align?jkgm::particle_project_thing_velocity(
            view,motion.velocity):std::array<float,3>{};
        // Particles with translation only share direction/length input, so
        // project and normalize once per cloud, not per element.
        auto const cloud_direction=align && motion.expansion_per_scale==0.f?
            jkgm::particle_resolve_velocity(translation):jkgm::particle_velocity_direction{};
        // JK Particle_Draw transforms every local particle point by exactly
        // this camera*Thing matrix, then makes a view-plane-facing quad.
        std::vector<jkgm::gpu_particle_dot> dots;
        dots.reserve(count);
        // Many particles share the same CEL. Read native MAT dimensions
        // once per distinct cel rather than VirtualQuery per billboard.
        struct particle_cel_dimensions {unsigned width,height,aspect_width,aspect_height;};
        std::unordered_map<int32_t,particle_cel_dimensions> cel_dimensions;
        for(uint32_t i=0;i<count;++i) {
            jkgm::gpu_particle_dot dot{};
            std::array<float,3> local{};
            int32_t cel=-1;
            if(!read(uintptr_t(positions)+uintptr_t(i)*12U,
                     local.data(),12U) ||
               !read(uintptr_t(cels)+uintptr_t(i)*4U,&cel,4U))
                return false;
            dot.view_position=jkgm::gpu_3do_native_transform_point(
                modelview,local);
            dot.material=mat;
            dot.cel=cel;
            dot.radius=radius;
            dot.light_mode=light_mode;
            dot.textured=textured;
            if(textured) {
                auto found=cel_dimensions.find(cel);
                if(found==cel_dimensions.end()) {
                    unsigned width=0,height=0;
                    if(!particle_texture_dimensions(
                           mat,static_cast<uint32_t>(cel),width,height))
                        return false;
                    particle_cel_dimensions dims{width,height,width,height};
                    if(aspect && the_renderer)
                        the_renderer->particle_albedo_dimensions(mat,cel,
                            dims.aspect_width,dims.aspect_height);
                    found=cel_dimensions.emplace(cel,dims).first;
                }
                dot.width=found->second.width;
                dot.height=found->second.height;
                if(aspect || varied)
                    dot.shape=jkgm::sample_particle_shape(
                        found->second.aspect_width,found->second.aspect_height,
                        aspect,variation,signature,i);
            } else if(varied)
                dot.shape=jkgm::sample_particle_shape(
                    dot.width,dot.height,false,variation,signature,i);
            if(appearance.animate_roll)
                dot.shape.roll+=jkgm::particle_roll_delta(
                    flags,parameters,lifetime.age,signature,i);
            if(align) {
                auto const direction=motion.expansion_per_scale==0.f?cloud_direction:
                    jkgm::particle_resolve_velocity(jkgm::particle_projected_velocity(
                        translation,modelview,local,motion.expansion_per_scale));
                auto shape=dot.shape;
                if(jkgm::apply_particle_velocity_direction(
                    shape,radius,textured,flags,parameters,direction))
                    dot.shape=shape;
                if(!dot.shape.visible)continue;
            }
            if(modifiers.scale!=1.f)
                jkgm::apply_particle_fade_scale(dot.shape,modifiers.scale);
            dots.push_back(dot);
        }
        // Entire velocity-stretched cloud collapsed; do not invoke the native
        // fallback just because there is no geometry to submit.
        if(dots.empty()) {
            if(the_config->profile_renderer && gpu_particle_logs++<8U)
                LOG_INFO("GPU PARTICLE collapsed count=",count," flags=",flags);
            return true;
        }
        auto geometry=(owner && the_config->experimental_particle_instancing &&
                       the_config->enable_gpu_instancing)
            ?jkgm::make_gpu_particle_cloud(dots,true):nullptr;
        if(!geometry)geometry=jkgm::make_gpu_particle_cloud(dots);
        if(!geometry)return false;
        std::string failure;
        if(!gpu_mesh_materials_ready(*geometry,false,
               the_config->profile_renderer?&failure:nullptr)) {
            if(the_config->profile_renderer &&
               gpu_particle_reject_logs++<8U)
                LOG_INFO("GPU PARTICLE MAT unavailable count=",count,
                         " detail=",failure);
            return false;
        }
        jkgm::gpu_3do_instance inst{};
        inst.id=next_gpu_id++;
        inst.geometry=std::move(geometry);
        inst.transient_procedural=true;
        inst.transform=inverse;
        inst.effective_light_mode=light_mode==0U?0.0f:1.0f;
        inst.ambient=1.0f;
        if(light_mode>0U) {
            uint32_t camera=0;
            float ambient=1.0f;
            if(read(0x0073A418U,&camera,4) &&
               read(uintptr_t(camera)+0x54U,&ambient,4) &&
               std::isfinite(ambient))
                inst.ambient=jkgm::clamp_authored_light(
                    ambient,the_config && the_config->enable_baked_overbright);
        }
        inst.is_sprite_quad=true;
        inst.sprite_opacity=modifiers.opacity;
        inst.casts_sun_shadows=false;
        inst.world_lighting_exempt=true;
        // Only actual generated particle Things receive forward scattering
        // and local sector tint. Keep static PAR, unknown owners and 0x20 exempt.
        uint32_t owner_flags=0;
        bool const local_sector_effects=owner &&
            read(owner,&owner_flags,sizeof(owner_flags)) && !(owner_flags&0x20U);
        inst.particle_spotlight_receiver=local_sector_effects;
        // As with ordinary SPRs, use the owning Thing's sector for the whole
        // cloud. Reuse the renderer's native camera-sector replacement policy;
        // global camera effects and the existing world-lighting exemption stay
        // unchanged. No sector-crossing calculation per particle.
        if(local_sector_effects && the_config->enable_sector_crossing_lighting)
            inst.sector_tint_valid=jkgm::read_jk_thing_sector_tint(
                read,owner,inst.sector_tint);
        pending_gpu_instances.emplace_back(std::move(inst));
        if(the_config->profile_renderer && gpu_particle_logs++<8U)
            LOG_INFO("GPU PARTICLE cloud submitted count=",count,
                     " textured=",textured?1:0," radius=",radius,
                     " generated_thing=",owner?1:0," aspect=",aspect?1:0,
                     " varied=",varied?1:0," flags=",flags,
                     " velocity_aligned=",align?1:0," stretch=",parameters.stretch,
                     " age=",lifetime.age," progress=",lifetime.progress,
                     " opacity=",modifiers.opacity," curve_scale=",modifiers.scale,
                     " animated_roll=",appearance.animate_roll?1:0," visible=",dots.size(),
                     " procedural_instanced=",pending_gpu_instances.back().geometry->procedural_sprite?1:0);
        return true;
    }

    int __cdecl HookedNativeParticleDraw(void *rdthing,void *orientation)
    {
        // No native D3D triangles on the successful GPU submission path.
        // The old native call remains only as a MAT warm-up/unhandled case.
        if(submit_gpu_particle_cloud(rdthing,orientation))return 1;
        particle_draw_context const previous=particle_draw_active;
        particle_draw_active={};
        // rdThing.particlecloud at +4; rdParticle.material at +0x38.
        // Texture MATs have tex_type bit 1 (2). Solid-color MATs do not.
        if(rdthing && gpu_span_readable(rdthing,8U)) {
            uint32_t cloud=0;
            std::memcpy(&cloud,static_cast<uint8_t const *>(rdthing)+4U,4);
            if(cloud>=0x10000U &&
               gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(cloud)),
                                 0x3CU)) {
                uint32_t mat=0;
                std::memcpy(&mat,reinterpret_cast<void const *>(
                    uintptr_t(cloud)+0x38U),4);
                if(mat>=0x10000U &&
                   gpu_span_readable(reinterpret_cast<void const *>(uintptr_t(mat)),
                                     0x6CU)) {
                    uint32_t type=0,num_cels=0;
                    std::memcpy(&type,reinterpret_cast<void const *>(
                        uintptr_t(mat)),4);
                    std::memcpy(&num_cels,reinterpret_cast<void const *>(
                        uintptr_t(mat)+0x64U),4);
                    particle_draw_active.material=mat;
                    uint32_t signature=0;
                    uintptr_t const owner=particle_thing_owner(rdthing,signature);
                    if(owner) {
                        auto const read=[](uintptr_t address,void *out,size_t n) {
                            auto const *p=reinterpret_cast<void const *>(address);
                            if(!gpu_span_readable(p,n))return false;
                            std::memcpy(out,p,n);return true;
                        };
                        uint32_t count=0,flags=0;
                        std::memcpy(&count,reinterpret_cast<void const *>(
                            uintptr_t(cloud)+0x24U),4U);
                        if(native_particle_layout_verified)
                            read(owner+0x130U,&flags,4U);
                        auto const parameters=native_particle_layout_verified?
                            particle_parameters_for(owner,signature):jkgm::particle_parameters{};
                        auto const appearance=sample_particle_cloud_appearance(
                            read,owner,signature,count,flags,parameters,false);
                        auto const &modifiers=appearance.modifiers;
                        if(modifiers.opacity==0.f || modifiers.scale==0.f) {
                            particle_draw_active=previous;
                            return 1;
                        }
                        particle_draw_active.opacity=modifiers.opacity;
                        particle_draw_active.fade_scale=modifiers.scale;
                    }
                    if((type&2U)!=0U && num_cels>0U && num_cels<=16U) {
                        particle_draw_active.textured=true;
                        if(owner) {
                            // Native clip has no reliable dot/CEL identity.
                            // Only change its shape if every CEL agrees in aspect.
                            unsigned w=0,h=0;
                            bool uniform=particle_texture_dimensions(mat,0U,w,h);
                            if(uniform && the_renderer)
                                the_renderer->particle_albedo_dimensions(mat,0,w,h);
                            for(unsigned c=1U;uniform && c<num_cels;++c) {
                                unsigned cw=0,ch=0;
                                uniform=particle_texture_dimensions(mat,c,cw,ch);
                                if(uniform && the_renderer)
                                    the_renderer->particle_albedo_dimensions(mat,static_cast<int32_t>(c),cw,ch);
                                uniform=uniform && uint64_t(w)*ch==uint64_t(h)*cw;
                            }
                            if(uniform) {
                                auto const shape=jkgm::sample_particle_shape(
                                    w,h,true,{},0U,0U);
                                particle_draw_active.width_scale=shape.width_scale;
                                particle_draw_active.height_scale=shape.height_scale;
                            }
                        }
                    }
                }
            }
        }
        int const result=RealNativeParticleDraw(rdthing,orientation);
        particle_draw_active=previous;
        return result;
    }

    int __cdecl HookedNativeParticleClip(void const *frustum,void *vertices,
                                         int count)
    {
        auto &state=particle_draw_active;
        bool const candidate=state.textured && vertices && count==4 &&
            gpu_span_readable(vertices,sizeof(jkgm::particle_clip_vertex)*4U);
        jkgm::particle_clip_bounds bounds{};
        // JKGM's untextured particle billboard is a diamond. Textured
        // particles need square corners, with UVs based on those corners.
        // Modify only this particle's camera-space vertices before the native
        // clipper runs. Solid-color particles remain completely untouched.
        bool const valid=candidate && jkgm::particle_make_textured_square(
            static_cast<jkgm::particle_clip_vertex *>(vertices),4,bounds,
            state.width_scale*state.fade_scale,state.height_scale*state.fade_scale);
        if(!state.textured && state.material && state.fade_scale!=1.f &&
           vertices && count==4 &&
           gpu_span_readable(vertices,sizeof(jkgm::particle_clip_vertex)*4U)) {
            jkgm::particle_scale_native_quad(
                static_cast<jkgm::particle_clip_vertex *>(vertices),4,state.fade_scale);
        }
        state.has_clipped_face=false;
        int const result=RealNativeParticleClip(frustum,vertices,count);
        if(valid && result>=3 && result<=16 &&
           gpu_span_readable(vertices,sizeof(jkgm::particle_clip_vertex)*
                                      size_t(result))) {
            state.has_clipped_face=true;
            state.clipped_vertices=vertices;
            state.clipped_count=unsigned(result);
            state.quad=bounds;
        }
        return result;
    }

    // Native rdMaterial's selected CEL is a pointer to a rdTexinfo, whose
    // texture header stores width-1 and height-1 at offsets 0x10/0x14.
    // Use the actual per-particle wallCel, retaining animated/random CELs.
    bool particle_texture_dimensions(uint32_t material,uint32_t wall_cel,
                                     unsigned &width,unsigned &height)
    {
        if(!gpu_span_readable(reinterpret_cast<void const *>(
               uintptr_t(material)),0xb4U))return false;
        auto const *base=reinterpret_cast<uint8_t const *>(uintptr_t(material));
        uint32_t n=0,current=0;
        std::memcpy(&n,base+0x64U,4);
        std::memcpy(&current,base+0x68U,4);
        if(n==0U || n>16U)return false;
        uint32_t cel=wall_cel;
        if(cel>=n)cel=current;
        if(cel>=n)cel=0U;
        uint32_t info=0;
        std::memcpy(&info,base+0x6cU+cel*4U,4);
        if(info<0x10000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(
               uintptr_t(info)+0x1cU),4U))return false;
        uint32_t tex=0;
        std::memcpy(&tex,reinterpret_cast<void const *>(
            uintptr_t(info)+0x1cU),4);
        if(tex<0x10000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(
               uintptr_t(tex)+0x10U),8U))return false;
        uint32_t w=0,h=0;
        std::memcpy(&w,reinterpret_cast<void const *>(
            uintptr_t(tex)+0x10U),4);
        std::memcpy(&h,reinterpret_cast<void const *>(
            uintptr_t(tex)+0x14U),4);
        if(w>=4096U || h>=4096U)return false;
        width=w+1U;height=h+1U;
        return true;
    }

    bool prepare_native_particle_texcoords(int extra,unsigned vertices,
                                           int &flags)
    {
        auto &state=particle_draw_active;
        if(!state.textured || !state.has_clipped_face || extra!=0 ||
           vertices!=state.clipped_count)return false;
        // A clipped face must be consumed only once, even if preparation
        // fails. It is followed by another Face3S call for the next dot.
        state.has_clipped_face=false;
        uint32_t const index=*reinterpret_cast<uint32_t const *>(
            sprite_proc_count_addr);
        auto *entry=const_cast<uint8_t *>(static_cast<uint8_t const *>(
            sprite_proc_entry(index)));
        if(!entry || !gpu_span_readable(entry,sprite_proc_stride))
            return false;
        uint32_t material=0,cel=0,uv_ptr=0,geometry=0;
        std::memcpy(&material,entry+0x2cU,4);
        std::memcpy(&cel,entry+0x30U,4);
        std::memcpy(&uv_ptr,entry+0x24U,4);
        std::memcpy(&geometry,entry+8U,4);
        if(material!=state.material || geometry!=3U || uv_ptr<0x10000U ||
           !gpu_span_readable(reinterpret_cast<void *>(uintptr_t(uv_ptr)),
                              vertices*sizeof(jkgm::particle_texture_uv)))
            return false;
        unsigned width=0,height=0;
        if(!particle_texture_dimensions(material,cel,width,height))
            return false;
        std::array<jkgm::particle_texture_uv,16> coords{};
        if(!jkgm::particle_texture_clipped_uvs(
               state.quad,static_cast<jkgm::particle_clip_vertex const *>(
                   state.clipped_vertices),vertices,width,height,
               coords.data()))return false;
        std::memcpy(reinterpret_cast<void *>(uintptr_t(uv_ptr)),
                    coords.data(),vertices*sizeof(coords[0]));
        // The renderer's textured proc-face path consumes the UV stream
        // only when geometryMode==4 and AddProcFace flags contain bit 1.
        uint32_t const textured_geo=4U;
        uint32_t const perspective_texture=2U;
        std::memcpy(entry+8U,&textured_geo,4);
        std::memcpy(entry+0x10U,&perspective_texture,4);
        flags|=2;
        return true;
    }

    int __cdecl HookedSpriteAddProc(int extra,unsigned int vertices,int flags)
    {
        if(particle_draw_active.textured)
            prepare_native_particle_texcoords(extra,vertices,flags);
        // Type-3 fallback must still append its native proc entry: JK's
        // rdCache processes that face to load its MAT cel into video memory.
        // Earlier returning 1 here suppressed BOTH the visible quad AND MAT
        // warm-up, leaving every GPU decal forever waiting for its texture.
        // Tag the face with zero alpha instead, so cache/texture upload still
        // run while the native free-standing sprite quad is invisible.
        bool const is_sprite=sprite_draw_active.thing!=nullptr;
        bool const hide_decal_face=is_sprite && extra==0 &&
                                   suppress_native_decal_face;
        float const opacity=hide_decal_face?0.0f:
            (is_sprite?current_sprite_info(sprite_draw_active.thing).opacity:1.0f);
        uint32_t const before=*reinterpret_cast<uint32_t const *>(
            sprite_proc_count_addr);
        int const result=RealSpriteAddProc(extra,vertices,flags);
        if(result!=0 && is_sprite && extra==0 &&
           the_config && the_config->profile_renderer)
            ++native_sprite_totals.native_proc_faces;
        if(result==0 || extra!=0) return result;
        // Particle faders reuse the audited native SPR alpha converter.
        // Only tag the actual appended particle polygon, not other faces.
        if(!is_sprite && sprite_alpha_hook_active &&
           particle_draw_active.material && particle_draw_active.opacity<1.f) {
            uint32_t const after=*reinterpret_cast<uint32_t const *>(
                sprite_proc_count_addr);
            if(after==before+1U) {
                auto *entry=const_cast<uint8_t *>(static_cast<uint8_t const *>(
                    sprite_proc_entry(before)));
                if(entry && gpu_span_readable(entry,sprite_proc_stride)) {
                    uint32_t mat=0,geometry=0,face_type=0,tag=0;
                    std::memcpy(&mat,entry+0x2cU,4);
                    std::memcpy(&geometry,entry+8U,4);
                    std::memcpy(&face_type,entry+4U,4);
                    if(mat==particle_draw_active.material && geometry>=2U &&
                       jkgm::sprite_alpha_encode(particle_draw_active.opacity,
                                                 (face_type&2U)!=0U,tag)) {
                        std::memcpy(entry,&tag,4);
                        face_type|=2U;
                        std::memcpy(entry+4U,&face_type,4);
                    }
                }
            }
            return result;
        }
        if(!is_sprite)return result;
        void const *sprite=nullptr;
        std::memcpy(&sprite,static_cast<uint8_t const *>(
            sprite_draw_active.thing)+4,sizeof(sprite));
        uint32_t authored_type=0;
        bool const is_flare=gpu_span_readable(sprite,32) &&
            sprite_types.lookup(sprite,static_cast<char const *>(sprite),
                                authored_type) &&
            jkgm::sprite_is_flare(authored_type);
        if(!hide_decal_face && !is_flare &&
           !(opacity>0.0f && opacity<1.0f))
            return result;
        if(is_flare && the_config && the_config->profile_renderer &&
           flare_face_trace_count++<6U) {
            std::ostringstream msg;
            msg<<"SPR flare stage=face_append before="<<before
               <<" after_candidate="<<*reinterpret_cast<uint32_t const *>(
                   sprite_proc_count_addr)
               <<" extra="<<extra<<" opacity="<<opacity
               <<" authored_type="<<authored_type;
            LOG_INFO(msg.str());
        }
        uint32_t const after=*reinterpret_cast<uint32_t const *>(
            sprite_proc_count_addr);
        if(after!=before+1U) return result;
        auto *entry=const_cast<uint8_t *>(static_cast<uint8_t const *>(
            sprite_proc_entry(before)));
        if(!entry || !gpu_span_readable(entry,sprite_proc_stride)) return result;
        // The first word is rdProcEntry.extraData, +4 its native face flags.
        // ExtraData is only used for line colors in this cache path.
        uint32_t face_type=0;
        std::memcpy(&face_type,entry+4,4);
        uint32_t const geometry_mode=*reinterpret_cast<uint32_t const *>(
            entry+0x08); // rdProcEntry.geometryMode
        if(geometry_mode<2U) {
            if(is_flare && the_config && the_config->profile_renderer &&
               flare_bad_face_trace_count++<4U)
                LOG_WARNING("SPR flare stage=face_rejected geomode=",
                            geometry_mode," face_type=",face_type);
            return result;
        }
        uint32_t alpha_tag=0;
        if(!jkgm::sprite_alpha_encode(
               opacity,(face_type&2U)!=0U,alpha_tag,is_flare)) return result;
        std::memcpy(entry,&alpha_tag,4);
        if(is_flare && before<sprite_flare_proc_sources.size()) {
            auto &source=sprite_flare_proc_sources[before];
            source={};
            // Native rdSprite_Draw transforms orient->translation into
            // camera space, then adds SPR.offset in camera Right/Look/Up.
            // Capture the SAME render-time origin (including node attachment
            // poses), not SithThing.position or a post-clipping quad center.
            auto const *orient=static_cast<uint8_t const *>(
                sprite_draw_active.orientation);
            auto const *resource=static_cast<uint8_t const *>(sprite);
            if(gpu_span_readable(orient,12U*sizeof(float)) &&
               gpu_span_readable(resource+0xa0U,3U*sizeof(float))) {
                std::memcpy(source.position.data(),
                            orient+9U*sizeof(float),3U*sizeof(float));
                std::memcpy(source.camera_offset.data(),
                            resource+0xa0U,3U*sizeof(float));
                source.valid=true;
                for(float coordinate:source.position)
                    if(!std::isfinite(coordinate))source.valid=false;
                for(float coordinate:source.camera_offset)
                    if(!std::isfinite(coordinate))source.valid=false;
            }
        }
        face_type|=2U; // Force native translucent render state, without MAT mutation.
        std::memcpy(entry+4,&face_type,4);
        return result;
    }

    int __cdecl SpriteFaceAlpha(void const *face,int native_alpha)
    {
        if(!face || !gpu_span_readable(face,4)) return -1;
        uint32_t tag=0;
        std::memcpy(&tag,face,4);
        if((tag&jkgm::sprite_alpha_tag_mask)==jkgm::sprite_alpha_tag_magic &&
           (tag&jkgm::sprite_alpha_flare)!=0U &&
           pending_sprite_flare_spans.size()<256U) {
            // The converter has already cleared/routed a full vertex batch
            // before reaching this face, so totalVerts is its starting index.
            uint32_t n=0,start=0;
            std::memcpy(&n,static_cast<uint8_t const *>(face)+0x1c,4);
            std::memcpy(&start,reinterpret_cast<void const *>(
                sprite_hw_vertex_count_addr),4);
            if(the_config && the_config->profile_renderer &&
               flare_alpha_trace_count++<6U)
                LOG_INFO("SPR flare stage=alpha_converter num_vertices=",n,
                         " first_hw_vertex=",start," tag=",tag,
                         " accepted=",n>=3U && n<=32U && start+n<=4096U);
            if(n>=3U && n<=32U && start+n<=4096U) {
                sprite_flare_proc_source source{};
                uintptr_t const addr=reinterpret_cast<uintptr_t>(face);
                if(addr>=sprite_proc_base_addr &&
                   (addr-sprite_proc_base_addr)%sprite_proc_stride==0U) {
                    size_t const index=(addr-sprite_proc_base_addr)/
                                       sprite_proc_stride;
                    if(index<sprite_flare_proc_sources.size())
                        source=sprite_flare_proc_sources[index];
                }
                pending_sprite_flare_spans.push_back({start,n,source});
            }
        }
        return jkgm::sprite_alpha_override(tag,native_alpha);
    }

    // The compiler inlines the cache-flush function in the ordinary render
    // path. Tag the native D3DTLVERTEX array at its *actual upload*, just
    // before std3D copies it into its render list. This also handles
    // buffer-capacity flushes in the middle of a proc-face sequence.
    int __cdecl HookedSpriteHWUpload(void const *vertices,uint32_t count)
    {
        if(vertices==reinterpret_cast<void const *>(sprite_hw_buffer_addr) &&
           !pending_sprite_flare_spans.empty()) {
            uint32_t const native_count=*reinterpret_cast<uint32_t const *>(
                sprite_hw_vertex_count_addr);
            if(the_config && the_config->profile_renderer &&
               flare_flush_trace_count++<6U)
                LOG_INFO("SPR flare stage=hw_upload vertex_count=",count,
                         " native_count=",native_count,
                         " pending_spans=",pending_sprite_flare_spans.size(),
                         " first_span_start=",pending_sprite_flare_spans.front().start,
                         " first_span_count=",pending_sprite_flare_spans.front().count);
            if(count<=4096U && native_count==count &&
               gpu_span_readable(vertices,uintptr_t(count)*32U)) {
                for(auto const &span:pending_sprite_flare_spans) {
                    if(span.start+span.count>count) continue;
                    uint32_t const marker=jkgm::sprite_flare_sources().add(
                        span.source.position,span.source.camera_offset,
                        span.source.valid);
                    for(uint32_t i=span.start;i<span.start+span.count;i++) {
                        auto *specular=reinterpret_cast<uint8_t *>(
                            const_cast<void *>(vertices))+uintptr_t(i)*32U+20U;
                        std::memcpy(specular,&marker,4);
                    }
                }
            }
            pending_sprite_flare_spans.clear();
        }
        return RealSpriteHWUpload(vertices,count);
    }

    // At 0x43b6f9 ESI points to the current rdProcEntry and ECX is the
    // alpha just selected by native JK. Set saved ECX and [EBP-8] before
    // the displaced CMP executes. All other CPU state is preserved.
    __declspec(naked) void __cdecl SpriteAlphaThunk()
    {
        __asm {
            pushfd
            // Cheap reject for ordinary world/model/particle faces. Only a
            // tagged SPR enters the C++ helper, avoiding per-face call cost.
            push eax
            mov eax,dword ptr [esi]
            and eax,0xfffffc00
            cmp eax,0x51a70000
            pop eax
            jne native_alpha
            pushad
            push ecx
            push esi
            call SpriteFaceAlpha
            add esp,8
            cmp eax,-1
            je no_override
            mov dword ptr [ebp-8],eax
            mov dword ptr [esp+24],eax
        no_override:
            popad
        native_alpha:
            popfd
            jmp dword ptr [RealSpriteAlphaMid]
        }
    }

    // Type-3 SPR: transform an ordinary SPR Thing into projected geometry
    // over actual level architecture, preserving the original loaded MAT.
    // Static receivers are cached per Thing/world/projector to avoid a full
    // level-surface scan on every physics/render frame.
    struct cached_static_decal_piece {
        uint64_t owner=0,id=0;
        std::shared_ptr<jkgm::gpu_3do_geometry const> geometry;
    };
    struct cached_runtime_sprite_decal {
        uint32_t world=0;
        uintptr_t resource=0;
        uintptr_t material=0;
        uint32_t thing_signature=0;
        uint64_t object_revision=0;
        std::array<float,12> matrix{};
        bool attached_to_face=false;
        jkgm::decal_vec3 attached_normal{};
        std::array<float,10> settings{}; // size(4), offset(3), scale(2), roll
        uint64_t id=0;
        uint64_t last_seen_frame=0;
        bool split_receivers=false;
        std::vector<cached_static_decal_piece> pieces;
    };
    std::unordered_map<uint64_t,cached_runtime_sprite_decal> sprite_gpu_decals;

    // Movable SPR decals are permanently projected into their receiving
    // 3DO node's LOCAL coordinates. Unlike static sprites, their visibility
    // follows the receiver, not the original sprite's world-space position.
    struct moving_sprite_decal_fragment {
        jkgm::sprite_decal_receiver_identity receiver{};
        uint32_t occurrence=0; // distinguish repeated rdMesh hierarchy nodes
        uint32_t node_index=0xffffffffU; // LOD variant's stable hierarchy node
        uint32_t geoset=0xffffffffU; // active LOD; unknown retains legacy mesh matching
        bool native_fallback=false;
        uint64_t id=0;
        uint64_t native_structure=0;
        uint64_t last_drawn_frame=0;
        std::shared_ptr<jkgm::gpu_3do_geometry const> geometry;
    };
    struct moving_sprite_decal {
        uint32_t world=0;
        uintptr_t sprite_resource=0;
        uint64_t sprite_thing=0; // native SithThing address + signature
        uint64_t last_visible_frame=0;
        float opacity=1.0f;
        // One projected SPR can span several independently transformed nodes
        // of the SAME Thing. All fragments share sprite lifetime/opacity.
        std::vector<moving_sprite_decal_fragment> fragments;
    };
    std::unordered_map<uint64_t,moving_sprite_decal> moving_sprite_decals;

    // Count retained capacities once per immutable geometry, not upload traffic.
    // Do not touch lazy group-order/plane caches potentially used by workers.
    struct geometry_memory_sample {
        uint64_t vertices=0,indices=0,metadata=0,objects=0;
        uint64_t total() const {return vertices+indices+metadata;}
        void add(jkgm::gpu_3do_geometry const &g) {
            ++objects;
            vertices+=uint64_t(g.vertices.capacity())*sizeof(jkgm::gpu_3do_vertex);
            indices+=uint64_t(g.indices.capacity())*sizeof(uint32_t);
            metadata+=sizeof(g)+
                uint64_t(g.groups.capacity())*sizeof(jkgm::gpu_3do_group)+
                uint64_t(g.face_planes.capacity())*sizeof(jkgm::gpu_3do_face_plane)+
                uint64_t(g.material_refs.capacity()+g.solid_material_refs.capacity())*
                    sizeof(std::pair<uintptr_t,int32_t>);
        }
    };
    void log_renderer_cpu_memory() {
        using namespace jkgm;
        std::unordered_set<gpu_3do_geometry const *> seen;
        geometry_memory_sample native,whole,shared,articulated_meshes,decals;
        uint64_t native_metadata=0,whole_metadata=0,decal_metadata=0;
        size_t single_sources=0,merged_sources=0,static_pieces=0,moving_fragments=0;
        for(auto const &pair:gpu_mesh_cache) {
            auto const &entry=pair.second;
            native_metadata+=sizeof(pair)+entry.snapshot_failure_detail.capacity();
            if(entry.geometry && seen.insert(entry.geometry.get()).second)native.add(*entry.geometry);
        }
        for(auto const &pair:whole_impostor_sources) {
            auto const &entry=pair.second;
            whole_metadata+=sizeof(pair)+uint64_t(pair.first.capacity())*sizeof(uint64_t);
            if(entry.single_mesh)++single_sources;else ++merged_sources;
            if(entry.geometry && seen.insert(entry.geometry.get()).second) {
                if(entry.single_mesh)shared.add(*entry.geometry);else whole.add(*entry.geometry);
            }
        }
        for(auto const &pair:articulated_sources)
            if(pair.second.geometry)
                for(auto const &g:pair.second.geometry->mesh_geometry)
                    if(g && seen.insert(g.get()).second)articulated_meshes.add(*g);
        for(auto const &pair:sprite_gpu_decals) {
            auto const &pieces=pair.second.pieces;
            static_pieces+=pieces.size();
            decal_metadata+=sizeof(pair)+uint64_t(pieces.capacity())*sizeof(cached_static_decal_piece);
            for(auto const &piece:pieces)
                if(piece.geometry && seen.insert(piece.geometry.get()).second)decals.add(*piece.geometry);
        }
        for(auto const &pair:moving_sprite_decals) {
            auto const &fragments=pair.second.fragments;
            moving_fragments+=fragments.size();
            decal_metadata+=sizeof(pair)+uint64_t(fragments.capacity())*sizeof(moving_sprite_decal_fragment);
            for(auto const &fragment:fragments)
                if(fragment.geometry && seen.insert(fragment.geometry.get()).second)decals.add(*fragment.geometry);
        }
        LOG_INFO("PERF shared_mesh_payload frame=",gpu_frame_serial,
            " hits=",shared_mesh_hits," builds=",shared_mesh_builds,
            " uninterned=",shared_mesh_uninterned," expired=",shared_mesh_expired,
            " keys=",shared_mesh_payloads.size()," key_bytes=",shared_mesh_key_bytes,
            " NOTE=cumulative;exact_content;native_revision_separate");
        LOG_INFO("PERF memory_cpu_geometry frame=",gpu_frame_serial,
            " native_entries=",gpu_mesh_cache.size()," native_objects=",native.objects,
            " native_vertex_bytes=",native.vertices," native_index_bytes=",native.indices,
            " native_geometry_metadata_bytes=",native.metadata,
            " native_entry_bytes_est=",native_metadata,
            " whole_single_sources=",single_sources," whole_merged_sources=",merged_sources,
            " whole_merged_bytes=",whole.total()," whole_shared_only_bytes=",shared.total(),
            " whole_entry_bytes_est=",whole_metadata,
            " articulated_combined_bytes=",articulated_source_bytes,
            " articulated_original_only_bytes=",articulated_meshes.total(),
            " NOTE=retained_CPU_capacity;unique_original_geometry;whole_includes_baked_and_impostor;excludes_allocator_and_lazy_caches");
        LOG_INFO("PERF memory_cpu_decals frame=",gpu_frame_serial,
            " static_decals=",sprite_gpu_decals.size()," static_pieces=",static_pieces,
            " moving_decals=",moving_sprite_decals.size()," moving_fragments=",moving_fragments,
            " geometry_bytes=",decals.total()," entry_bytes_est=",decal_metadata,
            " native_receiver_capacity_bytes=",uint64_t(native_moving_decal_receivers.capacity())*sizeof(native_moving_decal_receiver),
            " active_receivers=",native_decal_active_things.size(),
            " NOTE=retained_CPU_capacity;projected_pieces_and_fragments;excludes_world_receiver_BVH_and_allocator");
        using memory_query=BOOL (WINAPI *)(HANDLE,PPROCESS_MEMORY_COUNTERS,DWORD);
        static auto const query=reinterpret_cast<memory_query>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"K32GetProcessMemoryInfo"));
        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb=sizeof(counters);
        bool const ok=query && query(GetCurrentProcess(),
            reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&counters),sizeof(counters));
        LOG_INFO("PERF memory_process frame=",gpu_frame_serial," available=",ok,
            " working_set_bytes=",uint64_t(counters.WorkingSetSize),
            " peak_working_set_bytes=",uint64_t(counters.PeakWorkingSetSize),
            " private_commit_bytes=",uint64_t(counters.PrivateUsage),
            " NOTE=Windows_process_accounting_including_Wine_guest;not_host_RAM_or_VRAM");
    }


    // Sprite callbacks may run before their receiving model draws. Defer
    // automatic moving receiver discovery until the frame is complete, when
    // pending_gpu_instances contains all visible model meshes.
    struct moving_sprite_decal_request {
        uint64_t key=0;
        uint32_t world=0;
        uintptr_t sprite=0;
        std::array<float,12> pose{};
        std::array<float,4> size{};
        std::array<float,3> offset{};
        float roll=0;
        jkgm::sprite_instance_info info{};
        jkgm::sprite_decal_resource resource{};
        uint32_t owner=0,signature=0;
    };
    struct moving_decal_trial {
        uint32_t signature=0;
        uintptr_t sprite_resource=0;
        unsigned attempts=0;
        uint64_t last_frame=0;
    };
    std::vector<moving_sprite_decal_request> pending_moving_decal_requests;
    std::unordered_map<uint64_t,moving_decal_trial> moving_decal_trials;
    bool try_submit_moving_sprite_decal(
        uint64_t sprite_key,uint32_t world,uintptr_t sprite,
        void const *rd_thing,std::array<float,12> const &pose,
        float const *size,float const *offset,float roll,
        jkgm::sprite_instance_info const &info,
        jkgm::sprite_decal_resource const &resource,
        uint32_t sprite_owner,uint32_t sprite_signature,
        std::vector<jkgm::sprite_decal_receiver_view> const &gpu_receivers);

    void log_moving_decal_state(
        char const *reason,uint64_t sprite_key,
        moving_sprite_decal_fragment const *fragment=nullptr,
        uint64_t actual_revision=0)
    {
        if(!the_config || !the_config->profile_renderer)return;
        static unsigned logged=0;
        if(logged++>=160U)return;
        LOG_INFO("SPR moving lifecycle event=",reason,
                 " frame=",gpu_frame_serial,
                 " sprite=",sprite_key,
                 " thing=",fragment?fragment->receiver.thing_key:0,
                 " mesh=",fragment?fragment->receiver.mesh:0,
                 " native=",fragment&&fragment->native_fallback?1:0,
                 " expected_revision=",
                     fragment?fragment->receiver.mesh_revision:0,
                 " actual_revision=",actual_revision,
                 " occurrence=",fragment?fragment->occurrence:0);
    }

    void clear_moving_sprite_decals()
    {
        moving_sprite_decals.clear();
        pending_moving_decal_requests.clear();
        moving_decal_trials.clear();
        native_decal_following=false;
        native_decal_capture_until=0;
        native_decal_active_things.clear();
    }

    bool moving_sprite_decal_source_alive(moving_sprite_decal const &entry,
                                          uint64_t sprite_key)
    {
        uint32_t const sprite_owner=uint32_t(entry.sprite_thing>>32);
        uint32_t const expected_signature=uint32_t(entry.sprite_thing);
        if(!sprite_owner || !expected_signature ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_owner),0x78))
            return false;
        uint32_t type=0,signature=0;
        std::memcpy(&type,reinterpret_cast<void const *>(sprite_owner+0x0c),4);
        std::memcpy(&signature,reinterpret_cast<void const *>(sprite_owner+0x74),4);
        if(type==0 || signature!=expected_signature)return false;
        // The sprite's rdThing must still point to its original SPR. A
        // recycled Thing/rdThing allocation cannot inherit an old decal.
        uintptr_t const rd=uintptr_t(uint32_t(sprite_key));
        if(!gpu_span_readable(reinterpret_cast<void const *>(rd),8))return false;
        uint32_t resource=0,owner=0;
        std::memcpy(&resource,reinterpret_cast<void const *>(rd+4U),4);
        if(!gpu_span_readable(reinterpret_cast<void const *>(rd+0x44U),4))
            return false;
        std::memcpy(&owner,reinterpret_cast<void const *>(rd+0x44U),4);
        return resource==entry.sprite_resource && owner==sprite_owner;
    }

    bool moving_sprite_decal_receiver_alive(
        moving_sprite_decal_fragment const &entry)
    {
        uint32_t const owner=uint32_t(entry.receiver.thing_key>>32);
        uint32_t const signature=uint32_t(entry.receiver.thing_key);
        if(!owner || !signature ||
           !gpu_span_readable(reinterpret_cast<void const *>(owner),0xccU))
            return false;
        uint32_t type=0,current_sig=0,render_type=0,model=0;
        std::memcpy(&type,reinterpret_cast<void const *>(owner+0x0cU),4);
        std::memcpy(&current_sig,reinterpret_cast<void const *>(owner+0x74U),4);
        std::memcpy(&render_type,reinterpret_cast<void const *>(owner+0xc4U),4);
        std::memcpy(&model,reinterpret_cast<void const *>(owner+0xc8U),4);
        if(type==0 || current_sig!=signature || render_type!=1 ||
           model!=entry.receiver.model)return false;
        // Keep the receiver alive across native/GPU renderer transitions.
        if(entry.native_fallback)
            return entry.receiver.mesh_revision==
                native_decal_mesh_structure_signature(
                    reinterpret_cast<void const *>(entry.receiver.mesh));
        auto const cached=gpu_mesh_cache.find(
            reinterpret_cast<void const *>(entry.receiver.mesh));
        if(cached!=gpu_mesh_cache.end())
            return cached->second.source_signature==
                entry.receiver.mesh_revision;
        return entry.native_structure!=0 &&
            entry.native_structure==native_decal_mesh_structure_signature(
                reinterpret_cast<void const *>(entry.receiver.mesh));
    }

    void append_moving_sprite_decals()
    {
        if(!the_config || !the_config->enable_decals)return;
        std::vector<jkgm::sprite_decal_receiver_view> gpu_receivers;
        if(!pending_moving_decal_requests.empty() || !moving_sprite_decals.empty())
            jkgm::collect_sprite_decal_receivers(
                pending_gpu_instances,pending_articulated_models,gpu_receivers);
        // Resolve requests AFTER all visible GPU 3DOs have been collected,
        // regardless of whether Sith drew their SPR before or after them.
        // Allow a few attempts if the receiver was culled on the first frame,
        // but avoid permanently rescanning static blood splatters.
        for(auto const &request:pending_moving_decal_requests) {
            if(moving_sprite_decals.count(request.key))continue;
            auto &trial=moving_decal_trials[request.key];
            if(trial.signature!=request.signature ||
               trial.sprite_resource!=request.sprite) {
                trial={request.signature,request.sprite,0,0};
            }
            if(trial.attempts>=4 || trial.last_frame==gpu_frame_serial)
                continue;
            ++trial.attempts;
            trial.last_frame=gpu_frame_serial;
            try_submit_moving_sprite_decal(
                request.key,request.world,request.sprite,nullptr,
                request.pose,request.size.data(),request.offset.data(),
                request.roll,request.info,request.resource,
                request.owner,request.signature,gpu_receivers);
            // Do not remove the independently projected STATIC geometry.
            // A large SPR can overlap both a dropped gun and the floor.
            // Each receiver owns its own clipped portion and lifetime;
            // when the gun disappears the floor decal must remain.
        }
        pending_moving_decal_requests.clear();
        if((gpu_frame_serial%512U)==0U &&
           moving_decal_trials.size()>4096U) {
            for(auto it=moving_decal_trials.begin();
                it!=moving_decal_trials.end();) {
                if(gpu_frame_serial>it->second.last_frame+512U)
                    it=moving_decal_trials.erase(it);
                else ++it;
            }
        }
        native_decal_following=!moving_sprite_decals.empty();
        if(moving_sprite_decals.empty()) {
            native_decal_active_things.clear();
            return;
        }
        for(auto it=moving_sprite_decals.begin();
            it!=moving_sprite_decals.end();) {
            auto &decal=it->second;
            if(!moving_sprite_decal_source_alive(decal,it->first)) {
                log_moving_decal_state("sprite_source_retired",it->first);
                it=moving_sprite_decals.erase(it);
                continue;
            }
            // One mesh becoming invalid should NOT erase all the valid
            // fragments spanning the rest of an animated actor/car.
            auto &fragments=decal.fragments;
            fragments.erase(std::remove_if(fragments.begin(),fragments.end(),
                [&](moving_sprite_decal_fragment const &fragment) {
                    if(moving_sprite_decal_receiver_alive(fragment))
                        return false;
                    uint64_t actual_revision=0;
                    if(fragment.native_fallback)
                        actual_revision=native_decal_mesh_structure_signature(
                            reinterpret_cast<void const *>(
                                fragment.receiver.mesh));
                    else {
                        auto const cached=gpu_mesh_cache.find(
                            reinterpret_cast<void const *>(
                                fragment.receiver.mesh));
                        if(cached!=gpu_mesh_cache.end())
                            actual_revision=cached->second.source_signature;
                    }
                    log_moving_decal_state(
                        "receiver_removed_or_geometry_changed",it->first,
                        &fragment,actual_revision);
                    return true;
                }),fragments.end());
            if(fragments.empty()) {
                log_moving_decal_state("all_receiver_fragments_retired",it->first);
                it=moving_sprite_decals.erase(it);
                continue;
            }
            // Continue sampling SPR fades even when its original position
            // is culled, but render each mesh-local piece at its node pose.
            float const previous_opacity=decal.opacity;
            decal.opacity=current_sprite_info(
                reinterpret_cast<void const *>(
                    uintptr_t(uint32_t(it->first)))).opacity;
            if(previous_opacity>0.0f && !(decal.opacity>0.0f))
                log_moving_decal_state("sprite_opacity_zero",it->first);
            ++it;
            if(!(decal.opacity>0.0f))continue;
            // The vast majority of LOD variants are dormant. Resolve the
            // active set once per decal instead of searching all submitted
            // models for every stored GeoSet on every animation frame.
            auto read_lod=[](uintptr_t addr,void *out,size_t len) {
                if(!gpu_span_readable(
                       reinterpret_cast<void const *>(addr),len))
                    return false;
                std::memcpy(out,reinterpret_cast<void const *>(addr),len);
                return true;
            };
            uint32_t active_lod=0xffffffffU;
            if(!decal.fragments.empty()) {
                auto const &root=decal.fragments.front();
                uint32_t const owner=uint32_t(root.receiver.thing_key>>32U);
                // Shared rdModel3::geosetSelect can change when another
                // enemy using the same model draws later in the frame.
                // Prefer the exact per-Thing selection captured inside
                // rdModel3_DrawMesh; use the default only as a fallback.
                for(auto const &inst:gpu_receivers) {
                    if(inst.receiver_state().decal_receiver_thing!=root.receiver.thing_key ||
                       inst.receiver_state().decal_receiver_model!=root.receiver.model ||
                       inst.receiver_state().decal_receiver_geoset==0xffffffffU)
                        continue;
                    active_lod=inst.receiver_state().decal_receiver_geoset;
                    break;
                }
                if(active_lod==0xffffffffU)
                    for(auto const &native:native_moving_decal_receivers) {
                        if(native.thing!=root.receiver.thing_key ||
                           native.model!=root.receiver.model ||
                           native.geoset==0xffffffffU)continue;
                        active_lod=native.geoset;
                        break;
                    }
                if(active_lod==0xffffffffU)
                    active_lod=jkgm::read_sprite_decal_active_geoset(
                        read_lod,uintptr_t(owner)+0xc4U,
                        root.receiver.model);
            }
            // Native distance LOD is disabled in this experiment, even
            // outside the temporary rdModel3_Draw hook. Follow only the
            // original GeoSet 0 fragments when their owning Thing is culled.
            if(the_config && the_config->use_gpu_cache &&
               the_config->experimental_auto_3do_lod)
                active_lod=0U;
            for(auto &fragment:decal.fragments) {
                if(pending_early_impostor_owners.count(fragment.receiver.thing_key))continue;
                if(active_lod!=0xffffffffU &&
                   fragment.geoset!=0xffffffffU &&
                   fragment.geoset!=active_lod)
                    continue;
                jkgm::gpu_3do_matrix34 transform{};
                bool found=false;
                // LOD variants are tied to a skeleton node, not a
                // particular rdMesh occurrence. Several hierarchy nodes
                // may legally share one mesh pointer at another GeoSet.
                jkgm::gpu_3do_matrix34 lod_node_pose{};
                bool const node_variant=fragment.node_index!=0xffffffffU;
                bool node_pose_ready=true;
                if(node_variant) {
                    auto read=[](uintptr_t at,void *dest,size_t count) {
                        if(!gpu_span_readable(
                               reinterpret_cast<void const *>(at),count))
                            return false;
                        std::memcpy(dest,
                                    reinterpret_cast<void const *>(at),count);
                        return true;
                    };
                    uint32_t const owner=static_cast<uint32_t>(
                        fragment.receiver.thing_key>>32U);
                    node_pose_ready=jkgm::read_sprite_decal_lod_node_pose(
                        read,uintptr_t(owner)+0xc4U,
                        fragment.node_index,lod_node_pose);
                }
                if(!node_pose_ready)continue;
                // Both render paths refer to the SAME native Thing+mesh.
                // Material warm-up may change rendering path frame-to-frame.
                auto const receiver=std::find_if(
                    gpu_receivers.begin(),gpu_receivers.end(),
                    [&](jkgm::sprite_decal_receiver_view const &instance) {
                        return instance.receiver_state().decal_receiver_thing==
                                fragment.receiver.thing_key &&
                            instance.receiver_state().decal_receiver_model==
                                fragment.receiver.model &&
                            instance.receiver_state().decal_receiver_mesh==
                                fragment.receiver.mesh &&
                            (fragment.native_fallback ||
                             instance.receiver_state().decal_receiver_revision==
                                 fragment.receiver.mesh_revision) &&
                            (node_variant
                                ?jkgm::decal_geoset_same_pose(
                                     instance.transform,lod_node_pose)
                                :instance.receiver_state().decal_receiver_occurrence==
                                     fragment.occurrence);
                    });
                if(receiver!=gpu_receivers.end()) {
                    transform=receiver->transform;
                    found=true;
                }
                if(!found && fragment.native_structure!=0) {
                    for(auto const &native:native_moving_decal_receivers) {
                        if(native.thing==fragment.receiver.thing_key &&
                           native.model==fragment.receiver.model &&
                           native.mesh==fragment.receiver.mesh &&
                           native.revision==fragment.native_structure &&
                           (node_variant
                               ?jkgm::decal_geoset_same_pose(
                                    native.transform,lod_node_pose)
                               :native.occurrence==fragment.occurrence)) {
                            transform=native.transform;
                            found=true;
                            break;
                        }
                    }
                }
                if(!found || !fragment.geometry ||
                   !gpu_mesh_materials_ready(*fragment.geometry)) {
                    uint64_t const gap=gpu_frame_serial-
                        fragment.last_drawn_frame;
                    if(gap==1U || (gap>1U && (gap%120U)==0U))
                        log_moving_decal_state(
                            !found?"receiver_not_submitted":
                            !fragment.geometry?"missing_decal_geometry":
                                "decal_material_not_ready",
                            it->first,&fragment);
                    continue;
                }
                jkgm::gpu_3do_instance inst{};
                inst.id=fragment.id;
                inst.geometry=fragment.geometry;
                inst.transform=transform;
                inst.is_projected_decal=true;
                inst.decal_source_owner=decal.sprite_thing;
                inst.decal_opacity=decal.opacity;
                inst.effective_light_mode=0.0f;
                // A moving decal receives the tint of the mesh it sticks
                // to, not necessarily that of the source projectile.
                auto const read=[](uintptr_t addr,void *dst,size_t len) {
                    if(!gpu_span_readable(
                           reinterpret_cast<void const *>(addr),len))
                        return false;
                    std::memcpy(dst,reinterpret_cast<void const *>(addr),len);
                    return true;
                };
                uint32_t const receiver_thing=static_cast<uint32_t>(
                    fragment.receiver.thing_key>>32U);
                if(the_config->enable_sector_crossing_lighting)
                    inst.sector_tint_valid=jkgm::read_jk_thing_sector_tint(
                        read,receiver_thing,inst.sector_tint);
                decal.last_visible_frame=gpu_frame_serial;
                // Keep frame-by-frame diagnostics independent per fragment.
                // Geometry is shared but this metadata belongs to the decal.
                fragment.last_drawn_frame=gpu_frame_serial;
                pending_gpu_instances.push_back(std::move(inst));
            }
        }
        native_decal_active_things.clear();
        for(auto const &pair:moving_sprite_decals)
            for(auto const &fragment:pair.second.fragments)
                native_decal_active_things.insert(fragment.receiver.thing_key);
        native_decal_following=!native_decal_active_things.empty();
    }
    jkgm::decal_world_geometry sprite_world_geometry;
    unsigned sprite_decal_submit_logs=0;
    unsigned sprite_decal_queued_logs=0;
    unsigned sprite_decal_material_logs=0;

    struct static_sprite_decal_mesh {
        uint32_t world=0,signature=0;
        std::array<float,12> transform{};
        std::vector<jkgm::decal_world_surface_geometry> receivers;
    };
    std::unordered_map<uint64_t,static_sprite_decal_mesh> sprite_static_meshes;
    jkgm::decal_world_geometry sprite_static_receiver_world;
    std::vector<uint64_t> sprite_static_receiver_owners;
    uint32_t sprite_static_world=0;
    uint64_t sprite_static_revision=1;
    bool sprite_static_receivers_dirty=true;
    unsigned sprite_static_mesh_logs=0;
    unsigned sprite_static_projection_logs=0;

    void reset_static_sprite_decal_meshes(uint32_t world)
    {
        sprite_static_meshes.clear();
        // Initial static-receiver setup can follow a moving decal created
        // in the same level. Do not discard it unless the world changed.
        if(sprite_static_world!=0 && sprite_static_world!=world)
            clear_moving_sprite_decals();
        sprite_static_receiver_world.clear();
        sprite_static_receiver_owners.clear();
        sprite_static_projection_logs=0;
        sprite_static_mesh_logs=0;
        sprite_static_world=world;
        sprite_static_receivers_dirty=true;
        ++sprite_static_revision;
    }

    // Eligibility and world identity are common to the whole native draw.
    native_static_receiver_state read_native_static_receiver()
    {
        constexpr uintptr_t current_rdmodel_thing=0x0073C320U;
        if(!gpu_span_readable(reinterpret_cast<void const *>(
                                  current_rdmodel_thing),4))return {};
        uint32_t rd=0;
        std::memcpy(&rd,reinterpret_cast<void const *>(current_rdmodel_thing),4);
        if(!gpu_span_readable(reinterpret_cast<void const *>(rd),0x48U))
            return {};
        uint32_t rd_type=0,owner=0;
        std::memcpy(&rd_type,reinterpret_cast<void const *>(rd),4);
        std::memcpy(&owner,reinterpret_cast<void const *>(rd+0x44U),4);
        if(rd_type!=1 || !jkgm::decal_native_address_ok(owner) ||
           !gpu_span_readable(reinterpret_cast<void const *>(owner),0xc8U) ||
           rd!=owner+0xc4U)return {};
        uint32_t type=0,move_type=0,collision=0,signature=0;
        std::memcpy(&type,reinterpret_cast<void const *>(owner+0x0cU),4);
        std::memcpy(&move_type,reinterpret_cast<void const *>(owner+0x10U),4);
        std::memcpy(&collision,reinterpret_cast<void const *>(owner+0x28U),4);
        std::memcpy(&signature,reinterpret_cast<void const *>(owner+0x74U),4);
        if(!type || move_type!=0 || collision!=3)return {};
        constexpr uintptr_t world_ptr=
            jkgm::engine_material_debug::current_world_global;
        if(!gpu_span_readable(reinterpret_cast<void const *>(world_ptr),4))
            return {};
        uint32_t world=0;
        std::memcpy(&world,reinterpret_cast<void const *>(world_ptr),4);
        if(!jkgm::decal_native_address_ok(world))return {};
        return {owner,signature,world};
    }

    // rdModel3_DrawMesh supplies the composed WORLD joint transform.
    // Only stationary collide=3 Things are eligible for long-lived caching.
    void capture_static_sprite_decal_mesh(void *mesh,void *placement)
    {
        if(!the_config || !the_config->enable_decals ||
           !mesh || !placement)return;
        auto const receiver=jkgm::native_draw_read(active_model_mesh_state,
            &native_model_mesh_state::static_receiver,read_native_static_receiver);
        if(!receiver.owner)return;
        uint32_t const owner=receiver.owner,signature=receiver.signature,
            world=receiver.world;
        if(sprite_static_world!=world)
            reset_static_sprite_decal_meshes(world);
        // Mesh header is read only on a miss. Don't validate the mesh
        // allocation merely to locate an existing receiver cache entry.
        // For nonstatic Things avoid validating the placement altogether.
        if(!gpu_span_readable(placement,12*sizeof(float)))return;
        jkgm::gpu_3do_matrix34 transform{};
        std::memcpy(transform.data(),placement,sizeof(transform));
        if(!jkgm::gpu_3do_matrix_finite(transform))return;
        // Static architecture normally keeps the same Thing, mesh and
        // transform for thousands of frames. Check the receiver cache
        // BEFORE traversing its vertex/face memory. In a cache hit these
        // expensive VirtualQuery validations and buffer reads are redundant.
        // The existing world/signature/transform checks are unchanged.
        uint64_t const key=(uint64_t(owner)<<32) |
            uint32_t(reinterpret_cast<uintptr_t>(mesh));
        auto existing=sprite_static_meshes.find(key);
        if(existing!=sprite_static_meshes.end() &&
           existing->second.world==world &&
           existing->second.signature==signature &&
           existing->second.transform==transform)return;
        if(existing==sprite_static_meshes.end() &&
           sprite_static_meshes.size()>=4096U)return;
        if(!gpu_span_readable(mesh,sizeof(native_mesh)))return;
        native_mesh source{};
        std::memcpy(&source,mesh,sizeof(source));
        if(source.num_faces<1 || source.num_faces>8192 ||
           source.num_vertices<3 || source.num_vertices>65536 ||
           !gpu_span_readable(source.vertices,
                     size_t(source.num_vertices)*3U*sizeof(float)) ||
           !gpu_span_readable(source.faces,
                     size_t(source.num_faces)*sizeof(native_face)))return;
        static_sprite_decal_mesh updated{};
        updated.world=world;
        updated.signature=signature;
        updated.transform=transform;
        updated.receivers.reserve(static_cast<size_t>(source.num_faces));
        for(int fi=0;fi<source.num_faces;++fi) {
            native_face face{};
            std::memcpy(&face,source.faces+size_t(fi)*sizeof(face),
                        sizeof(face));
            if(face.geo<2 || face.count<3 || face.count>128 ||
               !gpu_span_readable(face.pos_indices,
                                  size_t(face.count)*sizeof(int)))
                continue;
            std::vector<jkgm::decal_vec3> local;
            local.reserve(face.count);
            bool valid=true;
            for(unsigned vi=0;vi<face.count;++vi) {
                int idx=0;
                std::memcpy(&idx,face.pos_indices+vi,sizeof(idx));
                if(idx<0 || idx>=source.num_vertices) {
                    valid=false;break;
                }
                jkgm::decal_vec3 v{};
                std::memcpy(v.data(),source.vertices+size_t(idx)*3U,
                            3U*sizeof(float));
                if(!jkgm::decal_finite(v)) {valid=false;break;}
                local.push_back(v);
            }
            if(!valid)continue;
            jkgm::decal_world_surface_geometry receiver{};
            if(jkgm::build_static_sprite_receiver(
                    transform,local,uint32_t(fi),receiver))
                updated.receivers.push_back(std::move(receiver));
        }
        if(existing!=sprite_static_meshes.end())
            sprite_static_meshes.erase(existing);
        if(!updated.receivers.empty())
            sprite_static_meshes.emplace(key,std::move(updated));
        sprite_static_receivers_dirty=true;
        ++sprite_static_revision;
        if(the_config->profile_renderer_verbose &&
           sprite_static_mesh_logs++<12U)
            LOG_INFO("SPR decal static3do captured thing=",owner,
                     " mesh=",reinterpret_cast<uintptr_t>(mesh),
                     " faces=",source.num_faces);
    }

    void rebuild_static_sprite_decal_receivers(uint32_t world)
    {
        if(sprite_static_world!=world)
            reset_static_sprite_decal_meshes(world);
        if(!sprite_static_receivers_dirty)return;
        sprite_static_receiver_world.clear();
        sprite_static_receiver_owners.clear();
        sprite_static_receiver_world.world=world;
        constexpr size_t limit=100000U;
        for(auto const &item:sprite_static_meshes) {
            if(item.second.world!=world)continue;
            if(item.second.receivers.size()>
               limit-sprite_static_receiver_world.receivers.size())
                break;
            uint64_t const owner=(item.first&0xffffffff00000000ULL)|item.second.signature;
            for(auto const &receiver:item.second.receivers) {
                // Give the flattened static receiver a unique index so the
                // clipped triangles can retain exact Thing ownership.
                auto copy=receiver;
                copy.surface_index=uint32_t(sprite_static_receiver_owners.size());
                sprite_static_receiver_world.receivers.push_back(std::move(copy));
                sprite_static_receiver_owners.push_back(owner);
            }
        }
        sprite_static_receiver_world.surface_count=static_cast<uint32_t>(
            sprite_static_receiver_world.receivers.size());
        sprite_static_receiver_world.valid_world=true;
        sprite_static_receiver_world.acceleration.build(
            sprite_static_receiver_world.receivers);
        sprite_static_receivers_dirty=false;
    }

    // When a model is visible through the native fallback path, reuse the
    // original rdMesh/rdFace geometry solely as temporary decal receivers.
    // Only called for candidates near a NEW impact, never every frame for
    // existing decals. The game's native draw and geometry remain untouched.
    bool build_native_moving_decal_receiver_world(
        native_moving_decal_receiver const &candidate,
        jkgm::decal_vec3 const &impact,jkgm::decal_world_geometry &out,
        float margin=0.75f)
    {
        if(!candidate.mesh ||
           !gpu_span_readable(reinterpret_cast<void const *>(candidate.mesh),
                              sizeof(native_mesh)))return false;
        native_mesh source{};
        std::memcpy(&source,
                    reinterpret_cast<void const *>(candidate.mesh),
                    sizeof(source));
        if(source.num_vertices<3 || source.num_vertices>65536 ||
           source.num_faces<1 || source.num_faces>8192)return false;
        // The Thing's COLLISION sphere does not bound decal receivers.
        // Native rdMesh.radius may also be stale for translated nodes or
        // edited R/L/U geometry. Use actual transformed mesh vertices for a
        // conservative broadphase, independent of both sphere radii.
        if(!gpu_span_readable(source.vertices,
                size_t(source.num_vertices)*3U*sizeof(float)) ||
           !gpu_span_readable(source.faces,
                size_t(source.num_faces)*sizeof(native_face)))
            return false;
        jkgm::decal_vec3 low{{
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max()}};
        jkgm::decal_vec3 high{{
            -std::numeric_limits<float>::max(),
            -std::numeric_limits<float>::max(),
            -std::numeric_limits<float>::max()}};
        for(int v=0;v<source.num_vertices;++v) {
            jkgm::decal_vec3 local{};
            std::memcpy(local.data(),source.vertices+size_t(v)*3U,
                        sizeof(float)*3U);
            if(!jkgm::decal_finite(local))return false;
            auto const position=jkgm::gpu_3do_native_transform_point(
                candidate.transform,local);
            if(!jkgm::decal_finite(position))return false;
            for(int axis=0;axis<3;++axis) {
                low[axis]=std::min(low[axis],position[axis]);
                high[axis]=std::max(high[axis],position[axis]);
            }
        }
        if(!std::isfinite(margin) || margin<0.0f)return false;
        for(int axis=0;axis<3;++axis)
            if(impact[axis]<low[axis]-margin ||
               impact[axis]>high[axis]+margin)
                return false;
        jkgm::decal_world_geometry world{};
        world.valid_world=true;
        world.receivers.reserve(
            static_cast<size_t>(std::min(source.num_faces,128)));
        for(int fi=0;fi<source.num_faces;++fi) {
            native_face face{};
            std::memcpy(&face,source.faces+
                        size_t(fi)*sizeof(face),sizeof(face));
            if(face.geo<2 || face.count<3 || face.count>128 ||
               !gpu_span_readable(face.pos_indices,
                                  size_t(face.count)*sizeof(int)))
                continue;
            std::vector<jkgm::decal_vec3> vertices;
            vertices.reserve(face.count);
            bool valid=true;
            for(unsigned k=0;k<face.count;++k) {
                int index=0;
                std::memcpy(&index,face.pos_indices+k,sizeof(index));
                if(index<0 || index>=source.num_vertices) {
                    valid=false;break;
                }
                jkgm::decal_vec3 vertex{};
                std::memcpy(vertex.data(),source.vertices+size_t(index)*3U,
                            sizeof(float)*3U);
                if(!jkgm::decal_finite(vertex)) {
                    valid=false;break;
                }
                vertices.push_back(vertex);
            }
            if(!valid)continue;
            jkgm::decal_world_surface_geometry receiver{};
            if(jkgm::build_static_sprite_receiver(
                   candidate.transform,vertices,static_cast<uint32_t>(fi),
                   receiver))
                world.receivers.push_back(std::move(receiver));
        }
        world.surface_count=static_cast<uint32_t>(world.receivers.size());
        if(world.receivers.empty())return false;
        out=std::move(world);
        return true;
    }

    // Select the nearest actual face in either GPU-cached or native-fallback
    // 3DOs. No collision-mode or filename rules are involved.
    bool try_submit_moving_sprite_decal(
        uint64_t sprite_key,uint32_t world,uintptr_t sprite,
        void const *rd_thing,std::array<float,12> const &pose,
        float const *size,float const *offset,float roll,
        jkgm::sprite_instance_info const &info,
        jkgm::sprite_decal_resource const &resource,
        uint32_t sprite_owner,uint32_t sprite_signature,
        std::vector<jkgm::sprite_decal_receiver_view> const &gpu_receivers)
    {
        auto trace_probe=[&](char const *outcome,uint32_t triangles=0U) {
            if(!the_config || !the_config->profile_renderer)return;
            static unsigned logs=0;
            if(logs++>=80U)return;
            LOG_INFO("SPR moving probe outcome=",outcome,
                     " sprite=",sprite_key,
                     " gpu_instances=",gpu_receivers.size(),
                     " native_instances=",native_moving_decal_receivers.size(),
                     " triangles=",triangles);
        };
        auto existing=moving_sprite_decals.find(sprite_key);
        if(existing!=moving_sprite_decals.end()) {
            auto &old=existing->second;
            if(old.world==world && old.sprite_resource==sprite &&
               old.sprite_thing==((uint64_t(sprite_owner)<<32)|
                                   sprite_signature) &&
               moving_sprite_decal_source_alive(old,sprite_key) &&
               !old.fragments.empty() &&
               std::all_of(old.fragments.begin(),old.fragments.end(),
                    [](moving_sprite_decal_fragment const &f) {
                        return moving_sprite_decal_receiver_alive(f);
                    })) {
                old.opacity=info.opacity;
                return std::all_of(old.fragments.begin(),old.fragments.end(),
                    [](moving_sprite_decal_fragment const &f) {
                        return f.geometry &&
                            gpu_mesh_materials_ready(*f.geometry);
                    });
            }
            moving_sprite_decals.erase(existing);
        }
        if(sprite_owner<0x10000U || sprite_signature==0 ||
           (gpu_receivers.empty() &&
            native_moving_decal_receivers.empty()) ||
           moving_sprite_decals.size()>=1024U)
            return false;
        jkgm::sprite_axes const source_axes{
            {{pose[0],pose[1],pose[2]}},
            {{pose[3],pose[4],pose[5]}},
            {{pose[6],pose[7],pose[8]}}
        };
        jkgm::decal_vec3 impact{{
            pose[9]+offset[0]*source_axes.right[0]+
                     offset[1]*source_axes.look[0]+
                     offset[2]*source_axes.up[0],
            pose[10]+offset[0]*source_axes.right[1]+
                      offset[1]*source_axes.look[1]+
                      offset[2]*source_axes.up[1],
            pose[11]+offset[0]*source_axes.right[2]+
                      offset[1]*source_axes.look[2]+
                      offset[2]*source_axes.up[2]
        }};
        if(!jkgm::decal_finite(impact))return false;
        float const depth=jkgm::sprite_decal_projection_depth_for_size(
            size[0]*info.width,size[1]*info.height);
        float const near_radius=jkgm::sprite_decal_receiver_search_radius(depth);
        if(!(near_radius>0.0f))return false;
        // The SPR inherits its creator's Right/Look/Up basis via CreateThing.
        // In projectile COGs, +Look is the direction of travel. Search this
        // short trajectory against the actual ANIMATED receiver triangles,
        // not just the spherical collision hull. Search reach is independent
        // of the much smaller visible decal projection depth.
        constexpr float ray_reach=0.25f;
        constexpr float max_ray_miss=0.06f;
        float const discovery_radius=std::max(
            near_radius,ray_reach+max_ray_miss);
        size_t const invalid=std::numeric_limits<size_t>::max();
        size_t best_gpu=invalid,best_native=invalid;
        float best_score=std::numeric_limits<float>::infinity();
        jkgm::decal_vec3 best_normal{},best_position=impact;
        jkgm::decal_mesh_contact best_contact{};
        auto consider=[&](jkgm::decal_world_geometry const &receivers,
                          size_t index,bool native) {
            // Hits along the projectile path take priority; when the sphere
            // is grazed and the ray misses, snap only within a bounded
            // lateral distance. Geometry snapshots exist only on creation.
            auto const contact=jkgm::find_decal_mesh_contact(
                receivers,impact,source_axes.look,
                ray_reach,ray_reach,max_ray_miss);
            if(contact.valid) {
                if(!jkgm::decal_mesh_contact_better(contact,best_contact))
                    return;
                best_contact=contact;
                best_normal=contact.normal;
                best_position=contact.position;
            } else {
                // Legacy decals may have default orientation rather than a
                // projectile-derived Look. Keep the old near-face behavior
                // when no directional contact has succeeded.
                if(best_contact.valid)return;
                auto const nearest=jkgm::find_nearest_decal_surface(
                    jkgm::decal_world_geometry{},receivers,impact,
                    jkgm::decal_vec3{{0,0,0}},near_radius);
                if(!nearest.valid || nearest.distance>=best_score)return;
                best_score=nearest.distance;
                best_normal=nearest.normal;
                best_position=impact;
            }
            best_native=native?index:invalid;
            best_gpu=native?invalid:index;
        };
        for(size_t i=0;i<gpu_receivers.size();++i) {
            auto const &inst=gpu_receivers[i];
            if(!inst.receiver_state().decal_receiver_thing || !inst.receiver_state().decal_receiver_model ||
               !inst.receiver_state().decal_receiver_mesh ||
               !jkgm::sprite_decal_moving_receiver_near(
                    inst,impact,discovery_radius))
                continue;
            auto receivers=jkgm::sprite_decal_moving_receiver_world(inst);
            if(!receivers.valid_world || receivers.receivers.empty())continue;
            consider(receivers,i,false);
        }
        for(size_t i=0;i<native_moving_decal_receivers.size();++i) {
            auto const &candidate=native_moving_decal_receivers[i];
            jkgm::decal_world_geometry receivers{};
            if(!build_native_moving_decal_receiver_world(
                   candidate,impact,receivers,discovery_radius))continue;
            consider(receivers,i,true);
        }
        if(best_gpu==invalid && best_native==invalid) {
            trace_probe("no_mesh_contact");
            return false;
        }
        if(the_config->profile_renderer) {
            static uint32_t snap_logs=0;
            if(snap_logs++<32U) {
                auto const delta=jkgm::decal_sub(best_position,impact);
                std::ostringstream msg;
                msg<<"SPR moving mesh_snap method="
                   <<(best_contact.valid
                       ?(best_contact.ray_hit?"ray":"closest_path")
                       :"legacy_nearest")
                   <<" displacement="<<std::sqrt(jkgm::decal_dot(delta,delta))
                   <<" miss="<<(best_contact.valid?best_contact.miss:0.0f)
                   <<" travel="<<(best_contact.valid?best_contact.travel:0.0f);
                LOG_INFO(msg.str());
            }
        }
        // Select an entire receiving Thing, not a single rdMesh node.
        // Multiple independently moving nodes may intersect one projector.
        uint64_t const receiver_thing=best_native!=invalid
            ?native_moving_decal_receivers[best_native].thing
            :gpu_receivers[best_gpu].receiver_state().decal_receiver_thing;
        uintptr_t const receiver_model=best_native!=invalid
            ?native_moving_decal_receivers[best_native].model
            :gpu_receivers[best_gpu].receiver_state().decal_receiver_model;
        jkgm::sprite_axes aligned{};
        if(!jkgm::sprite_decal_attachment_axes(
                source_axes,best_normal,aligned))return false;
        jkgm::decal_projector projector{};
        // Rebuild around the TRUE mesh contact rather than the sphere hit.
        // The SPR resource's local offset was already included in impact;
        // do not apply it a second time. Native Thing state stays untouched.
        if(!jkgm::make_sprite_decal_projector(
                aligned,best_position,{{0,0,0}},
                size[0],size[1],info.width,info.height,roll,projector))
            return false;
        moving_sprite_decal entry{};
        entry.world=world;
        entry.sprite_resource=sprite;
        entry.sprite_thing=(uint64_t(sprite_owner)<<32)|sprite_signature;
        entry.last_visible_frame=gpu_frame_serial;
        entry.opacity=info.opacity;
        auto const read_current_geo=[](uintptr_t address,
                                      void *dest,size_t length) {
            if(!gpu_span_readable(
                   reinterpret_cast<void const *>(address),length))
                return false;
            std::memcpy(dest,reinterpret_cast<void const *>(address),length);
            return true;
        };
        uint32_t const captured_geo=best_native!=invalid
            ?native_moving_decal_receivers[best_native].geoset
            :gpu_receivers[best_gpu].receiver_state().decal_receiver_geoset;
        uint32_t const hit_geoset=captured_geo!=0xffffffffU
            ?captured_geo
            :jkgm::read_sprite_decal_active_geoset(
                read_current_geo,
                uintptr_t(uint32_t(receiver_thing>>32U))+0xc4U,
                receiver_model);
        constexpr uint32_t max_decal_triangles=2048U;
        constexpr size_t max_decal_mesh_fragments=64U;
        struct receiver_piece {
            jkgm::sprite_decal_receiver_identity identity{};
            uint32_t occurrence=0;
            bool native_fallback=false;
            jkgm::gpu_3do_matrix34 transform{};
        };
        // Stage every animated node of the chosen Thing before clipping any
        // of them. This permits a single depth fit and a single smooth
        // normal field across separate chest, belly, limb, etc. meshes.
        // Geometry is still converted to EACH node's local coordinates for
        // ordinary animation/following after the one-shot projection.
        std::vector<receiver_piece> pieces;
        std::vector<jkgm::decal_world_geometry> piece_worlds;
        pieces.reserve(16);
        piece_worlds.reserve(16);
        float const extent=0.5f*std::sqrt(
            projector.width*projector.width+
            projector.height*projector.height)+
            jkgm::sprite_decal_projection_max_depth;
        for(auto const &inst:gpu_receivers) {
            if(pieces.size()>=max_decal_mesh_fragments)break;
            if(inst.receiver_state().decal_receiver_thing!=receiver_thing ||
               inst.receiver_state().decal_receiver_model!=receiver_model ||
               !jkgm::sprite_decal_moving_receiver_near(
                   inst,best_position,extent))continue;
            auto receivers=jkgm::sprite_decal_moving_receiver_world(inst);
            if(!receivers.valid_world || receivers.receivers.empty())continue;
            pieces.push_back({{inst.receiver_state().decal_receiver_thing,
                               inst.receiver_state().decal_receiver_model,
                               inst.receiver_state().decal_receiver_mesh,
                               inst.receiver_state().decal_receiver_revision},
                              inst.receiver_state().decal_receiver_occurrence,false,
                              inst.transform});
            piece_worlds.emplace_back(std::move(receivers));
        }
        for(auto const &native:native_moving_decal_receivers) {
            if(pieces.size()>=max_decal_mesh_fragments)break;
            if(native.thing!=receiver_thing ||
               native.model!=receiver_model)continue;
            jkgm::decal_world_geometry receivers{};
            if(!build_native_moving_decal_receiver_world(
                   native,best_position,receivers,extent))continue;
            pieces.push_back({{native.thing,native.model,
                               native.mesh,native.revision},
                              native.occurrence,true,native.transform});
            piece_worlds.emplace_back(std::move(receivers));
        }
        float const initial_depth=projector.depth;
        bool const expanded_depth=
            jkgm::fit_moving_decal_multimesh_depth(projector,piece_worlds);
        struct staged_piece {
            size_t index=0;
            jkgm::decal_world_scan scan{};
        };
        std::vector<staged_piece> staged;
        staged.reserve(pieces.size());
        uint32_t remaining=max_decal_triangles,total_triangles=0;
        for(size_t i=0;i<pieces.size() && remaining>0;++i) {
            auto scan=jkgm::project_cached_decal_world(
                piece_worlds[i],projector,remaining,true,true);
            if(!scan.valid_world || scan.truncated ||
               scan.triangles.empty())continue;
            uint32_t const count=static_cast<uint32_t>(
                scan.triangles.size());
            total_triangles+=count;
            remaining-=count;
            staged.push_back({i,std::move(scan)});
        }
        // UV wrapping and angular opacity both use averaged normals.
        // Accumulate across ALL receiving nodes first: doing this for each
        // mesh independently creates hard splits at animated node seams.
        jkgm::decal_normal_map shared_normals;
        shared_normals.reserve(size_t(total_triangles)*3U);
        bool normals_ok=true;
        for(auto const &piece:staged)
            if(!jkgm::accumulate_sprite_decal_normals(
                   piece.scan,projector,shared_normals)) {
                normals_ok=false;
                break;
            }
        if(normals_ok)for(auto const &part:staged) {
            auto const &piece=pieces[part.index];
            jkgm::sprite_decal_mesh mesh{};
            if(!jkgm::make_sprite_decal_gpu_mesh(
                    part.scan,projector,resource.material,
                    resource.texcoords,info.opacity,mesh,true,true,
                    &shared_normals) || !mesh.geometry) {
                trace_probe("projection_or_gpu_mesh_failed",
                    static_cast<uint32_t>(part.scan.triangles.size()));
                continue;
            }
            if(!jkgm::sprite_decal_geometry_to_receiver_local(
                    *mesh.geometry,piece.transform)) {
                trace_probe("receiver_transform_noninvertible",
                    static_cast<uint32_t>(part.scan.triangles.size()));
                continue;
            }
            moving_sprite_decal_fragment fragment{};
            fragment.receiver=piece.identity;
            fragment.occurrence=piece.occurrence;
            fragment.geoset=hit_geoset;
            fragment.native_fallback=piece.native_fallback;
            fragment.id=next_gpu_id++;
            fragment.native_structure=native_decal_mesh_structure_signature(
                reinterpret_cast<void const *>(piece.identity.mesh));
            fragment.last_drawn_frame=gpu_frame_serial;
            fragment.geometry=std::move(mesh.geometry);
            entry.fragments.push_back(std::move(fragment));
        }

        if(entry.fragments.empty()) {
            trace_probe("no_projected_mesh_fragments");
            return false;
        }
        // Project this SAME impact onto every other GeoSet, once, while
        // JK's animated joint matrices are still available. The current
        // fragments above continue to follow the exact native meshes.
        // Alternative LODs are cached as separate receiver-local fragments,
        // so switching GeoSets requires neither a new projectile nor
        // reprojection on the render thread.
        {
            auto const read=[](uintptr_t address,void *dest,size_t length) {
                if(!gpu_span_readable(
                       reinterpret_cast<void const *>(address),length))
                    return false;
                std::memcpy(dest,reinterpret_cast<void const *>(address),
                            length);
                return true;
            };
            uintptr_t const source_mesh=best_native!=invalid
                ?native_moving_decal_receivers[best_native].mesh
                :gpu_receivers[best_gpu].receiver_state().decal_receiver_mesh;
            auto const &source_pose=best_native!=invalid
                ?native_moving_decal_receivers[best_native].transform
                :gpu_receivers[best_gpu].transform;
            auto const alternate=jkgm::enumerate_sprite_decal_lod_meshes(
                read,uintptr_t(uint32_t(receiver_thing>>32U))+0xc4U,
                receiver_model,source_mesh,source_pose,hit_geoset);
            size_t added_lod_fragments=0U;
            for(uint32_t lod=0;lod<4U;++lod) {
                std::vector<jkgm::sprite_decal_geoset_mesh> lod_nodes;
                std::vector<jkgm::decal_world_geometry> lod_worlds;
                lod_nodes.reserve(32U);
                lod_worlds.reserve(32U);
                for(auto const &alternate_node:alternate) {
                    if(alternate_node.geoset!=lod ||
                       lod_nodes.size()>=max_decal_mesh_fragments)
                        continue;
                    native_moving_decal_receiver candidate{};
                    candidate.thing=receiver_thing;
                    candidate.model=receiver_model;
                    candidate.mesh=alternate_node.mesh;
                    candidate.transform=alternate_node.transform;
                    candidate.occurrence=alternate_node.occurrence;
                    candidate.revision=native_decal_mesh_structure_signature(
                        reinterpret_cast<void const *>(candidate.mesh));
                    if(!candidate.revision)continue;
                    jkgm::decal_world_geometry world_geometry{};
                    if(!build_native_moving_decal_receiver_world(
                            candidate,best_position,world_geometry,extent))
                        continue;
                    lod_nodes.push_back(alternate_node);
                    lod_worlds.push_back(std::move(world_geometry));
                }
                if(lod_nodes.empty())continue;
                jkgm::decal_projector lod_projector=projector;
                jkgm::fit_moving_decal_multimesh_depth(
                    lod_projector,lod_worlds);
                struct lod_scan {
                    size_t index=0;
                    jkgm::decal_world_scan scan{};
                };
                std::vector<lod_scan> projected;
                uint32_t lod_remaining=max_decal_triangles;
                for(size_t i=0;i<lod_nodes.size() && lod_remaining>0U;++i) {
                    auto scan=jkgm::project_cached_decal_world(
                        lod_worlds[i],lod_projector,lod_remaining,true,true);
                    if(!scan.valid_world || scan.truncated ||
                       scan.triangles.empty())continue;
                    lod_remaining-=static_cast<uint32_t>(
                        scan.triangles.size());
                    projected.push_back({i,std::move(scan)});
                }
                jkgm::decal_normal_map normals;
                bool valid=true;
                for(auto const &part:projected)
                    if(!jkgm::accumulate_sprite_decal_normals(
                           part.scan,lod_projector,normals)) {
                        valid=false;break;
                    }
                if(!valid)continue;
                for(auto const &part:projected) {
                    auto const &node=lod_nodes[part.index];
                    jkgm::sprite_decal_mesh projected_mesh{};
                    if(!jkgm::make_sprite_decal_gpu_mesh(
                           part.scan,lod_projector,resource.material,
                           resource.texcoords,info.opacity,
                           projected_mesh,true,true,&normals) ||
                       !projected_mesh.geometry ||
                       !jkgm::sprite_decal_geometry_to_receiver_local(
                           *projected_mesh.geometry,node.transform))
                        continue;
                    moving_sprite_decal_fragment fragment{};
                    fragment.receiver={receiver_thing,receiver_model,
                        node.mesh,native_decal_mesh_structure_signature(
                            reinterpret_cast<void const *>(node.mesh))};
                    if(!fragment.receiver.mesh_revision)continue;
                    fragment.native_fallback=true;
                    fragment.occurrence=node.occurrence;
                    fragment.node_index=node.node;
                    fragment.geoset=node.geoset;
                    fragment.id=next_gpu_id++;
                    fragment.native_structure=fragment.receiver.mesh_revision;
                    fragment.last_drawn_frame=gpu_frame_serial;
                    fragment.geometry=std::move(projected_mesh.geometry);
                    entry.fragments.push_back(std::move(fragment));
                    ++added_lod_fragments;
                }
            }
            if(the_config && the_config->profile_renderer &&
               !alternate.empty()) {
                static unsigned lod_logs=0;
                if(lod_logs++<32U)
                    LOG_INFO("SPR moving LOD preprojection alternate_nodes=",
                             alternate.size()," fragments=",
                             added_lod_fragments);
            }
        }
        if(the_config->profile_renderer) {
            static uint32_t multi_logs=0;
            if(multi_logs++<48U) {
                std::ostringstream msg;
                msg<<"SPR moving multimesh candidate_nodes="<<pieces.size()
                   <<" projected_nodes="<<staged.size()
                   <<" fragments="<<entry.fragments.size()
                   <<" depth="<<initial_depth
                   <<" fitted_depth="<<projector.depth
                   <<" adapted="<<expanded_depth;
                LOG_INFO(msg.str());
            }
        }
        auto inserted=moving_sprite_decals.emplace(
            sprite_key,std::move(entry));
        auto const &stored=inserted.first->second;
        if(the_config->profile_renderer) {
            static uint32_t logged=0;
            if(logged++<24U)
                LOG_INFO("SPR moving decal created sprite=",sprite_key,
                         " receiver=",receiver_thing,
                         " fragments=",stored.fragments.size(),
                         " triangles=",total_triangles);
        }
        // The MAT may be warming up; keep the projected pieces cached
        // and submit them when texture residency becomes available.
        return std::all_of(stored.fragments.begin(),stored.fragments.end(),
            [](moving_sprite_decal_fragment const &f) {
                return f.geometry && gpu_mesh_materials_ready(*f.geometry);
            });
    }

    bool submit_native_sprite_decal(
        void const *rd_thing,void const *orientation,
        jkgm::sprite_instance_info const &info)
    {
        if(!the_config || !the_config->enable_decals ||
           !rd_thing || !orientation ||
           !gpu_span_readable(rd_thing,8) ||
           !gpu_span_readable(orientation,12*sizeof(float)))
            return false;
        uintptr_t sprite=0;
        std::memcpy(&sprite,static_cast<uint8_t const *>(rd_thing)+4,4);
        uint32_t authored_type=0;
        if(!gpu_span_readable(reinterpret_cast<void const *>(sprite),0xa4) ||
           !sprite_types.lookup(reinterpret_cast<void const *>(sprite),
                               reinterpret_cast<char const *>(sprite),
                               authored_type) ||
           authored_type!=jkgm::sprite_project_decal)
            return false;
        const auto read=[](uintptr_t at,void *dst,size_t n)->bool {
            if(!gpu_span_readable(reinterpret_cast<void const *>(at),n))
                return false;
            std::memcpy(dst,reinterpret_cast<void const *>(at),n);
            return true;
        };
        uint32_t world=0;
        if(!read(jkgm::engine_material_debug::current_world_global,
                 &world,4) || !jkgm::decal_native_address_ok(world))
            return false;
        std::array<float,12> m{};
        std::memcpy(m.data(),orientation,sizeof(m));
        if(!jkgm::gpu_3do_matrix_finite(m))return false;
        float size[4]{},offset[3]{};
        if(!read(sprite+0x4c,size,sizeof(size)) ||
           !read(sprite+0xa0,offset,sizeof(offset)))
            return false;
        float const roll=current_sprite_roll(rd_thing);
        std::array<float,10> const settings{{
            size[0],size[1],size[2],size[3],
            offset[0],offset[1],offset[2],
            info.width,info.height,roll
        }};
        jkgm::sprite_decal_resource resource{};
        if(!jkgm::read_sprite_decal_resource(read,sprite,resource))
            return false;
        jkgm::decal_vec3 attached_normal{};
        bool attached_to_face=false;
        // rdThing.pThing lives at +0x44. This is the same native
        // attachment data already used by GetThingAttachNormal().
        uint32_t owner=0,thing_signature=0;
        if(read(reinterpret_cast<uintptr_t>(rd_thing)+0x44,&owner,4) &&
           jkgm::decal_native_address_ok(owner)) {
            read(uintptr_t(owner)+0x74,&thing_signature,4);
            attached_to_face=jkgm::read_thing_attachment_normal(
                read,owner,attached_normal);
        }
        uint64_t const key=(uint64_t(world)<<32) |
            uint32_t(reinterpret_cast<uintptr_t>(rd_thing));
        auto it=sprite_gpu_decals.find(key);
        bool const split_receivers=the_config->experimental_impostors &&
            the_config->impostor_whole_model && the_config->impostor_early_model;
        bool const hit=it!=sprite_gpu_decals.end() &&
            it->second.split_receivers==split_receivers &&
            it->second.object_revision==sprite_static_revision &&
            it->second.world==world && it->second.resource==sprite &&
            it->second.material==resource.material &&
            it->second.thing_signature==thing_signature &&
            it->second.settings==settings &&
            it->second.attached_to_face==attached_to_face &&
            jkgm::sprite_decal_pose_stable(
                it->second.matrix,m,attached_to_face) &&
            (!attached_to_face ||
             jkgm::sprite_decal_normals_stable(
                 it->second.attached_normal,attached_normal));
        // A projected SPR may have TWO independently cached receivers:
        // static world/3DO architecture and a moving Thing. Keep both
        // surfaces visible; moving the Thing must not expose a blood pool
        // that was incorrectly hidden underneath it.
        bool moving_ready=false;
        bool has_moving=false;
        auto moving=moving_sprite_decals.find(key);
        if(moving!=moving_sprite_decals.end()) {
            if(moving->second.world==world &&
               moving->second.sprite_resource==sprite &&
               moving->second.sprite_thing==
                   ((uint64_t(owner)<<32)|thing_signature) &&
               moving_sprite_decal_source_alive(moving->second,key) &&
               !moving->second.fragments.empty() &&
               std::all_of(moving->second.fragments.begin(),
                           moving->second.fragments.end(),
                   [](moving_sprite_decal_fragment const &fragment) {
                       return moving_sprite_decal_receiver_alive(fragment);
                   })) {
                moving->second.opacity=info.opacity;
                has_moving=true;
                moving_ready=std::all_of(
                    moving->second.fragments.begin(),
                    moving->second.fragments.end(),
                    [](moving_sprite_decal_fragment const &fragment) {
                        return fragment.geometry &&
                            gpu_mesh_materials_ready(*fragment.geometry);
                    });
            } else {
                moving_sprite_decals.erase(moving);
            }
        }
        // Registration only: the frame-end pass resolves the request against
        // the COMPLETE visible model list. This avoids drawing-order bugs
        // where a sprite arrives before its actor/car model.
        if(!has_moving && owner>=0x10000U && thing_signature!=0 &&
           pending_moving_decal_requests.size()<2048U) {
            auto const trial=moving_decal_trials.find(key);
            bool const may_retry=trial==moving_decal_trials.end() ||
                trial->second.signature!=thing_signature ||
                trial->second.sprite_resource!=sprite ||
                trial->second.attempts<4;
            if(may_retry) {
                moving_sprite_decal_request request{};
                request.key=key;
                request.world=world;
                request.sprite=sprite;
                request.pose=m;
                request.size={{size[0],size[1],size[2],size[3]}};
                request.offset={{offset[0],offset[1],offset[2]}};
                request.roll=roll;
                request.info=info;
                request.resource=resource;
                request.owner=owner;
                request.signature=thing_signature;
                pending_moving_decal_requests.push_back(std::move(request));
                native_decal_capture_until=std::max(
                    native_decal_capture_until,gpu_frame_serial+5U);
            }
        }
        if(!hit) {
            // Surface normals are needed BEFORE constructing the projector.
            // Unattached impact sprites generally retain UP=(0,0,1), even
            // when created from a projectile hitting a vertical wall.
            if(!sprite_world_geometry.matches(read,world)) {
                auto const begin=std::chrono::steady_clock::now();
                bool const ok=sprite_world_geometry.load(read,world);
                if(the_config->profile_renderer) {
                    auto const micros=std::chrono::duration_cast<
                        std::chrono::microseconds>(
                            std::chrono::steady_clock::now()-begin).count();
                    std::ostringstream msg;
                    msg<<"SPR decal receiver cache loaded="<<ok
                       <<" surfaces="<<sprite_world_geometry.surface_count
                       <<" eligible="<<sprite_world_geometry.receivers.size()
                       <<" build_us="<<micros;
                    LOG_INFO(msg.str());
                }
                if(!ok)return moving_ready;
            }
            rebuild_static_sprite_decal_receivers(world);
            jkgm::sprite_axes axes{
                {{m[0],m[1],m[2]}},{{m[3],m[4],m[5]}},
                {{m[6],m[7],m[8]}}
            };
            jkgm::decal_vec3 chosen_normal=attached_normal;
            bool aligned_to_receiver=attached_to_face;
            if(!attached_to_face) {
                jkgm::decal_vec3 position{{m[9],m[10],m[11]}};
                // The sprite resource's offset is local to its Thing.
                for(int i=0;i<3;++i)
                    position[i]+=offset[0]*axes.right[i]+
                                 offset[1]*axes.look[i]+
                                 offset[2]*axes.up[i];
                auto const camera=jkgm::read_active_render_camera();
                jkgm::decal_vec3 const incoming=camera.valid
                    ?camera.forward:jkgm::decal_vec3{{0,0,0}};
                float const depth=jkgm::sprite_decal_projection_depth_for_size(
                    size[0]*info.width,size[1]*info.height);
                float const radius=jkgm::sprite_decal_receiver_search_radius(depth);
                auto const nearby=jkgm::find_nearest_decal_surface(
                    sprite_world_geometry,sprite_static_receiver_world,
                    position,incoming,radius);
                if(nearby.valid) {
                    chosen_normal=nearby.normal;
                    aligned_to_receiver=true;
                    if(the_config->profile_renderer &&
                       sprite_decal_submit_logs<12U) {
                        LOG_INFO("SPR decal autoalign normal=(",
                                 std::to_string(chosen_normal[0]),",",
                                 std::to_string(chosen_normal[1]),",",
                                 std::to_string(chosen_normal[2]),
                                 ") proximity_score=",
                                 std::to_string(nearby.distance));
                    }
                }
            }
            if(aligned_to_receiver) {
                jkgm::sprite_axes aligned{};
                if(!jkgm::sprite_decal_attachment_axes(
                       axes,chosen_normal,aligned))return moving_ready;
                axes=aligned;
            }
            jkgm::decal_projector projector{};
            if(!jkgm::make_sprite_decal_projector(
                axes,{{m[9],m[10],m[11]}},
                {{offset[0],offset[1],offset[2]}},
                size[0],size[1],info.width,info.height,roll,projector))
                return moving_ready;
            // Let world surfaces wrap perpendicular corners as 3DOs do,
            // but keep rejecting strongly opposite-facing slab undersides.
            auto scan=jkgm::project_cached_decal_world(
                sprite_world_geometry,projector,2048U,true);
            size_t const world_triangles=scan.triangles.size();
            uint32_t object_triangles=0,object_receivers=0;
            if(!sprite_static_receiver_world.receivers.empty() &&
               !scan.truncated && scan.triangles.size()<2048U) {
                // World and stationary 3DO receivers use matching corner
                // wrapping and rely exclusively on draw-time depth bias.
                auto objects=jkgm::project_cached_decal_world(
                    sprite_static_receiver_world,projector,
                    2048U-static_cast<uint32_t>(scan.triangles.size()),
                    true);
                object_triangles=static_cast<uint32_t>(objects.triangles.size());
                object_receivers=objects.receivers;
                scan.truncated|=objects.truncated;
                scan.receivers+=objects.receivers;
                scan.broadphase_candidates+=objects.broadphase_candidates;
                scan.triangles.insert(scan.triangles.end(),
                    objects.triangles.begin(),objects.triangles.end());
            }
            if(the_config->profile_renderer &&
               sprite_static_projection_logs++<16U)
                LOG_INFO("SPR decal static3do projection meshes=",
                         sprite_static_meshes.size(),
                         " faces=",sprite_static_receiver_world.receivers.size(),
                         " clipped_tris=",object_triangles,
                         " clipped_faces=",object_receivers);
            std::vector<cached_static_decal_piece> pieces;
            bool ready=false;
            if(split_receivers && object_triangles && scan.valid_world && !scan.truncated) {
                // Keep world geometry and each stationary Thing separate,
                // but preserve the original shared corner-normal field.
                jkgm::decal_normal_map normals;
                normals.reserve(scan.triangles.size()*3U);
                if(jkgm::accumulate_sprite_decal_normals(scan,projector,normals)) {
                    std::map<uint64_t,jkgm::decal_world_scan> by_owner;
                    for(size_t i=0;i<scan.triangles.size();++i) {
                        auto const &tri=scan.triangles[i];
                        uint64_t const receiver=i<world_triangles?0U:
                            sprite_static_receiver_owners.at(tri.surface_index);
                        auto &part=by_owner[receiver];
                        part.valid_world=true;
                        part.triangles.push_back(tri);
                    }
                    ready=true;
                    for(auto const &part:by_owner) {
                        jkgm::sprite_decal_mesh mesh{};
                        if(!jkgm::make_sprite_decal_gpu_mesh(part.second,projector,
                               resource.material,resource.texcoords,info.opacity,
                               mesh,true,false,&normals)) {
                            ready=false;pieces.clear();break;
                        }
                        pieces.push_back({part.first,next_gpu_id++,std::move(mesh.geometry)});
                    }
                }
            } else {
                jkgm::sprite_decal_mesh mesh{};
                ready=jkgm::make_sprite_decal_gpu_mesh(scan,projector,resource.material,
                    resource.texcoords,info.opacity,mesh,true);
                if(ready)pieces.push_back({0U,next_gpu_id++,std::move(mesh.geometry)});
            }
            if(!ready && the_config->profile_renderer &&
               sprite_decal_submit_logs++<12U) {
                std::ostringstream msg;
                msg<<"SPR decal GPU stage=no_receiver"
                   <<" attached="<<attached_to_face
                   <<" valid_world="<<scan.valid_world
                   <<" surfaces="<<scan.surfaces_seen
                   <<" receivers="<<scan.receivers
                   <<" broadphase="<<scan.broadphase_candidates
                   <<" missed_volume="<<scan.skipped_projection
                   <<" backfaces="<<scan.skipped_backfaces
                   <<" material="<<scan.skipped_material;
                LOG_INFO(msg.str());
            }
            // Cache definitive no-receiver results, too. Otherwise an
            // attached static blood splat can rescan EVERY world polygon on
            // every frame forever. Moving/reoriented/attached Things still
            // invalidate the key, so impact recomputes the projected shape.
            if(!ready && (!scan.valid_world || scan.truncated ||
                          !scan.triangles.empty()))
                return moving_ready;
            cached_runtime_sprite_decal entry{};
            entry.world=world;
            entry.resource=sprite;
            entry.material=resource.material;
            entry.thing_signature=thing_signature;
            entry.object_revision=sprite_static_revision;
            entry.matrix=m;
            entry.attached_to_face=attached_to_face;
            entry.attached_normal=attached_normal;
            entry.settings=settings;
            entry.id=ready?pieces.front().id:0U;
            entry.split_receivers=split_receivers;
            entry.pieces=std::move(pieces);
            // Do not discard EVERY blood splat when crossing the cache
            // limit: that previously caused repeated projection and GPU
            // uploads for all still-visible decals after the 128th entry.
            // Prefer stale-world entries, otherwise evict only the LRU.
            constexpr size_t decal_cache_limit=1024U;
            if(it==sprite_gpu_decals.end() &&
               sprite_gpu_decals.size()>=decal_cache_limit) {
                auto victim=sprite_gpu_decals.begin();
                for(auto candidate=sprite_gpu_decals.begin();
                    candidate!=sprite_gpu_decals.end();++candidate) {
                    if(candidate->second.world!=world) {
                        victim=candidate;
                        break;
                    }
                    if(candidate->second.last_seen_frame<
                       victim->second.last_seen_frame)
                        victim=candidate;
                }
                sprite_gpu_decals.erase(victim);
            }
            it=sprite_gpu_decals.insert_or_assign(key,std::move(entry)).first;
            if(ready && the_config->profile_renderer &&
               sprite_decal_submit_logs++<12U)
                LOG_INFO("SPR decal GPU stage=geometry world=",world,
                         " triangles=",scan.triangles.size(),
                         " receivers=",scan.receivers,
                         " broadphase=",scan.broadphase_candidates,
                         " static3do_tris=",object_triangles,
                         " static3do_receivers=",object_receivers,
                         " attached=",attached_to_face,
                         " id=",it->second.id);
        }
        it->second.last_seen_frame=gpu_frame_serial;
        if(it->second.pieces.empty())return moving_ready; // Cached no-receiver.
        if(!gpu_mesh_materials_ready(*it->second.pieces.front().geometry)) {
            if(the_config->profile_renderer &&
               sprite_decal_material_logs++<12U)
                LOG_INFO("SPR decal GPU stage=mat_wait id=",it->second.id,
                         " native_proc_warmup=",
                         sprite_alpha_hook_active);
            return moving_ready;
        }
        if(the_config->profile_renderer &&
           sprite_decal_material_logs++<12U)
            LOG_INFO("SPR decal GPU stage=mat_ready id=",it->second.id);
        jkgm::gpu_3do_instance inst{};
        inst.transform={{1,0,0, 0,1,0, 0,0,1, 0,0,0}};
        inst.is_projected_decal=true;
        if(owner>=0x10000U && thing_signature!=0U)
            inst.decal_source_owner=(uint64_t(owner)<<32U)|thing_signature;
        inst.decal_opacity=info.opacity;
        inst.effective_light_mode=0.0f;
        // World decals are authored Things, too. Their sector supplies
        // the local tint; Camera-type HUD objects never reach this path.
        if(the_config->enable_sector_crossing_lighting &&
           jkgm::decal_native_address_ok(owner))
            inst.sector_tint_valid=jkgm::read_jk_thing_sector_tint(
                read,owner,inst.sector_tint);
        size_t vertices=0;
        for(auto const &piece:it->second.pieces) {
            if(piece.owner && pending_early_impostor_owners.count(piece.owner))continue;
            auto draw=inst;
            draw.id=piece.id;
            draw.geometry=piece.geometry;
            if(piece.owner) {
                jkgm::gpu_3do_decal_receiver_state receiver{};
                receiver.decal_receiver_thing=piece.owner;
                draw.decal_receiver=std::make_shared<jkgm::gpu_3do_decal_receiver_state const>(receiver);
            }
            vertices+=piece.geometry->vertices.size();
            pending_gpu_instances.emplace_back(std::move(draw));
        }
        if(the_config->profile_renderer &&
           sprite_decal_queued_logs++<12U) {
            std::ostringstream msg;
            msg<<"SPR decal GPU stage=queued id="<<it->second.id
               <<" opacity="<<info.opacity
               <<" vertices="<<vertices;
            LOG_INFO(msg.str());
        }
        return true;
    }

    // Only timer rdSprite_Draw itself, rather than attributing the
    // separate GPU projector geometry build to the native submission path.
    int profile_native_sprite_draw(void *thing,void *orientation)
    {
        auto const previous=sprite_draw_active;
        sprite_draw_active={thing,orientation};
        bool const profiling=the_config && the_config->profile_renderer;
        auto const start=profiling?std::chrono::steady_clock::now()
                                  :std::chrono::steady_clock::time_point{};
        int const result=RealNativeSprite(thing,orientation);
        if(profiling) {
            native_sprite_totals.native_ns+=static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now()-start).count());
            ++native_sprite_totals.native_calls;
            if(result!=0)++native_sprite_totals.native_success;
        }
        sprite_draw_active=previous;
        return result;
    }

    // Ordinary SPRs reuse the existing GPU 3DO shader/material pipeline.
    // Geometry is immutable per .SPR resource; pose, size, roll and alpha
    // are per Thing. Only fully-lit textured quads are eligible initially.
    bool submit_gpu_sprite_quad(void const *rd,void const *orientation,
                                uint32_t type,jkgm::sprite_instance_info const &info)
    {
        auto const reject=[&](size_t reason)->bool {
            if(the_config && the_config->profile_renderer) {
                ++native_sprite_totals.gpu_quad_rejects[reason];
                static unsigned samples=0;
                if(samples++<16U)
                    LOG_INFO("SPR GPU reject stage=",reason,
                             " authored_type=",type,
                             " rdThing=",reinterpret_cast<uintptr_t>(rd));
            }
            return false;
        };
        if(!the_config || !the_config->use_gpu_cache ||
           (type>jkgm::sprite_fixed && !jkgm::sprite_is_flare(type)))
            return false;
        if(!gpu_span_readable(rd,0x48U) ||
           !gpu_span_readable(orientation,12*sizeof(float)))
            return reject(0);
        if(pending_gpu_expanded_count()>=16384U)return reject(7);
        uintptr_t sprite=0;
        std::memcpy(&sprite,static_cast<uint8_t const *>(rd)+4,sizeof(sprite));
        if(!gpu_span_readable(reinterpret_cast<void const *>(sprite),0xacU))
            return reject(0);
        auto const *src=reinterpret_cast<uint8_t const *>(sprite);
        // rdFace is embedded at rdSprite + 0x5c: type, GeoMode, LightMode,
        // TexMode at +4, +8, +12, +16, respectively.
        uint32_t flags=0,geometry=0,lighting=0,texture=0;
        std::memcpy(&flags,src+0x60U,4);
        std::memcpy(&geometry,src+0x64U,4);
        std::memcpy(&lighting,src+0x68U,4);
        std::memcpy(&texture,src+0x6cU,4);
        // Binary-verified native rdSprite_Draw 0x46D362 copies the
        // face's ExtraLight from rdSprite+0x8c into rdProcEntry+0x3c.
        float native_face_extra=0.0f;
        std::memcpy(&native_face_extra,src+0x8cU,sizeof(native_face_extra));
        if(!std::isfinite(native_face_extra))return reject(5);
        native_face_extra=jkgm::clamp_authored_extra_light(
            native_face_extra,the_config->enable_baked_overbright);
        // Emit at most eight distinct native face-mode samples per process.
        if(the_config->profile_renderer) {
            uint64_t const key=(uint64_t(type&255U)<<56) |
                (uint64_t(geometry&255U)<<48) |
                (uint64_t(lighting&255U)<<40) |
                (uint64_t(texture&255U)<<32) | uint64_t(flags);
            static std::array<uint64_t,8> sampled_modes{};
            static size_t sampled_count=0;
            bool seen=false;
            for(size_t i=0;i<sampled_count;++i)
                if(sampled_modes[i]==key)seen=true;
            if(!seen && sampled_count<sampled_modes.size()) {
                sampled_modes[sampled_count++]=key;
                LOG_INFO("SPR GPU face sample type=",type,
                         " geo=",geometry," light=",lighting,
                         " tex=",texture," flags=",flags);
            }
        }
        if(geometry!=3U && geometry!=4U)return reject(1);
        // LightModes 0..3 all qualify. Modes 2/3 temporarily use
        // mode 1's ambient/extra brightness without native dynamic lights.
        if(lighting>3U)return reject(2);
        if((flags&~3U)!=0U)return reject(4);
        if(!std::isfinite(info.opacity) || info.opacity<=0.0f ||
           info.opacity>1.0f)return reject(0);
        const auto read=[](uintptr_t at,void *dst,size_t bytes)->bool {
            if(!gpu_span_readable(reinterpret_cast<void const *>(at),bytes))
                return false;
            std::memcpy(dst,reinterpret_cast<void const *>(at),bytes);
            return true;
        };
        jkgm::sprite_decal_resource resource{};
        if(geometry==3U) {
            // Native solid SPRs have no UV array at all. A MAT still
            // supplies the palette-indexed solid color.
            uint32_t mat=0;
            if(!read(sprite+0x7cU,&mat,4) ||
               !jkgm::decal_native_address_ok(mat))return reject(5);
            resource.material=mat;
            resource.texcoords={0.0f,1.0f,0.0f,1.0f};
        } else if(!jkgm::read_sprite_decal_resource(read,sprite,resource))
            return reject(5);
        float size[4]{},offset[3]{};
        std::memcpy(size,src+0x4cU,sizeof(size));
        std::memcpy(offset,src+0xa0U,sizeof(offset));
        jkgm::gpu_3do_matrix34 pose{},view{},placement{};
        std::memcpy(pose.data(),orientation,sizeof(pose));
        uint32_t camera=0;
        if(!read(0x0073A418U,&camera,4) ||
           !gpu_span_readable(reinterpret_cast<void const *>(camera),
                              8U+sizeof(view)))return reject(6);
        std::memcpy(view.data(),reinterpret_cast<void const *>(
                        uintptr_t(camera)+8U),sizeof(view));
        // Native rdCamera ambient at +0x54 is sampled at this Thing's
        // draw, so sector changes update the light floor per instance.
        float native_ambient=1.0f;
        if(lighting>0U) {
            if(!read(uintptr_t(camera)+0x54U,&native_ambient,4) ||
               !std::isfinite(native_ambient))return reject(6);
            native_ambient=jkgm::clamp_authored_light(
                native_ambient,the_config && the_config->enable_baked_overbright);
        }
        if(!jkgm::make_gpu_sprite_pose(
                type,pose,view,size,offset,info.width,info.height,
                current_sprite_roll(rd),placement))
            return reject(6);
        // jkgm(5).exe rdSprite_Draw at 0x46d359 reads [rdThing+0x2c].
        // JK's native animation updates this per-Thing cel, including
        // explosion typeflags 0x1. No renderer-side animation clock.
        int32_t cel=-1;
        if(!jkgm::read_native_sprite_wall_cel(
               read,reinterpret_cast<uintptr_t>(rd),cel))
            return reject(5);
        auto resource_item=gpu_sprite_quads.find(sprite);
        auto variant=resource_item==gpu_sprite_quads.end()
            ? std::unordered_map<int32_t,cached_gpu_sprite_quad>::iterator{}
            : resource_item->second.find(cel);
        auto const same=[](jkgm::sprite_decal_resource const &a,
                           jkgm::sprite_decal_resource const &b) {
            return a.material==b.material &&
                   a.texcoords.left==b.texcoords.left &&
                   a.texcoords.right==b.texcoords.right &&
                   a.texcoords.top==b.texcoords.top &&
                   a.texcoords.bottom==b.texcoords.bottom;
        };
        bool const have_variant=resource_item!=gpu_sprite_quads.end() &&
            variant!=resource_item->second.end();
        if(!have_variant ||
           variant->second.flags!=flags ||
           variant->second.geometry_mode!=geometry ||
           variant->second.lighting_mode!=lighting ||
           variant->second.face_extra_light!=native_face_extra ||
           !same(variant->second.resource,resource)) {
            if(resource_item==gpu_sprite_quads.end() &&
               gpu_sprite_quads.size()>=4096U)return reject(7);
            auto quad=jkgm::make_gpu_sprite_procedural_quad(
                resource.material,resource.texcoords,flags,geometry==3U,
                cel,lighting,native_face_extra);
            if(!quad)return reject(5);
            cached_gpu_sprite_quad entry{};
            entry.resource=resource;
            entry.flags=flags;
            entry.geometry_mode=geometry;
            entry.lighting_mode=lighting;
            entry.face_extra_light=native_face_extra;
            entry.id=next_gpu_id++;
            entry.geometry=std::move(quad);
            // Emplace the resource only after a complete successful snapshot.
            auto &cels=gpu_sprite_quads[sprite];
            variant=cels.insert_or_assign(cel,std::move(entry)).first;
        } else if(the_config->profile_renderer) {
            ++native_sprite_totals.gpu_quad_reuses;
        }
        // Let JK perform ordinary sprite rendering to warm missing MAT cels.
        // The next frame can reuse the already-resident texture safely.
        std::string material_failure;
        bool const mat_ready=gpu_mesh_materials_ready(
            *variant->second.geometry,false,
            the_config->profile_renderer?&material_failure:nullptr);
        if(!mat_ready) {
            if(the_config->profile_renderer) {
                ++native_sprite_totals.gpu_quad_mat_wait;
                static unsigned samples=0;
                if(samples++<16U)
                    LOG_INFO("SPR GPU MAT unavailable ",material_failure,
                             " rd_cel=",cel," sprite_ptr=",sprite);
            }
            return false;
        }
        jkgm::gpu_3do_instance instance{};
        instance.id=variant->second.id;
        instance.geometry=variant->second.geometry;
        instance.transform=placement;
        instance.is_sprite_quad=true;
        instance.is_sprite_flare=jkgm::sprite_is_flare(type);
        instance.sprite_depth_bias=instance.is_sprite_flare
            ?offset[1]:0.0f;
        instance.sprite_opacity=info.opacity;
        // The visible billboard does not cast from its camera-facing pose.
        instance.casts_sun_shadows=false;
        instance.effective_light_mode=lighting>0U?1.0f:0.0f;
        instance.ambient=native_ambient;
        // A Camera type sprite participates in the same post-FX overlay as
        // Camera type 3DOs, including optional 0x20 world-depth occlusion.
        uint32_t owner=0,thing_type=0,render_type=0,thingflags=0;
        if(read(reinterpret_cast<uintptr_t>(rd)+0x44U,&owner,4) &&
           owner>=0x10000U &&
           uintptr_t(owner)+0xc4U==reinterpret_cast<uintptr_t>(rd) &&
           read(uintptr_t(owner)+0x0cU,&thing_type,4) &&
           read(uintptr_t(owner)+0xc4U,&render_type,4) &&
           read(uintptr_t(owner),&thingflags,4)) {
            instance.camera_hud=thing_type==1U && render_type==4U;
            instance.ghost_thing=thing_type==8U;
            instance.camera_hud_world_depth=jkgm::camera_hud_uses_world_depth(
                instance.camera_hud,thingflags);
            if(!instance.camera_hud) {
                if(the_config->enable_sector_crossing_lighting)
                    instance.sector_tint_valid=jkgm::read_jk_thing_sector_tint(
                        read,owner,instance.sector_tint);
                // Occlusion eligibility is per SithThing, not per shared
                // .SPR resource or cel. Use the fully constructed WORLD
                // billboard pose; native Thing.position omits offsets and
                // its authored size may differ from the rendered quad.
                uint32_t signature=0;
                if(thing_type>1U && render_type==4U &&
                   (thingflags&0x20U)==0U &&
                   read(uintptr_t(owner)+0x74U,&signature,4U) &&
                   signature!=0U) {
                    instance.shadow_owner=(uint64_t(owner)<<32)|signature;
                    jkgm::gpu_3do_sprite_proxy_state proxy{};
                    proxy.sprite_occlusion_resource=sprite;
                    if(instance.geometry->procedural_sprite &&
                       the_config->experimental_3do_occlusion_culling) {
                        if(!gpu_sprite_occlusion_quad) {
                            jkgm::sprite_decal_texture_coords unit_uv{};
                            unit_uv.left=0.0f;unit_uv.right=1.0f;
                            unit_uv.top=0.0f;unit_uv.bottom=1.0f;
                            gpu_sprite_occlusion_quad=jkgm::make_gpu_sprite_quad(
                                1U,unit_uv,0U);
                            if(gpu_sprite_occlusion_quad)
                                gpu_sprite_occlusion_quad_id=next_gpu_id++;
                        }
                        proxy.sprite_occlusion_quad=gpu_sprite_occlusion_quad;
                        proxy.sprite_occlusion_quad_id=gpu_sprite_occlusion_quad_id;
                    }
                    instance.sprite_proxy=std::make_shared<jkgm::gpu_3do_sprite_proxy_state const>(
                        std::move(proxy));
                }
            }
        }
        // The displayed billboard is a normal shadow RECEIVER; it does not
        // cast merely because it participates in lighting. 0x20 suppresses
        // additional sun/shadow/SSAO contributions just as for a 3DO.
        instance.world_lighting_exempt=instance.camera_hud ||
            (thingflags&0x20U)!=0U;
        // A second, depth-only submission reuses this same quad/GL buffer,
        // but is built in sunlight space. No camera-dependent shadow geometry
        // enters the static cache, and the visible SPR remains unchanged.
        // Exclude HUDs, 0x20 light-exempt Things, decals/flares, translucent
        // face flags and partially faded SPRs from opaque cutout shadows.
        if(the_config->enable_sun_shadows &&
           the_config->enable_sprite_shadows &&
           the_config->use_gpu_cache &&
           info.opacity>=0.999f && (flags&2U)==0U &&
           !instance.is_sprite_flare &&
           !instance.world_lighting_exempt && !instance.ghost_thing &&
           pending_gpu_expanded_count()+1U<16384U) {
            uint32_t signature=0,move_type=0,attach_flags=0;
            bool const identified=owner>=0x10000U &&
                uintptr_t(owner)+0xc4U==reinterpret_cast<uintptr_t>(rd) &&
                thing_type!=0U && thing_type!=1U &&
                (thingflags&0x20U)==0U &&
                read(uintptr_t(owner)+0x74U,&signature,4) &&
                read(uintptr_t(owner)+0x10U,&move_type,4) &&
                read(uintptr_t(owner)+0x34U,&attach_flags,4) &&
                signature!=0U;
            if(identified) {
                auto const &sun=jkgm::get_sun_settings();
                float const intensity=sun.intensity.value()[0];
                if(std::isfinite(intensity) && intensity>0.0f) {
                    auto const direction=jkgm::normalized_sun_direction(
                        sun.direction.value());
                    jkgm::gpu_3do_matrix34 sun_pose{};
                    if(jkgm::make_gpu_sprite_sun_shadow_pose(
                           pose,size,offset,info.width,info.height,
                           current_sprite_roll(rd),direction,sun_pose)) {
                        // Existing sun-depth shaders still need a 3DO-layout
                        // quad, so build it lazily for actual casters only.
                        if(variant->second.geometry->procedural_sprite &&
                           !variant->second.shadow_geometry) {
                            variant->second.shadow_geometry=jkgm::make_gpu_sprite_quad(
                                resource.material,resource.texcoords,flags,
                                geometry==3U,cel,lighting,native_face_extra);
                            if(variant->second.shadow_geometry)
                                variant->second.shadow_id=next_gpu_id++;
                        }
                        jkgm::gpu_3do_instance shadow{};
                        shadow.id=variant->second.geometry->procedural_sprite
                            ?variant->second.shadow_id:variant->second.id;
                        shadow.geometry=variant->second.geometry->procedural_sprite
                            ?variant->second.shadow_geometry:variant->second.geometry;
                        shadow.transform=sun_pose;
                        shadow.shadow_only=true;
                        shadow.is_sprite_quad=true;
                        shadow.sprite_opacity=info.opacity;
                        shadow.effective_geometry_mode=geometry;
                        shadow.casts_sun_shadows=true;
                        shadow.shadow_owner=(uint64_t(owner)<<32)|signature;
                        // Stationary foliage joins the static cache. Moving
                        // or attached Things use near-distance/dynamic atlas
                        // rules; all motion is also part of caster hashing.
                        shadow.dynamic_sun_caster=move_type!=0U ||
                            (attach_flags&jkgm::native_attach_thing)!=0U;
                        if(shadow.geometry)
                            pending_gpu_instances.emplace_back(std::move(shadow));
                        if(the_config->profile_renderer &&
                           (gpu_frame_serial%120U)==0U) {
                            static uint64_t logged_frame=0;
                            static unsigned logged_count=0;
                            if(logged_frame!=gpu_frame_serial) {
                                logged_frame=gpu_frame_serial;
                                logged_count=0;
                            }
                            if(logged_count++<6U)
                                LOG_INFO("SPR sun-facing caster type=",type,
                                         " mat=",resource.material,
                                         " owner=",owner,
                                         " dynamic=",move_type!=0U ||
                                            (attach_flags&jkgm::native_attach_thing)!=0U,
                                         " geometry=",geometry);
                        }
                    }
                }
            }
        }
        pending_gpu_instances.emplace_back(std::move(instance));
        if(the_config->profile_renderer)++native_sprite_totals.gpu_cached_quads;
        return true;
    }

    int __cdecl HookedNativeSprite(void *thing,void *orientation)
    {
        bool const profiling=the_config && the_config->profile_renderer;
        uint32_t authored_type=0;
        bool known_type=false;
        // Always identify authored SPR types: disabling decals must hide
        // type-3 sprites rather than sending them through the vanilla
        // camera-facing billboard path.
        if(the_config && gpu_span_readable(thing,8)) {
            void const *resource=nullptr;
            std::memcpy(&resource,static_cast<uint8_t const *>(thing)+4,
                        sizeof(resource));
            known_type=gpu_span_readable(resource,32) &&
                sprite_types.lookup(resource,static_cast<char const *>(resource),
                                    authored_type);
        }
        if(profiling && !known_type && the_config->use_gpu_cache) {
            static unsigned samples=0;
            if(samples++<12U)
                LOG_INFO("SPR GPU unavailable: authored SPR type not registered",
                         " rdThing=",reinterpret_cast<uintptr_t>(thing));
        }
        if(profiling) {
            if(known_type && authored_type<native_sprite_totals.type_calls.size())
                ++native_sprite_totals.type_calls[authored_type];
            else
                ++native_sprite_totals.other_type_calls;
        }
        // A disabled decal is not a billboard: returning to native sprite
        // drawing would make blood/skidmarks float and face the camera.
        if(known_type && authored_type==jkgm::sprite_project_decal &&
           the_config && !the_config->enable_decals) {
            if(profiling)++native_sprite_totals.hidden_calls;
            return 0;
        }
        auto const info=current_sprite_info(thing);
        if(info.width==0.0f || info.height==0.0f || info.opacity==0.0f) {
            if(profiling)++native_sprite_totals.hidden_calls;
            return 0;
        }
        // Type-3 decals keep their GPU path and masked native MAT warm-up.
        // Count these separately from regular native sprite submissions.
        bool const projected=the_config && the_config->enable_decals &&
                             known_type &&
                             authored_type==jkgm::sprite_project_decal;
        if(projected) {
            if(submit_native_sprite_decal(thing,orientation,info)) {
                if(profiling)++native_sprite_totals.projected_gpu;
                return 1;
            }
            if(sprite_alpha_hook_active) {
                auto const was_suppressed=suppress_native_decal_face;
                suppress_native_decal_face=true;
                profile_native_sprite_draw(thing,orientation);
                suppress_native_decal_face=was_suppressed;
                if(profiling)++native_sprite_totals.projected_warmups;
            }
            return 1;
        }
        if(known_type && the_config && the_config->use_gpu_cache &&
           (authored_type<=jkgm::sprite_fixed ||
            jkgm::sprite_is_flare(authored_type))) {
            if(submit_gpu_sprite_quad(thing,orientation,authored_type,info))
                return 1;
            if(profiling)++native_sprite_totals.gpu_quad_fallbacks;
        }
        if(profiling && known_type && jkgm::sprite_is_flare(authored_type) &&
           flare_draw_trace_count++<6U) {
            // Native flare submission may be zero even if the SPR loaded.
            std::ostringstream msg;
            msg<<"SPR flare stage=draw_enter opacity="<<info.opacity;
            LOG_INFO(msg.str());
        }
        return profile_native_sprite_draw(thing,orientation);
    }

    bool request_native_particle_hooks()
    {
        // Require the precise entry-point signatures of the tested patched
        // JKGM executable. In particular, the older OpenJKDF2 entry points
        // are NOT valid here and caused a privileged-instruction crash.
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(particle_draw_addr),
                              sizeof(particle_draw_bytes)) ||
           !gpu_span_readable(reinterpret_cast<void const *>(particle_clip_addr),
                              sizeof(particle_clip_bytes)) ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_draw_addr),
                              sizeof(sprite_draw_bytes)) ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_addproc_addr),
                              sizeof(sprite_addproc_bytes)) ||
           std::memcmp(reinterpret_cast<void const *>(particle_draw_addr),
                       particle_draw_bytes,sizeof(particle_draw_bytes))!=0 ||
           !gpu_span_readable(reinterpret_cast<void const *>(
               particle_clip_call_addr),sizeof(particle_clip_call_bytes)) ||
           std::memcmp(reinterpret_cast<void const *>(
               particle_clip_call_addr),particle_clip_call_bytes,
               sizeof(particle_clip_call_bytes))!=0 ||
           std::memcmp(reinterpret_cast<void const *>(particle_clip_addr),
                       particle_clip_bytes,sizeof(particle_clip_bytes))!=0 ||
           std::memcmp(reinterpret_cast<void const *>(sprite_draw_addr),
                       sprite_draw_bytes,sizeof(sprite_draw_bytes))!=0 ||
           std::memcmp(reinterpret_cast<void const *>(sprite_addproc_addr),
                       sprite_addproc_bytes,sizeof(sprite_addproc_bytes))!=0) {
            LOG_WARNING("Textured particles disabled: unknown native JKGM "
                        "particle draw/clip entry-point signatures");
            return false;
        }
        // Sprite alpha may already own the same AddProcFace detour. Install it
        // ourselves only if not already present; always detach once.
        bool const need_proc=!sprite_alpha_hook_active;
        if(need_proc) {
            LONG const err=DetourAttach(&(PVOID &)RealSpriteAddProc,
                                        HookedSpriteAddProc);
            if(err!=NO_ERROR) {
                LOG_WARNING("Textured particle proc-face hook failed: ",err);
                return false;
            }
        }
        LONG const draw_err=DetourAttach(&(PVOID &)RealNativeParticleDraw,
                                         HookedNativeParticleDraw);
        if(draw_err!=NO_ERROR) {
            if(need_proc)
                DetourDetach(&(PVOID &)RealSpriteAddProc,HookedSpriteAddProc);
            LOG_WARNING("Textured particle draw hook failed: ",draw_err);
            return false;
        }
        LONG const clip_err=DetourAttach(&(PVOID &)RealNativeParticleClip,
                                         HookedNativeParticleClip);
        if(clip_err!=NO_ERROR) {
            DetourDetach(&(PVOID &)RealNativeParticleDraw,
                         HookedNativeParticleDraw);
            if(need_proc)
                DetourDetach(&(PVOID &)RealSpriteAddProc,HookedSpriteAddProc);
            LOG_WARNING("Textured particle clipping hook failed: ",clip_err);
            return false;
        }
        particle_owns_addproc_hook=need_proc;
        // Verify the instructions that establish the
        // precise particle/velocity layout before reading any new offsets.
        auto const matches=[](uintptr_t a,auto const &bytes) {
            auto const *p=reinterpret_cast<void const *>(a);
            return gpu_span_readable(p,sizeof(bytes)) &&
                   std::memcmp(p,bytes,sizeof(bytes))==0;
        };
        constexpr uint8_t parse_flags[]={
            0x81,0xc2,0x30,0x01,0x00,0x00,0x8b,0x48,0x04,0x52,0x68,0xcc,0xc5,0x54,0x00,0x51};
        constexpr uint8_t expansion[]={
            0xf6,0x83,0x30,0x01,0x00,0x00,0x01,0x0f,0x84,0x97,0x00,0x00,0x00,
            0xd9,0x83,0x40,0x01,0x00,0x00,0xd9,0x83,0x58,0x01,0x00,0x00};
        constexpr uint8_t expansion_basis[]={
            0x8d,0x93,0x88,0x00,0x00,0x00,0x51,0x52,0xe8,0x4e,0xf7,0xf4,0xff};
        constexpr uint8_t move_type[]={0x8b,0x48,0x10,0x49,0x74,0x35,0x49,0x75,0x4b};
        constexpr uint8_t path_velocity[]={
            0xd9,0x80,0xe0,0x01,0x00,0x00,0xd8,0x88,0xf0,0x01,0x00,0x00,0xd9,0x5c,0x24,0x04,
            0xd9,0x80,0xe4,0x01,0x00,0x00,0xd8,0x88,0xf0,0x01,0x00,0x00,0xd9,0x5c,0x24,0x08,
            0xd9,0x80,0xe8,0x01,0x00,0x00,0xd8,0x88,0xf0,0x01,0x00,0x00,0xd9,0x5c,0x24,0x0c};
        constexpr uint8_t phys_velocity[]={
            0x05,0xd4,0x01,0x00,0x00,0x8b,0x08,0x89,0x4c,0x24,0x04,0x8b,0x50,0x04,
            0x89,0x54,0x24,0x08,0x8b,0x40,0x08};
        constexpr uint8_t set_flags[]={0x09,0xb0,0x30,0x01,0x00,0x00};
        native_particle_layout_verified=
            matches(0x4f1cf7U,parse_flags) && matches(0x4f1f61U,expansion) &&
            matches(0x4f1fe5U,expansion_basis) && matches(0x503435U,move_type) &&
            matches(0x50343eU,path_velocity) && matches(0x503470U,phys_velocity) &&
            matches(0x5051b4U,set_flags);
        // Age, countdown and tail-removal semantics verified separately
        // from the existing motion/appearance hooks. No native writes.
        constexpr uint8_t age_update[]={
            0xd8,0x83,0x5c,0x01,0x00,0x00,0x8a,0x83,0x30,0x01,0x00,0x00,
            0x57,0xa8,0x20,0xd9,0x93,0x5c,0x01,0x00,0x00};
        constexpr uint8_t timer_check[]={
            0x8b,0x4e,0x18,0x8b,0x7c,0x24,0x1c,0x3b,0xcb,0x74,0x6b,
            0x3b,0xcf,0x77,0x62};
        constexpr uint8_t timer_decrement[]={0x2b,0xcf,0x89,0x4e,0x18};
        constexpr uint8_t original_count[]={
            0x8b,0x8e,0x34,0x01,0x00,0x00,0x50,
            0x8b,0x86,0x3c,0x01,0x00,0x00};
        constexpr uint8_t tail_removal[]={
            0x8b,0x96,0xc8,0x00,0x00,0x00,0x8b,0x4a,0x24,
            0x3b,0xc1,0x73,0x29,0x2b,0xc8,0x89,0x4a,0x24};
        native_particle_lifetime_verified=native_particle_layout_verified &&
            matches(0x4f1eaeU,age_update) && matches(0x4cc605U,timer_check) &&
            matches(0x4cc676U,timer_decrement) && matches(0x4f2089U,original_count) &&
            matches(0x4f22a9U,tail_removal);
        if(native_particle_lifetime_verified)
            LOG_INFO("PARTICLE FADERS: native simulation age and lifetime verified");
        else LOG_WARNING("PARTICLE FADERS: native lifetime layout mismatch; animated roll and fade disabled");
        if(!native_particle_layout_verified)
            LOG_WARNING("Extended particle flags disabled: native motion layout mismatch");
        else {
            LOG_INFO("Extended particle typeflags and template parameters enabled");
            constexpr uint8_t init_entry[]={0x83,0xec,0x20,0xb9,0x02,0x00,0x00,0x00,
                0x53,0x55,0x56,0x8b,0x74,0x24,0x30,0x57,
                0x8b,0x86,0xc4,0x00,0x00,0x00};
            constexpr uint8_t distribution_range[]={0xd9,0x86,0x48,0x01,0x00,0x00,
                0xd8,0xa6,0x44,0x01,0x00,0x00};
            constexpr uint8_t distribution_data[]={0x8b,0x96,0xc8,0x00,0x00,0x00,
                0x33,0xed,0x8b,0x42,0x24};
            if(matches(particle_init_addr,init_entry) &&
               matches(0x4f2104U,distribution_range) &&
               matches(0x4f2129U,distribution_data)) {
                LONG const err=DetourAttach(&(PVOID &)RealNativeParticleInit,HookedNativeParticleInit);
                native_particle_init_hook_active=err==NO_ERROR;
                if(err!=NO_ERROR)LOG_WARNING("Uniform particle distribution hook failed: ",err);
                else LOG_INFO("Uniform particle distribution enabled (0x2000)");
            } else LOG_WARNING("Uniform particle distribution disabled: native init mismatch");
        }
        LOG_INFO("Textured particle MAT billboards enabled (solid MATs unchanged)");
        return true;
    }

    bool request_native_sprite_hooks()
    {
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_draw_addr),
                              sizeof(sprite_draw_bytes)) ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_preclip_addr),
                              sizeof(sprite_preclip_bytes)) ||
           !gpu_span_readable(
               reinterpret_cast<void const *>(sprite_native_cel_copy_addr),
               sizeof(sprite_native_cel_copy_bytes)) ||
           std::memcmp(
               reinterpret_cast<void const *>(sprite_native_cel_copy_addr),
               sprite_native_cel_copy_bytes,
               sizeof(sprite_native_cel_copy_bytes))!=0 ||
           std::memcmp(reinterpret_cast<void const *>(sprite_draw_addr),
                       sprite_draw_bytes,sizeof(sprite_draw_bytes))!=0 ||
           std::memcmp(reinterpret_cast<void const *>(sprite_preclip_addr),
                       sprite_preclip_bytes,sizeof(sprite_preclip_bytes))!=0 ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_newentry_addr),
                              sizeof(sprite_newentry_bytes)) ||
           std::memcmp(reinterpret_cast<void const *>(sprite_newentry_addr),
                       sprite_newentry_bytes,sizeof(sprite_newentry_bytes))!=0 ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_free_addr),
                              sizeof(sprite_free_bytes)) ||
           std::memcmp(reinterpret_cast<void const *>(sprite_free_addr),
                       sprite_free_bytes,sizeof(sprite_free_bytes))!=0 ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_freeentry_addr),
                              sizeof(sprite_freeentry_bytes)) ||
           std::memcmp(reinterpret_cast<void const *>(sprite_freeentry_addr),
                       sprite_freeentry_bytes,sizeof(sprite_freeentry_bytes))!=0 ||
           !gpu_span_readable(reinterpret_cast<void const *>(sprite_frustum_addr),
                              sizeof(sprite_frustum_bytes)) ||
           std::memcmp(reinterpret_cast<void const *>(sprite_frustum_addr),
                       sprite_frustum_bytes,sizeof(sprite_frustum_bytes))!=0) {
            LOG_WARNING("SPR mode overrides disabled: unrecognized JK23 executable");
            return false;
        }
        LONG error=DetourAttach(&(PVOID &)RealNativeSpriteNewEntry,
                                HookedSpriteNewEntry);
        if(error!=NO_ERROR) {
            LOG_WARNING("SPR authored-type capture hook unavailable: ",error);
            return false;
        }
        error=DetourAttach(&(PVOID &)RealNativeSpriteFree,HookedSpriteFree);
        if(error!=NO_ERROR) {
            DetourDetach(&(PVOID &)RealNativeSpriteNewEntry,HookedSpriteNewEntry);
            LOG_WARNING("SPR resource free hook unavailable: ",error);
            return false;
        }
        error=DetourAttach(&(PVOID &)RealNativeSpriteFreeEntry,
                           HookedSpriteFreeEntry);
        if(error!=NO_ERROR) {
            DetourDetach(&(PVOID &)RealNativeSpriteFree,HookedSpriteFree);
            DetourDetach(&(PVOID &)RealNativeSpriteNewEntry,HookedSpriteNewEntry);
            LOG_WARNING("SPR pooled resource free hook unavailable: ",error);
            return false;
        }
        error=DetourAttach(&(PVOID &)RealNativeSprite,HookedNativeSprite);
        if(error!=NO_ERROR) {
            DetourDetach(&(PVOID &)RealNativeSpriteFreeEntry,
                         HookedSpriteFreeEntry);
            DetourDetach(&(PVOID &)RealNativeSpriteFree,HookedSpriteFree);
            DetourDetach(&(PVOID &)RealNativeSpriteNewEntry,HookedSpriteNewEntry);
            LOG_WARNING("SPR entry hook unavailable: ",error);
            return false;
        }
        error=DetourAttach(&(PVOID &)RealSpritePreclip,SpritePreclipThunk);
        if(error!=NO_ERROR) {
            DetourDetach(&(PVOID &)RealNativeSprite,HookedNativeSprite);
            DetourDetach(&(PVOID &)RealNativeSpriteFreeEntry,
                         HookedSpriteFreeEntry);
            DetourDetach(&(PVOID &)RealNativeSpriteFree,HookedSpriteFree);
            DetourDetach(&(PVOID &)RealNativeSpriteNewEntry,HookedSpriteNewEntry);
            LOG_WARNING("SPR preclip hook unavailable: ",error);
            return false;
        }
        // Optional exact-alpha hooks. A signature mismatch must never disable
        // native SPR orientation or make changes to unrelated cache faces.
        if(gpu_span_readable(reinterpret_cast<void const *>(sprite_addproc_addr),
                             sizeof(sprite_addproc_bytes)) &&
           gpu_span_readable(reinterpret_cast<void const *>(sprite_alpha_mid_addr),
                             sizeof(sprite_alpha_mid_bytes)) &&
           gpu_span_readable(reinterpret_cast<void const *>(sprite_hw_upload_addr),
                             sizeof(sprite_hw_upload_bytes)) &&
           std::memcmp(reinterpret_cast<void const *>(sprite_hw_upload_addr),
                       sprite_hw_upload_bytes,sizeof(sprite_hw_upload_bytes))==0 &&
           std::memcmp(reinterpret_cast<void const *>(sprite_addproc_addr),
                       sprite_addproc_bytes,sizeof(sprite_addproc_bytes))==0 &&
           std::memcmp(reinterpret_cast<void const *>(sprite_alpha_mid_addr),
                       sprite_alpha_mid_bytes,sizeof(sprite_alpha_mid_bytes))==0) {
            LONG const proc_err=DetourAttach(
                &(PVOID &)RealSpriteAddProc,HookedSpriteAddProc);
            if(proc_err==NO_ERROR) {
                LONG const alpha_err=DetourAttach(
                    &(PVOID &)RealSpriteAlphaMid,SpriteAlphaThunk);
                if(alpha_err==NO_ERROR) {
                    LONG const hw_err=DetourAttach(
                        &(PVOID &)RealSpriteHWUpload,HookedSpriteHWUpload);
                    if(hw_err==NO_ERROR) {
                        sprite_alpha_hook_active=true;
                        LOG_INFO("SPR per-Thing alpha and flare markers enabled");
                    } else {
                        DetourDetach(&(PVOID &)RealSpriteAlphaMid,SpriteAlphaThunk);
                        DetourDetach(&(PVOID &)RealSpriteAddProc,HookedSpriteAddProc);
                        LOG_WARNING("SPR HW upload flare marker hook unavailable: ",hw_err);
                    }
                }
                else {
                    DetourDetach(&(PVOID &)RealSpriteAddProc,HookedSpriteAddProc);
                    LOG_WARNING("SPR alpha converter hook unavailable: ",alpha_err);
                }
            }
            else LOG_WARNING("SPR face recording hook unavailable: ",proc_err);
        }
        else LOG_WARNING("SPR exact alpha disabled: unrecognized JK23 cache");

        // Optional native multi-entry .SPR extension. All three detours are
        // required together. A signature mismatch leaves ordinary single-
        // entry SPR loading untouched, rather than patching unknown code.
        bool const variant_signatures_ok=
            gpu_span_readable(reinterpret_cast<void const *>(
                sprite_load_addr),sizeof(sprite_load_bytes)) &&
            gpu_span_readable(reinterpret_cast<void const *>(
                sprite_free_world_addr),sizeof(sprite_free_world_bytes)) &&
            gpu_span_readable(reinterpret_cast<void const *>(
                sprite_clone_thing_addr),sizeof(sprite_clone_thing_bytes)) &&
            std::memcmp(reinterpret_cast<void const *>(sprite_load_addr),
                        sprite_load_bytes,sizeof(sprite_load_bytes))==0 &&
            std::memcmp(reinterpret_cast<void const *>(sprite_free_world_addr),
                        sprite_free_world_bytes,sizeof(sprite_free_world_bytes))==0 &&
            std::memcmp(reinterpret_cast<void const *>(sprite_clone_thing_addr),
                        sprite_clone_thing_bytes,sizeof(sprite_clone_thing_bytes))==0;
        if(variant_signatures_ok) {
            LONG const load_err=DetourAttach(
                &(PVOID &)RealSithSpriteLoad,HookedSithSpriteLoad);
            if(load_err==NO_ERROR) {
                LONG const free_err=DetourAttach(
                    &(PVOID &)RealSithSpriteFreeWorld,HookedSithSpriteFreeWorld);
                if(free_err==NO_ERROR) {
                    LONG const clone_err=DetourAttach(
                        &(PVOID &)RealSithThingClone,HookedSithThingClone);
                    if(clone_err==NO_ERROR) {
                        sprite_variant_hooks_active=true;
                        LOG_INFO("SPR multi-entry per-Thing variant hooks enabled");
                    } else {
                        DetourDetach(&(PVOID &)RealSithSpriteFreeWorld,
                                     HookedSithSpriteFreeWorld);
                        DetourDetach(&(PVOID &)RealSithSpriteLoad,
                                     HookedSithSpriteLoad);
                        LOG_WARNING("SPR Thing variant selection unavailable: ",
                                    clone_err);
                    }
                } else {
                    DetourDetach(&(PVOID &)RealSithSpriteLoad,
                                 HookedSithSpriteLoad);
                    LOG_WARNING("SPR variant world cleanup unavailable: ",free_err);
                }
            } else LOG_WARNING("SPR variant loader unavailable: ",load_err);
        } else LOG_WARNING("SPR variants disabled: unknown native loader");
        error=DetourAttach(&(PVOID &)RealSpriteFrustum,HookedSpriteFrustum);
        if(error==NO_ERROR) sprite_frustum_hook_active=true;
        else LOG_WARNING("SPR instance frustum-radius hook unavailable: ",error);
        LOG_INFO("SPR authored-type capture attached (index at +0x20 ignored)");
        LOG_INFO("SPR rdThing.wallCel verified at +0x2c (jkgm(5).exe)");
        return true;
    }
}

jkgm::native_sprite_sample jkgm::consume_native_sprite_sample()
{
    auto result=native_sprite_totals;
    native_sprite_totals={};
    return result;
}
bool jkgm::native_sprite_available()
{
    return native_sprite_hook_active;
}

// DirectX hooks

using DirectDrawCreate_type = HRESULT(WINAPI *)(GUID *lpGUID,
                                                LPDIRECTDRAW *lplpDD,
                                                IUnknown *pUnkOuter);
static DirectDrawCreate_type TrueDirectDrawCreate = nullptr;
HRESULT WINAPI HookedDirectDrawCreate(GUID *lpGUID, LPDIRECTDRAW *lplpDD, IUnknown *pUnkOuter)
{
    LOG_DEBUG("DirectDrawCreate hook called");
    *lplpDD = the_renderer->get_directdraw();
    return DD_OK;
}

using DirectDrawEnumerateA_type = HRESULT(WINAPI *)(LPDDENUMCALLBACKA lpCallback, LPVOID lpContext);
static DirectDrawEnumerateA_type TrueDirectDrawEnumerateA = nullptr;
HRESULT WINAPI HookedDirectDrawEnumerateA(LPDDENUMCALLBACKA lpCallback, LPVOID lpContext)
{
    LOG_DEBUG("DirectDrawEnumerateA hook called");
    return the_renderer->enumerate_devices(lpCallback, lpContext);
}

// Win32 API hooks

using CreateWindowExA_type = HWND(WINAPI *)(DWORD dwExStyle,
                                            LPCSTR lpClassName,
                                            LPCSTR lpWindowName,
                                            DWORD dwStyle,
                                            int X,
                                            int Y,
                                            int nWidth,
                                            int nHeight,
                                            HWND hWndParent,
                                            HMENU hMenu,
                                            HINSTANCE hInstance,
                                            LPVOID lpParam);

static CreateWindowExA_type TrueCreateWindowExA = nullptr;

static bool main_window_seen = false;
static HWND jk_window = NULL;
static std::string const jk_window_class_name = "wKernel";

HWND WINAPI HookedCreateWindowExA(DWORD dwExStyle,
                                  LPCSTR lpClassName,
                                  LPCSTR lpWindowName,
                                  DWORD dwStyle,
                                  int X,
                                  int Y,
                                  int nWidth,
                                  int nHeight,
                                  HWND hWndParent,
                                  HMENU hMenu,
                                  HINSTANCE hInstance,
                                  LPVOID lpParam)
{
    if(!main_window_seen) {
        LOG_DEBUG("CreateWindowExA hook called");
    }

    auto rv = TrueCreateWindowExA(dwExStyle,
                                  lpClassName,
                                  lpWindowName,
                                  dwStyle,
                                  X,
                                  Y,
                                  nWidth,
                                  nHeight,
                                  hWndParent,
                                  hMenu,
                                  hInstance,
                                  lpParam);

    if(!main_window_seen && jk_window_class_name == lpClassName) {
        LOG_DEBUG("Detected main window creation");
        main_window_seen = true;

        the_renderer->initialize(hInstance, rv);
    }

    return rv;
}

static HBITMAP const phony_dibsection_bitmap = (HBITMAP)0x70FFFF10;
static std::array<char, 640 * 480> phony_dibsection_memory;

using CreateDIBSection_type = HBITMAP(WINAPI *)(HDC hDC,
                                                BITMAPINFO const *pbmi,
                                                UINT usage,
                                                VOID **ppvBits,
                                                HANDLE hSection,
                                                DWORD offset);
static CreateDIBSection_type TrueCreateDIBSection = nullptr;
HBITMAP WINAPI HookedCreateDIBSection(HDC hDC,
                                      BITMAPINFO const *pbmi,
                                      UINT usage,
                                      VOID **ppvBits,
                                      HANDLE hSection,
                                      DWORD offset)
{
    LOG_DEBUG("CreateDIBSection hook called");
    *ppvBits = phony_dibsection_memory.data();
    the_renderer->set_menu_source(phony_dibsection_bitmap,
                                  reinterpret_cast<char const *>(*ppvBits));
    return phony_dibsection_bitmap;
}

using GetCursorPos_type = BOOL(WINAPI *)(LPPOINT lpPoint);
static GetCursorPos_type TrueGetCursorPos = nullptr;
BOOL WINAPI HookedGetCursorPos(LPPOINT lpPoint)
{
    POINT real_pos;
    auto rv = TrueGetCursorPos(&real_pos);

    if(rv != FALSE) {
        auto conv_pos =
            the_renderer->get_cursor_pos(jkgm::make_point((int)real_pos.x, (int)real_pos.y));
        lpPoint->x = (LONG)jkgm::get<0>(conv_pos);
        lpPoint->y = (LONG)jkgm::get<1>(conv_pos);
    }

    return rv;
}

using SetDIBColorTable_type = UINT(WINAPI *)(HDC hDC,
                                             UINT iStart,
                                             UINT cEntries,
                                             RGBQUAD const *prgbq);
static SetDIBColorTable_type TrueSetDIBColorTable = nullptr;
UINT WINAPI HookedSetDIBColorTable(HDC hDC, UINT iStart, UINT cEntries, RGBQUAD const *prgbq)
{
    the_renderer->set_menu_palette(iStart, jkgm::make_span(prgbq, cEntries));
    return TrueSetDIBColorTable(hDC, iStart, cEntries, prgbq);
}

using GdiFlush_type = BOOL(WINAPI *)();
static GdiFlush_type TrueGdiFlush = nullptr;
BOOL WINAPI HookedGdiFlush()
{
    bool rv = TrueGdiFlush();
    the_renderer->present_menu_gdi();
    return rv;
}

using DeleteObject_type = BOOL(WINAPI *)(HGDIOBJ ho);
static DeleteObject_type TrueDeleteObject = nullptr;
BOOL WINAPI HookedDeleteObject(HGDIOBJ ho)
{
    if(ho == (HGDIOBJ)phony_dibsection_bitmap) {
        the_renderer->maybe_clear_menu_source(ho);
        return TRUE;
    }

    return TrueDeleteObject(ho);
}

using ChangeDisplaySettingsA_type = LONG(WINAPI *)(DEVMODEA *lpDevMode, DWORD dwFlags);
static ChangeDisplaySettingsA_type TrueChangeDisplaySettingsA = nullptr;
LONG WINAPI HookedChangeDisplaySettingsA(DEVMODEA *lpDevMode, DWORD dwFlags)
{
    LOG_DEBUG("Suppressing ChangeDisplaySettingsA");
    return DISP_CHANGE_SUCCESSFUL;
}

using ChangeDisplaySettingsW_type = LONG(WINAPI *)(DEVMODEW *lpDevMode, DWORD dwFlags);
static ChangeDisplaySettingsW_type TrueChangeDisplaySettingsW = nullptr;
LONG WINAPI HookedChangeDisplaySettingsW(DEVMODEW *lpDevMode, DWORD dwFlags)
{
    LOG_DEBUG("Called ChangeDisplaySettingsW");
    return TrueChangeDisplaySettingsW(lpDevMode, dwFlags);
}

// IJIM-style KEY marker callbacks. Addresses and callback track stride were
// disassembled from the supported JK23 game executable, not guessed from stock
// JK. Do not install unless each native function still has its tested prologue.
namespace {
    constexpr uintptr_t puppet_advance_addr=0x0043ED50U;
    constexpr uintptr_t cog_thing_send_addr=0x004DFD80U;
    constexpr uintptr_t cog_add_message_addr=0x004E0890U;
    constexpr int key_callback_message=42; // free message slot in JK23 (JK.dll adds 40,44,47)
    constexpr uint8_t puppet_advance_bytes[]={
        0x55,0x8b,0xec,0x83,0xec,0x10,0x8b,0x55,0x0c
    };
    constexpr uint8_t cog_thing_send_bytes[]={
        0x83,0xec,0x08,0xa1,0x78,0x6c,0x83,0x00
    };
    constexpr uint8_t cog_add_message_bytes[]={
        0x8b,0x44,0x24,0x0c,0x8b,0x4c,0x24,0x04
    };
    using puppet_callback_fn=void(__cdecl *)(void *,int,uint32_t);
    using puppet_advance_fn=void(__cdecl *)(void *,int,float);
    using cog_thing_send_fn=float(__cdecl *)(void *,void *,int,float,float,float,float);
    using cog_add_message_fn=void(__cdecl *)(void *,int,char const *);
    puppet_advance_fn RealPuppetAdvance=
        reinterpret_cast<puppet_advance_fn>(puppet_advance_addr);
    bool key_callback_hook_active=false;
    bool key_callback_registration_hook_active=false;
    bool key_callback_message_registered=false;
    thread_local puppet_callback_fn active_previous_callback=nullptr;

    bool key_callback_signatures_match()
    {
        auto matches=[](uintptr_t addr,uint8_t const *bytes,size_t len) {
            return gpu_span_readable(reinterpret_cast<void const *>(addr),len) &&
                   std::memcmp(reinterpret_cast<void const *>(addr),bytes,len)==0;
        };
        return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==0x00400000U &&
               matches(puppet_advance_addr,puppet_advance_bytes,
                       sizeof(puppet_advance_bytes)) &&
               matches(cog_thing_send_addr,cog_thing_send_bytes,
                       sizeof(cog_thing_send_bytes)) &&
               matches(cog_add_message_addr,cog_add_message_bytes,
                       sizeof(cog_add_message_bytes));
    }

    void __cdecl RelayPuppetCallback(void *thing,int track,uint32_t marker)
    {
        if(key_event_enabled()){
            if(marker==0U)++key_event_profile.marker_zero_relays;
            else ++key_event_profile.marker_other_relays;
        }
        // Preserve all original footsteps, saber events, sound cues and track
        // completion logic even when there is no COG callback label.
        uint32_t thing_index=0;
        bool const valid_thing=thing && gpu_span_readable(thing,16);
        if(valid_thing)
            std::memcpy(&thing_index,static_cast<uint8_t const *>(thing)+4,4);
        puppet_callback_fn const original=active_previous_callback;
        if(original) original(thing,track,marker);
        if(!key_callback_message_registered || !valid_thing ||
           !gpu_span_readable(thing,16)) return;
        uint32_t current_index=0,thing_type=0;
        std::memcpy(&current_index,static_cast<uint8_t const *>(thing)+4,4);
        std::memcpy(&thing_type,static_cast<uint8_t const *>(thing)+12,4);
        if(current_index!=thing_index || thing_type==0) return;
        auto const send=reinterpret_cast<cog_thing_send_fn>(cog_thing_send_addr);
        // Sender is the animated Thing. Match IJIM-style marker/track parameters.
        send(thing,nullptr,key_callback_message,
             static_cast<float>(marker),
             static_cast<float>(track),0.0f,0.0f);
    }

    void __cdecl HookedPuppetAdvance(void *puppet,int track,float frames)
    {
        key_event_scope audit(puppet,key_event_kind::advance);
        // rdPuppet has a track array at +8, stride 0x134; the callback is
        // at +0x12c in each track. The original engine calls it from three
        // branches in rdPuppet_AdvanceTrack. Temporarily relay it only while
        // advancing, so native callback lifetime and cleanup stay untouched.
        if(!key_callback_message_registered || !puppet ||
           track<0 || track>=4) {
            RealPuppetAdvance(puppet,track,frames);
            return;
        }
        auto *slot=static_cast<uint8_t *>(puppet)+8+0x134U*track+0x12cU;
        if(!gpu_span_readable(slot,sizeof(void *))) {
            RealPuppetAdvance(puppet,track,frames);
            return;
        }
        puppet_callback_fn cb=nullptr;
        std::memcpy(&cb,slot,sizeof(cb));
        // Also relay tracks without a native callback: the original
        // rdPuppet dispatcher skips every marker when this slot is null.
        if(cb==RelayPuppetCallback) {
            RealPuppetAdvance(puppet,track,frames);
            return;
        }
        auto const previous=active_previous_callback;
        active_previous_callback=cb;
        puppet_callback_fn const relay=RelayPuppetCallback;
        std::memcpy(slot,&relay,sizeof(relay));
        RealPuppetAdvance(puppet,track,frames);
        // rdPuppet_RemoveTrack may clear the callback during playback.
        // Never restore stale callback pointers after engine cleanup.
        if(gpu_span_readable(slot,sizeof(void *))) {
            puppet_callback_fn current=nullptr;
            std::memcpy(&current,slot,sizeof(current));
            if(current==relay) std::memcpy(slot,&cb,sizeof(cb));
        }
        active_previous_callback=previous;
    }

    void __cdecl register_key_callback_message(void *symbols)
    {
        // The executable signatures were verified before attaching Detours.
        // Do NOT recheck original bytes here: rdPuppet_AdvanceTrack has already
        // been patched with a Detours jump, so that check always fails.
        if(!symbols || !key_callback_hook_active) {
            LOG_WARNING("COG callback message not registered: missing symbol table or KEY hook");
            return;
        }
        reinterpret_cast<cog_add_message_fn>(cog_add_message_addr)(
            symbols,key_callback_message,"callback");
        key_callback_message_registered=true;
        LOG_INFO("Registered KEY callback COG message: Sender=Thing, "
                 "Param(0)=marker, Param(1)=track");
    }
    using jk_init_messages_fn=void(__cdecl *)();
    jk_init_messages_fn TrueJkInitNewCogMessages=nullptr;
    // JK.dll's InitNewCogMessages passes the COG symbol table in ESI rather
    // than on the stack. Preserve that register across its original thunk.
    __declspec(naked) void __cdecl HookedJkInitNewCogMessages()
    {
        __asm {
            pushfd
            pushad
            call dword ptr [TrueJkInitNewCogMessages]
            push esi
            call register_key_callback_message
            add esp,4
            popad
            popfd
            ret
        }
    }
}

// COG verbs (distance fog)
//
// The community patch's JK.dll exports InitNewCogVerbs, which jk.exe calls at startup
// with a function for registering COG verbs. We wrap that export: run the original,
// then register our own verbs through the same function.
//
// Verb handlers talk to jk.exe's COG interpreter through a few helper functions inside
// jk.exe, exactly like the handlers in JK.dll do. Those addresses belong to one specific
// build of jk.exe, so before registering anything we compare the first bytes of every
// helper against what we expect. If anything differs we register nothing, and the game
// runs normally without the fog verbs.
//
// COG pushes verb arguments left to right, so a handler pops them in reverse order.

namespace {
    using cog_handler_type = void(__cdecl *)(void *ctx);
    using cog_register_verb_type = void(__cdecl *)(void *ctx,
                                                   cog_handler_type handler,
                                                   char const *name);
    using JkInitNewCogVerbs_type = void(__cdecl *)(cog_register_verb_type register_verb,
                                                   void *ctx);

    using cog_pop_float_type = float(__cdecl *)(void *ctx);
    using cog_pop_int_type = int(__cdecl *)(void *ctx);
    using cog_pop_vector_type = void(__cdecl *)(void *ctx, float *out_xyz);
    using cog_pop_thing_type = void *(__cdecl *)(void *ctx);
    using cog_pop_model_type = void *(__cdecl *)(void *ctx);
    using cog_push_float_type = void(__cdecl *)(void *ctx, float value);
    using cog_push_int_type = void(__cdecl *)(void *ctx, int value);
    using cog_push_vector_type = void(__cdecl *)(void *ctx, float const *xyz);

    constexpr uintptr_t pop_float_address = 0x4E2780;
    constexpr uintptr_t pop_int_address = 0x4E2850;
    constexpr uintptr_t pop_vector_address = 0x4E2970;
    constexpr uintptr_t pop_thing_address = 0x4E2B50;
    // JK.dll GetModelRadius/GetModelMeshRadius both call this JKGM
    // sithCogExec_PopModel3 address. Confirmed against the supplied DLL.
    constexpr uintptr_t pop_model_address = 0x4E3140;
    constexpr uintptr_t push_float_address = 0x4E3650;
    constexpr uintptr_t push_int_address = 0x4E35D0;
    constexpr uintptr_t push_vector_address = 0x4E36E0;

    cog_pop_float_type const cog_pop_float = reinterpret_cast<cog_pop_float_type>(pop_float_address);
    cog_pop_int_type const cog_pop_int = reinterpret_cast<cog_pop_int_type>(pop_int_address);
    cog_pop_vector_type const cog_pop_vector =
        reinterpret_cast<cog_pop_vector_type>(pop_vector_address);
    cog_pop_thing_type const cog_pop_thing =
        reinterpret_cast<cog_pop_thing_type>(pop_thing_address);
    cog_pop_model_type const cog_pop_model =
        reinterpret_cast<cog_pop_model_type>(pop_model_address);
    cog_push_float_type const cog_push_float =
        reinterpret_cast<cog_push_float_type>(push_float_address);
    cog_push_int_type const cog_push_int = reinterpret_cast<cog_push_int_type>(push_int_address);
    cog_push_vector_type const cog_push_vector =
        reinterpret_cast<cog_push_vector_type>(push_vector_address);

    struct cog_helper_signature {
        uintptr_t address;
        std::array<uint8_t, 8> prologue;
    };

    constexpr std::array<cog_helper_signature, 7> cog_helper_signatures = {{
        {pop_float_address, {0x8b, 0x4c, 0x24, 0x04, 0x83, 0xec, 0x20, 0x8b}},
        {pop_int_address, {0x55, 0x8b, 0xec, 0x83, 0xec, 0x10, 0x8b, 0x4d}},
        {pop_vector_address, {0x8b, 0x4c, 0x24, 0x04, 0x83, 0xec, 0x10, 0x8b}},
        {pop_thing_address, {0x55, 0x8b, 0xec, 0x83, 0xec, 0x10, 0x8b, 0x4d}},
        {push_float_address, {0x83, 0xec, 0x10, 0x8b, 0x44, 0x24, 0x18, 0x56}},
        {push_int_address, {0x83, 0xec, 0x10, 0x53, 0x8b, 0x5c, 0x24, 0x1c}},
        {push_vector_address, {0x83, 0xec, 0x10, 0x8b, 0x44, 0x24, 0x18, 0x53}},
    }};

    // Verified against jkgm(5).exe (SHA-256 afb4605c...e50f).
    // The third native argument selects adjoin movement permissions rather
    // than visibility; preserve JK's original HasLOS collision traversal.
    using native_has_los_type=int(__cdecl *)(void *origin,void *target,int mode);
    constexpr uintptr_t native_has_los_addr=0x004E7790U;
    constexpr std::array<uint8_t,19> native_has_los_prologue{{
        0x83,0xec,0x10,0x8b,0x44,0x24,0x1c,0x53,0x55,0x56,0x57,
        0xc7,0x44,0x24,0x10,0x01,0x00,0x00,0x00
    }};
    native_has_los_type native_has_los=nullptr;

    bool native_has_los_matches()
    {
        return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==
                   0x00400000U &&
               gpu_span_readable(reinterpret_cast<void const *>(
                   native_has_los_addr),native_has_los_prologue.size()) &&
               std::memcmp(reinterpret_cast<void const *>(native_has_los_addr),
                           native_has_los_prologue.data(),
                           native_has_los_prologue.size())==0;
    }

    bool cog_helpers_match()
    {
        for(auto const &sig : cog_helper_signatures) {
            MEMORY_BASIC_INFORMATION mbi{};
            if(VirtualQuery(reinterpret_cast<void const *>(sig.address), &mbi, sizeof(mbi)) == 0) {
                return false;
            }

            if(mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
                return false;
            }

            auto const region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            if(sig.address + sig.prologue.size() > region_end) {
                return false;
            }

            if(std::memcmp(reinterpret_cast<void const *>(sig.address),
                           sig.prologue.data(),
                           sig.prologue.size()) != 0) {
                return false;
            }
        }

        return true;
    }

    float clamp_float(float v, float lo, float hi)
    {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    // Pure math COG extensions. Numeric parameters are popped in reverse
    // order, and all non-Sign results return flex. Lerp and InverseLerp
    // are intentionally UNCLAMPED, so values outside the interval extrapolate.
    void __cdecl cog_math_min(void *ctx)
    {
        float const b=cog_pop_float(ctx);
        float const a=cog_pop_float(ctx);
        cog_push_float(ctx,jkgm::cog_math_min(a,b));
    }

    void __cdecl cog_math_max(void *ctx)
    {
        float const b=cog_pop_float(ctx);
        float const a=cog_pop_float(ctx);
        float const result=jkgm::cog_math_max(a,b);
        // The COG VM silently leaves arguments untouched when it resolves
        // a name to a non-callable symbol. Log the first actual executions
        // to distinguish such a name collision from broken arithmetic.
        static unsigned traces=0;
        if(traces<8U) {
            ++traces;
            std::ostringstream line;
            line<<"COG Max handler executed: a="<<a
                <<" b="<<b<<" result="<<result;
            LOG_INFO(line.str());
        }
        cog_push_float(ctx,result);
    }

    void __cdecl cog_math_clamp(void *ctx)
    {
        float const upper=cog_pop_float(ctx);
        float const lower=cog_pop_float(ctx);
        float const value=cog_pop_float(ctx);
        cog_push_float(ctx,jkgm::cog_math_clamp(value,lower,upper));
    }

    void __cdecl cog_math_sign(void *ctx)
    {
        float const value=cog_pop_float(ctx);
        cog_push_int(ctx,jkgm::cog_math_sign(value));
    }

    void __cdecl cog_math_lerp(void *ctx)
    {
        float const t=cog_pop_float(ctx);
        float const b=cog_pop_float(ctx);
        float const a=cog_pop_float(ctx);
        cog_push_float(ctx,jkgm::cog_math_lerp(a,b,t));
    }

    void __cdecl cog_math_inverse_lerp(void *ctx)
    {
        float const value=cog_pop_float(ctx);
        float const b=cog_pop_float(ctx);
        float const a=cog_pop_float(ctx);
        cog_push_float(ctx,jkgm::cog_math_inverse_lerp(a,b,value));
    }

    // SithThing's actorParams: native (JKGM) saber light is +0x1a4;
    // identity +0x74, actor/player type +0x0c. Never touch a recycled Thing.
    // COG callbacks can run inside sithThing_Update while its native
    // saber intensity is temporarily restored to the unscaled value.
    thread_local bool saber_light_native_update_active=false;
    jkgm::saber_light::registry &saber_light_overrides()
    {
        static jkgm::saber_light::registry entries;
        return entries;
    }
    void prepare_saber_light_world()
    {
        uint32_t world=0;
        if(jkgm::engine_material_debug::matches_tested_executable() &&
           jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world))
            saber_light_overrides().prepare_world(world);
    }
    bool read_saber_light_native(uintptr_t thing,uint32_t &signature,
                                 float &light)
    {
        if(thing<0x10000U || !gpu_span_readable(
                reinterpret_cast<void const *>(thing),0x1a8U))
            return false;
        auto const *raw=reinterpret_cast<uint8_t const *>(thing);
        uint32_t kind=0;
        std::memcpy(&kind,raw+0x0cU,4);
        std::memcpy(&signature,raw+0x74U,4);
        std::memcpy(&light,
            raw+jkgm::saber_light::native_intensity_offset,4);
        return (kind==2U || kind==10U) && signature!=0 &&
            std::isfinite(light) && light>=0.0f;
    }
    void write_saber_light_native(uintptr_t thing,float intensity)
    {
        std::memcpy(reinterpret_cast<void *>(
            thing+jkgm::saber_light::native_intensity_offset),
            &intensity,sizeof(intensity));
    }

    // SetSaberLightIntensity(thing, maximum). Default: 0.6 (native JK).
    // 0 disables only the saber light; it does not alter MAT or collision.
    void __cdecl cog_set_saber_light_intensity(void *ctx)
    {
        float const maximum=cog_pop_float(ctx);
        void *thing=cog_pop_thing(ctx);
        if(!native_node_attachment_hooks_active) {
            LOG_WARNING("SetSaberLightIntensity unavailable: native Thing update "
                        "signature did not match this executable");
            return;
        }
        uintptr_t const owner=reinterpret_cast<uintptr_t>(thing);
        uint32_t identity=0;
        float current=0.0f;
        if(!read_saber_light_native(owner,identity,current))return;
        prepare_saber_light_world();
        float adjusted=current;
        if(!saber_light_overrides().set(owner,identity,maximum,
                                       current,adjusted)) {
            LOG_WARNING("SetSaberLightIntensity rejected non-finite or "
                        "out-of-range maximum (valid 0..16)");
            return;
        }
        // If invoked from a Thing timer/COG during sithThing_Update,
        // leave the native value alone. The post-update pass will scale it
        // once; writing here would cause a second multiplication.
        if(!saber_light_native_update_active)
            write_saber_light_native(owner,adjusted);
    }

    // SetThingLightRGB(thing,normalizedRGB,fadeSeconds); does not change
    // the native SetThingLight intensity/radius. The third argument is
    // explicit because the JK COG ABI has fixed function arity.
    void __cdecl cog_set_thing_light_rgb(void *ctx)
    {
        float const fade=cog_pop_float(ctx);
        float components[3]{};
        cog_pop_vector(ctx,components);
        void *thing=cog_pop_thing(ctx);
        if(!thing || !gpu_span_readable(thing,0x78U))return;
        uint32_t type=0;
        std::memcpy(&type,static_cast<uint8_t const *>(thing)+0x0cU,4U);
        if(type<1U || type>11U)return;
        uint32_t world=0U;
        jkgm::engine_material_debug::read_object(
            jkgm::engine_material_debug::current_world_global,world);
        jkgm::thing_light_rgb::get_registry().prepare_world(world);
        if(!jkgm::thing_light_rgb::get_registry().set(
            reinterpret_cast<uintptr_t>(thing),
            light_rgb_thing_signature(thing),false,
            {{components[0],components[1],components[2]}},
            fade,light_rgb_clock_now()))
            LOG_WARNING("SetThingLightRGB rejected: channels must be "
                        "finite 0..1, fade 0..3600 seconds");
    }
    void __cdecl cog_get_thing_light_rgb(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        jkgm::thing_light_rgb::rgb rgb=jkgm::thing_light_rgb::white;
        if(thing && gpu_span_readable(thing,0x78U))
            jkgm::thing_light_rgb::get_registry().get(
                reinterpret_cast<uintptr_t>(thing),
                light_rgb_thing_signature(thing),rgb,light_rgb_clock_now());
        cog_push_vector(ctx,rgb.data());
    }

    // RandDir(): uniformly random unit vector over the entire sphere.
    void __cdecl cog_math_rand_dir(void *ctx)
    {
        static std::mt19937 rng{
            static_cast<uint32_t>(GetTickCount()^GetCurrentProcessId()^0x52444952U)
        };
        static std::uniform_real_distribution<float> unit(0.0f,1.0f);
        auto const direction=jkgm::cog_math_rand_dir(unit(rng),unit(rng));
        cog_push_vector(ctx,direction.data());
    }

    // PYR conversions use the same Pitch/Yaw/Roll matrix convention as
    // JK's rdMatrix_Build34. Input vectors are local to world coordinates;
    // direction-to-PYR chooses a canonical rotation around the input axis.
    void cog_direction_to_pyr(void *ctx,jkgm::cog_pyr_axis axis)
    {
        float vec[3]{};
        cog_pop_vector(ctx,vec);
        auto const result=jkgm::cog_pyr_from_direction(
            {{vec[0],vec[1],vec[2]}},axis);
        cog_push_vector(ctx,result.data());
    }
    void cog_pyr_to_direction(void *ctx,jkgm::cog_pyr_axis axis)
    {
        float pyr[3]{};
        cog_pop_vector(ctx,pyr);
        auto const result=jkgm::cog_pyr_direction(
            {{pyr[0],pyr[1],pyr[2]}},axis);
        cog_push_vector(ctx,result.data());
    }

    // Native SithThing +0x88 is the complete Right/Look/Up basis,
    // +0xb8 is the world position. Preserve scale/skew/mirroring.
    void cog_thing_position_transform(void *ctx,bool to_world)
    {
        float point[3]{};
        cog_pop_vector(ctx,point);
        void *thing=cog_pop_thing(ctx);
        jkgm::cog_thing_offset_vec result{};
        if(thing && gpu_span_readable(thing,0xc4U)) {
            auto const *src=static_cast<uint8_t const *>(thing);
            uint32_t type=0;
            std::memcpy(&type,src+0x0cU,sizeof(type));
            if(type>=1U && type<=11U) {
                jkgm::cog_thing_offset_basis basis{};
                jkgm::cog_thing_offset_vec origin{};
                std::memcpy(basis.data(),src+0x88U,sizeof(basis));
                std::memcpy(origin.data(),src+0xb8U,sizeof(origin));
                jkgm::cog_thing_offset_vec const input{{
                    point[0],point[1],point[2]}};
                if(to_world)
                    jkgm::cog_thing_offset_pos(basis,origin,input,result);
                else
                    jkgm::cog_thing_pos_offset(basis,origin,input,result);
            }
        }
        cog_push_vector(ctx,result.data()); // zero on invalid Thing
    }
    // GetThingOffsetPos(thing,localRLU) -> absolute world XYZ.
    void __cdecl cog_get_thing_offset_pos(void *ctx)
    {cog_thing_position_transform(ctx,true);}
    // GetThingPosOffset(thing,worldXYZ) -> local RLU.
    void __cdecl cog_get_thing_pos_offset(void *ctx)
    {cog_thing_position_transform(ctx,false);}

    // RotateVector(dirVec,PYR): local displacement to rotated displacement.
    // Preserve non-unit lengths (e.g. 0/4/0 pitched 90 -> 0/0/4).
    void __cdecl cog_rotate_vector(void *ctx)
    {
        float angles[3]{},direction[3]{};
        cog_pop_vector(ctx,angles); // second argument, popped first
        cog_pop_vector(ctx,direction);
        auto const result=jkgm::cog_pyr_rotate_vector(
            {{direction[0],direction[1],direction[2]}},
            {{angles[0],angles[1],angles[2]}});
        cog_push_vector(ctx,result.data());
    }

    void __cdecl cog_lvec_to_pyr(void *ctx)
    {cog_direction_to_pyr(ctx,jkgm::cog_pyr_axis::look);}
    void __cdecl cog_rvec_to_pyr(void *ctx)
    {cog_direction_to_pyr(ctx,jkgm::cog_pyr_axis::right);}
    void __cdecl cog_uvec_to_pyr(void *ctx)
    {cog_direction_to_pyr(ctx,jkgm::cog_pyr_axis::up);}
    void __cdecl cog_pyr_to_lvec(void *ctx)
    {cog_pyr_to_direction(ctx,jkgm::cog_pyr_axis::look);}
    void __cdecl cog_pyr_to_rvec(void *ctx)
    {cog_pyr_to_direction(ctx,jkgm::cog_pyr_axis::right);}
    void __cdecl cog_pyr_to_uvec(void *ctx)
    {cog_pyr_to_direction(ctx,jkgm::cog_pyr_axis::up);}

    // HasReach(originThing,targetThing): physical line-of-reach using the
    // engine's native HasLOS search with movement-permitted adjoins (mode 1).
    // Invalid Things or an unsupported executable return -1, like HasLOS.
    void __cdecl cog_has_reach(void *ctx)
    {
        void *target=cog_pop_thing(ctx);
        void *origin=cog_pop_thing(ctx);
        if(!origin || !target || !native_has_los) {
            cog_push_int(ctx,-1);
            return;
        }
        cog_push_int(ctx,native_has_los(origin,target,1)!=0 ? 1 : 0);
    }


    // Read-only native JKGM collision query. Addresses and exact prologues
    // verified against the user's SHA-locked jkgm(5).exe. Do not call these
    // on other builds. The native stack is pushed by Search and popped by
    // DecreaseStackLevel; PopStack enumerates hits in distance order.
    using native_raycast_search_fn=float(__cdecl *)(void*,void*,
        float const*,float const*,float,float,int);
    using native_raycast_pop_fn=void*(__cdecl *)();
    using native_raycast_decrease_fn=void(__cdecl *)();
    constexpr uintptr_t native_raycast_search_addr=0x004E83F0U;
    constexpr uintptr_t native_raycast_pop_addr=0x004E73B0U;
    constexpr uintptr_t native_raycast_decrease_addr=0x004E86B0U;
    native_raycast_search_fn native_raycast_search=nullptr;
    native_raycast_pop_fn native_raycast_pop=nullptr;
    native_raycast_decrease_fn native_raycast_decrease=nullptr;

    // Native SithCollision is 0x28 bytes in the tested 32-bit executable.
    struct native_raycast_collision {
        uint32_t type;
        void *thing;
        void *surface;
        void *mesh;
        void *face;
        float normal[3];
        float distance;
        uint32_t enumerated;
    };
    static_assert(sizeof(native_raycast_collision)==0x28,
                  "JKGM native collision record must be 40 bytes");
    jkgm::cog_raycast_results cog_raycast_history;

    bool native_raycast_matches()
    {
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=
               0x00400000U || !jkgm::engine_material_debug::
               matches_tested_executable())return false;
        auto const matches=[](uintptr_t address,
                              std::initializer_list<uint8_t> signature) {
            return gpu_span_readable(reinterpret_cast<void const *>(address),
                                     signature.size()) &&
                   std::memcmp(reinterpret_cast<void const *>(address),
                               signature.begin(),signature.size())==0;
        };
        // The simulation profiler verifies this exact search prologue before
        // committing its Detours transaction. Once installed, the native
        // entry has a jump to the timing hook, not the original bytes.
        // Keep using that entry (not the trampoline) so RayCast is measured.
        bool const search_verified=jkgm::native_simulation_profile::enabled ||
            matches(native_raycast_search_addr,
                    {0x83,0xec,0x08,0xa1,0xa0,0xba,0x54,0x00});
        return search_verified &&
               matches(native_raycast_pop_addr,
                       {0x56,0x57,0x8b,0x3d,0xa0,0xba,0x54,0x00}) &&
               matches(native_raycast_decrease_addr,
                       {0xff,0x0d,0xa0,0xba,0x54,0x00,0xc3});
    }

    uintptr_t cog_raycast_current_world()
    {
        uint32_t world=0;
        // RayCastEx never uses the native collision-search entrypoint.
        if(!jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world))
            return 0;
        return uintptr_t(world);
    }

    jkgm::cog_raycast_hit const* cog_raycast_lookup(void *ctx,int id)
    {
        cog_raycast_history.set_world(cog_raycast_current_world());
        return cog_raycast_history.get(reinterpret_cast<uintptr_t>(ctx),id);
    }


    // JKGM 1998 Sith engine, validated in jkgm(5).exe.
    // Verify geometry layout against sithIntersect_IsSphereInSector, but
    // do not call it: collision permissions and authored boxes are not
    // geometric containment semantics.
    constexpr uintptr_t native_sector_contains_address=0x005081C0U;
    constexpr uintptr_t native_sector_stride=0x98U;
    constexpr uintptr_t native_sector_surface_stride=0x5cU;
    bool cog_sector_layout_verified=false;
    jkgm::cog_sector_box_audit cog_sector_bounds_audit;
    jkgm::cog_sector_queries cog_sector_history;
    jkgm::cog_sector_id_lookup cog_sector_ids;

    bool cog_sector_native_matches() {
        constexpr uint8_t signature[]={
            0x8b,0x4c,0x24,0x0c,0x8b,0x54,0x24,0x04,0x53,0x55
        };
        constexpr uint8_t sector_surfaces[]={0x8b,0x79,0x24,0x8b,0x41,0x28};
        constexpr uint8_t vertex_lookup[]={0x8b,0x41,0x1c,0x8b,0xab,0x8c,0,0,0};
        constexpr uint8_t normals[]={0xd8,0x49,0x3c,0xd9,0xca,0xd8,0x49,0x38,0xd9,0xc9,0xd8,0x49,0x40};
        constexpr uint8_t stride[]={0x83,0xc1,0x5c};
        auto matches=[](uintptr_t address,auto const& bytes) {
            return gpu_span_readable(reinterpret_cast<void const*>(address),sizeof(bytes)) &&
                std::memcmp(reinterpret_cast<void const*>(address),bytes,sizeof(bytes))==0;
        };
        return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==
                   0x00400000U &&
               jkgm::engine_material_debug::matches_tested_executable() &&
               matches(native_sector_contains_address,signature) &&
               matches(0x0050823cU,sector_surfaces) &&
               matches(0x00508266U,vertex_lookup) &&
               matches(0x00508290U,normals) &&
               matches(0x005082d8U,stride);
    }
    uintptr_t cog_sector_world() {
        uint32_t world=0;
        if(!cog_sector_layout_verified ||
           !jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world))
            return 0;
        return uintptr_t(world);
    }
    struct cog_sector_array {
        uintptr_t base=0;
        int count=0;
        uintptr_t vertices=0;
        uint32_t vertex_count=0;
    };
    bool cog_sector_array_read(uintptr_t world,cog_sector_array &out) {
        if(!world || !gpu_span_readable(reinterpret_cast<void const*>(
               world),0x90U))return false;
        uint32_t count=0,base=0,vertex_count=0,vertices=0;
        std::memcpy(&count,reinterpret_cast<void const*>(world+0x4cU),4);
        std::memcpy(&base,reinterpret_cast<void const*>(world+0x50U),4);
        std::memcpy(&vertex_count,reinterpret_cast<void const*>(world+0x88U),4);
        std::memcpy(&vertices,reinterpret_cast<void const*>(world+0x8cU),4);
        if(count==0 || count>20000U || base<0x10000U ||
           !vertex_count || vertices<0x10000U ||
           uint64_t(vertices)+uint64_t(vertex_count)*12U>0x80000000ULL ||
           !gpu_span_readable(reinterpret_cast<void const*>(
               uintptr_t(base)),size_t(count)*native_sector_stride))
            return false;
        out={uintptr_t(base),int(count),uintptr_t(vertices),vertex_count};
        cog_sector_bounds_audit.reset(world,uintptr_t(base),int(count));
        return true;
    }
    int cog_sector_id_at_ptr(cog_sector_array const& sectors,
                             uintptr_t pointer) {
        if(!sectors.base || pointer<sectors.base ||
           pointer>=sectors.base+
               uintptr_t(sectors.count)*native_sector_stride)
            return -1;
        if((pointer-sectors.base)%native_sector_stride!=0)return -1;
        uint32_t id=0;
        std::memcpy(&id,reinterpret_cast<void const*>(pointer),4);
        return id<=uint32_t(std::numeric_limits<int>::max())?int(id):-1;
    }
    int cog_sector_match(int index,std::array<float,3> const& pos,
                         cog_sector_array const& sectors) {
        uintptr_t const sector=sectors.base+
            uintptr_t(index)*native_sector_stride;
        bool replay_box=false;
        if(!cog_sector_bounds_audit.disabled) {
            jkgm::cog_sector_point low{},high{};
            // Authored outer BOUNDBOX, not the internal COLLIDEBOX.
            // Entire sector array was validated by cog_sector_array_read.
            std::memcpy(low.data(),reinterpret_cast<void const*>(sector+0x70U),12);
            std::memcpy(high.data(),reinterpret_cast<void const*>(sector+0x7cU),12);
            if(jkgm::cog_sector_box_reject(pos,low,high)) {
                replay_box=cog_sector_bounds_audit.replay(
                    the_config && (the_config->profile_renderer || the_config->experimental_simulation_profiling));
                if(!replay_box)return -1;
            }
        }
        uint32_t count=0,surfaces=0;
        std::memcpy(&count,reinterpret_cast<void const*>(sector+0x24U),4);
        std::memcpy(&surfaces,reinterpret_cast<void const*>(sector+0x28U),4);
        if(!count || count>40000U || !gpu_span_readable(
               reinterpret_cast<void const*>(uintptr_t(surfaces)),
               size_t(count)*native_sector_surface_stride))return -1;
        if(!jkgm::cog_sector_contains_point(pos,int(count),
            [&sectors,surfaces](int i,jkgm::cog_sector_plane& plane) {
                uintptr_t const surface=uintptr_t(surfaces)+
                    uintptr_t(i)*native_sector_surface_stride;
                uint32_t indices=0,vertex=0;
                // Native face position-index pointer +0x2c, normal +0x48.
                std::memcpy(&indices,reinterpret_cast<void const*>(surface+0x2cU),4);
                if(!gpu_span_readable(reinterpret_cast<void const*>(uintptr_t(indices)),4))return false;
                std::memcpy(&vertex,reinterpret_cast<void const*>(uintptr_t(indices)),4);
                if(vertex>=sectors.vertex_count)return false;
                uintptr_t const point=sectors.vertices+uintptr_t(vertex)*12U;
                if(!gpu_span_readable(reinterpret_cast<void const*>(point),12))return false;
                std::memcpy(plane.vertex.data(),reinterpret_cast<void const*>(point),12);
                std::memcpy(plane.normal.data(),reinterpret_cast<void const*>(surface+0x48U),12);
                return true;
            }))return -1;
        if(replay_box) {
            cog_sector_bounds_audit.mismatch();
            LOG_WARNING("COG sector bounds mismatch; disabled for current world: sector_index=",
                index," pos=",pos[0],",",pos[1],",",pos[2],
                " rejects=",cog_sector_bounds_audit.rejects,
                " replay_checks=",cog_sector_bounds_audit.checks);
        }
        return cog_sector_id_at_ptr(sectors,sector);
    }
    // IsInSector(position,sectorId): strict geometric containment,
    // test only the requested sector, never the whole sector array.
    // This query is independent of First/NextSectorAtPos's COG cursor.
    void __cdecl cog_is_in_sector(void *ctx) {
        int const id=cog_pop_int(ctx);
        float pos[3]{};
        cog_pop_vector(ctx,pos);
        uintptr_t const world=cog_sector_world();
        cog_sector_array sectors{};
        if(!world || !cog_sector_array_read(world,sectors) ||
           !std::isfinite(pos[0]) || !std::isfinite(pos[1]) ||
           !std::isfinite(pos[2])) {
            cog_push_int(ctx,0);
            return;
        }
        int const index=cog_sector_ids.find(
            world,sectors.base,sectors.count,id,
            [&sectors](int candidate) {
                uint32_t native_id=0;
                std::memcpy(&native_id,reinterpret_cast<void const*>(
                    sectors.base+uintptr_t(candidate)*native_sector_stride),4);
                return native_id<=uint32_t(std::numeric_limits<int>::max())
                    ? int(native_id):-1;
            });
        cog_push_int(ctx,index>=0 &&
            cog_sector_match(index,{{pos[0],pos[1],pos[2]}},sectors)==id
            ? 1:0);
    }

    void __cdecl cog_first_sector_at_pos(void *ctx) {
        float pos[3]{};
        cog_pop_vector(ctx,pos);
        uintptr_t const world=cog_sector_world();
        cog_sector_history.set_world(world);
        cog_sector_array sectors{};
        if(!world || !cog_sector_array_read(world,sectors) ||
           !std::isfinite(pos[0]) || !std::isfinite(pos[1]) ||
           !std::isfinite(pos[2])) {
            cog_push_int(ctx,-1);
            return;
        }
        int const result=cog_sector_history.first(
            reinterpret_cast<uintptr_t>(ctx),
            std::array<float,3>{{pos[0],pos[1],pos[2]}},sectors.count,
            [&sectors](int index,std::array<float,3> const& p){
                return cog_sector_match(index,p,sectors);
            });
        cog_push_int(ctx,result);
    }
    void __cdecl cog_next_sector_at_pos(void *ctx) {
        int const previous=cog_pop_int(ctx);
        uintptr_t const world=cog_sector_world();
        cog_sector_history.set_world(world);
        cog_sector_array sectors{};
        if(!world || !cog_sector_array_read(world,sectors)) {
            cog_push_int(ctx,-1);
            return;
        }
        int const result=cog_sector_history.next(
            reinterpret_cast<uintptr_t>(ctx),previous,sectors.count,
            [&sectors](int index,std::array<float,3> const& p){
                return cog_sector_match(index,p,sectors);
            });
        cog_push_int(ctx,result);
    }

    // RayCastEx alone enables this flag while executing JK's synchronous
    // collision search. It never changes normal gameplay collisions.
    thread_local bool raycast_ex_precise_active=false;
    thread_local uint32_t raycast_ex_source_type=0;
    struct raycast_ex_profile_counters {
        uint64_t rays=0,search_us=0,type3_checks=0,type3_hits=0;
        uint64_t model_rebuilds=0,polygon_tests=0,native_sphere_rejects=0;
        uint64_t ineligible_things=0,precision_unavailable=0;
    };
    thread_local raycast_ex_profile_counters raycast_ex_profile{};

    // Common vanilla SithCollision search and hit-record conversion.
    // Both COG verbs use identical sector traversal and result handles.
    int cog_raycast_native(void *ctx,void *source,uint32_t sector,
                           uintptr_t world,float const *start,
                           float const *ray,float length,uint32_t source_type)
    {
        int result_id=-1;
        native_raycast_search(reinterpret_cast<void*>(uintptr_t(sector)),
                              source,start,ray,length,0.0f,0);
        struct search_scope {
            ~search_scope() {native_raycast_decrease();}
        } scope;

        for(;;) {
            auto const *hit=static_cast<native_raycast_collision const *>(
                native_raycast_pop());
            if(!hit)break;
            // The native search returns traversed adjoins too.
            if((hit->type&0x20U)!=0)continue;
            bool const thing_hit=(hit->type&0x01U)!=0;
            bool const surface_hit=(hit->type&0x02U)!=0;
            if(!thing_hit && !surface_hit)continue;
            if(thing_hit && (!hit->thing || hit->thing==source))continue;
            if(surface_hit && !hit->surface)continue;
            if(!std::isfinite(hit->distance) || hit->distance<0.0f ||
               hit->distance>length+0.001f)continue;
            if(thing_hit) {
                // Preserve native Thing-type collision eligibility even if
                // the collision search returns an extra candidate. Items
                // interact with Players only; Corpses hit world only.
                // Skip them BEFORE building a result or reading sectors.
                if(!gpu_span_readable(hit->thing,0x10U))continue;
                uint32_t target_type=0;
                std::memcpy(&target_type,
                    static_cast<uint8_t const*>(hit->thing)+0x0cU,4);
                if(!jkgm::cog_raycast_eligible_thing_pair(
                       source_type,target_type))continue;
            }
            jkgm::cog_raycast_hit snapshot{};
            snapshot.distance=hit->distance;
            bool finite=true;
            for(int k=0;k<3;++k) {
                snapshot.position[k]=start[k]+ray[k]*hit->distance;
                snapshot.normal[k]=hit->normal[k];
                finite=finite&&std::isfinite(snapshot.position[k])&&
                               std::isfinite(snapshot.normal[k]);
            }
            if(!finite)continue;

            if(thing_hit && gpu_span_readable(hit->thing,0x78U)) {
                auto const *thing=static_cast<uint8_t const*>(hit->thing);
                uint32_t kind=0,signature=0,index=0;
                std::memcpy(&kind,thing+0x0cU,4);
                std::memcpy(&index,thing+0x04U,4);
                std::memcpy(&signature,thing+0x74U,4);
                if(kind>0 && kind<=11 && index<65536U) {
                    snapshot.thing_index=int(index);
                    snapshot.thing_address=reinterpret_cast<uintptr_t>(
                        hit->thing);
                    snapshot.thing_signature=signature;
                }
            }
            if(surface_hit && gpu_span_readable(hit->surface,4U)) {
                uint32_t index=0;
                std::memcpy(&index,hit->surface,4);
                if(index<65536U)snapshot.surface_index=int(index);
            }
            // Collision-geometry owner sector. For overlapping sectors,
            // do not substitute the first arbitrary sector at the hit point.
            cog_sector_array sectors{};
            if(cog_sector_array_read(world,sectors)) {
                void const* owner=surface_hit ? hit->surface : hit->thing;
                uintptr_t const member=surface_hit?0x08U:0x5cU;
                if(owner && gpu_span_readable(owner,member+4U)) {
                    uint32_t ptr=0;
                    std::memcpy(&ptr,
                        static_cast<uint8_t const*>(owner)+member,4);
                    snapshot.sector_index=cog_sector_id_at_ptr(
                        sectors,uintptr_t(ptr));
                }
            }
            result_id=cog_raycast_history.add(
                reinterpret_cast<uintptr_t>(ctx),snapshot);
            break;
        }
        return result_id;
    }

    // RayCast(sourceThing,localOffset): zero-radius finite line segment from
    // the Thing origin, oriented by Right/Look/Up. Actors and players first
    // apply their relative head PYR to this local vector (the same convention
    // JK uses for aiming), so (0,4,0) follows looking up/down. Hits advance
    // five rotating result handles PER COG, whereas misses return -1 without
    // consuming a slot. Flags 0 mirror native instant-impact weapons.
    void cog_ray_cast_impl(void *ctx,bool precise_type3)
    {
        float offset[3]{};
        cog_pop_vector(ctx,offset);
        void *source=cog_pop_thing(ctx);
        uintptr_t const world=cog_raycast_current_world();
        cog_raycast_history.set_world(world);
        if(!source || !world || !native_raycast_search ||
           (precise_type3 && (!native_raycast_pop ||
                              !native_raycast_decrease ||
                              !native_mesh_collision_hook_active)) ||
           !gpu_span_readable(source,0xc4U)) {
            cog_push_int(ctx,-1);
            return;
        }
        auto const *src=static_cast<uint8_t const*>(source);
        uint32_t type=0,sector=0;
        std::memcpy(&type,src+0x0cU,4);
        std::memcpy(&sector,src+0x5cU,4);
        if(type==0 || type>11 || sector<0x10000U ||
           !gpu_span_readable(reinterpret_cast<void const*>(
               uintptr_t(sector)),4U)) {
            cog_push_int(ctx,-1);
            return;
        }
        float start[3]{},basis[9]{},ray[3]{};
        std::memcpy(start,src+0xb8U,12);
        std::memcpy(basis,src+0x88U,sizeof(basis));
        double local_len2=0.0;
        for(float v:offset) {
            if(!std::isfinite(v)) {cog_push_int(ctx,-1);return;}
            local_len2+=double(v)*v;
        }
        if(!(local_len2>1.e-16) ||
           local_len2>1.e12) {cog_push_int(ctx,-1);return;}

        // JKGM sithCogFunctionThing_GetEyePYR (0x005036E0) reads
        // actorParams.headPYR at SithThing+0x15C for types 2 and 10.
        // This is a *relative* head rotation: the original body basis
        // must still be applied afterwards (rdMatrix_PreRotate34).
        std::array<float,3> head_pyr{{0,0,0}};
        if(type==2U || type==10U) {
            if(!gpu_span_readable(source,0x168U)) {
                cog_push_int(ctx,-1);return;
            }
            std::memcpy(head_pyr.data(),src+0x15cU,12);
        }
        std::array<float,3> aimed_offset{};
        if(!jkgm::cog_raycast_head_local_offset(
                type,{{offset[0],offset[1],offset[2]}},head_pyr,
                aimed_offset)) {
            cog_push_int(ctx,-1);return;
        }
        for(int k=0;k<3;++k) {
            if(!std::isfinite(start[k])) {
                cog_push_int(ctx,-1);return;
            }
            for(int j=0;j<3;++j) {
                if(!std::isfinite(basis[j*3+k])) {
                    cog_push_int(ctx,-1);return;
                }
                ray[k]+=basis[j*3+k]*aimed_offset[j];
            }
        }
        double world_len2=0.0;
        for(float v:ray)world_len2+=double(v)*v;
        if(!(world_len2>1.e-16) || !std::isfinite(world_len2)) {
            cog_push_int(ctx,-1);return;
        }
        float const world_inv=float(1.0/std::sqrt(world_len2));
        for(float &v:ray)v*=world_inv;
        // Normalize the transformed ray, but preserve the authored offset
        // length so non-unit R/L/U axes cannot change "4 JK units".
        float const length=float(std::sqrt(local_len2));

        if(!precise_type3) {
            cog_push_int(ctx,cog_raycast_native(ctx,source,sector,world,
                                               start,ray,length,type));
            return;
        }
        struct precise_scope {
            bool previous;
            uint32_t previous_type;
            explicit precise_scope(uint32_t source_type)
                :previous(raycast_ex_precise_active),
                 previous_type(raycast_ex_source_type) {
                raycast_ex_precise_active=true;
                raycast_ex_source_type=source_type;
            }
            ~precise_scope(){
                raycast_ex_precise_active=previous;
                raycast_ex_source_type=previous_type;
            }
        } scope(type);
        bool const profiling=the_config && the_config->profile_renderer;
        auto const timer_start=profiling ? std::chrono::steady_clock::now()
            : std::chrono::steady_clock::time_point{};
        int const result=cog_raycast_native(ctx,source,sector,world,
                                           start,ray,length,type);
        if(profiling) {
            auto &p=raycast_ex_profile;
            ++p.rays;
            p.search_us+=uint64_t(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now()-timer_start).count());
            if(p.rays>=128U) {
                LOG_INFO("RAYCAST_EX perf rays=",p.rays,
                         " native_search_us=",p.search_us,
                         " precise_checks=",p.type3_checks,
                         " precise_hits=",p.type3_hits,
                         " model_rebuilds=",p.model_rebuilds,
                         " native_sphere_rejects=",p.native_sphere_rejects,
                         " polygon_tests=",p.polygon_tests,
                         " ineligible_things=",p.ineligible_things,
                         " precision_unavailable=",p.precision_unavailable);
                p=raycast_ex_profile_counters{};
            }
        }
        cog_push_int(ctx,result);
    }

    void __cdecl cog_ray_cast(void *ctx)
    {
        cog_ray_cast_impl(ctx,false);
    }

    void __cdecl cog_get_ray_hit_pos(void *ctx)
    {
        int const id=cog_pop_int(ctx);
        auto const *hit=cog_raycast_lookup(ctx,id);
        float const none[3]{};
        cog_push_vector(ctx,hit?hit->position.data():none);
    }

    void __cdecl cog_get_ray_hit_normal(void *ctx)
    {
        int const id=cog_pop_int(ctx);
        auto const *hit=cog_raycast_lookup(ctx,id);
        float const none[3]{};
        cog_push_vector(ctx,hit?hit->normal.data():none);
    }

    void __cdecl cog_get_ray_hit_thing(void *ctx)
    {
        int const id=cog_pop_int(ctx);
        auto const *hit=cog_raycast_lookup(ctx,id);
        int result=-1;
        if(hit && hit->thing_index>=0 && hit->thing_address!=0 &&
           gpu_span_readable(reinterpret_cast<void const*>(
               hit->thing_address),0x78U)) {
            auto const *thing=reinterpret_cast<uint8_t const*>(
                hit->thing_address);
            uint32_t type=0,index=0,signature=0;
            std::memcpy(&type,thing+0x0cU,4);
            std::memcpy(&index,thing+0x04U,4);
            std::memcpy(&signature,thing+0x74U,4);
            if(type>0 && type<=11 && int(index)==hit->thing_index &&
               signature==hit->thing_signature)
                result=hit->thing_index;
        }
        cog_push_int(ctx,result);
    }

    void __cdecl cog_get_ray_hit_surface(void *ctx)
    {
        int const id=cog_pop_int(ctx);
        auto const *hit=cog_raycast_lookup(ctx,id);
        cog_push_int(ctx,hit?hit->surface_index:-1);
    }

    void __cdecl cog_get_ray_hit_sector(void *ctx) {
        int const id=cog_pop_int(ctx);
        auto const* hit=cog_raycast_lookup(ctx,id);
        cog_push_int(ctx,hit?hit->sector_index:-1);
    }

    void __cdecl cog_get_ray_hit_distance(void *ctx)
    {
        int const id=cog_pop_int(ctx);
        auto const *hit=cog_raycast_lookup(ctx,id);
        cog_push_float(ctx,hit?hit->distance:-1.0f);
    }

    // Confirmed in JK23 jkgm.exe: Thing.controlType is +0x14,
    // Thing.actor is +0x278; AIControlBlock goalLVec +0x194,
    // movePos +0x1a0, pDistractor +0x1d0, and movepos +0x218.
    // These access the existing AI controller, not a duplicate AI state.
    void const *valid_ai_controller(void *thing)
    {
        if(!thing || !gpu_span_readable(thing,0x27c)) return nullptr;
        auto const *p=static_cast<uint8_t const *>(thing);
        uint32_t control=0;
        void const *ai=nullptr;
        std::memcpy(&control,p+0x14,4);
        if(control!=2) return nullptr;
        std::memcpy(&ai,p+0x278,sizeof(ai));
        return gpu_span_readable(ai,0x220)?ai:nullptr;
    }

    // AIGetFireTarget(actorThing): returns the target of the native
    // AISetFireTarget verb, or -1 if the AI/target is unavailable.
    // This is the AI 'distractor' / fire-target request; attack instincts
    // can independently decide whether to fire.
    void __cdecl cog_ai_get_fire_target(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        void const *ai=valid_ai_controller(thing);
        void const *target=nullptr;
        if(ai) std::memcpy(&target,
            static_cast<uint8_t const *>(ai)+0x1d0,sizeof(target));
        int result=-1;
        if(target && gpu_span_readable(target,0x18)) {
            auto const *p=static_cast<uint8_t const *>(target);
            uint32_t kind=0,idx=0;
            std::memcpy(&kind,p+0x10,4);
            std::memcpy(&idx,p+4,4);
            if(kind!=0 && kind<=12 && idx<65536U)
                result=static_cast<int>(idx);
        }
        cog_push_int(ctx,result);
    }

    // AIGetMoveTargetPos(actorThing): native movement destination (+0x1a0).
    // JK's existing AIGetMovePos reads a different vector (+0x218).
    void __cdecl cog_ai_get_move_target_pos(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        void const *ai=valid_ai_controller(thing);
        float result[3]{};
        if(ai) std::memcpy(result,
            static_cast<uint8_t const *>(ai)+0x1a0,sizeof(result));
        cog_push_vector(ctx,result);
    }

    // AIGetLookDir(actorThing): the actor's current horizontal goal
    // direction (native goalLVec, +0x194), not an absolute look position.
    void __cdecl cog_ai_get_look_dir(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        void const *ai=valid_ai_controller(thing);
        float result[3]{};
        if(ai) std::memcpy(result,
            static_cast<uint8_t const *>(ai)+0x194,sizeof(result));
        cog_push_vector(ctx,result);
    }

    // JKGM's native rdModel3_GetMeshMatrix has a different address from
    // OpenJKDF2's JK layout. In the tested JKGM EXE, 0x445FD0 refreshes the
    // animated node matrices when the render frame is stale, then returns
    // an rdMatrix34 (12 floats). Never rely on a cached offscreen pose.
    using jkgm_get_node_matrix_fn=int(__cdecl *)(void *,float const *,
                                                  unsigned,float *);
    jkgm_get_node_matrix_fn const jkgm_get_node_matrix=
        reinterpret_cast<jkgm_get_node_matrix_fn>(
            jkgm::jkgm_node_matrix_address);
    // Native rdMatrix_ExtractAngles34 found by matching JK's PYR
    // extraction algorithm in the tested JKGM executable.
    using jkgm_extract_node_angles_fn=void(__cdecl *)(float const *,float *);
    jkgm_extract_node_angles_fn const jkgm_extract_node_angles=
        reinterpret_cast<jkgm_extract_node_angles_fn>(
            jkgm::jkgm_node_angles_address);

    bool get_cog_thing_node_matrix(void *thing,int node,
                                    jkgm::gpu_3do_matrix34 &output)
    {
        auto const safe_read=[](uintptr_t address,void *dest,size_t length)->bool {
            if(!jkgm::thing_node_valid_address(address,length) ||
               !gpu_span_readable(reinterpret_cast<void const *>(address),
                                  length))
                return false;
            std::memcpy(dest,reinterpret_cast<void const *>(address),length);
            return true;
        };
        // Check the exact engine accessor, not merely COG helper signatures.
        // This also rejects a different JK executable without touching it.
        static bool const supported=jkgm::validate_native_thing_node_accessor(
            safe_read);
        if(!supported) return false;
        jkgm::thing_node_native_input native{};
        if(!jkgm::resolve_native_thing_node(safe_read,
              reinterpret_cast<uintptr_t>(thing),node,native))
            return false;
        if(!jkgm_get_node_matrix(reinterpret_cast<void *>(native.rd_thing),
                                 native.world_placement.data(),
                                 static_cast<unsigned>(node),output.data()))
            return false;
        return jkgm::gpu_3do_matrix_finite(output);
    }

    // World-impact handler, metal already dispatched: select HITEARTH
    // for EARTH surfaces instead of routing every remaining hit to HITHARD.
    // Signature-guarded, no change to native volume/threshold/touched order.
    using native_earth_sound_fn=void(__cdecl *)();
    native_earth_sound_fn RealNativeEarthSound=
        reinterpret_cast<native_earth_sound_fn>(
            jkgm::native_earth_sound_branch);
    void *native_earth_sound_resume_addr=
        reinterpret_cast<void *>(jkgm::native_earth_sound_resume);
    __declspec(naked) void __cdecl NativeEarthSoundThunk()
    {
        __asm {
            // Original: MOV ECX,[ESP+0xC]; PUSH ECX.
            mov ecx,dword ptr [esp+0x0c]
            push ecx
            pushfd
            // EDI still points at the impacted SithSurface, +0x10 flags.
            test dword ptr [edi+0x10],0x00080000
            jz earth_sound_hard
            popfd
            push 48 // SITH_SC_HITEARTH
            jmp dword ptr [native_earth_sound_resume_addr]
        earth_sound_hard:
            popfd
            push 46 // SITH_SC_HITHARD
            jmp dword ptr [native_earth_sound_resume_addr]
        }
    }
    bool request_native_earth_sound_hook()
    {
        auto const addr=jkgm::native_earth_sound_branch;
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=
               0x00400000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(addr),
                              jkgm::native_earth_sound_bytes.size()) ||
           std::memcmp(reinterpret_cast<void const *>(addr),
                       jkgm::native_earth_sound_bytes.data(),
                       jkgm::native_earth_sound_bytes.size())!=0) {
            LOG_WARNING("JKGM HITEARTH hook skipped: unsupported EXE");
            return false;
        }
        LONG const error=DetourAttach(
            &(PVOID &)RealNativeEarthSound,NativeEarthSoundThunk);
        if(error!=NO_ERROR) {
            LOG_WARNING("JKGM HITEARTH hook attach failed: ",error);
            return false;
        }
        return true;
    }

    // At 0x4F7833 native physics has JUST selected its friction factor:
    // [ESP+0x10]. ESI is the Thing being simulated; for a Thing-face
    // attachment, [ESI+0x58] is the supporting Thing. Preserve all flags
    // and registers; Detours replays the displaced MOV ECX/MOV EDX.
    using native_thingface_ice_join_fn=void(__cdecl *)();
    native_thingface_ice_join_fn RealThingFaceIceJoin=
        reinterpret_cast<native_thingface_ice_join_fn>(
            jkgm::native_thingface_ice_point);
    __declspec(naked) void __cdecl ThingFaceIceMultiplierThunk()
    {
        __asm {
            pushfd
            push eax
            test dword ptr [esi+0x34],2  // SITH_ATTACH_THINGFACE
            jz ice_done
            mov eax,dword ptr [esi+0x58] // attached parent Thing
            test eax,eax
            jz ice_done
            test dword ptr [eax],0x80000000 // Custom icy ThingFlag
            jz ice_done
            mov dword ptr [esp+0x18],0x3e99999a // Native icy: 0.3
        ice_done:
            pop eax
            popfd
            jmp dword ptr [RealThingFaceIceJoin]
        }
    }

    bool request_native_thingface_friction_hook()
    {
        auto const at=jkgm::native_thingface_ice_point;
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=
               0x00400000U ||
           !gpu_span_readable(reinterpret_cast<void const *>(at),
                              jkgm::native_thingface_ice_bytes.size()) ||
           std::memcmp(reinterpret_cast<void const *>(at),
                       jkgm::native_thingface_ice_bytes.data(),
                       jkgm::native_thingface_ice_bytes.size())!=0) {
            LOG_WARNING("JKGM Thing-face icy hook skipped: unsupported EXE");
            return false;
        }
        LONG const error=DetourAttach(
            &(PVOID&)RealThingFaceIceJoin,ThingFaceIceMultiplierThunk);
        if(error!=NO_ERROR) {
            LOG_WARNING("JKGM Thing-face icy hook attach failed: ",error);
            return false;
        }
        return true;
    }

    // Tested JKGM ABI: 11 cdecl args. Do not patch the original EXE.
    using native_intersect_fn=int (__cdecl *)(
        void*,float const*,float const*,float,float,void*,
        uint32_t,float*,void**,void**,float*);
    native_intersect_fn RealType2Intersection=reinterpret_cast<native_intersect_fn>(
        jkgm::jkgm_sphere_thing_intersect_address);
    thread_local bool type2_busy=false;
    unsigned type2_trace_count=0;

    // Native engine collision candidates are valid SithThing pointers.
    // The common case is NOT collide=2; avoid multiple VirtualQuery calls
    // and allocating/converting 3DO data for every crowded-sector pair.
    // Keep an SEH guard because this is an injected native ABI boundary.
    bool type2_pair_needs_mesh(void const *checked,void const *moving)
    {
        if(!checked || reinterpret_cast<uintptr_t>(checked)<0x10000U ||
           (moving && reinterpret_cast<uintptr_t>(moving)<0x10000U))
            return false;
        int32_t checked_mode=0,moving_mode=0;
        __try {
            auto const *c=static_cast<uint8_t const *>(checked);
            checked_mode=*reinterpret_cast<int32_t const *>(c+0x28);
            if(moving) {
                auto const *m=static_cast<uint8_t const *>(moving);
                moving_mode=*reinterpret_cast<int32_t const *>(m+0x28);
            }
        } __except(EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        return checked_mode==2 || moving_mode==2;
    }
    void trace_type2(char const *status,uint32_t node=0) {
        if(the_config && the_config->profile_renderer && type2_trace_count++<16)
            LOG_INFO("JKGM collide=2 stage=",status," node=",node);
    }

    // First-stage JK engine bugfix: override only checked collide=3
    // zero-radius ray/segment queries. Preserve the native collision stack,
    // sector filters, special flag behavior, and all swept-sphere calls.
    // The same handler is reached by standard weapon queries and COG RayCast.
    jkgm::precise_type3_status precise_type3_try_query(
        void *checked,float const *start,float const *dir,
        float max_distance,float *out_distance,
        void **out_mesh,void **out_face,float *out_normal,
        jkgm::precise_type3_stats *out_stats=nullptr,
        bool force_node_transforms=false)
    {
        if(!checked || !start || !dir || !out_distance ||
           !out_mesh || !out_face || !out_normal ||
           !gpu_span_readable(checked,0xe8) ||
           !gpu_span_readable(start,12) || !gpu_span_readable(dir,12) ||
           !gpu_span_readable(out_distance,4) ||
           !gpu_span_readable(out_mesh,4) ||
           !gpu_span_readable(out_face,4) ||
           !gpu_span_readable(out_normal,12))
            return jkgm::precise_type3_status::unavailable;

        auto const read=[](uintptr_t address,void *dst,size_t bytes)->bool {
            if(!jkgm::thing_node_valid_address(address,bytes) ||
               !gpu_span_readable(reinterpret_cast<void const *>(address),
                                  bytes))return false;
            std::memcpy(dst,reinterpret_cast<void const *>(address),bytes);
            return true;
        };
        jkgm::thing_node_native_input native{};
        if(!jkgm::resolve_native_thing_node(
               read,reinterpret_cast<uintptr_t>(checked),0,native))
            return jkgm::precise_type3_status::unavailable;
        uint32_t world=0;
        if(!jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world))
            return jkgm::precise_type3_status::unavailable;

        // One native matrix accessor call refreshes ALL rdThing joint
        // matrices when stale. Copy the pose table once per collision query
        // rather than calling the native accessor dozens of times per ray.
        // Do not retain poses between queries: COG/physics can modify them
        // even when the renderer frame counter has not advanced.
        // RayCastEx preserves vanilla collide=3 placement (Thing-only).
        // Animated-node collision remains available for future opt-in use.
        bool const use_node_transforms=force_node_transforms;
        uint32_t model_ptr=0,node_count=0;
        bool const known_count=use_node_transforms &&
            read(native.rd_thing+4,&model_ptr,4) &&
            jkgm::thing_node_valid_address(model_ptr+0x54U,4) &&
            read(uintptr_t(model_ptr)+0x54U,&node_count,4) &&
            node_count>0 && node_count<=jkgm::mots_native_layout::max_nodes;
        thread_local std::vector<jkgm::gpu_3do_matrix34> matrices;
        bool batch_attempted=false,batch_valid=false;
        jkgm::mots_native_pose_reader const pose=[&](
            uint32_t index,jkgm::gpu_3do_matrix34 &matrix)->bool {
            if(!batch_attempted) {
                batch_attempted=true;
                if(known_count)
                    batch_valid=jkgm::precise_type3_read_pose_batch(
                        read,native.rd_thing,node_count,
                        [&](jkgm::gpu_3do_matrix34 &first)->bool {
                            return jkgm_get_node_matrix(
                                reinterpret_cast<void*>(native.rd_thing),
                                native.world_placement.data(),0,
                                first.data()) &&
                                jkgm::gpu_3do_matrix_finite(first);
                        },matrices);
            }
            if(batch_valid && index<matrices.size()) {
                matrix=matrices[index];
                return jkgm::gpu_3do_matrix_finite(matrix);
            }
            // Original individually refreshed path for unsupported memory.
            return jkgm_get_node_matrix(
                reinterpret_cast<void*>(native.rd_thing),
                native.world_placement.data(),index,matrix.data()) &&
                jkgm::gpu_3do_matrix_finite(matrix);
        };
        static thread_local jkgm::precise_type3_native_cache cache;
        jkgm::precise_type3_hit result{};
        jkgm::precise_type3_stats stats{};
        auto const status=cache.cast(
            read,reinterpret_cast<uintptr_t>(checked),world,
            mesh_revision::current(),mesh_revision::active(),
            GetTickCount64(),pose,
            {{start[0],start[1],start[2]}},
            {{dir[0],dir[1],dir[2]}},max_distance,result,&stats,
            use_node_transforms,&native.world_placement);
        if(status==jkgm::precise_type3_status::hit) {
            *out_distance=result.distance;
            *out_mesh=reinterpret_cast<void*>(result.mesh);
            *out_face=reinterpret_cast<void*>(result.face);
            std::memcpy(out_normal,result.normal.data(),12);
        }
        if(out_stats)*out_stats=stats;
        if(raycast_ex_precise_active && the_config &&
           the_config->profile_renderer) {
            auto &p=raycast_ex_profile;
            ++p.type3_checks;
            if(status==jkgm::precise_type3_status::hit)++p.type3_hits;
            if(status==jkgm::precise_type3_status::unavailable)
                ++p.precision_unavailable;
            if(stats.rebuilt)++p.model_rebuilds;
            p.polygon_tests+=stats.polygon_tests;
        }
        if(the_config && the_config->profile_renderer) {
            static thread_local unsigned traces=0;
            if(traces++<20U) {
                std::ostringstream message;
                message<<"JKGM precise collide=3 mode="
                       <<(use_node_transforms?"nodes":"thing")
                       <<" stage="
                       <<(status==jkgm::precise_type3_status::hit?"hit":
                          status==jkgm::precise_type3_status::miss?"miss":
                          "fallback")
                       <<" distance="
                       <<(status==jkgm::precise_type3_status::hit?
                          result.distance:-1.0f)
                       <<" rebuilt="<<stats.rebuilt
                       <<" nodes="<<stats.nodes
                       <<" spheres="<<stats.spheres_passed
                       <<" bounds="<<stats.nodes_in_bounds
                       <<" faces="<<stats.faces_in_bounds
                       <<" tested="<<stats.polygon_tests;
                LOG_INFO(message.str());
            }
        }
        return status;
    }

    // RayCastEx(sourceThing,localOffset): exactly the same ray/sector/offset
    // handling as RayCast, with a precise, Thing-local collide=3 face test.
    // Do not evaluate animated node poses: vanilla JK doesn't use them here.
    void __cdecl cog_ray_cast_ex(void *ctx)
    {
        cog_ray_cast_impl(ctx,true);
    }

    int __cdecl HookedType2Intersection(
        void* moving,float const* start,float const* dir,float max_distance,
        float moving_radius,void* checked,uint32_t flags,float* out_distance,
        void** out_mesh,void** out_face,float* out_normal)
    {
        auto const native=[&]()->int {
            return RealType2Intersection(moving,start,dir,max_distance,
                                         moving_radius,checked,flags,
                                         out_distance,out_mesh,out_face,out_normal);
        };
        // During RayCastEx only, keep JK's native search, sectors, world
        // surfaces and collision stack, but reject type-3 sphere false hits.
        // Normal projectiles and the ordinary RayCast stay entirely native.
        if(raycast_ex_precise_active) {
            if(checked && moving_radius==0.0f && max_distance>0.0f &&
               (flags&0x480U)==0U && gpu_span_readable(checked,0x2cU)) {
                uint32_t checked_mode=0,checked_type=0;
                auto const *candidate=static_cast<uint8_t const *>(checked);
                std::memcpy(&checked_type,candidate+0x0cU,4);
                if(!jkgm::cog_raycast_eligible_thing_pair(
                       raycast_ex_source_type,checked_type)) {
                    if(the_config && the_config->profile_renderer)
                        ++raycast_ex_profile.ineligible_things;
                    return 0; // Do not run the expensive type-3 solver.
                }
                std::memcpy(&checked_mode,candidate+0x28U,4);
                if(checked_mode==3U) {
                    // JK first checks the Thing's own position/collideSize
                    // sphere. RayCastEx intentionally keeps that candidate
                    // selection, including its occasional false negatives.
                    // Only sphere hits reach our costly exact face solver:
                    // it exists to eliminate false positives, not to extend
                    // the native collision volume.
                    if(!gpu_span_readable(checked,0xc4U))
                        return 0;
                    float collide_size=0.0f;
                    std::array<float,3> center{},origin{},direction{};
                    std::memcpy(&collide_size,candidate+0x30U,4);
                    std::memcpy(center.data(),candidate+0xb8U,12);
                    std::memcpy(origin.data(),start,12);
                    std::memcpy(direction.data(),dir,12);
                    if(!jkgm::cog_raycast_native_sphere_candidate(
                           origin,direction,max_distance,center,
                           collide_size)) {
                        if(the_config && the_config->profile_renderer)
                            ++raycast_ex_profile.native_sphere_rejects;
                        return 0;
                    }
                    auto const status=precise_type3_try_query(
                        checked,start,dir,max_distance,out_distance,
                        out_mesh,out_face,out_normal,nullptr,false);
                    if(the_config && the_config->profile_renderer) {
                        static thread_local unsigned traces=0;
                        if(traces++<12U)
                            LOG_INFO("JKGM RayCastEx type3=",
                                     status==jkgm::precise_type3_status::hit
                                         ?"model_hit":
                                     status==jkgm::precise_type3_status::miss
                                         ?"triangle_miss":"precision_unavailable");
                    }
                    if(status==jkgm::precise_type3_status::hit)
                        return 0x5; // native THING | THINGADJOINCROSS
                    // Includes a true triangle miss or unavailable precision
                    // data. Fail closed: falling back to native type-3 math
                    // would reintroduce the false positives we're removing.
                    return 0;
                }
            }
            // Every other collision type uses vanilla behavior even when
            // the separate global collide=2 experiment is enabled.
            return native();
        }
        if(type2_busy || !the_config || !the_config->enable_mesh_collision ||
           (flags&(jkgm::mots_raycast_force_sphere|0x400U))!=0 ||
           !checked || !start || !dir || !out_distance ||
           !out_mesh || !out_face || !out_normal)
            return native();
        if(!type2_pair_needs_mesh(checked,moving))
            return native();
        auto const read=[](uintptr_t address,void* output,size_t size)->bool {
            if(!jkgm::thing_node_valid_address(address,size) ||
               !gpu_span_readable(reinterpret_cast<void const*>(address),size))
                return false;
            std::memcpy(output,reinterpret_cast<void const*>(address),size);
            return true;
        };
        int32_t checked_mode=0,moving_mode=0;
        if(!read(reinterpret_cast<uintptr_t>(checked)+0x28,&checked_mode,4) ||
           (moving && !read(reinterpret_cast<uintptr_t>(moving)+0x28,
                           &moving_mode,4)))
            return native();
        if(!gpu_span_readable(start,12) || !gpu_span_readable(dir,12) ||
           !gpu_span_readable(out_distance,4) ||
           !gpu_span_readable(out_mesh,4) || !gpu_span_readable(out_face,4) ||
           !gpu_span_readable(out_normal,12))return native();

        struct guard {
            bool &flag;
            explicit guard(bool &x):flag(x){flag=true;}
            ~guard(){flag=false;}
        } active(type2_busy);

        jkgm::thing_node_vector source{},direction{},checked_pos{},moving_pos{};
        std::memcpy(source.data(),start,12);
        std::memcpy(direction.data(),dir,12);
        if(!jkgm::mots_native_detail::read_vec3(
               read,reinterpret_cast<uintptr_t>(checked)+0xb8,checked_pos) ||
           (moving && !jkgm::mots_native_detail::read_vec3(
               read,reinterpret_cast<uintptr_t>(moving)+0xb8,moving_pos))) {
            trace_type2("invalid_thing_position");
            return native();
        }
        float checked_size=0,moving_size=0;
        if(!read(reinterpret_cast<uintptr_t>(checked)+0x30,&checked_size,4) ||
           (moving && !read(reinterpret_cast<uintptr_t>(moving)+0x30,
                            &moving_size,4)))return native();
        jkgm::mots_collision_participant const checked_part{
            checked_mode,checked_size};
        jkgm::mots_collision_participant const moving_part{
            moving_mode,moving_size};
        bool const reverse=checked_mode!=2;
        void* owner=reverse?moving:checked;
        if(!owner)return native();
        // Cached geometry is read/fitted only on a new model identity or
        // a bounded periodic refresh. Amputation flags remain live.
        thread_local jkgm::mots_collision_snapshot_cache collision_cache;
        jkgm::mots_native_model_snapshot const *model=nullptr;
        uint64_t const now_ms=GetTickCount64();
        if(!collision_cache.get(
               read,reinterpret_cast<uintptr_t>(owner),now_ms,model)) {
            trace_type2("invalid_3do_snapshot");
            return native();
        }
        // Resolve the current Thing placement ONCE, not per mesh. Native
        // rdModel3_GetMeshMatrix still updates animated nodes every query.
        jkgm::thing_node_native_input pose_source{};
        if(!jkgm::resolve_native_thing_node(
               read,reinterpret_cast<uintptr_t>(owner),0,pose_source)) {
            trace_type2("invalid_pose_source");
            return native();
        }
        jkgm::mots_native_pose_reader pose=[&](
            uint32_t index,jkgm::gpu_3do_matrix34 &matrix) {
            return jkgm_get_node_matrix(
                reinterpret_cast<void*>(pose_source.rd_thing),
                pose_source.world_placement.data(),index,matrix.data()) &&
                jkgm::gpu_3do_matrix_finite(matrix);
        };
        thread_local uint64_t last_cache_log_ms=0;
        if(the_config->profile_renderer &&
           (last_cache_log_ms==0 || now_ms-last_cache_log_ms>=2000)) {
            auto const &c=collision_cache.counters();
            LOG_INFO("JKGM collide=2 cache hits=",c.hits,
                     " rebuilds=",c.rebuilds," failures=",c.failed,
                     " evictions=",c.evicted);
            last_cache_log_ms=now_ms;
        }
        jkgm::mots_collision_query_hit result{};
        jkgm::mots_collision_query_stats counters{};
        auto const status=jkgm::mots_probe_type2_collision(
            moving?&moving_part:nullptr,checked_part,
            reverse?model:nullptr,reverse?nullptr:model,
            pose,pose,moving_pos,checked_pos,source,direction,
            max_distance,moving_radius,flags,true,true,result,&counters);
        if(status==jkgm::mots_query_status::unavailable) {
            trace_type2("invalid_pose_or_query");
            return native();
        }
        if(status==jkgm::mots_query_status::miss) {
            trace_type2("miss");
            return 0;
        }
        jkgm::mots_engine_type2_hit hit{};
        if(!jkgm::mots_prepare_engine_type2_hit(*model,result,hit)) {
            trace_type2("invalid_hit_pointer");
            return native();
        }
        *out_distance=hit.distance;
        // MotS sphere-tree collision does not change mesh/face outputs;
        // preserving them matches its native hit-result ABI.
        std::memcpy(out_normal,hit.normal.data(),12);
        trace_type2("hit",result.node);
        return hit.flags;
    }

    bool request_type2_intersection_hook()
    {
        // Needed for RayCastEx even when experimental collide=2 is off.
        // Outside the scoped COG query, all collisions remain unchanged.
        if(!the_config)return false;
        auto const safe_read=[](uintptr_t at,void* dst,size_t len)->bool {
            if(!jkgm::thing_node_valid_address(at,len) ||
               !gpu_span_readable(reinterpret_cast<void const*>(at),len))
                return false;
            std::memcpy(dst,reinterpret_cast<void const*>(at),len);
            return true;
        };
        std::array<uint8_t,12> signature{};
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=
               0x00400000U ||
           !safe_read(jkgm::jkgm_sphere_thing_intersect_address,
                      signature.data(),signature.size()) ||
           signature!=jkgm::jkgm_sphere_thing_intersect_prologue ||
           !jkgm::validate_native_thing_node_accessor(safe_read)) {
            LOG_WARNING("JKGM collision hook skipped: unknown game executable");
            return false;
        }
        LONG const err=DetourAttach(&(PVOID&)RealType2Intersection,
                                    HookedType2Intersection);
        if(err!=NO_ERROR) {
            LOG_WARNING("JKGM native collision DetourAttach failed: ",err);
            return false;
        }
        return true;
    }

    bool get_cog_thing_node_pose(void *thing,int node,
                                 jkgm::thing_node_pose &pose)
    {
        jkgm::gpu_3do_matrix34 matrix{};
        return get_cog_thing_node_matrix(thing,node,matrix) &&
               jkgm::get_thing_node_pose(matrix,pose);
    }

    // Exact signatures from the user's SHA-verified JKGM executable, NOT
    // vanilla OpenJKDF2 addresses. Reject all calls on another executable.
    constexpr uintptr_t node_attach_native_update=0x004CC4B0U;
    constexpr uintptr_t node_attach_native_attach=0x004CE5A0U;
    constexpr uintptr_t node_attach_native_detach=0x004CE660U;
    // Native SithThing_DetachAttachedThings: walks the parent's child list
    // and calls native DetachThing for every directly attached child.
    constexpr uintptr_t node_attach_native_detach_children=0x004CE820U;
    // KillActor commits death before delayed corpse conversion (1000 ms).
    constexpr uintptr_t node_attach_native_actor_kill=0x004ED240U;
    // JKGM's single-Thing remove and free entrypoints both inline parts of
    // the destruction flow; intercept both before Thing slots are invalidated.
    constexpr uintptr_t node_attach_native_remove=0x004CD1F0U;
    constexpr uintptr_t node_attach_native_free=0x004CD320U;
    constexpr uintptr_t node_attach_native_setpose=0x004CDAB0U;
    constexpr uintptr_t node_attach_native_setsector=0x004CD4B0U;
    using native_thing_update_fn=void(__cdecl *)(float,int);
    using native_thing_attach_fn=void(__cdecl *)(void*,void*);
    using native_thing_detach_fn=void(__cdecl *)(void*);
    using native_thing_actor_kill_fn=void(__cdecl *)(void*,void*,int);
    using native_thing_setpose_fn=void(__cdecl *)(void*,float const*,float const*);
    using native_thing_setsector_fn=void(__cdecl *)(void*,void*,int);
    native_thing_update_fn RealNativeThingUpdate=
        reinterpret_cast<native_thing_update_fn>(node_attach_native_update);
    native_thing_detach_fn RealNativeThingDetach=
        reinterpret_cast<native_thing_detach_fn>(node_attach_native_detach);
    native_thing_detach_fn RealNativeThingRemove=
        reinterpret_cast<native_thing_detach_fn>(node_attach_native_remove);
    native_thing_detach_fn RealNativeThingFree=
        reinterpret_cast<native_thing_detach_fn>(node_attach_native_free);
    native_thing_actor_kill_fn RealNativeActorKill=
        reinterpret_cast<native_thing_actor_kill_fn>(node_attach_native_actor_kill);

    bool node_attach_native_signatures_match()
    {
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
           !jkgm::engine_material_debug::matches_tested_executable())return false;
        auto match=[](uintptr_t address,std::initializer_list<uint8_t> signature) {
            return gpu_span_readable(reinterpret_cast<void const *>(address),
                                     signature.size()) &&
                   std::memcmp(reinterpret_cast<void const *>(address),
                               signature.begin(),signature.size())==0;
        };
        return match(node_attach_native_update,
                     {0x51,0x8b,0x0d,0x10,0x3a,0x83,0x00,0x53}) &&
               match(node_attach_native_attach,
                     {0x83,0xec,0x0c,0x56,0x8b,0x74,0x24,0x14,0x57}) &&
               match(node_attach_native_detach,
                     {0x83,0xec,0x0c,0x53,0x56,0x8b,0x74,0x24,0x18,0x57}) &&
               match(node_attach_native_remove,
                     {0xa1,0x70,0x26,0x83,0x00,0x56,0x8b,0x74,0x24,0x08,0x57}) &&
               match(node_attach_native_free,
                     {0x56,0x8b,0x74,0x24,0x08,0x8b,0x46,0x34,0x85,0xc0}) &&
               match(node_attach_native_actor_kill,
                     {0x53,0x56,0x8b,0x74,0x24,0x0c,0x57,0x8b,0x06,
                      0xf6,0xc4,0x02}) &&
               match(node_attach_native_setpose,
                     {0x8b,0x44,0x24,0x04,0x8b,0x54,0x24,0x08,0x56,0x57}) &&
               match(node_attach_native_setsector,
                     {0x56,0x8b,0x74,0x24,0x08,0x57,0x8b,0x7c,0x24,0x10});
    }

    bool read_node_attachment_identity(uintptr_t thing,uint32_t &signature)
    {
        if(!jkgm::thing_node_valid_address(thing,0xe8) ||
           !gpu_span_readable(reinterpret_cast<void const *>(thing),0xe8))
            return false;
        uint32_t kind=0;
        std::memcpy(&kind,reinterpret_cast<void const *>(thing+0x0c),4);
        std::memcpy(&signature,reinterpret_cast<void const *>(thing+0x74),4);
        return kind>0 && kind<=15 && signature!=0;
    }

    bool native_detach_attached_things_supported()
    {
        static bool const supported=[] {
            if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=
                   0x00400000U ||
               !jkgm::engine_material_debug::matches_tested_executable())
                return false;
            // JKGM 0x4CE820 loads parent->pAttachedThing (+0x68), saves
            // each child's next sibling (+0x6C), then calls 0x4CE660.
            constexpr uint8_t expected[]{
                0x8b,0x44,0x24,0x04,0x8b,0x40,0x68,0x85,0xc0,
                0x74,0x14,0x56,0x8b,0x70,0x6c,0x50,0xe8,
                0x2b,0xfe,0xff,0xff};
            auto const *address=reinterpret_cast<void const *>(
                node_attach_native_detach_children);
            return gpu_span_readable(address,sizeof(expected)) &&
                   std::memcmp(address,expected,sizeof(expected))==0;
        }();
        return supported;
    }

    // The engine inlines destruction in sithThing_Update (0x4CC4E5):
    // neither of our RemoveThing / FreeThing entrypoint detours runs there.
    // Detach parents already marked destroyed before native update can
    // invalidate their type (+0x0C) and signature (+0x74).
    void detach_native_children_from_parent(void *thing,bool remove_own_entry);
    void detach_native_destroyed_children_pre_update();

    // Advance native attachments AFTER Sith's normal Thing update and BEFORE
    // rendering/culling. Keep sector membership, COG position and render pose
    // synchronized, not just a render-only sprite transform.
    void service_native_mat_warm_queue();

    void __cdecl HookedNativeThingUpdate(float seconds,int milliseconds)
    {
        // JK recomputes saber intensity only while extending/retracting.
        // Restore its ORIGINAL value before ticking, or a fully extended
        // saber would compound our multiplier on every frame.
        auto &saber=saber_light_overrides();
        if(!saber.empty()) {
            prepare_saber_light_world();
            for(auto const &entry:saber.snapshot()) {
                uint32_t actual=0;float native=0.0f;
                if(!read_saber_light_native(entry.thing,actual,native) ||
                   actual!=entry.identity) {
                    saber.erase(entry.thing);
                    continue;
                }
                write_saber_light_native(entry.thing,entry.unscaled_intensity);
            }
        }
        bool const previous_tick_state=saber_light_native_update_active;
        saber_light_native_update_active=true;
        detach_native_destroyed_children_pre_update();
        {
            jkgm::native_simulation_profile::scope timer(
                jkgm::native_simulation_profile::stage::thing_update);
            RealNativeThingUpdate(seconds,milliseconds);
        }
        saber_light_native_update_active=previous_tick_state;
        // The alternative native MAT format variant previously crashed at
        // 0x42A546. Its corrected, descriptor-verified loader is experimental
        // and disabled by default until tested in-game.
        if(the_config && the_config->enable_gpu_mat_warmup)
            service_native_mat_warm_queue();
        // Reapply exactly once after native JK's length/fade update, before
        // sithRender builds point lights. Both native and GPU paths agree.
        if(!saber.empty()) {
            prepare_saber_light_world();
            for(auto const &entry:saber.snapshot()) {
                uint32_t actual=0;float native=0.0f;
                if(!read_saber_light_native(entry.thing,actual,native) ||
                   actual!=entry.identity) {
                    saber.erase(entry.thing);
                    continue;
                }
                float adjusted=0.0f;
                if(saber.capture_native(entry.thing,entry.identity,native,
                                        adjusted))
                    write_saber_light_native(entry.thing,adjusted);
            }
        }
        uint32_t world=0;
        if(jkgm::engine_material_debug::read_object(
             jkgm::engine_material_debug::current_world_global,world))
            jkgm::get_node_attachment_registry().prepare_world(world);
        auto records=jkgm::get_node_attachment_registry().snapshot();
        // Parent node attachments must advance before their children.
        std::unordered_set<uintptr_t> completed;
        for(size_t pass=0;pass<records.size();++pass) {
            bool advanced=false;
            for(auto const &rec:records) {
                if(completed.count(rec.child))continue;
                bool awaiting_parent=false;
                for(auto const &p:records)
                    if(p.child==rec.parent && !completed.count(p.child)) {
                        awaiting_parent=true;break;
                    }
                if(awaiting_parent)continue;
                advanced=true;
                completed.insert(rec.child);
                uint32_t child_sig=0,parent_sig=0;
                if(!read_node_attachment_identity(rec.child,child_sig) ||
                   child_sig!=rec.child_signature) {
                    // Child slot was freed or recycled; its native attachment
                    // cannot be repaired through this stale sidecar.
                    jkgm::get_node_attachment_registry().erase(rec.child);
                    continue;
                }
                if(!read_node_attachment_identity(rec.parent,parent_sig) ||
                   parent_sig!=rec.parent_signature) {
                    // A Thing can be destroyed later in the same native tick,
                    // bypassing our pre-update scan and direct remove hooks.
                    // The old parent is no longer safe to pass to native
                    // DetachThing; clear only this still-live node child's
                    // native attachment payload instead of silently erasing
                    // its registry entry and leaving flags 0x8C behind.
                    uint32_t kind=0,live_parent_signature=0;
                    bool const parent_readable=
                        gpu_span_readable(
                            reinterpret_cast<void const *>(rec.parent),0x78U);
                    if(parent_readable) {
                        std::memcpy(&kind,reinterpret_cast<void const *>(
                            rec.parent+0x0c),4);
                        std::memcpy(&live_parent_signature,
                            reinterpret_cast<void const *>(rec.parent+0x74),4);
                    }
                    if(!parent_readable || kind==0 ||
                       live_parent_signature==0) {
                        uint32_t flags=0,linked=0;
                        std::memcpy(&flags,reinterpret_cast<void const *>(
                            rec.child+0x34),4);
                        std::memcpy(&linked,reinterpret_cast<void const *>(
                            rec.child+0x58),4);
                        if(jkgm::native_orphan_node_link_matches(
                            flags,linked,rec.parent)) {
                            std::memset(reinterpret_cast<void *>(
                                rec.child+0x34),0,0x28U);
                            std::memset(reinterpret_cast<void *>(
                                rec.child+0x6c),0,0x08U);
                            LOG_WARNING("ThingNode: repaired orphan node "
                                        "attachment after inline parent removal");
                        }
                    }
                    jkgm::get_node_attachment_registry().erase(rec.child);
                    continue;
                }
                auto const *child=reinterpret_cast<uint8_t const *>(rec.child);
                auto const *parent=reinterpret_cast<uint8_t const *>(rec.parent);
                uint32_t native_flags=0,parent_ptr=0;
                std::memcpy(&native_flags,child+0x34,4);
                std::memcpy(&parent_ptr,child+0x58,4);
                if((native_flags & (jkgm::native_attach_thing |
                                     jkgm::native_attach_node)) !=
                   (jkgm::native_attach_thing |
                    jkgm::native_attach_node) ||
                   parent_ptr!=rec.parent) {
                    // Vanilla DetachThing, destruction or reattachment won.
                    jkgm::get_node_attachment_registry().erase(rec.child);
                    continue;
                }
                jkgm::thing_node_pose node_pose{},out{};
                if(!get_cog_thing_node_pose(
                       reinterpret_cast<void *>(rec.parent),rec.node,node_pose))
                    continue;
                if(!jkgm::compute_node_attachment_pose(rec,node_pose,out))
                    continue;
                float pose[12]={
                    out.right[0],out.right[1],out.right[2],
                    out.look[0],out.look[1],out.look[2],
                    out.up[0],out.up[1],out.up[2],0,0,0
                };
                auto const setpose=reinterpret_cast<native_thing_setpose_fn>(
                    node_attach_native_setpose);
                setpose(reinterpret_cast<void *>(rec.child),
                        out.origin.data(),pose);
                uint32_t child_sector=0,parent_sector=0;
                std::memcpy(&child_sector,child+0x5c,4);
                std::memcpy(&parent_sector,parent+0x5c,4);
                if(parent_sector && parent_sector!=child_sector) {
                    auto const setsector=reinterpret_cast<native_thing_setsector_fn>(
                        node_attach_native_setsector);
                    setsector(reinterpret_cast<void *>(rec.child),
                              reinterpret_cast<void *>(uintptr_t(parent_sector)),
                              0);
                }
            }
            if(!advanced)break; // defensive against impossible cycle
        }
    }

    // Sith's removal path detaches the dying Thing from its own parent,
    // but does not detach its children. Do that before freeing the parent:
    // native DetachThing clears flags (including NOMOVE/NODE), parent links,
    // and intrusive child-list pointers while both Thing slots are valid.
    void detach_native_node_children_for_parent(
        void *thing,bool remove_own_entry=true)
    {
        uintptr_t const dying=reinterpret_cast<uintptr_t>(thing);
        auto children=jkgm::get_node_attachment_registry().take_related(
            dying,remove_own_entry);
        if(children.empty())return;
        uint32_t dying_signature=0;
        if(!read_node_attachment_identity(dying,dying_signature))return;
        for(auto const &rec:children) {
            if(rec.parent_signature!=dying_signature)continue;
            uint32_t child_signature=0;
            if(!read_node_attachment_identity(rec.child,child_signature) ||
               child_signature!=rec.child_signature)continue;
            uint32_t flags=0,attached=0;
            std::memcpy(&flags,reinterpret_cast<void const *>(rec.child+0x34),4);
            std::memcpy(&attached,reinterpret_cast<void const *>(rec.child+0x58),4);
            if((flags & (jkgm::native_attach_thing |
                          jkgm::native_attach_node)) !=
                          (jkgm::native_attach_thing |
                           jkgm::native_attach_node) ||
               attached!=dying)continue; // vanilla DetachThing or reattach won
            RealNativeThingDetach(reinterpret_cast<void *>(rec.child));
        }
    }

    // Use the complete native child list before consulting the node
    // registry. This covers ordinary Thing/Thing-face attachments too.
    // Native DetachAttachedThings invokes DetachThing, whose detour erases
    // the node records; registry-only detachment remains a fallback for
    // mismatched or missing native child-list links.
    void detach_native_children_from_parent(
        void *thing,bool remove_own_entry)
    {
        uintptr_t const parent=reinterpret_cast<uintptr_t>(thing);
        uint32_t signature=0;
        if(!read_node_attachment_identity(parent,signature))return;
        uint32_t head=0;
        std::memcpy(&head,reinterpret_cast<void const *>(parent+0x68),4);
        if(head && native_detach_attached_things_supported() &&
           gpu_span_readable(reinterpret_cast<void const *>(
               uintptr_t(head)),0x5cU)) {
            uint32_t flags=0,attached=0;
            std::memcpy(&flags,reinterpret_cast<void const *>(
                uintptr_t(head)+0x34),4);
            std::memcpy(&attached,reinterpret_cast<void const *>(
                uintptr_t(head)+0x58),4);
            if(jkgm::native_attach_has_thing_parent(flags) &&
               attached==parent) {
                auto const detach_children=reinterpret_cast<
                    native_thing_detach_fn>(
                        node_attach_native_detach_children);
                detach_children(thing);
            }
        }
        detach_native_node_children_for_parent(thing,remove_own_entry);
    }

    void detach_native_destroyed_children_pre_update()
    {
        uint32_t world=0,things=0;
        int32_t highest=-1,capacity=0;
        if(!jkgm::engine_material_debug::read_object(
                 jkgm::engine_material_debug::current_world_global,world) ||
           world<0x10000U ||
           !jkgm::engine_material_debug::read_object(
                 uintptr_t(world)+0xc0U,highest) ||
           !jkgm::engine_material_debug::read_object(
                 uintptr_t(world)+0xbcU,capacity) ||
           !jkgm::engine_material_debug::read_object(
                 uintptr_t(world)+0xc4U,things) ||
           highest<0 || capacity<=0 || highest>=capacity ||
           capacity>16384 || things<0x10000U)return;
        constexpr uintptr_t stride=0x2b0U;
        uintptr_t const base=uintptr_t(things);
        uintptr_t const last=base+uintptr_t(highest)*stride;
        if(last<base ||
           !gpu_span_readable(reinterpret_cast<void const *>(base),0x74U) ||
           !gpu_span_readable(reinterpret_cast<void const *>(last),0x74U))
            return;
        jkgm::get_node_attachment_registry().prepare_world(world);
        for(int32_t i=0;i<=highest;++i) {
            uintptr_t const parent=base+uintptr_t(i)*stride;
            uint32_t flags=0,kind=0;
            std::memcpy(&flags,reinterpret_cast<void const *>(parent),4);
            std::memcpy(&kind,reinterpret_cast<void const *>(parent+0x0c),4);
            if(!jkgm::native_thing_requires_child_detach(kind,flags))continue;
            detach_native_children_from_parent(
                reinterpret_cast<void *>(parent),true);
        }
    }

    // The normal ground-actor death path does not free the Thing yet:
    // it schedules corpse conversion one second later. Detach now, after
    // the killed COG was delivered and native KillActor accepted the death.
    void __cdecl HookedNativeActorKill(void *actor,void *attacker,int damage_type)
    {
        uintptr_t const ptr=reinterpret_cast<uintptr_t>(actor);
        uint32_t original_signature=0;
        bool const had_identity=read_node_attachment_identity(
            ptr,original_signature);
        RealNativeActorKill(actor,attacker,damage_type);
        if(!had_identity)return;
        uint32_t current_signature=0;
        if(!read_node_attachment_identity(ptr,current_signature) ||
           current_signature!=original_signature ||
           !gpu_span_readable(actor,0x138U))return;
        uint32_t kind=0;
        float health=0.0f;
        std::memcpy(&kind,reinterpret_cast<void const *>(ptr+0x0c),4);
        std::memcpy(&health,reinterpret_cast<void const *>(ptr+0x134),4);
        if(!jkgm::native_actor_death_confirmed(kind,health))return;
        // Unlike Thing removal, killing an actor does not yet destroy its
        // own native attachment to a different parent.
        detach_native_children_from_parent(actor,false);
    }

    void __cdecl HookedNativeThingRemove(void *thing)
    {
        detach_native_children_from_parent(thing,true);
        RealNativeThingRemove(thing);
    }

    void __cdecl HookedNativeThingFree(void *thing)
    {
        detach_native_children_from_parent(thing,true);
        RealNativeThingFree(thing);
    }

    void __cdecl HookedNativeThingDetach(void *child)
    {
        jkgm::get_node_attachment_registry().erase(
            reinterpret_cast<uintptr_t>(child));
        RealNativeThingDetach(child);
    }

    bool attach_native_node_attachment_hooks()
    {
        if(!node_attach_native_signatures_match() ||
           !gpu_span_readable(
             reinterpret_cast<void const *>(jkgm::jkgm_node_matrix_address),
             jkgm::jkgm_node_matrix_prologue.size())) {
            LOG_WARNING("ThingNode attachment hooks unavailable: native signature mismatch");
            return false;
        }
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        LONG const a=DetourAttach(&(PVOID&)RealNativeThingUpdate,
                                  HookedNativeThingUpdate);
        LONG const b=a==NO_ERROR ?
            DetourAttach(&(PVOID&)RealNativeThingDetach,
                         HookedNativeThingDetach):a;
        LONG const c=b==NO_ERROR ?
            DetourAttach(&(PVOID&)RealNativeThingRemove,
                         HookedNativeThingRemove):b;
        LONG const d=c==NO_ERROR ?
            DetourAttach(&(PVOID&)RealNativeThingFree,
                         HookedNativeThingFree):c;
        LONG const e=d==NO_ERROR ?
            DetourAttach(&(PVOID&)RealNativeActorKill,
                         HookedNativeActorKill):d;
        if(e!=NO_ERROR) {
            DetourTransactionAbort();
            LOG_WARNING("ThingNode attachment Detours failed: ",e);
            return false;
        }
        LONG const committed=DetourTransactionCommit();
        if(committed!=NO_ERROR) {
            LOG_WARNING("ThingNode attachment transaction failed: ",committed);
            return false;
        }
        LOG_INFO("Native ThingNode attachment hooks installed");
        return true;
    }
    void detach_native_node_attachment_hooks()
    {
        // No sidecar state must survive DLL teardown or a new game session.
        saber_light_overrides().clear();
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourDetach(&(PVOID&)RealNativeActorKill,HookedNativeActorKill);
        DetourDetach(&(PVOID&)RealNativeThingFree,HookedNativeThingFree);
        DetourDetach(&(PVOID&)RealNativeThingRemove,HookedNativeThingRemove);
        DetourDetach(&(PVOID&)RealNativeThingDetach,HookedNativeThingDetach);
        DetourDetach(&(PVOID&)RealNativeThingUpdate,HookedNativeThingUpdate);
        DetourTransactionCommit();
    }

    // AttachThingToThingNode(child,parent,node,localOffset).
    // Always follows both position and orientation. Native attach flags hold
    // THING | NOMOVE | NODE, so built-in GetThingAttachFlags() sees 0x80.
    // Normal DetachThing() removes the node bit and sidecar.
    void __cdecl cog_attach_thing_to_thing_node(void *ctx)
    {
        float xyz[3]{};
        cog_pop_vector(ctx,xyz);
        int const node=cog_pop_int(ctx);
        void *parent=cog_pop_thing(ctx);
        void *child=cog_pop_thing(ctx);
        if(!native_node_attachment_hooks_active)return;
        jkgm::node_attachment a{};
        a.child=reinterpret_cast<uintptr_t>(child);
        a.parent=reinterpret_cast<uintptr_t>(parent);
        a.node=node;
        a.offset={{xyz[0],xyz[1],xyz[2]}};
        if(!read_node_attachment_identity(a.child,a.child_signature) ||
           !read_node_attachment_identity(a.parent,a.parent_signature) ||
           !jkgm::node_attachment_valid(a))return;
        jkgm::gpu_3do_matrix34 matrix{};
        if(!get_cog_thing_node_matrix(parent,node,matrix))return;
        // A parent may already have a *native* attachment (not in our
        // registry). Reject cycles through those as well: JK's intrusive
        // pAttachedThing lists cannot represent cyclic parent chains.
        uintptr_t walker=a.parent;
        for(unsigned depth=0;depth<128U;++depth) {
            if(walker==a.child)return;
            if(!jkgm::thing_node_valid_address(walker,0x5c) ||
               !gpu_span_readable(
                   reinterpret_cast<void const *>(walker),0x5c))return;
            uint32_t native_flags=0,native_parent=0;
            std::memcpy(&native_flags,
                reinterpret_cast<void const *>(walker+0x34),4);
            if((native_flags & 0x6U)==0U)break;
            std::memcpy(&native_parent,
                reinterpret_cast<void const *>(walker+0x58),4);
            if(!native_parent)return;
            walker=uintptr_t(native_parent);
            if(depth==127U)return;
        }
        uint32_t world=0;
        if(jkgm::engine_material_debug::read_object(
             jkgm::engine_material_debug::current_world_global,world))
            jkgm::get_node_attachment_registry().prepare_world(world);
        auto &registry=jkgm::get_node_attachment_registry();
        // Check cycles before invoking native attachment, which may detach
        // an existing parent and thus erase an old entry via the hook.
        if(!registry.set(a)) {
            LOG_WARNING("AttachThingToThingNode rejected: invalid node/offset/cycle");
            return;
        }
        auto const native_attach=reinterpret_cast<native_thing_attach_fn>(
            node_attach_native_attach);
        native_attach(child,parent);
        // Native reattachment may invoke DetachThing and erase the sidecar.
        registry.set(a);
        uint32_t current=0,linked=0;
        std::memcpy(&current,static_cast<uint8_t const *>(child)+0x34,4);
        std::memcpy(&linked,static_cast<uint8_t const *>(child)+0x58,4);
        if((current & jkgm::native_attach_thing)==0 ||
           linked!=a.parent) {
            registry.erase(a.child);
            LOG_WARNING("AttachThingToThingNode: native parent link failed");
            return;
        }
        current |= jkgm::native_attach_no_move |
                   jkgm::native_attach_node;
        std::memcpy(static_cast<uint8_t *>(child)+0x34,&current,4);
        LOG_INFO("AttachThingToThingNode: node=",node,
                 " child=",a.child," attachFlags=",current);
    }

    // DetachAttachedThings(parent): detach all direct native children,
    // including ordinary Thing, Thing-face, and animated-node attachments.
    // The native loop calls DetachThing for each child; our DetachThing detour
    // erases node sidecars and native JK clears NOMOVE and parent pointers.
    void __cdecl cog_detach_attached_things(void *ctx)
    {
        void *parent=cog_pop_thing(ctx);
        uint32_t parent_signature=0;
        if(!native_detach_attached_things_supported() ||
           !read_node_attachment_identity(
               reinterpret_cast<uintptr_t>(parent),parent_signature))
            return;
        auto const native_detach_children=
            reinterpret_cast<native_thing_detach_fn>(
                node_attach_native_detach_children);
        native_detach_children(parent);
    }

    // Returns the REAL attached face normal, not the transient sphere-
    // collision response normal. World/Thing-face attachments are already
    // tracked by JK even when experimental collide=2 is disabled.
    void __cdecl cog_get_thing_attach_normal(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        jkgm::thing_node_vector normal{};
        auto const read=[](uintptr_t address,void *dst,size_t length) {
            if(!jkgm::thing_node_valid_address(address,length) ||
               !gpu_span_readable(reinterpret_cast<void const *>(address),length))
                return false;
            std::memcpy(dst,reinterpret_cast<void const *>(address),length);
            return true;
        };
        if(thing)jkgm::read_thing_attachment_normal(
            read,reinterpret_cast<uintptr_t>(thing),normal);
        cog_push_vector(ctx,normal.data());
    }

    enum class cog_thing_node_channel {position,right,look,up};
    void get_cog_thing_node_vector(void *ctx,cog_thing_node_channel channel)
    {
        int const node=cog_pop_int(ctx);
        void *thing=cog_pop_thing(ctx);
        float result[3]{};
        jkgm::thing_node_pose pose{};
        if(get_cog_thing_node_pose(thing,node,pose)) {
            auto const &v=channel==cog_thing_node_channel::position ? pose.origin:
                          channel==cog_thing_node_channel::right ? pose.right:
                          channel==cog_thing_node_channel::look ? pose.look:
                                                                pose.up;
            for(int i=0;i<3;++i)result[i]=v[i];
        }
        cog_push_vector(ctx,result);
    }
    void __cdecl cog_get_thing_node_pos(void *ctx) {
        get_cog_thing_node_vector(ctx,cog_thing_node_channel::position);
    }
    // The node index is the second argument, and COG arguments pop in
    // reverse order. Always use the live animated rdModel3 world matrix.
    void cog_thing_node_position_transform(void *ctx,bool to_world)
    {
        float input[3]{};
        cog_pop_vector(ctx,input);
        int const node=cog_pop_int(ctx);
        void *thing=cog_pop_thing(ctx);
        jkgm::thing_node_vector output{};
        jkgm::gpu_3do_matrix34 matrix{};
        if(get_cog_thing_node_matrix(thing,node,matrix)) {
            jkgm::thing_node_vector const point{{
                input[0],input[1],input[2]}};
            if(to_world)
                jkgm::get_thing_node_offset_pos(matrix,point,output);
            else
                jkgm::get_thing_node_pos_offset(matrix,point,output);
        }
        cog_push_vector(ctx,output.data()); // zero on invalid node/Thing
    }
    // GetThingNodeOffsetPos(thing,node,localRLU) -> absolute world XYZ.
    void __cdecl cog_get_thing_node_offset_pos(void *ctx)
    {cog_thing_node_position_transform(ctx,true);}
    // GetThingNodePosOffset(thing,node,worldXYZ) -> node-local RLU.
    void __cdecl cog_get_thing_node_pos_offset(void *ctx)
    {cog_thing_node_position_transform(ctx,false);}
    void __cdecl cog_get_thing_node_rvec(void *ctx) {
        get_cog_thing_node_vector(ctx,cog_thing_node_channel::right);
    }
    void __cdecl cog_get_thing_node_lvec(void *ctx) {
        get_cog_thing_node_vector(ctx,cog_thing_node_channel::look);
    }
    void __cdecl cog_get_thing_node_uvec(void *ctx) {
        get_cog_thing_node_vector(ctx,cog_thing_node_channel::up);
    }
    void __cdecl cog_get_thing_node_pyr(void *ctx)
    {
        int const node=cog_pop_int(ctx);
        void *thing=cog_pop_thing(ctx);
        float pyr[3]{};
        auto const safe_read=[](uintptr_t address,void *out,size_t count)->bool {
            if(!jkgm::thing_node_valid_address(address,count) ||
               !gpu_span_readable(reinterpret_cast<void const *>(address),count))
                return false;
            std::memcpy(out,reinterpret_cast<void const *>(address),count);
            return true;
        };
        static bool const angles_supported=
            jkgm::validate_native_thing_node_angles(safe_read);
        jkgm::gpu_3do_matrix34 matrix{};
        if(angles_supported && get_cog_thing_node_matrix(thing,node,matrix)) {
            jkgm_extract_node_angles(matrix.data(),pyr);
            for(float v:pyr) {
                if(!std::isfinite(v)) {
                    pyr[0]=pyr[1]=pyr[2]=0.0f;
                    break;
                }
            }
        }
        cog_push_vector(ctx,pyr);
    }

    bool sprite_cog_thing_identity(void const *thing,uint32_t &signature);

    // Independently animate roll around the SPR's camera-facing plane normal.
    void __cdecl cog_set_sprite_roll(void *ctx)
    {
        float const seconds=cog_pop_float(ctx);
        float const degrees=cog_pop_float(ctx);
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        if(!sprite_cog_thing_identity(thing,signature)) return;
        if(!sprite_instances.set_roll(thing,signature,degrees,jkgm::game_clock_ms(),seconds))
            LOG_WARNING("SetSpriteRoll: invalid angle or transition");
    }

    void __cdecl cog_get_sprite_roll(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        float roll=0.0f;
        if(sprite_cog_thing_identity(thing,signature))
            roll=sprite_instances.sample_roll(thing,signature,jkgm::game_clock_ms());
        cog_push_float(ctx,roll);
    }

    // SetSpriteInfo(thing, vector(width multiplier, height multiplier, opacity),
    //               transition_seconds). A Thing's rdThing is embedded at +0xc4
    // in the validated JK23 SithThing layout, and type 4 means rdSprite.
    // Never alter a shared rdSprite's dimensions or material.
    bool sprite_cog_thing_identity(void const *thing,uint32_t &signature)
    {
        if(!thing || !gpu_span_readable(thing,0xc8)) return false;
        auto const *p=static_cast<uint8_t const *>(thing);
        uint32_t sith_type=0,rd_type=0;
        std::memcpy(&sith_type,p+0x0c,4);
        std::memcpy(&rd_type,p+0xc4,4);
        if(sith_type==0 || rd_type!=4) return false;
        std::memcpy(&signature,p+0x74,4);
        return true;
    }

    // SetParticleVariation(thing, minSizeScale, maxSizeScale,
    //                      minRollDegrees, maxRollDegrees)
    // Samples are attached to native array slots, not render traversal order.
    void __cdecl cog_set_particle_variation(void *ctx)
    {
        float const max_roll=cog_pop_float(ctx);
        float const min_roll=cog_pop_float(ctx);
        float const max_size=cog_pop_float(ctx);
        float const min_size=cog_pop_float(ctx);
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        if(!particle_thing_identity(thing,signature))return;
        if(!particle_variations.set(reinterpret_cast<uintptr_t>(thing),signature,
                {min_size,max_size,min_roll,max_roll}))
            LOG_WARNING("SetParticleVariation: invalid size/roll range or registry full");
    }

    void __cdecl cog_set_sprite_info(void *ctx)
    {
        float const seconds=cog_pop_float(ctx);
        float xyz[3]{};
        cog_pop_vector(ctx,xyz);
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        if(!sprite_cog_thing_identity(thing,signature)) return;
        jkgm::sprite_instance_info const info{xyz[0],xyz[1],xyz[2]};
        if(!sprite_instances.set(thing,signature,info,jkgm::game_clock_ms(),seconds))
            LOG_WARNING("SetSpriteInfo: invalid width, height, opacity or duration");
    }

    // GetSpriteInfo(thing): current independently interpolated width, height,
    // and opacity (defaults to 1,1,1 when no override is active).
    void __cdecl cog_get_sprite_info(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        jkgm::sprite_instance_info info{};
        if(sprite_cog_thing_identity(thing,signature))
            info=sprite_instances.sample(thing,signature,jkgm::game_clock_ms());
        float const values[]={info.width,info.height,info.opacity};
        cog_push_vector(ctx,values);
    }

    // SetThingOpacity(thing, opacity, dither, fadeTime). Per-Thing state;
    // 3DOs retain their dither choice, generated particles use normal alpha
    // multiplied by their authored lifetime opacity curve.
    void __cdecl cog_set_thing_opacity(void *ctx)
    {
        float const seconds=cog_pop_float(ctx);
        float const dither=cog_pop_float(ctx);
        float const opacity=cog_pop_float(ctx);
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        if(!std::isfinite(dither) || !thing ||
           !gpu_span_readable(thing,0xc8U))return;
        auto const *p=static_cast<uint8_t const *>(thing);
        uint32_t type=0,rd_type=0;
        std::memcpy(&type,p+0x0cU,4U);
        std::memcpy(&rd_type,p+0xc4U,4U);
        if(!jkgm::thing_opacity_supported_type(type,rd_type))return;
        std::memcpy(&signature,p+0x74U,4U);
        if(!thing_opacity_instances.set(thing,signature,opacity,
                                       rd_type==1U && dither>=1.0f,
                                       jkgm::game_clock_ms(),seconds))
            LOG_WARNING("SetThingOpacity: invalid opacity or duration");
    }
    // Returns the currently interpolated alpha, not the pending target.
    void __cdecl cog_get_thing_opacity(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        cog_push_float(ctx,sample_thing_opacity(thing).opacity);
    }

    // Renderer-only Thing and process-wide LOD multipliers.
    bool lod_bias_cog_identity(void *thing,uint32_t &signature) {
        if(!thing || !gpu_span_readable(thing,0x78U))return false;
        uint32_t type=0;
        std::memcpy(&type,static_cast<uint8_t const *>(thing)+0x0cU,4U);
        signature=light_rgb_thing_signature(thing);
        return type>=1U && type<=11U;
    }
    void __cdecl cog_set_thing_lod_bias(void *ctx) {
        float const bias=cog_pop_float(ctx);
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        if(!lod_bias_cog_identity(thing,signature))return;
        uint32_t world=0;
        jkgm::engine_material_debug::read_object(
            jkgm::engine_material_debug::current_world_global,world);
        auto &registry=jkgm::get_thing_lod_bias_registry();
        registry.prepare_world(world);
        if(!registry.set(reinterpret_cast<uintptr_t>(thing),signature,bias))
            LOG_WARNING("SetThingLODBias rejected: expected finite nonnegative float");
    }
    void __cdecl cog_get_thing_lod_bias(void *ctx) {
        void *thing=cog_pop_thing(ctx);
        uint32_t signature=0;
        float bias=1.0f;
        if(lod_bias_cog_identity(thing,signature))
            jkgm::get_thing_lod_bias_registry().get(
                reinterpret_cast<uintptr_t>(thing),signature,bias);
        cog_push_float(ctx,bias);
    }
    void __cdecl cog_set_global_lod_bias(void *ctx) {
        if(!jkgm::set_global_lod_bias(cog_pop_float(ctx)))
            LOG_WARNING("SetGlobalLODBias rejected: expected finite nonnegative float");
    }
    void __cdecl cog_get_global_lod_bias(void *ctx) {
        cog_push_float(ctx,jkgm::get_global_lod_bias());
    }

    // COG literal strings are symbol references to type-4 values. Use the
    // same verified stack/symbol layout as native_cog_vm_fast; do not guess
    // the address of the executable's PopString helper.
    std::string cog_pop_lut_name(void* ctx)
    {
        using namespace jkgm::engine_material_debug;
        if(!matches_tested_executable()||!ctx)return {};
        uintptr_t base=reinterpret_cast<uintptr_t>(ctx);
        uint32_t depth=0;
        if(!read_object(base+0x498U,depth)||depth<1||depth>64)return {};
        jkgm::cog_vm_fast::value value{};
        if(!read_object(base+0x98U+size_t(depth-1)*16U,value))return {};
        --depth;
        std::memcpy(reinterpret_cast<void*>(base+0x498U),&depth,4);
        if(value.type==1U) {
            uint32_t id=value.bits,table=0,records=0,count=0;
            if(id>=256U){id-=256U;if(!read_object(0x008b5368U,table))return {};}
            else if(!read_object(base+0x94U,table))return {};
            if(!table||!read_object(uintptr_t(table)+8U,count)||id>=count||
               !read_object(uintptr_t(table),records)||!records||id>65535U||
               !read_object(uintptr_t(records)+size_t(id)*28U+4U,value))return {};
        }
        if(value.type!=4U||!value.bits)return {};
        std::string name;
        for(unsigned i=0;i<64;++i){
            char ch=0;if(!read_object(uintptr_t(value.bits)+i,ch))return {};
            if(!ch)return name;
            name+=ch;
        }
        return {};
    }
    void queue_color_lut(jkgm::color_lut_command c)
    {
        uint32_t world=0;
        if(!jkgm::engine_material_debug::matches_tested_executable()||
           !jkgm::engine_material_debug::read_object(jkgm::engine_material_debug::current_world_global,world)||
           !jkgm::get_color_lut_controls().request(world,std::move(c)))
            LOG_WARNING("Color LUT command rejected: invalid name, fade, strength or world");
    }
    void __cdecl cog_set_color_lut(void* ctx){
        float fade=cog_pop_float(ctx);
        queue_color_lut({jkgm::color_lut_command_kind::select,cog_pop_lut_name(ctx),1.f,fade});
    }
    void __cdecl cog_clear_color_lut(void* ctx){
        queue_color_lut({jkgm::color_lut_command_kind::clear,{},1.f,cog_pop_float(ctx)});
    }
    void __cdecl cog_reset_color_lut(void* ctx){
        queue_color_lut({jkgm::color_lut_command_kind::reset,{},1.f,cog_pop_float(ctx)});
    }
    void __cdecl cog_set_color_lut_strength(void* ctx){
        float fade=cog_pop_float(ctx),strength=cog_pop_float(ctx);
        queue_color_lut({jkgm::color_lut_command_kind::strength,{},strength,fade});
    }
    // SetRenderDistance(flex distance), in JKU; zero disables the cap.
    void __cdecl cog_set_render_distance(void *ctx)
    {
        if(!jkgm::set_render_distance(cog_pop_float(ctx)))
            LOG_WARNING("SetRenderDistance: nonfinite distance");
    }
    void __cdecl cog_get_render_distance(void *ctx)
    {
        cog_push_float(ctx,jkgm::get_render_distance());
    }

    // SetFogColor(vector rgb, float fadeTime)
    //   rgb components 0.0 - 1.0, e.g. '0.45 0.50 0.58'
    //   fadeTime in seconds; 0.0 changes the color immediately
    void __cdecl cog_set_fog_color(void *ctx)
    {
        float const fade_time = cog_pop_float(ctx); // last argument comes off first
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        cog_pop_vector(ctx, rgb);

        jkgm::get_fog_settings().color.fade_to({clamp_float(rgb[0], 0.0f, 1.0f),
                                                clamp_float(rgb[1], 0.0f, 1.0f),
                                                clamp_float(rgb[2], 0.0f, 1.0f)},
                                               fade_time);
    }

    // vector GetFogColor()    the color showing right now (partway through a fade, if fading)
    void __cdecl cog_get_fog_color(void *ctx)
    {
        auto const rgb = jkgm::get_fog_settings().color.value();
        cog_push_vector(ctx, rgb.data());
    }

    // SetFogInfo(vector info, float fadeTime)
    //   info = 'start end opacity': start distance, end distance, opacity 0.0 - 1.0
    //   fadeTime in seconds; 0.0 changes the values immediately
    void __cdecl cog_set_fog_info(void *ctx)
    {
        float const fade_time = cog_pop_float(ctx);
        float info[3] = {0.0f, 0.0f, 0.0f};
        cog_pop_vector(ctx, info);

        float const start = info[0] < 0.0f ? 0.0f : info[0];
        float const end = info[1] < start + 0.001f ? start + 0.001f : info[1];
        float const opacity = clamp_float(info[2], 0.0f, 1.0f);

        jkgm::get_fog_settings().info.fade_to({start, end, opacity}, fade_time);
    }

    // vector GetFogInfo()    'start end opacity' showing right now
    void __cdecl cog_get_fog_info(void *ctx)
    {
        auto const info = jkgm::get_fog_settings().info.value();
        cog_push_vector(ctx, info.data());
    }

    // ResetFog()    back to the defaults in fog.hpp (fog disabled), immediately
    void __cdecl cog_reset_fog(void * /*ctx*/)
    {
        jkgm::get_fog_settings() = jkgm::fog_settings();
    }

    // SetSunInfo(vector direction, vector color, float intensity, float animTime)
    // Direction points TOWARD the sun in world space; color is normalized RGB.
    void __cdecl cog_set_sun_info(void *ctx)
    {
        float const duration = cog_pop_float(ctx);
        float const intensity = cog_pop_float(ctx);
        float rgb[3] = {1.0f, 1.0f, 1.0f};
        float dir[3] = {0.0f, 0.0f, 1.0f};
        cog_pop_vector(ctx, rgb);
        cog_pop_vector(ctx, dir);

        if(!std::isfinite(intensity) || !std::isfinite(rgb[0]) ||
           !std::isfinite(rgb[1]) || !std::isfinite(rgb[2]) ||
           !std::isfinite(dir[0]) || !std::isfinite(dir[1]) ||
           !std::isfinite(dir[2])) {
            LOG_WARNING("SetSunInfo received non-finite arguments");
            return;
        }
        float const sq = dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2];
        if(!(sq > 1.0e-10f) || !std::isfinite(sq)) {
            LOG_WARNING("SetSunInfo requires a nonzero finite direction");
            return;
        }

        auto const unit = jkgm::normalized_sun_direction({dir[0],dir[1],dir[2]});
        auto const now = jkgm::game_clock_now();
        float const time = std::isfinite(duration) ? std::max(duration, 0.0f) : 0.0f;
        auto &sun = jkgm::get_sun_settings();
        sun.direction.fade_to(unit, time, now);
        sun.color.fade_to({clamp_float(rgb[0], 0.0f, 1.0f),
                           clamp_float(rgb[1], 0.0f, 1.0f),
                           clamp_float(rgb[2], 0.0f, 1.0f)}, time, now);
        sun.intensity.fade_to({clamp_float(intensity, 0.0f, 16.0f)}, time, now);
    }

    void __cdecl cog_get_sun_direction(void *ctx)
    {
        auto const dir = jkgm::normalized_sun_direction(
            jkgm::get_sun_settings().direction.value());
        cog_push_vector(ctx, dir.data());
    }
    void __cdecl cog_get_sun_color(void *ctx)
    {
        auto const rgb = jkgm::get_sun_settings().color.value();
        cog_push_vector(ctx, rgb.data());
    }
    void __cdecl cog_get_sun_intensity(void *ctx)
    {
        cog_push_float(ctx, jkgm::get_sun_settings().intensity.value()[0]);
    }
    void __cdecl cog_reset_sun(void * /*ctx*/)
    {
        jkgm::get_sun_settings() = jkgm::sun_settings();
    }

    // SetFilmGrain(vector params, float fadeTime)
    //   params = 'amount size rate'
    //     amount: 0.0 - 1.0, 0 turns grain off (0.05 - 0.15 is a typical range)
    //     size:   grain size in screen pixels, 1.0 or more
    //     rate:   grain pattern changes per second, 0 freezes it (24 looks filmic)
    //   fadeTime in seconds; 0.0 changes the values immediately
    void __cdecl cog_set_film_grain(void *ctx)
    {
        float const fade_time = cog_pop_float(ctx);
        float params[3] = {0.0f, 1.0f, 24.0f};
        cog_pop_vector(ctx, params);

        jkgm::get_film_grain_settings().params.fade_to(
            {clamp_float(params[0], 0.0f, 1.0f),
             params[1] < 1.0f ? 1.0f : params[1],
             params[2] < 0.0f ? 0.0f : params[2]},
            fade_time);
    }

    // vector GetFilmGrain()    'amount size rate' showing right now
    void __cdecl cog_get_film_grain(void *ctx)
    {
        auto const params = jkgm::get_film_grain_settings().params.value();
        cog_push_vector(ctx, params.data());
    }

    // ResetFilmGrain()    grain off, immediately
    void __cdecl cog_reset_film_grain(void * /*ctx*/)
    {
        jkgm::get_film_grain_settings() = jkgm::film_grain_settings();
    }

    // SetRGBSplit(float factor, float fadeTime)
    //   factor: RGB channel separation in screen pixels at the corners (0..32).
    //   Red/blue shift in opposite radial directions; green stays centered.
    //   fadeTime: seconds; 0.0 is immediate.
    void __cdecl cog_set_rgb_split(void *ctx)
    {
        float const fade_time=cog_pop_float(ctx);
        float const factor=cog_pop_float(ctx);
        jkgm::get_rgb_split_settings().pixels.fade_to(
            {std::isfinite(factor)?clamp_float(factor,0.0f,32.0f):0.0f},
            fade_time);
    }

    // float GetRGBSplit(): current effective separation, including fades.
    void __cdecl cog_get_rgb_split(void *ctx)
    {
        cog_push_float(ctx,jkgm::get_rgb_split_settings().pixels.value()[0]);
    }

    // ResetRGBSplit(): turn off chromatic aberration immediately.
    void __cdecl cog_reset_rgb_split(void * /*ctx*/)
    {
        jkgm::get_rgb_split_settings()=jkgm::rgb_split_settings();
    }

    // SetVignette(vector rgb, float strength, float fadeTime)
    //   rgb:      color the screen edges are pulled towards, 0.0 - 1.0 each
    //             ('0 0 0' is the classic dark vignette, '1 0 0' a red damage flash)
    //   strength: 0.0 - 2.0; 0 = off, 1 = classic vignette, between 1 and 2 it closes in like an
    //             iris until the whole screen is the vignette color at 2
    //   fadeTime: seconds; 0.0 changes the values immediately
    void __cdecl cog_set_vignette(void *ctx)
    {
        // Arguments come off in reverse order: fadeTime, strength, then rgb.
        float const fade_time = cog_pop_float(ctx);
        float const strength = clamp_float(cog_pop_float(ctx), 0.0f, 2.0f);
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        cog_pop_vector(ctx, rgb);

        std::array<float, 4> const target = {clamp_float(rgb[0], 0.0f, 1.0f),
                                             clamp_float(rgb[1], 0.0f, 1.0f),
                                             clamp_float(rgb[2], 0.0f, 1.0f),
                                             strength};

        auto &params = jkgm::get_vignette_settings().params;

        // If the vignette is invisible right now, take on the new color straight away and fade
        // only the strength. Otherwise fading in from black to red would pass through dark red.
        auto start = params.value();
        if(start[3] <= 0.001f) {
            start[0] = target[0];
            start[1] = target[1];
            start[2] = target[2];
            params.set(start);
        }

        params.fade_to(target, fade_time);
    }

    // vector GetVignetteRGB()    the edge color right now
    void __cdecl cog_get_vignette_rgb(void *ctx)
    {
        auto const params = jkgm::get_vignette_settings().params.value();
        float const rgb[3] = {params[0], params[1], params[2]};
        cog_push_vector(ctx, rgb);
    }

    // float GetVignetteStrength()    the strength right now
    void __cdecl cog_get_vignette_strength(void *ctx)
    {
        cog_push_float(ctx, jkgm::get_vignette_settings().params.value()[3]);
    }

    // ResetVignette()    disable vignette immediately (vanilla JK has none)
    void __cdecl cog_reset_vignette(void * /*ctx*/)
    {
        jkgm::get_vignette_settings() = jkgm::vignette_settings();
    }

    // SetColorFilter(vector params, float fadeTime)
    //   params = 'brightness contrast saturation'
    //     brightness: -1.0 - 1.0 (0 = unchanged)
    //     contrast:   0.0 - 4.0 (1 = unchanged)
    //     saturation: 0.0 - 4.0 (1 = unchanged, 0 = black and white)
    //   fadeTime in seconds; 0.0 changes the values immediately
    void __cdecl cog_set_color_filter(void *ctx)
    {
        float const fade_time = cog_pop_float(ctx);
        float params[3] = {0.0f, 1.0f, 1.0f};
        cog_pop_vector(ctx, params);

        jkgm::get_color_filter_settings().params.fade_to({clamp_float(params[0], -1.0f, 1.0f),
                                                          clamp_float(params[1], 0.0f, 4.0f),
                                                          clamp_float(params[2], 0.0f, 4.0f)},
                                                         fade_time);
    }

    // vector GetColorFilter()    'brightness contrast saturation' right now
    void __cdecl cog_get_color_filter(void *ctx)
    {
        auto const params = jkgm::get_color_filter_settings().params.value();
        cog_push_vector(ctx, params.data());
    }

    // ResetColorFilter()    back to the defaults in postfx.hpp, immediately
    void __cdecl cog_reset_color_filter(void * /*ctx*/)
    {
        jkgm::get_color_filter_settings() = jkgm::color_filter_settings();
    }

    // SetFrameTrail(float strength, float fadeTime)
    //   strength: 0 = no history; 1 = freeze the last composited frame
    //   fadeTime: interpolation time in seconds (0 = immediate)
    void __cdecl cog_set_frame_trail(void *ctx)
    {
        float const fade_time = cog_pop_float(ctx);
        float const strength = clamp_float(cog_pop_float(ctx), 0.0f, 1.0f);
        jkgm::get_frame_blend_settings().strength.fade_to({strength}, fade_time);
    }

    // float GetFrameTrail()
    void __cdecl cog_get_frame_trail(void *ctx)
    {
        cog_push_float(ctx, jkgm::get_frame_blend_settings().strength.value()[0]);
    }

    // ResetFrameTrail() = disable temporal blending and discard old frame history.
    void __cdecl cog_reset_frame_trail(void * /*ctx*/)
    {
        jkgm::get_frame_blend_settings().reset();
    }

    // SetDistanceBlur(vector(start,end,strength), float fadeTime)
    // Distances in JK units, strength 0..1.
    void __cdecl cog_set_distance_blur(void *ctx)
    {
        float const fade_time = cog_pop_float(ctx);
        float params[3] = {0.0f, 0.0f, 0.0f};
        cog_pop_vector(ctx, params);

        float const start = std::max(params[0], 0.0f);
        float const end = std::max(params[1], start + 0.001f);
        jkgm::get_distance_blur_settings().params.fade_to(
            {start, end, clamp_float(params[2], 0.0f, 1.0f)}, fade_time);
    }

    // vector GetDistanceBlur()
    void __cdecl cog_get_distance_blur(void *ctx)
    {
        auto const params = jkgm::get_distance_blur_settings().params.value();
        cog_push_vector(ctx, params.data());
    }

    // ResetDistanceBlur()
    void __cdecl cog_reset_distance_blur(void * /*ctx*/)
    {
        jkgm::get_distance_blur_settings() = jkgm::distance_blur_settings();
    }

    // SetPeripheralBlur(vector(inner,outer,strength), float fadeTime)
    // Radii are normalized screen-center-to-corner distances, 0..1.
    void __cdecl cog_set_peripheral_blur(void *ctx)
    {
        float const fade_time = cog_pop_float(ctx);
        float params[3] = {0.0f, 0.0f, 0.0f};
        cog_pop_vector(ctx, params);

        float const inner = clamp_float(params[0], 0.0f, 1.0f);
        float const outer = clamp_float(params[1], inner + 0.001f, 1.001f);
        jkgm::get_peripheral_blur_settings().params.fade_to(
            {inner, outer, clamp_float(params[2], 0.0f, 1.0f)}, fade_time);
    }

    // vector GetPeripheralBlur()
    void __cdecl cog_get_peripheral_blur(void *ctx)
    {
        auto const params = jkgm::get_peripheral_blur_settings().params.value();
        cog_push_vector(ctx, params.data());
    }

    // ResetPeripheralBlur()
    void __cdecl cog_reset_peripheral_blur(void * /*ctx*/)
    {
        jkgm::get_peripheral_blur_settings() = jkgm::peripheral_blur_settings();
    }

    // Associate commands issued from a level's startup COG with that world
    // *before* the renderer's next frame notices the level transition.
    jkgm::runtime_material_controls &cog_material_controls()
    {
        uint32_t world = 0;
        if(jkgm::engine_material_debug::matches_tested_executable() &&
           jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global, world)) {
            jkgm::get_runtime_material_controls().prepare_world(world);
        }
        return jkgm::get_runtime_material_controls();
    }

    // Runtime material effects use packed JK MAT indices. This is the same
    // integer embedded in a COG material variable; PopMaterial in the engine
    // returns its native pointer, but PopInt returns its stable numeric index.
    bool valid_mat_index(int id)
    {
        return id >= 0 && id <= 65535 && (id & 0x7fff) < 16384;
    }

    bool valid_image_id(int id)
    {
        return id >= 0 && id <= 65535;
    }

    // The existing three-argument CameraToMat keeps its signed FOV
    // convention and simplified shader. Ex adds flags and accepts positive
    // FOV/orthographic height without breaking existing COG scripts.
    // The camera Thing must survive until the deferred render executes.
    void cog_camera_to_mat_request(void *ctx,bool extended)
    {
        uint32_t const mode=extended
            ?uint32_t(cog_pop_int(ctx)):jkgm::camera_to_mat_simplified;
        float const fov=cog_pop_float(ctx);
        int const mat=cog_pop_int(ctx);
        void *thing=cog_pop_thing(ctx);
        if(!valid_mat_index(mat) || !thing ||
           !gpu_span_readable(thing,0xc4U)) {
            LOG_WARNING("CameraToMat rejected invalid Thing/MAT");
            return;
        }
        auto const *bytes=static_cast<uint8_t const *>(thing);
        uint32_t kind=0,signature=0,world=0;
        std::memcpy(&kind,bytes+0x0cU,4U);
        std::memcpy(&signature,bytes+0x74U,4U);
        if(kind<1U || kind>15U || !signature ||
           !jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world) ||
           !world) {
            LOG_WARNING("CameraToMat rejected stale Thing or world");
            return;
        }
        uint64_t const owner=
            (uint64_t(uint32_t(reinterpret_cast<uintptr_t>(thing)))<<32)|
            signature;
        auto &controls=jkgm::get_camera_to_mat_controls();
        bool const accepted=extended
            ?controls.request_ex(uint32_t(mat),owner,world,fov,mode)
            :controls.request(uint32_t(mat),owner,world,fov);
        if(!accepted) {
            LOG_WARNING("CameraToMat rejected FOV, mode, or full target budget");
            return;
        }
        if(fov==0.0f) {
            LOG_DEBUG("COG CameraToMat: zero FOV, no new photograph");
            return;
        }
        LOG_DEBUG("COG CameraToMat: mat=",mat," fov=",fov,
                  " mode=",mode);
    }
    void __cdecl cog_camera_to_mat(void *ctx)
    {
        cog_camera_to_mat_request(ctx,false);
    }
    void __cdecl cog_camera_to_mat_ex(void *ctx)
    {
        cog_camera_to_mat_request(ctx,true);
    }
    // Reload/ResetMaterial returns the MAT to its authored+pack defaults.
    // Unlike ResetMaterialAlbedo, this cancels *all* per-MAT COG overrides.
    void __cdecl cog_reload_material(void *ctx)
    {
        int const mat=cog_pop_int(ctx);
        if(!valid_mat_index(mat))return;
        jkgm::get_camera_to_mat_controls().erase(uint32_t(mat));
        cog_material_controls().reset_mat(uint32_t(mat));
        LOG_DEBUG("COG ReloadMaterial: mat=",mat);
    }

    // CaptureEnvMap(sourceThing,fadeTime): queue a fresh full-sphere world
    // capture without changing JK's live camera or rendering from COG.
    void __cdecl cog_capture_env_map(void *ctx)
    {
        float const fade=cog_pop_float(ctx);
        void *thing=cog_pop_thing(ctx);
        if(!thing || !gpu_span_readable(thing,0xc4U)) {
            LOG_WARNING("CaptureEnvMap rejected invalid source Thing");
            return;
        }
        auto const *bytes=static_cast<uint8_t const *>(thing);
        uint32_t kind=0,signature=0,world=0;
        std::array<float,3> position{};
        std::memcpy(&kind,bytes+0x0cU,4U);
        std::memcpy(&signature,bytes+0x74U,4U);
        std::memcpy(position.data(),bytes+0xb8U,sizeof(position));
        if(kind<1U || kind>15U || signature==0U ||
           !jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world) ||
           !world) {
            LOG_WARNING("CaptureEnvMap rejected invalid Thing identity/world");
            return;
        }
        uint64_t const owner=
            (uint64_t(uint32_t(reinterpret_cast<uintptr_t>(thing)))<<32)|
            signature;
        if(!jkgm::get_global_env_capture_controls().request(
               position,owner,world,fade)) {
            LOG_WARNING("CaptureEnvMap rejected nonfinite position/fade");
            return;
        }
        cog_material_controls().snapshot(); // ensure world is prepared
        LOG_DEBUG("COG CaptureEnvMap queued: source Thing=",owner,
                  " fade=",fade);
    }

    void __cdecl cog_set_global_env_map(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        int image = cog_pop_int(ctx);
        int source = cog_pop_int(ctx);
        if(valid_mat_index(source) && valid_image_id(image)) {
            jkgm::get_global_env_capture_controls().clear();
            cog_material_controls().set_global_env(
                static_cast<uint32_t>(source), image, fade);
            LOG_DEBUG("COG SetGlobalEnvMap: source MAT=", source,
                      " image=", image, " fade=", std::to_string(fade));
        }
        else LOG_WARNING("COG SetGlobalEnvMap rejected: source MAT=", source,
                         " image=", image);
    }

    // JKGM MAT residency: use the EXACT rdMaterial_AddToTextureCache
    // entrypoint in the user's SHA-audited executable (0x0044ACC0).
    // Verified independently against its native rdCache calls at
    // 0x0043B853 / 0x0043B914 and the std3D uploader at 0x0042A330.
    // 0x0044AA70 is UNRELATED code: invoking it previously crashed Wine.
    using jkgm_rd_material_cache_fn=int(__cdecl *)(void*,void*,int,int);
    constexpr uintptr_t jkgm_mat_cache_addr=0x0044ACC0U;
    bool spotlight_native_mat_cache_verified()
    {
        static bool const verified=[] {
            using namespace jkgm::engine_material_debug;
            constexpr uint8_t entry[]{
                0x8b,0x4c,0x24,0x08,0x8b,0x44,0x24,0x0c,
                0x56,0x8b,0x74,0x24,0x14,0x8b,0x54,0x81
            };
            constexpr uint8_t upload_alpha[]{
                0xe8,0x34,0xf6,0xfd,0xff
            };
            constexpr uint8_t upload_opaque[]{
                0xe8,0xef,0xf5,0xfd,0xff
            };
            constexpr uint8_t uploader[]{
                0x55,0x8b,0xec,0x81,0xec,0x58,0x01,0x00,
                0x00,0x53,0x8b,0x5d,0x08
            };
            constexpr uint8_t native_caller[]{
                0x8b,0x45,0xb0,0x50,0x57,0x56,0x53,
                0xe8,0x68,0xf4,0x00,0x00,0x83,0xc4,0x10
            };
            return matches_tested_executable() &&
                   has_signature(jkgm_mat_cache_addr,entry,sizeof(entry)) &&
                   has_signature(0x0044ACF7U,upload_alpha,sizeof(upload_alpha)) &&
                   has_signature(0x0044AD3CU,upload_opaque,sizeof(upload_opaque)) &&
                   has_signature(0x0042A330U,uploader,sizeof(uploader)) &&
                   has_signature(0x0043B84CU,native_caller,sizeof(native_caller));
        }();
        return verified;
    }


    // 0x0042A4F5/0x0042A50F dereference native format descriptors.
    // Merely checking the D3D device at 0x55C7EC is insufficient:
    // the optional 0x55C7FC format was NULL in the 0x42A546 crash.
    // Normal native rdCache uses variant 0 unless it explicitly opts into
    // an alternate unsupported-device format (0x0043B48D/0x0043B717).
    bool native_default_mat_uploader_ready(uint32_t texture_flags)
    {
        using namespace jkgm::engine_material_debug;
        uint32_t device=0,device_alpha=0,d3d=0,format=0;
        if(!read_object(0x0055C7ECU,device) ||
           !device || !gpu_span_readable(
               reinterpret_cast<void const *>(uintptr_t(device)),0x44U) ||
           !read_object(uintptr_t(device)+0x10U,device_alpha) ||
           !read_object(0x0055C828U,d3d) ||
           !d3d || !gpu_span_readable(
               reinterpret_cast<void const *>(uintptr_t(d3d)),sizeof(uint32_t)))
            return false;
        auto const slot=jkgm::native_mat_default_format_slot(
            (texture_flags&1U)!=0U,device_alpha!=0U);
        if(!read_object(slot,format) || format<0x10000U)return false;
        // std3D copies 0x6C bytes at descriptor +0x38 via rep movsl.
        return gpu_span_readable(
            reinterpret_cast<void const *>(uintptr_t(format)+0x38U),0x6cU);
    }
    // Called once when the COG message executes, or retried during opaque
    // composition if that message ran before OpenGL/native D3D was ready.
    // On success JKGM's existing DDraw intercept creates exactly the same
    // texture-cache handle/pack mapping used by a normally rendered MAT.
    bool spotlight_warm_native_mat(uint32_t mat_id)
    {
        using namespace jkgm::engine_material_debug;
        if(!spotlight_native_mat_cache_verified() ||
           !wglGetCurrentContext())return false;
        // std3D_AddToTextureCache dereferences JK's initialized D3D device.
        uint32_t native_device=0;
        if(!read_object(0x0055C7ECU,native_device) || !native_device)
            return false;
        bool const shared=(mat_id&0x8000U)!=0U;
        unsigned const index=mat_id&0x7fffU;
        uint32_t world_address=0;
        world_header world{};
        if(!load_world(shared?static_world_global:current_world_global,
                       world_address,world) ||
           index>=unsigned(world.num_materials))return false;
        uintptr_t const mat_address=uintptr_t(world.materials)+
                              index*sizeof(native_material);
        native_material mat{};
        if(!read_object(mat_address,mat) ||
           mat.id!=mat_id || (mat.tex_type&2U)==0U ||
           mat.num_texinfo==0U || mat.num_texinfo>16U ||
           mat.num_textures==0U || mat.num_textures>256U ||
           !mat.textures)return false;
        unsigned const cel=std::min(mat.current_cel,mat.num_texinfo-1U);
        native_texinfo info{};
        if(!mat.texinfo[cel] || !read_object(mat.texinfo[cel],info) ||
           (info.header[0]&8U)==0U || !info.texture ||
           info.texture<mat.textures)return false;
        uint64_t const texture_offset=uint64_t(info.texture)-mat.textures;
        if(texture_offset%sizeof(native_texture)!=0 ||
           texture_offset/sizeof(native_texture)>=mat.num_textures)
            return false;
        native_texture texture{};
        if(!read_object(info.texture,texture) ||
           texture.header[6]==0U || texture.header[6]>4U ||
           !texture.mipmap_buffers[0] ||
           !gpu_span_readable(reinterpret_cast<void const *>(
               uintptr_t(texture.mipmap_buffers[0])),0x18))
            return false;
        bool const has_alpha=(texture.header[0]&1U)!=0U;
        auto const resident=[](native_texture const &t)->bool {
            auto valid=[](native_surface const &surface) {
                return surface.texture_loaded!=0 && surface.texture_handle>0;
            };
            return valid(t.alpha_mips[0]) || valid(t.opaque_mips[0]);
        };
        // Never invoke native std3D for an already-resident texture.
        // JK can temporarily detach its D3D device during pause/unpause
        // while this native material still reports a valid cached handle.
        // Touching rdMaterial_AddToTextureCache in that window can enter
        // std3D's uploader with a null internal device pointer.
        if(resident(texture))
            return true;
        // Use JK's default upload variant (0), not "opaque -> 1".
        // Variant 1 requires a format descriptor absent on some devices.
        if(!native_default_mat_uploader_ready(texture.header[0]))
            return false;
        auto const native_load=reinterpret_cast<jkgm_rd_material_cache_fn>(
            jkgm_mat_cache_addr);
        if(!native_load(reinterpret_cast<void *>(mat_address),
                        reinterpret_cast<void *>(uintptr_t(info.texture)),
                        0,jkgm::native_mat_default_upload_variant))
            return false;
        native_texture updated{};
        if(!read_object(info.texture,updated) || !resident(updated))
            return false;
        LOG_INFO("Native MAT loaded on demand: id=",mat_id,
                 " cel=",cel," alpha=",has_alpha);
        return true;
    }

    // Explicitly verified native JKGM rdMaterial_AddToTextureCache, used
    // after the Thing tick when GL and the native D3D device are initialized.
    // Do not load MATs while building the GPU draw or loading a world.
    bool warm_gpu_mat_cel(uintptr_t address,int32_t requested_cel)
    {
        using namespace jkgm::engine_material_debug;
        if(!spotlight_native_mat_cache_verified() ||
           !wglGetCurrentContext())return false;
        uint32_t device=0;
        if(!read_object(0x0055C7ECU,device) || !device)return false;
        bool canonical=false;
        for(auto const global:{current_world_global,static_world_global}) {
            uint32_t world_address=0;
            world_header world{};
            if(!load_world(global,world_address,world) ||
               world.num_materials<=0 || !world.materials)continue;
            uint64_t const base=world.materials;
            uint64_t const bytes=uint64_t(world.num_materials)*
                                 sizeof(native_material);
            if(uint64_t(address)<base || uint64_t(address)-base>=bytes)
                continue;
            if((uint64_t(address)-base)%sizeof(native_material)!=0U)
                continue;
            canonical=true;break;
        }
        if(!canonical)return false;
        native_material mat{};
        if(!read_object(address,mat) || (mat.tex_type&2U)==0U ||
           mat.num_texinfo==0U || mat.num_texinfo>16U ||
           mat.num_textures==0U || mat.num_textures>256U ||
           !mat.textures)return false;
        uint32_t const cel=requested_cel<0
            ?std::min(mat.current_cel,mat.num_texinfo-1U)
            :std::min(uint32_t(requested_cel),mat.num_texinfo-1U);
        native_texinfo info{};
        if(!mat.texinfo[cel] || !read_object(mat.texinfo[cel],info) ||
           (info.header[0]&8U)==0U || !info.texture ||
           info.texture<mat.textures)return false;
        uint64_t const tex_offset=uint64_t(info.texture)-mat.textures;
        if(tex_offset%sizeof(native_texture)!=0U ||
           tex_offset/sizeof(native_texture)>=mat.num_textures)
            return false;
        native_texture tex{};
        if(!read_object(info.texture,tex) ||
           tex.header[6]<1U || tex.header[6]>4U ||
           !tex.mipmap_buffers[0] ||
           !gpu_span_readable(reinterpret_cast<void const *>(
               uintptr_t(tex.mipmap_buffers[0])),0x18U))
            return false;
        bool const alpha=(tex.header[0]&1U)!=0U;
        auto const resident=[](native_texture const &t) {
            auto valid=[](native_surface const &surface) {
                return surface.texture_loaded!=0 && surface.texture_handle>0;
            };
            return valid(t.alpha_mips[0]) || valid(t.opaque_mips[0]);
        };
        if(resident(tex))return true; // Avoid the native LRU refresh path.
        if(!native_default_mat_uploader_ready(tex.header[0]))return false;
        auto const native_load=reinterpret_cast<jkgm_rd_material_cache_fn>(
            jkgm_mat_cache_addr);
        if(!native_load(reinterpret_cast<void *>(address),
                        reinterpret_cast<void *>(uintptr_t(info.texture)),
                        0,jkgm::native_mat_default_upload_variant))return false;
        native_texture updated{};
        if(!read_object(info.texture,updated) || !resident(updated))
            return false;
        LOG_INFO("GPU MAT native warm success id=",mat.id,
                 " cel=",cel," alpha=",alpha?1:0);
        return true;
    }
    void service_native_mat_warm_queue()
    {
        using namespace jkgm::engine_material_debug;
        auto &queue=jkgm::get_native_mat_warm_queue();
        uint32_t world_address=0;
        world_header world{};
        if(!load_world(current_world_global,world_address,world) ||
           !world_address || !world.materials) {
            queue.prepare_world(0U,0U);
            return;
        }
        queue.prepare_world(world_address,world.materials);
        if(queue.size()==0U || !spotlight_native_mat_cache_verified() ||
           !wglGetCurrentContext())return;
        uint32_t device=0;
        if(!read_object(0x0055C7ECU,device) || !device)return;
        // Allow more than four successful uploads per tick, but avoid long
        // native D3D stalls. The first is always attempted, even if slow.
        // Only ACTUALLY attempted failures receive the 30-tick cooldown.
        constexpr size_t max_uploads_per_tick=12U;
        constexpr auto time_budget=std::chrono::milliseconds(2);
        auto const work=queue.due(max_uploads_per_tick);
        auto const start=std::chrono::steady_clock::now();
        bool attempted=false,over_budget=false;
        for(auto const &request:work) {
            if(over_budget ||
               (attempted &&
                std::chrono::steady_clock::now()-start>=time_budget)) {
                over_budget=true;
                queue.release_unattempted(request);
                continue;
            }
            attempted=true;
            queue.finish(request,warm_gpu_mat_cel(
                request.material,request.cel));
        }
    }
    // SetSpotlight(thing,mat,vector(width,height,range),localOffset).
    // Use MAT indices like other COG material verbs; the renderer resolves
    // the current texture cel only after its native texture is resident.
    void __cdecl cog_set_spotlight(void *ctx)
    {
        float offset[3]{};
        cog_pop_vector(ctx,offset);
        float dimensions[3]{};
        cog_pop_vector(ctx,dimensions);
        int const material=cog_pop_int(ctx);
        void *thing=cog_pop_thing(ctx);
        if(!thing||!gpu_span_readable(thing,0xe8)||
           !valid_mat_index(material)) {
            LOG_WARNING("SetSpotlight: invalid Thing or MAT");
            return;
        }
        uint32_t kind=0,signature=0;
        auto const *p=static_cast<uint8_t const *>(thing);
        std::memcpy(&kind,p+0x0c,4);
        std::memcpy(&signature,p+0x74,4);
        if(kind==0 || kind>15) return;
        uint32_t world=0;
        if(jkgm::engine_material_debug::matches_tested_executable() &&
           jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world))
            jkgm::get_spotlight_registry().prepare_world(world);
        jkgm::spotlight_request request{};
        request.thing=reinterpret_cast<uintptr_t>(thing);
        request.identity=signature;
        request.material=static_cast<uint32_t>(material);
        request.width=dimensions[0];
        request.height=dimensions[1];
        request.range=dimensions[2];
        request.offset={{offset[0],offset[1],offset[2]}};
        if(!jkgm::get_spotlight_registry().set(request)) {
            LOG_WARNING("SetSpotlight: invalid dimensions/range or 4-light limit reached");
        }
        else {
            bool const resident=spotlight_warm_native_mat(request.material);
            LOG_INFO("SetSpotlight: MAT=",material,
                     " registered native_resident=",resident,
                     " (native loading occurs only in SetSpotlight)");
        }
    }

    // SetSpotlightIntensities(thing,light,add,fadetime).
    // The light channel illuminates the receiving material's original
    // pigment; add is a separate raw cookie-radiance contribution.
    void __cdecl cog_set_spotlight_intensities(void *ctx)
    {
        float const fade=cog_pop_float(ctx);
        float const add=cog_pop_float(ctx);
        float const light=cog_pop_float(ctx);
        void *thing=cog_pop_thing(ctx);
        if(!thing || !gpu_span_readable(thing,0xe8))return;
        uint32_t kind=0,signature=0;
        auto const *p=static_cast<uint8_t const *>(thing);
        std::memcpy(&kind,p+0x0c,4);
        std::memcpy(&signature,p+0x74,4);
        if(kind==0 || kind>15 || signature==0)return;
        uint32_t world=0;
        if(jkgm::engine_material_debug::matches_tested_executable() &&
           jkgm::engine_material_debug::read_object(
               jkgm::engine_material_debug::current_world_global,world))
            jkgm::get_spotlight_registry().prepare_world(world);
        if(!jkgm::get_spotlight_registry().set_intensities(
                reinterpret_cast<uintptr_t>(thing),signature,
                {light,add},fade,jkgm::game_clock_ms()))
            LOG_WARNING("SetSpotlightIntensities: no matching active light "
                        "or invalid strengths/fade (0..16, 0..3600s)");
    }

    // ClearSpotlight(thing): unregister this Thing's projector immediately.
    // ResetSpotlight remains an alias for older COG scripts. This erases the
    // request without touching the native MAT or Direct3D texture cache.
    void __cdecl cog_clear_spotlight(void *ctx)
    {
        void *thing=cog_pop_thing(ctx);
        bool const removed=thing &&
            jkgm::get_spotlight_registry().erase_thing(
                reinterpret_cast<uintptr_t>(thing));
        LOG_DEBUG("COG ClearSpotlight: thing=",
                  reinterpret_cast<uintptr_t>(thing),
                  " removed=",removed);
    }

    void __cdecl cog_reset_global_env_map(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        jkgm::get_global_env_capture_controls().clear();
        cog_material_controls().reset_global_env(fade);
        LOG_DEBUG("COG ResetGlobalEnvMap: fade=", std::to_string(fade));
    }

    void __cdecl cog_set_mat_env_map(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        int image = cog_pop_int(ctx);
        int mat = cog_pop_int(ctx);
        if(valid_mat_index(mat) && valid_image_id(image)) {
            cog_material_controls().set_mat_env(
                static_cast<uint32_t>(mat), static_cast<uint32_t>(mat), image, fade);
            LOG_DEBUG("COG SetMatEnvMap: MAT=", mat, " image=", image, " fade=", std::to_string(fade));
        }
        else LOG_WARNING("COG SetMatEnvMap rejected: MAT=", mat, " image=", image);
    }

    // Resolve image in sourceMat's pack, apply to targetMat.
    void __cdecl cog_set_mat_env_map_from(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        int image = cog_pop_int(ctx);
        int source = cog_pop_int(ctx);
        int target = cog_pop_int(ctx);
        if(valid_mat_index(target) && valid_mat_index(source) && valid_image_id(image)) {
            cog_material_controls().set_mat_env(
                static_cast<uint32_t>(target), static_cast<uint32_t>(source), image, fade);
            LOG_DEBUG("COG SetMatEnvMapFrom: target=", target, " source=", source,
                      " image=", image, " fade=", std::to_string(fade));
        }
        else LOG_WARNING("COG SetMatEnvMapFrom rejected: target=", target,
                         " source=", source, " image=", image);
    }

    void __cdecl cog_reset_mat_env_map(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        int mat = cog_pop_int(ctx);
        if(valid_mat_index(mat)) {
            cog_material_controls().reset_mat_env(
                static_cast<uint32_t>(mat), fade);
            LOG_DEBUG("COG ResetMatEnvMap: MAT=", mat, " fade=", std::to_string(fade));
        }
        else LOG_WARNING("COG ResetMatEnvMap rejected: MAT=", mat);
    }

    void __cdecl cog_set_material_albedo(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        int image = cog_pop_int(ctx);
        int mat = cog_pop_int(ctx);
        if(valid_mat_index(mat) && valid_image_id(image)) {
            cog_material_controls().set_mat_albedo(
                static_cast<uint32_t>(mat), image, fade);
            LOG_DEBUG("COG SetMaterialAlbedo: MAT=", mat,
                      " image=", image, " fade=", std::to_string(fade));
        }
        else LOG_WARNING("COG SetMaterialAlbedo rejected: MAT=", mat,
                         " image=", image);
    }

    void __cdecl cog_reset_material_albedo(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        int mat = cog_pop_int(ctx);
        if(valid_mat_index(mat)) {
            cog_material_controls().reset_mat_albedo(
                static_cast<uint32_t>(mat), fade);
            LOG_DEBUG("COG ResetMaterialAlbedo: MAT=", mat, " fade=", std::to_string(fade));
        }
        else LOG_WARNING("COG ResetMaterialAlbedo rejected: MAT=", mat);
    }

    void __cdecl cog_set_material_color(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        float rgb[3]{1.0f, 1.0f, 1.0f};
        cog_pop_vector(ctx, rgb);
        int mat = cog_pop_int(ctx);
        if(!valid_mat_index(mat) ||
           !std::isfinite(rgb[0]) || !std::isfinite(rgb[1]) || !std::isfinite(rgb[2])) {
            LOG_WARNING("COG SetMaterialColor rejected: MAT=", mat,
                        " rgb=", std::to_string(rgb[0]), ",", std::to_string(rgb[1]), ",", std::to_string(rgb[2]));
            return;
        }
        cog_material_controls().set_mat_color(
            static_cast<uint32_t>(mat),
            {{clamp_float(rgb[0], 0.0f, 4.0f),
              clamp_float(rgb[1], 0.0f, 4.0f),
              clamp_float(rgb[2], 0.0f, 4.0f)}},
            fade);
        LOG_DEBUG("COG SetMaterialColor: MAT=", mat,
                  " rgb=", std::to_string(rgb[0]), ",", std::to_string(rgb[1]), ",", std::to_string(rgb[2]), " fade=", std::to_string(fade));
    }

    // GetMaterialColor(mat): current interpolated relative RGB factor.
    void __cdecl cog_get_material_color(void *ctx)
    {
        int const mat = cog_pop_int(ctx);
        std::array<float, 3> current{{1.0f, 1.0f, 1.0f}};
        if(valid_mat_index(mat))
            current = cog_material_controls().get_mat_color(
                static_cast<uint32_t>(mat));
        cog_push_vector(ctx, current.data());
    }

    void __cdecl cog_reset_material_color(void *ctx)
    {
        float fade = cog_pop_float(ctx);
        int mat = cog_pop_int(ctx);
        if(valid_mat_index(mat)) {
            cog_material_controls().reset_mat_color(
                static_cast<uint32_t>(mat), fade);
            LOG_DEBUG("COG ResetMaterialColor: MAT=", mat, " fade=", std::to_string(fade));
        }
        else LOG_WARNING("COG ResetMaterialColor rejected: MAT=", mat);
    }


    // SetMatClearcoat(mat, vector(strength,roughness,transmission),fade)
    // Absolute, not multiplicative: authored strength may be zero, and a
    // rain script must be able to enable a dry surface without replacing
    // its texture or waiting for another material upload.
    void __cdecl cog_set_mat_clearcoat(void *ctx)
    {
        float const fade=cog_pop_float(ctx);
        float values[3]{0.0f,0.1f,1.0f};
        cog_pop_vector(ctx,values);
        int const mat=cog_pop_int(ctx);
        if(!valid_mat_index(mat) ||
           !std::isfinite(values[0]) || !std::isfinite(values[1]) ||
           !std::isfinite(values[2])) {
            LOG_WARNING("SetMatClearcoat rejected: MAT=",mat);
            return;
        }
        cog_material_controls().set_mat_clearcoat(
            static_cast<uint32_t>(mat),
            {{clamp_float(values[0],0.0f,1.0f),
              clamp_float(values[1],0.0f,1.0f),
              clamp_float(values[2],0.0f,1.0f)}},fade);
    }

    // Get always returns the *current interpolated* material-level values.
    // A missing override resolves to the last known authored MAT defaults.
    void __cdecl cog_get_mat_clearcoat(void *ctx)
    {
        int const mat=cog_pop_int(ctx);
        std::array<float,3> current{{0.0f,0.1f,1.0f}};
        if(valid_mat_index(mat))
            current=cog_material_controls().get_mat_clearcoat(
                static_cast<uint32_t>(mat));
        cog_push_vector(ctx,current.data());
    }

    // Reset transitions to the authored defaults; with fade=0 it is
    // instantaneous, consistent with existing runtime MAT Reset verbs.
    void __cdecl cog_reset_mat_clearcoat(void *ctx)
    {
        float const fade=cog_pop_float(ctx);
        int const mat=cog_pop_int(ctx);
        if(valid_mat_index(mat))
            cog_material_controls().reset_mat_clearcoat(
                static_cast<uint32_t>(mat),fade);
    }

    // JKGM(5).exe: verified 1998 JK hud, inventory and weapon setter.
    // Native HUD: jkHud_GetWeaponAmmo(thing) at 0x408F40.
    // Bin lookup: sithInventory_GetBin(thing,bin) at 0x4D33B0.
    // Weapon setter: sithInventory_SetCurrentWeapon(thing,weapon) at 0x4D1A10.
    // The world at [0x833A10] owns the LOCAL player's Thing at +0x124.
    // Never use OpenJKDF2 addresses for this executable.
    constexpr uintptr_t native_hud_get_ammo_addr=0x00408F40U;
    constexpr uintptr_t native_inventory_get_bin_addr=0x004D33B0U;
    constexpr uintptr_t native_set_weapon_addr=0x004D1A10U;
    constexpr uintptr_t native_world_global=0x00833A10U;
    constexpr std::array<uint8_t,13> native_hud_ammo_signature{{
        0x83,0xec,0x2c,0xb8,0x0b,0x00,0x00,0x00,0x56,0x8b,0x74,0x24,0x34
    }};
    constexpr std::array<uint8_t,14> native_get_bin_signature{{
        0x8b,0x4c,0x24,0x08,0x8b,0x44,0x24,0x04,0x8b,0x80,0xc0,0x01,0x00,0x00
    }};
    constexpr std::array<uint8_t,14> native_set_weapon_signature{{
        0x8b,0x44,0x24,0x04,0x8b,0x54,0x24,0x08,0x8b,0x88,0xc0,0x01,0x00,0x00
    }};

    using native_get_weapon_ammo_fn=int(__cdecl *)(void *);
    using native_get_inventory_bin_fn=float *(__cdecl *)(void *,int);
    using native_set_current_weapon_fn=void(__cdecl *)(void *,int);
    native_get_weapon_ammo_fn RealHudGetWeaponAmmo=
        reinterpret_cast<native_get_weapon_ammo_fn>(native_hud_get_ammo_addr);
    native_get_inventory_bin_fn NativeGetInventoryBin=
        reinterpret_cast<native_get_inventory_bin_fn>(native_inventory_get_bin_addr);
    native_set_current_weapon_fn RealSetCurrentWeapon=
        reinterpret_cast<native_set_current_weapon_fn>(native_set_weapon_addr);
    bool native_hud_ammo_hook_active=false;
    jkgm::hud_ammo::selection hud_ammo_selection;

    bool native_hud_ammo_matches()
    {
        // Renderer DLL attaches before JK finishes native world setup.
        // Validate code now; validate the world/player data on each COG
        // call instead of requiring that memory to be committed at startup.
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U)
            return false;
        auto matches=[](uintptr_t addr,auto const &bytes) {
            return gpu_span_readable(reinterpret_cast<void const *>(addr),
                                     bytes.size()) &&
                   std::memcmp(reinterpret_cast<void const *>(addr),
                               bytes.data(),bytes.size())==0;
        };
        return matches(native_hud_get_ammo_addr,native_hud_ammo_signature) &&
               matches(native_inventory_get_bin_addr,native_get_bin_signature) &&
               matches(native_set_weapon_addr,native_set_weapon_signature);
    }

    bool hud_read_u32(uintptr_t address,uint32_t &value)
    {
        if(address<0x10000U || address>UINTPTR_MAX-sizeof(value) ||
           !gpu_span_readable(reinterpret_cast<void const *>(address),
                              sizeof(value)))return false;
        std::memcpy(&value,reinterpret_cast<void const *>(address),sizeof(value));
        return true;
    }

    struct hud_local_player {
        uintptr_t world=0;
        uintptr_t thing=0;
        int weapon=-1;
    };

    bool read_hud_local_player(hud_local_player &result)
    {
        uint32_t world=0,thing=0,kind=0,player=0,weapon=0;
        if(!hud_read_u32(native_world_global,world) || world<0x10000U ||
           !hud_read_u32(uintptr_t(world)+0x124U,thing) ||
           !hud_read_u32(uintptr_t(thing)+0x0cU,kind) || kind!=10U ||
           !hud_read_u32(uintptr_t(thing)+0x1c0U,player) ||
           !hud_read_u32(uintptr_t(player)+0x134cU,weapon))
            return false;
        result={world,thing,static_cast<int>(weapon)};
        return true;
    }

    void update_local_hud_selection(hud_local_player const &local)
    {
        hud_ammo_selection.observe(local.world,local.thing,local.weapon);
    }

    // The native HUD calls us every time it requests the ammo number.
    // With no COG override, defer to JK verbatim for exact vanilla parity.
    int __cdecl HookedHudGetWeaponAmmo(void *thing)
    {
        hud_local_player local{};
        if(!native_hud_ammo_hook_active ||
           !read_hud_local_player(local) ||
           reinterpret_cast<uintptr_t>(thing)!=local.thing)
            return RealHudGetWeaponAmmo(thing);
        update_local_hud_selection(local);
        if(!hud_ammo_selection.overridden)
            return RealHudGetWeaponAmmo(thing);
        int const bin=hud_ammo_selection.get();
        if(bin==-1)return -999; // JK's ':::' sentinel
        if(bin<0 || bin>=200)return -999;
        float const *item=NativeGetInventoryBin(thing,bin);
        if(!item || !gpu_span_readable(item,sizeof(*item)) ||
           !std::isfinite(*item))
            return -999;
        // JK truncates inventory floats to int, then clamps to zero.
        return static_cast<int>(std::clamp(*item,0.0f,
                        float(std::numeric_limits<int>::max()-1024)));
    }

    // Reset immediately on a real weapon change, even when a COG switches
    // away and back between HUD frames. Ignore other multiplayer Things.
    void __cdecl HookedSetCurrentWeapon(void *thing,int weapon)
    {
        RealSetCurrentWeapon(thing,weapon);
        hud_local_player local{};
        if(read_hud_local_player(local) &&
           reinterpret_cast<uintptr_t>(thing)==local.thing)
            update_local_hud_selection(local);
    }

    void __cdecl cog_set_ammo_bin(void *ctx)
    {
        int const bin=cog_pop_int(ctx);
        if(bin< -1 || bin>=200)return;
        hud_local_player local{};
        if(!native_hud_ammo_hook_active || !read_hud_local_player(local))
            return;
        update_local_hud_selection(local);
        hud_ammo_selection.set(bin);
    }

    void __cdecl cog_get_ammo_bin(void *ctx)
    {
        hud_local_player local{};
        if(!native_hud_ammo_hook_active || !read_hud_local_player(local)) {
            cog_push_int(ctx,-1);
            return;
        }
        update_local_hud_selection(local);
        cog_push_int(ctx,hud_ammo_selection.get());
    }

    // JK.dll's getters read rdModel3.radius at +0x5c and the first
    // GeoSet's rdMesh.radius at +0x54 in a 0x70-byte mesh record.
    // The model is resolved through the very same native PopModel3 helper,
    // so CloneModel() entries remain independent of their source model.
    // These are model attributes, NEVER SithThing size/movesize.
    bool cog_write_model_radius_field(uintptr_t address,float radius)
    {
        if(!std::isfinite(radius) || radius<0.0f ||
           !jkgm::engine_material_debug::matches_tested_executable() ||
           address<0x10000U || address>0x7ff00000U)
            return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if(VirtualQuery(reinterpret_cast<void const *>(address),&mbi,
                        sizeof(mbi))==0 || mbi.State!=MEM_COMMIT ||
           (mbi.Protect&(PAGE_GUARD|PAGE_NOACCESS)))
            return false;
        DWORD const protection=mbi.Protect&0xffU;
        if(protection!=PAGE_READWRITE && protection!=PAGE_WRITECOPY &&
           protection!=PAGE_EXECUTE_READWRITE &&
           protection!=PAGE_EXECUTE_WRITECOPY)
            return false;
        uintptr_t const start=reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t const end=start+mbi.RegionSize;
        if(end<start || address<start || address>end ||
           end-address<sizeof(radius))
            return false;
        std::memcpy(reinterpret_cast<void *>(address),&radius,sizeof(radius));
        return true;
    }

    // SetModelRadius(model, radius). Exact counterpart of JK.dll's
    // GetModelRadius: callers should CloneModel() first for per-chunk bounds.
    void __cdecl cog_set_model_radius(void *ctx)
    {
        float const radius=cog_pop_float(ctx);
        void *const model=cog_pop_model(ctx);
        if(!model)return;
        uintptr_t const base=reinterpret_cast<uintptr_t>(model);
        if(!cog_write_model_radius_field(base+0x5cU,radius))
            LOG_WARNING("SetModelRadius rejected invalid model/radius");
    }

    // SetModelMeshRadius(model, mesh_index, radius). Matches JK.dll's
    // GetModelMeshRadius: mesh_index selects GeoSet 0, NOT all GeoSets.
    void __cdecl cog_set_model_mesh_radius(void *ctx)
    {
        float const radius=cog_pop_float(ctx);
        int const mesh_index=cog_pop_int(ctx);
        void *const model=cog_pop_model(ctx);
        if(!model || mesh_index<0 || !std::isfinite(radius) || radius<0.0f)
            return;
        uintptr_t const base=reinterpret_cast<uintptr_t>(model);
        uint32_t num_geos=0,mesh_count=0,meshes=0;
        using jkgm::engine_material_debug::read_object;
        if(!read_object(base+0x44U,num_geos) || num_geos==0 ||
           !read_object(base+0x24U,mesh_count) ||
           !read_object(base+0x28U,meshes) || !meshes ||
           mesh_count>65536U || uint32_t(mesh_index)>=mesh_count)
            return;
        uint64_t const address=uint64_t(meshes)+
            uint64_t(uint32_t(mesh_index))*0x70U+0x54U;
        if(address>0x7ff00000U ||
           !cog_write_model_radius_field(uintptr_t(address),radius))
            LOG_WARNING("SetModelMeshRadius rejected invalid mesh/radius");
    }

    // JK.dll's GetThingCreateThingTemplate checks the Thing pointer but
    // dereferences Thing+0x7c (createThing template) without a null guard.
    // Preserve its return contract: template index, or -1 if unset.
    void __cdecl cog_get_thing_create_thing(void *ctx)
    {
        void *const thing=cog_pop_thing(ctx);
        auto const read=[](uintptr_t address,void *dst,size_t bytes)->bool {
            if(!gpu_span_readable(reinterpret_cast<void const*>(address),bytes))
                return false;
            std::memcpy(dst,reinterpret_cast<void const*>(address),bytes);
            return true;
        };
        cog_push_int(ctx,jkgm::cog_get_create_thing_template_id(
            read,reinterpret_cast<uintptr_t>(thing)));
    }

    // Equivalent to GetPuppetJointNode(GetThingPuppet(thing),joint), using
    // the same class ID, current/static world mapping and 0..9 joint slots
    // as the two original JK.dll handlers. Return -1 for invalid inputs.
    void __cdecl cog_get_thing_joint_node(void *ctx)
    {
        int const joint=cog_pop_int(ctx);
        void *const thing=cog_pop_thing(ctx);
        auto const read=[](uintptr_t address,void *dst,size_t bytes)->bool {
            if(!gpu_span_readable(reinterpret_cast<void const *>(address),bytes))
                return false;
            std::memcpy(dst,reinterpret_cast<void const *>(address),bytes);
            return true;
        };
        cog_push_int(ctx,jkgm::cog_get_thing_joint_node(
            read,reinterpret_cast<uintptr_t>(thing),joint));
    }

    // GetThingCameraDepth/DistSq/Dist query the ACTUAL active rdCamera
    // world-to-view matrix, like JK's transformedPos.y. Cached transformedPos
    // may belong to an earlier frame or an entirely different camera.
    // No sqrt in the depth/squared versions; one sqrt for actual distance.
    void cog_get_thing_camera_measure(void *ctx,
                                      jkgm::cog_camera_measure measure)
    {
        void *const thing=cog_pop_thing(ctx);
        float value=-1.0f;
        // The camera and COG ABI addresses are tied to the tested JKGM exe.
        // build_matches() validates native code signatures once.
        if(jkgm::engine_camera_detail::build_matches()) {
            auto const read=[](uintptr_t address,void *dst,size_t bytes)->bool {
                if(!gpu_span_readable(reinterpret_cast<void const *>(address),
                                      bytes))return false;
                std::memcpy(dst,reinterpret_cast<void const *>(address),bytes);
                return true;
            };
            value=jkgm::cog_get_thing_camera_measure(
                read,reinterpret_cast<uintptr_t>(thing),measure);
        }
        cog_push_float(ctx,value);
    }
    void __cdecl cog_get_thing_camera_depth(void *ctx) {
        cog_get_thing_camera_measure(ctx,jkgm::cog_camera_measure::depth);
    }
    void __cdecl cog_get_thing_camera_dist_sq(void *ctx) {
        cog_get_thing_camera_measure(ctx,jkgm::cog_camera_measure::distance_sq);
    }
    void __cdecl cog_get_thing_camera_dist(void *ctx) {
        cog_get_thing_camera_measure(ctx,jkgm::cog_camera_measure::distance);
    }

    // JK.dll GetCurrentCameraRLUVecs pushes the current SithCamera's
    // orientation U, L, then R. These independent getters read those
    // same native fields, without matrix multiplication or normalization.
    void cog_get_current_camera_axis(void *ctx,jkgm::cog_camera_axis axis)
    {
        std::array<float,3> vector{};
        if(jkgm::engine_camera_detail::build_matches()) {
            auto const read=[](uintptr_t address,void *dst,size_t bytes)->bool {
                if(!gpu_span_readable(reinterpret_cast<void const *>(address),
                                      bytes))return false;
                std::memcpy(dst,reinterpret_cast<void const *>(address),bytes);
                return true;
            };
            jkgm::cog_current_camera_axis(read,axis,vector);
        }
        cog_push_vector(ctx,vector.data());
    }
    void __cdecl cog_get_current_camera_rvec(void *ctx) {
        cog_get_current_camera_axis(ctx,jkgm::cog_camera_axis::right);
    }
    void __cdecl cog_get_current_camera_lvec(void *ctx) {
        cog_get_current_camera_axis(ctx,jkgm::cog_camera_axis::look);
    }
    void __cdecl cog_get_current_camera_uvec(void *ctx) {
        cog_get_current_camera_axis(ctx,jkgm::cog_camera_axis::up);
    }

    // JK.dll's original handler compares attach_flags == 2 exactly. Both
    // THINGFACE (0x2) and THING (0x4), with arbitrary extra bits, refer to
    // a Thing in the shared +0x58 parent slot.
    void __cdecl cog_get_thing_attach_thing(void *ctx)
    {
        int attached_index=-1;
        void *thing=cog_pop_thing(ctx);
        uintptr_t const child=reinterpret_cast<uintptr_t>(thing);
        uint32_t child_signature=0;
        if(read_node_attachment_identity(child,child_signature)) {
            uint32_t flags=0,parent=0;
            std::memcpy(&flags,reinterpret_cast<void const *>(child+0x34),4);
            std::memcpy(&parent,reinterpret_cast<void const *>(child+0x58),4);
            if(jkgm::native_attach_has_thing_parent(flags) &&
               parent && uintptr_t(parent)!=child) {
                uint32_t parent_signature=0;
                if(read_node_attachment_identity(parent,parent_signature)) {
                    int32_t index=-1;
                    std::memcpy(&index,
                        reinterpret_cast<void const *>(uintptr_t(parent)+0x04),4);
                    if(index>=0)attached_index=index;
                }
            }
        }
        cog_push_int(ctx,attached_index);
    }

    struct cog_verb_entry {
        char const *name;
        cog_handler_type handler;
    };

    // The array size is deduced from the list, so adding or removing a verb can never leave
    // empty entries behind (those would be registered with a null name and handler).
    constexpr std::array fx_verbs = {
        cog_verb_entry{"min", cog_math_min},
        cog_verb_entry{"max", cog_math_max},
        // Explicit, less collision-prone aliases. The interpreter permits
        // local COG symbols to shadow global verbs, and older JK.dll builds
        // may have registered a symbol under a short generic name already.
        cog_verb_entry{"mathmin", cog_math_min},
        cog_verb_entry{"mathmax", cog_math_max},
        cog_verb_entry{"clamp", cog_math_clamp},
        cog_verb_entry{"sign", cog_math_sign},
        cog_verb_entry{"lerp", cog_math_lerp},
        cog_verb_entry{"inverselerp", cog_math_inverse_lerp},
        cog_verb_entry{"randdir", cog_math_rand_dir},
        cog_verb_entry{"rotatevector", cog_rotate_vector},
        cog_verb_entry{"getthingoffsetpos", cog_get_thing_offset_pos},
        cog_verb_entry{"getthingposoffset", cog_get_thing_pos_offset},
        cog_verb_entry{"lvectopyr", cog_lvec_to_pyr},
        cog_verb_entry{"rvectopyr", cog_rvec_to_pyr},
        cog_verb_entry{"uvectopyr", cog_uvec_to_pyr},
        cog_verb_entry{"pyrtolvec", cog_pyr_to_lvec},
        cog_verb_entry{"pyrtorvec", cog_pyr_to_rvec},
        cog_verb_entry{"pyrtouvec", cog_pyr_to_uvec},
        cog_verb_entry{"hasreach", cog_has_reach},
        cog_verb_entry{"raycast", cog_ray_cast},
        cog_verb_entry{"raycastex", cog_ray_cast_ex},
        cog_verb_entry{"getrayhitpos", cog_get_ray_hit_pos},
        cog_verb_entry{"getrayhitnormal", cog_get_ray_hit_normal},
        cog_verb_entry{"getrayhitthing", cog_get_ray_hit_thing},
        cog_verb_entry{"getrayhitsurface", cog_get_ray_hit_surface},
        cog_verb_entry{"getrayhitsector", cog_get_ray_hit_sector},
        cog_verb_entry{"isinsector", cog_is_in_sector},
        cog_verb_entry{"firstsectoratpos", cog_first_sector_at_pos},
        cog_verb_entry{"nextsectoratpos", cog_next_sector_at_pos},
        cog_verb_entry{"getrayhitdistance", cog_get_ray_hit_distance},
        cog_verb_entry{"setammobin", cog_set_ammo_bin},
        cog_verb_entry{"getammobin", cog_get_ammo_bin},
        cog_verb_entry{"setcolorlut", cog_set_color_lut},
        cog_verb_entry{"clearcolorlut", cog_clear_color_lut},
        cog_verb_entry{"resetcolorlut", cog_reset_color_lut},
        cog_verb_entry{"setcolorlutstrength", cog_set_color_lut_strength},
        cog_verb_entry{"setrenderdistance", cog_set_render_distance},
        cog_verb_entry{"getrenderdistance", cog_get_render_distance},
        cog_verb_entry{"setthinglodbias", cog_set_thing_lod_bias},
        cog_verb_entry{"getthinglodbias", cog_get_thing_lod_bias},
        cog_verb_entry{"setgloballodbias", cog_set_global_lod_bias},
        cog_verb_entry{"getgloballodbias", cog_get_global_lod_bias},
        cog_verb_entry{"setfogcolor", cog_set_fog_color},
        cog_verb_entry{"getfogcolor", cog_get_fog_color},
        cog_verb_entry{"setfoginfo", cog_set_fog_info},
        cog_verb_entry{"getfoginfo", cog_get_fog_info},
        cog_verb_entry{"resetfog", cog_reset_fog},
        cog_verb_entry{"setsuninfo", cog_set_sun_info},
        cog_verb_entry{"getsundirection", cog_get_sun_direction},
        cog_verb_entry{"getsuncolor", cog_get_sun_color},
        cog_verb_entry{"getsunintensity", cog_get_sun_intensity},
        cog_verb_entry{"resetsun", cog_reset_sun},
        cog_verb_entry{"setfilmgrain", cog_set_film_grain},
        cog_verb_entry{"getfilmgrain", cog_get_film_grain},
        cog_verb_entry{"resetfilmgrain", cog_reset_film_grain},
        cog_verb_entry{"setrgbsplit", cog_set_rgb_split},
        cog_verb_entry{"getrgbsplit", cog_get_rgb_split},
        cog_verb_entry{"resetrgbsplit", cog_reset_rgb_split},
        cog_verb_entry{"setvignette", cog_set_vignette},
        cog_verb_entry{"getvignettergb", cog_get_vignette_rgb},
        cog_verb_entry{"getvignettestrength", cog_get_vignette_strength},
        cog_verb_entry{"resetvignette", cog_reset_vignette},
        cog_verb_entry{"setcolorfilter", cog_set_color_filter},
        cog_verb_entry{"getcolorfilter", cog_get_color_filter},
        cog_verb_entry{"resetcolorfilter", cog_reset_color_filter},
        cog_verb_entry{"setframetrail", cog_set_frame_trail},
        cog_verb_entry{"getframetrail", cog_get_frame_trail},
        cog_verb_entry{"resetframetrail", cog_reset_frame_trail},
        cog_verb_entry{"setdistanceblur", cog_set_distance_blur},
        cog_verb_entry{"getdistanceblur", cog_get_distance_blur},
        cog_verb_entry{"resetdistanceblur", cog_reset_distance_blur},
        cog_verb_entry{"setperipheralblur", cog_set_peripheral_blur},
        cog_verb_entry{"getperipheralblur", cog_get_peripheral_blur},
        cog_verb_entry{"resetperipheralblur", cog_reset_peripheral_blur},
        cog_verb_entry{"setsaberlightintensity", cog_set_saber_light_intensity},
        cog_verb_entry{"setthinglightrgb", cog_set_thing_light_rgb},
        cog_verb_entry{"getthinglightrgb", cog_get_thing_light_rgb},
        cog_verb_entry{"setspotlight", cog_set_spotlight},
        cog_verb_entry{"setspotlightintensities", cog_set_spotlight_intensities},
        cog_verb_entry{"clearspotlight", cog_clear_spotlight},
        cog_verb_entry{"resetspotlight", cog_clear_spotlight},
        cog_verb_entry{"setglobalenvmap", cog_set_global_env_map},
        cog_verb_entry{"captureenvmap", cog_capture_env_map},
        cog_verb_entry{"cameratomat", cog_camera_to_mat},
        cog_verb_entry{"cameratomatex", cog_camera_to_mat_ex},
        cog_verb_entry{"reloadmaterial", cog_reload_material},
        cog_verb_entry{"resetmaterial", cog_reload_material},
        cog_verb_entry{"resetglobalenvmap", cog_reset_global_env_map},
        cog_verb_entry{"setmatenvmap", cog_set_mat_env_map},
        cog_verb_entry{"setmatenvmapfrom", cog_set_mat_env_map_from},
        cog_verb_entry{"resetmatenvmap", cog_reset_mat_env_map},
        cog_verb_entry{"setmaterialalbedo", cog_set_material_albedo},
        cog_verb_entry{"resetmaterialalbedo", cog_reset_material_albedo},
        cog_verb_entry{"setmaterialcolor", cog_set_material_color},
        cog_verb_entry{"getmaterialcolor", cog_get_material_color},
        cog_verb_entry{"setmodelradius", cog_set_model_radius},
        cog_verb_entry{"setmodelmeshradius", cog_set_model_mesh_radius},
        cog_verb_entry{"resetmaterialcolor", cog_reset_material_color},
        cog_verb_entry{"setmatclearcoat", cog_set_mat_clearcoat},
        cog_verb_entry{"getmatclearcoat", cog_get_mat_clearcoat},
        cog_verb_entry{"resetmatclearcoat", cog_reset_mat_clearcoat},
        cog_verb_entry{"setthingopacity", cog_set_thing_opacity},
        cog_verb_entry{"getthingopacity", cog_get_thing_opacity},
        cog_verb_entry{"setparticlevariation", cog_set_particle_variation},
        cog_verb_entry{"setspriteinfo", cog_set_sprite_info},
        cog_verb_entry{"getspriteinfo", cog_get_sprite_info},
        cog_verb_entry{"setspriteroll", cog_set_sprite_roll},
        cog_verb_entry{"getspriteroll", cog_get_sprite_roll},
        cog_verb_entry{"aigetfiretarget", cog_ai_get_fire_target},
        // Replace the original misleading AIGetMovePos with the commanded
        // movement destination. The extended spelling remains an alias.
        cog_verb_entry{"aigetmovepos", cog_ai_get_move_target_pos},
        cog_verb_entry{"aigetmovetargetpos", cog_ai_get_move_target_pos},
        cog_verb_entry{"aigetlookdir", cog_ai_get_look_dir},
        cog_verb_entry{"getthingattachnormal", cog_get_thing_attach_normal},
        cog_verb_entry{"attachthingtothingnode", cog_attach_thing_to_thing_node},
        cog_verb_entry{"detachattachedthings", cog_detach_attached_things},
        cog_verb_entry{"getthingjointnode", cog_get_thing_joint_node},
        cog_verb_entry{"getthingcameradepth", cog_get_thing_camera_depth},
        cog_verb_entry{"getthingcameradistsq", cog_get_thing_camera_dist_sq},
        cog_verb_entry{"getthingcameradist", cog_get_thing_camera_dist},
        cog_verb_entry{"getcurrentcamerarvec", cog_get_current_camera_rvec},
        cog_verb_entry{"getcurrentcameralvec", cog_get_current_camera_lvec},
        cog_verb_entry{"getcurrentcamerauvec", cog_get_current_camera_uvec},
        cog_verb_entry{"getthingnodepos", cog_get_thing_node_pos},
        cog_verb_entry{"getthingnodeoffsetpos", cog_get_thing_node_offset_pos},
        cog_verb_entry{"getthingnodeposoffset", cog_get_thing_node_pos_offset},
        cog_verb_entry{"getthingnodervec", cog_get_thing_node_rvec},
        cog_verb_entry{"getthingnodelvec", cog_get_thing_node_lvec},
        cog_verb_entry{"getthingnodeuvec", cog_get_thing_node_uvec},
        cog_verb_entry{"getthingnodepyr", cog_get_thing_node_pyr},
    };

    JkInitNewCogVerbs_type TrueJkInitNewCogVerbs = nullptr;

    // Intercept exactly the supplied JK.dll's getter during its normal verb
    // registration. Do not rely on duplicate-symbol replacement semantics,
    // and do not modify JK.dll's code or its other registered handlers.
    thread_local cog_register_verb_type jk_register_forward=nullptr;
    thread_local bool jk_create_thing_getter_replaced=false;
    thread_local bool jk_attach_thing_getter_replaced=false;

    bool jk_create_thing_getter_matches(cog_handler_type handler)
    {
        HMODULE const dll=GetModuleHandleA("JK.dll");
        if(!dll)return false;
        auto const base=reinterpret_cast<uintptr_t>(dll);
        uintptr_t const thunk=base+0x46ba8U;
        uintptr_t const body=base+0x51130U;
        uintptr_t const unsafe_read=base+0x51187U;
        constexpr uint8_t expected_thunk[]{
            0xe9,0x83,0xa5,0x00,0x00
        };
        constexpr uint8_t expected_body[]{
            0x55,0x8b,0xec,0x81,0xec,0xcc,0x00,0x00,0x00
        };
        constexpr uint8_t expected_unsafe_read[]{
            0x8b,0x45,0xf8,0x8b,0x48,0x7c,0x8b,0xf4,0x8b,0x51,0x04
        };
        return reinterpret_cast<uintptr_t>(handler)==thunk &&
            gpu_span_readable(reinterpret_cast<void const*>(thunk),
                              sizeof(expected_thunk)) &&
            gpu_span_readable(reinterpret_cast<void const*>(body),
                              sizeof(expected_body)) &&
            gpu_span_readable(reinterpret_cast<void const*>(unsafe_read),
                              sizeof(expected_unsafe_read)) &&
            std::memcmp(reinterpret_cast<void const*>(thunk),
                        expected_thunk,sizeof(expected_thunk))==0 &&
            std::memcmp(reinterpret_cast<void const*>(body),
                        expected_body,sizeof(expected_body))==0 &&
            std::memcmp(reinterpret_cast<void const*>(unsafe_read),
                        expected_unsafe_read,sizeof(expected_unsafe_read))==0;
    }

    // The supplied JK.dll registers GetThingAttachThing through this exact
    // thunk. Only replace the verified handler; leave other DLLs untouched.
    bool jk_attach_thing_getter_matches(cog_handler_type handler)
    {
        HMODULE const dll=GetModuleHandleA("JK.dll");
        if(!dll)return false;
        auto const base=reinterpret_cast<uintptr_t>(dll);
        uintptr_t const thunk=base+0x4633dU;
        uintptr_t const body=base+0x49bf0U;
        uintptr_t const exact_compare=base+0x49c34U;
        constexpr uint8_t thunk_bytes[]{0xe9,0xae,0x38,0x00,0x00};
        constexpr uint8_t body_bytes[]{
            0x55,0x8b,0xec,0x81,0xec,0xe4,0x00,0x00,0x00};
        constexpr uint8_t compare_bytes[]{
            0x8b,0x45,0xf8,0x83,0x78,0x34,0x02,0x75,0x18};
        return reinterpret_cast<uintptr_t>(handler)==thunk &&
            gpu_span_readable(reinterpret_cast<void const*>(thunk),
                              sizeof(thunk_bytes)) &&
            gpu_span_readable(reinterpret_cast<void const*>(body),
                              sizeof(body_bytes)) &&
            gpu_span_readable(reinterpret_cast<void const*>(exact_compare),
                              sizeof(compare_bytes)) &&
            std::memcmp(reinterpret_cast<void const*>(thunk),
                        thunk_bytes,sizeof(thunk_bytes))==0 &&
            std::memcmp(reinterpret_cast<void const*>(body),
                        body_bytes,sizeof(body_bytes))==0 &&
            std::memcmp(reinterpret_cast<void const*>(exact_compare),
                        compare_bytes,sizeof(compare_bytes))==0;
    }

    void __cdecl register_jk_verb_with_compat_fixes(
        void *ctx,cog_handler_type handler,char const *name)
    {
        if(!jk_register_forward)return;
        if(name && std::strcmp(name,"getthingcreatethingtemplate")==0 &&
           cog_helpers_match() &&
           jk_create_thing_getter_matches(handler)) {
            jk_register_forward(ctx,cog_get_thing_create_thing,name);
            jk_create_thing_getter_replaced=true;
            return;
        }
        if(name && std::strcmp(name,"getthingattachthing")==0 &&
           cog_helpers_match() &&
           jk_attach_thing_getter_matches(handler)) {
            jk_register_forward(ctx,cog_get_thing_attach_thing,name);
            jk_attach_thing_getter_replaced=true;
            return;
        }
        jk_register_forward(ctx,handler,name);
    }

    void __cdecl HookedJkInitNewCogVerbs(cog_register_verb_type register_verb, void *ctx)
    {
        bool const wrap_mesh=the_config && the_config->use_gpu_cache &&
                              register_verb;
        if(wrap_mesh) {
            bool const tracking=model_pose_tracking_requested();
            bool const decoder=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==
                0x00400000U && cog_helpers_match();
            mesh_revision::begin(register_verb,tracking,decoder?direct_model_read:nullptr,
                reinterpret_cast<uintptr_t>(GetModuleHandleA("JK.dll")));
        }
        jk_register_forward=wrap_mesh ?
            mesh_revision::register_mutator : register_verb;
        jk_create_thing_getter_replaced=false;
        jk_attach_thing_getter_replaced=false;
        TrueJkInitNewCogVerbs(register_verb ?
            register_jk_verb_with_compat_fixes : nullptr,ctx);
        if(wrap_mesh)mesh_revision::finish();
        bool const getter_replaced=jk_create_thing_getter_replaced;
        bool const attach_getter_replaced=jk_attach_thing_getter_replaced;
        jk_register_forward=nullptr;
        jk_create_thing_getter_replaced=false;
        jk_attach_thing_getter_replaced=false;

        if(!cog_helpers_match()) {
            LOG_ERROR("jk.exe does not match the build the fog COG verbs were written for; "
                      "fog COG verbs not registered");
            return;
        }

        if(register_verb && jkgm::native_cog_strings::available()) {
            register_verb(ctx,jkgm::native_cog_strings::get_concat,"jkgetconcatstring");
            register_verb(ctx,jkgm::native_cog_strings::get_uni,"getunistring");
        }

        if(!native_detach_attached_things_supported())
            LOG_WARNING("DetachAttachedThings unavailable: JKGM native "
                        "function signature mismatch");
        // Resolve once at COG registration, not on each query.
        native_has_los=native_has_los_matches()
            ? reinterpret_cast<native_has_los_type>(native_has_los_addr)
            : nullptr;
        if(!native_has_los)
            LOG_WARNING("HasReach native HasLOS signature mismatch; "
                        "verb will return -1 on this executable");

        if(native_raycast_matches()) {
            native_raycast_search=reinterpret_cast<native_raycast_search_fn>(
                native_raycast_search_addr);
            native_raycast_pop=reinterpret_cast<native_raycast_pop_fn>(
                native_raycast_pop_addr);
            native_raycast_decrease=reinterpret_cast<
                native_raycast_decrease_fn>(native_raycast_decrease_addr);
        } else {
            native_raycast_search=nullptr;
            native_raycast_pop=nullptr;
            native_raycast_decrease=nullptr;
            LOG_WARNING("RayCast disabled: JKGM native collision "
                        "search signatures do not match");
        }
        cog_sector_layout_verified=cog_sector_native_matches();
        if(!cog_sector_layout_verified)
            LOG_WARNING("Sector query verbs disabled: incompatible "
                        "JKGM native geometry layout");
        else LOG_INFO("Sector query verbs: geometric all-surface containment; authored_box_rejection=1",
            " NOTE=sampled_reject_audit_when_profiling");
        cog_sector_bounds_audit={};
        cog_sector_history.clear();
        cog_raycast_history.clear();
        if(getter_replaced && register_verb) {
            register_verb(ctx,cog_get_thing_create_thing,"getthingcreatething");
            LOG_INFO("JK.dll GetThingCreateThingTemplate null guard enabled; "
                     "GetThingCreateThing alias registered");
        } else {
            LOG_DEBUG("JK.dll GetThingCreateThingTemplate left untouched: "
                      "unrecognized DLL handler or COG helper signatures");
        }
        if(attach_getter_replaced)
            LOG_INFO("JK.dll GetThingAttachThing bitmask getter enabled (0x2|0x4)");
        else
            LOG_DEBUG("JK.dll GetThingAttachThing left untouched: unrecognized handler");
        for(auto const &verb : fx_verbs) {
            if(!native_hud_ammo_hook_active &&
               (std::strcmp(verb.name,"setammobin")==0 ||
                std::strcmp(verb.name,"getammobin")==0))continue;
            register_verb(ctx, verb.handler, verb.name);
        }

        LOG_DEBUG("Registered math, fog, sun, spotlight, saber light, post-processing, material/model radius, SPR, AI and ThingNode attachment COG verbs");
    }
}

// Snapshot active spotlight owners after native animations have advanced.
// COG stores stable Thing identity; reused/deleted pointers are never read as
// different Things, and invalid animated node poses simply skip a light.
std::vector<jkgm::spotlight_instance> jkgm::collect_spotlights_for_frame()
{
    std::vector<spotlight_instance> instances;
    if(!the_config || !the_config->enable_spotlights)return instances;
    uint32_t world=0;
    if(engine_material_debug::matches_tested_executable() &&
       engine_material_debug::read_object(
           engine_material_debug::current_world_global,world))
        get_spotlight_registry().prepare_world(world);
    for(auto const &request:get_spotlight_registry().snapshot()) {
        auto const *thing=reinterpret_cast<uint8_t const *>(request.thing);
        if(!thing||!gpu_span_readable(thing,0xe8)) {
            get_spotlight_registry().erase_thing(request.thing);
            continue;
        }
        uint32_t kind=0,identity=0;
        std::memcpy(&kind,thing+0x0c,4);
        std::memcpy(&identity,thing+0x74,4);
        if(kind==0||kind>15||identity!=request.identity) {
            // Reclaim active-light slots as soon as JK recycles an owner.
            get_spotlight_registry().erase_thing(request.thing);
            continue;
        }
        thing_node_pose pose{};
        gpu_3do_matrix34 m{};
        std::memcpy(m.data(),thing+0x88,9*sizeof(float));
        std::memcpy(m.data()+9,thing+0xb8,3*sizeof(float));
        if(!get_thing_node_pose(m,pose))continue;
        // IMPORTANT: Never call the native MAT preloader from frame rendering.
        // DirectDraw device teardown/recreation during pause/unpause can leave
        // native std3D internals null even while the spotlight's owner and MAT
        // pointers remain readable. Resolve only currently resident images;
        // native MAT loading remains an explicit SetSpotlight-time attempt.
        spotlight_instance instance{};
        if(spotlight_make_instance(request,pose,instance,jkgm::game_clock_ms())) {
            // Keep exactly the same verified attachment-root identity as
            // the native rdModel3 GPU caster snapshot.
            instance.shadow_owner=spotlight_shadow_family_key(
                (uint64_t(uint32_t(request.thing))<<32)|request.identity);
            instances.push_back(instance);
        }
    }
    return instances;
}

namespace {
// Sector-palette hook callback and trampoline are in native_sector_color_hook.cpp.
bool native_sector_effect_hook_active=false;

// Native sound loading Detours callback lives in native_compressed_sound_hook.cpp.
bool native_compressed_sound_hook_active=false;

    // The 1997 JK Screenshot hotkey (and jkScreenshot COG verb) call the
    // SAME jkGame_Screenshot routine. Do not hook unvalidated JK.exe code:
    // OpenJKDF2's symbolic address may differ in modified JKGM builds.
    using native_jk_screenshot_fn=void(__cdecl *)();
    native_jk_screenshot_fn RealJkGameScreenshot=
        reinterpret_cast<native_jk_screenshot_fn>(
            jkgm::native_screenshot::jk_game_screenshot_address);
    bool native_screenshot_hook_active=false;

    void __cdecl HookedJkGameScreenshot()
    {
        // Do not run GL from JK's input/COG thread. The renderer samples
        // the complete image from the final backbuffer just before swap.
        // Suppressing this native call also avoids the magenta SHOTxxxx.BMP.
        if(the_renderer && the_renderer->queue_screenshot_png())return;
        RealJkGameScreenshot();
    }

    // JKGM savegame FullDescription (jkgm(5).exe @ 0x004F4960) has a
    // signed "movsx ecx,word ptr [esi]" at 0x004F49F8 and then directly
    // indexes currentWorld->aThingTemplates. Static.jkl indices have bit
    // 0x8000 and must instead resolve against staticWorld->aThingTemplates.
    // Intercept after sithThing_Reset and before the faulty signed lookup,
    // then rejoin immediately after the native SetThingBasedOn call.
    using native_save_template_gate_fn=void(__cdecl*)();
    native_save_template_gate_fn RealSaveTemplateGate=
        reinterpret_cast<native_save_template_gate_fn>(
            jkgm::saved_static_template::restore_index_address);
    bool native_save_template_hook_active=false;

    uint32_t __cdecl resolve_saved_thing_template(uint32_t raw_index)
    {
        using namespace jkgm::saved_static_template;
        auto const read=[](uintptr_t ptr,void *destination,size_t bytes) {
            if(ptr<0x10000U ||
               !gpu_span_readable(reinterpret_cast<void const *>(ptr),bytes))
                return false;
            std::memcpy(destination,reinterpret_cast<void const *>(ptr),bytes);
            return true;
        };
        result const found=resolve(uint16_t(raw_index),read);
        if(!found) {
            LOG_WARNING("JK SAVE RESTORE: rejected template id=",raw_index,
                        " static=",found.static_world,
                        " local_index=",found.local_index,
                        " reason=",int(found.reason));
            return 0U;
        }
        if(found.static_world && the_config &&
           the_config->profile_renderer_verbose) {
            static unsigned logged=0U;
            if(logged++<32U)
                LOG_INFO("JK SAVE RESTORE: Static.jkl template id=",
                         found.saved_index,
                         " local_index=",found.local_index,
                         " address=",found.address);
        }
        return uint32_t(found.address);
    }

    // Entry contract observed in the supplied executable:
    //   ESI -> serialized template WORD; EDI -> reset destination Thing;
    //   EBX -> current SithWorld; [ESP] -> one pending argument for Reset.
    // Success contract at 0x004F4A2E: SetThingBasedOn(edi,template) has
    // executed, ESI advanced by 2 and its two cdecl arguments are still
    // on the stack (native code cleans them at 0x004F4A4A).
    // Failure: discard the stale Reset argument, then use the original
    // function's clean return-false epilogue at 0x004F4E9B.
    __declspec(naked) void __cdecl HookedSaveTemplateGate()
    {
        __asm {
            pushfd
            pushad
            movzx eax, word ptr [esi]
            push eax
            call resolve_saved_thing_template
            add esp, 4
            mov dword ptr [esp+28], eax
            popad
            popfd
            test eax, eax
            jz invalid_template
            add esp, 4
            add esi, 2
            push eax
            push edi
            mov eax, 0x004CDB70
            call eax
            mov eax, 0x004F4A2E
            jmp eax
        invalid_template:
            add esp, 4
            mov eax, 0x004F4E9B
            jmp eax
        }
    }

    bool request_native_save_template_hook()
    {
        using namespace jkgm::saved_static_template;
        auto const matches=[](uintptr_t address,
                              uint8_t const *bytes,size_t length) {
            return gpu_span_readable(
                    reinterpret_cast<void const *>(address),length) &&
                std::memcmp(reinterpret_cast<void const *>(address),
                            bytes,length)==0;
        };
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=
               0x00400000U ||
           !matches(0x004F4960U,restore_prologue,
                    sizeof(restore_prologue)) ||
           !matches(restore_index_address,restore_index_bytes,
                    sizeof(restore_index_bytes)) ||
           !matches(0x004F4A27U,restore_copy_bytes,
                    sizeof(restore_copy_bytes)) ||
           !matches(restore_failure_address,restore_fail_bytes,
                    sizeof(restore_fail_bytes))) {
            LOG_WARNING("JK SAVE RESTORE: unsupported executable; "
                        "Static.jkl template fix not installed");
            return false;
        }
        LONG const error=DetourAttach(
            &(PVOID &)RealSaveTemplateGate,HookedSaveTemplateGate);
        if(error!=NO_ERROR) {
            LOG_WARNING("JK SAVE RESTORE: template gate hook failed: ",error);
            return false;
        }
        return true;
    }

    using native_game_tick_fn=void (__cdecl *)();
    native_game_tick_fn RealNativeGameClockTick=
        reinterpret_cast<native_game_tick_fn>(jkgm::native_game_clock::tick_address);
    bool native_game_clock_hook_active=false;

    void __cdecl HookedNativeGameClockTick()
    {
        RealNativeGameClockTick();
        uint32_t delta=0U;
        std::memcpy(&delta,reinterpret_cast<void const *>(
            jkgm::native_game_clock::delta_address),sizeof(delta));
        if(!jkgm::get_game_clock_timeline().advance_native_tick(delta)) {
            static bool warned=false;
            if(!warned) {
                warned=true;
                LOG_WARNING("GAME CLOCK: ignoring unexpected native tick: ",delta);
            }
        }
    }

    bool request_native_game_clock_hook()
    {
        auto const read=[](uintptr_t address,void *dst,size_t bytes) {
            auto const *src=reinterpret_cast<void const *>(address);
            if(!gpu_span_readable(src,bytes))return false;
            std::memcpy(dst,src,bytes);
            return true;
        };
        if(!jkgm::native_game_clock::verified(read,reinterpret_cast<uintptr_t>(
                GetModuleHandleA(nullptr)))) {
            LOG_WARNING("GAME CLOCK: unsupported native layout; using renderer time");
            return false;
        }
        LONG const error=DetourAttach(
            &(PVOID &)RealNativeGameClockTick,HookedNativeGameClockTick);
        if(error!=NO_ERROR)
            LOG_WARNING("GAME CLOCK: could not attach native tick; using renderer time: ",error);
        return error==NO_ERROR;
    }

    bool request_native_thing_light_rgb_hooks()
    {
        bool const known_executable=
            reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==
                0x00400000U &&
            gpu_span_readable(reinterpret_cast<void const *>(
                light_rgb_parse_addr),sizeof(light_rgb_parse_bytes)) &&
            gpu_span_readable(reinterpret_cast<void const *>(
                light_rgb_template_addr),sizeof(light_rgb_template_bytes)) &&
            gpu_span_readable(reinterpret_cast<void const *>(
                sprite_clone_thing_addr),sizeof(sprite_clone_thing_bytes)) &&
            std::memcmp(reinterpret_cast<void const *>(light_rgb_parse_addr),
                        light_rgb_parse_bytes,sizeof(light_rgb_parse_bytes))==0 &&
            std::memcmp(reinterpret_cast<void const *>(light_rgb_template_addr),
                        light_rgb_template_bytes,sizeof(light_rgb_template_bytes))==0 &&
            std::memcmp(reinterpret_cast<void const *>(sprite_clone_thing_addr),
                        sprite_clone_thing_bytes,sizeof(sprite_clone_thing_bytes))==0;
        if(!known_executable) {
            LOG_WARNING("Thing LightRGB: native parser/template/clone "
                        "signatures do not match jkgm(5).exe");
            return false;
        }
        LONG error=DetourAttach(&(PVOID &)RealThingParseArg,HookedThingParseArg);
        if(error!=NO_ERROR) {
            LOG_WARNING("Thing LightRGB parameter parser hook failed: ",error);
            return false;
        }
        error=DetourAttach(&(PVOID &)RealThingTemplateParse,
                           HookedThingTemplateParse);
        if(error!=NO_ERROR) {
            DetourDetach(&(PVOID &)RealThingParseArg,HookedThingParseArg);
            LOG_WARNING("Thing LightRGB template hook failed: ",error);
            return false;
        }
        // SPR variants may already own the same native Thing-copy detour.
        // Compose with that hook instead of detouring one native function
        // twice (which would break SPR selection and template inheritance).
        if(!sprite_variant_hooks_active) {
            error=DetourAttach(&(PVOID &)RealSithThingClone,
                               HookedSithThingClone);
            if(error!=NO_ERROR) {
                DetourDetach(&(PVOID &)RealThingTemplateParse,
                             HookedThingTemplateParse);
                DetourDetach(&(PVOID &)RealThingParseArg,HookedThingParseArg);
                LOG_WARNING("Thing LightRGB clone hook failed: ",error);
                return false;
            }
            thing_light_clone_hook_active=true;
        }
        LOG_INFO("Thing LightRGB/LOD bias native parameter/Thing-clone bridge enabled");
        return true;
    }

    bool request_native_screenshot_hook()
    {
        auto const read=[](uintptr_t a,void *dst,size_t n) {
            if(!a || !gpu_span_readable(reinterpret_cast<void const *>(a),n))
                return false;
            std::memcpy(dst,reinterpret_cast<void const *>(a),n);
            return true;
        };
        if(!jkgm::native_screenshot::verified_jk_screenshot(
               read,reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)))) {
            LOG_WARNING("PNG screenshot hook skipped: JKGM screenshot entry, "
                        "JSHOT BMP/PCX strings or hotkey caller do not match. "
                        "Legacy screenshots remain active.");
            return false;
        }
        LONG const err=DetourAttach(&(PVOID &)RealJkGameScreenshot,
                                    HookedJkGameScreenshot);
        if(err!=NO_ERROR) {
            LOG_WARNING("PNG screenshot DetourAttach failed: ",err);
            return false;
        }
        return true;
    }
} // anonymous

namespace {
    // Original CALLFUNC site has EAX=symbol, ESI=context. cdecl preserves
    // EBX/ESI/EDI/EBP; the original indirect call also clobbers volatile regs.
    void __cdecl profile_native_verb(void const *symbol,void *context) {
        jkgm::native_simulation_profile::invoke_verb(symbol,context);
    }
    __declspec(naked) void native_verb_profile_bridge() {
        __asm {
            push esi
            push eax
            call profile_native_verb
            add esp,8
            ret
        }
    }
}

bool attach_hooks()
{
    DetourRestoreAfterWith();
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());

    // Injected functions

    // COG verbs, if the community patch's JK.dll is loaded (its export #1 is InitNewCogVerbs)
    if(HMODULE jk_dll = GetModuleHandleA("JK.dll")) {
        TrueJkInitNewCogVerbs =
            (JkInitNewCogVerbs_type)GetProcAddress(jk_dll, MAKEINTRESOURCEA(1));
        TrueJkInitNewCogMessages=reinterpret_cast<jk_init_messages_fn>(
            GetProcAddress(jk_dll,MAKEINTRESOURCEA(12)));
        if(TrueJkInitNewCogMessages && key_callback_signatures_match()) {
            LONG const msg_err=DetourAttach(
                &(PVOID &)TrueJkInitNewCogMessages,HookedJkInitNewCogMessages);
            if(msg_err!=NO_ERROR) {
                LOG_WARNING("Could not attach KEY COG message registration hook: ",msg_err);
            }
            else {
                LONG const cb_err=DetourAttach(
                    &(PVOID &)RealPuppetAdvance,HookedPuppetAdvance);
                if(cb_err!=NO_ERROR) {
                    DetourDetach(&(PVOID &)TrueJkInitNewCogMessages,
                                 HookedJkInitNewCogMessages);
                    LOG_WARNING("Could not attach KEY callback event hook: ",cb_err);
                }
                else {
                    key_callback_hook_active=true;
                    key_callback_registration_hook_active=true;
                }
            }
        }
        else LOG_WARNING("KEY callback hook unavailable: unsupported JK.dll / game");
        if(TrueJkInitNewCogVerbs != nullptr) {
            DetourAttach(&(PVOID &)TrueJkInitNewCogVerbs, HookedJkInitNewCogVerbs);
        }
        else {
            LOG_DEBUG("JK.dll does not export InitNewCogVerbs; fog COG verbs unavailable");
        }
    }
    else {
        LOG_DEBUG("JK.dll is not loaded; fog COG verbs unavailable");
    }

    // DirectX
    TrueDirectDrawCreate =
        (DirectDrawCreate_type)DetourFindFunction("ddraw.dll", "DirectDrawCreate");
    DetourAttach(&(PVOID &)TrueDirectDrawCreate, HookedDirectDrawCreate);

    TrueDirectDrawEnumerateA =
        (DirectDrawEnumerateA_type)DetourFindFunction("ddraw.dll", "DirectDrawEnumerateA");
    DetourAttach(&(PVOID &)TrueDirectDrawEnumerateA, HookedDirectDrawEnumerateA);

    // Win32 API
    TrueCreateWindowExA = (CreateWindowExA_type)DetourFindFunction("user32.dll", "CreateWindowExA");
    DetourAttach(&(PVOID &)TrueCreateWindowExA, HookedCreateWindowExA);

    TrueGetCursorPos = (GetCursorPos_type)DetourFindFunction("user32.dll", "GetCursorPos");
    DetourAttach(&(PVOID &)TrueGetCursorPos, HookedGetCursorPos);

    TrueCreateDIBSection =
        (CreateDIBSection_type)DetourFindFunction("gdi32.dll", "CreateDIBSection");
    DetourAttach(&(PVOID &)TrueCreateDIBSection, HookedCreateDIBSection);

    TrueSetDIBColorTable =
        (SetDIBColorTable_type)DetourFindFunction("gdi32.dll", "SetDIBColorTable");
    DetourAttach(&(PVOID &)TrueSetDIBColorTable, HookedSetDIBColorTable);

    TrueGdiFlush = (GdiFlush_type)DetourFindFunction("gdi32.dll", "GdiFlush");
    DetourAttach(&(PVOID &)TrueGdiFlush, HookedGdiFlush);

    TrueDeleteObject = (DeleteObject_type)DetourFindFunction("gdi32.dll", "DeleteObject");
    DetourAttach(&(PVOID &)TrueDeleteObject, HookedDeleteObject);

    TrueChangeDisplaySettingsA =
        (ChangeDisplaySettingsA_type)DetourFindFunction("user32.dll", "ChangeDisplaySettingsA");
    DetourAttach(&(PVOID &)TrueChangeDisplaySettingsA, HookedChangeDisplaySettingsA);

    TrueChangeDisplaySettingsW =
        (ChangeDisplaySettingsW_type)DetourFindFunction("user32.dll", "ChangeDisplaySettingsW");
    DetourAttach(&(PVOID &)TrueChangeDisplaySettingsW, HookedChangeDisplaySettingsW);

    // Replace only the original HUD ammo query and local-player weapon-change
    // setter. Both are signature-verified against jkgm(5).exe.
    if(native_hud_ammo_matches()) {
        LONG const get_err=DetourAttach(&(PVOID &)RealHudGetWeaponAmmo,
                                        HookedHudGetWeaponAmmo);
        if(get_err==NO_ERROR) {
            LONG const set_err=DetourAttach(&(PVOID &)RealSetCurrentWeapon,
                                            HookedSetCurrentWeapon);
            if(set_err==NO_ERROR)native_hud_ammo_hook_active=true;
            else {
                DetourDetach(&(PVOID &)RealHudGetWeaponAmmo,
                             HookedHudGetWeaponAmmo);
                LOG_WARNING("HUD ammo hook: weapon setter detour failed: ",set_err);
            }
        }
        else LOG_WARNING("HUD ammo getter detour failed: ",get_err);
    }
    else LOG_WARNING("HUD ammo COG verbs unavailable: unsupported JK executable");

    // Move JK's brightness slider from palette conversion to display gamma.
    bool gamma_hook_requested=false;
    if(jkgm::native_display_gamma::matches_executable()) {
        LONG const gamma_error=DetourAttach(
            &(PVOID &)jkgm::native_display_gamma::original,
            jkgm::native_display_gamma::palette_identity);
        if(gamma_error==NO_ERROR)gamma_hook_requested=true;
        else LOG_WARNING("Native display gamma hook failed: ",gamma_error);
    } else LOG_WARNING("Native display gamma unavailable: unsupported executable");

    // Unlike the GPU-only mesh intercept, forcing native MAT mip 0 applies
    // equally to JK-rendered sectors. JkGRfxMod generates OpenGL mipmaps.
    bool mip_hook_requested=false;
    if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==0x00400000U &&
       std::memcmp(reinterpret_cast<void const *>(native_set_mip_distances_addr),
                   native_set_mip_distances_bytes,
                   sizeof(native_set_mip_distances_bytes))==0) {
        LONG const mip_error=DetourAttach(
            &(PVOID &)RealNativeSetMipDistances,HookedNativeSetMipDistances);
        if(mip_error==NO_ERROR) mip_hook_requested=true;
        else LOG_WARNING("Could not hook native MAT mip-distance setter: ",mip_error);
    }
    else {
        LOG_WARNING("Native MAT mip override disabled: unsupported executable");
    }

    bool const sector_color_hook_requested=jkgm::native_sector_color_hook::request(
        the_config && the_config->use_gpu_cache &&
        the_config->enable_sector_crossing_lighting);
    bool const sprite_hooks_requested=request_native_sprite_hooks();
    bool const thing_rgb_hooks_requested=request_native_thing_light_rgb_hooks();
    bool const save_template_hook_requested=request_native_save_template_hook();
    bool const particle_hooks_requested=request_native_particle_hooks();
    bool const polyline_hooks_requested=request_native_polyline_hooks();
    bool const screenshot_hook_requested=request_native_screenshot_hook();
    bool const mesh_collision_hook_requested=request_type2_intersection_hook();
    bool const ice_thing_hook_requested=request_native_thingface_friction_hook();
    bool const earth_sound_hook_requested=request_native_earth_sound_hook();
    bool const sound_formats_hook_requested=jkgm::native_compressed_sound_hook::request();
    bool const cog_symbols_hook_requested=jkgm::native_cog_symbol_extensions::request();
    bool const game_clock_hook_requested=request_native_game_clock_hook();

    LONG error = DetourTransactionCommit();
    if(error==NO_ERROR && game_clock_hook_requested) {
        jkgm::get_game_clock_timeline().enable_native();
        native_game_clock_hook_active=true;
        LOG_INFO("GAME CLOCK: synchronized to native JK simulation ticks");
    }
    if(error!=NO_ERROR) {
        jkgm::native_cog_symbol_extensions::on_failed_commit();
        key_callback_hook_active=false;
        key_callback_registration_hook_active=false;
        key_callback_message_registered=false;
        sprite_frustum_hook_active=false;
        sprite_alpha_hook_active=false;
        sprite_variant_hooks_active=false;
        thing_light_rgb_hooks_active=false;
        thing_light_clone_hook_active=false;
        native_save_template_hook_active=false;
        particle_owns_addproc_hook=false;
        native_particle_init_hook_active=false;
        native_particle_layout_verified=false;
        native_particle_lifetime_verified=false;
        pending_sprite_flare_spans.clear();
        flare_draw_trace_count=flare_face_trace_count=flare_alpha_trace_count=
            flare_flush_trace_count=flare_bad_face_trace_count=0U;
    }
    if(error==NO_ERROR && sector_color_hook_requested) {
        native_sector_effect_hook_active=true;
        jkgm::native_sector_palette_hook_installed().store(
            true,std::memory_order_release);
        LOG_INFO("SECTOR PALETTE global tint isolation attached; "
                 "other JK color effects unchanged");
    }
    if(error==NO_ERROR) native_sprite_hook_active=sprite_hooks_requested;
    if(error==NO_ERROR) thing_light_rgb_hooks_active=thing_rgb_hooks_requested;
    if(error==NO_ERROR && save_template_hook_requested) {
        native_save_template_hook_active=true;
        LOG_INFO("JK SAVE RESTORE: Static.jkl template index fix enabled");
    }
    if(error==NO_ERROR) native_particle_hook_active=particle_hooks_requested;
    if(error==NO_ERROR && native_particle_layout_verified && !thing_rgb_hooks_requested)
        LOG_WARNING("Particle template parameter bridge unavailable; native flags use defaults");
    if(error==NO_ERROR) native_polyline_hook_active=polyline_hooks_requested;
    if(error==NO_ERROR && screenshot_hook_requested) {
        native_screenshot_hook_active=true;
        LOG_INFO("JK Screenshot hotkey/COG verb redirected from legacy BMP "
                 "to final OpenGL PNG backbuffer");
    }
    if(error==NO_ERROR && mesh_collision_hook_requested) {
        native_mesh_collision_hook_active=true;
        LOG_INFO("JKGM native collision Detour installed: type2=",
                 the_config->enable_mesh_collision,
                 " precise_type3=RayCastEx-only");
    }
    if(error==NO_ERROR && cog_symbols_hook_requested)
        LOG_INFO("COG symbols: initialized vectors, sprite, soundclass, puppet enabled");
    if(error==NO_ERROR && sound_formats_hook_requested) {
        native_compressed_sound_hook_active=true;
        LOG_INFO("JKGM compressed OGG/FLAC/MP3 sound loader enabled");
    }
    if(error==NO_ERROR && earth_sound_hook_requested) {
        native_earth_hit_sound_hook_active=true;
        LOG_INFO("JKGM HITEARTH native surface-impact branch installed");
    }
    if(error==NO_ERROR && ice_thing_hook_requested) {
        native_thingface_friction_hook_active=true;
        LOG_INFO("JKGM Thing-face icy flag enabled (0x80000000)");
    }
    if(error==NO_ERROR && gamma_hook_requested) {
        jkgm::native_display_gamma::installed.store(true,std::memory_order_release);
        LOG_INFO("Native brightness slider redirected to final display gamma");
    }
    if(error==NO_ERROR && mip_hook_requested) {
        native_mat_mips_hook_active=true;
        force_native_mat_mip_zero();
        LOG_INFO("Native MAT mip selection forced to level 0; OpenGL mipmaps remain active");
    }
    // Patch explicit native creation CALL sites only after the Detours
    // transaction commits. If it fails, no native Thing-parent code changes.
    if(error==NO_ERROR)
        jkgm::native_spawn_parent_hook::install();
    return error == NO_ERROR;
}

bool detach_hooks()
{
    // Undo all five native CALL-site modifications before DLL unload.
    jkgm::native_spawn_parent_hook::uninstall();
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    jkgm::native_cog_symbol_extensions::detach();
    if(native_game_clock_hook_active) {
        DetourDetach(&(PVOID &)RealNativeGameClockTick,HookedNativeGameClockTick);
        native_game_clock_hook_active=false;
    }

    if(native_save_template_hook_active) {
        DetourDetach(&(PVOID &)RealSaveTemplateGate,HookedSaveTemplateGate);
        native_save_template_hook_active=false;
    }
    if(thing_light_rgb_hooks_active) {
        DetourDetach(&(PVOID &)RealThingTemplateParse,
                     HookedThingTemplateParse);
        DetourDetach(&(PVOID &)RealThingParseArg,HookedThingParseArg);
        thing_light_rgb_hooks_active=false;
    }
    if(thing_light_clone_hook_active) {
        DetourDetach(&(PVOID &)RealSithThingClone,HookedSithThingClone);
        thing_light_clone_hook_active=false;
    }
    jkgm::thing_light_rgb::get_registry().clear();
    jkgm::get_thing_lod_bias_registry().clear();
    particle_parameters_registry.clear();
    native_particle_layout_verified=false;
    native_particle_lifetime_verified=false;
    if(native_screenshot_hook_active) {
        DetourDetach(&(PVOID &)RealJkGameScreenshot,
                     HookedJkGameScreenshot);
        native_screenshot_hook_active=false;
    }
    if(native_polyline_hook_active) {
        DetourDetach(&(PVOID &)RealNativePolylineDraw,HookedNativePolylineDraw);
        DetourDetach(&(PVOID &)RealNativePolylineFace,HookedNativePolylineFace);
        native_polyline_hook_active=false;
        active_gpu_polyline=nullptr;
        gpu_saber_trails.clear();
        saber_blade_draw_counts.clear();
    }
    // A particle may share the sprite AddProcFace detour. Detach only the
    // native particle callbacks first; the owner removes AddProcFace below.
    if(native_particle_init_hook_active) {
        DetourDetach(&(PVOID &)RealNativeParticleInit,HookedNativeParticleInit);
        native_particle_init_hook_active=false;
    }
    if(native_particle_hook_active) {
        DetourDetach(&(PVOID &)RealNativeParticleClip,HookedNativeParticleClip);
        DetourDetach(&(PVOID &)RealNativeParticleDraw,HookedNativeParticleDraw);
        native_particle_hook_active=false;
        particle_draw_active={};
        particle_variations.clear();
    }
    if(particle_owns_addproc_hook) {
        DetourDetach(&(PVOID &)RealSpriteAddProc,HookedSpriteAddProc);
        particle_owns_addproc_hook=false;
    }
    // Revert all SPR detours before releasing the DLL.
    if(sprite_variant_hooks_active) {
        DetourDetach(&(PVOID &)RealSithThingClone,HookedSithThingClone);
        DetourDetach(&(PVOID &)RealSithSpriteFreeWorld,
                     HookedSithSpriteFreeWorld);
        DetourDetach(&(PVOID &)RealSithSpriteLoad,HookedSithSpriteLoad);
        sprite_variant_hooks_active=false;
    }
    // Release variant rdSprite-owned arrays while native allocator/entry
    // trampolines remain valid; never release world-owned first entries.
    release_sprite_variants(nullptr);
    sprite_variant_roots.clear();
    if(sprite_alpha_hook_active) {
        DetourDetach(&(PVOID &)RealSpriteHWUpload,HookedSpriteHWUpload);
        DetourDetach(&(PVOID &)RealSpriteAlphaMid,SpriteAlphaThunk);
        DetourDetach(&(PVOID &)RealSpriteAddProc,HookedSpriteAddProc);
        sprite_alpha_hook_active=false;
        pending_sprite_flare_spans.clear();
    }
    if(sprite_frustum_hook_active) {
        DetourDetach(&(PVOID &)RealSpriteFrustum,HookedSpriteFrustum);
        sprite_frustum_hook_active=false;
    }
    if(native_sprite_hook_active) {
        DetourDetach(&(PVOID &)RealSpritePreclip,SpritePreclipThunk);
        DetourDetach(&(PVOID &)RealNativeSprite,HookedNativeSprite);
        DetourDetach(&(PVOID &)RealNativeSpriteFreeEntry,
                     HookedSpriteFreeEntry);
        DetourDetach(&(PVOID &)RealNativeSpriteFree,HookedSpriteFree);
        DetourDetach(&(PVOID &)RealNativeSpriteNewEntry,HookedSpriteNewEntry);
        native_sprite_hook_active=false;
        sprite_types.clear();
        sprite_instances.clear();
        thing_opacity_instances.clear();
        sprite_decal_diagnostic_keys.clear();
        sprite_gpu_decals.clear();
        clear_moving_sprite_decals();
        reset_static_sprite_decal_meshes(0);
        sprite_world_geometry.clear();
    }
    // Detach injected functions
    if(native_hud_ammo_hook_active) {
        DetourDetach(&(PVOID &)RealSetCurrentWeapon,HookedSetCurrentWeapon);
        DetourDetach(&(PVOID &)RealHudGetWeaponAmmo,HookedHudGetWeaponAmmo);
        native_hud_ammo_hook_active=false;
        hud_ammo_selection={};
    }
    if(native_sector_effect_hook_active) {
        jkgm::native_sector_color_hook::detach();
        native_sector_effect_hook_active=false;
        jkgm::native_sector_palette_hook_installed().store(
            false,std::memory_order_release);
        jkgm::native_sector_palette_mode().store(0,std::memory_order_relaxed);
    }
    if(native_compressed_sound_hook_active) {
        jkgm::native_compressed_sound_hook::detach();
        native_compressed_sound_hook_active=false;
    }
    // Restore the native GOB/loose-file callbacks before unloading DLL.
    jkgm::uninstall_compressed_sound_file_services();
    if(native_earth_hit_sound_hook_active) {
        DetourDetach(&(PVOID &)RealNativeEarthSound,NativeEarthSoundThunk);
        native_earth_hit_sound_hook_active=false;
    }
    if(native_thingface_friction_hook_active) {
        DetourDetach(&(PVOID&)RealThingFaceIceJoin,
                     ThingFaceIceMultiplierThunk);
        native_thingface_friction_hook_active=false;
    }
    if(native_mesh_collision_hook_active) {
        DetourDetach(&(PVOID&)RealType2Intersection,HookedType2Intersection);
        native_mesh_collision_hook_active=false;
    }
    if(jkgm::native_display_gamma::installed.exchange(false,std::memory_order_acq_rel))
        DetourDetach(&(PVOID &)jkgm::native_display_gamma::original,
                     jkgm::native_display_gamma::palette_identity);
    if(native_mat_mips_hook_active) {
        DetourDetach(&(PVOID &)RealNativeSetMipDistances,HookedNativeSetMipDistances);
        native_mat_mips_hook_active=false;
    }
    if(key_callback_hook_active) {
        DetourDetach(&(PVOID &)RealPuppetAdvance,HookedPuppetAdvance);
        key_callback_hook_active=false;
    }
    if(key_callback_registration_hook_active) {
        DetourDetach(&(PVOID &)TrueJkInitNewCogMessages,
                     HookedJkInitNewCogMessages);
        key_callback_registration_hook_active=false;
        key_callback_message_registered=false;
    }
    if(TrueJkInitNewCogVerbs != nullptr) {
        DetourDetach(&(PVOID &)TrueJkInitNewCogVerbs, HookedJkInitNewCogVerbs);
    }
    DetourDetach(&(PVOID &)TrueDirectDrawCreate, HookedDirectDrawCreate);
    DetourDetach(&(PVOID &)TrueDirectDrawEnumerateA, HookedDirectDrawEnumerateA);
    DetourDetach(&(PVOID &)TrueCreateWindowExA, HookedCreateWindowExA);
    DetourDetach(&(PVOID &)TrueGetCursorPos, HookedGetCursorPos);
    DetourDetach(&(PVOID &)TrueCreateDIBSection, HookedCreateDIBSection);
    DetourDetach(&(PVOID &)TrueSetDIBColorTable, HookedSetDIBColorTable);
    DetourDetach(&(PVOID &)TrueGdiFlush, HookedGdiFlush);
    DetourDetach(&(PVOID &)TrueDeleteObject, HookedDeleteObject);
    DetourDetach(&(PVOID &)TrueChangeDisplaySettingsA, HookedChangeDisplaySettingsA);
    DetourDetach(&(PVOID &)TrueChangeDisplaySettingsW, HookedChangeDisplaySettingsW);

    LONG error = DetourTransactionCommit();
    return error == NO_ERROR;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/)
{
    if(DetourIsHelperProcess()) {
        return TRUE;
    }

    if(ul_reason_for_call == DLL_PROCESS_ATTACH) {
        jkgm::setup_default_logging();
        the_config = jkgm::load_config_file();
        jkgm::set_global_lod_bias(the_config->lod_bias);

        if(the_config->log_path.has_value()) {
            jkgm::add_file_logging(*the_config->log_path);
        }

        // The dedicated JKGM executable can load renderer.dll before the
        // original game entrypoint. Keep the built-in Direct3D renderer fully
        // untouched when explicitly requested, including COG/Win32 hooks.
        if(the_config->use_vanilla_renderer) {
            LOG_INFO("use_vanilla_renderer=true: native JK Direct3D path selected");
            return TRUE;
        }

        the_renderer = jkgm::create_renderer(hModule, the_config.get());

        LOG_DEBUG("Attaching renderer to process");

        if(!attach_hooks()) {
            LOG_ERROR("Failed to commit Detours hook transaction");
            jkgm::report_error_message(
                "Critical failure: JkGfxMod failed to attach to this application");
            return FALSE;
        }

        renderer_hooks_active = true;
        native_node_attachment_hooks_active=attach_native_node_attachment_hooks();
        jkgm::collision_fast::install(the_config->experimental_collision_broadphase,
                                      the_config->experimental_collision_plane_fast,
                                      the_config->experimental_collision_mesh_fast);
        jkgm::collision_fast::install_sector(the_config->experimental_collision_sector_scan,
            the_config->enable_mesh_collision,[](){return !raycast_ex_precise_active;});
        jkgm::native_thing_view::install(native_node_attachment_hooks_active,
            the_config->experimental_cog_thing_in_view_fast,
            the_config->experimental_simulation_profiling);
        jkgm::native_cog_labels::install();
        if(the_config->profile_renderer)install_direct_pose_timing();
        install_procedural_event_audit();
        install_key_event_audit(key_callback_hook_active);
        jkgm::native_cog_strings::install();
        jkgm::cog_vm_fast::install(the_config->experimental_cog_vm_fast,
                                   the_config->experimental_cog_vm_direct_dispatch);
        if(the_config->experimental_simulation_profiling)
            jkgm::native_simulation_profile::install(native_node_attachment_hooks_active);
        if(the_config->experimental_cog_verb_profiling)
            jkgm::native_simulation_profile::install_verbs(hModule,native_verb_profile_bridge,
                                                          the_config->profile_renderer_verbose);
        if(the_config->profile_renderer || the_config->use_gpu_cache ||
           the_config->enable_decals ||
           (the_config->enable_spotlights && the_config->enable_spotlight_shadows) ||
           the_config->enable_sun_shadows) {
            native_3do_hooks_active = attach_native_3do_hooks(the_config->profile_renderer);
        }
        if(the_config->experimental_native_visibility_profiling || the_config->fast_sector_mode)
            jkgm::native_visibility_profile::install(native_node_attachment_hooks_active,
                the_config->experimental_native_visibility_profiling,
                the_config->fast_sector_mode,
                the_config->experimental_native_visibility_prepared_frustum);
        jkgm::native_visibility_profile::install_world_draw(native_node_attachment_hooks_active,
            the_config->profile_renderer || the_config->experimental_native_visibility_profiling,
            the_config->experimental_native_world_draw_bypass,
            the_config->use_gpu_cache && !the_config->enable_native_fallback &&
            the_config->enable_gpu_mat_warmup && the_config->gpu_pixel_lighting);
        LOG_DEBUG("Finished attaching renderer to process");
    }
    else if(ul_reason_for_call == DLL_PROCESS_DETACH && renderer_hooks_active) {
        jkgm::native_visibility_profile::uninstall_world_draw();
        jkgm::native_visibility_profile::uninstall();
        jkgm::native_thing_view::uninstall();
        jkgm::native_simulation_profile::uninstall();
        jkgm::cog_vm_fast::uninstall();
        jkgm::native_cog_strings::uninstall();
        uninstall_key_event_audit();
        uninstall_procedural_event_audit();
        uninstall_direct_pose_timing();
        jkgm::native_cog_labels::uninstall();
        jkgm::collision_fast::uninstall_sector();
        jkgm::collision_fast::uninstall();
        if(native_node_attachment_hooks_active) {
            detach_native_node_attachment_hooks();
            native_node_attachment_hooks_active=false;
        }
        if(native_3do_hooks_active) {
            detach_native_3do_hooks();
            native_3do_hooks_active = false;
        }
        detach_hooks();
        renderer_hooks_active = false;
    }

    return TRUE;
}
