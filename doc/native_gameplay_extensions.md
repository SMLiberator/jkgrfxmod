# Native gameplay and asset extensions

These additions run in the supported patched JK23/JKGM environment; they do not change the base JkGfxMod material-pack workflow.

## SPR variants and rendering

A `.spr` may contain several ordinary eleven-field SPR definitions, one per line. When a Thing is created, a random valid entry can be selected for that Thing; the selection remains fixed for the Thing's lifetime. Each entry may use a different MAT, dimensions, sprite type or placement offset.

Extended sprite types preserve selected orientation axes; compatible bits include `0x04` (Up), `0x08` (Look) and `0x10` (Right). The supplied sprite-type patcher validates a supported game executable before extending the accepted type range.

`SetSpriteInfo`, `GetSpriteInfo`, `SetSpriteRoll` and `GetSpriteRoll` control size, opacity and roll on individual sprite Things without editing their shared SPR resource.

## Native particle appearance

The generated native `type=particle` Thing renders textured billboards with the selected CEL's resident albedo image aspect ratio, including replacement textures, preserving its longest side at the native element size. The original MAT CEL dimensions still define the UV coordinate range. Missing/non-image albedos and live Camera-to-MAT images use the native dimensions; during an albedo transition the dominant image determines the aspect. This does not change .PAR geometry on other Thing types. No renderer configuration switch is needed.

Generated particle Things with normal or additive blended materials also receive the existing COG spotlights when `enable_spotlights` is enabled. Particle illumination is forward scattering rather than surface diffuse/specular lighting: a broad directional response favors backlit particles, with the existing projector cookie, range attenuation, fog and shadow visibility. Both RGB and opacity mask the added radiance (black additive texels remain invisible). A single shadow-map comparison replaces the ordinary four-tap filter for particles. ThingFlag `0x20`, static PAR geometry, native fallback, opaque/masked coverage, multiply and emissive-only materials are unchanged. There is no new setting, pass, light, or shadow caster.

With `enable_sector_crossing_lighting`, generated particle clouds also inherit their owning Thing's sector RGB tint, using the same camera-sector replacement policy as ordinary sprites. The tint is sampled once per cloud submission; elements do not independently cross sectors. ThingFlag `0x20`, static PAR geometry and unknown owners retain their previous behavior. Global camera color effects, CMP color handling and material emission are unchanged.

### Extended particle typeflags

| Flag | Meaning | Parameter |
| --- | --- | --- |
| 0x80 | Animated element roll, using the native particle age | `rollrange` (degrees/second in either direction) |
| 0x100 | Shape-preserving smooth interpolation of both lifetime modifier curves (otherwise piecewise linear) | `curvepeak`, `curvetension` |
| 0x200 | Align the selected texture axis to 3D velocity (axial billboard); stretch its longitudinal dimension if stretch is positive | `stretch` (default 0; allowed 0..3600 seconds), `stretchlimit` (default 8; allowed 1..64, maximum length / original length) |
| 0x400 | Prevent velocity-based stretch from shortening the original element (only with 0x200) | — |
| 0x800 | Use the top/bottom texture axis instead of right/left (only with 0x200) | — |
| 0x1000 | Reverse the selected authored edge without reversing the physical trail (only with 0x200) | — |
| 0x2000 | Uniform-volume distribution for newly generated particles | — |

Native flags 0x1 through 0x40 are preserved. New bits are read directly from the native Thing's 32-bit type flags, so regular `SetParticleFlags` / `ClearParticleFlags` also work (0x2000 affects initialization only, not existing particles). These parameters inherit individually from parent templates, including Static.jkl, and can be overridden on placed Things. Parameters are renderer sidecars, not native save fields. Templates are not cleared on renderer resets; runtime COG variation is cleared.

Examples (additional fields for ordinary `type=particle` templates):

