# Native gameplay and asset extensions

These additions run in the supported patched JK23/JKGM environment; they do not change the base JkGfxMod material-pack workflow.

## SPR variants and rendering

A `.spr` may contain several ordinary eleven-field SPR definitions, one per line. When a Thing is created, a random valid entry can be selected for that Thing; the selection remains fixed for the Thing's lifetime. Each entry may use a different MAT, dimensions, sprite type or placement offset.

Extended sprite types preserve selected orientation axes; compatible bits include `0x04` (Up), `0x08` (Look) and `0x10` (Right). The supplied sprite-type patcher validates a supported game executable before extending the accepted type range.

`SetSpriteInfo`, `GetSpriteInfo`, `SetSpriteRoll` and `GetSpriteRoll` control size, opacity and roll on individual sprite Things without editing their shared SPR resource.

## Native particle appearance

The generated native `type=particle` Thing can render its individual particle points as textured billboards. This is not a new .PAR file format. The per-CEL aspect ratio is respected by default (`particle_texture_aspect_ratio`); a 32x128 CEL becomes a 1:4 billboard, preserving the longer side at the native element size. Square and solid-color particles are unchanged by aspect correction. Existing non-particle Things that draw a PAR retain their earlier geometry.

`SetParticleVariation(thing, minSizeScale, maxSizeScale, minRollDegrees, maxRollDegrees)` sets per-particle visual variation on a spawned particle Thing. Size is a dimensionless multiplier of the native element size; roll is in camera-plane degrees. Bounds must be finite, ordered and within 0.01..8 for size and -36000..36000 for roll. Equal bounds apply one fixed value. Pass (1, 1, 0, 0) to restore defaults.

Example COG:

```cog
cloud = CreateThing(particleTemplate, player);
SetParticleVariation(cloud, 0.65, 1.0, -180, 180);
```

Each native array slot is sampled deterministically using the Thing signature and slot, not an RNG called every frame. Appearance is stable across camera views and frame updates; native tail-removal does not change surviving slots. Reordering or recycling slots by other code would also reorder or reuse their variation. This is a renderer-only change: no new physics, lifetimes, individual velocities, or opacity curves. The override is scoped to the Thing's current signature and is cleared on renderer/level reset. Template inheritance is not implemented yet.

The GPU particle path renders variation, with ordinary material/alpha handling. The native fallback preserves aspect if all CELs share the same ratio; for mixed-aspect CELs it uses the prior square fallback. Native fallback does not apply size or roll variation. Native Thing-level visibility bounds are unchanged, so particles enlarged beyond their original cloud can still be culled at the cloud's existing boundary.

## Projected SPR decals

With `enable_decals=true` (default), SPR type 3 can project clipped geometry onto nearby **world architecture**. The sprite's Up vector defines the projection direction (`-Up`). Attached decals can use the attached surface normal to align with the receiving world face.

Projection uses cached world geometry and respects material opacity and sprite scale/rotation. If no valid world receiver exists, the sprite falls back to ordinary drawing. Animated 3DO receiving meshes are not supported by this world-decal path.

## Optional 3DO mesh collision

`enable_mesh_collision=true` opts into patched `collide=2` 3DO mesh/sphere-tree collision. The hook uses current animated node transforms and cached per-mesh geometric bounds. Unsupported collision cases retain native fallback behavior. This is independent of GPU caching and is disabled by default.

## Face attachments and slippery 3DOs

`GetThingAttachNormal(thing)` returns the world-space normal of an attached world or Thing face. A zero vector indicates that no valid face attachment is present.

A standable 3DO Thing may set ThingFlag `0x80000000` to apply icy friction to physics Things attached to its faces:

```ini
thingflags=0x80000040
collide=3
```

The flag uses the Icy friction coefficient while face-attached. It does not change ordinary Thing-to-Thing attachments or world-surface friction settings.

## Earth impact sound

On the supported executable, impacts on eligible Earth surfaces use the `hitearth` SoundClass response while retaining the normal priority of metal impacts and existing collision callbacks. This does not add a separate scraping sound system.
