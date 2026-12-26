# PSP AOT offline compiler and artifact structure

Status: initial offline source builder and host CLI are implemented structurally; generated source, compiled modules and packages have not been validated by builds or runtime tests.

## Build target boundary

The offline sources are collected in the separate CMake target `PPSSPPAOTOffline`, marked `EXCLUDE_FROM_ALL`. They are not part of the normal `Core` source list and are not linked into the normal PPSSPP application. The runtime retains only module identity/loading and the one-time source-range verifier.

A developer must request the `PPSSPPAOTBuilder` target explicitly. It links the offline library and writes generated C++ source for a selected host ABI. Platform native compiler invocation, final shared-module output, package writer and signatures are still future work. The unit-test executable also links the offline library so AOT tests can validate its APIs when tests are intentionally built.

## 1. Product boundary

There are two separate products:

**Offline builder**
- Runs on a development computer or trusted build server.
- The initial `PPSSPPAOTBuilder` CLI reads raw ELF/PRX or PBP EBOOT input, analyzes symbol-backed functions, translates the supported subset and writes generated C++ source.
- The matching NDK/desktop toolchain must still compile that source into a host-specific shared module.
- Packaging, manifest generation, checksum/signature and installation are not implemented yet.
- All of this work remains outside the game process.

**PPSSPP runtime**
- Runs on the Android/Windows device.
- Does not decode or translate game instructions covered by AOT.
- Validates and loads an already-built native module.
- Dispatches verified native regions.
- Uses the normal PPSSPP CPU core for all uncovered code.

Do not merge these responsibilities into one in-game service.

## 2. Offline build pipeline

### Step 1 — identify source content

The initial input path accepts raw ELF files, raw PRX files and PBP containers. For PBP, it extracts the EBOOT executable subfile; for PRX payloads it attempts PPSSPP's existing PRX decryptor. The resulting data must still be a fixed-address ELF32 MIPS ET_EXEC image to pass the current extractor. Some encrypted files require additional per-game or console keys, and relocatable PRX is not yet supported. ISO/CSO extraction remains future work. No step depends on a previous play session or a captured JIT trace.

Output:
- stable game/content ID;
- hash of the source executable content;
- ELF/PRX executable segment list;
- original guest virtual addresses and segment permissions.

### Step 2 — discover code

Analyze executable segments, relocation data, imports/exports and direct control-flow targets. Separate code from data. Track indirect branch targets as unresolved unless proven from reliable metadata.

Dynamic PRX loading, generated code, self-modifying code and unknown targets are recorded as uncovered. They do not block packaging.

### Step 3 — validate Allegrex semantics

For each candidate native region, validate all instructions and control-flow edges. Include branch delay slots. Reject any region that could execute an unsupported instruction or cross an unknown boundary without a safe exit.

The offline builder may use internal temporary IR or intermediate compiler data if that improves implementation quality, but:
- this data is not loaded by PPSSPP at game start;
- it is not translated on the device;
- it is not persisted as the required runtime artifact;
- only verified native output and metadata are packaged.

Avoid creating two independent Allegrex semantic decoders. The current direct C++ emitter is a prototype that can be expanded or replaced by the final offline translator; it must remain isolated from the gameplay hot path.

### Step 4 — emit native regions

The builder emits host-native code with:
- one or more public entry points for guest entry PCs;
- direct branches among blocks inside a validated region;
- exits for timing, exceptions, interrupts, syscalls, HLE and unknown targets;
- explicit guest-state synchronization at every exit;
- relocations and source mappings needed by the package loader/debugger.

Do not force one host function call per PSP basic block when safe internal control flow can remain inside the compiled region.

### Step 5 — compile and link per target

Compile native output separately for each host target. For Android ARM64, use the Android NDK and produce an `arm64-v8a` shared library. For Windows x64, produce a Windows x64 module. A target is advertised only after it has its own correctness and runtime validation.

