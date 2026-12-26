# Native execution architecture for the PSP AOT runtime

Status: architecture baseline; source audit only. No build or runtime test is implied.

## Objective

Move as much game-side Allegrex work as can be translated correctly into host-native code, while keeping PPSSPP responsible for PSP machine semantics and services. The target is lower CPU overhead and better frame pacing, including on low-end devices, without adding background work or automatic device profiles.

This is an execution architecture, not a promise that every PSP game can become a standalone native application or that all emulation can be removed.

## Non-goals

- No automatic "weak / balanced / powerful device" profiles.
- No background analysis, recompilation, shader compilation, or cache warming that competes with gameplay by default.
- No replacing the PSP GPU command processor with direct game-to-GPU calls.
- No translating unsupported instructions speculatively.
- No raw host JIT code pointers persisted across process launches.
- No disabling correctness checks merely to increase benchmark FPS.

## Runtime layers

### 1. Guest code inventory

Responsibilities:
- Identify executable ranges and function/block boundaries from the loaded ELF/PRX and runtime JIT observations.
- Record guest address, byte length, original instruction words, source fingerprint, provenance, and analysis version.
- Distinguish static executable code from dynamically generated or self-modifying code.
- Treat Game ID as a grouping key only, never as sufficient identity.

Rules:
- Inventory data is metadata, not executable content.
- Every range must be aligned, bounded, non-overlapping where required, and revalidated against current guest memory.
- Stale or malformed inventory is discarded safely.
- Persistence must be bounded and crash-recoverable.

### 2. Allegrex semantic frontend

Responsibilities:
- Decode PSP Allegrex instructions into a host-independent representation.
- Represent control flow, branch-delay semantics, register dependencies, memory effects, exceptions, and cycle/downcount effects explicitly.
- Keep instruction decoding separate from host code generation.

Required semantic domains:
- Integer GPR and HI/LO operations.
- Branches, jumps, link semantics, and delay slots.
- COP1/FPU and FCR state.
- VFPU register prefixes, lane selection, saturation, and special operations.
- Loads/stores, alignment, MMIO, memory watchpoints, and self-modifying code.
- PSP-specific system and HLE interactions.

Unsupported or uncertain semantics must produce a hard "not translatable" result before any guest state is modified.

### 3. Host-native lowering

Responsibilities:
- Lower validated semantic IR to the active host backend.
- ARM64 is the primary Android target; other hosts may use their existing native backend.
- Reuse PPSSPP's existing ARM64 IR backend where its contracts are compatible, rather than maintaining a second instruction emitter unnecessarily.
- Keep host-specific register allocation and instruction selection out of the guest semantic frontend.

Important distinction:
- The current PPSSPP JIT already emits host-native instructions during execution.
- AOT's additional value is translating ahead of time, retaining validated portable translation data, and avoiding repeated decode/lowering work.
- Persist semantic IR or a relocatable translation format, not process-specific executable pointers.

### 4. Native module and call linkage

Responsibilities:
- Validate module ABI, game/executable identity, translator/IR schema version, host architecture, and build manifest.
- Link calls between translated functions only when target identity and guest calling semantics are proven.
- Preserve a dispatcher boundary for timing, interrupts, breakpoints, savestates, and CPU state transitions.
- Keep unknown calls and dynamic targets on the regular PPSSPP dispatcher/JIT path.

Initial safe policy:
- Native entries execute bounded blocks and return to PPSSPP's dispatcher.
- Direct native-to-native calls are a later optimization, gated by call-target validation and tests for stack/register/exception behavior.
- Never unload executable code while an entry from that module is running.

### 5. Runtime compatibility boundary

PPSSPP continues to own:
- PSP address-space and memory mapping.
- Kernel/HLE services, threads, callbacks, interrupts, and CoreTiming.
- Audio, input, filesystem, networking, and save states.
- GPU command processing and renderer state.
- Exceptions, debugger breakpoints, memory watchpoints, and code invalidation.

The native code is an optimized implementation of guest CPU work. It does not bypass the PSP machine model.

### 6. Persistent translation cache

The cache should contain versioned portable records:
- Game ID plus executable/content fingerprint.
- Guest code-range hashes.
- IR schema and translator version.
- Host target/backend identity when emitted code is host-specific.
- Translation options that affect semantics.
- Bounded records with checksums and atomic replacement.

Load sequence:
1. Parse and bounds-check metadata.
2. Verify game/executable identity.
3. Verify each source range against current PSP memory.
4. Verify schema and translator compatibility.
5. Rebuild host code through the active backend.
6. Publish entries only after all validation succeeds.

A cache miss or mismatch is normal: continue with the standard JIT. Never block gameplay waiting for a cache hit.

### 7. GPU and memory efficiency

Keep the existing Vulkan/OpenGL ES renderer. Optimize only measured bottlenecks:
- Reduce redundant GE state translation and repeated state setup.
- Reuse shader and pipeline objects where correctness permits.
- Avoid unnecessary GPU readbacks and CPU/GPU synchronization.
- Reduce avoidable copies and temporary allocations.
- Preserve texture/framebuffer cache invalidation semantics.

Do not add a global quality/strength profile. Existing user graphics settings remain authoritative. Any optimization must be workload-independent and must not start extra work merely because a device is classified as weak or powerful.

