# JkGRfxMod configuration additions and changes

This page covers configuration options added or changed by **JkGRfxMod** relative to JkGfxMod. For unchanged display and window settings, use the original JkGfxMod configuration reference. Defaults here are taken from `common/config.hpp`; not every option appears in the sample `jkgm.json`.

## 3DO preparation

`experimental_articulated_3do_persistent_palette` (boolean, default `true`) retains model-space joint palettes for validated idle, frozen and FPS-limited pose bypasses in a separate bounded GPU buffer. The main preview shader composes current camera/Thing placement with the cached joint matrix. Unchanged palettes need no joint-buffer upload. Validated anchors retain packed local palettes and active masks; unchanged placement reuses the compact world pose. The native-indexed world scratch array is only materialized for fallback or static receiver capture. Compact world matrices remain available for collection, culling, lighting and secondary cameras. `PERF articulated_prepared_pose` reports window totals for prepared pose reuse, scratch restoration and CPU timings. Local-palette MDI uses separate Thing-to-view transforms in a reserved transient tail of the palette buffer, indexed by the indirect command; local and camera-space palettes remain separate ordered runs. `PERF articulated_local_draw` distinguishes actual local-palette draws and MDI commands from cache hits. `PERF articulated_persistent_palette` reports reuse, uploads, capacity fallback and retained bytes. Requires the articulated SSBO path.

`experimental_articulated_3do_alpha_mdi` (boolean, default `true`) enables ordered cross-Thing articulated alpha multi-draw indirect on the GL 4.6 draw-parameter path (requires alpha batching and GPU opaque MDI capability). Only consecutive ranges with identical source, material and compatible draw-wide state are eligible; local probes, dynamic lights and incompatible states fall back. `PERF articulated_alpha_batch` reports actual MDI commands and calls.

`experimental_articulated_3do_alpha_batching` (boolean, default `true`) merges consecutive compatible main-camera alpha ranges across joints of the same compact articulated Thing using its existing combined index buffer and joint palette. Preserves exact sorted range order. Lit, sector-crossing, parallax and other incompatible ranges retain their existing path. Set `false` for A/B comparison. `PERF articulated_alpha_batch` samples adjacency barriers, actual cross-joint merges and shared-state reuses; cross-Thing pairs are only potential MDI candidates, not a measured batch count.

`experimental_transparency_debug_mode` (integer, default `0`) is a diagnostic scene-transparency A/B control: `0` preserves rendering; `1` bypasses the *entire scene transparency draw pass* (native and GPU world translucency, cached 3DO/sprite alpha, projected decals, weapon/gun overlay and 3D overlays), retaining the already-rendered opaque composite and the minimal framebuffer/timing state required for post-processing; `2` draws everything normally except the cached 3DO/sprite alpha stage. The ordinary opaque pass still classifies and retains alpha draw ranges in both diagnostic modes, so this measures transparency *draw* cost rather than a full removal of CPU alpha preparation. Camera-Thing/DirectDraw HUD composition happens separately and is not disabled. With `profile_renderer`, `PERF transparent_3do_policy` samples mixed versus blend-only alpha draw-range counts. **For diagnostic use only; do not use in normal gameplay.**

`experimental_3do_animation_fps_limit` (integer, default `0`) enables diagnostic renderer-only pose sampling for eligible non-baked direct 3DO Things (positive values capped at 1000 FPS), independent of screen size. Requires the articulated whole-model and cached-pose options; exact cached poses take precedence. Native-current poses, structural changes, unsupported layouts, and camera/HUD Things retain normal behavior. KEY advancement and native stamps are not modified. Cached-pose verification disables the limiter. `PERF animation_fps_limit` reports refreshes, bypasses and overhead with renderer and articulated profiling enabled. `PERF 3do_admission_success` identifies successful preparation routes (including unshaded skyboxes) once per model pointer and route per level.

`experimental_3do_animation_early_submit` (boolean, default `false`) independently enables the pre-native articulated submission shortcut introduced after commit `834747e`. It is disabled by default while investigating intermittent cross-Thing pose leakage. With this option `false`, the FPS limiter remains functional on the original post-preparation cached-pose path, preserving a controlled correctness A/B without disabling other articulated options. To reproduce the suspected regression, set this option `true` while retaining the same positive FPS limit and model configuration. Startup logs show `animation_early_submit=` and `PERF animation_fps_early` reports shortcut usage.

`experimental_baked_3do` (boolean, default `false`) enables the baked whole-model preparation bypass for eligible static Things without animation or puppet state, after authored model transforms have settled for three seconds. The cached source is guarded by model pose/layout revisions, mesh identity, material readiness and receiver compatibility. Eligibility does not depend on projected size. Animated or changing models retain the articulated or ordinary preparation path; cached-pose reuse is controlled by the existing articulated options. Automatic 3DO LOD and per-mesh impostor configurations retain their own behavior and currently take precedence over baked preparation.

`debug_3do_preparation` (boolean, default `false`) tints main-camera GPU 3DOs in their normal material pass: **red** = live per-mesh, **orange** = live compact articulated, **yellow** = cached pose per-mesh, **green** = cached pose compact articulated, **cyan** = baked geometry. Cached means a successful idle/frozen pose bypass, not verification or cache warmup. A queued articulated packet that is expanded for main-view compatibility uses the per-mesh color. Texture luminance, alpha coverage and scene lighting are retained; post-processing can influence the colors. Independent impostors, sprites, decals, Camera HUD Things, skyboxes and entirely native-only geometry are not tinted. The diagnostic uses no additional geometry pass or framebuffer; instancing still groups compatible draws, but separates different diagnostic routes when enabled. Disable it for performance measurements.

