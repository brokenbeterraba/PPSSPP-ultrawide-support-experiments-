# PPSSPP native AOT runtime architecture

Status: architecture defined; implementation remains experimental and incomplete.
Builds and runtime tests are not implied by this document.

## 1. Main objective

Run as much PSP game CPU code as possible as host-native code without translating instructions while the game is being played.

The performance target is **zero translation work in the gameplay hot path**:
- no Allegrex decoding during gameplay for code already covered by AOT;
- no IR generation or optimization passes during gameplay;
- no C++ compilation, machine-code emission, or executable-page generation during gameplay;
- no progressive JIT capture, background analysis, or automatic profiling;
- no per-frame hashing, file access, allocation, or cache warming.

The AOT module is prepared before gameplay, installed for the matching host architecture, validated once when the game is loaded, and then executed. Unsupported code remains on PPSSPP's ordinary JIT/interpreter path.

## 2. Hardware constraint: why one conversion is unavoidable

The PSP CPU executes Allegrex, a MIPS-derived instruction set. Android ARM64 devices execute AArch64. An ARM64 CPU cannot directly execute an arbitrary Allegrex instruction stream as if it were ARM64 machine code.

Therefore, completely eliminating conversion is not possible while preserving execution on a different instruction set. What can be eliminated is **repeated or gameplay-time conversion**.

The intended lifecycle is:

1. Convert supported Allegrex code to native host code once, outside gameplay.
2. Store that native code in a host-specific module.
3. Load and validate that module once when the matching game is opened.
4. Execute native regions directly.
5. Send unsupported or changed code to the normal PPSSPP CPU core.

The initial offline conversion may use the existing C++ source emitter plus the platform's native toolchain. That compilation is developer/build-tool work, not emulator runtime work. A direct machine-code emitter may replace the source-generation stage later, but it must not introduce a second runtime translation stage.

## 3. Execution architecture

### A. Offline input and executable inventory

The offline builder consumes the game's executable content, including ELF/PRX code where available. It uses PPSSPP's existing loading/decryption knowledge rather than observing a running game.

It records:
- game/content identity and executable SHA-256;
- executable segments and their original PSP virtual addresses;
- function and control-flow boundaries;
- source-code hashes for every translated region;
- unresolved imports, indirect targets, dynamic-code regions, and excluded code.

Static analysis is allowed to be conservative. An uncertain function is marked unsupported and left to the normal CPU core. It must not be guessed into native code.

No runtime block capture is required. Games that generate or modify executable code dynamically remain on the normal JIT unless a later, explicit offline build can prove those regions.

### B. Single offline Allegrex-to-native translation

The preferred end state is a single semantic decode/lowering pass that emits host-native code for the selected target.

Do not persist a generic IR and then translate that IR again on the device. Do not load a portable IR cache and spend startup time rebuilding host machine code. If an intermediate representation is used internally by the offline builder for correctness or code generation, it is build-time-only and is not part of the gameplay path or installed runtime cache.

The translator must model:
- GPR, HI/LO, FPU/FCR and VFPU state;
- branch and delay-slot behavior;
- link-register effects and indirect control flow;
- PSP memory mapping, alignment and exceptions;
- instruction timing/downcount boundaries;
- syscalls, HLE replacements, interrupts and debugger observability.

A translation unit is rejected before native code is published if any required semantics are unknown or incomplete.

### C. Native region construction

A single native function per PSP basic block still pays a return-to-dispatcher cost at every block. That is not the final performance target.

The preferred runtime unit is a **native region**: a statically validated set of basic blocks with internal control-flow edges. Branches to known blocks inside the same region become direct native branches. The region returns to PPSSPP only at required boundaries, such as:
- cycle/downcount budget exhaustion or a CoreTiming event;
- interrupt or exception delivery;
- syscall/HLE or other PPSSPP service entry;
- unknown or indirect target outside the validated region;
- debugger breakpoint/watchpoint boundary;
- invalidated or self-modified code.

This is the main path to reducing dispatcher overhead. It must preserve the same observable PSP behavior as the ordinary CPU core. Never chain across a boundary merely to improve a benchmark.

### D. Host-specific native artifact

A compiled artifact is specific to a host architecture and ABI. A module generated for ARM64 must never be loaded by x86-64, ARM32, or another target.

The package should contain a manifest and one native module per supported host ABI, for example:
- Android: `arm64-v8a/ppsspp_aot_module.so`;
- Windows x64: `x86_64/ppsspp_aot_module.dll`;
- other targets only when their translator/backend is implemented and tested.

The package is an offline build product. PPSSPP does not compile it on the device.

