# PSP Native Execution Architecture

Status: design baseline for the experimental AOT work. This document does not enable AOT,
change the default CPU core, or schedule builds.

## Goals

- Reduce repeated Allegrex dispatch and translation work.
- Execute verified guest code as host-native code where semantics can be preserved.
- Reuse PPSSPP's existing IR frontend, optimizers, register allocators, ARM64 emitter and
  invalidation rules instead of maintaining a second, incomplete Allegrex implementation.
- Keep PSP system services, memory mapping, timing, interrupts, exceptions and GPU semantics
  inside PPSSPP.
- Preserve the normal JIT as the default and as the correctness fallback.
- Keep the normal frame path free of analysis, capture, disk I/O and background compilation.

Non-goals:
- Do not create automatic weak/strong-device profiles or run hardware classification loops.
- Do not replace the PSP GE with a fictional direct GPU mode. The host GPU executes translated
  Vulkan/OpenGL ES work produced by PPSSPP.
- Do not promise a fixed FPS target across unrelated devices and games.

## What already exists

| Existing component | Current responsibility | Reuse |
| --- | --- | --- |
| `Core/MIPS/IR/IRFrontend.*` | Allegrex to PPSSPP IR | Canonical guest decoder/semantic lowering |
| `Core/MIPS/IR/IRPassSimplify.*` | IR simplification | Reuse unchanged initially |
| `Core/MIPS/IR/IRJit.*` | Block lifecycle, cache and invalidation | Base for native block management |
| `Core/MIPS/IR/IRNativeCommon.*` | Native block linking and dispatch support | Study for safe chaining |
| `Core/MIPS/ARM64/Arm64IRJit.*` | ARM64 backend | Canonical ARM64 code generator |
| `Core/MIPS/ARM64/Arm64IRComp*.cpp` | ARM64 instruction lowering | Reuse for integer, FPU and VFPU coverage |
| `Core/MIPS/AOT/AOTAnalysis.*` | Inventory, hashes and prototype translator | Split responsibilities; remove duplicate decoding over time |
| `Core/MIPS/AOT/AOTNativeModule.*` | Native module ABI and loader | Retain validation; harden trust and cache identity |
| `Core/MIPS/JitCommon/JitCommon.cpp` | CPU dispatch and AOT entry hook | Keep normal JIT fallback and debugger checks |

The current AOT translator only emits a conservative subset and returns to the CPU dispatcher at
each native block boundary. It is a prototype, not a whole-game native compiler. The existing IR
JIT already emits host-native code at runtime on supported host architectures; AOT should build
on that semantic pipeline rather than fork it.

## Target source layout

The first refactor should separate policy and ownership without moving large backend files:

```
Core/MIPS/AOT/
  Analysis/
    GameImage.*          # executable/module identity and code ranges
    FunctionGraph.*      # functions, basic blocks, calls and edges
    CodeFingerprint.*    # canonical guest-byte hashes
  Translation/
    AOTCompiler.*        # orchestration over the existing IR frontend
    IRSnapshot.*         # versioned, serializable IR representation
    NativeLowering.*     # adapter to existing host backend/emitter
  Runtime/
    AOTDispatcher.*      # native lookup, entry, exit and fallback
    AOTCallLinker.*      # verified native-to-native call edges
    AOTRuntimeAPI.*      # explicit PPSSPP services exposed to modules
    AOTInvalidation.*    # guest writes, savestates and module invalidation
  Cache/
    AOTCache.*           # bounded per-game cache and manifest
    AOTCacheIdentity.*   # game, executable, ABI, host and translator identity
  AOTModule.*            # shared ABI types and identity
  AOTNativeModule.*      # trusted module loading and validation
```

Do not create empty placeholder translation units. Extract code only when a new owner has a
working implementation and tests. The existing AOT files remain the source until each extraction
is complete.

## Execution contract

1. A native entry receives an explicit runtime context and a validated guest CPU state.
2. Generated code may keep guest registers in host registers inside a verified region.
3. Every exit must commit architecturally visible state: GPR/FPR/VFPU state, HI/LO, PC, delay-slot
   state, FCR state, downcount and pending exception state as applicable.
4. Native-to-native direct calls are permitted only when the callee identity and code fingerprint
   are valid, the calling convention is known, and all required guest state is coherent.
5. A branch, syscall, interrupt check, exception, memory/MMIO access, debugger event or unsupported
   operation must exit through a defined runtime boundary.
6. If any precondition fails, the generated entry must return to the ordinary JIT without partially
   mutating guest state.
7. Self-modifying code, code writes, savestate restore and executable replacement invalidate
   affected native entries and all links that depend on them.

The current per-block callback ABI is a safe starting point. Do not replace it with a faster
chained ABI until state-commit and invalidation semantics are explicit and tested.

