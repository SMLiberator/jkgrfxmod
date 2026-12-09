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
shader adapts the existing inverse warp, validation, one refinement retry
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
alpha compositing, normal reprojection, hole filling, coverage recovery
and game replacement materials. Hardware depth is rasterized billboard
depth only; the R8 depth texture is for reconstruction. Zero crop padding
can change filtering at silhouettes. The shader is compiled at runtime.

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
- Normal-assisted reprojection, hole filling, coverage recovery and pixel-size simulation.
- Experimental capture distributions, weighting and billboard bounds.
- GPU timings and configuration export.

Format reference: https://www.massassi.net/jkspecs/3do.htm .
Static transform conventions checked against OpenJKDF2's rdModel3 and
rdMatrix implementations.
