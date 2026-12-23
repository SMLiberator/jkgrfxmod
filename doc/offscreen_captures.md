# Reflection and camera captures

JkGRfxMod supports realtime reflection captures and two one-shot COG image captures. All capture cameras use independent world/3DO geometry, without changing the active Jedi Knight camera.

## Realtime reflection modes

| Material `reflection_mode` | Capture |
| --- | --- |
| `shared` | Camera-centered, six-face cubemap reused by eligible world and 3DO materials. |
| `cube` | Six-face cubemap centered on a reflective Thing. |
| `planar` | Mirrored perspective capture for eligible world surfaces such as flat water and mirrors. |
| `screen` | Screen-space reflections from the completed opaque frame, when enabled. |
| `envmap` | Authored or COG-controlled environment map; no realtime probe required. |

`enable_reflection_capture` enables realtime captures. `enable_reflection_probes` enables dedicated Cube and Planar captures; when disabled, eligible materials use the Shared cubemap. `enable_reflections` remains the master reflection switch. `CaptureEnvMap` is an independent on-demand command.

`reflection_capture_resolution` sets the Cube/Shared face width and height, and the shorter edge of Planar captures. `reflection_capture_update_interval` sets the minimum seconds between complete realtime probe updates; a zero value updates as often as the renderer allows. Previously completed images remain available between refreshes.

Dedicated Cube probes use `reflection_probe_max_distance` for world geometry and reflected Things. Shared uses the gameplay `SetRenderDistance` radius for world geometry and Things, including LEVELGEO; ordinary Things still respect the configured local probe limit as well. Zero disables the corresponding limit. Sky is exempt, and explicit global EnvMap, CameraToMat and impostor captures are not affected. Probe owners and eligible attached assemblies are excluded from their own local captures.

The distance origin is the actual capture camera position. Capture model bounds use the main-camera depth reject/accept thresholds before evaluating the squared radial bounds for the remaining candidates (including parallel and GPU group visibility). World bounds are classified once per cubemap, rather than six times, before staging; partial bounds in both world and model paths are clipped per fragment using depth reject, depth accept, then squared radial distance. Fully accepted geometry does not need the fragment test.

Secondary cameras use independent portal/frustum visibility, native Thing pose acquisition and JK sky-aperture rendering. Independent 3DO acquisition uses the same root-reachable, child/sibling DFS and amputation rules as native model drawing: disconnected nodes never contribute mesh draws, meshless reachable ancestors retain their descendants, and the root is unconditional. This applies with or without baked geometry, including EnvMap and CameraToMat. The reflection profile's `disconnected_mesh_nodes_skipped` counts previously considered mesh-bearing disconnected slots skipped during successful ordinary acquisition (window totals for Shared); baked substitutions bypass this enumeration entirely. If a direction has no captured geometry, material shaders can retain the EnvMap fallback. Camera HUD elements and unrelated presentation/postprocessing passes do not appear in the captures.

When `experimental_baked_3do` is enabled, realtime Shared, Cube and Planar captures can reuse an already verified, stable whole-model source from the main view. Each capture still discovers its own Things and reads their current world placements and sector lighting. Animated, amputated, faded, mismatched or unwarmed models use ordinary native pose acquisition. EnvMap and CameraToMat retain their existing acquisition route. Set `experimental_reflection_baked_3do` to `false` to compare against the previous acquisition path without disabling main-view baked models. This subordinate switch defaults to `true`. Complete uncut baked Things submitted by the main view can reuse their source proof and unchanged world transform in the immediately following capture frame. A capture first independently proves each source, then checks each Thing's live owner, model/GeoSet, cuts, animation/freeze state, opacity and current revisions before using the frame-local record. Sector lighting and visibility remain capture-local; moving placements are recomposed. `baked_main_reuse_hits` counts successful shared Thing proofs, and `baked_main_transform_hits` counts the subset also reusing the exact world transform. Unmatched Things use ordinary independent baked acquisition.

