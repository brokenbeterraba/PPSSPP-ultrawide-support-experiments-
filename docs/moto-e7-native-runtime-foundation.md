# Moto E7 runtime and GPU-effects foundation

This branch is a conservative architecture experiment, not a claim that PSP software now runs natively on ARM or that every optional visual effect is production-complete.

## Host execution model

PSP software is Allegrex/MIPS32 code. An ARM Cortex-A53 cannot execute those instruction bytes as ARM instructions. The practical fast path remains translation: decode PSP instructions, lower them into an intermediate representation, then emit ARM64 host code. The interpreter remains a correctness fallback. AOT can move work out of the first session only for statically known code; dynamic modules, generated code and self-modifying code still require runtime translation and invalidation.

The persistent cache stores validated IR, not raw machine code. That avoids assuming a host ABI, register allocation, address layout, executable-memory policy or code-cache location stays stable between launches. A cache hit skips MIPS decode/IR construction, but the native backend still generates this session's machine code. A future native-code cache needs relocation records, host-feature and ABI fingerprints, executable-page lifecycle, and complete invalidation hooks before it can be considered safe.

## GPU-first presentation path

The PSP GE already maps its command stream to PPSSPP's hardware transform, draw engine, texture cache and framebuffer manager. The useful optimization is to stay on that path: keep game color and depth in GPU framebuffers, compose optional effects through Thin3D fullscreen passes, and never read a frame back to the CPU just to apply an image effect.

The new `FrameEffects` stage is separate from PPSSPP's legacy user PostShader chain. Thin3D's ShaderWriter emits backend shader source; it is not a wrapper around the old PostShader pipeline. Custom effects run before presentation, and the user's configured PostShader chain still runs afterward. The effects are per-game and off by default. With all switches off, the original framebuffer is presented and the effect pipeline/history targets are not created. Targets are reused and released/recreated when their dimensions or required count changes. Video, multisampled and multi-layer/stereo sources are skipped.

## Current pass layout

The implementation shares one Thin3D pipeline with a uniform-controlled pass mode:

- **Contact shading only:** one fullscreen pass into one reusable target.
- **Temporal stabilization or frame trails only:** one fullscreen pass per new PSP flip, using two ping-pong history targets.
- **Contact shading plus temporal effects:** a first pass shades into a separate intermediate target, then a second pass resolves that already-shaded image into the temporal ping-pong targets. This uses three reusable targets.

The intermediate target is important: the temporal neighborhood clamp must inspect the same shaded image that is being accumulated. It must not clamp against the unshaded source while the center pixel has already been darkened by shadows.

## Implemented effect behavior

- **Depth contact shading:** reads the current GPU depth attachment and uses a small, bounded screen-space ray march oriented by compact metadata for up to four PSP GE lights. When a usable light projection is unavailable, it falls back to local depth discontinuities. The depth direction and approximate far value/scale are derived from the PSP GE viewport Z scale and center. If those values are invalid or disagree across draws in the frame, contact shading is skipped for that frame. This is still a screen-space contact/AO-like effect, not a geometrically correct dynamic shadow map: it does not replay guest geometry into a light-space depth atlas and cannot create reliable long shadows or off-screen occlusion. The depth conversion is a bounded normalization, not full perspective-depth linearization.
- **Temporal stabilization (TAA-like):** reuses the previous output across alternating display framebuffer pointers, clips history color to a four-neighbor current-frame range, and reduces accumulation when the raw frame difference indicates a large change. The same PSP flip number can be presented more than once without advancing the ping-pong history twice. History is reset on resize/target reconfiguration, unsupported/video frames, device loss and save-state load. It can reduce shimmer, but it is not full TAA: there is no jittered projection sequence, per-pixel motion-vector attachment, or depth-aware reprojection/disocclusion test.
- **Motion trail (experimental):** uses a separate, small history weight gated by per-pixel frame difference, with rejection for large frame changes. This creates a restrained frame-persistence trail on changing areas. The trail and stabilization weights are composed as bounded history contributions rather than added without limit. It is not velocity-based directional motion blur and may leave faint trails on moving HUD/text.

All three effects use GPU-resident attachments and perform no GPU-to-CPU readback. The scene snapshot is fixed-size and stores only four light descriptors plus compact viewport-depth metadata; it does not allocate vectors or copy decoded guest vertices/indices on the emulation thread. No effect data is collected when the relevant option is disabled. On weak devices the main additional cost is GPU texture sampling, render-target storage and bandwidth, so effects remain opt-in.

## Compatibility and build registration

The common source is registered in CMake, Android NDK, libretro, Visual Studio and UWP project files. The pipeline uses Thin3D abstractions and the shared ShaderWriter. Runtime guards require hardware rendering and single-sample sources; contact shading additionally requires a depth attachment, depth-texture sampling support and a stable viewport-depth convention. Video and stereo/multi-layer frames bypass the effect stage.

