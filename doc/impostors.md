# Experimental impostors

Enable `experimental_impostors` and leave `experimental_auto_3do_lod` false.
Each native 3DO mesh or complete model has a shared atlas, depending on
the selected mode, regardless of owning Thing motion, scale or shear.
Invalid/singular billboard transforms,
procedural, faded, HUD, sky and unsupported materials retain original geometry.

- `impostor_debug_mode`: 0 = screen-size selection (default); 1 = force ready
  eligible meshes at safe distances; 2 = force and overlay a thin green outline
  of the actual submitted billboard quad. The outline bypasses atlas alpha,
  parallax validation and transition coverage, uses the billboard plane depth
  and remains depth-tested against the scene. The interior renders normally.
  Modes 3–7 also force ready eligible impostors, but display diagnostic
  colors over the entire submitted quad, including otherwise discarded
  pixels, at billboard plane depth (not reconstructed fragment depth).
  - 3: blended alpha after optional coverage recovery and before cutoff:
    black = zero, white = full coverage.
  - 4: green = would pass alpha/transition; gray = transition rejection;
    yellow = nonzero coverage rejected by cutoff/dither. When no sample
    contributes, the highest-weight failed source determines the color:
    blue = missing seed depth, cyan = out-of-bounds UV, magenta = failed
    reprojection validation, orange = zero final alpha, red = unsafe ray
    denominator, violet = missing final depth. Empty space naturally
    displays failure colors too; they do not necessarily indicate a bug.
  - 5: number of active views with nonzero weighted alpha before cutoff
    and pigment-only depth weighting: dark gray = zero, orange = one,
    cyan-blue = two, green = three.
  - 6: impact of validation refinement, with depth parallax, validation
    and refinement enabled. Green = pixel passes alpha/transition only with
    refinement; cyan = a repaired view contributes to an already surviving
    pixel; yellow = a repaired view contributes but pixel still fails;
    red = pixel passes only without refinement; magenta = retry attempted
    but no repaired view contributes; gray = unchanged passing pixel;
    black = unchanged absent pixel. Compares against the no-refinement
    coverage decision including optional coverage recovery, without extra
    texture reads. Does not assess actual silhouette correctness, changes
    in reconstructed fragment depth or final pigment.
  - 7: hole-filling diagnostic (enable a nonzero hole-filling method):
    gray = original material coverage passes; green = filled material coverage
    passes (before transition dithering in both cases); yellow =
    confidence passed but recovery failed; magenta = unwarped coverage
    present but confidence failed; black = absent/unchanged. Other
    diagnostic modes show results before hole filling.
  Legacy booleans false/true map to 0/1.
- `impostor_whole_model`: experimental full-model atlas (default false).
  Captures the first complete active hierarchy pose for each source/node
  combination, including animated models. Frozen pose at impostor distances.
  Eligible whole models use GeoSet 0 for atlas capture and original 3D
  geometry, including while an atlas is being prepared. Authored distance
  LODs are retained for excluded owners, incomplete submissions and
  rejected sources (capture failures are retried after their normal
  backoff). This is a main-view override; native model state, collision
  and independent offscreen GeoSet selection are unchanged.
  Automatic GPU mesh simplification remains mutually exclusive. This mode neither
  generates nor draws individual mesh impostors. A complete single-mesh
  model reuses its mesh geometry and ID without a redundant merged atlas.
- `impostor_early_model`: opt-in native hierarchy bypass (default false).
  Requires whole-model impostors, reliable mesh-revision tracking, a completed
  atlas and an unchanged active hierarchy. Single-drawable-mesh models
  reuse their mesh-local atlas with a cached representative node-to-root
  transform; no additional full-model atlas is generated. This main-view-only path
  can coexist with reflections and shadow maps: early replacements use optional
  impostor sun shadows, do not cast spotlight shadows or appear in reflection
  captures, and do not request realtime reflection probes. Existing deferred
  billboard lighting is unchanged.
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
- `impostor_sun_shadows`: opt-in (default false). Early whole-model impostors
  cast sun shadows using the nearest atlas view projected onto a light-facing
  flat plane. Uses alpha only (binary cutoff and fractional ordered dithering),
  with atlas-local instancing. No extra atlas memory or native model posing.
  Uses the source Thing's normal motion/animation classification: stationary
  casters join the existing static near/far depth caches; moving casters
  compete for dynamic atlas tiles and fall back only to the near cascade.
  Proxy signatures invalidate the relevant depth cache when representation,
  transform or atlas changes. Subject to normal cascade updates and main-view
  caster collection; no spotlight shadows or underside fallback
  for upper-hemisphere atlases. During model handoff ordinary mesh casters
  remain in use until early replacement takes over.
