# PPSSPP Native Execution Architecture

Status: design and implementation roadmap for `feature/psp-aot-recompiler`.
This document describes the intended architecture; it does not claim that the
prototype already implements the planned features.

## Goals

- Execute as much PSP Allegrex code as can be translated correctly as host-native
  code (ARM64 first on Android).
- Keep PPSSPP responsible for PSP system services, device state, timing, interrupts,
  memory mapping, graphics, audio, and compatibility behavior.
- Preserve the existing JIT as the default execution path and as the fallback for
  unsupported or unsafe code.
- Keep steady-state overhead low: no continuous device profiling, capability polling,
  automatic quality switching, or background analysis loop.
- Reuse validated native modules across launches.

## Explicit non-goals

- Do not add automatic weak/balanced/fast device profiles.
- Do not run analysis or compilation continuously while a game is playing.
- Do not bypass PSP memory, exception, timing, or synchronization semantics merely
  to increase the percentage of native instructions.
- Do not replace the existing Vulkan/OpenGL ES renderer with a second graphics stack.
- Do not enable experimental AOT or progressive capture by default.

## Existing implementation (verified in this branch)

The current prototype already contains:

- `AOTAnalysis`: live-memory function inventory, code fingerprints, semantic JSON,
  conservative integer translation, and generated native-module source.
- `AOTNativeModule`: versioned module descriptor, host-architecture identity,
  dynamic module loading, entry-table validation, and code-hash verification.
- `JitAt`: native-entry dispatch before normal JIT compilation, with debugger,
  replacement-hook, and delay-slot guards.
- A normal PPSSPP JIT implementation for ARM64 and other supported host targets.
- A conservative translator that leaves guest memory instructions and unsupported
  operations on the JIT path.
- A progressive-capture hook which is conditional and disabled by default.

The current AOT path is not a full-game static recompiler. Native entries currently
return to PPSSPP's dispatcher at block boundaries. This preserves important emulator
control points but also creates dispatch overhead. The current memory callbacks are
not yet a complete replacement for PSP bus semantics, watchpoints, exceptions,
self-modifying-code handling, or memory-mapped hardware behavior.

## Target source layout

Keep the implementation inside `Core/MIPS/AOT/` and split responsibilities by
contract rather than creating a second emulator:

- `AOTAnalysis`: discover functions, basic blocks, control flow, code/data
  references, and guest-code fingerprints. No execution or module loading here.
- `AOTIR`: architecture-neutral translated representation. Model 32-bit guest
  arithmetic explicitly, guest flags/HI/LO/FPU/VFPU state, memory effects, branches,
  delay slots, and possible exceptions.
- `AOTTranslator`: lower validated AOT IR to host code. Keep host-specific lowering
  isolated (ARM64 first; other hosts can continue using JIT fallback).
- `AOTLinker`: resolve native-to-native calls and relocations only when target
  identity and invalidation rules are satisfied.
- `AOTRuntime`: enter native code, account cycles, return to CoreTiming at required
  boundaries, deliver exceptions, and resume through the existing dispatcher.
- `AOTMemory`: provide explicit memory access contracts. Fast direct access is
  permitted only for memory regions whose mapping, alignment, permissions,
  watchpoints, and invalidation behavior are proven safe.
- `AOTCache`: persist module metadata and native artifacts keyed by game ID,
  executable/code hash, translator version, ABI, and host architecture.
- `AOTValidation`: differential execution against the PPSSPP interpreter/JIT,
  instruction-level edge cases, block-state comparison, and invalidation tests.

Do not create all these files as empty scaffolding. Add each unit when its contract
has a concrete implementation and tests.

## Execution model

1. The existing PPSSPP loader and analyzer identify executable guest ranges.
2. Analysis builds a control-flow graph and classifies every instruction's effects.
3. The translator emits native code only for instructions whose semantics are
   implemented and tested.
4. Unsupported instructions terminate the native region at a safe boundary and
   resume through the ordinary JIT. A block must never silently skip an instruction.
5. The linker may connect native blocks/functions directly only after preserving
   cycle accounting, branch delay slots, exceptions, breakpoints, memory checks,
   self-modifying code, and dispatcher exit conditions.
