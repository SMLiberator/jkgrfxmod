# Experimental impostor atlas capture

Set `experimental_impostors` and `profile_renderer` to true; leave
`experimental_auto_3do_lod` false for this first capture-only prototype.
The original model is always drawn normally.

- `impostor_atlas_views`: directions per octahedral axis (2–16).
- `impostor_standard_resolution`: texels per JKU of model bounding diameter.
- `impostor_max_resolution`: upper limit on the power-of-two view side.
- `impostor_screen_size`: reserved for future projected-diameter selection.
- `impostor_transition_time`: reserved for future dithered crossfade (seconds).

Only verified single-node, single-mesh static Cog 3DOs currently qualify.
One RGBA8 texture-array layer is captured per eligible frame; the cache is
limited to 64 MiB of color storage. The capture is unlit, with transparent
background, hard alpha masking and fractional coverage for translucent
materials. Emission, lighting, reflection and unsupported blend modes are
not baked. The capture records conservative projected bounds with padding
for future tight-quad rendering; exact alpha bounds and mipmaps are deferred.
Look for `IMPOSTOR begin` and `IMPOSTOR ready` in the renderer log.
There is no debug billboard, automatic replacement, or reflection integration yet.