### E. Runtime loading and dispatch

The runtime is intentionally small:
1. Check the per-game AOT opt-in setting.
2. Select the native module matching the current host ABI.
3. Validate the package manifest, PPSSPP AOT ABI, translator version, game identity, and source-code hashes once.
4. Load the module and register its native region entries.
5. Dispatch to native regions when the current guest PC matches a verified entry.
6. Use the normal JIT/interpreter for every uncovered, invalid, modified, or unsupported region.

No translator, code optimizer, source emitter, or compiler is linked into this runtime lifecycle unless required elsewhere by PPSSPP.

The current code already has a native shared-module descriptor, identity checks, source-range hashing, and a JIT fallback. The current entry model still dispatches one native block at a time; native-region execution is a future optimization.

The translator now has a caller-owned `CodeImageSegment` input API. It can translate and fingerprint supplied executable words without reading the live PSP memory map. The old live-memory entry point remains as a separate PPSSPP compatibility adapter; it is not the intended input path for the future host-side builder. The offline image fingerprint uses the same canonical source-range SHA-256 format as the runtime verifier. The initial ELF reader also produces a function inventory from validated `STT_FUNC` symbols in allocated executable sections. It rejects stripped executables with no usable function symbols instead of guessing function ranges.

## 4. Memory access strategy

Memory operations are essential for useful game coverage. They are also where incorrect shortcuts can break games.

The final translator should reuse proven PPSSPP JIT memory semantics where possible, not route every ordinary RAM load/store through a slow generic callback.

A safe fast path may inline access only when the address is proven to be ordinary mapped RAM and all required checks are preserved. Special cases must exit to PPSSPP's normal path:
- MMIO and hardware registers;
- invalid or unmapped addresses;
- alignment exceptions;
- LWL/LWR/SWL/SWR and other unaligned operations;
- scratchpad, VRAM, mirrored memory and kernel mappings;
- debugger watchpoints;
- writes that may invalidate executable code or caches.

An AOT store must never leave stale native code executable. It must participate in PPSSPP's code invalidation rules and defer module destruction while native code is still active.

The prototype's current explicit rejection of guest memory instructions is conservative. Do not remove that restriction until these semantics and lifetime rules are implemented and differentially tested.

## 4A. Build-system separation

The normal `Core` static library contains only the runtime module identity, native loader and source-range verifier. The Allegrex analyzer, translator, ELF/PBP reader, and C++ source generator are placed in a separate `PPSSPPAOTOffline` static target marked `EXCLUDE_FROM_ALL`. Normal PPSSPP application builds therefore do not compile or link the offline compiler. The target is pulled in only by explicit developer builds, including the AOT unit-test target.

## 5. Gameplay cost policy

| Operation | Allowed during gameplay? | Policy |
|---|---:|---|
| Execute already compiled native code | Yes | Primary AOT path |
| Lookup an AOT region entry | Yes | Bounded and low overhead |
| Return to PPSSPP at a required boundary | Yes | Preserve timing and services |
| Execute unsupported code in the normal JIT | Yes | Correct fallback |
| Decode/translate an AOT-covered guest block | No | Must be done offline |
| Run IR passes or native code generation | No | Must be done offline |
| Compile generated C++ or a shared library | No | Must be done offline |
| Progressive JIT capture | No | Removed from this branch |
| Background game analysis or cache warming | No | Not part of this design |
| Hash executable memory every frame/block | No | Validate once when loading |
| File I/O, heap allocation, or mutex polling per guest block | No | Keep off the hot path |

The default PPSSPP JIT remains the default CPU core. AOT remains opt-in until correctness and performance are demonstrated.

## 6. Runtime boundaries and safety

PPSSPP continues to own the PSP machine:
- memory map and MMIO;
- kernel/HLE, threads, callbacks and interrupts;
- CoreTiming and cycle accounting;
- audio, input, file system and networking;
- GE command processing and the Vulkan/OpenGL ES renderer;
- exceptions, save states, debugger and code invalidation.

Native AOT replaces selected guest CPU instruction sequences only. It does not make the PSP GPU command stream directly native to the phone GPU.

A module must not be unloaded while one of its native entries is active. The existing immediate-unload path is a known limitation. Before enabling self-modifying-code writes or region chaining, add execution-aware lifetime management (for example, an active-entry count or generation/epoch scheme) and defer final unload until no native stack can return into that module.

A native module is executable code inside the PPSSPP process. Only modules built from trusted game inputs and trusted translator/toolchain versions should be loaded. A future package format should include a verifiable manifest and integrity/signature policy; a matching filename or Game ID is not a trust check.

## 7. Proposed source layout

