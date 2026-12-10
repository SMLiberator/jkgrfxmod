# JKGM Color Grading Editor

A standalone Windows tool built alongside the Material Editor and Impostor
Helper. Uses their pinned GLFW, Dear ImGui, GLAD, stb image decoder, static
runtime and numeric slider interaction. No game DLLs are required.

## Workflow

1. Choose a working directory containing LUT files (usually the mod's
   misc/lut directory). The LUTs tab lists .lut and .png files. File > Open
   Working Directory (Ctrl+O) and Open Recent are the folder-based entry points.
2. Select a LUT or create a new identity LUT. The Screenshots tab lists
   images in the working directory's preview subfolder by default; create it
   with the button or choose another folder. Refresh after adding images.
   Select any screenshot, or use Previous/Next in the center panel.
3. Adjust the grade in the right panel. Select another LUT at any time:
   each loaded LUT retains its own unsaved adjustments and output settings.
   An asterisk marks a dirty entry. Refreshing or changing the directory
   retains loaded documents, including those outside the current folder.
4. Save writes the selected LUT to disk and makes the baked result its new
   baseline. Save As writes a new copy without discarding edits to the
   original. Discard adjustments restores the in-memory saved baseline;
   Revert from disk reloads the actual file. Exiting with unsaved work
   prompts before discarding it. Save All (Ctrl+Alt+S) saves every dirty
   loaded LUT, prompting for filenames of unsaved documents. Cancellation or
   failure stops the batch and reports progress; remaining LUTs stay dirty.
5. Undo/Redo (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z) follows edits across LUTs;
   a continuous slider/curve drag is grouped into one action. Discarding
   adjustments is undoable. Save and Revert from disk reset history for that
   LUT only, because they replace its baseline.
6. Delete removes a LUT from the list and renames its file to a unique
   sibling ending in .deleted.<id>. Undo restores the original filename and
   working edits; redo removes it again. If an outside file occupies the
   original name, undo refuses to overwrite it. Recovery backups remain on
   disk after exit or history eviction and can be renamed manually. Unsaved
   new LUTs can also be deleted/restored during the session.
7. Duplicate copies the selected LUT's editable baseline, adjustments,
   curves, resolution and precision into an independent unsaved document.
   Rename (F2) changes an existing file in its directory, or the suggested
   filename of an unsaved LUT. Creation, duplication and rename are undoable
   until the corresponding document is saved/reloaded. Rename never replaces
   another file.

The ten most recent working directories and their preview folder choices
are stored in the [JkGfxModColorGradingEditor][Config] section of imgui.ini
beside the EXE. Paths under the executable directory are portable relative
paths. If the section is absent, the old color-grading-editor-recent.txt
is imported once and retained as a backup. Updated Material Editor builds
share this INI without replacing the grading section; the grading editor
likewise preserves material settings and layout. Use updated versions of
both tools when sharing a directory.
The history is limited to 256 actions and is session-local.

The center panel provides original, graded and draggable split views, a
preview-only strength slider, and a graded RGB histogram. The screenshot
is shared across LUTs for consistent comparisons. The preview samples the
same baked, quantized LUT as export with trilinear interpolation on sRGB
codes. For best correspondence use screenshots taken with grading disabled,
neutral display gamma and other finishing effects disabled. CPU preview
images are reduced to a maximum dimension of 960 pixels; high-resolution
LUT bakes may defer until a drag ends. Use the mouse wheel to zoom about the
pointer and middle-button drag to pan. Fit resets the view; Preview 1:1
shows one processed preview pixel per display pixel (not the original full
resolution when the image was downsampled). The split remains draggable
with the left mouse button and the histogram stays visible.

Controls: brightness, contrast, saturation, vibrance, temperature, tint,
per-channel lift/gamma/gain, and independent RGB/R/G/B curves with
shape-preserving cubic interpolation by default. Each channel can switch
to linear interpolation. The displayed curve uses the same evaluator as
LUT baking, and changing interpolation is undoable. Click to add a curve point, drag to move it, right-click an interior
point to remove it. Sliders share double-click numeric entry and right-click
reset with the existing tools.

## File contract

The game expects PNG bytes (8-bit or 16-bit RGB/RGBA; alpha ignored) in
misc/lut/dflt.lut. N horizontal N-by-N slices: blue increases across slices,
red increases left to right, green increases bottom to top. Values are
display-referred sRGB codes, not linear RGB. N is inferred from the
dimensions (N*N by N); supported N is 2–128. Default: 32, 16-bit.
Export Identity LUT creates a neutral strip for use with external editors.
The PNG encoder uses stored DEFLATE blocks and retains full 16-bit samples.

This first version retains editable adjustments for each loaded LUT during
the session; saving a baked LUT intentionally establishes a fresh baseline.
Persistent editable project files and .cube interchange are future features.

## Build

Configure the existing material_editor CMake project and build the
jkgm-color-grading-editor and color-grading-editor-tests targets.
The material-editor CI publishes a separate standalone executable artifact.
