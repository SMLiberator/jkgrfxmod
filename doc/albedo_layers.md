# Independent albedo mapping and secondary albedo layer

Experimental initial main-view support for cached world geometry and 3DOs.
All properties are optional. Existing material packs use their original UVs.

| Property | Default |
| --- | --- |
| albedo_mapping | "uv" |
| albedo_scale | [1, 1] |
| albedo_offset | [0, 0] |
| albedo_scroll | [0, 0] (existing) |
| albedo_map2 | absent |
| albedo_mapping2 | "uv" |
| albedo_scale2 | [1, 1] |
| albedo_offset2 | [0, 0] |
| albedo_scroll2 | [0, 0] |
| albedo_factor2 | [1, 1, 1, 1] |
| albedo_blend2 | "multiply" |

Each layer independently selects normalized authored UV, world XY in JK
world units, or mesh-local XY. Values: `uv`, `world_planar`, `local_planar`.
For world surfaces, local and world projection are equivalent. UV scale
accepts a finite scalar or [U,V]; offset and scroll accept finite [U,V].
Scroll units are texture repeats per second. Coordinates are scaled before
offset and scrolling. The primary mapping also applies to associated surface,
normal and emissive sampling, with existing independent scroll speeds.

The optional second image is sampled as sRGB and blended in linear light.
Its RGB factor tints the sample; its alpha factor (0..1) multiplies the
sample's alpha. The second layer never changes base material opacity.
`multiply` multiplies the base by the tinted image; `detail` multiplies
by twice the tinted image (0.5 linear is neutral); `add` adds the weighted
image; `mix` interpolates the two colors. The latter can use a texture
alpha mask for foam or weathering.

```json
{
  "albedo_map": "grass.png",
  "albedo_mapping": "world_planar",
  "albedo_scale": 4,
  "albedo_map2": "clouds.png",
  "albedo_mapping2": "world_planar",
  "albedo_scale2": 0.05,
  "albedo_scroll2": [0.005, 0.002],
  "albedo_factor2": [1, 1, 1, 0.35],
  "albedo_blend2": "multiply"
}
```

Initial limitations: the secondary layer requires fragment texture unit 28
(at least 29 fragment units); the existing runtime albedo-transition sampler
is independent. Primary remapping is currently disabled for potentially
nonopaque, masked, dithered, special-blend, and source-indexed fullbright
materials to preserve their coverage. The secondary layer does not change
coverage and is available for cached transparent surfaces. Sky, HUD,
sprites and projected decals are excluded. Offscreen capture and native
fallback sampling are not implemented yet. Impostor generation rejects
materials using these new mappings/layers until capture support is added.