| File or component | Responsibility | State |
|---|---|---|
| `AOTModule.*` | Host architecture, ABI and translator identity | Runtime |
| `AOTRuntimeHash.*` | One-time live guest-code fingerprint validation for a loaded module | Runtime |
| `AOTBuildPipeline.*` | File-backed ELF to generated native module source orchestration | Existing initial ET_EXEC pipeline |
| `AOTAnalysis.*` | Static executable inventory, source-range fingerprints and semantic project metadata | Existing |
| `AOTTranslator.h/.cpp` | Caller-owned executable image input, bounded Allegrex translation and offline source-range fingerprinting | Existing prototype; no live memory dependency |
| `AOTTranslatorInternal.h` | Shared build-time instruction-emission helpers | Existing internal interface |
| `AOTPPSSPPAdapter.cpp` | Compatibility adapter that copies code from PPSSPP's currently loaded PSP memory | Existing; not used by the future standalone builder |
| `AOTNativeSource.cpp` | Emit editable C++ source for a host-native shared module | Existing prototype; build-time only |
| `AOTNativeModule.*` | Validate and load the host-native module descriptor | Existing |
| `AOTRegion.*` | Build validated multi-block native regions and internal branches | Planned |
| `AOTArtifact.*` | Package manifest, host variants, checksums and versioning | Planned |
| `AOTVerifier.*` | Verify game identity and source code once at load | Planned; current checks are distributed |
| `AOTRuntime.*` | Runtime entry registry, dispatch and safe module lifetime | Planned; current logic is in MIPSState/JitAt |
| `tools/aot-builder/main.cpp` | Host-side ELF/PRX/PBP to generated C++ source CLI | Initial source-only CLI; native linking/package pending |
| `unittest/TestAOTAnalysis.cpp` | Decoder, range, identity and source-generation tests | Existing |

Do not add empty C++ files just to make this directory tree appear complete. Create each component when its interface, caller, invariants and tests can be implemented together.

## 8. Implementation status on this branch

Already present:
- Native module ABI and host-architecture identity.
- Native module descriptor and function table.
- Source-range hashing and module identity checks.
- A conservative Allegrex integer translator and generated C++ module source.
- JIT fallback for uncovered code.
- Explicit rejection of guest memory instructions in the current prototype.

Completed in this branch during the offline-first cleanup:
- Removed progressive AOT capture configuration and runtime inventory.
- Removed capture recording from the JIT dispatcher.
- The dispatcher skips all AOT handling when the per-game AOT setting is disabled.
- Added an atomic fast exit before the pending-module mutex once automatic lookup has run and no UI request is pending.
- Split analysis, image-driven translation, PPSSPP live-memory compatibility, and generated native-source emission into separate compilation units.
- Added an offline image translation API that accepts caller-owned Allegrex instruction segments and does not read the live PSP memory map.
- Added offline source-range SHA-256 generation using the same byte layout as the runtime's live-memory verifier.
- Added unit-test cases for image-driven translation, offline/live hash equivalence, and overlapping image rejection. These tests have been authored but not executed.

Not implemented yet:
- Native shared-library compilation/linking, package creation, checksums and signatures. The initial `PPSSPPAOTBuilder` host CLI accepts raw ELF/PRX or PBP EBOOT input, attempts the existing PPSSPP PRX decryptor, and writes C++ module source for supported fixed-address ELF32 MIPS ET_EXEC files with usable function symbols. ISO/CSO extraction, some key-dependent encrypted inputs and relocatable PRX support are still missing.
- A packaged artifact/manifest with multiple host variants.
- Complete Allegrex, FPU and VFPU native coverage.
- Native regions with direct internal branches.
- Fast-path memory semantics with full PSP correctness.
- Execution-aware deferred module unloading.
- Differential runtime tests and on-device measurements.

## 9. Required acceptance gates

A feature is not complete merely because it compiles.

- Native output matches the interpreter/JIT for guest-visible state and exceptions.
- Unsupported paths fall back before guest state is partially modified.
- Branches, delay slots, link semantics and timing remain correct.
- Memory operations preserve MMIO, alignment, watchpoints and self-modifying-code behavior.
- Code invalidation cannot unmap active native code.
- Corrupt, stale, wrong-game or wrong-architecture artifacts are rejected.
- No translation, profiling, capture, file I/O, allocation or mutex polling is added to the steady-state gameplay path.
- On-device measurements show lower CPU time or better frame pacing without unacceptable RAM, energy or compatibility regressions.

A performance percentage is not guaranteed. Coverage, dispatch boundaries, memory semantics and the game's own GPU workload determine the real result.