- `impostor_instancing`: group billboards by atlas (default true; also requires
  `enable_gpu_instancing`). False selects individual draws for comparison.
- `impostor_view_interpolation`: blend three neighboring reprojected octahedral
  views (default false; nearest view). No extra atlas storage.
- `impostor_depth_parallax`: opt-in R8 depth capture and single-step inverse
  UV reprojection with either nearest-view or interpolated sampling. Keeps the normal capture
  depth buffer, reserves code 255 for background, and stores 255 linear
  depth levels over the padded object span (25% additional atlas payload).
  Main-view depth, alpha masking and lighting remain unchanged.
- `impostor_normal_reprojection`: optional experimental tangent-plane ray
  intersection (default false; requires depth parallax and impostor shading).
  Works with full/upper hemisphere layouts, both surface packing formats,
  and parallel/perspective reprojection. Uses paired nearest depth and
  stored model-local surface normal at the initial seed, and checks the
  predicted intersection against real destination depth. Unsafe/grazing
  intersections or discontinuities retain the original depth-only warp.
  Independent of the validation/refinement switches; no new atlas data,
  instance attributes or draw calls. Adds up to three depth/normal texel
  reads per contributing view and cannot reconstruct hidden surfaces.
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
- `impostor_parallax_hole_filling`: optional integer experiment (default 0,
  requires depth parallax). Runs after ordinary coverage recovery, only on
  pixels missing from full material coverage, independently of model handoff.
  Complementary transition dithering is applied to the repaired result, so
  intentionally faded-out pixels do not trigger recovery. A shared confidence check uses
  weighted unwarped coverage at the center and opposing neighbors one atlas
  texel apart. Only missing views are replaced, and their alpha cannot
  exceed the unwarped reference; fractional coverage is preserved. The
  proposed blend is accepted only if it passes the original material coverage
  test without transition dithering.
  1 = unwarped atlas sample; 2 = retained rejected warped sample (requires
  validation to produce rejected samples); 3 = average four neighboring
  atlas samples; 4 = average four neighboring fully reprojected samples.
  Neighbor color and emission are averaged premultiplied, while packed
  surface metadata and approximate depth come from the strongest neighbor.
  No new atlas data or draw calls. With the experimental shader, mode 2 skips
  confidence sampling when no missing view has a retained covered rejection.
  All modes add conditional confidence
  sampling; mode 4 can be expensive. The mask is heuristic and may still
  fill real openings or miss reconstruction holes. Use debug mode 7.
- `impostor_parallax_coverage_recovery`: experimental A/B switch (default
  false; requires depth parallax, validation and view interpolation).
  Redistributes the weight of covered samples that fail validation (including
  failed refinement retries) among surviving covered views, provided at least
  one has alpha >= 0.5. Initial background/misses retain their original weight.
  Uses the recovered weights for coverage, pigment, lighting, emission and
  depth. Does not add texture reads or atlas storage; cannot recover pixels
  missed by every view.
- `impostor_alpha_threshold`: experimental binary-coverage cutoff for the
  presented impostor (0.05–1.0, default 0.5). Lower values preserve pixels
  supported by a smaller fraction of the interpolated views, but can enlarge
  silhouettes or reveal ghost surfaces. Applies to binary samples,
  not fractional-material dithering or atlas capture. No additional atlas
  data, instance attributes or texture reads.
- `impostor_depth_interpolation`: experimental hardware bilinear sampling of
  the existing R8 depth atlas (default false). Applies to all impostor depth
  lookups when a depth atlas is present, independently of albedo filtering.
  No extra shader lookups or atlas memory; does not change depth precision.
  Raw filtering can interpolate across real depth discontinuities and the
  reserved background code, so compare silhouettes and vegetation as well
  as smooth façades. Restart the game for configuration A/B tests.
- `impostor_perspective_correction`: optional converging-ray UV reprojection
  (default false; requires depth parallax; works with or without interpolation). Uses the
  same R8 atlas and instance record; expands billboard bounds for near-side
  magnification and applies a single inverse warp, with a second depth seed
  only when the first misses. Does not reveal hidden surfaces; close
  views may still stretch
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
  Does not reproduce live native point lights, sector crossing, material
  normal maps, palette fullbright masks or live specular/reflective layers.
  Metallic reflective materials instead bake a lighting-relative neutral
  reflection approximation into the existing pigment atlas, respecting the
  reflection strength and surface-map red/blue channels. Disabled reflections
  leave pigment unchanged. Realtime probe availability is approximated from
  the configured mode rather than individual probe readiness. This is not
  an environment capture and adds no presentation shader work or atlas data.
  The stored combined static/extra light is approximate when the runtime
  lighting cap changes. Independent of interpolation and depth switches.