No device-side compiler or executable-memory code generator is required for this package flow.

### Step 6 — package and verify

The future package can use a container such as `.ppssppaot`. The extension is illustrative, not a committed file-format contract.

Proposed logical contents:

```text
manifest.json
modules/
  android-arm64-v8a/ppsspp_aot_module.so
  windows-x86_64/ppsspp_aot_module.dll
metadata/
  region-index.bin
  source-map.bin
  exclusions.json
integrity/
  checksums.sha256
  signature
```

The manifest should include:
- package schema version;
- game ID and executable/content fingerprint;
- source executable segment hashes;
- PPSSPP AOT ABI version;
- translator revision and semantic feature-set version;
- PPSSPP compatibility/build range;
- host architecture, OS and ABI for every module;
- region entry PCs, guest ranges and native entry IDs;
- uncovered ranges and reasons for exclusion;
- hashes and optional trusted signature for every included module.

The runtime must reject an unknown schema, invalid bounds, mismatched hashes, unsupported host ABI, incompatible translator revision, or untrusted module. It must never attempt to execute a partially validated package.

## 3. Runtime lifecycle

1. The game starts using the configured PPSSPP CPU core.
2. AOT is considered only when the per-game setting is enabled and a native JIT dispatcher is active.
3. The runtime performs one package lookup.
4. It validates the manifest and selected native module.
5. It verifies the executable source identity once at load time.
6. It loads the module and prepares its region-entry index.
7. Gameplay dispatches directly to the native region entry when the guest PC matches.
8. An uncovered/invalidated region returns to the normal JIT/interpreter.
9. On game reset, CPU-core change, executable replacement or shutdown, entries are disabled and the module is safely retired.

There must be no per-frame package lookup, disk access, full executable hash, code translation or compilation.

## 4. Runtime entry cost

The desired steady-state path is:

```text
guest PC
  -> AOT region entry lookup
  -> native region
  -> direct native branches inside the region
  -> one required return to PPSSPP
```

A region must not be forced to return after every internal guest branch. However, it must return before PPSSPP-visible timing or service boundaries.

The current prototype returns after one native block and binary-searches the module's sorted entry table. This is a conservative baseline, not the final low-overhead design. Region chaining and entry-index optimization are separate, later steps; they must not weaken debugger, timing or invalidation semantics.

## 5. File and component ownership

| Component | Owns | Must not own |
|---|---|---|
| Offline executable reader | ISO/CSO/ELF/PRX extraction and source identity | Runtime dispatch |
| Static analyzer | Function boundaries, CFG and coverage | Per-frame analysis |
| Allegrex translator | One authoritative instruction semantics implementation | File loading or game UI |
| Native backend | Host instruction selection, register allocation and relocations | PSP game identity policy |
| Region builder | Direct internal CFG edges and safe region exits | Runtime filesystem |
| Artifact packager | Manifest, host variants and integrity data | Guest CPU state |
| Runtime verifier | One-time artifact and source validation | Code translation |
| Native module loader | Trusted module loading and unloading | Game analysis |
| AOT runtime | Region dispatch and fallback | Compilation or capture |

## 6. Current-code mapping

