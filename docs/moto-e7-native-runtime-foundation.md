# Moto E7 runtime and GPU foundation

This branch is a foundation, not a claim that the emulator has become a native PSP runtime.

## Host execution model

PSP software is Allegrex/MIPS32 code. An ARM Cortex-A53 cannot execute those instruction bytes as ARM instructions. The practical fast path remains translation: decode PSP instructions, lower them into an intermediate representation, then emit ARM64 host code. The interpreter remains a correctness fallback. AOT can move work out of the first session only for statically known code; dynamic modules, generated code and self-modifying code still require runtime translation and invalidation.

The persistent cache stores validated IR, not raw machine code. That avoids assuming a host ABI, register allocation, address layout, executable-memory policy or code-cache location stays stable between launches. A cache hit currently skips MIPS decode/IR construction, but it still invokes the native backend to generate this session's machine code. A future native-code cache needs relocation records, host-feature and ABI fingerprints, executable-page lifecycle, and complete invalidation hooks before it can be considered safe.

## GPU-first path

The PSP GE already maps its command stream to PPSSPP's hardware transform, draw engine, texture cache and framebuffer manager. The useful optimization is to stay on that path: keep game color and depth in GPU framebuffers, compose effects in one Thin3D pass, and never read a frame back to the CPU just to apply an image effect. This is shared across Vulkan and OpenGL ES through Thin3D.

The new FrameEffects stage is independent of the legacy user PostShader chain. Its render pipeline, history buffers, settings and lifetime are owned by the new FrameEffects module; Thin3D's shader writer is used only to emit backend-compatible shader source, not to run the old post-shader stack. It runs before presentation and keeps the PSP source framebuffer resident on the GPU. When all switches are off, it returns the original framebuffer without allocating targets or compiling the effect pipeline. Targets are reused and invalidated on resize/device loss. The stage skips video frames, multisampled targets and stereo-layer targets.

## Optional real-time image effects

All three switches are disabled by default and are per-game:

- **Depth contact shading** samples the depth attachment and darkens strong local depth discontinuities. It is a cheap screen-space contact/AO-like cue, not a physically correct shadow map. The PSP guest does not provide a general scene-light/caster list to the final framebuffer stage, so true dynamic light-space shadows require instrumenting the GE draw stream and additional geometry passes.
- **Temporal stabilization (TAA-like)** clamps previous-frame color into a small current-frame neighborhood before blending. It can reduce shimmer, but it is not full TAA: the general GE path does not provide motion vectors or previous object transforms. Camera motion and disocclusion can still ghost.
- **Frame-blend motion blur** uses a small, difference-gated history blend. Without per-pixel velocity vectors it cannot produce correct directional blur; aggressive weights would smear HUDs and high-contrast movement.

These are conservative prototypes. They need real-device profiling and visual comparison before defaults or algorithms change. The target device has a low-power Cortex-A53 CPU and PowerVR GE8320 GPU, so the effect path uses one fullscreen draw, two reusable color targets and no GPU-to-CPU transfer.

## Next GPU steps

A true temporal reconstruction path needs an explicit motion-vector attachment (or per-vertex previous clip positions) and a frame-jitter sequence. True dynamic shadows need guest draw/primitive metadata, light/caster inference, a depth atlas or a carefully bounded screen-space method. Neither can be reconstructed reliably from the final color image alone.

## JIT I/O policy

Persistent IR serialization must not write files in the block-compilation path. The writer now snapshots records and sends file operations to PPSSPP's low-priority I/O worker. The pending IR blocks are bounded to approximately 2 MiB before additional cache records are skipped for that session; gameplay and normal JIT compilation continue. Appends keep old record offsets stable, and the emulation thread can still read validated records while the worker appends. This is an IR cache, not a serialized ARM64 native-code cache: a hit saves MIPS decode and IR construction, but the backend still emits host code for the current process.

## Open-source references consulted

- [Dolphin's shader cache](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/ShaderCache.h) separates shader/pipeline identity, disk caches and asynchronous compilation. The PPSSPP changes here apply that separation only to the persistent IR writer; they do not import Dolphin code.
- [Playdead's temporal reprojection implementation](https://github.com/playdeadgames/temporal) uses a velocity buffer, reprojection and neighborhood clipping. This project currently has no general GE velocity buffer, so the new pass uses only conservative history clamping and must not be described as full TAA.
- [PPSSPP graphics guidance](https://github.com/hrydgard/ppsspp-site/blob/main/docs/settings/graphics.md) notes hardware transform should stay enabled and that software skinning can be faster on older devices because it can combine draw calls. The current changes leave the existing PSP geometry path intact instead of replacing it with a costly CPU readback.
- [AMD FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR) is a separate spatial-upscaling path worth evaluating later. It is not bundled into this first GPU-effects pass.

## Deliberately not added

There is no neural-network inference running on the phone. A general model would consume the same scarce CPU/GPU bandwidth and memory that the emulator needs; it cannot make MIPS instructions execute directly on an ARM CPU. A future lightweight runtime tuner should use measured frame costs and capability checks, not an always-on model or user-facing performance profiles.

