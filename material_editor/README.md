# JkGRfxMod Material Editor

A standalone Windows editor for JkGRfxMod material packs, built with Dear ImGui and OpenGL 3.3. Create, edit, and preview materials directly in `metadata.json`.

## Getting started

The editor starts with an empty, untitled material pack open. Add a material in the **Materials** tab, assign its MAT replacements, edit its properties, and save the pack as `metadata.json`.

### File menu

```text
New                  Ctrl+N
Open                 Ctrl+O
Open Recent
Import               Ctrl+I

Save                 Ctrl+S
Save As              Ctrl+Shift+S
Revert               Ctrl+R

Resources
Exit
```

**Open** loads compiled material metadata. **Import** loads a `script.json`, resolves its material defaults, converts textures, and generates MAT replacement signatures. Import results open as an unsaved pack. Errors are reported per material, with affected materials available for inspection and repair.

**Save** writes `metadata.json` and any staged PNGs referenced by the pack. Imported images stay in memory until saving. Missing images and unresolved MAT replacements must be fixed before the pack can be saved. The first Save prompts for a filename; Save As adopts the selected location. When saving a copy in another folder, ensure any existing, unstaged referenced PNGs are available there.

**Revert** reloads the current pack from disk. **Edit → Revert Material** restores only the selected material to its saved state. Opening, importing, creating a new pack, or exiting with unsaved changes prompts for confirmation.

**Open Recent** lists up to ten previously opened packs and provides options to remove unavailable entries or clear the list.

## Workspace

- **Materials:** Search, select, add, duplicate, rename, or remove materials. Duplicating preserves properties and MAT replacements while giving the copy a unique name (`Ctrl+D`).
- **Pack Properties:** Edit the pack name, description, comment, environment map, and registered images (`id` / `file` entries).
- **Material Properties:** Edit the selected material. Texture maps appear before their corresponding factors. Sections expand automatically as features become active.
- **Live Material Preview:** Inspect material changes on Sphere, Cube, or Plane geometry.

**Edit → Undo/Redo** (`Ctrl+Z`, `Ctrl+Y`, or `Ctrl+Shift+Z`) covers material and pack edits. Dragging a slider is grouped into a single undo action.

### MAT replacements

Each material replaces one or more original game MATs. Use **Load MAT...** to choose a loose `.mat` file, or enter its resource path (for example, `mat/wall.mat`) and cel index directly. Resource paths can also refer to MATs inside GOB/GOO archives. The original MAT files are never copied into the pack.

On Save, changed replacements receive fresh `replaces_signatures` generated using configured Jedi Knight/MotS resources. Unchanged replacements retain their existing signatures.

**Keep original MAT albedo** previews the first replacement's original texture instead of a replacement albedo PNG. An original 8-bit MAT requires a suitable CMP palette; configure game assets under **File → Resources**.

### Textures

Use each texture slot's **Load** and **Remove** controls. The thumbnail opens an image inspector with dimensions and channel views.

- PNGs already beside the open pack can be referenced directly without conversion or duplication.
- Other selected images are converted and staged in memory until Save.
- Primary and secondary albedo PNGs retain transparency where needed. Emissive, MatCap, and environment images bake source alpha into their RGB values. Normal, surface, clearcoat, and mask textures retain data RGB channels; displacement uses a single grayscale channel.
- Color conversion uses linear-space alpha premultiplication and sRGB encoding. Imported images must have power-of-two dimensions.

Removing a map clears its reference; shared image files are not deleted. When reusing an existing pack-local PNG, ensure its encoding suits the material slot.

### Material properties

| Section | Controls |
| --- | --- |
| Albedo | Two independent color maps, mapping, scale/offset, scroll, tint, and secondary blend mode |
| Emissive | Texture, RGB intensity, UV scroll, pulse |
| Reflections | Surface map, strength, roughness, metalness, reflection mode |
| Normal maps | Two maps with independent strengths and UV scroll |
| Parallax mapping | Displacement texture and signed factor |
| Clearcoat | Surface and normal maps, strength, roughness, transmission |
| MatCap | Image, surface mask, roughness, lighting influence, RGB factor |
| Other settings | Alpha mode/cutoff, blend mode, depth bias |