## Native brightness

On the verified JK 2.3 executable, the existing in-game brightness slider controls final display gamma rather than changing the palette used to create 8-bit textures. The native slider and saved setting are retained, including its original gamma table (neutral at the minimum, up to gamma 2.3). No new configuration option is required. Gamma affects menus and the entire gameplay presentation, including both HUD layers, independently of HDR and optional post effects. The original palette remains unmodified, preventing brightness-dependent material replacement hashes. Neutral gamma preserves the original direct presentation path; non-neutral gamma uses one lazily allocated full-resolution staging buffer and final pass, shared with Retro Mode. Retro palette quantization precedes display gamma; exact displayed CMP bytes require neutral brightness. Unsupported executable signatures retain the native behavior. The vanilla-renderer option also retains native brightness.

| Variable | Explanation | Syntax | Default value |
|----------------|------------------------------|--------|---------------|
| `antialiasing` | Adds `FXAA`, a single-sample spatial edge-search filter after tone mapping/bloom and before film grain, trails and HUD. Does not need `samples` or `min_sample_factor`; legacy MSAA/SSAA remain available. `null` disables AA. Scissored presentation falls back to no spatial AA. | `{ "type": "FXAA" }` | `null` (sample config retains MSAA) |
| **use_vanilla_renderer** | At process startup, load the DLL but do not install JkGRfxMod rendering or COG hooks. The native Direct3D renderer must work on your system. This is not a live toggle. | boolean | `false` |
| **profile_audio** | Log which A3D/DirectSound/OpenAL DLLs are already loaded during JK's menus and gameplay, including their paths, and native sound-buffer counts when they change. Does not load DLLs, change playback, or establish whether HRTF is active. Requires `log_path` to persist to disk. | boolean | `false` |
| **fps_limit** | Optional sleep-based gameplay presentation limiter, independent of VSync. `0` disables it; fractional rates such as 59.94 are accepted. Caps real frame throughput without rewriting JK's simulation clock. Menus and the vanilla renderer are unaffected. With VSync enabled, its blocking time counts toward the cap; for standalone pacing use `enable_vsync=false`. Actual FPS can be lower due to render cost or OS scheduling. Restart to change. | number, `0` or 10–1000 FPS | `0` |
| **fast_sector_mode** | Primary sector traversal: 0 native, 1 optimized polygon tests, 2 conservative bounds tests. Both fast modes visit sectors once and reject already scheduled destinations early. | integer 0–2 | `1` |
| **profile_renderer** | Log CPU frame timings and geometry counters (requires `log_path`). Disable for normal gameplay. | boolean | `false` |
| **enable_saber_trails** | Draw a full-bright SideMat fan between the live and time-delayed saber tips, only during native KEY saber-damage marker windows (4=on, 5=off). Requires GPU caching and the verified native polyline hook. Swing state reads JKGM's native jkFlags directly; KEY/COG callbacks are not required. No new MAT is needed. | boolean | `true` |
| **saber_trail_delay** | Temporal delay between the live blade and its following blade edge. Their relative movement expands/collapses the fan; it does not leave a static trail. Seconds, 0.005–0.25. | float | `0.06` |
| **use_gpu_cache** | Enable unified GPU-cached 3DO meshes, ordinary sprites, and SithWorld rendering. Disable for a combined native-renderer comparison. Unsupported geometry may still require native fallback. Replaces the former `use_model_cache`, `use_sprite_cache`, and `world_cache_preview` switches. | boolean | `true` |
| **experimental_world_surface_descriptors** | World vertex A/B modes: `0` = legacy 32B vertex and five live vertex streams; `1` = 24B static XYZ/FP32 UV/surface-index vertex plus 48B descriptor per surface (normal, UV offset, live sector tint and CMP); `2` = same 24B static vertex, compact 32B surface descriptor (normal, UV offset, owning sector index) and shared 32B descriptor per native SithSector (live tint/CMP). Per-vertex Gouraud RGB/light state remain unchanged. Updates main/reflection faces and deduplicates sector updates; per-mesh support falls back from 2 to 1 to 0. Prior booleans remain accepted as aliases `false` → 0, `true` → 1. Requires restart. | integer 0–2 | `2` |
| **enable_gpu_instancing** | Batch compatible cached 3DO groups and sprites. Disable for diagnostics. | boolean | `true` |
| **experimental_bloom_optimization** | Use the optimized bloom pipeline: bilinear filters, hierarchical accumulation and packed RGB buffers where supported. Set false to use the original pipeline; restart to change. Independent of enable_bloom. | boolean | `true` |
| **enable_texture_mipmaps** | Ordinary gameplay material sampling: true uses implicit mip selection; false samples level 0 only. Independent of `enable_texture_filtering` (linear vs nearest). Keeps generated mip chains for explicit reflection roughness, MatCap and utility reads; no menu/post-processing changes. Restart required. | boolean | `true` |
| **texture_mip_bias** | Offset implicit material mip LOD; negative values retain finer texture detail, positive values soften earlier. Ignored with mipmaps disabled. Restart required. | float -4..4 | `0.0` |
| **normal_map_mip_bias** | Additional offset for primary, secondary and clearcoat normal maps; total bias is clamped to -4..4. Experiment with -1 or -1.5 for distant ripples. Ignored with mipmaps disabled. Restart required. | float -4..4 | `0.0` |
| **enable_texture_compression** | Compress eligible albedo textures using BC1 for opaque and BC3 for alpha; retain RGBA8 on unsupported or ineligible uploads. | boolean | `false` |
| **experimental_auto_3do_lod** | Generate GPU LODs for eligible 3DOs without authored LODs. Select the level using projected object radius. | boolean | `false` |
| **lod_bias** | Initial global multiplier for automatic GPU LOD and impostor screen-size thresholds. Higher values reduce detail sooner; zero disables both substitutions. See [LOD bias](lod_bias.md). | finite nonnegative float | `1.0` |
| **gpu_3do_auto_lod_lod1_radius_px** | Enter LOD1 when the whole Thing's authored model bounding-sphere **radius** projects below this many internal-screen pixels. One LOD level is shared across all hierarchy meshes, regardless of limb sizes. Higher thresholds simplify closer to the camera. Used in automatic mode with hysteresis; must exceed LOD2, maximum 4096. | float | `90.0` |
| **gpu_3do_auto_lod_lod2_radius_px** | Enter LOD2 when the whole Thing's authored model bounding-sphere **radius** projects below this many internal-screen pixels. Every hierarchy mesh shares this selection. Both thresholds require `1 <= LOD2 < LOD1 <= 4096` and have hysteresis. | float | `28.0` |
| **gpu_3do_auto_lod_debug_mode** | Debug selection for all main-camera 3DO meshes regardless of projected radius: `0` = automatic, `1` = original GeoSet 0, `2` = generated LOD1, `3` = generated LOD2. Any mesh that cannot simplify without disappearing retains its source geometry. The whole-object floor applies even in forced debug LOD modes. Effective with `experimental_auto_3do_lod=true`. | integer, 0–3 | `0` |
| **gpu_3do_auto_lod_generation_budget** | Number of new CPU LOD variant generation attempts per frame. `0` = unlimited (use to measure raw generation cost); default `1` amortizes CPU spikes across frames. Higher numbers increase throughput. Cached variants do not consume budget; this does not restrict mesh eligibility or visual quality. | integer, 0 = unlimited | `1` |
| **gpu_3do_auto_lod_min_object_triangles** | Minimum total triangles across all currently collected GPU hierarchy meshes of one owning SithThing after automatic LOD. Default `12` keeps an ordinary standalone 12-triangle box unchanged; **not a per-mesh minimum**. If the proposed result falls below the floor, the entire Thing retains its source geometry. Exact closed 12-triangle cuboids are also recognized by shape and never decimated, including when one cube is part of a larger Thing. `0` disables the whole-object floor. The count uses visible staged meshes (not unseen/culled model nodes), and the floor is an accept/reject check, not an exact triangle target. Requires restart. | integer 0–1000000 | `12` |
| **experimental_3do_occlusion_culling** | Use asynchronous main-camera occlusion queries to skip hidden cached models and ordinary sprite quads. Includes early native model submission skips using confirmed GPU query results. | boolean | `false` |
| **gpu_3do_occlusion_proxy_mode** | Occlusion proxy shape: `0` = 3D box, `1` = nearest-depth screen rectangle, `2` = center-depth screen rectangle. | integer, 0–2 | `0` |
| **gpu_3do_occlusion_query_budget** | Maximum new Thing/sprite queries per frame; `0` removes the submission budget. | integer, 0–256 | `128` |
| **gpu_3do_occlusion_debug_view** | Visualize issued proxy tests: `0` = off, `1` = wireframes, `2` = filled translucent proxies. | integer, 0–2 | `0` |
| **gpu_3do_occlusion_min_triangles** | Minimum triangle count for model occlusion queries; ordinary sprites bypass this threshold. | integer, 0–50000 | `0` |
| **experimental_planar_thing_discovery** | Log independent 3DO discovery and pose-readiness diagnostics for reflection cameras; does not draw captures. | boolean | `false` |
| **enable_reflection_capture** | Enable realtime Shared, Cube and Planar capture/sampling. Explicit COG `CaptureEnvMap` remains independent. | boolean | `true` |
| **enable_reflection_probes** | Enable dedicated Cube Thing probes and Planar world captures. Disabled modes use camera-centered Shared capture. | boolean | `false` |
| **reflection_capture_resolution** | Baseline `N` for Cube/Shared faces; Planar uses `N` pixels on its shorter side. | integer 32–1024 | `128` |
| **reflection_capture_update_interval** | Minimum seconds between completed realtime reflection refreshes; `0` allows refresh each frame. | float 0–60 | `0.0` |
| **envmap_capture_face_resolution** | Resolution `N×N` for each one-shot `CaptureEnvMap` view; result is `4N×2N`. | integer 32–1024 | `128` |
| **reflection_probe_max_owners** | Maximum independently retained Thing-local Cube probes. | integer 1–16 | `4` |
| **reflection_probe_max_distance** | Thing-distance limit for dedicated Cube captures; Shared preserves distant LEVELGEO Things. World surfaces and sky have no limit; `0` disables the Thing limit. | float: `0` or 4–4096 | `64.0` |
| **render_multithreading_mode** | CPU visibility workers: 0 = off; 1 = reflection captures only; 2 = reflection captures and eligible main-camera 3DO visibility. Native JK/COG logic and GL submission remain on the render thread. Small workloads and failed dispatches retain serial fallback. Restart to change. | integer 0–2 | `1` |
| **render_worker_threads** | Background visibility workers (the render thread also participates). Used in modes 1 and 2. | integer 1–5 | `5` |
| **experimental_half_res_fluid_sprites** | Render compatible Fluid sprites at half resolution before compositing into the transparency pass. | boolean | `false` |
| **fluid_sprite_layer_budget** | Maximum surviving fluid SPR layers per half-resolution pixel using stencil. `0` means unlimited. Effective only with the half-res option; values 0–255 (e.g. 8, 16, 32). Early stencil shader rejection is driver dependent on GL 3.3. | integer | `0` |
| **enable_gpu_camera_hud** | Render Camera-type HUD 3DOs through the post-processing-exempt GPU path. Set `false` for native HUD diagnostics. | boolean | `true` |
| **enable_native_fallback** | Preserve native mixed world batches when GPU world rendering is active. Set to `false` to isolate the cached world and expose unsupported/missing faces; ordinary native fallback Things in those batches may also be hidden. | boolean | `true` |
| **gpu_pixel_lighting** | Evaluate dynamic Thing lights per pixel on GPU-cached world and 3DO geometry; disabled uses native Gouraud lighting. | boolean | `false` |
| **enable_baked_overbright** | Allow authored vertex, ambient and ExtraLight values up to 2 rather than clamping each source at 1. | boolean | `true` |
| **enable_spotlights** | Enable COG-controlled MAT-textured spotlights on eligible world and 3DO receivers (up to four active lights). | boolean | `false` |
| **spotlight_shadow_resolution** | Width and height of the spotlight shadow depth map. Higher values sharpen shadow edges and use more video memory; accepted range is `64..1024`. Takes effect when the shadow map is created. | integer | `256` |
| **enable_spotlight_shadows** | Enable spotlight shadow casting and receiving with a configurable depth map. | boolean | `false` |
| **experimental_sun_sky_caster_pruning** | Conservatively omit static world shadow casters that cannot overlap a visible sky aperture. Requires sun sky aperture sampling. | boolean | `false` |
| **experimental_sun_sky_aperture** | Gate direct sunlight through eligible sky-flagged world apertures, limiting sun contributions inside enclosed areas. | boolean | `false` |
| **enable_sun_shadows** | Enable directional sun shadow cascades for static world and eligible Things. Sunlight requires a positive COG `SetSunInfo` intensity. | boolean | `false` |
| **enable_sprite_shadows** | Enable sun-shadow casting for eligible cached sprite quads globally. Requires `enable_sun_shadows` and `use_gpu_cache`. Does not affect sprite shadow reception. | boolean | `false` |
| **sun_shadow_cull_back_faces** | Cull back-facing 3DO polygons in sunlight shadow maps. | boolean | `false` |
| **sun_shadow_cull_front_faces** | Cull front-facing 3DO triangles (keeping back faces) in sunlight shadow-map rasterization; now the default based on in-game testing. Mirrored winding is handled. May reveal artifacts on open/thin or distant sloped geometry; test with receiver/caster bias settings before altering global shadow filtering. Back-face culling remains selectable. | boolean | `true` |
| **enable_sun_dynamic_shadows** | Capture eligible moving Things into a directional sun shadow atlas in addition to world cascades. | boolean | `false` |
| **sun_dynamic_shadow_resolution** | Width and height of each of eight 4x2 atlas depth tiles, range `64..1024`. Total atlas dimensions are 4× by 2× the tile size. Defaults to `256`; `512` quadruples the dynamic atlas pixels. Independent of cascade resolution. | integer | `256` |
| **sun_dynamic_shadow_pcf_radius** | Moving-Thing sun shadow filtering: `0` = hardware bilinear comparison; positive values use tile-guarded four-tap PCF. | number | `0.0` |
| **sun_shadow_receiver_bias_scale** | Scale shadow-map receiver bias on sun cascades and moving-Thing atlas. Smaller values reduce contact gaps but may create acne. | number | `1.0` |
| **sun_shadow_caster_bias_scale** | Scale caster polygon depth bias for sun shadow maps, including moving Things. | number | `1.0` |
| **sun_shadow_near_distance** | Camera-local near sun cascade coverage in JK units, range `2..128`. Smaller extents increase nearby shadow texel density at the same map resolution but transition to the far map sooner. Test `8` versus `16`. | number | `16` |
| **sun_shadow_far_distance** | Camera-local far sun cascade coverage in JK units, range `4..512`. Must exceed `sun_shadow_near_distance`. Smaller extents improve distant cascade detail at the cost of shorter shadow reach. Test `64` versus `128`. | number | `128` |
| **sun_max_distance** | Maximum camera distance for added sunlight and its shadows in JK units; `0` means unlimited. | number | `0` |
| **sun_shadow_update_interval** | Minimum seconds between static sun cascade validation passes; `0` checks each frame. | number | `0.0` |
| **sun_shadow_resolution** | Width and height of the NEAR 24-bit sun depth map and, by default, the FAR map. Range `64..4096`. Both cascades retain separate static depth caches. Resolution never changes either cascade's world-space reach. | integer | `512` |
| **sun_shadow_far_resolution** | Far shadow-cascade depth resolution; `0` inherits the near cascade resolution. | integer | `0` |
| **sun_shadow_near_pcf_radius** | Near cascade PCF radius in texels; `0` uses one hardware-filtered shadow comparison, positive values use four taps. | number | `0.0` |
| **sun_shadow_far_pcf_radius** | Far cascade PCF radius in texels, independent of the near cascade. | number | `0.0` |
| **experimental_sun_pcf_intensity_softness** | Scale sun shadow filter softness with directional sun intensity. | number | `1.0` |
| **experimental_sun_pcf_intensity_reference** | Directional sun intensity at which adaptive shadow filters use their base radius. | number | `2.0` |
| **enable_default_specular** | Apply subtle direct-light specular to compatible GPU materials without authored specular settings. | boolean | `false` |
| **default_specular_strength** | Direct-light GGX strength for unconfigured GPU-cached MATs while `enable_default_specular=true`; zero disables the fallback. Does not change authored strengths or enable environment reflections. Range `0..1`. | number | `0.25` |
| **default_specular_roughness** | GGX roughness for unconfigured GPU-cached MATs while `enable_default_specular=true`; high values produce broad, subtle highlights. Range `0..1` (GGX clamps an effective minimum of 0.08). | number | `0.85` |
| **enable_gpu_mat_warmup** | Request deferred native MAT uploads for GPU geometry that references material cels not yet resident. | boolean | `true` |
| **enable_dynamic_light_specular** | Produce GPU-cached world/3DO specular highlights from native Thing point lights; compatible colored Thing lights affect highlight hue. | boolean | `false` |
| **enable_hdr** | Enable HDR tone mapping and optional automatic exposure. | boolean | `false` |
| **auto_exposure_sensitivity** | Controls the strength of automatic scene-adaptive exposure (0=fixed, 0..2=adaptation); bright regions, including a flashlight cone in a dark room, now influence the meter while isolated hotspots are limited. Bright adaptation is faster than dark adaptation, with at most +1.25 EV dark boost. Only active with enable_hdr=true. | number `0..2` | `0.4` |
| **hdr_exposure_compensation** | Fixed EV offset to brighten/darken the HDR image independently of adaptation; +1 doubles linear exposure. Does not change true black. | number `-3..3` | `0.0` |
| **hdr_shadow_softness** | Independent filmic shadow toe. `0` uses original crisp ACES shadows; higher values progressively soften dark regions. Applies to both color mapping styles. | number `0..1` | `0.3` |
| **hdr_color_crispness** | `0` retains hue-consistent luminance-first tone mapping; `1` uses the older punchier per-channel ACES mapping, with intermediate blends. Independent of shadow softness; strongest values may shift hues. | number `0..1` | `0.6` |
| **enable_reflections** | Master switch for replacement-renderer material reflections. Disabling also skips environment-reflection sampling where supported. | boolean | `true` |
| **retain_hom_pixels** | Preserve the previous scene color in uncovered opaque pixels, matching Jedi Knight HOM behavior. | boolean | `true` |

