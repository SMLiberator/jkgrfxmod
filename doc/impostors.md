# Experimental per-mesh impostors

Enable `experimental_impostors` and leave `experimental_auto_3do_lod` false.
Each rigid native 3DO mesh has a shared atlas, regardless of hierarchy size
or owning Thing motion. Nonrigid, procedural, faded, HUD, sky and unsupported
material meshes retain their ordinary rendering.

- `impostor_debug_mode`: 0 = capture only; 1 = replace ready eligible meshes
  at any safe distance; 2 = replace below the configured screen diameter.
- `impostor_min_mesh_triangles`: minimum source triangles per mesh (default 12).
- `impostor_atlas_views`: directions per octahedral axis (2–16).
- `impostor_standard_resolution`: texels per JKU of mesh bounding diameter.
- `impostor_max_resolution`: upper limit on the power-of-two view side.
- `impostor_screen_size`: maximum projected diameter in internal pixels
  for mode 2, additionally limited by captured view resolution.
- `impostor_transition_time`: reserved for future dithered crossfade (seconds).

One RGBA8 array layer is captured per eligible frame, with a 64 MiB color
storage budget. Missing or unfinished atlases retain original geometry.
The nearest capture direction is selected in mesh-local space and its
padded projected rectangle is placed on a camera-facing two-triangle quad.
Alpha uses screen-space dithered coverage and writes opaque depth. The
debug view is unlit and has planar depth, with no reconstructed normals.
Original meshes remain in shadows and secondary camera captures.
There is no view interpolation, mipmap generation, or transition fade yet.
Runtime material revision changes invalidate the atlas cache. Animated
material cels and inter-mesh depth ordering still need visual testing.
Look for `IMPOSTOR begin`, `IMPOSTOR ready` and `IMPOSTOR draw` with
`profile_renderer` enabled.