**Albedo mapping:** Each layer supports UV, world-planar, or local-planar
coordinates, plus independent scale and offset. Scale may be the same in
both directions or adjusted separately. The primary mapping also controls
normal, emissive, surface, and displacement sampling. Secondary scroll is
independent of primary scroll.

The secondary layer offers **Multiply**, **Detail**, **Add**, and **Mix**
blending, with an RGBA factor. Its alpha controls blend strength; the
secondary layer does not change the base material's opacity. These fields
use the experimental renderer's existing `albedo_mapping`,
`albedo_scale`, `albedo_offset`, and corresponding `*2` keys.

Packed **surface maps** use R for reflection strength, G for roughness, and B for metalness. MatCap surface masks use R for intensity and G for roughness. Clearcoat surface masks use R for coverage, G for roughness, and B for transmission.

**MatCap lighting influence** ranges from `0` (unlit appearance) to `1` (fully affected by scene lighting, the renderer default). The preview applies its lighting presets to the lit portion of the MatCap.

**Animations:** Albedo, emissive, and normal textures support UV scrolling. Emissive pulse offers Sine, Square, Flicker, and Random waveforms with rate, min/max multipliers, and phase.

**Numeric editing:** Left-drag adjusts values; double-click or Ctrl+click allows precise entry. Right-click resets a control. Scrolling the wheel over a numeric control adjusts it by `0.05` per tick, within its permitted range.

## Live preview

The preview supports **Sphere**, **Cube**, and **Plane**, perspective or **Orthographic** projection, and a preview-only **Fresnel** toggle.

| Input | Action |
| --- | --- |
| Left-drag | Orbit |
| Middle-drag | Pan |
| Mouse wheel | Zoom |
| Space | Reset view |

**Studio**, **Outdoor**, and **Night** presets provide different lighting and environment images. Choose the material/pack EnvMap, a preset panorama, or a custom image independently of the lighting preset. The **Intensity** control scales preview lighting, including the lit portion of MatCaps, without changing saved material properties. **Animate** and **Restart animation** control the preview clock.

Alpha is displayed against a checkerboard. The preview approximates game shading; scene-dependent lighting, shadows, fog, and post-processing are evaluated by the game renderer.

## Game resources and settings

Under **File → Resources**, add one or more game asset folders and optionally select a CMP colormap. The editor indexes loose resources and MAT/CMP entries in GOB/GOO archives. Earlier folders take priority over later folders; loose files take priority within a folder. These resources are used for original MAT previews and signature generation.

Editor settings, recent packs, and panel layout are stored in `imgui.ini` beside the executable. Move this file with the executable to preserve the portable configuration. The Color Grading Editor can share it when both executables are in the same directory. Each updated tool saves only its own sections, preserving the other tool's settings. Older Material Editor builds that rewrite the whole INI should not be used with the shared file.

## Building

**Requirements:** Windows, Visual Studio 2022 (MSVC), CMake 3.21+, an OpenGL 3.3-capable driver, and network access to retrieve the pinned GLFW and Dear ImGui sources on the first build.

```powershell
cmake -S material_editor -B build/material-editor -G "Visual Studio 17 2022" -A x64
cmake --build build/material-editor --config Release --target jkgm-material-editor
```

The executable is `build/material-editor/Release/jkgm-material-editor.exe`.

For the three embedded photographic environment previews, install ImageMagick (`magick`) and configure with `-DJKGM_REQUIRE_PRESET_HDRI=ON`. The images are sourced from [Poly Haven](https://polyhaven.com/) under [CC0](https://polyhaven.com/license). The editor also supports generated environment fallbacks.

The [Material Editor CI workflow](../.github/workflows/material-editor.yml) builds the standalone executable and runs the editor tests. License notices are in [LICENSE.md](../LICENSE.md) and [THIRDPARTY.md](../THIRDPARTY.md).