### Additional runtime and diagnostic settings

These additional options are also accepted by the configuration parser.

| Setting | Effect | Default |
| --- | --- | --- |
| `debug_reflection_mode` | Display the camera-centered reflection capture fullscreen: `off`, `cube` or `shared`. Missing capture pixels appear black. | `off` |
| `enable_post` | Master switch for renderer post-processing effects. | `true` |
| `enable_color_grading` | Apply the optional game resource `misc/lut/dflt.lut` (PNG-encoded 3D LUT); see [Color grading](color_grading.md). | `true` |
| `enable_sun` | Enable additional COG-controlled directional sunlight; independent of `enable_sun_shadows`. | `true` |
| `experimental_sun_caustics` | Project procedural sun caustics through eligible Fluid world and 3DO surfaces. Requires sunlight and sun shadows. | `false` |
| `enable_blur` | Enable distance/peripheral spatial blur effects where configured by COG. | `true` |

| `enable_trails` | Enable temporal frame blending/trails where configured by COG. | `true` |
| `enable_fog` | Enable radial exponential fog from COG settings. With start=0, end is the approximately 90% attenuation distance; start increases the soft reach. Orthographic captures use forward distance. | `true` |
| `retro_mode` | Quantize the final image to the classic CMP palette (without dithering). | `false` |
| `camera_hud_depth_sort` | Sort translucent Camera-type HUD geometry by depth; disable to preserve authored order for diagnostics. | `true` |
| `spotlight_shadow_angle_bias_scale` | Increase spotlight shadow receiver bias at grazing angles; `0` uses the base bias. Range `0..2`. | `0.0` |
| `enable_decals` | Enable geometry-projected sprite decals. | `true` |
| `enable_mesh_collision` | Enable patched JKGM type-2 3DO mesh collision handling. | `false` |
| `world_cache_fluid_debug_mode` | Fluid diagnostics for GPU-cached world materials (`0` is normal rendering). | `0` |
| `enable_normal_mapped_diffuse` | Use mapped normals for added direct lighting on GPU-cached world and 3DO materials. | `false` |
| `restore_cmp_lights` | Restore indexed fullbright MAT pixels on compatible GPU-cached rendering paths. | `false` |
| `enable_sector_crossing_lighting` | Localize sector RGB tint to GPU world geometry and Things, and apply light/CMP/tint transitions across sector boundaries to GPU 3DOs. False preserves native camera-sector tint and disables crossing; ordinary per-sector CMP color is unchanged. Requires restart. | `true` |
| `experimental_sector_crossing_vertex` | Select sector lighting per vertex (smoother interpolation) rather than per fragment; requires sector crossing lighting. | `true` |
| `profile_renderer_verbose` | Enable detailed renderer diagnostics in addition to the regular performance counters. | `false` |