Registration and static source inspection are not proof of backend shader compilation. The code still requires real builds and runtime verification on Android OpenGL ES, Vulkan, Windows D3D11, UWP and any Apple/Metal configuration used by the project. Device-loss, framebuffer resize, title transitions, depth-buffer formats, output orientation, and interaction with user PostShaders also need runtime checks.

## Phase 0 review status

The following source-level issues from the implementation guide have been addressed:

1. Temporal history no longer resets merely because the source framebuffer pointer alternates. The PSP flip counter identifies new frames, and duplicate presentations do not advance history twice.
2. The fullscreen quad now follows the same top-left UV convention as `Draw2D::Blit`.
3. Shadow and temporal processing are separate passes, so temporal neighborhood clipping receives the already-shaded image.
4. The configured user PostShader chain is preserved after the custom effects.
5. Savestate loading explicitly resets temporal history.
6. Contact shading uses captured viewport Z direction/range metadata and refuses frames with invalid or inconsistent depth conventions.
7. Large raw frame changes reduce temporal history weight to avoid blending across obvious scene changes.

These are code-review fixes only. No compilation, shader validation, visual comparison or device profiling has been performed.

## Validation still required

Before considering Phase 0 complete, verify:

1. Shader compilation and pipeline creation on each supported backend.
2. Image orientation and texel alignment on Vulkan, GLES and D3D11.
3. Near/far depth behavior with positive and negative GE viewport Z scale, including games that change viewport state mid-frame.
4. History stability in double-buffered games, repeated presentation of the same flip, pause/resume, framebuffer resize, video playback, MSAA, stereo, device loss and savestate load.
5. The user's PostShader chain still runs after custom effects and can use its own previous-frame features.
6. Visual ghosting on camera pans, scene cuts, moving characters, particles, menus and HUD/text.
7. GPU time, memory bandwidth and frame pacing on the Moto E7-class device, with each effect enabled alone and in combination.

The correct quality/performance decision is based on measured GPU time, not a user-facing performance profile. If a backend cannot sample the depth attachment safely, contact shading must remain unavailable while the other optional effects may still run.

## Later phases from the guide

The next architectural steps remain separate work and have not been started:

- **Phase 1:** define a safe 3D/HUD boundary, capture current/previous camera state, and add debug views for depth, HUD mask, velocity and light direction. The boundary must keep a fallback because some games draw 2D backgrounds early or read their own framebuffer.
- **Phase 2:** add jittered projection, camera/object velocity, reprojection, disocclusion rejection and directional motion blur. The current temporal blend must not be renamed as full TAA or motion blur.
- **Phase 3:** record/replay the appropriate opaque GE draws without copying guest geometry to the emulation thread; build a light-space depth target and PCF shadow pass. This is experimental and game-dependent.
- **Phase 4:** consider half-resolution AO, bloom, LDR color grading, sharpening and spatial upscaling, each independently switchable and measured.
- **Phase 5:** compare JIT/cache modes, Vulkan vs OpenGL and CPU/GPU frame-time percentiles on the actual target device.

## JIT I/O policy

Persistent IR serialization must not write files in the block-compilation path. The writer snapshots records and sends file operations to PPSSPP's low-priority I/O worker. The pending IR blocks are bounded to approximately 2 MiB before additional cache records are skipped for that session; gameplay and normal JIT compilation continue. Appends keep old record offsets stable, and the emulation thread can still read validated records while the worker appends. This is an IR cache, not a serialized ARM64 native-code cache: a hit saves MIPS decode and IR construction, but the backend still emits host code for the current process.

## Open-source references consulted

- [Dolphin's shader cache](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/ShaderCache.h) separates shader/pipeline identity, disk caches and asynchronous compilation. The PPSSPP changes here apply that separation only to the persistent IR writer; they do not import Dolphin code.
- [Playdead's temporal reprojection implementation](https://github.com/playdeadgames/temporal) uses a velocity buffer, reprojection and neighborhood clipping. This project currently has no general GE velocity buffer, so its temporal pass is deliberately more conservative.
- [PPSSPP graphics guidance](https://github.com/hrydgard/ppsspp-site/blob/main/docs/settings/graphics.md) notes hardware transform should stay enabled and that software skinning can be faster on older devices because it can combine draw calls. The current changes leave the existing PSP geometry path intact instead of replacing it with a costly CPU readback.
- [AMD FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) is a separate spatial-upscaling path worth evaluating later. It is not bundled into this effects pass.

## Deliberately not added

There is no neural-network inference running on the phone. A general model would consume the same scarce CPU/GPU bandwidth and memory that the emulator needs; it cannot make MIPS instructions execute directly on an ARM CPU. A future lightweight runtime tuner should use measured frame costs and capability checks, not an always-on model or user-facing performance profiles.
