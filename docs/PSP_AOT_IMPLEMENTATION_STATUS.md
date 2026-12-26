# PSP AOT Recompiler - implementation plan and acceptance gates

This document tracks the integrated, progressive PSP-to-host-native recompilation work.
It is deliberately separate from the existing persistent IR/JIT cache.

## Current implementation (verified in source)

- AOT analysis can inspect loaded PSP code and collect function metadata.
- The experimental translator emits native C++ source for a limited, explicitly supported subset of Allegrex instructions.
- Generated native modules expose an ABI descriptor and native entry table.
- The runtime can load a trusted precompiled native module on the emulation CPU thread, validate its ABI/host architecture/game identity, dispatch covered entries, and fall back to the ordinary JIT for uncovered entries.
- Code invalidation can unload a module when a modified PSP code range overlaps one of its entries.
- A per-game setting gates execution of precompiled AOT modules.

## Still missing for the requested automatic workflow

1. **Automatic per-game discovery and identity**
   - The developer import action now installs the selected module at `APP_CACHE/AOT/<GameID>/ppsspp_aot_module.<platform extension>` instead of a one-off filename.
   - The CPU dispatcher now probes that per-game location once, on its own thread, when native AOT is enabled; it derives Game ID, host architecture, translator version, and PPSSPP revision locally.
   - Module loading still derives the translated-code fingerprint from the live PSP memory ranges and rejects mismatched identities.
   - Remaining: include relevant compiler/JIT options and a project manifest hash in the identity; support a safe retry/reload policy for changed overlays.

2. **Progressive capture from normal execution**
   - Observe successfully compiled/executed JIT blocks on the emulation thread.
   - Capture only blocks that pass AOT safety analysis.
   - Keep a bounded queue and perform disk I/O away from the hot execution path.
   - Deduplicate blocks by guest address and source hash.
   - Preserve the normal JIT as the immediate execution path while capture warms up.

3. **A real native-code persistence format**
   - Do not serialize raw JIT memory blindly: generated blocks may contain PC-relative branches, absolute helper addresses, dispatcher links, and process-specific pointers.
   - Either record and apply every required relocation/fixup, or persist a validated portable translation representation and re-emit native code through PPSSPP's architecture backend at load time.
   - The chosen format must be versioned, bounded, checksummed, crash-safe, and architecture-specific where appropriate.
   - The cache must never execute bytes until all bounds, identity, source hashes, and relocation targets have been validated.

4. **Safe integration with the existing JIT**
   - AOT capture must not change guest state or timing.
   - Unsupported instructions, delay-slot hazards, VFPU state dependencies, memory watchpoints, HLE replacements, exceptions, and self-modifying code must remain on the normal JIT/interpreter path.
   - AOT entries must return at dispatcher boundaries so CoreTiming, interrupts, breakpoints, and save states retain their existing semantics.
   - Invalidation must remove only affected entries and never unload executable code while it is running.

5. **Editable mod/project output**
   - Export guest address, original instruction words, decoded operation, source hash, and generated translation per block.
   - Make edits explicit and reversible; never silently patch the original ISO or executable.
   - Revalidate edited blocks and require a rebuild/retranslation before execution.
   - Separate instruction-level patches from game-specific timing, rendering, and asset mods.

6. **Game-specific mod layers**
   - 60/120 FPS requires per-game timing/frame-pacing patches and validation; it is not a universal compiler switch.
   - Better shadows require renderer support and/or game-specific shader/render-state changes.
   - Model replacement requires compatible formats, skeletons, animation rigs, and asset loading hooks.
   - Each mod needs its own compatibility declaration and can be independently disabled.

7. **Android storage and lifecycle**
   - The installed native module now uses the per-game PPSSPP cache directory and the stable platform filename; Android copies are made read-only before dynamic loading.
   - Re-import replaces the previous module and the dispatcher discovers it automatically on a later game start while the per-game setting is enabled.
   - Remaining: atomic staging/rename, bounded cache management, interrupted-write recovery, and explicit ABI subdirectories for devices that support multiple host ABIs.
   - Do not invoke an external Clang/NDK toolchain during gameplay. Android runtime generation must use PPSSPP's in-process native backend or a safe portable representation.

## Required validation before calling the feature complete

- Unit tests for every translated instruction and generated block boundary.
- Differential tests comparing guest register state, memory writes, PC, delay-slot behavior, and cycle/downcount behavior against the interpreter/JIT.
- Tests for malformed cache files, stale game hashes, ABI/architecture mismatch, truncated writes, duplicate blocks, and cache eviction.
- Tests for self-modifying code and overlapping invalidations.
- Tests with breakpoints, memory watchpoints, HLE replacements, savestates, CPU-core switches, and game restarts.
- Android ARM64 runtime tests on real devices, including low-memory behavior and cache recovery.
- Performance measurements showing warm-up overhead, cache size, load time, and steady-state frame pacing.