HDR-aware bloom uses exposed linear scene luminance and composites before tone mapping.


## Sky eligibility and no-sky levels

COG sunlight and its shadow passes are suppressed in worlds with **no eligible
sky surfaces**, even when scripts set sun intensity. A surface is eligible
when it has sky flags 0x200/0x400 **and no adjoin pointer**. GeoMode does not
affect eligibility: invisible (GeoMode 0) non-adjoin sky faces remain valid
openings for custom 3DO skyboxes, while sky-flagged adjoins do not. The same
rule controls the sky aperture and sky-first coverage measurements. Sun COG
values remain stored for later levels. Native surface-table read failures
conservatively leave sunlight enabled rather than disabling it by accident.

## Sprite sunlight and shadowing

Cached world sprites receive direct sunlight and sample existing sun shadow maps,
including alpha-blended smoke (normal or Fluid) and alpha-cutout vegetation,
without adding shadow casters. Fluid smoke receives sunlight on its diffuse RGB
before the existing depth-based absorption, with its alpha equation unchanged. Camera-type sprites and sprites with ThingFlag `0x20` remain exempt.

**Sprite casting is off by default.** Set `"enable_sprite_shadows": true`
in `jkgm.json` to enable it globally. Casting requires `use_gpu_cache`,
`enable_sun_shadows`, a resident MAT, and an eligible opaque/cutout ordinary
sprite (types 0, 1 or 2). Projected decals, flares, Camera HUD Things,
ThingFlag `0x20`, and partially transparent sprite instances do not cast.
The switch controls only casting; normal sprite shading and shadow reception
are unaffected. No sprite-specific COG verbs or per-Thing shadow state are
required.


