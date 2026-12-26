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
- [x] Add AOT module identity and host-architecture model to PPSSPP Core.
- [x] Document the in-process integration contract.
- [x] Verify that the latest Android PPSSPP build from the AOT branch completes successfully; keep checking Android-specific module loading separately.

### M1 – analysis/export prototype (in progress)
- [x] Expose a stable copy of PPSSPP's analyzed function records for an address range.
- [x] Analyze a loaded code range using PPSSPP's existing function scanner when no entries are known.
- [x] Generate an editable C++ inventory source with guest addresses, sizes, PPSSPP function hashes, VFPU flags, and provenance metadata.
- [x] Add a developer-menu action to save the current function inventory under `PSP/SYSTEM/DUMP/AOT/<gameID>/` and offer a shareable copy.
- [ ] Export ELF executable segments, relocations, imports/exports, and resource references as a complete project.
- [x] Add deterministic unit coverage for generated inventory identity, records, and escaped names.
- [ ] Add deterministic tests for function boundaries, delay slots, and symbol mapping.

The developer-menu exporter writes an editable per-game project under `PSP/SYSTEM/DUMP/AOT/<gameID>/`: `functions.generated.cpp`, the refreshed baseline `module.generated.cpp`, the directly editable/compiled `module.cpp`, `CMakeLists.txt`, `README.md`, `build-android-aot.sh`, and `project.json`. Re-exports preserve `module.cpp` so hand-edited native changes survive; reconcile newly generated code from `module.generated.cpp` manually when needed. There is no separate JSON patch runtime. The project can be shared as a ZIP.

### M2 – first executable subset
- [x] Add a bounded static translator for a conservative straight-line Allegrex subset: immediate/register integer ALU, shifts and valid ROTR/ROTRV encodings, comparisons, CLZ/CLO, MAX/MIN, EXT/INS, WSBH/WSBW, SEB/SEH, BITREV, HI/LO transfers, MULT/DIV and MADD/MADDU/MSUB/MSUBU (including PSP divide-by-zero and signed-overflow behavior), plus common BEQ/BNE/BLEZ/BGTZ/BLTZ/BGEZ/J/JAL/JR/JALR blocks paired with a safe integer delay slot. All guest memory instructions, including merge operations and COP1 memory transfers, remain on the regular PPSSPP JIT/interpreter path.
- [x] Emit editable C++ native entry functions, a function table, and the versioned PPSSPP module descriptor.
- [x] Fingerprint the analyzed loaded PSP instruction bytes using SHA-256 for module/game identity.
- [ ] Reuse `MIPSComp::IRFrontend::DoJit()` as the broader MIPS-to-IR lowering stage, then introduce a full function/block-level AOT layer above its basic-block IR.
- Reuse `IRNativeBackend::CompileBlock()` only after separating its current JIT dispatcher/state dependencies from the reusable native-code emission path.
- Emit self-contained native entries with explicit relocation/import metadata and a stable `MIPSState`/runtime ABI; do not persist raw JIT code pointers.
- Translate a deliberately small, testable Allegrex subset first; reject or fallback for unsupported operations.
- [x] Compare generated native ALU execution against PPSSPP's interpreter for GPRs and PC in the Linux integration test.
- [x] Add synthetic interpreter-equivalence coverage for integer ALU blocks, safe prefixes before unsupported memory instructions, taken/not-taken BEQ and BC1F paths, and safe integer delay slots. Guest memory instructions are verified to have no AOT entry and to fall back before guest state is modified.

### M3 – PPSSPP in-process loader
- [x] Define a versioned C ABI descriptor for native function tables and a PPSSPP-owned runtime callback table for validated RAM access.
- [x] Add a platform-gated dynamic-library loader with strict host/game/project identity and function-table validation.
- [x] Add an explicit user-selected module import action; copy the library into app-private storage and queue loading on the emulation CPU thread.
- [x] Install imported modules at the stable app-private path `AOT/<gameID>/ppsspp_aot_module.<platform extension>` and discover them automatically on the CPU thread when the per-game setting is enabled.
- [x] Recompute the native code-range SHA-256 from current PSP memory before accepting a selected module.
- [x] Verify generated module loading, identity/hash validation, block-shadow installation, direct JitAt callback execution, native GPR/PC results against the interpreter, unload, and shadow restoration in the focused Linux integration test.
- [ ] Exercise the complete native JIT entry trampoline and main-CPU RunLoopUntil/CoreTiming path end-to-end in a fully initialized Core.
- [ ] Verify loading and fallback with a real game-generated module during gameplay.
- [x] Add MIPSState ownership and load/unload APIs for native modules.
- [x] Route AOT entries through JitAt before ordinary JIT compilation, preserving JIT fallback.
- Keep the feature opt-in until correctness and crash recovery are demonstrated.

### M4 – dynamic code and overlays
- [x] Unload the active AOT module when a PSP instruction-cache invalidation overlaps one of its native code ranges.
- [x] Clear AOT block-shadow hooks on unload while preserving installed HLE replacement hooks.
- [x] Drop AOT modules on save-state loads and CPU-core switches to avoid stale memory/dispatcher bindings.
- [ ] Track executable memory writes that are not followed by PSP cache invalidation.
- [ ] Compile/reload overlay modules and invalidate stale function bindings.
- Add per-game coverage and fallback reports.

