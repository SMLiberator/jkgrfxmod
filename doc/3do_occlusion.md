# GPU 3DO and sprite occlusion culling

`experimental_3do_occlusion_culling` enables **asynchronous** main-camera GPU queries against completed opaque depth. Hidden results can skip eligible GPU-cached models and ordinary sprite quads during subsequent frames. The default is `false`.

Queries use the authored Thing/model radius for 3DO bounds. Ordinary sprites submit their real cached quad. Neither the Thing's simulation nor COG logic is stopped when a draw is culled.

## Settings

| Option | Behavior |
| --- | --- |
| `experimental_3do_occlusion_culling` | Enable GPU model and ordinary sprite occlusion queries. |
| `experimental_3do_native_occlusion_culling` | Also allow native model early-return when a recent, consistent GPU result proves it hidden. |
| `gpu_3do_occlusion_proxy_mode` | `0` = 3D box; `1` = nearest-depth screen rectangle; `2` = center-depth screen rectangle. |
| `gpu_3do_occlusion_query_budget` | Maximum new queries per frame (`128` by default; `0` = unlimited). |
| `gpu_3do_occlusion_min_triangles` | Minimum model triangles to query (`0` includes small models); sprites are exempt. |
| `gpu_3do_occlusion_debug_view` | `0` = off; `1` = wireframe; `2` = filled transparent query proxies. |

All results are polled without blocking for GPU completion. Records are invalidated or rechecked when their world, camera, Thing identity, bounds or geometry changes. Recently hidden Things are retested so moving doors or occluders can reveal them again.

Camera HUD, skybox Things, projected decals and unsupported fallback geometry are excluded where appropriate. Shadows and reflection capture continue to use their own visibility rules. An invalid or uncertain query result renders the Thing normally.

The native early-return option is a separate, opt-in optimization. It requires the GPU query option and does not disable any game's engine simulation.

`profile_renderer` reports query submissions, result polling, hidden skips and relevant CPU/GPU costs. The debug view shows the proxies that were actually tested.

## Batched Hi-Z backend (experimental)

Set `experimental_3do_occlusion_backend=1` alongside `experimental_3do_occlusion_culling=true` on a compute-capable context. Backend 0 retains hardware queries. Backend 1 automatically initializes Hi-Z, uses conservative nearest-depth sphere rectangles and batched SSBO tests for models, and leaves ordinary sprites on hardware queries. Existing budget, triangle threshold, history and native bridge remain in use. Use `experimental_hiz_main_divisor=2` or 4 to reduce pyramid cost. When a first-person gun is present, the depth copy precedes the gun and cached 3DOs (world/native opaque depth only); otherwise it is built on demand before impostors. Near-plane and screen-edge intersections fail open. A three-slot fence ring reads back one uint per model only after a zero-timeout fence poll. Unsupported compute/depth configurations retain hardware queries; failed/busy batches leave models visible. The existing temporal policy remains experimental; moving occluders may expose stale results. Debug proxy drawing currently represents hardware queries only. `PERF hiz_thing_occlusion` reports cumulative batch counts, hidden results and GPU dispatch time separately from `PERF hiz_depth`. For clean comparisons leave diagnostic Hi-Z and visibility audit disabled.

### Hi-Z result readback experiment

`experimental_hiz_thing_persistent_readback=true` (default) uses a coherent GL 4.4 persistent read mapping for each of the three result slots. Each slot has room for 65,536 uint results; only completed, live results are copied after a zero-timeout fence poll. Unsupported capability or mapping allocation failure uses the original mutable buffer + `glGetBufferSubData` path. Set false to compare. `experimental_hiz_thing_timestamps=true` (default) enables batch GPU timestamps when profiling; results are read only if available. Set false to isolate timer overhead; other renderer timers are unaffected. `PERF hiz_thing_poll` separately measures fence calls, result acquisition, timestamp queries, history updates and fence retirement. `PERF hiz_thing_occlusion` identifies the effective result path by mapped/mutable batch counts. Compare with identical occlusion budgets and otherwise identical settings.