GPU mesh mutation tracking and adaptive HUD dirty-rectangle updates operate automatically. GPU caching, Camera HUD, sprite instancing, MAT warmup and native fallback remain individually configurable.


### Standard sunlight shadow optimizations

When `enable_sun_shadows` is enabled, the following optimizations are always
active without configuration switches: stable cascade projection reuse (only
while the entire camera frustum remains inside the cached projection), cached
static world/stationary-3DO depth layers, compatible repeated-mesh shadow
instancing, and adaptive per-Thing dynamic atlas tiles when
`enable_sun_dynamic_shadows` is also enabled. The static layers automatically
fall back to full-cascade redraws when the extra framebuffers cannot be used.
Animated world geometry must invalidate the static shadow cache when its geometry changes.

Keep `sun_shadow_resolution`, `sun_dynamic_shadow_resolution`, near/far
cascade distances, shadow depth biases, and the shadow enable switches for
quality/performance tuning.

### Fast sector visibility and profiling

 `fast_sector_mode` (default `1`) selects primary sector visibility traversal for the main and reflected cameras (restart required):

- `0`: original native recursive portal traversal, for compatibility and diagnostic comparisons.
- `1`: visit each sector once against the original camera frustum; early rejection of already scheduled destinations and conservative polygon outcodes are built in. Ambiguous polygons use native clipping.
- `2`: same queue and early duplicate rejection, using conservative camera-space portal bounds instead of polygon outcodes, with native clipping for ambiguous/unsupported inputs.