6. Native code returns to PPSSPP when a timing/interrupt/debug boundary is due.
7. The cache reuses only artifacts whose full identity and guest-code fingerprints
   still match.

## Critical correctness contracts

### Guest state

- Register zero remains zero.
- Guest arithmetic wraps at 32 bits where Allegrex requires it; host signed overflow
  must never be relied upon.
- HI/LO, FPU control/status, VFPU prefixes and condition state must match the
  interpreter exactly.
- Branch-likely behavior and delay-slot execution must match the interpreter for
  taken and not-taken paths.
- Every completed native block must set the guest PC and cycle/downcount state to
  the exact next interpreter-visible state.

### Memory and invalidation

Do not enable native load/store translation merely because an address is mapped.
The path must preserve unaligned access behavior, MMIO, write side effects,
watchpoints, exceptions, code-cache invalidation, and self-modifying code.
A direct fast path is allowed only for a region with a proven safe contract; otherwise
use the JIT/interpreter.

### Calls and chaining

Native chaining is a performance goal, not a shortcut. A chain must have an explicit
exit budget and a safe way to return to PPSSPP for timing, interrupts, exceptions,
debugging, and invalidation. Never hold a module entry pointer across an unload or
code invalidation. Module lifetime must outlive all active calls into that module.

### Cache

Cache keys must include at least game ID, executable and translated-range hashes,
translator version, module ABI, and host architecture. Incomplete or mismatched
identity means cache miss, never best-effort execution. Writes should be atomic
(temp file then rename), bounded, and recoverable after interruption.

## Graphics strategy

The PSP graphics engine is translated by PPSSPP's existing GPU backends. On Android,
Vulkan or OpenGL ES ultimately submits work to the physical GPU; PSP GE commands are
not directly executed by the GPU as if it were a PSP.

Optimize the existing path only after profiling identifies a repeatable bottleneck.
Priorities are avoiding unnecessary CPU/GPU synchronization and readbacks, reusing
shader/pipeline state, reducing redundant state translation, and avoiding avoidable
copies. Do not add a permanent profiler/poller to the game loop. Diagnostic profiling
must be opt-in and time-bounded.

## Performance policy

- No automatic device tiers or continuous capability checks.
- No background AOT analysis during active gameplay.
- No speculative recompilation of code that is not observed or requested.
- Prefer bounded caches and predictable memory use.
- Keep AOT and capture opt-in until differential tests and real-game validation pass.
- Measure CPU time, GPU time, memory, dispatch count, and fallback rate separately.
  FPS alone cannot identify whether an optimization helped.

## Implementation sequence

1. **Stabilize semantics:** build a differential test harness for arithmetic, branches,
   delay slots, HI/LO, FPU control transfers, and precise PC/downcount state.
2. **Introduce AOT IR:** represent instruction effects and exits independently of
   generated C++ source strings.
3. **Improve translation coverage:** add instruction families only with interpreter
   comparisons; prioritize common integer, branch, load/store-safe-region, FPU, then
   VFPU operations.
4. **Implement runtime slices:** execute multiple native blocks per dispatcher visit
   only while a cycle budget and all PPSSPP exit conditions remain valid.
5. **Add safe native linking:** direct-call/link native targets with guards and
   invalidation-safe module lifetime.
6. **Complete memory contracts:** add proven fast paths without bypassing PSP bus
   semantics; retain fallback for all other cases.
7. **Harden persistent cache:** atomic storage, versioning, corruption recovery,
   and code invalidation.
8. **Profile the GPU path:** make targeted changes to existing Vulkan/GLES systems
   only when measurements demonstrate the cost.

## Acceptance criteria

An optimization is accepted only when:
- differential tests match interpreter-visible guest state;
- fallback remains correct for unsupported instructions;
- breakpoints, memory checks, interrupts, savestates, and self-modifying code remain
  correct;
- cache invalidation and module lifetime are safe;
- benchmarks show reduced CPU cost or memory use without regressions on representative
  devices and games.

A successful build is necessary but is not proof of semantic correctness or speed.
