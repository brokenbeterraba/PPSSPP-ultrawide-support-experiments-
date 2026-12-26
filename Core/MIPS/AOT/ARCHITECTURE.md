# PPSSPP AOT Recompiler Architecture

## Goal

Move as much PSP Allegrex guest execution as can be translated correctly into host-native code, while retaining PPSSPP for PSP system services, timing, memory semantics, interrupts, debugging, and unsupported instructions.

This is a hybrid native runtime, not a replacement PSP emulator. The normal PPSSPP JIT remains the default execution path until AOT has broad differential-test coverage and measured wins.

## Explicit non-goals

- No automatic "weak / balanced / powerful device" profile system. It would add policy, tuning, and background work without making generated code intrinsically faster.
- No background whole-game recompilation during gameplay.
- No removal of PPSSPP's compatibility runtime.
- No claim that PSP graphics commands can be submitted directly to modern GPUs without translation.
- No automatic AOT enablement and no change to the default JIT configuration as part of this architecture work.

## Current prototype (observed in this branch)

- `AOTAnalysis.cpp` currently owns function inventory, hashing, conservative instruction scanning, translation, source generation, and semantic JSON export.
- `AOTNativeModule.cpp` owns module loading, ABI validation, and host-memory callback adapters.
- `JitCommon.cpp` checks for an AOT entry at dispatcher boundaries and falls back to the ordinary JIT.
- The current translator emits C++ source for a limited integer subset and selected branches. Guest memory operations and unsupported behavior must remain on the established PPSSPP path.
- Generated entries return to the dispatcher at block boundaries. This preserves PPSSPP timing, interrupt, breakpoint, and block-shadow control, but also creates a performance ceiling from dispatcher transitions.
- The exported semantic project still marks call graph, data flow, imports/exports, and typed IR as unanalyzed. It is an inventory/coverage prototype, not a whole-game compiler.

## Target architecture

Keep each responsibility independently testable and keep guest semantics separate from host code generation.

### 1. Front end: guest code discovery

Responsibilities:
- Identify executable ranges and function entry points from the loaded game and PPSSPP's existing analysis data.
- Decode each Allegrex word exactly once into a typed instruction record.
- Preserve guest PC, original opcode, instruction width, delay-slot relation, and source provenance.
- Discover direct branches, indirect control flow, calls, return sites, and basic-block boundaries.
- Track code writes and invalidate affected analysis/compiled artifacts.

Output: immutable per-function instruction streams and a control-flow graph (CFG). No host code is emitted in this stage.

### 2. Semantic IR

Create a small, architecture-neutral IR between Allegrex and host backends.

Minimum IR concepts:
- 32-bit integer values with explicit wraparound semantics.
- HI/LO state and multiply/divide corner cases.
- FPU values and FCR31 rounding/condition state.
- VFPU vector values, prefixes, saturation, and matrix operations.
- Explicit guest loads/stores and possible memory faults.
- Explicit branch/delay-slot and exit semantics.
- Cycle/downcount accounting and observable side effects.

Every IR operation must document its guest-visible semantics. Do not lower an instruction merely because a similar host instruction exists.

### 3. Analysis and optimization

Run only on immutable IR:
- Basic-block and CFG construction.
- Register use/def and liveness.
- Constant propagation and dead-code elimination where side effects permit.
- Common-subexpression elimination only when floating-point, memory, and exception semantics remain identical.
- Guest register allocation across native blocks.
- Safe block chaining for direct internal edges.

No optimizer may move memory operations, exceptions, timing updates, or delay-slot work across observable boundaries without a proven equivalence rule.

### 4. Host backends

Use PPSSPP's existing native JIT backends as the implementation reference and reuse their emitters/register-cache conventions where feasible:
- ARM64 first, using `Arm64JitBackend` and the existing AArch64 emitter infrastructure.
- x86-64 can follow through its existing IR backend.
- Other architectures remain on PPSSPP's existing JIT/interpreter until a compatible AOT backend exists.