Planar, shared cube, per-Thing cube and explicit EnvMap captures honor the same mode: 0 retains independent inherited portal windows; 1 uses the capture camera's original aperture with polygon outcodes; 2 uses conservative camera-space portal bounds. Both fast modes process each reachable sector once, skip scheduled destinations early, and retain exact reflected polygon clipping for near/marginal cases. Existing receiver/eye seeds, live adjoin reads, nearby-sector Thing expansion and fail-open behavior are unchanged. No native camera list is reused. Capture logs include the mode, sector visits, duplicates skipped and exact polygon clips. Mode 2 may admit extra geometry relative to mode 1. The reflection graph does not share the native 5000-sector array limit.

The older `experimental_native_sector_visibility_mode` key remains a migration alias if the new key is absent. Legacy mode 3 maps to mode 1; invalid values select mode 0. Old early-duplicate and outcode switches are ignored: they are intrinsic to the relevant modes. Clip memoization (root-local and temporal), aperture-history audit, connectivity-only traversal and pre-transform world-space bounds experiments are retired from configuration. The unconfirmed `experimental_native_visibility_prepared_frustum` option remains opt-in (default false, mode 2 only).

Both fast modes share the original camera frustum, avoid child frustum construction, and use native first-visit sector/Thing list insertion, light collection and sighted COG dispatch. The native secondary Thing walk is unchanged. Queue order, sector visibility, Thing eligibility, lights and COG behavior can differ from native; these modes trade culling precision for scalability. A perspective root with distance limiting disabled and a valid contiguous world sector table of at most 5000 sectors is required, otherwise the original traversal is used. The 5000 limit respects the native Thing/visible arrays. Native early-duplicate patch verification failure leaves the remaining fast traversal available and logs a warning; core layout verification failure falls back to native traversal. With profiling enabled, `PERF native_visibility simple` reports processed roots, fallbacks, queued sectors, duplicate requests, native clips and bounds tests; mode 1 outcodes retain sampled native replay verification. `PERF native_visibility lists` reports actual native world/Thing-sector list sizes and primary light candidate counts.

