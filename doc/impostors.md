# Experimental impostors

Enable `experimental_impostors` and leave `experimental_auto_3do_lod` false.
Each native 3DO mesh or complete model has a shared atlas, depending on
the selected mode, regardless of owning Thing motion, scale or shear.
Invalid/singular billboard transforms,
procedural, faded, HUD, sky and unsupported materials retain original geometry.

- `impostor_debug_mode`: false = screen-size selection; true = force ready
  eligible meshes at safe distances. Old integer 1 maps to true; 0/2 to false.
- `impostor_whole_model`: experimental full-model atlas (default false).
  Captures the first complete active hierarchy pose for each source/node
  combination, including animated models. Frozen pose at impostor distances;
  only original geometry remains as fallback for incomplete native mesh
  submissions, unsupported materials, or unready atlases. This mode neither
  generates nor draws individual mesh impostors. A complete single-mesh
  model reuses its mesh geometry and ID without a redundant merged atlas.
- `impostor_early_model`: opt-in native hierarchy bypass (default false).
  Requires whole-model impostors, reliable mesh-revision tracking, a completed
  atlas and an unchanged active hierarchy. Single-drawable-mesh models
  reuse their mesh-local atlas with a cached representative node-to-root
  transform; no additional full-model atlas is generated. This main-view-only path
  can coexist with reflections and shadow maps: early replacements do not cast
  sun or spotlight shadows or appear in reflection captures, and do not request
  realtime reflection probes. Existing deferred billboard lighting is unchanged.
  Render distance and projected decals can also coexist with early replacement.
  The ordinary range policy is preserved, and early-replaced Things omit
  their moving and stationary 3DO decal fragments while world decals remain.
  The path remains disabled with CameraToMat requests.
  Thing occlusion can coexist with early replacement:
  native confirmed-hidden lookup runs first, and early proxies retain the
  original Thing's identity and authored sphere for GPU queries. If final presentation
  validation changes, representative geometry remains as a fallback.
  `IMPOSTOR early window` reports attempts, hits, skipped native mesh nodes
  and single-mesh hits. Source creation logs include the 3DO filename and atlas ID.
  `IMPOSTOR early blocked` counts the first failed eligibility guard per
  candidate, before attempts are counted. `distance` now counts actual
  out-of-range models, not merely an enabled render distance.
- `impostor_instancing`: group billboards by atlas (default true; also requires
  `enable_gpu_instancing`). False selects individual draws for comparison.
- `impostor_six_view`: opt-in six-cardinal orthographic capture layout
  (default false). Captures model-local +R, -R, +F, -F, +U and -U in
  six array layers, independently of `impostor_atlas_views` and
  `impostor_upper_hemisphere`. Reuses existing color/alpha, R8 depth,
  surface normal/light and emission formats. Three facing-axis views
  are selected with absolute camera-direction weights; captures with
  negligible grazing contribution are excluded. One inverse parallax
  correction per sample, followed by depth-consistent selection.
  The most angularly relevant valid capture owns coverage; other views may
  fill missing pixels or blend at compatible depths. This avoids preferring
  an unrelated near-depth hit over a valid dominant projection.
  `impostor_perspective_correction` controls converging vs. parallel
  reprojection (previously forced on). `impostor_parallax_validation` uses
  the existing final-UV consistency check with the final depth already read
  for selection. Optional `impostor_parallax_refinement` retries failed
  samples with extra reads. Six-view coverage recovery is built in;
  `impostor_parallax_coverage_recovery` and `impostor_depth_weighting`
  are not applied a second time. Ray marching and fallback searches remain
  disabled. Depth is always captured; `impostor_fragment_depth` remains
  optional, shading works unchanged, and the octahedral mode is unaffected.
- `impostor_six_view_pixel_selection`: experimental A/B switch (default false,
  requires `impostor_six_view`). False retains the original weighted
  six-view blend. True selects one complete validated surface per fragment:
  from the up-to-three camera-facing captures, use angular relevance and a
  limited nearer-depth preference. Ignore uncovered/invalid samples and
  implausible out-of-span depths; do not require top/side faces to agree in
  depth. Near an equal-quality boundary, ordered 4×4 dithering chooses
  between two complete samples instead of mixing incompatible pigment,
  normals, emission and fragment depth. Fractional-material alpha retains
  its existing coverage dither. No new atlas data, texture reads, geometry
  or draw passes; single-step parallax, perspective and validation switches
  remain independently selectable. At close range, transitions may look
  stippled and hidden surfaces still cannot be reconstructed.