Realtime captures also borrow the complete world-joint palette of a successfully submitted compact articulated main-view packet, when the direct packet path is enabled. The packet owns the existing pose; no duplicate palette is retained. Only the immediately consumed frame, known main root placement, live owner/model/GeoSet, hierarchy and pose revisions, puppet/freeze/allocation identity and exact current active drawable coverage qualify. This includes cached idle/frozen and FPS-limited main poses without requesting a second native evaluation, even for joints culled by the main camera. A missing or incompatible packet (including a native-current pose of uncertain placement) falls back to independent acquisition. Geometry/MAT validation, sector lighting and capture visibility remain independent. Offscreen-only Things, shadow captures, EnvMap and CameraToMat keep the previous behavior. Profile counters `articulated_pose_attempts`, `articulated_pose_hits`, `articulated_pose_joints`, `articulated_cached_pose_hits` and `articulated_limited_pose_hits` are window totals for Shared; cached/limited hits are subsets of total hits.

Shared profiling reports `baked_attempts`, `baked_hits`, `baked_memo_hits` (positive proofs), `baked_source_checks`, `baked_reject_memo_hits` and `baked_us`. Deterministic source incompatibilities are memoized for the same exact plan and revision identity within one capture only; live Thing checks and transient read/source/material failures are not negatively cached. With `profile_renderer`, `PERF reflection_baked_model` reports the top 12 models by rejection count every 120 frames, distinguishing single/merged hits and individual rejection reasons (including drawable coverage, mesh mapping, draw order and one-sided nonplanar groups). Model names are diagnostics only; cloned models are distinguished by pointer.

See [planar reflections](planar_reflections.md) for surface selection and receiver details, and [configuration changes](config.md) for capture settings.

## `CaptureEnvMap(sourceThing, fadeTime)`

This COG command takes one environment photograph from a Thing's world-space position. It captures six 90-degree views, converts them to an HDR equirectangular texture, then makes the result available as the global EnvMap.

- `envmap_capture_face_resolution` sets the size of each cube face. An `N×N` capture yields a `4N×2N` global image.
- `fadeTime` is measured in seconds after the complete image becomes available; zero replaces the global map immediately.
- A new request during an ongoing fade continues from the currently displayed blend, without a black frame.
- Authored per-MAT environment maps and material strength, roughness and metalness are preserved. Explicit MAT overrides retain their priority.
- Capture requests are one-shot and use eligible static scene geometry, visible sky and the source position copied at request time.
- `SetGlobalEnvMap` or `ResetGlobalEnvMap` replaces the generated global override.

Example:

```c
CaptureEnvMap(player, 1.5);
```

## `CameraToMat` and `CameraToMatEx`

`CameraToMat(cameraThing, targetMat, FOV)` and `CameraToMatEx(cameraThing, targetMat, FOV, mode)` capture a single image from a Thing's position and orientation, replacing **only the selected MAT's albedo image**. The source is read when the queued capture executes, **not synchronously with the COG call**; do not destroy the camera Thing until the photograph has finished. The image remains frozen until another request or a material reset.

- Legacy `CameraToMat` always uses the simplified capture shader. Positive `FOV` values give the horizontal perspective angle in degrees (less than 179). Negative `FOV` values are **orthographic vertical coverage in JK world units**: `-0.1` covers 0.1 JKU, `-1` covers 1 JKU, and `-20` covers 20 JKU.
- New `CameraToMatEx` takes a nonnegative `FOV`. With `mode & 0x1`, this is the orthographic **vertical area in JKU**; otherwise it is the horizontal perspective angle in degrees (less than 179). Horizontal orthographic coverage follows the target MAT's aspect ratio.
- In either verb, `FOV=0` is a **no-op**: no new photograph is queued, and any pending or completed photo is preserved. Use `ReloadMaterial` to discard the image. Moving the camera farther away does not enlarge orthographic coverage.
- `CameraToMatEx` mode bits:
  
  | Bit | Behavior |
  | --- | --- |
  | `0x0` | Default perspective projection; **temporarily uses simplified shading** until the full secondary renderer is implemented. |
  | `0x1` | Orthographic projection; `FOV` is vertical JKU area. |
  | `0x2` | Simplified capture shader (current legacy behavior): albedo, native/JK vertex lighting, emission, and fog. |
  | `0x4` | Unlit/unfogged: preserve albedo, authored tint and emission, but skip vertex/baked light and fog. |
  
  Combine `0x1` with `0x2` or `0x4`: e.g. `0x3` is simplified orthographic, `0x5` is unlit orthographic. `0x2` and `0x4` cannot be combined; unknown bits are rejected. Full shading in `0x0`/`0x1` is reserved for a future implementation, and currently renders like simplified mode.
