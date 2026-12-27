# PSP GPU native-efficiency architecture

Status: source audit and implementation plan; no renderer code changed and no builds/tests run.

## 1. Objective

Reduce CPU time, driver overhead, memory traffic, GPU stalls, and avoidable work while preserving PSP GE behavior. "More native" means submitting work efficiently to the device's actual Vulkan or OpenGL ES implementation. It does not mean bypassing the PSP GE compatibility layer or assuming PSP commands are directly executable by a modern GPU.

This work is independent of the Allegrex AOT CPU recompiler. AOT-native CPU execution does not make the PSP GE command stream native to the host GPU.

## 2. Existing renderer structure found in this branch

The repository already has substantial GPU backend infrastructure. The optimization effort must extend and measure these systems instead of introducing duplicate abstractions:

- Shared GE/state and draw preparation: `GPU/GPUCommon.cpp`, `GPU/GPUCommon.h`, `GPU/Common/DrawEngineCommon.*`.
- Shared shader generation and vertex decoding: `GPU/Common/FragmentShaderGenerator.*`, `GPU/Common/VertexShaderGenerator.*`, `GPU/Common/VertexDecoderCommon.*`.
- Vulkan draw submission: `GPU/Vulkan/DrawEngineVulkan.*`.
- Vulkan shader management: `GPU/Vulkan/ShaderManagerVulkan.*`.
- Vulkan pipeline management and cache: `GPU/Vulkan/PipelineManagerVulkan.*`.
- GLES draw submission and shader management: `GPU/GLES/DrawEngineGLES.*`, `GPU/GLES/ShaderManagerGLES.*`.
- Backend-specific framebuffer and texture managers remain responsible for PSP framebuffer/texture semantics.

The Vulkan pipeline manager already owns a pipeline cache and has lifecycle handling for asynchronous pipeline compilation. Shader compilation also has an existing parallelization path. Therefore, do not add a second generic shader/pipeline cache before auditing persistence, invalidation, driver identity, and cache serialization already present in the shared Vulkan/render-manager layers.

## 3. Optimization priorities

### P0 — Establish cost ownership without hot-path instrumentation

Read the existing profiler scopes and backend code paths. Identify expensive operations already measured by the project. Do not add always-on per-frame counters, polling, background profiling, automatic tuning, or allocations in draw submission. Any new diagnostics must be opt-in, bounded, and outside the default hot path.

### P1 — Avoid redundant CPU-side state work

Audit shared draw preparation and backend state mapping for:
- repeated state comparisons and redundant API calls;
- redundant vertex decoding or repeated conversion of unchanged vertex formats;
- redundant uniform/descriptor updates;
- avoidable pipeline-key reconstruction and lookup;
- repeated texture/framebuffer state derivation.

Use existing dirty flags, hashes, and caches where valid. Add narrowly scoped dirty-state tracking only when invalidation is explicit and complete. Never skip a state update based on an incomplete key.

### P2 — Reduce transfer and synchronization costs

Audit vertex/index upload paths, texture upload/update paths, framebuffer readbacks, render-target copies, and CPU/GPU waits.

Preferred direction:
- reuse bounded upload buffers/ring allocations where the backend already supports them;
- batch small uploads and state changes;
- keep data GPU-resident when subsequent operations can consume it there;
- avoid readback unless PSP-visible CPU access requires it;
- use asynchronous queue/render-manager paths already supported by the backend;
- preserve ordering, fences, guest-visible memory coherence, and device-loss handling.

Do not introduce unbounded staging allocations or larger permanent buffers that penalize low-memory devices.

### P3 — Improve pipeline and shader readiness

Audit existing Vulkan pipeline cache persistence and shader cache identity/invalidation. Prefer stable, driver/device-specific cache reuse and safe background compilation already supported by the renderer. Avoid blocking pipeline creation in gameplay when a valid fallback path exists. Do not precompile every possible state combination: the combinatorial state space can waste storage, RAM, and startup time.

