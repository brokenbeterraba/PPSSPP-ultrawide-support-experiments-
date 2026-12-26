# AOT source layout and implementation boundaries

This file documents the intended responsibilities under `Core/MIPS/AOT/`. It deliberately does not create empty source files before their contracts can be implemented.

| Component | Responsibility | Current state |
|---|---|---|
| `AOTModule.h/.cpp` | ABI version, host architecture, module identity and compatibility checks | Implemented prototype |
| `AOTAnalysis.h/.cpp` | Static function inventory, code-range fingerprinting, conservative coverage analysis and semantic project metadata | Implemented, but too many responsibilities are combined |
| `AOTNativeModule.h/.cpp` | Native module ABI, descriptor validation, dynamic loading and entry lookup | Implemented prototype |
| `AOTTranslator.h/.cpp` | Offline Allegrex instruction decoding and native lowering | Planned |
| `AOTRegion.h/.cpp` | Build validated multi-block control-flow regions and direct internal branches | Planned |
| `AOTArtifact.h/.cpp` | Package manifest, bounds-safe parser, host module selection and integrity metadata | Planned |
| `AOTVerifier.h/.cpp` | One-time source/game identity and artifact verification | Planned; current checks are distributed |
| `AOTRuntime.h/.cpp` | Runtime entry registry, dispatch, fallback and safe module lifetime | Planned; current code is split between MIPSState and JitAt |
| `tools/aot-builder/` | Standalone host-side executable reader, translator driver, native linker and package builder | Planned |
| `unittest/TestAOTAnalysis.cpp` | Static analysis, instruction decode, hashes and generated-module tests | Existing |

## Runtime vs offline ownership

**Offline-only:** executable extraction, static analysis, Allegrex decoding, translation, optimization, region construction, native code emission, native linking and package generation.

**Runtime-only:** check opt-in, validate package and source identity once, load the host module, dispatch a native region, return to the normal PPSSPP core when necessary, and retire the module safely.

The runtime must never call the translator or native compiler.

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