- Capture resolution follows the target MAT's original resident dimensions and aspect ratio.
- Albedo factor and color tint, normal and surface maps, emissive properties, clearcoat, reflectivity and UV behavior are unchanged.
- At most four photographed material images are retained. Capture targets are released on world changes.
- Capture sources exclude previously generated CameraToMat images to prevent feedback.
- A COG timer can issue repeated one-shot requests to create a live camera display.
- `ReloadMaterial(targetMat)` (alias `ResetMaterial`) discards the image and restores authored material defaults, including per-MAT runtime overrides.

Example:

```c
CameraToMat(cameraThing, screenMat, 75);      // legacy simplified perspective
CameraToMat(cameraThing, screenMat, -0.5);    // legacy simplified orthographic
CameraToMatEx(cameraThing, screenMat, 75, 0x2); // explicit simplified perspective
CameraToMatEx(cameraThing, mapMat, 20, 0x5);  // unlit orthographic, 20 JKU tall
CameraToMatEx(cameraThing, mapMat, 0, 0x5);   // no new capture
ReloadMaterial(mapMat);                       // restore authored material
```

Perspective captures include world sky apertures. They are scene captures, not a full replay of transparent sprites, particles, effects and postprocessing.

## World preparation and profiling

Reflection Thing acquisition retains nearest-first ordering for every eligible model. After capture-local filtering, Shared/Cube (including the global EnvMap request in the cubemap path) and Planar calculate one squared distance per Thing, then sort the existing records by those keys. No additional distance-based truncation or persistent ordering state is introduced. `PERF shared_capture_acquisition` reports `distance_sort_us` (key generation plus sorting) and `distance_sort_things` (number of eligible Things sorted), both averaged per Shared refresh. These timings remain included in `scan_filter_sort_us`.

The renderer samples main-camera world surfaces before the first capture. A refreshing camera adds its own visible surfaces, including those outside the gameplay view. Surfaces already prepared in this frame reuse their lighting, sector tint and UV scroll. Each draw uses the current camera's visibility list. The upload queue drains before a capture reads it and before the main opaque pass. Multiple refreshes can therefore require more than one upload in a frame.

Shared and Cube captures use the union of the six portal masks to limit surface preparation, then cull separately for each face. An incomplete set of masks allows the whole world through the initial filter. This case can cost more CPU time on large levels. Planar portal traversal and offscreen Thing acquisition run only for an admitted refresh.

Enable `profile_renderer` and compare the same camera path, actors, resolution and refresh interval. Record frame time alongside `PERF capture_cpu_us_avg`, `PERF capture_gpu_us`, and `PERF reflection_refreshes_completed`. The following measurements help explain differences.

- `PERF world_prepare` reports average main and secondary preparation time, upload time, additional staged surfaces, nonempty upload plans and bytes transferred per frame. A plan can transfer zero bytes when the data matches the previous upload. Secondary preparation and some uploads are included in capture timings.
- `PERF capture_world` samples grouped world ranges per refreshing photo or cubemap. Compare `selected` with `cached` to see how much work the visibility filter removed. `new_faces` counts extra successfully staged faces.
- For a visible Planar receiver with known reflected architecture, check `PLANAR reflected_portals` and `PLANAR capture` on refresh frames. Confirm that reflected world faces occlude Things. Repeat with a positive update interval and an occluded receiver.
- Check a scrolling surface visible only in a reflection, then change its MAT or cel through COG. Compare the next completed capture with the main view. Exercise both serial and worker visibility, plus descriptor modes 0, 1 and 2.