The current generated-C++ source emitter is useful as a prototype and correctness oracle, but it should not be the final high-performance backend. It repeatedly reads/writes `MIPSState` fields and returns through the dispatcher at each block. The production path should lower lifted IR into host code with register allocation and safe internal block chaining. Keep generated modules versioned against ABI, translator semantics, architecture, and guest code hashes.

### 5. Runtime and compatibility boundary

The runtime owns:
- Guest register state and synchronization between native and PPSSPP state.
- Memory access through PPSSPP's address-space and MMIO rules.
- Exceptions, interrupts, breakpoints, savestates, and timing.
- Calls into HLE/system services.
- Fallback to JIT/interpreter at precise guest PCs.

Optimize transitions in stages. First make state synchronization correct; then add direct native block chaining for proven-safe internal edges. Always return to PPSSPP at timing, interrupt, exception, debugger, and external-call boundaries.

### 6. Persistent code cache

Cache key must include:
- Game ID and executable/code hash.
- Guest address and exact translated byte range.
- Translator semantic version and IR version.
- Host architecture and CPU feature requirements.
- Runtime ABI version and relevant compilation options.

Invalidate entries when guest code changes. Write cache files atomically; reject truncated, stale, mismatched, or untrusted modules. Do not compile code on the frame-critical thread.

### 7. Graphics path

The existing PPSSPP GPU backends already translate PSP GE work to host APIs such as Vulkan and OpenGL ES. AOT must not create a second graphics implementation.

Graphics work should be measured separately:
- Reduce redundant GE state processing.
- Reuse shader and pipeline variants.
- Avoid unnecessary framebuffer readbacks and CPU/GPU synchronization.
- Preserve render-target, blending, depth, and framebuffer feedback semantics.

Only make a graphics optimization after a profiler identifies the relevant cost.

## Required correctness gates

1. Decoder tests: every supported opcode has decode/encode metadata and malformed/unsupported opcodes are rejected.
2. IR semantic tests: arithmetic overflow, signed/unsigned division, HI/LO, FPU flags, VFPU prefixes, and delay slots.
3. Differential tests: execute the same guest block in the interpreter and AOT from identical randomized MIPSState snapshots; compare all architecturally observable state, memory writes, PC, delay-slot state, and downcount.
4. CFG tests: branch targets, delay slots, loops, indirect exits, and overlapping function aliases.
5. Runtime tests: invalid memory, MMIO, interrupts, breakpoints, self-modifying code, savestates, and JIT fallback.
6. Cache tests: identity mismatch, code mutation, version mismatch, partial writes, and safe unload.
7. Performance tests: report per-game CPU time, dispatcher transitions, GPU waits, RAM, and frame-time percentiles against the normal JIT. No FPS claim without repeatable measurements.

A test failure must block promotion of the affected instruction family. Never disable a failing semantic test to increase reported AOT coverage.

## Implementation sequence

1. Split the current monolithic analysis/translation file into inventory, IR adapter/lifting, CFG, native lowering, and project export responsibilities. Keep behavior unchanged during the split.
2. Build a non-invasive adapter around `IRFrontend` and capture `IRInst` for test blocks; compare execution against the interpreter.
3. Lift existing IR into explicit per-function values/effects and build basic blocks/CFG with explicit delay-slot ownership.
4. Reuse `IRPassSimplify` only after its transformations are valid for the lifted representation; add differential tests before enabling each pass.
5. Lower the already-supported integer subset to ARM64 using the existing ARM64 emitter/backend conventions, not string-generated C++ as the final execution engine.
6. Add guest-register allocation and safe native block chaining, preserving dispatcher exits for observable events.
7. Add FPU and VFPU semantics only with differential coverage, reusing existing frontend and backend implementations.
8. Harden persistent cache and code invalidation.
9. Profile the graphics backend and address measured bottlenecks independently.

## Device policy

Do not add automatic device tiers or background adaptation. Generated native code should be efficient on every supported host. Resource use should be controlled by explicit cache bounds and by doing analysis/compilation outside gameplay, not by classifying devices and applying arbitrary presets.
