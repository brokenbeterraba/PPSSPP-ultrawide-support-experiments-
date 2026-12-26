# PPSSPP AOT Runtime Architecture

## Goal

Move as much PSP game execution as can be translated correctly into host-native code (ARM64 first), while keeping PPSSPP responsible for PSP hardware and system compatibility. This is a hybrid execution design, not a replacement PSP emulator.

The normal PPSSPP JIT remains the default CPU core and the compatibility fallback. AOT stays opt-in until instruction semantics, invalidation, and runtime behavior are validated.

## Non-goals

- Do not select runtime quality/performance profiles based on device class.
- Do not run background analysis or compilation automatically during gameplay.
- Do not replace the PSP GPU with direct game-to-mobile-GPU execution.
- Do not bypass PPSSPP's timing, interrupt, HLE, memory, or debugger contracts.
- Do not claim whole-game native execution while unsupported instructions still fall back.

## Runtime layers

1. **Game image and code identity**
   - Identify the loaded executable and guest code ranges.
   - Fingerprint exactly the translated ranges.
   - Reject modules when game, code hash, ABI, translator version, project revision, or host architecture differs.

2. **Allegrex analysis**
   - Discover function boundaries and basic-block boundaries.
   - Track direct branch targets, delay slots, control-flow edges, register effects, memory effects, and calls.
   - Keep analysis metadata separate from generated host code.
   - Treat uncertain boundaries as non-translatable.

3. **Translation IR**
   - Decode Allegrex into a host-independent representation.
   - Model 32-bit wraparound, HI/LO, FPU/VFPU state, branch delay behavior, exceptions, and memory side effects explicitly.
   - Validate IR semantics against the PPSSPP interpreter before emitting host instructions.
   - Keep unsupported operations represented as explicit fallback boundaries.

4. **Host code generation**
   - Generate ARM64 first, with NEON only where PSP semantics map exactly.
   - Keep host-specific lowering separate from Allegrex decoding and semantic IR.
   - Emit native basic blocks and relocation/link metadata.
   - Avoid one callback per ordinary arithmetic instruction.

5. **Native runtime and dispatcher**
   - Enter native code only at validated guest block boundaries.
   - Preserve PPSSPP's cycle accounting, CoreTiming, interrupts, breakpoints, exceptions, and self-modifying-code invalidation.
   - Permit direct native block-to-block branches only when the target is a validated entry and dispatcher obligations can still be met.
   - Return to the normal JIT for unsupported behavior without partially committing guest state.

6. **Module cache and lifecycle**
   - Cache modules by game identity, guest-code hash, ABI, translator revision, and host architecture.
   - Validate before loading executable code.
   - Invalidate modules when translated guest code changes.
   - Unload modules before replacing the JIT dispatcher or destroying PSP memory.
   - Persist only completed, validated artifacts; never persist a partial module as usable.

7. **PSP compatibility services**
   - Keep memory mapping, HLE/syscalls, audio, timing, interrupts, and PSP device behavior in PPSSPP.
   - Native code must use explicit runtime contracts for operations that cannot be lowered directly.
   - Memory/MMIO operations must preserve validation and side effects; ordinary RAM fast paths can be added only with proven address-space invariants.

8. **Graphics backend**
   - Continue using PPSSPP's Vulkan/OpenGL ES translation of the PSP GE.
   - Optimize measured CPU overhead: redundant state translation, shader/pipeline creation, synchronization, and readbacks.
   - Do not create device-tier profiles or automatically perform expensive analysis based on device capability.

## Performance rules

- Keep the hot path free of capture, logging, allocation, locks, and filesystem access.
- Prefer immutable module tables and constant-time or cached entry lookup.
- Group supported instructions into useful basic blocks instead of calling the runtime for each instruction.
- Do not cross branch, exception, memory-side-effect, or debugger boundaries unless the translator models them.
- Do not trade correctness for a benchmark result.
- Measure CPU time, GPU time, memory traffic, cache misses where available, and dispatcher transitions separately.

## Current prototype status

- Function inventory and code-range fingerprinting exist.
- Conservative integer Allegrex translation and native module source generation exist.
- Native module identity validation and dynamic loading exist.
- AOT entry points are installed in the block shadow and dispatched through the normal JIT dispatcher.
- Unsupported instructions and guest memory operations remain on the normal JIT path.
- Native entries currently return to the dispatcher at each block boundary; cross-block native chaining is not implemented.
- Progressive capture is optional and must stay off the normal JIT hot path.
- The native module lookup now caches the most recently resolved guest entry to avoid repeating a binary search for tight loops that revisit the same block.

## Implementation order

1. **Stabilize contracts:** document and test CPU-state, memory, exception, cycle, delay-slot, and invalidation semantics.
2. **Separate decoding from emission:** introduce host-independent Allegrex IR and explicit fallback nodes.
3. **Expand semantics safely:** add integer/FPU/VFPU operations only with interpreter differential tests.
4. **Add safe native memory operations:** preserve PSP address validation, MMIO behavior, write notifications, and code invalidation.
5. **Reduce dispatcher overhead:** add validated direct native edges between basic blocks, retaining dispatcher exits at timing/debug/interrupt boundaries.
6. **Improve persistence:** cache complete native modules with strict content identity and atomic publication.
7. **Profile the graphics path:** optimize only measured bottlenecks in the existing Vulkan/OpenGL ES backends.

## Acceptance criteria

A feature is not considered complete merely because generated code compiles. It must:
- match interpreter state for supported instruction sequences;
- preserve exceptions, branch delay slots, cycle counts, and memory side effects;
- safely fall back for unsupported or invalid operations;
- survive code invalidation, savestates, game changes, and module unload;
- demonstrate lower measured CPU overhead without regressions in compatibility or memory use.
