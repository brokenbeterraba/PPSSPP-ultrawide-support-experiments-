# Graphics enhancements roadmap

This document separates enhancements that can reuse PPSSPP's current rendering path from features that need frame editing and per-game geometry metadata.

## Available in the current UI

- Internal rendering resolution and texture filtering controls.
- Anisotropic filtering.
- Existing texture replacement and texture upscaling/deposterization.
- Experimental screen-space contact shading, with explicit strength and maximum screen-space ray reach controls.
- Existing temporal color stabilization and frame-blend motion approximation.

The shadow reach control is measured in output-buffer pixels. It is intentionally not presented as a world-space distance: the current pass does not reconstruct a reliable linear world depth or use each game's camera near/far planes.

## Current limitations

The current `FrameEffects` pass runs after the game's displayed framebuffer is assembled. It can sample final color/depth attachments, but cannot reliably distinguish the 3D world from HUD elements. Its contact shadow is therefore a depth-based screen-space approximation, not a full light-space shadow map, and it depends on the game's depth convention and available GE light metadata.

Texture replacement is per-game and hash-based. It improves texture detail but does not alter the game's vertex meshes, skeletons, or animation data. Generic mesh subdivision/model replacement is not exposed as a toggle because it would need safe per-draw identity, topology, UV, skinning, and animation handling.

## Work required for reDS-style shadows and model improvements

1. Record GE draws into a shared frame command list, preserving framebuffer/depth addresses, through-mode boundaries, transforms, texture/shader identities, and a stable per-draw key.
2. Identify the 3D scene end and HUD start, with per-game overrides for render-to-texture/reflection/shadow-map games.
3. Add a depth-only replay or Z prepass, resolve/sample depth on each backend, then calculate AO and shadow terms before HUD composition.
4. For true dynamic shadows, build light-space shadow maps from supported PSP GE lights and replay relevant occluder draws into those maps. Keep screen-space AO as a separate optional effect.
5. Add a per-game model asset pipeline only after draw identities and transform/skin metadata are stable; use explicit replacement manifests instead of guessing model matches.
6. Test frame captures and reference games on OpenGL, Vulkan, and Metal. GLES devices without sampleable depth should gracefully disable depth-based effects.

The render-manager unification design in `docs/render-manager-unification.md` already identifies shared frame editing, scene/HUD separation, depth prepasses, and replay as the architectural foundation. Implement these stages independently so every backend remains usable after each step.

## Backend hardening notes (2026-12-29)

- Vulkan shader-module creation now rejects a null device, null source, or zero-length source before compilation, and copies exactly the byte count supplied by the ShaderModule interface. It no longer assumes shader input is null-terminated.
- OpenGL shader creation is queued to the GL render thread. A non-null GLRShader wrapper only confirms queue submission; it does not prove that the driver compiled or linked the shader. Runtime validation must inspect the asynchronous GL compile/link result rather than treating wrapper creation as success.
- These changes are source-level hardening only. No Android build or visual validation has yet been confirmed for this branch.

## Implementation stages before claiming full functionality

### Stage A — make the existing post-process path safe

- Treat depth sampling as optional per backend and per framebuffer. A device capability alone is not enough: the actual displayed framebuffer must have a sampleable depth attachment, be single-sampled, and have a stable depth convention for the current frame.
- Keep the effect output in separate color-only targets; never sample an attachment while it is bound for writing.
- If shader, sampler, or target creation fails, return the original framebuffer unchanged and avoid retrying expensive allocation every frame at the same dimensions.
- Reset temporal history after resize, backend/device recreation, video playback, skipped frames, and changes to effect enablement.
- Add debug counters for pipeline creation, depth availability, target allocation failures, and effect bypass reasons. Counters must be optional and must not require guest-memory readbacks.

### Stage B — build a scene/depth capture path

