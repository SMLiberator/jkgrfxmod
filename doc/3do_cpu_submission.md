# GPU 3DO submission and mesh caching

JkGRfxMod reuses GPU-cached 3DO geometry between eligible draw passes, including the main camera and independent reflection captures.

## Submission and batching

A visible Thing's mesh groups share their prepared modelview matrix, camera-local eye, winding and GPU mesh reference. The renderer resolves and uploads a mesh only when an accepted draw needs it.

Compatible adjacent index-buffer ranges are coalesced into fewer indexed draws while preserving the exact index sequence. Transparent ranges remain depth-sorted. Opaque ranges may use `enable_gpu_3do_instancing` to batch strictly compatible repeated geometry and material states; incompatible models retain ordinary submission.

**`CloneModel` does not guarantee identical geometry.** Clones can retain the original filename after their meshes have changed. Cached geometry and instancing use mesh identity, content/revision signatures and per-material compatibility, not the filename alone.

`experimental_packed_3do_vertices` reduces eligible vertex-buffer storage by packing normals, tint and light mode; incompatible vertices retain the uncompressed layout. `experimental_auto_3do_lod` can generate fallback levels for models without suitable authored LODs.

## CPU visibility work

`render_multithreading_mode` selects serial visibility (0), reflection-only workers (1, default), or workers for reflections and eligible main-camera 3DO visibility (2). `render_worker_threads` controls the number of background workers (default 5); the render thread also participates. Small workloads and failed dispatches use serial fallback. The original JK/COG simulation, native Thing posing, material resolution, OpenGL submission and alpha ordering remain on the render thread.

Camera and reflection frustum/portal tests reject offscreen geometry before submitting it. A conservative Thing-level frustum check can avoid expensive pose work on rejected models.

## Main-camera render distance (radial bounds)

`SetRenderDistance(distance)` uses JKU; zero disables the limit. For eligible cached Things, the existing authored Thing sphere is tested once per shared owner bound. An intersecting sphere is refined using the immutable mesh AABB, then the draw-group AABBs. Inside ranges require no finer radial test; only entirely outside ranges are dropped. Invalid bounds fail open. Existing owner flag exemptions and auxiliary capture policies remain in effect.

Cached world surfaces independently use their world-space AABBs; the main opaque and transparent draws omit outside faces while shared staging retains them for reflection consumers. Sky apertures are exempt. Intersecting ranges use a squared radial fragment cutoff in the existing cached-world and 3DO preview shaders, in native world/view units respectively (not the 32x depth representation). Inside ranges and exempt geometry skip the radial calculation. Opaque world batches separate inside and intersecting ranges; transparent world faces retain their depth order. 3DO boundary meshes temporarily bypass indexed GPU range collection, but compatible ordinary draws may still batch when their radial state agrees. Shader state is cleared after main submissions, including half-resolution smoke. Impostor/legacy fallback draw paths retain their existing behavior. No new settings are required.

Stage 3 adds conservative forward-depth bounds for the main 3DO mesh/group classifier and both fragment shaders. At horizontal half-FOV tangent (h) and aspect (a), visible fragments with depth less than (R / sqrt(1 + h*h + (h/a)*(h/a))) are inside; depths above (R) are outside. A small safety margin retains the original radial calculation around either threshold. The shaders compare reciprocal depths against `gl_FragCoord.w` (unscaled native projection), with no per-fragment square root or reciprocal. The world shader validates its camera transform and pads for world-coordinate cancellation; invalid parameters fall back to radial-only clipping. World CPU AABBs and Thing spheres retain their inexpensive direct radial comparisons; auxiliary capture geometry is unchanged.

With `profile_renderer`, the sampled `PERF render_distance` counters report accepted, crossing and rejected nodes/faces, sphere and mesh tests, and group-level tests and classifications, mesh/group depth decisions and thresholds. Compare the same scene with the old build, especially large models crossing the cutoff.

## Cache invalidation and memory

Reflection captures retain empty CPU scratch buffer capacity between refreshes, rebuilding live instances and visibility each time. Shared cubemap captures use prepared draw ranges and compatible instanced batches when worker preparation succeeds. Material discovery reuses matching geometry classifications within one capture-discovery invocation.

Source mesh revisions invalidate affected cached geometry when it is next used. JKGM mesh-modification verbs update mutation epochs used by both the main camera and reflection discovery. Unused cache entries can be reclaimed under memory pressure without discarding active geometry; mesh IDs remain independent of native source filenames.

For diagnostics, enable `profile_renderer` to inspect cache hits, CPU submission, source hashing, vertex packing, draw-call grouping, instancing and reflection visibility work. The native 3DO breakdown includes `model_prepare` (owner, bounds, lighting/auxiliary preparation and visibility before submission) and `direct_prepare` (direct-model native frustum and draw modes, including retries), in average microseconds per frame. Deferred auxiliary preparation (shadow motion/decal setup) is reported separately as `model_aux` and `model_aux_calls_avg`; it is included in the engine interval rather than `model_prepare`. These are subdivisions of existing hook/engine timings, not additive frame costs. These counters describe work performed; compare actual frame timings when evaluating optional optimizations.
