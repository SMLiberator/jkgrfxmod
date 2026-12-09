# JkGRfxMod Material Editor

A portable Windows application for creating, editing, and previewing JkGRfxMod `metadata.json` material packs. Built with Dear ImGui and OpenGL 3.3.

See the **[Material Editor guide](material_editor/README.md)** for controls, material properties, game resources, importing, and texture handling.

## Quick start

Launch the editor to open a new, empty material pack. Add materials, assign MAT replacements, and save the pack as `metadata.json`. Use **File → Open** for existing metadata or **File → Import** to convert a `script.json` into an editable pack.

## Build

Requires Windows, Visual Studio 2022, CMake 3.21+, and an OpenGL 3.3-capable driver.

```powershell
cmake -S material_editor -B build/material-editor -G "Visual Studio 17 2022" -A x64
cmake --build build/material-editor --config Release --target jkgm-material-editor
```

The executable is `build/material-editor/Release/jkgm-material-editor.exe`. The [Material Editor CI workflow](.github/workflows/material-editor.yml) also publishes a portable executable and runs regression tests.

To bundle the three photographic environment presets, install ImageMagick (`magick`) and configure with `-DJKGM_REQUIRE_PRESET_HDRI=ON`.

## Impostor Helper

A separate experimental static 3DO viewer sharing the editor's GUI and
native material loader. See the [Impostor Helper guide](impostor_helper/README.md).
Build with the same CMake configuration and target `jkgm-impostor-helper`.

## Licenses

See [LICENSE.md](LICENSE.md) and [THIRDPARTY.md](THIRDPARTY.md). Photographic environment presets are from [Poly Haven](https://polyhaven.com/) under [CC0](https://polyhaven.com/license).
