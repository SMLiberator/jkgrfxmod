# JKGM Impostor Helper

A separate Windows OpenGL 3.3 development utility on the material-editor
branch. This initial milestone is a static 3DO reference viewer, **not yet
an impostor reconstruction renderer**.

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

The **Atlas pages** tab actually renders the selected physical RGBA8
color page into an OpenGL framebuffer, using the reference projection
with a translated viewport and per-rectangle scissor. Hover or click a
rectangle to inspect its crop dimensions and direction. The selected view
can be used to orient the model camera. Only the selected page is resident
in the helper for now; the totals describe the complete planned atlas.
The current preview uses diagnostic shading and binary alpha masking.
Production reconstruction, filtered packed UV sampling, depth/surface
attachments and padding semantics for hole recovery are not yet implemented.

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

- Shared production atlas capture and reconstruction from the experimental renderer.
- 3DO/impostor comparison and screen-door transition controls.
- Atlas attachments, selected view/weight inspection, pixel-size simulation.
- Experimental capture distributions, weighting and billboard bounds.
- GPU timings and configuration export.

Format reference: https://www.massassi.net/jkspecs/3do.htm .
Static transform conventions checked against OpenJKDF2's rdModel3 and
rdMatrix implementations.
