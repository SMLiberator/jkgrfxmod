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
4. Save writes the selected LUT and its same-basename .json project to disk.
   The editable base and all adjustments remain available after saving. Save As writes a new copy without discarding edits to the
   original. Discard adjustments restores the last saved base and controls;
   Revert from disk reloads the actual file. Exiting with unsaved work
   prompts before discarding it. Save All (Ctrl+Alt+S) saves every dirty
   loaded LUT, prompting for filenames of unsaved documents. Cancellation or
   failure stops the batch and reports progress; remaining LUTs stay dirty.
5. Undo/Redo (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z) follows edits across LUTs;
   a continuous slider/curve drag is grouped into one action. Discarding
   adjustments is undoable. Save and Revert from disk reset history for that
   LUT only, to keep dirty-state history consistent with the saved checkpoint.
6. Delete removes a LUT from the list and renames its file to a unique
   sibling ending in .deleted.<id>. Undo restores the original filename and
   working edits and companion project; redo removes them again. If an outside file occupies the
   original name, undo refuses to overwrite it. Recovery backups remain on
   disk after exit or history eviction and can be renamed manually. Unsaved
   new LUTs can also be deleted/restored during the session.
7. Duplicate copies the selected LUT's editable baseline, adjustments,
   curves, resolution and precision into an independent unsaved document.
   Rename (F2) moves the LUT and its companion together in its directory, or the suggested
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
The history is session-local, limited to 256 actions and a 128 MiB budget
for retained base LUT volumes. Immutable bases are shared across history
and duplicate documents; only flattening or loading creates a new base.

The center panel provides original, graded and draggable split views, a
preview-only strength slider, and a current RGB histogram. Enable Compare to saved LUT to use the last saved grade rather than the original screenshot as the A/B reference. The same strength, zoom and pan apply to both sides. New unsaved LUTs have no saved reference. The screenshot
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

Bake flattens the current grade into the base at the selected output
resolution and bit depth, then resets the controls to neutral. Reset
resets controls only. Both are undoable; neither changes the saved A/B
reference until Save. Master intensity mixes the complete grade (including
the imported base) against the identity LUT as the final operation; 0
exports a neutral LUT and baking at 0 replaces the base with identity.
Preview strength remains preview-only.

Color wheels independently tint shadows, midtones and highlights, using
overlapping luminance weights. Drag the wheel to choose hue and strength;
right-click resets the wheel. Strength and luminance have numeric sliders.
Tint removes its luminance component before clamping, while luminance
deliberately brightens or darkens the selected tonal range. The wheels
operate after lift/gamma/gain and before saturation and curves.

Controls: brightness, contrast, saturation, vibrance, temperature, tint,
per-channel lift/gamma/gain, and independent RGB/R/G/B curves with
shape-preserving cubic interpolation by default. Each channel can switch
to linear interpolation. The displayed curve uses the same evaluator as
LUT baking, and changing interpolation is undoable. Click to add a curve point, drag to move it, right-click an interior
point to remove it. Endpoints can move horizontally and vertically without crossing adjacent points; the curve extends flat beyond them. Right-click an endpoint to restore its identity corner. Sliders share double-click numeric entry and right-click
reset with the existing tools.

## File contract

The game expects PNG bytes (8-bit or 16-bit RGB/RGBA; alpha ignored) in
misc/lut/dflt.lut. N horizontal N-by-N slices: blue increases across slices,
red increases left to right, green increases bottom to top. Values are
display-referred sRGB codes, not linear RGB. N is inferred from the
dimensions (N*N by N); supported N is 2–128. Default: 32, 16-bit.
Export Identity LUT creates a neutral strip for use with external editors.
The PNG encoder uses stored DEFLATE blocks and retains full 16-bit samples.

Each saved LUT has an editable companion (e.g. night.lut and night.json).
The project stores the current editable RGB16 base volume, all grading controls,
including master intensity and the three wheels (version 2; version 1
projects load with neutral defaults),
curve modes, output size/precision and a fingerprint of the saved LUT.
It is not needed by the game. LUTs without companions still open normally.
A mismatched or invalid companion is rejected instead of silently applying
outdated settings; move the JSON aside to open the baked image alone.
A .png and .lut with the same basename cannot share a project filename.
Save writes each file atomically with rollback of the companion if the LUT
write fails; an interruption between replacements may require manual recovery.
The fingerprint detects such a mismatch. Rename and Delete move the pair
together, with rollback on a failed second move.
## CUBE interchange

File > Import CUBE (Ctrl+I) loads a standard single 3D .cube table into
a new unsaved 16-bit editable LUT at the source resolution (2–128).
The source file is never modified. Save creates the usual PNG-backed
.lut and JSON pair. File > Export CUBE exports the current baked grade,
including master intensity and unsaved adjustments, without changing
the document, saved comparison or history. RGB entries are ordered with
red varying fastest and written at nine decimal places.

TITLE, comments, DOMAIN_MIN/MAX and LUT_3D_INPUT_RANGE are supported.
Non-unit input domains are resampled onto [0,1] and out-of-range output
values clipped, with confirmation before importing either conversion.
1D and combined 1D/3D shaper files are explicitly rejected. The format
does not specify a color space reliably: supply display-referred sRGB
grades, not log-camera, HDR or scene-linear transforms. Interchange is
editor-only; the game still loads its existing PNG-strip LUT format.

## Build

Configure the existing material_editor CMake project and build the
jkgm-color-grading-editor and color-grading-editor-tests targets.
The material-editor CI publishes a separate standalone executable artifact.
