# Native gameplay and asset extensions

These additions run in the supported patched JK23/JKGM environment; they do not change the base JkGfxMod material-pack workflow.

## SPR variants and rendering

A `.spr` may contain several ordinary eleven-field SPR definitions, one per line. When a Thing is created, a random valid entry can be selected for that Thing; the selection remains fixed for the Thing's lifetime. Each entry may use a different MAT, dimensions, sprite type or placement offset.

Extended sprite types preserve selected orientation axes; compatible bits include `0x04` (Up), `0x08` (Look) and `0x10` (Right). The supplied sprite-type patcher validates a supported game executable before extending the accepted type range.

`SetSpriteInfo`, `GetSpriteInfo`, `SetSpriteRoll` and `GetSpriteRoll` control size, opacity and roll on individual sprite Things without editing their shared SPR resource.

## Native particle appearance

The generated native `type=particle` Thing renders textured billboards with the selected CEL's resident albedo image aspect ratio, including replacement textures, preserving its longest side at the native element size. The original MAT CEL dimensions still define the UV coordinate range. Missing/non-image albedos and live Camera-to-MAT images use the native dimensions; during an albedo transition the dominant image determines the aspect. This does not change .PAR geometry on other Thing types. No renderer configuration switch is needed.

### Extended particle typeflags

| Flag | Meaning | Parameter |
| --- | --- | --- |
| 0x80 | Stable random element size | `sizerange` (default 0.2; allowed 0..0.99) |
| 0x100 | Stable random element roll | `rollrange` (default 360; allowed 0..36000 degrees, total symmetric span) |
| 0x200 | Align the selected texture axis to 3D velocity (axial billboard); stretch its longitudinal dimension if stretch is positive | `stretch` (default 0; allowed 0..3600 seconds), `stretchlimit` (default 8; allowed 1..64, maximum length / original length) |
| 0x400 | Prevent velocity-based stretch from shortening the original element (only with 0x200) | — |
| 0x800 | Use the top/bottom texture axis instead of right/left (only with 0x200) | — |
| 0x1000 | Reverse the selected authored edge without reversing the physical trail (only with 0x200) | — |
| 0x2000 | Uniform-volume distribution for newly generated particles | — |

Native flags 0x1 through 0x40 are preserved. New bits are read directly from the native Thing's 32-bit type flags, so regular `SetParticleFlags` / `ClearParticleFlags` also work (0x2000 affects initialization only, not existing particles). These parameters inherit individually from parent templates, including Static.jkl, and can be overridden on placed Things. Parameters are renderer sidecars, not native save fields. Templates are not cleared on renderer resets; runtime COG variation is cleared.

Examples (additional fields for ordinary `type=particle` templates):

```ini
# Randomized smoke
typeflags=0x180 sizerange=0.3 rollrange=360
# Ember trails, disappear when stationary
typeflags=0x280 sizerange=0.2 stretch=0.05 stretchlimit=8
# Circular sparks with original length as minimum
typeflags=0x680 sizerange=0.2 stretch=0.05
# Rain, head at texture bottom, uniform cloud
typeflags=0x3A00 stretch=0.05
```

With size randomization the multiplier is uniform over [1-sizerange, 1+sizerange]. Roll samples are uniform over [-rollrange/2, rollrange/2]; native slot index and Thing signature provide deterministic independent samples across frames and camera passes. Velocity alignment overrides roll. Native tail-removal leaves surviving slots unchanged.

