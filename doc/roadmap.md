# Development roadmap

Working priorities for the experimental branch; not a release commitment or an exhaustive feature list.

## Current work

1. COG compiler label expansion initializes successfully on the patched executable; still validate scripts exceeding the original capacity and ordinary script compatibility.
2. Native pose profiling completed: the animation stress test indicates that per-mesh submission overhead is a larger target than native pose evaluation. Retain native animation and gameplay behavior.
3. Implement rigid articulated whole-model rendering: independent native poses per Thing, shared immutable mesh-local geometry where compatible, and one logical instance per model. CPU source/palette construction and revision-aware acquisition are profiled. The opt-in GPU parity bridge uses a combined vertex/index source and per-Thing affine SSBO, retaining ordinary per-mesh collection, ordering, lighting and culling; batched/indirect and secondary draws stay on the old path. The optional prepared queue reuses source validation and native mesh headers instead of repeating the original mesh queue's checks; it retains one compatibility record per drawable mesh. Source cache admission is byte-budgeted, evicting unreferenced least-recently-used entries. The native queue now admits eligible unlit-by-native-point-lights models as one compact packet, with shared source/pose and model-level material/lighting snapshot; original per-joint compatibility records are expanded at frame end for the old collector and secondary passes. Ordinary opaque/alpha share one palette upload for unbatched candidates. Next: consume model packets directly in the renderer, eliminate compatibility expansion, add articulated batching, joint-aware culling and per-joint light support. Keep frozen-pose skipping unchanged.
4. Investigate alpha rendering cost (submission, sorting, overdraw, range merging and visibility), separately from animation.
5. Consider cloned-model geometry deduplication and optional visual pose-rate LOD only after full-fidelity articulated rendering. Do not share or quantize independent animation states, or introduce animated impostors. Native pose evaluator rewrites are deprioritized.

## Deferred: vertex material blending

Add an optional trailing 3DO extension using existing materials and geometric vertices, without external layered material definitions, additional control textures or authored weights:

```text
SECTION: BLEND
MESH 1
8: 3
```

Vertex 8 of mesh 1 uses material index 3 wherever it occurs; unlisted vertices inherit each face's original material. Derive interpolated blend weights automatically. Investigate optional `GEOSET` selection, defaulting to 0. Place the extension after the hierarchy and verify that vanilla JK ignores it.

Implementation considerations:

- Keep metadata outside native mesh structures; handle model loading, cloning, lifetime and mesh revision invalidation.
- Resolve effective corner materials during triangulation/cache construction. A triangle has at most three distinct materials; interpolate weights, not IDs. Leave single-material triangles and unpainted assets on the existing path.
- Evaluate material combination batching and binding strategies to protect instancing and submission performance. Reuse existing face UVs and per-material mapping/scale settings.
- Start with opaque albedo blending; consider compatible normal and surface properties afterward, with reflection and impostor capture parity. Keep IJIM vertex colors independent.
- Verify GeoSets, triangulation seams, vanilla fallback, CloneModel, and performance on the target integrated GPU.

Runtime COG overrides, masked/translucent combinations, explicit weights and other blend sources are possible follow-ups, not initial requirements.