- `impostor_view_interpolation`: blend three neighboring reprojected octahedral
  views (default false; nearest view). No extra atlas storage.
- `impostor_depth_parallax`: opt-in R8 depth capture and single-step inverse
  UV reprojection with either nearest-view or interpolated sampling. Keeps the normal capture
  depth buffer, reserves code 255 for background, and stores 255 linear
  depth levels over the padded object span (25% additional atlas payload).
  Main-view depth, alpha masking and lighting remain unchanged.
- `impostor_parallax_validation`: experimental A/B switch (default false;
  requires depth parallax). Rechecks the final sampled depth against the
  inverse warp and rejects inconsistent source samples before blending.
  Tolerance is 1.5 source texels plus an allowance for R8 depth quantization.
  Applies to both parallel and perspective-corrected parallax, with or without
  interpolation. Reuses final depth reads when needed by other depth features;
  otherwise adds one depth sample per covered view. May expose holes at
  disocclusions. Does not change atlas contents or memory.
- `impostor_parallax_refinement`: experimental A/B switch (default false;
  requires depth parallax and parallax validation). If the first warped
  sample fails the consistency test but has a valid depth, retry the warp
  once using that depth. Accept only if the refined sample passes the same
  validation tolerance. Reuses its final UV and depth for all attachments
  and lighting. Adds a depth read and, on success, a replacement pigment
  read only on the retry path. Background and genuinely hidden surfaces
  can still leave holes. No distance threshold or extra atlas storage.
- `impostor_parallax_coverage_recovery`: experimental A/B switch (default
  false; requires depth parallax, validation and view interpolation).
  Redistributes the weight of covered samples that fail validation (including
  failed refinement retries) among surviving covered views, provided at least
  one has alpha >= 0.5. Initial background/misses retain their original weight.
  Uses the recovered weights for coverage, pigment, lighting, emission and
  depth. Does not add texture reads or atlas storage; cannot recover pixels
  missed by every view.
- `impostor_parallax_fallback_views`: experimental integer (0..8, default
  0). Requires depth parallax and either parallax validation or positive
  ray traversal steps. Without ray-depth blending, additional angle-ranked
  captures are tested only on coverage misses. With positive steps and
  ray-depth blending, all available extra captures compete at each pixel,
  even when primary coverage succeeds. Perspective mode ranks extra captures
  over the object's viewing cone; per-pixel selection uses actual ray angle,
  optional captured normal facing and agreement with the nearest depth cluster.
  Up to three compatible hits contribute all attachments. Normal facing is
  a preference, not an unconditional backface rejection (two-sided materials).
  Uses the existing GL 3.3 texture-buffer stream and instance ABI, no new atlas
  data. May be substantially more expensive than miss-only fallback.
- `impostor_alpha_threshold`: experimental binary-coverage cutoff for the
  presented impostor (0.05–1.0, default 0.5). Lower values preserve pixels
  supported by a smaller fraction of the interpolated views, but can enlarge
  silhouettes or reveal ghost surfaces. Applies to primary and fallback
  binary samples, not fractional-material dithering or atlas capture. No new
  atlas data, instance attributes or texture reads. Test 0.35 and 0.25
  independently of fallback views.
- `impostor_parallax_steps`: experimental bounded front-to-back depth-ray
  traversal (0–128, default 0 = original inverse warp; requires depth
  parallax). Visits each crossed source texel when the budget permits;
  otherwise samples uniformly along the clipped ray. A depth is accepted
  only when its reconstructed intersection lies within the sampled texel
  (with limited R8 quantization tolerance), not simply behind its depth.
  The ray converges toward the eye when perspective correction is enabled,
  otherwise it is parallel. Misses remain transparent; validation/refinement
  of the old warp are bypassed for this path. Alternative views do not
  require legacy validation when ray traversal is active. No additional atlas or instance data.
  Start with 16/32/64 steps; cost scales with the traversed texels and views.
