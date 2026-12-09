# JKGM Impostor Helper

A separate Windows OpenGL 3.3 development utility on the material-editor
branch. The helper includes a static 3DO reference viewer and experimental packed-atlas reconstruction preview.

## Usage

Open a loose Jedi Knight/MotS text .3DO through File > Open or Ctrl+O.
GeoSet 0 and the static hierarchy pose are used. The viewer preserves
model-space positions, face material indices and texel UVs, and displays
model counts and bounds. Enter a game asset folder (loose MAT/CMP or GOB/GOO)
and choose a CMP if needed, then click Reload MATs. Missing MATs use
material-index colors; cel zero is used for resolved native MATs.

Left drag orbits, middle drag pans, and the mouse wheel zooms. Space while
hovering the viewport resets the camera. Explicit azimuth, elevation, FOV,
distance, perspective/orthographic and wireframe controls are available.
Preview framing normalizes the model by its bounds; imported coordinates
remain in native JK units.

Current limitations: no game replacement material packs, native per-face
lighting or translucent compositing, animation, nonconvex triangulation,
or production depth/surface/emission capture. The preview uses simple diagnostic shading and alpha
masking, not production renderer parity. Extended vertex/face formats
and unusual hierarchy layouts need testing on real assets.

## Adaptive atlas laboratory

After loading a model, set the grid, hemisphere, standard/max resolution
(or a fixed capture size), crop padding, and choose actual projected mesh
vertices or the conservative projected AABB. Click **Build atlas layout**.
The octahedral capture directions, pole basis and padded square reference
span follow the current experimental renderer. Each rectangular crop
retains the exact original square texel grid: it is not stretched.

**Adaptive rectangles** packs crops into square pages using a deterministic
MaxRects-style best-short-side heuristic. It tries power-of-two page sizes
from the reference capture size through 2048, choosing the smallest total
allocated texel count. Disable adaptive rectangles for the original
one-square-per-view baseline. Allocation statistics account for whole
pages, including unused space and crop padding; the six-byte game estimate
assumes compact albedo, R8 depth and compact surface, without emission.

**Build / bake atlas** renders every physical page into matching RGBA8
color and R8 depth texture arrays, using the original projection with an
integer translated viewport and per-rectangle scissor. The **Atlas pages**
tab displays the resident color or depth attachment. Hover or click a
rectangle to inspect its crop dimensions and direction. The selected view
can be used to orient the model camera. The complete atlas is resident; the inspector copies the selected page
for display. Actual allocation is five bytes per texel (excluding driver
overhead and temporary framebuffer attachments), capped at 384 MiB.
The game memory estimate is still six bytes per texel.

## Live impostor preview

After baking, the model viewport defaults to the impostor representation.
The large **3DO / impostor comparison** slider below the model viewport
uses a complementary 4x4 screen-door transition between the diagnostic
reference geometry and the billboard. The endpoint buttons immediately
select either representation. Right-click the slider to return to the
original 3DO; double-click to enter an exact percentage.

Right-click numeric controls, checkboxes and dropdowns to restore their
individual defaults, just as in the material editor. Resetting capture
settings still requires **Build / bake atlas**; reconstruction and camera
settings apply live. Camera navigation remains identical to the model
viewer.

The production CPU capture, view-selection, billboard and signed raster
bias formulas are snapshotted in `reference/` from experimental commit
`9991c2249e947c5ef423d170c699035f7b53a541`. The helper-specific fragment
shader adapts the existing inverse warp, validation, configurable refinement retries
and depth weighting formulas to packed rectangles. Sampling uses the
original capture coordinate space, translates into the physical page,
and clamps filtering to the selected rectangle.

Live controls: nearest/three-view interpolation, weak-view cutoff, depth
parallax, perspective correction, depth weighting, validation, refinement,
nearest/bilinear depth, alpha threshold and signed raster depth bias.
The viewport lists the contributing logical view IDs and weights.
Orthographic mode uses parallel reconstruction rays. Unsafe billboards
fall back to the original geometry.

