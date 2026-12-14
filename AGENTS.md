# JkGRfxMod contributor guide

This file provides orientation and compatibility constraints for anyone (including coding agents) working in this repository. It is **not** a mandate to continue a particular experiment or preserve a previous assistant's proposed architecture. Inspect the current branch and form your own evidence-based conclusions.

## Project and environment

- JkGRfxMod extends JkGfxMod for *Star Wars Jedi Knight: Dark Forces II* and the JkGR mod. It hooks a particular patched 32-bit Jedi Knight executable and, for some features, a matching JK.dll. Original game binaries are not distributed here.
- The main build target is Windows x86 / Visual Studio 2022, solution `jkgfxmod.sln`. The maintainer also tests the game under Wine on Linux with an AMD integrated GPU. Favor low CPU submission overhead and moderate GPU/memory use, without assuming one machine's measurements generalize.
- Renderer changes must preserve observable game/COG behavior, native fallback, and correctness in main, reflection, shadow and auxiliary passes. Optional experiments should fail safely on unsupported engine binaries or GL capabilities.
- Read `README.md`, `doc/install.md`, `doc/config.md` and relevant focused documentation before editing. Code, configuration and tests on the **checked-out branch** are authoritative when older documentation disagrees.

## Where to look

- `renderer/main.cpp`: native hooks, 3DO admission/preparation, model and mesh source caches, pose reuse, COG/native integration, GPU submission.
- `renderer/renderer.cpp`, `renderer/gpu_3do_*.hpp`: rendering passes, geometry records, instancing, articulated GPU sources, compatibility paths.
- `renderer/native_3do_direct_model.hpp`, `renderer/articulated_cached_pose.hpp`, `renderer/articulated_pose_targets.hpp`, `renderer/native_mesh_revision.*`: native hierarchy traversal, pose/source identity, revision tracking.
- `assets/jkgm.json`: sample configuration; `doc/config.md`: option explanations; `assets/shaders/`: shader implementations.
- `tests/` and `.github/workflows/main.yml`: CPU regressions and Windows x86 CI. `doc/3do_cpu_submission.md`, `doc/experimental_opengl.md`, `doc/impostors.md` describe specialized paths.

## Engine and cache invariants

1. **Mesh data and pose are independent.** Editing vertices, faces, materials, mesh slots, or mesh-to-node assignments must not *invalidate* a previously sampled node pose or force an off-cadence animation evaluation. Revalidate/rebuild affected geometry, source mappings and draw records separately. A genuinely changed hierarchy topology, node identity or active/cut state may require rechecking node coverage or remapping a palette; do not conflate that with a mesh revision.
2. **Node transforms are not just rotations.** Preserve translations, orientation, parent composition, pivots, scale/mirroring where supported, and Thing world placement. Audit world/local reconstruction for both position and basis. A correctly oriented joint at the wrong position is a failure.
3. **Distinguish model-wide and per-Thing state.** `SetModelNode*` COG changes operate on the shared model's authored nodes; KEY tracks, head pitch, other procedural motion and joint matrices can be specific to an individual Thing. Do not invent per-Thing model-node edits or assume a model filename uniquely identifies geometry (`CloneModel` can diverge).
4. **Hierarchy traversal follows the root and its descendants.** Disconnected dummy nodes are not automatically drawable. Meshless reachable nodes may still be important for pose and child transforms. Keep skeleton coverage separate from drawable-mesh coverage; respect native amputation/cut rules.
5. **Baked, live articulated and sampled-pose paths serve different cases.** Only bake geometry shared across Things when an independent live Thing pose is not required. A puppet allocation alone is not proof that animation is currently contributing, nor proof that it is safe to bake. Preserve native animation precedence and exact fallback semantics.
6. **FPS-limited animation is a performance experiment, not merely visual throttling.** Between scheduled samples, the intended optimization is to avoid unnecessary native pose evaluation, joint preparation, source work and redundant palette uploads where possible. Do not silently resample because a mesh changed or another rendering pass used the model. Keep a per-Thing sampling cadence; test both movement and translation.
7. **Never sacrifice parity to claim a fast path.** Respect masked/blended alpha behavior, ordering, model lighting, animation visibility, decals, shadows/reflections, Camera HUD exemptions and native compatibility. For unsafe sources or unverified addresses, use an explicit conservative fallback and report why.
8. **Native binary hooks require proof.** JKGM/JK.dll addresses and structs are version-specific. Verify signatures/layouts and readable ranges rather than importing OpenJKDF2 offsets verbatim. Keep native engine state and COG ABI untouched unless an explicit change requires otherwise.

## Working and verification practices

- Before changing performance code, state the suspected bottleneck and the work the proposed path actually skips. Measure end-to-end frame time as well as CPU and GPU subtotals; an optimization that only moves cost or creates extra submissions may regress performance.
- Keep unrelated cleanup and speculative feature work outside a focused patch. Prefer existing controls and infrastructure to proliferating configuration switches. Preserve a rollback/baseline path for experiments.
- For 3DO changes, exercise (as relevant): a single-mesh prop, a static multi-mesh car, cloned/mutated geometry, active KEY actors, idle puppets, shared-model COG node edits, amputated branches, meshless ancestors, transparent components, moving Things, and repeated main/reflection/shadow views.
- The standard CI build uses `MSBuild.exe -t:Build -p:Configuration=Release -p:Platform=x86 -p:PlatformToolset=v143 jkgfxmod.sln` and runs focused executables from `tests/`. Add isolated CPU tests for deterministically testable policies; use Windows CI for compiler verification and an in-game test for visual/animation/parity claims.
- Record the exact branch/commit, configuration, test scene, visible actors, and relevant log counters when reporting results. Distinguish **implemented**, **build-tested**, **in-game verified**, and **hypothesized**. Never report the first as proof of the others.
- Treat the experimental branch as a research platform. Propose simpler alternatives when measurements support them; do not assume impostors, baked geometry, or a particular articulated implementation must win.

## How to start a task

Inspect the latest relevant code and history; reproduce or narrowly instrument the problem if possible; identify the source of truth for native semantics; implement the smallest coherent fix; run available tests; and summarize changes, remaining uncertainty, and commands/results. Ask for the maintainer's in-game observations only when they cannot be obtained from automated tests.