### M5 – editable game projects and optimization
- Edit game-specific changes directly in the preserved `module.cpp` native source; reconcile new baseline output from `module.generated.cpp` manually. Resource adapters and per-game profiles remain future work.
- Benchmark CPU-bound games on low-power handheld hardware before claiming performance gains.

## Current implementation status

M0's identity model, in-process loader, and ABI v2 callback boundary are present. The developer menu exports a editable per-game project to `PSP/SYSTEM/DUMP/AOT/<gameID>/` and imports only a user-selected trusted native library after copying it to app-private storage. The current translator emits supported straight-line integer Allegrex blocks, HI/LO arithmetic, bit/byte operations, and a limited set of common branches paired with safe integer delay slots, with direct in-function targets promoted to native block entries. All guest memory instructions are excluded and remain on the ordinary JIT/interpreter path. Export now scans up to 1,024 instructions per function with a 262,144-instruction global bound and a 65,536-entry ceiling; unsupported operations still terminate translation for that function. Linear code is split at memory, control-flow, and direct branch-target boundaries so supported in-function destinations can re-enter native blocks. The generated shared library retains PPSSPP's runtime callback ABI and uses its checked read callback to validate taken branch destinations before link-register or delay-slot state is committed; guest load/store instructions are not emitted. The module is also linked with strict undefined-symbol checking. This remains a prototype: branch/delay-slot equivalence tests are being run against the interpreter; full CoreTiming/trampoline execution is not yet proven, and no real game has yet completed an end-to-end AOT gameplay test.

The focused Linux CI workflow exercises a synthetic integration chain: it generates editable C++, compiles the shared library, loads it through `MIPSState::LoadAOTModule()`, validates module identity and the live PSP-code SHA-256, installs the JIT block-shadow hook, invokes the same `MIPSComp::JitAt()` callback used by the native dispatcher's compile hook, compares all GPRs, HI/LO, PC and downcount against PPSSPP's interpreter for ALU, multiply/divide, divide-by-zero, overflow, EXT/INS, Allegrex bit operations, valid rotate encodings, safe memory fallback, and taken/not-taken BEQ/BC1F delay-slot paths, then unloads the module and checks that the block-shadow entry is restored. This proves that a generated native block can execute through PPSSPP's AOT dispatch callback for the tested straight-line integer ALU, HI/LO multiply/divide, bitfield, byte-manipulation, valid rotate instructions, COP1 register/control transfers, and supported branch cases. Guest loads/stores (including LWC1/SWC1) are intentionally not emitted as native entries and remain on PPSSPP's normal JIT/interpreter path. It does **not** yet prove the full native dispatcher trampoline, the main CPU's `RunLoopUntil()`/CoreTiming path, whole-game compatibility, or performance.

The existing PPSSPP IR JIT already provides `IRFrontend::DoJit()` for MIPS-to-IR block
lowering and `IRNativeBackend::CompileBlock()` for host code emission into runtime
executable memory. The AOT subsystem has not reused the full IR lowering or IR native backend. It has its own initial straight-line ALU translator and module source generator. MIPSState owns a loaded module, and the JitAt path checks for an AOT entry before ordinary JIT compilation. The developer menu now includes an explicit user-selected import action. On Android, the selected module is copied into app-private cache storage and marked read-only before it is queued for loading, in line with Android's dynamic-code-loading requirements. The import UI warns that native modules execute with PPSSPP's app permissions and that identity checks are not a sandbox. No real game module has yet been loaded and compared against the interpreter in a running emulator, so AOT execution remains experimental and is not validated for general gameplay.


Native memory emission is disabled; merge loads/stores remain on the regular JIT/interpreter path.


### Progressive capture workflow

When the per-game `Progressive AOT capture` option is enabled, PPSSPP records the address/size of each new guest block compiled by the native JIT. The deduplicated inventory is saved at `CACHE/AOT/<GameID>/captured-blocks.txt` when the main CPU shuts down and loaded again for that game. No host JIT pointers are persisted, and capture file writes are kept out of the execution hot path.

The Developer Tools action `Generate editable AOT project` retains overlapping analyzed functions as metadata, but feeds the captured guest block ranges themselves into the native translator. The generated module entry table is therefore based on blocks the native JIT actually compiled, rather than starting from the containing function's entry and translating unvisited prefixes. Disable progressive capture to retain the previous all-analyzed-functions export behavior. The exporter still requires a loaded game and an explicit user action; native shared-library compilation remains an external build step.


### COP1 boundary

The native translator currently handles only bit-preserving COP1 transfers: MFC1/MTC1, CFC1 for FCR0/FCR31, CTC1 for FCR31 (with reserved-bit validation), while all COP1 memory transfers (LWC1/SWC1) remain on the regular JIT/interpreter path. It does not translate single/double floating arithmetic, comparisons, conversions, exception behavior, or any VFPU operation. Those opcodes are rejected from native blocks and are executed by the normal PPSSPP JIT/interpreter. The module identity is `allegrex-straightline-v19-safe-memory-fallback` to distinguish this output from earlier v14 modules.


BC1F/BC1T are the only native FPU control-flow branches currently supported. They read PPSSPP's emulated `fpcond` bit, preserve their normal delay slot, and validate a taken target before committing control-flow state. BC1FL/BC1TL and malformed encodings fall back to the normal JIT. Module identity is `allegrex-straightline-v19-safe-memory-fallback`.