## Current status

The existing precompiled-module loader and limited translator are foundations only. The automatic progressive capture, persistent native artifact pipeline, editable per-block project format, and game-specific mod systems are not complete. Do not label the feature complete or enable it by default until the validation gates above pass.


## Progressive capture integration (2026-12-25)

- Added the per-game setting `AOTProgressiveCapture` / `bAOTProgressiveCapture` (disabled by default).
- When enabled, the existing persistent IR pipeline is allowed to create, load, and store validated optimized IR blocks even when the separate `PersistentJitCache` setting is off.
- On later launches, PPSSPP reuses the portable IR records and emits host-native code again through the active native JIT backend. No raw executable pointers or process-specific native code bytes are persisted.
- This is the first automatic, progressive capture/reuse path connected to the AOT settings. It is **not yet full static recompilation**, does not export editable C++ for every captured block, and does not eliminate backend code emission at startup.
- The separate `EnableAOTRecompiler` setting still controls loading trusted, precompiled native shared modules.
- No build was started for this change. Build and runtime validation remain pending under the user's explicit authorization gate.


## Per-game module discovery integration (2026-12-25)

- Added CPU-thread automatic discovery of a trusted native module at `APP_CACHE/AOT/<GameID>/ppsspp_aot_module.<so|dll|dylib>` when `EnableAOTRecompiler` is enabled.
- The module is looked up once per MIPS CPU initialization; a missing or rejected module leaves the ordinary PPSSPP JIT path active.
- Updated the developer import action to install to the same stable per-game path, replacing an existing module safely and preserving Android's read-only requirement for dynamically loaded code.
- Corrected the import-side translator identity from v9 to v13 so it matched the project exporter at that point. The translator identity was subsequently bumped to v14 for the expanded bounded translation window, and is now v15 for corrected RAM emission and safe COP1 transfer support.
- This connects installation to future automatic loading; it does not generate the shared library on the Android device or make the current instruction translator complete.
- No build or runtime test was run for these changes.


## Runtime-branch audit (2026-12-25)

The 17 commits unique to `feature/psp-aot-runtime` were compared against the common ancestor. The main runtime-only additions are `AOTJit.cpp/.h` and `AOTSourceEmitter.cpp/.h`, plus their build/UI/config wiring and a separate module descriptor.

They were not copied wholesale into `feature/psp-aot-recompiler`: the runtime branch uses an older AOT JIT wrapper and descriptor/API shape, while the recompiler branch already contains the newer `AOTNativeModule` ABI v2, `MIPSState` module ownership, and the JitCommon dispatcher hook. Importing both paths would create duplicate dispatch and incompatible module contracts. The useful behavior was reviewed and the per-game automatic discovery/install path was implemented against the current ABI instead.

The runtime branch remains a reference for its IR source-emission approach, but its source emitter must be ported deliberately if we later choose to combine it with the current Allegrex translator. No merge or cherry-pick was performed.


## Per-game AOT controls (2026-12-25)

- Added the progressive AOT capture toggle to the per-game System settings page. It is available only for games using a supported native JIT CPU core on a device that supports JIT.
- The capture setting reuses the validated persistent portable IR cache. It is explicitly described in the UI as a capture/analysis stage, not as a complete native recompilation.
- Added a separate native AOT module toggle with a clearer explanation of the exact game/build/translator/host identity requirements and JIT fallback behavior.
- Added a per-game action to remove the installed native module without deleting the editable source project or persistent JIT/IR cache.
- The developer tools menu continues to provide editable project export and trusted native module import. The normal per-game settings page now exposes the execution/capture controls and installed-module cleanup.
- No build was started and no runtime validation was performed for this UI change.


## Direct native-source editing (2026-12-25)

- Removed the planned JSON user-patch runtime from the AOT project workflow. Game-specific code modifications are made directly in the generated native C++ source.
- The exporter now maintains two module sources: `module.generated.cpp` is refreshed as the clean translator output, while `module.cpp` is created only when missing and is the source compiled by CMake.
- This preserves hand-edited native code across subsequent exports instead of silently overwriting it. The clean generated baseline remains available for comparing or manually restoring generated code.
- The project manifest and share bundle include both source files. The obsolete `user-patches.json` file is no longer generated, referenced, or applied; any old copy left in an existing project folder is inert.
- This does not yet merge newly captured functions into a hand-edited `module.cpp`. When the generated baseline changes, the developer must reconcile the diff into the editable source before rebuilding.
- No build or runtime validation was run, as requested.


