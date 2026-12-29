# Moto E7 runtime and GPU-effects foundation

This branch is a conservative architecture experiment, not a claim that PSP software now runs natively on ARM or that every optional visual effect is production-complete.

## Host execution model

PSP software is Allegrex/MIPS32 code. An ARM Cortex-A53 cannot execute those instruction bytes as ARM instructions. The practical fast path remains translation: decode PSP instructions, lower them into an intermediate representation, then emit ARM64 host code. The interpreter remains a correctness fallback. AOT can move work out of the first session only for statically known code; dynamic modules, generated code and self-modifying code still require runtime translation and invalidation.

The persistent cache stores validated IR, not raw machine code. That avoids assuming a host ABI, register allocation, address layout, executable-memory policy or code-cache location stays stable between launches. A cache hit skips MIPS decode/IR construction, but the native backend still generates this session's machine code. A future native-code cache needs relocation records, host-feature and ABI fingerprints, executable-page lifecycle, and complete invalidation hooks before it can be considered safe.

## GPU-first presentation path

The PSP GE already maps its command stream to PPSSPP's hardware transform, draw engine, texture cache and framebuffer manager. The useful optimization is to stay on that path: keep game color and depth in GPU framebuffers, compose optional effects in one Thin3D fullscreen pass, and never read a frame back to the CPU just to apply an image effect.

The new `FrameEffects` stage is separate from PPSSPP's legacy user PostShader chain. Thin3D's ShaderWriter emits backend shader source; it is not a wrapper around the old PostShader pipeline. The stage runs before presentation and samples the PSP source color/depth directly on the GPU. The effects are per-game and off by default. With all switches off, the original framebuffer is presented and the effect pipeline/history targets are not created. Targets are reused and reset on resize/device loss. Video, multisampled and multi-layer/stereo sources are skipped.

## Implemented effect behavior

- **Depth contact shading:** reads the current GPU depth attachment and uses a small, bounded screen-space ray march oriented by compact metadata for up to four PSP GE lights. When a usable light projection is unavailable, it falls back to local depth discontinuities. The depth comparison uses a soft threshold to avoid a hard binary edge. This is a low-cost screen-space contact/AO-like effect, not a geometrically correct dynamic shadow map: it does not replay guest geometry into a light-space depth atlas and cannot create reliable long shadows or off-screen occlusion.
- **Temporal stabilization (TAA-like):** reuses the previous output, clips its color to a four-neighbor current-frame range, and accumulates it only where current/history color is stable. It can reduce shimmer, but it is not full TAA: there is no jittered projection sequence, per-pixel motion-vector attachment, or disocclusion-aware reprojection.
- **Motion trail (experimental):** uses a separate, small history weight gated by per-pixel frame difference. This creates a restrained frame-persistence trail on changing areas. It is not velocity-based directional motion blur and may leave faint trails on moving HUD/text. The trail weight is capped separately from temporal stabilization so enabling both does not simply add their maximum weights.

All three effects share one fullscreen draw. The scene snapshot used by the light-oriented contact pass is fixed-size and stores only four light descriptors; it does not allocate vectors or copy decoded guest vertices/indices on the emulation thread. The effects sample GPU attachments directly and perform no GPU-to-CPU readback. Temporal stabilization/trails use two reusable color targets; contact shading alone needs only one. On weak devices the main additional cost is GPU texture sampling and bandwidth, so effects remain opt-in.

## Compatibility and build registration

The common source is registered in CMake, Android NDK, libretro, Visual Studio and UWP project files. The pipeline uses Thin3D abstractions and the shared ShaderWriter. Runtime guards require hardware rendering and single-sample sources; contact shading additionally requires a depth attachment and depth-texture sampling support. Video and stereo/multi-layer frames bypass the effect stage.

Registration is not proof of backend shader compilation. The code still requires real builds and runtime verification on Android OpenGL ES, Vulkan, Windows D3D11, UWP and any Apple/Metal configuration used by the project. Device-loss, framebuffer resize, title transitions, depth-buffer formats and orientation changes also need runtime checks.

## Validation still required

No compilation or device test is claimed for this branch state. Before enabling any effect by default, verify:

1. Shader compilation and pipeline creation on each supported backend.
2. Color/depth sampling orientation and depth convention on representative games.
3. Framebuffer switching, render-scale changes, video playback, MSAA, stereo and device-loss recovery.
4. Visual ghosting on camera pans, moving characters, particles, menus and HUD/text.
5. GPU time, memory bandwidth and frame pacing on the Moto E7-class device, with each effect enabled alone and in combination.

The correct quality/performance decision is based on measured GPU time, not a user-facing performance profile. If a backend cannot sample the depth attachment safely, contact shading must remain unavailable while the other optional effects may still run.

## JIT I/O policy

Persistent IR serialization must not write files in the block-compilation path. The writer snapshots records and sends file operations to PPSSPP's low-priority I/O worker. The pending IR blocks are bounded to approximately 2 MiB before additional cache records are skipped for that session; gameplay and normal JIT compilation continue. Appends keep old record offsets stable, and the emulation thread can still read validated records while the worker appends. This is an IR cache, not a serialized ARM64 native-code cache: a hit saves MIPS decode and IR construction, but the backend still emits host code for the current process.

## Open-source references consulted

- [Dolphin's shader cache](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/ShaderCache.h) separates shader/pipeline identity, disk caches and asynchronous compilation. The PPSSPP changes here apply that separation only to the persistent IR writer; they do not import Dolphin code.
- [Playdead's temporal reprojection implementation](https://github.com/playdeadgames/temporal) uses a velocity buffer, reprojection and neighborhood clipping. This project currently has no general GE velocity buffer, so its temporal pass is deliberately more conservative.
- [PPSSPP graphics guidance](https://github.com/hrydgard/ppsspp-site/blob/main/docs/settings/graphics.md) notes hardware transform should stay enabled and that software skinning can be faster on older devices because it can combine draw calls. The current changes leave the existing PSP geometry path intact instead of replacing it with a costly CPU readback.
- [AMD FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) is a separate spatial-upscaling path worth evaluating later. It is not bundled into this effects pass.

## Deliberately not added

There is no neural-network inference running on the phone. A general model would consume the same scarce CPU/GPU bandwidth and memory that the emulator needs; it cannot make MIPS instructions execute directly on an ARM CPU. A future lightweight runtime tuner should use measured frame costs and capability checks, not an always-on model or user-facing performance profiles.
