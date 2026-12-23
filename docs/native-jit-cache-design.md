# Persistent per-game native JIT cache (experimental)

## Goal

Add an opt-in, per-game persistent cache to PPSSPP's existing IR-based native JIT. The emulator continues to execute the original PSP image and compile MIPS blocks incrementally while the game runs. The cache stores portable PPSSPP IR blocks, not raw host machine-code pages. On a later launch, validated IR is fed through the existing native backend (ARM64, ARM32, x86-64, etc.) to regenerate executable host code.

The default remains disabled. No other game is affected unless its own game-specific setting enables the feature.

## Existing architecture verified in this fork

- `MIPSState::SetCPUCore` creates the native JIT through `MIPSComp::CreateNativeJit`.
- The native JIT is IR-based: `IRJit::CompileBlock` runs `IRFrontend::DoJit`, then `IRNativeJit::CompileTargetBlock` passes IR to the platform backend.
- `JitBlock` records the guest start address, guest code size, and a hash of the original MIPS bytes. `IRJit::InvalidateCacheAt`, `InvalidateChangedBlocks`, and `InvalidateBlock` already handle modified/self-modifying guest code.
- `IRInst` is a fixed 64-bit value object (operation, register operands, constant); it contains no host pointers. This makes it a viable serialization unit after validating the exact layout and version.
- Per-game settings already exist through `CfgFlag::PER_GAME`; `CPUCore` is registered in the CPU settings group.
- Android CI uses `android/ab.sh` (ndk-build) and the repository workflow provisions NDK r29. The workflow's push trigger currently includes `master` and `actions`, not arbitrary feature branches.

## Cache format and safety

Each cache is isolated under the memory-stick directory by sanitized PSP Game ID. A cache header must include:
- magic and file-format version;
- PPSSPP build/JIT cache schema version;
- host architecture and pointer width;
- relevant IR/JIT optimization flags;
- Game ID and cache entry count.

Each block entry stores:
- guest start address and original MIPS byte length;
- original guest-code hash;
- IR instruction count and serialized `IRInst` values.

Never persist executable code pages, backend pointers, block links, fixups, or addresses into the JIT code arena. Those are process- and address-space-specific.

On load, reject the entire file if its header, Game ID, architecture, version, limits, or flags do not match. Validate every entry's bounds and instruction count before allocation. Recreate the block through the existing block table, recalculate the current guest-code hash, and only compile it through the active native backend if the hash matches. Any invalid, stale, unsupported, or corrupt entry is ignored and falls back to the normal frontend compilation path.

## Lifecycle and invalidation

- Load the selected game's cache when the native JIT is initialized for that game.
- On normal JIT compilation, retain the optimized IR and guest metadata as a cache entry.
- On guest-code invalidation, remove the corresponding persisted entry so modified code cannot be replayed.
- Bound cache size and entry count; use a temporary file plus rename for safe replacement.
- Flush dirty data at controlled lifecycle points (and on orderly shutdown), not on every block compilation. File I/O must not occur in the hot execution loop.
- If storage is unavailable or writes fail, continue running normally with in-memory JIT only.
- Turning the setting off stops loading/writing but does not delete existing cache files. Cache deletion is a separate explicit action.

## User-facing behavior

A game-specific toggle named **Persistent native recompilation cache (experimental)**, disabled by default. It applies only when the game's CPU core is the native JIT. If another CPU core is selected, the setting remains saved but inactive and the UI should explain the requirement. Cache files remain separated by Game ID.

## Implementation stages

1. Add the opt-in per-game setting and resolve a reliable Game ID/cache location for the active emulation session.
2. Implement a bounded, versioned IR-cache file reader/writer with corruption checks and atomic replacement.
3. Integrate cache lookup into the IR native JIT before normal frontend compilation; recompile validated IR through the existing backend.
4. Connect invalidation and lifecycle flushes; ensure disabled mode is behavior-identical to upstream.
5. Add unit tests for header/version rejection, truncated/corrupt entries, mismatched guest-code hashes, and per-game separation.
6. Validate desktop/headless and Android ARM64/ARM32 build paths, run unit/headless tests, then package an Android APK only after CI passes.

## Non-goals

- No static recompilation of whole games into standalone ports.
- No replacement MIPS CPU core.
- No saving/loading raw ARM64 machine code.
- No automatic enabling for all games.
- No changes to the user's FPS, aspect-ratio, render-distance, or graphics features.