- `AOTModule.*`: runtime module identity and ABI version.
- `AOTRuntimeHash.*`: lightweight runtime-only source-range fingerprint verification.
- `AOTAnalysis.*`: existing function inventory, source hashing and semantic project metadata.
- `AOTTranslator.h/.cpp`: existing conservative integer-subset translator. `TranslateCodeImage()` consumes caller-owned executable segments without accessing PPSSPP's live PSP memory map. `ComputeExecutableHashForImage()` produces the same canonical SHA-256 format used by runtime verification.
- `AOTELFReader.h/.cpp`: file-backed input for raw ELF, raw PRX and PBP EBOOT files. It attempts PPSSPP PRX decryption, then extracts executable PT_LOAD segments, checks bounds/alignment/overlap and validates the original entry point without calling `ElfReader::LoadInto()`. It also extracts bounded `STT_FUNC` symbols from allocated executable sections into a conservative function inventory, rejecting missing/stripped symbols rather than guessing boundaries.
- `AOTBuildPipeline.h/.cpp`: orchestration entry points `BuildELFNativeModuleSource()` and `BuildPSPExecutableNativeModuleSource()`. They connect file input, ELF extraction, symbol inventory, image translation, the exact native-entry source hash and C++ module source emission. The caller selects the target host architecture and supplies game/project identity.
- `tools/aot-builder/main.cpp`: explicit host CLI. It accepts `<input> <game-id> <target-arch> <ppsspp-git-version> <output.cpp>` and writes generated source. It does not compile the shared library or package the final artifact.
- `AOTTranslatorInternal.h`: shared offline emission helpers used by both the translator and native-source generator.
- `AOTPPSSPPAdapter.cpp`: compatibility adapter for existing callers that still need to copy bytes from live PSP memory. The standalone builder must not depend on this adapter.
- `AOTNativeSource.cpp`: existing generator for editable C++ shared-module source. The generated source is compiled by a host toolchain outside gameplay.
- `AOTNativeModule.*`: existing native shared-module descriptor validation and loader.
- `MIPSState::ProcessPendingAOTModuleLoad()`: existing one-time automatic/manual load path.
- `MIPSComp::JitAt()`: existing native entry dispatch and normal JIT fallback.
- `unittest/TestAOTAnalysis.cpp`: existing translator and module-source tests.

The previous progressive capture implementation has been removed from this branch. The AOT runtime no longer needs to record JIT block ranges to build its inventory. The AOT dispatcher also bypasses its module-load/lookup path entirely when the per-game AOT setting is disabled.

The translator now consumes an in-memory executable image supplied by its caller and has no dependency on PPSSPP's live PSP address space. The file reader handles raw ELF/PRX and PBP EBOOT inputs and attempts PPSSPP's PRX decryptor; only decrypted fixed-address ET_EXEC images with usable function symbols can complete the current pipeline. The remaining input work includes ISO/CSO extraction, encrypted variants requiring extra keys, relocatable PRX rebasing/relocations, and robust function discovery for stripped binaries.

## 7. Work order

1. Finish this architecture boundary and remove runtime capture/polling overhead. (Capture removal and mutex fast-exit are committed in this branch.)
2. Separate the executable-file reader and static analyzer from PPSSPP's live memory adapter; feed their segments to `TranslateCodeImage()`. (Initial ET_EXEC and symbol-backed path is now present.)
3. Extend file input to ISO/CSO/PBP and PPSSPP-compatible PRX decryption/rebasing; keep malformed or unsupported inputs rejected.
4. Extend function discovery beyond symbol-backed ELF files with verified control-flow analysis; keep stripped or uncertain ranges explicitly uncovered.
5. Define the package manifest and parser with strict size/count/bounds checks.
6. Extend the host CLI input reader with ISO/CSO support; then add target-toolchain invocation, shared-library linking, package output and reproducible build metadata.
7. Add region construction and direct internal branch emission.
8. Reuse proven PPSSPP JIT memory access semantics in the offline emitter.
9. Add execution-aware module lifetime/invalidation.
10. Add differential tests against interpreter/JIT, then test real games and device performance.
11. Only after those gates pass, consider enabling AOT for more users. JIT remains the default until then.

## 8. Non-negotiable constraints

- No runtime translation of AOT-covered blocks.
- No progressive capture or JIT hot-path recording.
- No automatic profiling or device classification.
- No background compile, cache warming or benchmarking.
- No native memory access that bypasses PSP/MMIO/debugger semantics.
- No module unload while native code is on the host stack.
- No untrusted shared library loading.
- No promise of full-game native execution until game coverage and correctness prove it.