Set `experimental_native_visibility_profiling` to `true` (default `false`) for native sector visibility traversal, secondary Thing/light discovery, dynamic-light build and portal clipping diagnostics. The `PERF native_visibility` lines report root CPU timings and counts from five verified JKGM hooks. Secondary Thing recursion is measured, but its inlined outer sector/adjoin scan is not separately timed. Repeated visits are not necessarily redundant; clipped polygons with fewer than three vertices may still be traversed by the original near-plane rule. No traversal decisions are changed. Timings include instrumentation overhead and are independent of `profile_renderer`. Portal clipping is counted, not separately timed, because sampled per-call timing was biased by clock overhead.



### Experimental GPU group visibility (OpenGL 4.3+)

`experimental_gpu_visibility_audit` defaults to `0` (off). Existing modes 1–3 continue to audit mesh bounds. Mode `4` compares main-camera group frustum and backface decisions against the existing CPU predicates; mode `5` executes the same group compute shader without the CPU group reference loop. Both modes are diagnostic only: ordinary rendering, material resolution, alpha ordering, occlusion and reflections are unchanged. The existing CPU-composed model-view, whole-mesh acceptance and local eye are reused to isolate group tests. Group descriptors and original face planes are cached by immutable geometry ownership. Results remain in an SSBO; only aggregate counters are read after a completed fence. Edge-on or numerically uncertain groups remain visible.

Use `profile_renderer: true` and inspect `PERF gpu_group_visibility`: compare `gpu_only_rejected` (unexpected culls), `cpu_only_rejected` (conservative GPU keeps), `reason_mismatch`, `invalid_results`, `failures`, `busy_skips`, `prepare_us_per_dispatch`, `reference_us_per_dispatch`, `submit_us_per_dispatch`, and `gpu_us_per_sample`. This audit compares geometric predicates, not final draw membership or material eligibility. Mode 5 measures diagnostic overhead, not the speed of a replacement renderer.

Mode `6` isolates the overhead of GPU group visibility without result consumers: a compile-time write-only shader variant runs the same predicates as modes 4–5 but has no reference buffer, reduction, atomics or diagnostic counter clear. No result readback, GPU timestamp queries or post-dispatch memory barrier are issued. Three fenced slots reuse capacity-grown output buffers and persistently mapped coherent instance buffers when supported (otherwise reusable mutable storage with subdata uploads). Busy slots are skipped, never waited on. `PERF gpu_group_visibility` reports submitted work, fence completions, CPU costs, allocations and upload-path counters, not verified visibility or GPU time. Compare mode 6 with mode 0 on the same build/settings. This diagnostic does not change actual drawing or remove the CPU collection pass. A future draw consumer must use its appropriate memory barrier.

### Experimental GPU-driven opaque model groups

`experimental_gpu_opaque_groups` (default `false`) uses OpenGL 4.4+ compute, SSBO instance storage, persistent mapped buffers and indirect draws for already anchored, compatible ordinary opaque model batches. Fully frustum-contained mesh instances after the first CPU anchor are collected once per exact class; the GPU performs conservative group backface tests, stably compacts context IDs in original source order, merging interleaved CPU seeds by precomputed rank when necessary, and writes indirect instance counts. Cold meshes, unsupported states, capacity failures and busy slots retain CPU collection. Alpha, reflections, decals, HUD and shadows are unchanged. Requires `experimental_ssbo_instance_buffer: true`, `enable_gpu_instancing: true`, `experimental_gpu_visibility_audit: 0` and serial main collection (`render_multithreading_mode` 0 or 1). No GPU result readback. Ordinary range/triangle counters omit deferred GPU members; `PERF gpu_opaque_groups` reports real indirect calls, planned work, fallbacks and buffer allocations. Compare against the same build with the flag off.

`experimental_gpu_opaque_group_tiled_compaction` (default `true`, only when GPU opaque groups are enabled) selects stable 256-candidate tiles with two workgroup barriers per tile and a no-scan path for plane-free groups. `false` selects the original 64-candidate scan for same-build A/B tests. A tiled shader compilation failure retries the original shader. The selected variant is logged as `compaction=tiled256` or `compaction=scan64`; visibility predicates, CPU-seed merge, graphics ABI and fallback rules are unchanged.

`experimental_gpu_group_verify_output` (default `false`, diagnostic only) synchronously reads GPU-generated indirect commands and membership IDs before drawing in both opaque and shared reflection group compute. Checks exact index/count/base fields, bounded instance counts and finite integral in-range IDs. Logs each dispatch's workload before submission; invalid output disables the affected compute pipeline for the current GL context and replays via CPU fallback. This is expensive, alters scheduling, and cannot prevent a hang inside compute itself. Leave disabled for normal play and benchmarks.

`experimental_gpu_opaque_group_sparse_upload` (default `false`) independently skips CPU initialization and upload of GPU-owned membership texels. It preserves all logical buffer offsets and full reserved capacity, uploads transforms and conventional/CPU-prefix membership, and leaves interleaved lists entirely to compute. The existing fence and graphics memory barriers are unchanged. `membership_upload_bytes`, `membership_reserved_bytes` and `membership_copy_spans` in `PERF gpu_opaque_groups` are cumulative successful-dispatch staging counters; they exclude other SSBO inputs. Reserved capacity is not reduced. Compare with the switch off while keeping the compaction variant fixed.

