# JKGM Impostor Helper

A separate Windows OpenGL 3.3 development utility on the material-editor
branch. This initial milestone is a static 3DO reference viewer, **not yet
an impostor renderer**.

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
or atlas generation. The preview uses simple diagnostic shading and alpha
masking, not production renderer parity. Extended vertex/face formats
and unusual hierarchy layouts need testing on real assets.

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
