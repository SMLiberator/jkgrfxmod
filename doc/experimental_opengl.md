# Experimental OpenGL infrastructure

The experimental branch negotiates core contexts from 4.6 down through 4.3, then falls back to 3.3. The renderer still uses its existing GLSL 330 shaders and rendering algorithms.

`experimental_gl_version` in jkgm.json:
- 0 (default): try 4.6, 4.5, 4.4, 4.3, 3.3.
- 33: request 3.3 only, disable supplemental modern features even if the driver supplies a higher version.
- 43, 44, 45, 46: set the maximum requested version, falling back through 4.3 to 3.3.

WGL can supply a higher context than requested. The supplemental loader uses the lower of the selected and reported versions. GL_CONTEXT logs attempted/selected and actual versions, vendor, renderer, GLSL, and effective feature ceiling. GL_CAPS reports core version + resolved function availability; direct_state_access refers specifically to the buffer subset currently loaded. No extension-only capabilities are assumed. GL_LIMITS reports compute and SSBO limits when available.

No compute shaders, persistent mapping, indirect drawing, or Hi-Z are used by this change. Compare 0 vs 33 with identical renderer settings. The existing generated GLAD 3.3 loader remains intact.

## Persistent instance-buffer experiment

Set `experimental_persistent_instance_buffer` to true (default false) on OpenGL 4.4 or newer. The existing opaque 3DO instance texture-buffer layout and shaders remain unchanged. Three independent coherent persistent mappings are reused only after their GPU fences signal; busy slots cause a fallback to the original mutable buffer upload instead of waiting. Unsupported capability or mapping failure also falls back. `PERF persistent_instance_buffer` reports cumulative attempts through the persistent path, bytes, busy fallbacks, allocations, failures and unsupported counts every 120 profiled attempts. Compare with false at the same OpenGL version and otherwise identical settings. No sprite, reflection, mesh or world uploads are changed.
