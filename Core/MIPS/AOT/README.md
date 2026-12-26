# AOT source layout and implementation boundaries

This file documents the responsibilities under `Core/MIPS/AOT/`. Components are created when they have real code and a defined caller; empty placeholders are intentionally avoided.

| Component | Responsibility | Current state |
|---|---|---|
| `AOTBuildPipeline.h/.cpp` | Connect raw ELF/PRX or PBP EBOOT input, symbol inventory, translation, hash and generated native source | Implemented initial ET_EXEC pipeline |
| `AOTModule.h/.cpp` | ABI version, host architecture, module identity and compatibility checks | Runtime; implemented prototype |
| `AOTRuntimeHash.h/.cpp` | Verify the exact guest code ranges used by an already-built native module | Runtime; lightweight one-time verification |
| `AOTAnalysis.h/.cpp` | Static function inventory, executable range validation, source fingerprints and semantic project metadata | Implemented prototype |
| `AOTTranslator.h/.cpp` | Caller-owned executable image translation and offline source-range hashing | Implemented prototype; no live memory dependency |
| `AOTELFReader.h/.cpp` | Read raw ELF/PRX or PBP EBOOT, attempt PPSSPP PRX decryption, then extract ET_EXEC segments and function symbols | Initial implementation; fixed-address ET_EXEC with usable STT_FUNC symbols only |
| `AOTTranslatorInternal.h` | Shared code-generation helpers used by offline translation and source emission | Implemented internal interface |
| `AOTPPSSPPAdapter.cpp` | Compatibility adapter for copying code from PPSSPP's live PSP memory | Implemented; standalone builder must not depend on it |
| `AOTNativeSource.cpp` | Generate editable C++ source that can be compiled into a native shared module | Implemented prototype; build-time only |
| `AOTNativeModule.h/.cpp` | Native module ABI, descriptor validation, dynamic loading and entry lookup | Implemented prototype |
| `AOTRegion.h/.cpp` | Build validated multi-block control-flow regions and direct internal branches | Planned |
| `AOTArtifact.h/.cpp` | Package manifest, bounds-safe parser, host module selection and integrity metadata | Planned |
| `AOTVerifier.h/.cpp` | One-time source/game identity and artifact verification | Planned; current checks are distributed |
| `AOTRuntime.h/.cpp` | Runtime entry registry, dispatch, fallback and safe module lifetime | Planned; current code is split between MIPSState and JitAt |
| `tools/aot-builder/main.cpp` | Host CLI that reads raw ELF/PRX/PBP and writes generated native C++ source | Initial source-generation CLI; no native linking/package yet |
| `unittest/TestAOTAnalysis.cpp` | Static analysis, instruction decode, hashes and generated-module tests | Existing |

## Build separation

The emulator's `Core` static library contains only the runtime pieces: module identity, the source-range verifier, and the dynamic native-module loader. Allegrex analysis, code translation, ELF/PBP/PRX input, and generated C++ source are compiled only by the separate `PPSSPPAOTOffline` target, marked `EXCLUDE_FROM_ALL`.

A normal PPSSPP application build does not build or link this offline compiler target. The `PPSSPPAOTBuilder` executable is a second explicit `EXCLUDE_FROM_ALL` target that links the offline library; the AOT unit-test target also links it explicitly.

To build the host CLI intentionally, a developer can request the `PPSSPPAOTBuilder` CMake target. It emits a generated `.cpp` file for the selected ABI. It does not yet invoke the NDK/desktop linker, produce a `.so`/`.dll`, or package/sign the result.

## Runtime vs offline ownership

**Offline-only:** executable extraction, static analysis, Allegrex decoding, translation, optimization, region construction, native code emission, native linking and package generation.

**Runtime-only:** check opt-in, validate package and source identity once, load the host module, dispatch a native region, return to the normal PPSSPP core when necessary, and retire the module safely.

The runtime must never call the translator or native compiler.

## Current prototype boundaries

The source split is now:
- `AOTAnalysis.cpp`: offline function inventory, legacy live-memory analysis adapter, and semantic project JSON.
- `AOTRuntimeHash.cpp`: the only source-range hash implementation linked into the emulator runtime.
- `AOTTranslator.cpp`: caller-owned image translation and offline source-range fingerprinting.
- `AOTTranslatorInternal.h`: shared offline instruction/source-emission helpers.
- `AOTPPSSPPAdapter.cpp`: the only compatibility bridge that copies code from the live PPSSPP memory map.
- `AOTNativeSource.cpp`: generation of C++ module source and native ABI descriptor.
- `AOTNativeModule.cpp`: runtime validation and dynamic loading.

The core translation and image-hash APIs no longer require a running game or live PSP memory. An initial raw ELF32 MIPS reader now extracts file-backed executable PT_LOAD segments from an already decrypted, fixed-address ET_EXEC image; it validates segment bounds, alignment, overlap, and the original file entry point without writing emulator RAM. It can also create a conservative function inventory from bounded STT_FUNC symbol records whose section and full code range are validated against that image.

The `PPSSPPAOTBuilder` CLI calls `BuildPSPExecutableNativeModuleSource()` and writes editable C++ module source plus the exact entry-range hash expected by the runtime descriptor. It accepts a raw ELF/PRX or PBP EBOOT, a game ID, target architecture, matching PPSSPP Git version and output path. It does not invoke a native compiler or package a signed binary.

Still missing: ISO/CSO extraction, encrypted EBOOT/PRX cases requiring additional per-game or console keys, relocatable PRX load-base handling and relocations, stripped-binary function discovery, a standalone host-side native-link/package tool, and broad Allegrex/FPU/VFPU coverage. Guest memory operations remain rejected. Do not describe this prototype as full-game recompilation.

## Translation policy

- Use one authoritative Allegrex semantic implementation.
- Do not maintain two independent instruction decoders for the same guest instruction.
- An internal IR may be used temporarily by the offline builder, but it must not become a required runtime cache that PPSSPP translates again at game startup.
- The final runtime artifact is host-native code plus bounded metadata.
- Unsupported code is recorded as uncovered and executes through the regular PPSSPP CPU core.

## Native region policy

AOT basic blocks should be grouped into validated regions where direct control-flow edges are known. Internal branch targets use native labels/branches. A region exits to PPSSPP at timing, interrupt, exception, syscall/HLE, debugger, unknown-target or invalidation boundaries.

Do not chain regions across observable boundaries to improve benchmark results.

## Memory policy

Do not enable arbitrary guest loads/stores merely because a callback exists. Reuse proven PPSSPP JIT memory semantics for ordinary RAM fast paths and preserve all special cases: MMIO, invalid addresses, alignment, unaligned operations, watchpoints, scratchpad, VRAM, mirrored memory and executable-write invalidation.

## Low-resource policy

- No capture, profiling or background compile.
- No runtime file I/O, hashing or allocations per block.
- No repeated mutex polling in the steady-state dispatcher.
- No automatic weak/balanced/strong device profile.
- Keep standard PPSSPP JIT as the default and fallback.
- Bound package size and module count before allocating or loading data.

See:
- `docs/PSP_AOT_NATIVE_RUNTIME_ARCHITECTURE.md`
- `docs/PSP_AOT_OFFLINE_COMPILER_STRUCTURE.md`
