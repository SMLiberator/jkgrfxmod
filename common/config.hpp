#pragma once

#include <memory>
#include <optional>
#include <string>
#include <tuple>

namespace jkgm {
    struct antialiasing_config {
        std::string type;
        int samples = 2;
        float min_sample_factor = 0.0f;
    };

    class config {
    public:
        std::tuple<int, int> resolution = std::make_tuple(640, 480);
        bool fullscreen = false;
        bool correct_game_aspect_ratio = false;
        bool correct_menu_aspect_ratio = true;
        float hud_scale = 1.0f;
        float max_anisotropy = 2.0f;
        std::optional<antialiasing_config> antialiasing;
        bool enable_bloom = true;
        // Spatial blur (distance + peripheral) and temporal feedback trails.
        bool enable_blur = true;
        bool enable_trails = true;
        bool enable_fog = true;
        bool enable_post = true;
        bool enable_color_grading = true;
        bool experimental_bloom_optimization = true; // Bilinear filters, hierarchical accumulation and packed buffers.
        bool enable_hdr = false; // strict master switch for tone mapping, auto exposure and HDR tuning
        float auto_exposure_sensitivity = 0.4f; // 0=fixed exposure, 0..2=adaptive
        float hdr_exposure_compensation = 0.0f; // constant EV offset, used only with HDR
        float hdr_shadow_softness = 0.3f; // 0=original crisp ACES toe, 1=softest
        float hdr_color_crispness = 0.6f; // 0=hue-preserving, 1=original per-channel ACES
        bool enable_reflections = true;
        int world_cache_fluid_debug_mode = 0; // 0=normal; 1-8=fluid diagnostics; 9=raw light; 10=sector CMP; 11=JK fade; 12=force white light
        // Opt-in direct-light GGX for previously unconfigured GPU 3DO/world MATs.
        bool enable_default_specular = false;
        float default_specular_strength = 0.25f;
        float default_specular_roughness = 0.85f;
        bool enable_dynamic_light_specular = false; // opt-in per-Thing point-light GGX on GPU cached 3DOs
        bool enable_baked_overbright = true; // authored vertex/ambient/extra limit: false=1, true=2 (combined HDR is unbounded)
        int experimental_world_surface_descriptors = 2; // 0=legacy; 1=surface descriptors; 2=surface + shared sector descriptors
        bool gpu_pixel_lighting = false; // opt-in pixel dynamic lighting for all cached world/3DO geometry; false=JK Gouraud
        bool enable_normal_mapped_diffuse = false; // experimental: mapped normals for GPU world/3DO added sun, spot and pixel point light
        bool restore_cmp_lights = false; // opt-in indexed textured MAT fullbright pixels; GeoMode 3 always retains native HW fullbright
        bool enable_sector_crossing_lighting = true; // local sector tint and 3DO crossing light/CMP; false restores native camera tint
        bool experimental_sector_crossing_vertex = true; // legacy A/B alias
        int experimental_sector_crossing_mode = -1; // -1 legacy, 0 fragment, 1 vertex, 2 portal
        float experimental_sector_crossing_blend_width = 0.05f; // half-width JKU
        bool enable_ssao = true;
        bool retain_hom_pixels = true; // vanilla JK HOM default; false = Clear Display
        bool enable_parallax = true;
        bool enable_texture_filtering = true;
        bool enable_texture_mipmaps = true; // ordinary material sampling; explicit roughness/utility LODs unaffected
        float texture_mip_bias = 0.0f; // ordinary material mip LOD offset
        float normal_map_mip_bias = 0.0f; // additional bias for primary, secondary and clearcoat normals
        bool enable_texture_compression = false; // Eligible albedo: BC1 opaque, BC3 alpha; driver fallback.
        bool retro_mode = false; // CMP #0 RGB8 post-quantization, no dithering
        bool enable_posterized_lighting = false;
        bool enable_vsync = false;
        bool experimental_compute_ssbo_probe = false; // startup-only GL 4.3 compute and SSBO readback
        bool experimental_gpu_geometry_pool = false;
        bool experimental_gpu_indirect_draw = false;
        bool experimental_gpu_opaque_groups = false; // actual main opaque GPU group compaction and indirect draws
        bool experimental_gpu_opaque_group_tiled_compaction = true; // stable 256-candidate tiles; false = original scan
        bool experimental_gpu_group_verify_output = false; // synchronous diagnostic readback
        bool experimental_gpu_opaque_group_sparse_upload = false; // upload only CPU-owned instance texels
        bool experimental_gpu_opaque_group_plane_cache = false; // immutable geometry plane table with per-slot generations
        bool experimental_gpu_opaque_group_mdi = false; // GL 4.6 exact-state consecutive indirect commands
        int experimental_gpu_visibility_audit = 0; // 1 mesh parity, 2 mesh + Hi-Z, 3 mesh GPU-only, 4 group parity, 5 group GPU-only, 6 group write-only
        int experimental_hiz_mode = 0; // bit 0 main, bit 1 realtime reflection captures
        int experimental_hiz_main_divisor = 1; // conservative initial reduction, 1/2/4
        bool experimental_ssbo_instance_buffer = false; // GL 4.3+, main and shared capture instancing
        bool experimental_reflection_ssbo_large_batches = false; // lift uniform chunk limit after successful capture SSBO upload
        bool experimental_gpu_reflection_groups = false; // GL 4.6 shared capture group compute
        bool experimental_gpu_reflection_frustum = true; // partial frustum; requires reflection groups
        bool experimental_gpu_reflection_radial = false; // opt-in partial radial containment
        bool experimental_gpu_reflection_plan_cache = true; // immutable GPU group templates
        bool experimental_gpu_reflection_cpu_list = true; // compact conventional replay list
        bool experimental_persistent_instance_buffer = false; // GL 4.4+, nonblocking fenced slots
        int experimental_gl_version = 0; // 0 auto, 33 legacy, 43..46 maximum requested core context
        double fps_limit = 0.0; // gameplay cap, 0 = disabled
        bool profile_renderer = false; // opt-in CPU and async GPU frame timings
        bool profile_articulated_3do = false; // shadow CPU source/palette acquisition
        bool experimental_articulated_3do = false; // combined geometry and joint SSBO parity path
        bool experimental_articulated_3do_fast_queue = false; // reuse validated native mesh headers on fallback
        bool experimental_articulated_3do_whole_model = true; // compact native queue
        bool experimental_articulated_3do_direct = false; // main-camera compact joint references; secondary consumers fall back
        bool experimental_articulated_3do_local_pose = false; // full-rate placement-relative palette parity experiment
        bool experimental_articulated_3do_mutation_audit = false; // diagnostic model/Thing invalidation and stable-anchor predictions
        bool experimental_articulated_3do_cached_pose = false; // guarded renderer-only pose reuse, including idle puppets and frozen KEYs
        bool experimental_articulated_3do_persistent_palette = true; // cached model-space GPU palettes
        bool experimental_articulated_3do_alpha_mdi = true; // ordered cross-Thing commands
        bool experimental_articulated_3do_alpha_batching = true; // ordered compatible joint ranges
        bool experimental_gpu_alpha_group_unanchored_commutative = true; // allow lit ordinary same-mode draws in compact order proof
        bool experimental_alpha_instanced_sun_ggx = true; // map-free alpha, shared sun only
        bool experimental_gpu_alpha_group_reuse_depths = true; // share exact proof depths with partition assignment
        bool experimental_gpu_alpha_group_depth_partitions = true; // bounded exact painter-depth membership partitions
        bool experimental_gpu_alpha_group_mixed_runs = true; // keep depth-disjoint commutative anchors
        bool experimental_gpu_alpha_group_separate_ring = true; // isolate alpha compute fences and buffers
        bool experimental_gpu_alpha_groups = false; // homogeneous commutative alpha visibility
        bool experimental_order_independent_alpha_ssbo = false; // buffered rigid alpha instances
        bool experimental_order_independent_alpha_buckets = true; // direct collection instead of state sorting
        bool experimental_order_independent_alpha = false; // same-mode additive/multiply runs
        int experimental_transparency_debug_mode = 0; // 0=normal; 1=skip entire scene alpha; 2=skip cached 3DO/sprite alpha; 3=ordinary mixed to blend-only
        int experimental_3do_animation_fps_limit = 0; // renderer-only diagnostic pose sampling
        bool experimental_3do_animation_early_submit = false; // opt-in early pre-native shortcut; isolated regression A/B
        bool experimental_articulated_3do_cached_pose_verify = false; // debug only: native evaluation and comparison instead of bypass
        bool experimental_collision_broadphase = false; // fast native sphere misses
        bool experimental_collision_plane_fast = false; // fast native plane misses
        bool experimental_collision_mesh_fast = false; // ordered mesh face traversal
        bool experimental_cog_thing_in_view_fast = false; // native AI/COG search root-local axes and full-result exit
        bool experimental_collision_sector_scan = false; // live ordered sector candidate rejection
        int fast_sector_mode = 1; // 0 native, 1 optimized camera clip, 2 bounds
        bool experimental_native_visibility_profiling = false; // native portal and Thing-sector traversal
        bool experimental_native_visibility_prepared_frustum = false; // reuse validated root aperture in mode 2
        bool experimental_simulation_profiling = false; // native physics/COG elapsed timings
        bool experimental_cog_verb_profiling = false; // requires simulation profiling; optional per-verb clocks
        bool experimental_cog_vm_fast = false; // scalar binary operations on the native stack
        bool experimental_cog_vm_direct_dispatch = false; // flattened native opcode table
        bool profile_renderer_verbose = false; // opt-in detailed renderer diagnostics
        bool profile_audio = false; // read-only A3D/DirectSound DLL diagnostics
        bool use_gpu_cache = true; // unified GPU 3DO, sprite, and SithWorld rendering
        bool experimental_baked_3do = false; // stable non-animated whole-model preparation bypass
        bool experimental_reflection_baked_3do = true; // subordinate realtime capture A/B switch
        bool debug_3do_preparation = false; // main-view model preparation path outlines
        bool experimental_impostors = false;
        int impostor_debug_mode = 0; // 0 normal, 1 force, 2 perimeter, 3 alpha, 4 failures, 5 view count, 6 refinement impact, 7 hole filling
        bool impostor_whole_model = false; // representative full hierarchy pose
        bool impostor_early_model = false; // opt-in native hierarchy bypass
        bool impostor_sun_shadows = false; // nearest atlas alpha, flat sun-facing depth
        bool impostor_instancing = true; // batch billboards sharing an atlas
        bool impostor_reuse_depth_samples = false; // reuse matching filtered/nearest depth reads
        bool impostor_binary_alpha_specialization = false; // production atlas shader
        bool impostor_nonemissive_specialization = false; // production atlas shader
        bool experimental_impostor_shader = false; // A/B against original fragment source
        bool experimental_impostor_base_instance = false; // A/B modern submission
        float impostor_view_weight_cutoff = 0.0f; // subtract and renormalize unique view weights
        bool impostor_reuse_billboard_preparation = true; // frame-local whole-model CPU preparation
        bool impostor_depth_sorting = false; // front-to-back inside atlas batches
        float impostor_depth_bias = 0.0f; // signed fraction of forward half extent; negative moves closer
        bool impostor_view_interpolation = false; // three reprojected octahedral views
        bool impostor_depth_parallax = false; // R8 depth atlas and corrected view sampling
        bool impostor_depth_interpolation = false; // experimental hardware bilinear R8 sampling
        bool impostor_normal_reprojection = false; // intersect the ray with a captured local tangent plane
        bool impostor_parallax_validation = false; // reject inconsistent inverse-warp samples
        bool impostor_parallax_refinement = false; // retry failed validation
        int impostor_refinement_iterations = 4;
        float impostor_validation_tolerance = 1.0f;
        bool impostor_fold_aware = true;
        bool impostor_projected_aabb_bounds = true;
        float impostor_billboard_padding = 0.0f;
        bool impostor_adaptive_rectangles = true;
        int impostor_crop_padding = 0;
        int impostor_parallax_hole_filling = 0; // 0 off, 1 raw, 2 rejected, 3 atlas neighbors, 4 reprojected neighbors
        bool impostor_parallax_coverage_recovery = false; // redistribute rejected view coverage
        float impostor_alpha_threshold = 0.5f; // binary coverage cutoff, presentation only
        bool impostor_perspective_correction = false; // converging depth-parallax rays
        bool impostor_depth_weighting = false; // suppress inconsistent deeper view samples
        bool impostor_fragment_depth = false; // reconstructed hardware and G-buffer depth
        bool impostor_shading = false; // local normal/static-light atlas and live ambient
        bool impostor_compact_albedo = false; // RGBA4 pigment/coverage
        bool impostor_compact_surface = false; // RGB8 normal + packed six-bit light/two-bit mode
        bool impostor_upper_hemisphere = false; // upper octahedral grid with exact horizon
        int impostor_cache_budget_mib = 64;
        int impostor_min_mesh_triangles = 12;
        int impostor_atlas_views = 8; // directions per octahedral axis
        int impostor_captures_per_frame = 8; // views of one atlas per frame
        int impostor_standard_resolution = 256; // texels per JKU
        int impostor_max_resolution = 256; // maximum side per view
        float impostor_screen_size = 48.0f; // projected diameter in internal pixels
        float lod_bias = 1.0f; // initial global automatic/impostor LOD multiplier
        float impostor_transition_time = 0.25f; // seconds; reserved for replacement
        bool experimental_auto_3do_lod = false; // force native GeoSet 0; select automatically generated GPU mesh LODs
        float gpu_3do_auto_lod_lod1_radius_px = 90.0f; // enter generated LOD1 below this projected radius
        float gpu_3do_auto_lod_lod2_radius_px = 28.0f; // enter generated LOD2 below this projected radius
        int gpu_3do_auto_lod_debug_mode = 0; // 0=screen-size auto; 1=force original; 2=force LOD1; 3=force LOD2
        int gpu_3do_auto_lod_generation_budget = 1; // 0 = unlimited CPU generation attempts per frame
        int gpu_3do_auto_lod_min_object_triangles = 12; // total visible hierarchy triangles per Thing; 0=disabled
        int experimental_3do_occlusion_backend = 0; // 0 hardware queries, 1 batched Hi-Z models
        bool experimental_hiz_thing_persistent_readback = true; // coherent mapped SSBO result ring
        bool experimental_hiz_thing_timestamps = true; // optional per-batch GPU timing
        bool experimental_3do_occlusion_culling = false; // async main camera GPU Thing submission
        int gpu_3do_occlusion_proxy_mode = 0; // 0=box; 1=nearest sphere depth; 2=center sphere depth (self-occlusion experiment)
        int gpu_3do_occlusion_query_budget = 128; // 0=unlimited stress test; 1..256 budgeted queries/frame
        int gpu_3do_occlusion_debug_view = 0; // 0=off, 1=x-ray wireframe proxies, 2=x-ray translucent filled proxies
        int gpu_3do_occlusion_min_triangles = 0; // test coverage: query any sized Thing, 0..50000
        bool enable_reflection_capture = true; // realtime shared/cube/planar; EnvMaps and COG capture independent
        bool enable_reflection_probes = false; // specialized cube/planar; false uses shared
        std::string debug_reflection_mode = "off"; // off, cube, shared; world-direction capture viewer
        int reflection_capture_resolution = 128; // cube face/short planar dimension
        float reflection_capture_update_interval = 0.0f; // all realtime capture types; 0=every frame
        int envmap_capture_face_resolution = 128; // on-demand CaptureEnvMap: 128x128 faces -> 512x256 equirect
        unsigned int reflection_probe_max_owners = 4U; // max independently cached cube owners
        float reflection_probe_max_distance = 64.0f; // JK units; dedicated cube only, 0=unlimited
        bool enable_gpu_instancing = true; // Compatible cached 3DO and SPR batches.
        // Temporary cube capture A/B: -1 legacy auto, 0 conventional, 1 prepared, 2 instanced.
        int experimental_reflection_submission_mode = -1;
        int render_multithreading_mode = 1; // 0=serial, 1=reflection only, 2=reflection and main camera
        int render_worker_threads = 5; // background workers, 1..5; render thread participates
        bool experimental_half_res_fluid_sprites = false; // opt-in half-size fluid SPR layer
        unsigned int fluid_sprite_layer_budget = 0U; // 0=unlimited; 1..255 surviving layers per half-size pixel
        bool enable_saber_trails = true; // GPU-cached saber fan during marker 4/5 collision windows
        float saber_trail_delay = 0.06f; // seconds of delayed blade direction (0.005..0.25)
        bool experimental_particle_instancing = false; // procedural cloud quads, A/B test
        float camera_near_fade_distance = 0.03f; // cached 3DOs; JK units, zero disables
        float camera_near_fade_sprite_distance = 0.30f; // SPRs and generated particle Things
        bool enable_gpu_camera_hud = true; // Camera-type 3DOs: false forces native diagnostic (HUD then receives postFX)
        bool experimental_hud_sparse_rows = true; // DirectDraw RGB565 overlay: skip keyed rows and sparse clear
        bool camera_hud_depth_sort = true; // diagnostic: false preserves authored draw order for translucent Camera HUDs
        bool experimental_native_world_draw_bypass = false; // no-fallback diagnostic only
        bool enable_native_fallback = true; // false: suppress mixed native world batches for cache gap diagnostics
        bool enable_gpu_mat_warmup = true; // guarded deferred MAT uploader, disable for diagnostics
        bool enable_spotlights = false; // COG MAT-based screen-space spotlights
        bool enable_spotlight_shadows = false; // experimental, one static-world shadow map
        unsigned int spotlight_shadow_resolution = 256U; // depth-map width and height (64..1024)
        float spotlight_shadow_angle_bias_scale = 0.0f; // opt-in: 0=legacy bias, 1=adaptive +0.035 JKU at grazing (0..2)
        bool enable_sun = true; // diffuse sunlight from SetSunInfo; independent of shadow rendering
        bool enable_sun_shadows = false;
        // Sky polygons as sunlight apertures; experimental, default-off.
        // Requires sunlight shadows so the per-cascade projection exists.
        bool experimental_sun_sky_aperture = false;
        bool experimental_sun_caustics = false; // world/3DO Fluid transmission, never sprites
        // Phase 1 only: measure conservative sky-covered caster groups.
        // Does not yet prune any casters or change shadow texture contents.
        // Actual static WORLD caster pruning (independent of diagnostics).
        bool experimental_sun_sky_caster_pruning = false;
        bool experimental_sun_identity_geometry_cache = true;
        bool experimental_sun_incremental_scroll = false;
        bool experimental_sun_fixed_square_projection = false;
        bool experimental_sun_independent_baked_casters = true;
        bool experimental_sun_baked_registry = false;
        bool experimental_sun_baked_registry_audit = false;
        bool experimental_sun_skip_specular_shadows = false; // diagnostic only
        double sun_shadow_update_interval = 0.0; // seconds between full CSM checks; 0=every frame
        bool enable_sprite_shadows = false; // opt-in sun shadow casting for cached SPRs; reception unaffected
        bool enable_sun_dynamic_shadows = false; // eight-Thing atlas
        bool sun_shadow_cull_back_faces = false; // 3DO sunlight: back-face culling is opt-in
        bool sun_shadow_cull_front_faces = true; // 3DO sunlight: front-face culling by default
        unsigned int sun_dynamic_shadow_resolution = 256U; // baseline 64..1024
        float sun_dynamic_shadow_pcf_radius = 0.0f; // 0=original 1 bilinear shadow lookup; >0 guarded 4-tap PCF (0..2)
        float sun_shadow_receiver_bias_scale = 1.0f; // A/B contact-gap tuning (0..2)
        float sun_shadow_caster_bias_scale = 1.0f; // A/B shadow polygon offset (0..2)
        unsigned int sun_shadow_resolution = 512U; // near and default far 24-bit depth map
        unsigned int sun_shadow_far_resolution = 0U; // 0 = inherit near resolution
        float sun_shadow_near_pcf_radius = 0.0f; // 0=single HW PCF; >0 four samples
        float sun_shadow_far_pcf_radius = 0.0f; // independent four-sample filter
        float experimental_sun_pcf_intensity_softness = 1.0f; // max multiplier above base near/far radii
        float experimental_sun_pcf_intensity_reference = 2.0f; // sun brightness where base radius is restored
        float sun_shadow_near_distance = 16.0f; // camera-local near cascade, 2..128
        float sun_shadow_far_distance = 128.0f; // outer cascade coverage, 4..512
        float sun_max_distance = 0.0f; // 0=unlimited; else sun light+shadows fade out and stop at this camera distance
        bool enable_decals = true; // type-3 SPR projection; false hides decal SPRs, not native billboards
        bool enable_mesh_collision = false; // experimental JKGM collide=2 Detour (off by default)
        bool use_vanilla_renderer = false; // native EXE bootstrap: skip JKGM hooks
        std::string data_path = "jkgm";
        std::optional<std::string> log_path;
        uint64_t vram_texture_preload_size = 0U;
    };

    std::unique_ptr<config> load_config_file();
}
