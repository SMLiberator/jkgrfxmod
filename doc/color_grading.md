# Color grading LUTs

Set `enable_color_grading` (default true) to allow the game/mod to provide
`misc/lut/dflt.lut`. The file is read through JK's native HostServices
resource callbacks, including loaded GOBs and loose mod/Resource files.
No file is required: missing resources leave the original rendering unchanged.
The default resource is resolved on the first eligible gameplay frame after
entering from a menu or recreating the GL context. A malformed resource is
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
trilinear filtering, and converts the result back to linear RGB for subsequent
effects and presentation. The volume uses normalized RGBA16 (not an sRGB
internal format), retaining the full numerical precision of 16-bit PNGs.
There is no extra render pass, mipmap or exposure-metering dependency.

LUTs work with HDR on or off. The master post-processing switch and Retro
mode bypass the grade; HUDs and menus are not graded. Existing scripted
color filters, vignette, grain, and display gamma still run in their original
order after grading. A screenshot taken with neutral display gamma, without
a grade or other finishing effects, is a useful editor preview input.

## Testing

Generate a horizontal identity strip, then apply global color adjustments
(no spatial filters) in an image editor and export as RGB PNG, renaming to
dflt.lut. Copy into the mod's misc/lut directory or GOB. Re-enter gameplay
to resolve it again. Toggle enable_color_grading to A/B test.