This is a first diagnostic reconstruction implementation, not production
shader parity. It lacks surface/normal/emission attachments, fractional
alpha compositing, normal reprojection and game replacement materials. Hardware depth is rasterized billboard
depth only; the R8 depth texture is for reconstruction. Zero crop padding
can change filtering at silhouettes. The shader is compiled at runtime.

### Fold-aware triangulation

Enabled by default in the Helper, this live option changes only the
upper-hemisphere grid cells crossed by the opposite octahedral crease.
It uses the alternate diagonal in those cells, so elevated frontal
directions can blend frontal/elevated captures instead of two horizontal
oblique captures. For example, a 5x5 grid at direction (0, .75, .25)
blends views 4 and 8 instead of 3 and 9. No atlas rebake or fourth sample
is needed. Turn the option off for the legacy selection algorithm.
Odd-sized grids include the zenith vertex and respect both creases
exactly before weight cutoff; the single central cell of an even grid
retains the original diagonal because both creases cross inside it.
Full-sphere selection is unchanged.

### Coverage repair and diagnostics

Coverage recovery redistributes only the weight of covered samples rejected
by validation, and only when another view supplies sufficient alpha.
Hole filling runs only for pixels that would otherwise fail the alpha
cutoff and whose unwarped mask has sufficient opposing-neighbor support.
Modes 1 through 4 use the unwarped center, retained rejected sample,
unwarped neighbors, or reconstructed neighbors, respectively.
Both features default to off. This adapts the game's logic to the
Helper's binary-alpha color/depth pipeline, not full material parity.

Debug modes: 0 normal, 1 same preview (there is no automatic LOD here),
2 billboard outline, 3 coverage, 4 rejection reasons, 5 contributor
count, 6 refinement effect, 7 hole filling effect. The sidebar shows
a legend where relevant. Diagnostics 3–7 intentionally display missing
pixels; use 100% impostor for the clearest inspection.

Advanced reconstruction constants expose validation tolerance, up to four
refinement iterations, view alignment cutoff/fade, perspective denominator
minimum, depth conflict onset/end and coverage threshold, recovery
survivor alpha, and hole confidence thresholds and neighborhood radius.
All apply without rebaking and support right-click reset. The projection
border remains fixed at two pixels, separate from crop padding.

### Inspection controls

Lock a logical capture with the reconstruction field (-1 = automatic)
or select one in Atlas pages and click Lock view. The lock uses a single
view and retains grazing-angle safety/fallback. Rebaking or loading a new
model clears the lock. Auto orbit supports signed degrees per second.
Magnified pixel preview reduces the actual framebuffer resolution to
approximately the selected projected AABB size (8–256 pixels), then
magnifies with nearest filtering. It does not enlarge a model already
smaller than the target or change the camera distance. The GPU time
above the preview is a nonblocking, delayed sample of viewport rendering
(including clear, reference geometry and/or billboard); it excludes atlas
baking, UI and presentation, and is not a stress-test benchmark.

All experiments remain on material-editor until explicitly ported.

## Build

Use the material editor's existing CMake configuration:
```powershell
cmake -S material_editor -B build/material-editor -G "Visual Studio 17 2022" -A x64
cmake --build build/material-editor --config Release --target jkgm-impostor-helper impostor-helper-model-tests
```

The CI workflow publishes a separate JKGM-Impostor-Helper-Windows-x64
artifact. The model importer regression executable requires no GL context.

## Next milestones

- Validate packed preview on real models; add production surface/emission capture and alpha compositing.
- Normal-assisted reprojection and material replacement support.
- Experimental capture distributions, weighting and billboard bounds; adjustable capture border.
- Ground plane, AABB overlay, synchronized A/B comparison and configuration export.

Format reference: https://www.massassi.net/jkspecs/3do.htm .
Static transform conventions checked against OpenJKDF2's rdModel3 and
rdMatrix implementations.