```ini
# Smoke with random size, spinning and smooth lifetime growth
typeflags=0x180 timer=2 sizerange=0.3 rollrange=120 opacitycurve=(1/0.5/0) scalecurve=(1/2/3)
# Ambient fog, fade in/out and slowly expand
typeflags=0x100 timer=8 opacitycurve=(0/0.4/0) scalecurve=(0.8/1/1.2)
# Quick explosion onset, long decay
typeflags=0x180 timer=1 sizerange=0.3 rollrange=90 opacitycurve=(0/1/0) scalecurve=(0.1/1/2.5) curvepeak=0.05 curvetension=0.2
# Static randomized roll (no extra flag needed)
typeflags=0x0 sizerange=0.2 rollrange=180
# Ember trails, disappear when stationary
typeflags=0x200 sizerange=0.2 stretch=0.05 stretchlimit=8
# Circular sparks with original length as minimum
typeflags=0x600 sizerange=0.2 stretch=0.05
# Rain, head at texture bottom, uniform cloud
typeflags=0x3A00 stretch=0.05
```

### Size, roll and lifetime modifier curves

All parameters default to vanilla appearance and do not require new
renderer switches. They apply to the generated `type=particle` Things.

- `sizerange=0` (allowed 0..0.99): stable per-element multiplier, uniformly
  sampled over [1-sizerange, 1+sizerange], independent of flags.
- `rollrange=0` (allowed 0..36000): without 0x80, the initial roll is
  uniformly sampled over [-rollrange, +rollrange] degrees and stays fixed.
  With 0x80 and a positive range, the initial roll is uniform over [-180,180]
  degrees and a separate signed angular speed is sampled over
  [-rollrange,+rollrange] degrees/second. Zero range is stationary upright
  (unless an explicit runtime COG variation sets a different initial roll).
  Slot index and Thing signature keep the random values stable across
  frames and camera passes. Velocity-axis alignment takes precedence.
- `opacitycurve=(1/1/1)`: opacity at creation, interior key, and end of life.
  All three values are within 0..1.
- `scalecurve=(1/1/1)`: relative scale at creation, interior key, and end of
  life. All three values are within 0..8.
- `curvepeak=0.5` (strictly between 0 and 1): shared normalized lifetime
  position of the interior key, not necessarily a maximum. For example,
  0.05 places the interior key 5% into the lifetime.
- `curvetension=0` (allowed 0..1): with 0x100, scales the shape-preserving
  cubic Hermite tangents from their normal values at 0 to zero at 1, which
  yields smoothstep on each segment. The nonuniformly spaced keys share a
  weighted harmonic midpoint tangent for uninterrupted monotonic changes,
  or a zero tangent at a reversal. The interpolator never overshoots the
  authored values. Without 0x100 the segments are linear, and tension is
  ignored.

Both curves and both shape parameters inherit individually from templates;
an explicitly authored (1/1/1), 0.5 peak or zero tension overrides a parent.
The scale curve multiplies the entire rendered shape (including stretch
and its trailing pivot); the opacity curve multiplies the material's own
opacity. `SetThingOpacity` provides an additional independent per-Thing
multiplier and works even on clouds without authored curves. Its dither
argument has no effect on generated particles, which use their regular
alpha/material blend mode. `GetThingOpacity` reads the current COG
multiplier, not the product with the automatic curve and material opacity.
Clouds at zero combined opacity or zero scale produce no GPU draw.
All elements of a generated cloud share the native lifetime and the two
curve samples; their original size and angular speed are still independently
sampled. A constant curve does not need a native lifetime read.

The former experimental `fade=(startOpacity/endOpacity/endScale)` parameter
is removed. At the default peak (0.5) with linear interpolation, the old
`fade=(1/0/3)` becomes `opacitycurve=(1/0.5/0) scalecurve=(1/2/3)`.

During a finite lifetime, normalized progress is native particle age in
seconds divided by (age + native remaining timer in seconds). Changing the
native countdown consequently changes the normalized duration. Unlimited
(timer=0) clouds retain the initial opacity and scale, but can animate roll.
With 0x8, JK decreases the active element count and rearms its timer after
the initial expiry. The surviving slots retain their stable random samples;
both curves remain at their endpoints throughout this removal phase (no pulsing
when the timer resets). Native age continues to drive roll and native CEL
animation. The renderer does not change CEL choices, native lifetime,
removal rate, or game simulation. Native age follows pause and slow motion.