- Capture GE draw boundaries and the state needed to replay a draw: vertex/index ranges, primitive type, texture identity, framebuffer/depth addresses, viewport/scissor, depth and blend state, culling, and model/view/projection transforms.
- Identify 3D scene draws separately from 2D through-mode/HUD draws. Do not infer this only from the final framebuffer or a global draw count.
- Resolve the actual depth attachment into a sampleable single-sample texture where the backend requires it. OpenGL ES and Vulkan must expose the same normalized depth convention to the effect pass.
- Reject frames with mixed or ambiguous depth conventions rather than producing incorrect shadows.

### Stage C — real ambient occlusion and shadows

- Add depth reconstruction using the captured projection parameters (near/far and reversed-Z state where applicable), not a fixed screen-space multiplier.
- Implement a low-resolution depth prepass and separable blur for AO, with bilateral depth-aware upsampling. Expose AO radius, intensity, and quality separately from shadow distance.
- Implement light-space shadow maps from supported GE lights. Render eligible opaque scene draws into the map, apply bias and filtering, then composite the result before HUD rendering.
- Keep contact shadows and AO separate from direct-light shadows; each must be independently switchable and have a low-cost mobile preset.

### Stage D — model and geometry enhancement

- Introduce stable per-draw identifiers and a per-game manifest before supporting replacement meshes.
- Define a versioned model format that stores vertex attributes, indices, material/texture references, skeleton bindings, and animation compatibility metadata.
- Validate replacement topology and skinning against the original draw; fall back to the original mesh on any mismatch.
- Do not promise automatic polygon enhancement for arbitrary PSP games. Mesh subdivision can break UV seams, hard edges, skin weights, and game-specific vertex effects unless handled per asset.

## Acceptance criteria

- The default configuration must render identically to the unmodified path when all enhancements are disabled.
- Enabling one effect must not make the other effect's resources mandatory.
- Unsupported depth formats, MSAA, video frames, missing light data, and failed allocations must fall back to the original framebuffer without a crash.
- OpenGL ES and Vulkan must pass the same test scenes: depth discontinuities, reversed depth, render-to-texture, HUD composition, resolution changes, pause/resume, and device loss/recreation.
- Measure GPU time and memory at native resolution and 2x/3x internal resolution on low-end mobile hardware. Do not enable expensive presets by default.
- A feature is not marked supported until it has a successful build and visual validation on both backends; compilation alone does not prove correct rendering.


## OpenGL shader failure semantics (2026-12-30)

Further inspection of `Common/GPU/OpenGL/GLQueueRunner.cpp` confirms that shader compilation is performed synchronously on the GL render thread when queued init steps are consumed. The result is stored in `GLRShader::failed` and the driver info log is retained in `GLRShader::error`. However, the current code sets `GLRShader::valid = true` after the compile attempt even when `GL_COMPILE_STATUS` is false. The field currently has no other in-repository readers, so changing it alone would not prevent an invalid program from being bound. Program link failure currently exits the create-program step before uniform setup, but the wrapper remains non-null and there is no explicit linked/ready state on `GLRProgram`.

Do not add a blocking flush/wait to the normal shader creation path: shader and program creation are deliberately queued to the GL thread, and a synchronous wait can deadlock if called from that thread or disrupt frame scheduling. The next safe implementation step is to add explicit readiness/failure state and ensure failed programs are not bound or drawn, with a fallback path for optional frame effects. This needs a complete call-site/lifetime audit before code changes.

### Temporary diagnostic log for device testing

The next Android test build should produce a plain-text diagnostic log in the emulator's writable PPSSPP data directory, containing build/branch identifier, Android/API and GPU/driver information where available, selected graphics backend, frame-effects settings, and relevant shader/pipeline failure messages. Avoid logging ROM paths, account data, or other personal information. Keep this diagnostic output temporary and remove the automatic file generation after the graphics investigation is complete. The existing general file-logging setting is disabled by default, so merely relying on the normal logger will not satisfy this requirement; runtime path selection and opt-in/retention behavior still need implementation and verification.