- `impostor_compact_albedo`: optional RGBA4 premultiplied albedo/coverage
  instead of RGBA8. Alpha code 15 is binary coverage, 1–14 fractional,
  and 0 empty. Capture composites fractional pigment and emission at floating
  point precision, then quantizes the resolved coverage once and adjusts
  premultiplied pigment and emission accordingly. Faint fractional surfaces
  may disappear and colors may band.
  Default false, independent of shading and depth options.
- `impostor_compact_surface`: optional RGB8 instead of RGBA8 surface
  storage (requires shading). Packs two six-bit octahedral normal
  coordinates, two five-bit light values (combined and ExtraLight-only,
  each 0–2), and two bits of authored mode. Nearest texel fetch preserves
  packed bits. Default false.
  Memory accounting is nominal; drivers may pad RGB8 to four bytes.
- `impostor_cache_budget_mib`: total nominal color, optional depth, surface and emission atlas budget (default 64 MiB). Format changes invalidate incompatible atlases.
- `impostor_min_mesh_triangles`: minimum source triangles per mesh (default 12).
- `impostor_atlas_views`: directions per octahedral axis (2–16).
- `impostor_captures_per_frame`: maximum views of one atlas per frame (1–64, default 8).
- `impostor_standard_resolution`: texels per JKU of mesh bounding diameter.
- `impostor_max_resolution`: upper limit on the power-of-two view side.
- `impostor_screen_size`: maximum projected diameter in internal pixels.
  The effective [LOD bias](lod_bias.md) scales this threshold and its hysteresis.
  Independent of captured view resolution; low-resolution views may be
  deliberately enlarged on screen. Billboard safety and atlas readiness
  still apply.
- `impostor_transition_time`: duration in seconds for the main-view, whole-model 3DO↔impostor screen-door handoff (default 0.25; 0 restores instant switching). Requires `impostor_whole_model` and `impostor_early_model`. Transitions are tracked independently per owning Thing; a threshold reversal reverses the fade instead of restarting it. The screen-size decision uses 10% entry/exit hysteresis, latched by the current target direction rather than the remaining fade amount, to prevent the reverse transition from oscillating around the exit threshold. Original 3DO geometry is reacquired as the object enters the near-side hysteresis band, before any fading begins. When native distance LOD selects another GeoSet, the completed transition remains associated with the owning Thing: the previous ready atlas stays visible at the current pose until the new GeoSet's atlas is ready, so an LOD change cannot replay the 3D-to-2D fade. If neither atlas is usable, native geometry is rendered as a safe fallback. While transitioning, the original 3DOs and the impostor are both rendered with complementary stable 4×4 dither patterns for opaque coverage; fractional atlas pixels combine their material coverage and transition into one ordered test. Both continue writing normal depth/SSAO. Once the impostor reaches full coverage, native hierarchy acquisition and model submission are skipped again. A departing impostor may temporarily exceed the screen-size cutoff (up to 2×) to fade back to real geometry. Atlas allocation and capture are unchanged, and original 3DO snapshots remain intact for reflections/shadows. Fades temporarily render both representations; non-whole-model impostors still use immediate switching.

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

`experimental_impostor_shader` (default false) selects a separate optimized
fragment shader for A/B testing. Normal presentation (mode 0) and forced impostors (mode 1) specialize at compile time for the
configured validation, refinement, coverage recovery, hole-filling and normal
reprojection options, atlas packing, nearest-view mode, and disabled depth,
parallax, perspective, depth weighting and surface paths. Diagnostic modes 2–7 retain
the general shader. Enabled atlas availability, lighting and per-instance
view selection remain dynamic. The default shader retains the general reconstruction
path, with shared safe optimizations. `experimental_impostor_base_instance` (default false) independently
opts into modern base-instance batch submission where supported.

With `profile_renderer`, `IMPOSTOR draw` includes draw calls, instanced mesh
count, upload bytes and sampled CPU submission time. Inspect `IMPOSTOR begin`, `IMPOSTOR ready`,
`IMPOSTOR draw`, `IMPOSTOR cache`, `IMPOSTOR reject` and
`IMPOSTOR eligibility` for capture, budget and fallback diagnostics.
The `IMPOSTOR transition selection window` reports primary transition
decisions, including readiness, invalid projection and size rejections.
For the largest size-rejected projection it reports its pixel diameter,
effective hysteresis limit, atlas view side and source ID. Counts are
selection checks, not unique Things; auxiliary probes are excluded.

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

### Fractional coverage during atlas baking