Compatibility note: this replaces the earlier experimental 0x80=size and
0x100=roll semantics. Author size and static roll ranges explicitly, use
0x80 only for spinning and 0x100 only for smooth modifier curves. A previous total-width rollrange of 360 means
rollrange=180 with the new static symmetric half-range semantics.

The element's velocity is the native `GetThingVel` equivalent plus the native outward expansion derivative: (growthSpeed/currentScale) times its current offset from the cloud center when 0x1 is set. The renderer transforms the full 3D velocity into camera space and builds a billboard whose longitudinal axis is parallel to it. Only its transverse axis rotates toward the eye; when looking along the velocity, the streak foreshortens naturally. Path motion is direction times move speed; physics motion uses the native velocity vector. Camera motion and independent angular motion are not included. `stretch=0` aligns without changing size or pivot. For positive stretch, longitudinal length is full 3D speed times stretch, limited to stretchlimit times the randomized original length. Flag 0x400 also clamps the length at or above that original length. Zero-length elements are not submitted. The transverse dimension remains unchanged; the selected front edge is min(length, transverse size)/2 ahead of the physical point, with the remaining length trailing behind it. Head edge combinations: 0x200 = right (stretch width); 0xA00 = top (stretch height); 0x1200 = left (stretch width); 0x1A00 = bottom (stretch height). Author the ember head toward the selected edge. Inversion rotates the texture by 180 degrees but does not change the trailing pivot or physical direction. At zero velocity a visible aligned element uses camera-right as its deterministic axis.

`SetParticleVariation(thing, minSizeScale, maxSizeScale, minRollDegrees, maxRollDegrees)` remains available for runtime explicit variation. Non-default ranges override the template's size and initial-roll ranges; 0x80 still uses the authored rollrange for angular speed, and velocity alignment takes precedence over roll. Bounds must be finite, ordered and within 0.01..8 for size and -36000..36000 for roll. Pass (1, 1, 0, 0) to remove the COG override and restore authored behaviour.

With 0x2000, native radii originally sampled uniformly from minsize to range are remapped to a uniform-volume distribution (cubic radial CDF). Full-sphere clouds also use uniform solid angles; authored restricted pitch/yaw ranges retain their original directions. Cells and native random-number consumption are unchanged. This is a random distribution, not a guaranteed minimum spacing. The correction is performed just once after native generation (up to 256 elements); authored PAR duplication is untouched.

### Native compatibility and limits

The additional native reads are guarded by byte signatures directly audited in the supplied patched JKGM executable: particle parser 0x4f1cf7 (type flags +0x130), update 0x4f1f61 (growth speed +0x140 and cloud scale +0x158; updates the basis at +0x88), native COG GetThingVel 0x503435 (move type +0x10; physics velocity +0x1d4; path vector +0x1e0 times speed +0x1f0), and SetParticleFlags 0x5051b4 (ORs the full 32-bit flags). 0x2000 separately verifies the initializer at 0x4f2010, including its radius and position layout, then adjusts the newly generated point array once. A mismatched layout disables the extensions but retains the earlier particle renderer.

Age and lifetime fields have additional signature guards at 0x4f1eae
(age +0x15c), 0x4cc605/0x4cc676 (timer +0x18), 0x4f2089 (original
element count +0x134) and 0x4f22a9 (native tail-removal). Mismatches disable
animated roll and varying lifetime curves; ordinary particle simulation remains native.
Constant modifiers and the separately validated COG opacity multiplier do
not need lifetime field access.

GPU submission handles the full appearance. Native fallback preserves aspect
only when all CELs share the ratio and uses the previous square fallback
otherwise. It also supports the common modifier scale and (when the existing
native SPR alpha hook is active) combined curve/COG opacity, but does not apply per-element
variation, roll or velocity alignment/stretch, e.g. during MAT warm-up.
The native initialization correction applies regardless of rendering route.
Native cloud-level visibility bounds remain unchanged, so enlarged particles or
trailing tails can be culled near the original cloud boundary. Renderer
sidecars are not independently serialized into native saves; no
independently simulated particles or new lifetimes are introduced.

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
