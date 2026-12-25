# PSP recompilation integration research

Date: 2026-12-25
Target: PPSSPP branch `feature/psp-aot-recompiler`.

## Direction

Keep PPSSPP as the sole owner of the emulated PSP machine. Recompiled game code should call into the existing PPSSPP runtime for memory, kernel/HLE, scheduling, interrupts, timing, audio, input, and graphics. The Graphics Engine command stream remains on PPSSPP's normal GPU pipeline. This avoids duplicating a second PSP runtime and preserves compatibility for unsupported code.

## Reference projects reviewed

### PSPRecomp / psprecomp

- Repository: https://github.com/sp00nznet/psprecomp
- Static Allegrex/MIPS recompilation toolkit. Its documented pipeline analyzes PSP executables, discovers functions, emits native C translation units, and links them against a native runtime.
- Its architecture separates reusable framework code from title-specific profiles. The profile boundary is useful for game-specific patches, HLE replacements, native fast paths, generated code, and tests.
- This separation maps well to PPSSPP: generic Allegrex analysis/translation belongs in Core/MIPS/AOT; title-specific modifications should live in per-game project/profile data rather than hard-coded global behavior.
- Its standalone runtime is not a direct replacement for PPSSPP's runtime. We should reuse or independently implement only the compiler/analyzer pieces that are compatible and useful, while binding generated functions to PPSSPP's existing runtime ABI.
- The public repository describes the toolkit as MIT-licensed. Before copying any individual file, verify its current file-level license and notices; profile dependencies may have separate terms.

### PSP web recompilation

- Repository: https://github.com/snuri00/psp-web-recomp
- Demonstrates the same separation of generated code, a small PSP kernel/HLE layer, and a separate graphics backend for WebAssembly/WebGL.
- Useful architectural ideas: translation units split by guest-code ranges, deterministic generated code, explicit HLE boundaries, and keeping the game data outside generated source.
- Its browser runtime and WebGL renderer are not suitable to transplant into PPSSPP; PPSSPP already provides the runtime and GPU implementation we want to retain.

### Other independent PSP recompilation work

- Repository: https://github.com/sal063/psp-recompilation-project
- Provides another MIPS-to-C and native-runtime example, but its README explicitly identifies it as GPL-2.0-or-later and derivative/combined with PPSSPP. Treat it as a reference for behavior and architecture; do not copy code without a provenance and license review.

## TheRock name check

Searches for a PSP recompilation project named “TheRock” did not identify a matching PSP project. The prominent repository with that exact name is https://github.com/ROCm/TheRock, AMD's ROCm build/packaging infrastructure, which is unrelated to PSP recompilation. Do not integrate it into PPSSPP. If “TheRock” refers to a different repository, its exact URL is needed before evaluating it.

## Mapping into PPSSPP

| PSP recompilation concept | PPSSPP integration point | Policy |
| --- | --- | --- |
| Executable/function analysis | Existing MIPS analyst + `Core/MIPS/AOT` | Reuse PPSSPP's loaded/decrypted guest memory and function scanner. |
| Allegrex translation | Existing AOT translator and IR frontend/backend | Prefer the existing IR path for broad instruction coverage; retain conservative AOT fallback for unsupported operations. |
| Per-game profile | Per-game AOT project directory | Keep game-specific patches, symbol maps, and overrides out of generic Core code. |
| Runtime/HLE | Existing PPSSPP MIPSState, HLE, kernel, CoreTiming | Do not ship a second PSP kernel/runtime inside the app. |
| Graphics | Existing PPSSPP GE/GPU pipeline | Do not replace GPU execution with a new native renderer for this project. |
| Generated output | Versioned portable IR/project metadata plus host-specific native modules | Never persist raw JIT code pointers; validate ABI, architecture, game hash, source hash, and module provenance. |

## Current code connection added on 2026-12-25

A new per-game setting, `Progressive AOT capture (experimental)`, enables the existing persistent IR cache path. During normal native-JIT gameplay, eligible blocks are stored as validated optimized IR. On subsequent launches, PPSSPP can load the IR and re-emit host-native code through its existing backend. This is a safe stepping stone toward the requested workflow, but it is not yet a complete static recompiler or a human-editable C++ export for every game function.

## Next engineering gates

1. Verify the new setting's registration, defaults, per-game persistence, and cache creation/reuse with unit tests and an Android ARM64 build.
2. Add capture statistics and a clear per-game “Recompile game” action/status so the user can distinguish first-run capture from later reuse.
3. Extend the project exporter to include stable function/block IDs, original guest words, decoded operations, hashes, and generated IR/source, with reversible per-block overrides.
4. Route edited blocks through revalidation and the existing IR/native backend. Reject malformed or stale overrides and fall back to JIT.
5. Add PRX/overlay discovery and per-module invalidation before claiming whole-game coverage.
6. Investigate save-state compatibility and achievement behavior separately; keep both optional until the execution path is stable.
7. For multiplayer/game-specific fixes such as Obscure, implement opt-in profile patches with deterministic synchronization boundaries. Do not silently change generic network or timing behavior for all games.