Opaque and masked ranges first establish binary coverage and hardware depth.
Fractional ranges (including dithered surfaces) then composite back-to-front
by capture-view face centroid using premultiplied alpha and no depth writes.
This retains background geometry inside a model and combines overlapping
coverage. A reusable single-view floating-point scratch target avoids repeated
quantization; a separate nearest-surface pass supplies the original packed
lighting/normal and depth fields. The resolve preserves binary alpha only
where the binary pass had coverage, reserves zero for empty pixels and scales
premultiplied pigment and emission to the final quantized alpha. Purely binary
models keep the direct capture path. Persistent atlas sizes, draw instancing
and the presentation shader are unchanged. Sorting intersecting faces and
representing a composited pixel by one nearest depth/normal remain approximate.

### Ambient lighting and native colour effects

The surface atlas stores both the combined static+ExtraLight value and the
non-Gouraud ExtraLight-only floor. Effective Thing LightMode selects the
correct floor at presentation. Compact RGB8 uses 6+6 bits for octahedral
normals, 5+5 bits for the two light values and 2 bits for mode. RGBA8 uses
8+8-bit normals, 8-bit combined light and 6-bit extra plus 2-bit mode.
Atlas sizes and instance layouts are unchanged. Vertex RGB is baked into
pigment; the live ambient, CMP, native screen filter/tint/add/fade and owning
sector tint are evaluated at presentation. Sector tint follows the native
palette bridge's ownership rule; no sector-crossing lighting is performed.
Missing nearest surface data falls back to ambient instead of fullbright.
Nonlinear palette effects on colored vertices and per-vertex gamma interpolation
remain approximate. Emission remains independent of baked-light attenuation.

When reprojection is enabled, grazing capture contributions fade out before the
projection denominator becomes unsafe. Remaining views are renormalized;
if no safe capture remains (for example almost directly below an upper-only
atlas), the original model is retained rather than displaying an uncorrected
billboard. Full-sphere atlases are recommended for objects viewed from below.

### Low-cost presentation optimizations

The following opt-in switches require `experimental_impostor_shader` and
production mode (debug mode 0 or 1). They do not change atlas formats,
capture count, or draw batch count:

- `impostor_reuse_depth_samples`: reuse the seed or prior validation depth
  when the normalized UV matches exactly, or when both coordinates map to
  the same clamped texel in a nearest-filtered depth attachment. Bilinear
  attachments require identical UVs. Normal reprojection's independent
  nearest metadata reads are unchanged.
- `impostor_binary_alpha_specialization`: compile out fractional-alpha
  classification for atlases captured exclusively with binary coverage.
  Preserve nearest alpha reads when surface metadata needs them and retain
  ordinary alpha-mask and transition tests.
- `impostor_nonemissive_specialization`: compile out emission sampling and
  blending when the atlas has no emission attachment. Preserve the receiver
  lighting channel of the emission output.

All default to false for independent A/B testing. The renderer retains
up to three extra production variants and reports specialized batch counts
in the `IMPOSTOR atlas specialization` profiling line.

- `impostor_view_weight_cutoff` (0.0 by default, range 0.0–0.2): subtract
  this value from each merged interpolation weight, clamp at zero and
  normalize. Zero preserves original selection. Weak views can disappear
  before reconstruction; depth/coverage recovery can still change appearance.
- `impostor_reuse_billboard_preparation` (true by default): reuse the projected
  diameter and unmodified billboard reconstruction between native early
  eligibility, transition and draw checks for a whole-model Thing. A bounded
  frame-local cache requires identical atlas generation, model-view matrix
  and reconstruction options; the diameter additionally requires matching
  projection scale. Screen-size limits, lighting, fade and raster depth bias
  are evaluated independently. Disable for A/B testing. The `IMPOSTOR timing`
  window reports preparation and diameter hits/misses.
- `impostor_depth_sorting` (false by default): sort instances front-to-back
  by forward center depth within each atlas. No extra instanced batches;
  the non-instanced fallback also sorts when enabled. Equal-depth ties may
  change between intersecting objects. Does not guarantee early rejection
  with fragment depth enabled.
- `impostor_depth_bias` (0.0 by default, range -1.0–1.0): when fragment depth
  is disabled, shift the billboard center by this signed fraction of the
  model's transformed forward AABB half extent. Negative values move it
  towards the camera (reducing ground clipping); positive values move it away.
  Uniformly scale its center and axes about the eye, preserving the projected
  quad and reconstruction UVs; hardware and G-buffer depth shift together.
  Unsafe forward shifts retain the unbiased quad. This approximates depth,
  can change occlusion at intersections and is ignored with fragment depth.

Both fragment sources skip final alpha/surface metadata reads for empty
samples after all validation/retry opportunities. Main and sun-shadow
billboards use four-vertex triangle strips with the original diagonal and
winding. No changes to atlas formats or capture generation.