`experimental_gpu_opaque_group_plane_cache` (default `false`) caches immutable face-plane tables by exact geometry pointer and weak ownership, deduplicating across material/state classes and frames. Jobs retain the same plane offset/count ABI, with bounds validated against the original geometry. Each of the three existing fence-protected plane buffers copies the table only when its generation changes. Cache capacity is bounded to 1,048,576 planes (or the supported storage limit) and 16,384 geometry entries; a capacity miss restores CPU membership for that job and schedules a reset before the next collection, never during job construction. No material/state, index-buffer offsets or instance data are cached across frames. `PERF gpu_opaque_groups` reports cached planes, cache hits/misses/resets/capacity fallbacks and plane upload/skip/byte counters. Independently test with either compaction and upload mode.

`experimental_gpu_opaque_group_mdi` (default `false`) selects the GL 4.6 core draw-parameter variant of the 3DO preview shader, when GPU opaque groups, SSBOs, and multi-draw indirect are available. Each compute command supplies its own membership texel offset through `baseInstance`. Compatible consecutive commands (same actual CPU seed instance/context, material, policy, face state and contiguous command indices) are submitted together, up to 256 per call; others remain individual indirect commands. No draw reordering, cross-mesh batching, material table, or reflection changes. `GL_GPU_OPAQUE_MDI` reports availability; `PERF gpu_opaque_groups` reports cumulative `mdi_calls`, `mdi_commands` and `mdi_saved_calls` (`draws` remains the logical indirect command count). The opt-in preview shader uses GLSL 460; disable this switch to revert to the previous shader and command path. Ordinary instanced draws continue to use their uniform offsets.

`experimental_reflection_ssbo_large_batches` (default `false`) raises the shared reflection capture instance chunk limit from 24 to 1024 only after a successful SSBO upload/bind. The original uniform limit, bucket eligibility, selected ranges, member order, shader and fallback remain unchanged. Captures report `large_instance_chunks`, `instance_chunks_saved` and `max_instance_chunk` (per capture refresh, summed across faces except the maximum). This can reduce repeated material setup and indirect/direct submissions for large exact-visibility buckets; it does not move visibility selection to compute yet.

`experimental_gpu_reflection_groups` (default `false`) enables compute-driven shared cubemap group submission (GL 4.6, capture SSBO support, reflection worker prepass). Compatible resident mesh instances are batched across a face, preserving group order within each class. The reflection-only compute shader generates compact membership and MDI commands in a separate 12-slot fenced stream, with bounded allocations and validated job ranges. Material runs use the capture pass's established alpha-test rules. Cold meshes, unsupported materials, busy slots and failed preparation replay the original CPU path. Equal-depth ties between Things may differ. Ordinary reflection logical range counters omit GPU-generated memberships; no GPU readback is used. This does not affect planar, individual probes or explicit EnvMap captures.

`experimental_gpu_reflection_frustum` (default `true`, requires `experimental_gpu_reflection_groups`) permits partially frustum-contained meshes that are fully inside the existing radial limit. Their group bounds are tested conservatively in the independent reflection compute shader. Fully contained classes retain the existing fast path. Partial radial containment stays on CPU unless the separate radial experiment is enabled. Disable this option to retain GL28 eligibility without disabling reflection compute. `SHARED cube` reports `gpu_group_partial_frustum_meshes` and `gpu_group_partial_frustum_jobs` in addition to the existing compute counters.

`experimental_gpu_reflection_radial` (default `false`, requires `experimental_gpu_reflection_groups`) additionally defers meshes intersecting the existing radial cutoff. It retains whole-mesh CPU rejection, uses each instance's original distance limit, and tests the nearest point on its camera-space group enclosure with conservative rounding slack. Radial-only jobs skip the frustum test if the whole mesh was accepted; jobs intersecting both boundaries require the frustum option too. Disabled by default to preserve the GL29 test baseline. `gpu_group_partial_radial_meshes` and `gpu_group_partial_radial_jobs` report submitted coverage (may overlap the frustum counters). No main-camera or probe-range settings are changed.

`experimental_gpu_reflection_plan_cache` (default `true`, requires `experimental_gpu_reflection_groups`) retains immutable group index ranges and authored material runs across shared captures, keyed by geometry lifetime, solid override and resident index layout. Live material checks, instance membership, frustum/radial classification, and generation-dependent plane/bounds offsets remain dynamic. Bounded to 1024 entries and 32768 group ranges; misses or oversized meshes never change eligibility. `gpu_group_template_hits`, `gpu_group_template_misses`, `gpu_group_template_resets`, `gpu_group_template_oversize`, `gpu_group_template_entries` and `gpu_group_template_ranges` report cache activity. Disable for comparison against GL30's original planner.

`experimental_gpu_reflection_cpu_list` (default `true`, requires shared reflection group compute and worker visibility) snapshots base eligibility and native owner sectors for the current refresh, folds whole-mesh rejection accounting into the face planning scan, and replays only remaining meshes not owned by a successful dispatch. Original CPU ordering and fail-open behavior for unknown sectors or unready visibility are retained. No material or native sector cache survives a refresh. Already validated material runs are not checked twice. Disable for the GL31 traversal path. `gpu_group_cpu_list_candidates`, `gpu_group_cpu_list_rejected`, `gpu_group_cpu_list_ineligible`, `gpu_group_cpu_list_draws` (collector invocations, not GL draws), `gpu_group_cpu_list_owner_reads` and `gpu_group_cpu_list_prepare_us` report the sampled refresh. Preparation is included in visibility CPU time; list construction is included in plan/pack.
