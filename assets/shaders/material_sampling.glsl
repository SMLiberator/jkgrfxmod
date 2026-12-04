// Ordinary material sampling policy, injected at shader compilation.
// Keep the default identical to the original implicit texture() calls.
// Explicit textureLod/texelFetch reads elsewhere retain their original
// behavior, including reflection roughness and water's 1px tint sample.
#ifndef JKGM_MATERIAL_SAMPLING_INCLUDED
#define JKGM_MATERIAL_SAMPLING_INCLUDED
#ifdef JKGM_MATERIAL_NO_MIPS
#define JKGM_MATERIAL_SAMPLE(s,u) textureLod(s,u,0.0)
#define JKGM_NORMAL_SAMPLE(s,u) textureLod(s,u,0.0)
#else
#ifdef JKGM_MATERIAL_MIP_BIAS
#define JKGM_MATERIAL_SAMPLE(s,u) texture(s,u,JKGM_MATERIAL_MIP_BIAS)
#else
#define JKGM_MATERIAL_SAMPLE(s,u) texture(s,u)
#endif
#ifdef JKGM_NORMAL_MIP_BIAS
#define JKGM_NORMAL_SAMPLE(s,u) texture(s,u,JKGM_NORMAL_MIP_BIAS)
#else
#define JKGM_NORMAL_SAMPLE(s,u) texture(s,u)
#endif
#endif
#endif