## Execution policy for low-end devices

Low-end support comes from doing less work, not from running more automatic management:
- Standard JIT remains the default and immediate execution path.
- AOT is opt-in until differential and device validation pass.
- Reuse already validated cached translations; do not compile large portions of a game during a frame.
- Keep caches bounded and evict by explicit size/age policy, not by speculative device classification.
- Do not perform capture, hashing, file I/O, or analysis on the JIT hot path when the feature is disabled.
- When AOT is unavailable, unsupported, or slower, use the standard JIT without extra polling or background activity.

## Implementation order

### Phase A — make the existing AOT foundation trustworthy
1. Audit every AOT fallback path for zero guest-state side effects.
2. Add source-code fingerprints to captured inventory; Game ID/address/size alone are not enough.
3. Make module identity include a stable build/translation manifest.
4. Add safe module lifetime handling so invalidation cannot unload code that is currently executing.
5. Differentially test PC, GPR, HI/LO, FPU/VFPU state, memory effects, delay slots, exceptions, and downcount.

### Phase B — establish a reusable semantic IR boundary
1. Document which existing IR operations preserve Allegrex semantics.
2. Separate frontend lowering from JIT dispatcher and code-cache assumptions.
3. Add a validation pass that rejects unsupported state/memory/control-flow effects before emission.
4. Reuse the ARM64 backend through a narrow, testable compile interface.

### Phase C — increase native coverage safely
1. Add FPU operations with exact rounding/NaN/denormal behavior.
2. Add VFPU operations with prefix and lane semantics.
3. Add memory operations only after checked access, watchpoint, MMIO, exception, and self-modifying-code contracts are implemented.
4. Add cross-block linking only after call/return and timing semantics are validated.

### Phase D — measured graphics and memory work
1. Collect CPU/GPU timing and synchronization counters on representative workloads.
2. Fix demonstrated redundant work.
3. Measure frame pacing, CPU time, GPU time, RAM, cache size, and energy/thermal behavior.
4. Keep changes only when they improve real workloads without regressions.

## Acceptance gates

A change is not considered complete merely because it compiles.

- Differential tests match the interpreter/JIT for all guest-visible state.
- Unsupported paths fall back before modifying guest state.
- Stale or corrupt cache data is rejected.
- Self-modifying code cannot execute stale native translations.
- Breakpoints, watchpoints, interrupts, savestates, and CPU-core changes remain correct.
- No capture, disk I/O, hashing, or analysis overhead occurs when AOT capture is disabled.
- On-device measurements show the optimization reduces CPU time or improves frame pacing without unacceptable RAM growth or regressions.

## Current branch baseline

The branch already has a limited Allegrex integer translator, generated C++ native entries, a versioned native module ABI, an in-process loader, code-range hashing for imported modules, and JIT fallback. Guest memory instructions are deliberately excluded from native translation. The ordinary PPSSPP JIT remains the default.

This document defines the next architecture boundary. It does not claim that full-game AOT, direct native-to-native calls, complete FPU/VFPU translation, or a native GPU path already exists.

## Source-level findings verified on the working branch

The existing IR pipeline is broad enough to become the shared semantic frontend, but it is not yet an AOT API:

- `IRFrontend::DoJit()` in `Core/MIPS/IR/IRFrontend.h/.cpp` builds IR from guest memory and carries state such as VFPU prefixes, FPU rounding, kernel mode, and branch-delay handling.
- `IRInst` in `Core/MIPS/IR/IRInst.h` is a compact 64-bit instruction with an operation, destination/source registers, and a 32-bit constant. It is a plausible portable cache record only when serialized field-by-field with an explicit schema version; never dump the C++ struct bytes directly.
- `Arm64JitBackend::CompileBlock()` in `Core/MIPS/ARM64/Arm64IRJit.cpp` lowers the existing IR into ARM64 machine code, but currently assumes the JIT's block table, code-space, dispatcher exits, and block-link lifecycle. It cannot safely be treated as a general-purpose AOT compiler entry point.
- `JitAt()` in `Core/MIPS/JitCommon/JitCommon.cpp` calls one native AOT entry and returns to the PPSSPP dispatcher after each block. This is correct as a conservative first boundary, but limits native-to-native execution and can add dispatch overhead.
- `AOTAnalysis.cpp` still contains a separate Allegrex-to-C++ emitter. Its explicit guest-memory rejection is safer than pretending the current callbacks preserve watchpoints, MMIO, exceptions, and executable-write invalidation.
- `MIPSState::InvalidateAOTModuleRange()` currently unloads an overlapping module immediately. Before AOT memory writes or cross-block calls are enabled, module lifetime must become execution-aware so code cannot be unmapped while one of its entries is on the host call stack.

### First implementation target

Do not immediately translate every IR operation. First create a side-effect-contained translation context around the existing IR frontend, with an explicit snapshot of the state that affects translation. It must produce a deterministic IR block plus guest source range/hash and a complete dependency/exit summary. The normal JIT must continue using its current path unchanged.

Only after that boundary exists should the project add portable IR serialization and reuse the ARM64 backend through a separately testable output interface. The existing direct C++ emitter remains experimental and must not silently become the default path.

This is a source audit and architecture decision only. No build, test run, runtime benchmark, or performance claim is implied.
