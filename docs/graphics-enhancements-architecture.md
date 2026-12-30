# Graphics Enhancements architecture and implementation plan

This fork is a PSP emulator. Enhancements must be implemented against the PSP GE/rendering model; graphics hacks from PS1, PS2, GameCube, Wii, or PC injectors cannot be copied as if they were console-independent.

## Research references

- Dolphin separates graphics enhancements from baseline graphics settings, supports configurable post-processing shaders, and has per-game graphics mods that can replace selected pipeline behavior.
- PCSX2 supports per-game high-resolution texture replacements. Its documentation also warns that some generated framebuffer textures have unstable hashes and cannot be replaced generically.
- ReShade demonstrates a portable effect-chain model (color, sharpening, SMAA/SSAO, depth of field, bloom), but its Windows API injection model is not suitable for Android. The transferable idea is the effect graph and shader parameter system, not its injector.
- PPSSPP already has a post-shader chain and texture-shader infrastructure. The current PresentationCommon post-shader path operates on the final image, after the game's HUD has been composed.
- PPSSPP's render-manager unification design identifies a future shared command-list/frame-editing layer as the right place to insert passes between 3D scene rendering and HUD rendering.

## Product rule

The top-level **Melhorias** tab is reserved for fork-owned features. Native PPSSPP options such as internal resolution, texture replacement, texture scaling, anisotropic filtering, and standard filtering remain in **Gráficos**. Do not mirror native settings in Melhorias merely to make the page look full.

## Current fork-owned controls

- Contact-shadow approximation using the depth buffer and captured GE light/depth conventions.
- Temporal image stabilization using previous-frame history and neighborhood clamping. This is not motion-vector TAA.
- Frame blending for motion blur. This is not directional motion blur.
- Perspective far-clip multiplier. This is a game-dependent compatibility risk and should remain opt-in.

These effects currently process a composed framebuffer. They must not be described as physically correct dynamic shadows, true TAA, or geometry reconstruction.

## Target architecture

### 1. Enhancement manager and capability model

Create one manager owned by the GPU device/framebuffer lifecycle. It should:
- Query backend capabilities once per device restore (depth sampling, render targets, filtering, format support, MSAA restrictions).
- Build only the pipelines required by enabled effects.
- Keep a safe pass-through path: any failed allocation or shader/pipeline creation returns the original framebuffer unchanged.
- Recreate GPU resources after device loss and resolution changes.
- Record per-effect status and a concise failure reason for the diagnostics report.
- Enforce per-game configuration and explicit opt-in. No effect should silently change rendering for every game.

### 2. Pass graph, not one giant shader

Split effects into independently testable passes:
- Color operations: exposure, gamma, saturation, vibrance, color grading.
- Edge/clarity operations: CAS-like sharpening and optional FXAA.
- Bloom: threshold/downsample, separable blur, composite. Avoid a full-resolution multi-tap loop on low-end mobile GPUs.
- Depth effects: SSAO/contact shading only when depth convention and depth texture sampling are validated.
- Temporal effects: keep history resources separate, reset on scene/game changes, pause, resolution/backend changes, and large frame discontinuities.

A pass declares input/output formats, resolution scale, depth requirement, history requirement, and estimated cost. A pass is skipped if its requirements are not met.

### 3. Scene/HUD separation

Do not keep expanding depth-based effects on the final composed screen. That damages HUD/text and makes scene depth unreliable. The long-term solution is to use the PPSSPP render-manager/frame-command architecture to identify the 3D scene boundary, capture scene color/depth, run scene effects, and then compose HUD/UI afterward. Until that exists, clearly mark full-frame effects and keep their defaults off.

### 4. Textures and models

- Continue to use PPSSPP's existing per-game texture replacement and texture upscaling pipeline in Gráficos; do not duplicate its controls.
- Add fork-specific texture-pack tools only if they add functionality beyond the native loader: pack validation, compatibility metadata, missing-texture report, and per-game profiles.
- Generic model replacement, automatic mesh subdivision, skeleton reconstruction, and universal geometry upscaling are not available from a final framebuffer. They require game-specific mesh/vertex identification and animation compatibility. Implement these only as explicit per-game graphics mods with known test cases.

### 5. Per-game profiles and compatibility

Each enhancement should have a global default plus a per-game override. Store profile version, supported backends, required capabilities, known conflicts, and test coverage. Provide conservative presets (Compatibilidade, Equilibrado, Qualidade) but never auto-enable expensive effects without the user's consent.

## Validation strategy

1. Run static integration checks before builds.
2. Build PPSSPPHeadless and run the existing `frametests.py` suite against GE frame dumps.
3. Add deterministic synthetic GE captures for depth clear values, reversed depth, depth edges, HUD overlays, alpha blending, and resolution changes.
4. Run each capture with effects off and on, on software (baseline), GLES/OpenGL, and Vulkan where CI supports them.
5. Keep reference images and per-test logs. A crash/timeout is a test failure, not a pass.
6. Finish with physical Android testing on Adreno/Mali devices. Software-rendered CI cannot validate vendor GPU drivers.

## Immediate next engineering tasks

1. Keep the independent Melhorias tab and diagnostic file under regression checks.
2. Make shader/pipeline failures visible in the report and expose an effect status (available, unsupported, failed) without crashing.
3. Audit all FrameEffects render-state assumptions and backend implementations; add pass-through guards before expanding the shader.
4. Add an optional headless graphics-regression job to the manual-only workflow.
5. Only then add color/sharpening/bloom passes; add depth-based SSAO after scene/HUD separation work.

## Scope and honesty

No generic enhancement can turn every PSP game into a remastered game. Resolution scaling, texture replacement, post-processing, depth effects, and game-specific patches solve different problems. Geometry, lighting, and animation changes require information the PSP game actually supplies or game-specific reverse engineering. The emulator must report unsupported cases rather than showing controls that cannot work.