The element's velocity is the native `GetThingVel` equivalent plus the native outward expansion derivative: (growthSpeed/currentScale) times its current offset from the cloud center when 0x1 is set. The renderer transforms the full 3D velocity into camera space and builds a billboard whose longitudinal axis is parallel to it. Only its transverse axis rotates toward the eye; when looking along the velocity, the streak foreshortens naturally. Path motion is direction times move speed; physics motion uses the native velocity vector. Camera motion and independent angular motion are not included. `stretch=0` aligns without changing size or pivot. For positive stretch, longitudinal length is full 3D speed times stretch, limited to stretchlimit times the randomized original length. Flag 0x400 also clamps the length at or above that original length. Zero-length elements are not submitted. The transverse dimension remains unchanged; the selected front edge is min(length, transverse size)/2 ahead of the physical point, with the remaining length trailing behind it. Head edge combinations: 0x200 = right (stretch width); 0xA00 = top (stretch height); 0x1200 = left (stretch width); 0x1A00 = bottom (stretch height). Author the ember head toward the selected edge. Inversion rotates the texture by 180 degrees but does not change the trailing pivot or physical direction. At zero velocity a visible aligned element uses camera-right as its deterministic axis.

`SetParticleVariation(thing, minSizeScale, maxSizeScale, minRollDegrees, maxRollDegrees)` remains available for runtime explicit variation. Non-default ranges override the template's size/roll ranges, including on Things without the variation flags, but velocity alignment takes precedence over roll. Bounds must be finite, ordered and within 0.01..8 for size and -36000..36000 for roll. Pass (1, 1, 0, 0) to remove the COG override and restore authored behaviour.

With 0x2000, native radii originally sampled uniformly from minsize to range are remapped to a uniform-volume distribution (cubic radial CDF). Full-sphere clouds also use uniform solid angles; authored restricted pitch/yaw ranges retain their original directions. Cells and native random-number consumption are unchanged. This is a random distribution, not a guaranteed minimum spacing. The correction is performed just once after native generation (up to 256 elements); authored PAR duplication is untouched.

### Native compatibility and limits

The additional native reads are guarded by byte signatures directly audited in the supplied patched JKGM executable: particle parser 0x4f1cf7 (type flags +0x130), update 0x4f1f61 (growth speed +0x140 and cloud scale +0x158; updates the basis at +0x88), native COG GetThingVel 0x503435 (move type +0x10; physics velocity +0x1d4; path vector +0x1e0 times speed +0x1f0), and SetParticleFlags 0x5051b4 (ORs the full 32-bit flags). 0x2000 separately verifies the initializer at 0x4f2010, including its radius and position layout, then adjusts the newly generated point array once. A mismatched layout disables the extensions but retains the earlier particle renderer.

GPU submission handles these appearance features. Native fallback preserves aspect only when all CELs share the ratio and uses the previous square fallback otherwise. It does not apply variation or velocity alignment/stretch, e.g. during MAT warm-up. The native initialization correction applies regardless of the rendering route. Native cloud-level visibility bounds remain unchanged, so enlarged particles or trailing tails can be culled near the original cloud boundary. These features do not add independently simulated particles, new lifetimes, or opacity curves. Renderer sidecars are not independently serialized into native saves.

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

## Scripted visual-effect timing

On a verified JK executable, the renderer advances a shared elapsed game clock
once per native outer simulation tick, using JK's clamped/scaled millisecond
delta. It does not count temporary simulation substep time writes twice.
If JK stops ticking, this clock stops; rendering extra frames cannot advance it.
Loading a level or save does not jump the elapsed timeline to the absolute
`GetGameTime()` value. As before, renderer-side visual-effect state is not
independently serialized into native saves.

- **Game time:** material UV scrolling and emissive pulses, COG material-image
  crossfades, SPR scale/roll, Thing opacity and LightRGB fades, spotlight
  intensity fades, sun/fog and post-processing parameter fades, and LUT fades.
- **Renderer time:** film-grain noise variation (not its scripted parameter
  fade), auto-exposure adaptation, reflection capture scheduling and
  `CaptureEnvMap` capture crossfades, profiling, FPS limiting, impostor LOD
  transitions and the animation update-rate limiter.

This is automatic: no new configuration option. An unrecognized executable
layout leaves visual effects on renderer time. The DLL logs the selected time
source on initialization. Native particle lifetime, movement and cel animation
are unchanged.