- `impostor_ray_depth_blending`: experimental (default false; requires
  positive parallax steps, depth parallax and view interpolation). Normalize
  angular weights over compatible depth-ray hits before alpha masking;
  prefer the nearest surface cluster, suppress conflicting farther hits,
  and use identical weights for color, normals, light, emission and depth.
  Supersedes legacy depth weighting and coverage recovery for ray hits.
  Fractional alpha remains fractional; isolated view hits can enlarge
  silhouettes. Without fallback views this adds no texture reads or atlas data;
  expanded selection also works with nearest-view primary selection.
- `impostor_perspective_correction`: optional converging-ray UV reprojection
  (default false; requires depth parallax; works with or without interpolation). Uses the
  same R8 atlas and instance record; expands billboard bounds for near-side
  magnification and applies a single inverse warp, with a second depth seed
  only when the first misses. Applies to both octahedral and six-cardinal
  captures. Does not reveal hidden surfaces; close views may still stretch
  or have holes. Independent of fragment-depth writes.
- `impostor_depth_weighting`: opt-in depth-aware pigment blending; requires
  view interpolation (ignored in nearest-view mode) but can be tested with or without parallax. Uses the
  same R8 atlas. Reconstructs comparable depth along the current local
  view ray at the final sampled UV and softly suppresses farther, conflicting
  samples. Tolerance transitions over 2.5–7.5% of the capture span; near
  sample confidence depends on barycentric weight and coverage. Renormalizes
  surviving pigment; original silhouette coverage, alpha mask and main-view
  depth remain unchanged. Approximate ray reconstruction is not a visibility proof.
- `impostor_fragment_depth`: optional per-pixel main-view depth using the
  existing R8 atlas with nearest-view or interpolated sampling. Uses the surviving pigment
  weights and valid depth samples, converts the local surface estimate to
  perspective forward distance, and writes matching hardware and G-buffer
  depth. Falls back to planar depth if reconstruction is unavailable.
  No extra atlas or instance storage. A separate shader variant avoids
  fragment-depth writes when disabled. Approximate UV sampling and hidden
  surfaces can still cause intersection errors.
- `impostor_upper_hemisphere`: opt-in square upper-octahedral layout, with
  exact horizon samples around the four edges. Retains the same layer count
  and memory budget as the full-sphere layout. All views below local horizontal
  select horizon captures while retaining the actual billboard direction.
  Grazing reprojection falls back to the nearest horizon image without depth
  warping. Undersides can look distorted; leave disabled for accurate underside
  views. Ordinary distance, eligibility and billboard safety checks still apply.
- `impostor_shading`: optional RGBA8 surface atlas containing octahedral
  model-local normals, static + extra light and authored lighting mode.
  Apply live Thing ambient, CMP tint and owning-sector RGB tint to the
  sampled pigment (no portal crossing; independent of
  `enable_sector_crossing_lighting`). Sector tint is carried as RGB8 in
  the existing instance record, without changing atlas contents or size. Transform
  normals by the inverse-transpose node basis into the main G-buffer's
  projected normal convention. Uses the same corrected UVs and surviving
  view weights as the pigment. The shared compositor receives geometric
  normals and unlit pigment for sun diffuse, shadows and SSAO.
  Emissive maps and factors on ordinary covered surfaces are baked into
  an additional R11F_G11F_B10F atlas only when needed, preserving HDR.
  Emission uses the same corrected UVs, coverage and surviving weights,
  and is added separately after ambient, sun, SSAO and fog.
  Emissive-only and scrolling emissive materials retain original geometry;
  emission animation is not tracked after capture.
  Does not yet reproduce vertex RGB, live native point lights, sector
  crossing, material normal maps, palette fullbright masks or
  specular/reflective layers.
  The stored combined static/extra light is approximate when the runtime
  lighting cap changes. Independent of interpolation and depth switches.
- `impostor_compact_albedo`: optional RGBA4 premultiplied albedo/coverage
  instead of RGBA8. Alpha code 15 is binary coverage, 1–14 fractional,
  and 0 empty. Capture quantizes alpha before premultiplying pigment and
  emission. Faint fractional surfaces may disappear and colors may band.
  Default false, independent of shading and depth options.
- `impostor_compact_surface`: optional RGB8 instead of RGBA8 surface
  storage (requires shading). Two normal bytes remain unchanged; the
  third byte stores six bits of authored light (0–2) and two bits of
  authored mode. Nearest texel fetch preserves packed bits. Default false.
  Memory accounting is nominal; drivers may pad RGB8 to four bytes.