## Translation strategy

- Use the existing IR frontend as the single source of truth for Allegrex instruction semantics.
- Serialize IR only after it is normalized and independent of process pointers or transient host
  register assignments.
- Version the IR schema separately from the native module ABI.
- Reuse the ARM64 IR backend for ARM64 output; keep other host architectures on their existing
  PPSSPP JIT backends or interpreter fallback.
- Add instruction families incrementally: integer/control flow, FPU, VFPU/NEON, then memory and
  system operations with correct exception/MMIO semantics.
- Do not translate an instruction merely because a similar ARM64 instruction exists. Preserve
  Allegrex overflow, saturation, rounding, NaN, denormal, alignment and delay-slot behavior.
- Unsupported operations remain explicit exits, never silently approximated.

## Memory and runtime boundary

The fastest safe path is not an unchecked pointer to guest RAM for every address. It is a guarded
fast path for known ordinary RAM pages, with a slow path for MMIO, invalid addresses, watchpoints,
unaligned accesses, protected pages and code writes.

- Resolve guest address segments and permissions using the existing memory subsystem.
- Cache page translations only with generation/version checks.
- Preserve PSP little-endian behavior and exact load/store widths.
- Route writes to executable pages through code-cache invalidation.
- Keep hardware registers and HLE-visible memory behind the existing handlers.
- Avoid per-instruction callbacks for ordinary accesses only after the guard is proven to cover
  every special case.

## Persistent cache

Cache entries must be content-addressed and reject stale artifacts. The identity includes:

- game ID and executable/module fingerprint;
- guest code range and per-range hash;
- host architecture and required CPU features;
- native module ABI and serialized IR schema versions;
- translator revision and relevant compile options.

Use bounded storage with deterministic eviction. Cache reads happen outside the frame-critical
path where possible. A cache miss must not trigger a whole-game scan or compilation during gameplay.
A corrupted or mismatched cache is discarded and falls back to the normal JIT.

## GPU work (separate from CPU AOT)

PPSSPP already translates PSP GE work to host graphics APIs. Optimize the translation path rather
than trying to bypass it:

1. Measure CPU time in GE command processing, draw submission, shader generation, framebuffer
   management and readbacks.
2. Reuse shader and pipeline objects by stable state keys; invalidate them on device/context loss.
3. Reduce redundant state changes and draw submissions where ordering and blending semantics allow.
4. Avoid GPU-to-CPU readbacks and CPU/GPU waits unless the game requires them.
5. Keep Vulkan and OpenGL ES backends correct and independent; do not make Vulkan mandatory.
6. Never move emulated GE work to asynchronous execution if it changes ordering, fences or memory
   visibility.

No graphics rewrite should be attempted without per-stage measurements on representative games.

## Memory and CPU overhead

- Reuse existing IR and native code arenas; avoid per-instruction heap allocation.
- Use compact function/block metadata and reserve vectors from measured sizes.
- Bound caches explicitly; do not add a background adaptive hardware profiler.
- Do not run AOT discovery, symbol guessing, code capture, logging or disk writes in the frame loop.
- Keep profiling opt-in and sampled; profiling must not be part of normal execution.
- Do not create a thread per game function. Compilation work, if later enabled, uses a bounded
  worker with explicit safe points and cancellation on game exit.

## Correctness and performance gates

Before any AOT entry is enabled by default, validate:

- differential state comparison against the interpreter/JIT after every translated block;
- branch taken/not-taken and delay-slot behavior;
- GPR zero, HI/LO, FPU rounding/FCR31 and VFPU prefixes/flags;
- memory faults, MMIO, unaligned accesses and code invalidation;
- interrupts, syscalls, savestates and self-modifying code;
- module identity, ABI mismatch, corrupt cache and unload safety.

Performance must be measured separately for compile time, dispatch overhead, translated execution,
GPU submission, memory use and frame pacing. A feature is not a win if it saves guest CPU time but
adds larger host overhead or causes frame-time spikes.

## Implementation order

1. Document and test the current execution contract (no behavior change).
2. Extract analysis, translation orchestration, runtime dispatch and cache ownership into the
   directories above, one component at a time.
3. Make the IR frontend/backend the only translation path for supported instructions.
4. Add verified native block linking and call chaining after state-commit tests exist.
5. Add guarded RAM fast paths and complete invalidation coverage.
6. Improve shader/pipeline reuse and remove avoidable GPU synchronization based on measurements.
7. Keep AOT disabled by default until differential correctness and real-device measurements pass.

## Build policy during this phase

Do not start GitHub Actions, APK builds, or compilation workflows as part of architecture work.
Code inspection, source edits and static review only. The normal PPSSPP JIT remains the default.