## Larger bounded translation window (2026-12-25)

- Increased the conservative per-function native translation window from 64 to 1,024 guest instructions.
- Added a global cap of 262,144 translated guest instructions and retained the 65,536 native-entry limit so large inventories cannot produce an unbounded module.
- The translator still stops at the first unsupported or unsafe instruction within each function window. Unsupported FPU/VFPU operations, unsafe control flow, MMIO, exceptions, and other unhandled instructions remain on the ordinary JIT/interpreter path.
- Added a regression case containing 96 consecutive supported instructions; it asserts that the complete block is translated, proving that the previous 64-instruction cutoff is gone.
- This increases coverage but does not make the translator complete. Automatic native module generation from the progressive IR cache, FPU/VFPU translation, and whole-game equivalence are still outstanding.
- The AOT integration workflow is configured to run on pushes touching AOT source or its tests. The build/test result must be checked before treating this change as validated.


- Translator identity bumped to `allegrex-straightline-v14` alongside the expanded per-function translation window. This prevents older generated modules from being treated as artifacts from the new translator generation.


## Progressive JIT block inventory (2026-12-26)

- The per-game progressive capture setting now records the guest address and byte length of each newly compiled native-JIT block through the JIT block-cache debug interface.
- Recording is bounded to 65,536 unique block starts per game and validates alignment, nonzero range size, overflow, and maximum block size. No host code pointers or native instruction bytes are saved.
- The inventory is stored as a small versioned text file under the per-game cache path `CACHE/AOT/<GameID>/captured-blocks.txt`. It is loaded when progressive capture is enabled and saved when the main PSP CPU shuts down. File writes do not occur on the JIT compilation hot path.
- The editable-project exporter uses the captured block ranges to select only analyzed functions that overlap code actually compiled during play. With progressive capture off, the exporter retains its previous all-analyzed-functions behavior.
- This closes the guest-code discovery/selection loop, but it does not make module compilation automatic: exporting the editable project and compiling the generated shared library remain explicit developer actions. The translator still emits only its supported subset and leaves unsupported functions/blocks to the ordinary JIT.


## Historical experiment: native memory emission and COP1 transfers (superseded by v19 safety gate)

- Fixed a translator control-flow error that previously returned success for regular memory instructions before emitting their actual access. LB/LH/LW/LBU/LHU and SB/SH/SW now emit the intended callback-based access; LWL/LWR/SWL/SWR retain aligned-word merge handling.
- Added raw word-transfer support for LWC1/SWC1 through validated RAM callbacks in that earlier experiment. This memory translation was later disabled by the v19 safety gate. MFC1/MTC1 and limited CFC1/CTC1 support (FCR0/FCR31 only) remain part of the integer/COP1 register subset. CTC1 updates the live JIT's FCR31 frontend state.
- Floating-point arithmetic, comparisons, conversions, branch-likely, and VFPU instructions remain unsupported in AOT and continue through the ordinary PPSSPP JIT/interpreter. This avoids substituting approximate host floating-point semantics for PSP behavior.
- Extended the synthetic integration test at that point to compare GPRs, raw FPR registers, FCR31/condition state, LWC1/SWC1 memory behavior, and the previously covered integer/memory/branch operations against the interpreter. These native memory tests are superseded by the later v19 fallback-only tests.
- Bumped module translator identity to `allegrex-straightline-v15`; modules generated under v14 or older are rejected rather than being loaded under the new semantics.
- CI validation is required before considering these translator changes sound; no real-game compatibility or performance claims are made.


- Progressive export now feeds the captured guest block ranges themselves into the translator, rather than merely using them to select an entire analyzed function and then translating from that function's entry. The analyzed function map remains in the editable inventory report, while the native entry table is generated from the recorded JIT block ranges. This avoids compiling unvisited prefixes only because they share a containing function.


## Conservative COP1 control-flow support (2026-12-26)

- Added native BC1F and BC1T branch blocks with validated direct targets and safe integer delay slots. Branch-likely BC1FL/BC1TL and malformed/reserved-field encodings deliberately fall back to the normal PPSSPP JIT.
- Added synthetic execution equivalence coverage for BC1F with both condition outcomes, including delay-slot execution and branch continuation PC.
- Updated translator identity to `allegrex-straightline-v18`. Earlier v15 native modules are rejected and must be regenerated.
- This does not add floating-point arithmetic or VFPU translation; those remain on the existing PPSSPP execution path.


