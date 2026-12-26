# PSP AOT Recompiler - source risk audit (2026-12-26)

This is a source-level audit only. No compilation or runtime test was started.

## Confirmed high-priority issue

### Native stores bypass JIT/AOT invalidation

RuntimeWriteU8/U16/U32 in Core/MIPS/AOT/AOTNativeModule.cpp write through AddressSpace::WriteUnchecked_*. These callbacks do not notify MIPSState::InvalidateICacheRangeImmediate().

The AOT translator currently emits standalone native entries for SB, SH, SW, SWL, SWR and SWC1. A game can write into PSP code memory through one of these entries, leaving the JIT block cache and/or AOT module based on stale guest instructions.

A naive fix that calls InvalidateICacheRangeImmediate() from the callback is not safe: if the write overlaps the currently executing AOT module, InvalidateAOTModuleRange() can unload the shared library while one of its functions is still executing. The correct fix needs deferred module unload/invalidation at a dispatcher boundary, or a conservative fallback for stores until that lifecycle exists.

**Release gate:** do not treat translated stores as safe until this is fixed and tested. Keep ordinary JIT fallback for them.

## Additional risks to resolve

1. **Captured-block identity is too weak.** captured-blocks.txt is keyed by Game ID and stores only address/size. A different revision with the same Game ID can reuse stale ranges. Add executable/code fingerprint and inventory schema/version validation; reject stale inventories.
2. **Inventory persistence is not crash-atomic.** SaveAOTCaptureInventory() writes the final file directly. Use temporary file + flush/close + atomic rename, retain/restore last known good file, and validate every parsed record and total count.
3. **Native module identity is incomplete.** The current identity checks game ID, executable hash, translator version, project revision, ABI and architecture, but does not encode compiler identity/options or all translation-affecting settings. Add a stable build manifest hash and reject mismatch.
4. **Generated modules are trusted executable code.** dlopen/LoadLibrary executes code from the selected shared library. A descriptor/ABI check happens after the loader has mapped the library and cannot make an untrusted module safe. Keep import restricted to trusted developer-built artifacts and make this warning explicit in UI.
5. **Fallback must be side-effect-free.** Every native entry that can return Fallback must do so before changing guest registers, memory, PC, delay-slot state, FCR state, or cycle count. Add tests that snapshot the full relevant MIPS state for every fallback path.
6. **Memory semantics need differential coverage.** Validate alignment exceptions, RAM/VRAM/scratchpad boundaries, mirrored addresses, endianness, load/store merge behavior, and PSP memory regions against the interpreter. A simple valid-address check is not proof of identical bus semantics.
7. **Branch and delay-slot coverage is narrow.** Test every supported branch family, taken/not-taken paths, link register, JR/JALR target alignment, delay-slot exceptions, branch target outside the translated range, and delay slots that write source/link registers. Keep branch-likely and unsafe forms on JIT.
8. **Cycle accounting needs independent checks.** Verify downcountAmount against the interpreter for each opcode and branch pair, including PSP-specific cycle estimates and boundary conditions. Ensure no translated block can overflow the downcount type.
9. **Capture lifecycle needs stress tests.** Verify repeated game start/stop, same MIPSState reused for a different Game ID, CPU-core switches, save-state load, code invalidation, and shutdown while capture is enabled. Check the global pointer-keyed map is always erased when the owning MIPS state is destroyed.
10. **AOT/JIT block shadow lifecycle needs tests.** Test module load, failed load, replacement, invalidation, unload, save-state restore, and CPU-core switch with overlapping JIT blocks and HLE hooks.
11. **Bounds and malformed input.** Fuzz truncated/oversized inventory files, duplicate/overlapping ranges, address wraparound, bad alignment, malformed module descriptors, null strings, and entry tables at their maximum.
12. **Generated source portability.** Compile generated modules with the same supported C++ standard, visibility, PIC, NDK/API level and ABI as PPSSPP. Verify ARM64 and desktop builds separately; generated source must not accidentally depend on private build flags or headers unavailable to external module builds.
13. **Android resource limits.** Keep AOT module builds outside gameplay. Bound inventory memory and generated source size; use one compiler job on low-RAM devices; handle storage full, permission failures and interrupted import without damaging the previous working module.
14. **No automatic feature claims yet.** Progressive capture currently inventories guest JIT blocks and reuses portable IR; it does not itself produce and install a complete native shared module. Keep UI labels and documentation explicit about this distinction.

## Required order of work

1. Make store execution safe (deferred invalidation/unload) or disable native store translation.
2. Add stale-inventory identity and crash-safe persistence.
3. Add state-snapshot differential tests for fallback, memory, branch/delay-slot, and cycle semantics.
4. Harden module import and generated-module build reproducibility.
5. Run AOT unit tests and Android ARM64 CI only after the user authorizes compilation.
6. Perform real-device runtime and performance validation before enabling the feature by default.

## Status

No source behavior was changed by this audit document. This document records confirmed hazards and release gates so they are not mistaken for completed work. No build was started.

## Follow-up runtime hardening (2026-12-26)

- Bumped the native translator identity from v18 to v19 after removing memory instructions from the supported subset. This prevents previously generated v18 modules (which may contain unsafe native loads/stores) from being accepted as current modules.
- Updated the translation unit test to expect memory instructions to be excluded from native entries and to verify that only the safe integer prefix before a memory operation is emitted.
- Updated the native-module integration test's expected executable ranges: memory instructions are now exercised through the ordinary JIT/interpreter fallback, not required to exist as AOT entries. The test explicitly checks that memory addresses have no AOT entry.
- These changes are source/test updates only. The test suite and Android runtime have not been executed because compilation remains paused by the user's instruction.
