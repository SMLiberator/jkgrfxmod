# Color grading LUTs

Set `enable_color_grading` (default true) to allow the game/mod to provide
`misc/lut/dflt.lut`. The file is read through JK's native HostServices
resource callbacks, including loaded GOBs and loose mod/Resource files.
No file is required: missing resources leave the original rendering unchanged.
The default resource is resolved on the first eligible gameplay frame of a
world or after recreating the GL context. A malformed resource is
logged and ignored.

## File contract (version 1)

The .lut extension identifies a color-grading resource, not the encoding.
The content is a lossless RGB or RGBA PNG with 8 or 16 bits per channel
(alpha ignored), arranged as N horizontal slices of N by N pixels.
Width = N*N, height = N, 2 <= N <= 128. Recommended N = 32.
Blue increases from leftmost to rightmost slice. Within each slice,
red increases left to right and green increases bottom to top.
The top-left pixel of an identity LUT is therefore (0,1,0).
No PNG gamma/ICC conversion is applied.

Input/output values are display-referred sRGB codes in [0,1].
The shader converts tone-mapped linear RGB to sRGB, clamps to the LUT
domain, samples the 3D texture at texel-centered coordinates with hardware
trilinear filtering, blends in sRGB code space, and converts the result back
to linear RGB for subsequent effects and presentation. Out-of-domain linear
RGB residuals are preserved, including overbright values when HDR is off. The volume uses normalized RGBA16 (not an sRGB
internal format), retaining the full numerical precision of 16-bit PNGs.
There is no extra render pass, mipmap or exposure-metering dependency.

LUTs work with HDR on or off. The master post-processing switch and Retro
mode bypass the grade; HUDs and menus are not graded. Existing scripted
color filters, vignette, grain, and display gamma still run in their original
order after grading. A screenshot taken with neutral display gamma, without
a grade or other finishing effects, is a useful editor preview input.

## COG controls

```c
SetColorLUT("night", 3.0);
SetColorLUTStrength(0.75, 2.0);
ClearColorLUT(2.0);
ResetColorLUT(2.0);
```

- SetColorLUT selects a native resource in misc/lut. Pass its basename as
  a quoted COG string, with or without .lut (ASCII letters, digits, hyphens
  and underscores; no paths). Missing or invalid resources leave the
  current grade intact.
- SetColorLUTStrength fades the entire selected grade toward identity at
  strength 0, or full effect at 1. It is independent of LUT selection.
- ClearColorLUT fades to identity, leaving the strength setting unchanged.
- ResetColorLUT restores dflt.lut (identity if absent) and strength 1.
- Fades use seconds on the existing monotonic effects clock. Zero is
  instantaneous; negative/nonfinite or >3600 second durations are rejected.
  Commands are processed in order on the rendering thread. Interrupted LUT
  fades use a one-time composited LUT at the larger source grid resolution.
  Different source grids may introduce a small interpolation approximation.

The existing pass samples one LUT in steady state and up to two during
transitions. Identity and zero-strength grading need no LUT sample. Native
LUT resources are cached by basename (four named entries, LRU; live endpoints
may outlast cache eviction). No extra rendering pass is required. The cache
is world/context-local; changes to a loaded resource require a fresh world
or context. A paused menu does not discard the same world's state.

New worlds restore the default grade and strength unless their startup COGs
choose another grade. Runtime overrides are not serialized into native save
files; scripts should reissue the appropriate state on saved-game loading.
Context recreation also restores the default unless a command is pending.
Native COG string extraction uses the verified 32-bit JKGM stack/symbol
layout; quoted literals require in-game validation on the tested executable.

## Experimental fast evaluation

Set experimental_color_grading_fast to select a runtime LUT representation:

| Mode | Input grid | Output | Runtime conversions | Size |
| --- | --- | --- | --- | --- |
| 0 | sRGB | sRGB | encode and decode | source |
| 1 | sqrt-shaped linear | linear | sqrt | source |
| 2 | sqrt-shaped linear | linear | sqrt | doubled |
| 3 | sRGB | linear | encode only | source |
| 4 | uniform linear | linear | none | source |
| 5 | uniform linear | linear | none | doubled |

Doubled modes cap enlargement at 64 cubed, never reducing larger sources.
Mode 3 converts the original texels without moving their coordinates.
It preserves the authored input lattice but is not exact between texels:
linearizing before interpolation differs from linearizing after interpolation.
Modes 4/5 resample onto a uniform linear grid, which may lose more detail
in deep shadows than the sqrt-shaped grid of modes 1/2.

All fast modes are used only in full-strength steady state. Transitions and
fractional strengths retain reference evaluation. Small differences can
appear when switching paths. Preparation happens once per cached resource
on first full-strength use, storing one additional RGBA16 volume. The
original LUT and editor format are unchanged. Compare visual quality and
performance with mode 0 and grading disabled. No speedup is guaranteed.

## Testing

Generate a horizontal identity strip, then apply global color adjustments
(no spatial filters) in an image editor and export as RGB PNG, renaming to
dflt.lut. Copy into the mod's misc/lut directory or GOB. Re-enter gameplay
to resolve it again. Toggle enable_color_grading to A/B test.