- COP1 transfer emitters now reject any encoding with nonzero reserved low bits. The native translator identity was bumped to `allegrex-straightline-v18`; v16 and earlier modules are no longer accepted.


## MIPSState layout regression fix (2026-12-25)

- The progressive capture inventory was moved out of `MIPSState` into a process-local map keyed by the state pointer. This removes the newly added string/hash-set members from the JIT-visible structure and preserves the existing field offsets and standard-layout requirement.
- Access to the external capture state is protected by the capture mutex. The UI obtains a snapshot; the CPU thread records and invalidates ranges; shutdown copies the inventory, releases the mutex, then performs the disk write.
- This is a source-level correction only. It has not yet been compiled, and the JIT offset assertion and runtime capture lifecycle still require validation.

## Low-memory Android AOT module build

- The generated `build-android-aot.sh` now defaults to one compiler job (`AOT_BUILD_JOBS=1`) instead of allowing CMake to use every detected CPU core.
- This reduces peak RAM use but does not guarantee that an Android phone with 4 GB RAM can compile the complete PPSSPP project. The exported AOT module itself is much smaller than a full PPSSPP APK build.


## Branch continuation-state correction (2026-12-26)

- Corrected generated branch blocks to always write the architectural `nextPC` for taken and not-taken paths before executing the delay slot, then resume from that value.
- This fixes a state mismatch on not-taken BEQ/BC1F-style branches where the old emitter updated `nextPC` only for taken branches.
- Added the missing BC1F instruction fixture to the generated-module execution test's independent memory reconstruction, and made the test compare delay-slot state explicitly.
- Bumped the translator identity to `allegrex-straightline-v18` so older generated modules are rejected and rebuilt.
- CI is still required to validate compilation and execution; this source change is not considered verified until the full workflow passes.

## Safety gate implementation (2026-12-26)

- Disabled native translation of all guest memory instructions in the Allegrex source translator. Loads, stores, merge operations, and COP1 memory transfers now remain on the ordinary PPSSPP JIT/interpreter path.
- Reason: the current AOT runtime callbacks use unchecked AddressSpace accesses and do not yet participate in the deferred instruction-cache invalidation protocol. A store can modify executable guest memory while its own native module is executing; immediate module unload from that callback could unload code that is still on the host call stack.
- This is a conservative correctness measure, not a completed memory implementation. Re-enable memory translation only after correct RAM/MMIO/exception/watchpoint semantics and deferred self-modifying-code invalidation are implemented and differentially tested.
- Compared the source-emitter path from `feature/psp-aot-runtime` with the current Allegrex translator. The runtime branch emitter starts from PPSSPP IR but supports a restricted set of GPR operations and terminal exits; it rejects unsupported IR operations and non-GPR temporaries. The branch also has a distinct older AOTJit wrapper and module ABI. Do not merge/copy its runtime wholesale into the current ABI v2 path. Preserve it as a reference for a deliberate IR-based exporter design.
- No build or runtime test was run. This change is source-reviewed only; compilation remains pending an authorized PC build.


## v19 safe-memory fallback follow-up (2026-12-26)

- The current translator version is `allegrex-straightline-v19-safe-memory-fallback`. All guest load/store opcode groups, including LWC1/SWC1 and merge operations, are rejected from native emission and left to PPSSPP's ordinary JIT/interpreter.
- The focused inventory/source test now rejects stale expectations for memory-generated native entry points, validates unsupported memory blocks, malformed ROTR/ROTRV reserved fields, raw JR/JALR targets, and overlapping executable hash ranges.
- The generated native-module execution test now treats memory opcodes as fallback-only and checks that the AOT dispatch compile callback does not alter guest state for those PCs.
- The full CPU RunLoop/CoreTiming path, real-game loading, Android ARM64 behavior, and performance remain unverified.

## Native runtime architecture baseline (2026-12-26)

- Added `docs/PSP_AOT_NATIVE_RUNTIME_ARCHITECTURE.md` as the architecture baseline for the next AOT/runtime work.
- No automatic weak/balanced/powerful device profiles are planned. Performance work must avoid background monitoring, automatic workload generation, and extra hot-path overhead.
- Priorities are correctness and reuse of PPSSPP's existing native JIT/IR backend, stronger guest-code identity, safe native module lifetime, a reusable Allegrex semantic IR boundary, and measured GPU/memory improvements.
- The standard JIT remains the default. AOT stays opt-in until differential and on-device validation pass.
- This architecture update does not claim full-game native recompilation and does not authorize or start a build.