- `impostor_cache_budget_mib`: total nominal color, optional depth, surface and emission atlas budget (default 64 MiB). Format changes invalidate incompatible atlases.
- `impostor_min_mesh_triangles`: minimum source triangles per mesh (default 12).
- `impostor_atlas_views`: directions per octahedral axis (2–16).
- `impostor_captures_per_frame`: maximum views of one atlas per frame (1–64, default 8).
- `impostor_standard_resolution`: texels per JKU of mesh bounding diameter.
- `impostor_max_resolution`: upper limit on the power-of-two view side.
- `impostor_screen_size`: maximum projected diameter in internal pixels,
  additionally limited by captured view resolution.
- `impostor_transition_time`: reserved for future dithered crossfade (seconds).

Up to `impostor_captures_per_frame` views (all enabled atlas attachments)
are captured from one atlas per eligible frame, reusing material discovery,
mesh acquisition and GL state setup. The last batch stops at atlas completion.
Existing partial atlases
take priority, then estimated triangle savings per byte among visible instances.
Missing, unfinished or over-budget atlases retain original geometry.
Source material filtering is respected while baking; atlas filtering follows
`enable_texture_filtering`. Binary silhouettes are hard masked and fractional
source coverage is dithered, using the nearest original alpha code for mode
selection even with bilinear atlas filtering. The selected local capture plane
is transformed by the full affine node matrix. Without the shading/depth
options the view remains unlit with planar depth. Original meshes remain in shadows and secondary captures.
Interpolation uses barycentric weights in the folded octahedral grid and
orthographic plane reprojection. Depth parallax can reduce misalignment, but a single inverse-warp step
cannot reconstruct hidden surfaces. Ghosting and silhouette changes remain possible. No mipmaps or transition fade
yet. Animated material cels and inter-mesh depth ordering still need testing.

Instancing uses one streaming upload of 256 bytes per billboard and one
instanced draw per atlas, with core GL 3.3 vertex attributes. It falls back to
individual draws if the upload fails. Capture directions and completed capture bases are reused. Oversized
instances are rejected before billboard setup. Native owner validation is
snapshotted in the model hook. Idle discovery retries every 30 frames. Atlas grouping can change depth ties between overlapping quads.

With `profile_renderer`, `IMPOSTOR draw` includes draw calls, instanced mesh
count, upload bytes and sampled CPU submission time. Inspect `IMPOSTOR begin`, `IMPOSTOR ready`,
`IMPOSTOR draw`, `IMPOSTOR cache`, `IMPOSTOR reject` and
`IMPOSTOR eligibility` for capture, budget and fallback diagnostics.

The `IMPOSTOR timing window` line reports total queue and capture CPU time
for the profiling window, plus asynchronous GPU draw and capture timings.
`capture_views` counts submitted views; `capture_gpu_samples` and
`capture_gpu_views` count completed nonempty batches and their views.
`capture_gpu_avg_us` and `capture_gpu_max_us` report mean and peak batch
GPU elapsed time; `capture_gpu_view_avg_us` is the weighted mean per view.
Capture timings cover the capture routine, including command submission gaps;
results arrive asynchronously, so sampled views can cross profiling windows.

Whole-model capture merges the source meshes in model-root coordinates once,
retaining material ranges and mirrored winding. Whole-model mode captures
only complete-model candidates, and releases incompatible per-mesh atlases.
Original nodes still undergo native
acquisition and remain available to shadows, reflections and decals. This is
the normal collector path; the optional early path bypasses native posing and
mesh acquisition only when its additional restrictions are met. Reflections
omit those early-replaced owners even during independent offscreen discovery;
Things not early-replaced retain their normal secondary-pass behavior.

When Thing occlusion is enabled, queries run after real opaque geometry but
before any queued impostors. Approximate billboard depth is deliberately
excluded as an occluder, including when fragment depth is enabled. This
can miss some valid occlusion opportunities, but avoids false negatives
caused by billboard depth. CPU-skipped Things remain in the existing query
refresh rotation. Use proxy mode 0 (box) or 1 (nearest sphere depth);
mode 2 remains the existing nonconservative center-depth experiment.
The `3DO OCCLUSION candidates` log includes early_impostor_owners,
early_impostor_queried and before_impostors. The opaque cached-3DO GPU
timing includes the query pass when it runs before queued impostors;
the separate occlusion and impostor GPU timers remain available.