For GLES, preserve shader/program caches and avoid duplicate compile/link work. GLES has different driver capabilities and must not inherit Vulkan-only assumptions.

### P4 — Reduce draw submission overhead

Inspect batching opportunities in the shared draw engine and backend submitters. Combine only draws with compatible render state, texture bindings, vertex format, framebuffer, and ordering semantics. PSP blending, depth/stencil, texture feedback, and framebuffer effects can make apparently similar draws non-combinable.

### P5 — Device-specific capabilities, conservative fallbacks

Choose backend paths using capabilities already queried from the driver. Optional paths must be disabled when unsupported or unreliable. No forced Vulkan, no Vulkan-only implementation, and no assumption that extensions behave identically across vendors.

## 4. Hard constraints

- Preserve PSP GE semantics and game compatibility.
- Keep Vulkan and OpenGL ES supported.
- No mandatory extra CPU work per frame.
- No continuous profiling, background benchmark, polling, or auto-tuning.
- No unbounded memory growth; upload/cache memory must have explicit limits and eviction.
- No CPU readback or GPU wait unless required for guest-visible correctness.
- Keep low-end devices viable; avoid features that trade a tiny high-end gain for large memory or CPU costs.
- AOT CPU work and GPU renderer work remain separate performance domains.

## 5. Required audit before code changes

Inspect and trace the real call paths for:
1. GE command processing to shared draw preparation.
2. Vertex decode/transform and vertex/index upload.
3. Shader key generation, shader lookup/compile, and cache persistence.
4. Vulkan pipeline lookup/creation/cache persistence.
5. GLES program lookup/compile/link/cache persistence.
6. Texture cache updates, framebuffer copies, readbacks, and synchronization.
7. Existing profiler scopes and backend capability checks.

For every proposed change, record: current path, redundant work removed, correctness/invalidation rule, memory bound, backend applicability, and expected CPU/GPU/transfer impact.

## 6. Acceptance criteria

A change is accepted only when:
- it preserves image output and PSP-visible framebuffer/memory behavior;
- it does not add recurring allocations, locks, or expensive state scans to the draw hot path;
- cache invalidation includes shader source, render state, device/driver identity, and relevant backend version;
- buffer reuse is bounded and safe across frames/fences;
- CPU/GPU synchronization remains correct;
- Vulkan and GLES have explicit supported/fallback behavior;
- on-device measurements show a real improvement in CPU time, GPU time, bandwidth, or frame pacing without a material RAM, power, or compatibility regression.

No performance percentage is promised before measurements.

## 7. Current implementation status

This commit adds architecture and audit requirements only. It does not change renderer behavior, add instrumentation, run builds, run tests, or trigger GitHub Actions.

## 8. Implemented in this branch

### Vulkan descriptor update batching

`Common/GPU/Vulkan/VulkanRenderManager.cpp` now builds descriptor writes into fixed-size batches of at most 16 descriptor sets (up to 80 individual writes with the current five-binding layout) and submits each batch through one `vkUpdateDescriptorSets` call. The scratch arrays are bounded stack storage; no persistent cache, unbounded container, background work, or extra per-draw allocation was introduced.

The existing adjacent-descriptor reuse remains in place. Its look-back now begins with the second newly queued descriptor set, so the first pair is also eligible for deduplication.

This reduces host-side Vulkan driver calls on batches of unique descriptor sets while preserving the binding payloads, descriptor-pool ownership, per-frame lifecycle, and existing profiling counters. It does not change shaders, geometry, synchronization, or PSP-visible rendering behavior.

### OpenGL ES audit result

The GLES path already avoids repeating fragment-program binding when the active vertex/fragment shader pair is unchanged, maintains shader ID and linked-program caches, and records GL state through `GLRenderManager`. The command cleanup path coalesces repeated viewport, scissor, blend, and stencil state changes before draw boundaries. No speculative GLES change was made because the corresponding duplicate work is already guarded or coalesced.

### Validation status

The Vulkan batching change has been committed but still requires the Android and general build workflows on this branch. No runtime GPU performance result is claimed until device testing is performed.
