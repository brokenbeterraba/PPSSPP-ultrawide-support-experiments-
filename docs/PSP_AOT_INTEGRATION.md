# PSP AOT recompilation inside PPSSPP

## Goal

Add an Ahead-of-Time (AOT) recompilation subsystem to PPSSPP itself. The deliverable is
not a standalone emulator or a second APK: PPSSPP remains the application, owns the
emulated PSP machine, and selects native game modules through its normal CPU/runtime
lifecycle.

The generated project must be editable and rebuildable. Its compiled native artifact
must be loadable by the same PPSSPP build that manages the game's memory, HLE services,
threads, timing, I/O, audio, input, and graphics.

## Required architecture

1. **Source discovery** – use PPSSPP's existing ISO/PBP/ELF/PRX loading and MIPS
   analysis facilities to identify executable segments, functions, relocations, imports,
   exports, and dynamically loaded PRX/code overlays.
2. **Editable project export** – emit stable, human-editable C/C++ translation units,
   symbol/address metadata, import/export maps, and resource references. Keep game
   assets in the original ISO or an optional override directory; do not bake assets into
   generated code by default.
3. **Native build** – compile the edited translation units for the actual host ABI:
   ARM64 for ARM64 Android devices, x86-64 for x86-64 PCs, and separate targets for
   other supported host architectures. A native module is never assumed to be portable
   between CPU architectures.
4. **In-process module loading** – PPSSPP validates the module identity and ABI, loads
   it inside the PPSSPP process, and binds its entry points to the existing PSP runtime.
   It must not launch a separate executable or require a separate APK.
5. **Execution dispatch** – route covered guest functions to native entries while
   preserving guest register state, PC, delay-slot semantics, exceptions, memory
   accesses, and PSP call/return behavior. Uncovered or dynamically generated code
   temporarily falls back to the existing CPU core.
6. **Overlay lifecycle** – detect PRX and code overlays as they are loaded/unloaded.
   Analyze and compile them into replaceable modules, invalidate stale translations
   when guest code changes, and keep a safe fallback for unknown entry points.
7. **Game-specific modifications** – allow patches/adapters to override functions and
   resource-loading behavior without modifying the original ISO. Record provenance and
   keep edits separate from generated baseline output.

## Runtime boundary

The native module is a CPU execution optimization, not a replacement for the whole PSP
system. PPSSPP continues to provide memory mapping, kernel/HLE services, scheduling,
interrupt/timing behavior, I/O, audio, input, and the GPU command processor/renderer.
Graphics commands remain handled by PPSSPP's graphics pipeline; they are not executed
as ordinary host CPU functions.

The intended outcome is to move as much game-side CPU work as safely possible into
native host code. It is not correct to claim that AOT removes all emulation overhead:
system services and hardware behavior still require compatible implementations.

## Artifact identity and safety

Every native module must be tied to at least:
- game ID and executable content hash;
- AOT ABI version and translator version;
- host architecture and platform ABI;
- source-project revision/build identifier.

Reject mismatched or incomplete identities. Never load a module solely because its
filename matches a game ID. Validate module format, exported symbols, and bounds before
dispatch. A changed ISO, edited project, ABI, or translator must produce a distinct
artifact identity.

## Development milestones

### M0 – integrated foundation
- Add AOT module identity and host-architecture model to PPSSPP Core.
- Document the in-process integration contract.
- Build the Android PPSSPP application from the AOT branch.

### M1 – analysis/export prototype (in progress)
- [x] Expose a stable copy of PPSSPP's analyzed function records for an address range.
- [x] Analyze a loaded code range using PPSSPP's existing function scanner when no entries are known.
- [x] Generate an editable C++ inventory source with guest addresses, sizes, PPSSPP function hashes, VFPU flags, and provenance metadata.
- [x] Add a developer-menu action to save the current function inventory under `PSP/SYSTEM/DUMP/AOTProjects/` and offer a shareable copy.
- [ ] Export ELF executable segments, relocations, imports/exports, and resource references as a complete project.
- [ ] Add deterministic tests for function boundaries, delay slots, and symbol mapping.

The developer-menu exporter writes an editable `functions.generated.cpp` snapshot for functions already discovered by PPSSPP. A unit test covers project identity metadata, emitted guest-function records, and escaped function names. The executable hash remains empty until the exact loaded ELF/PRX can be fingerprinted; consequently the generated identity is deliberately incomplete and cannot authorize native-module loading. It does not emit translated function bodies or executable ARM64/x86-64 code.

### M2 – first executable subset
- Translate a deliberately small, testable Allegrex subset into native C++/machine code.
- Compare results against the interpreter for register, memory, PC, and exception state.
- Do not dispatch unsupported instructions to generated code.

### M3 – PPSSPP in-process loader
- Load a validated host-native module into the existing PPSSPP process.
- Register native entries in the CPU dispatch path with interpreter/JIT fallback.
- Keep the feature opt-in until correctness and crash recovery are demonstrated.

### M4 – dynamic code and overlays
- Track executable memory writes and PSP cache invalidation.
- Compile/reload overlay modules and invalidate stale function bindings.
- Add per-game coverage and fallback reports.

### M5 – editable game projects and optimization
- Support source patches, resource adapters, reproducible rebuilds, and per-game profiles.
- Benchmark CPU-bound games on low-power handheld hardware before claiming performance gains.

## Current implementation status

This branch starts M0 only. The initial C++ model describes module identity and host
architecture; it does not yet translate PSP instructions, load native modules, or change
the CPU dispatch path. Those capabilities must be implemented and tested in later
milestones before AOT execution can be considered functional.
