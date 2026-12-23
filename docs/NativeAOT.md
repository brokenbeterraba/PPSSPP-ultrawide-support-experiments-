# Native AOT modules inside PPSSPP

This document describes the first in-process runtime boundary for the experimental PSP
Ahead-of-Time (AOT) backend. The backend is part of PPSSPP's CPU core; it does not create
or launch a separate game APK or executable.

## Runtime model

PPSSPP still owns the game session: the ISO/CSO file system, PSP memory map, ELF/PRX
loader and relocation handling, HLE/kernel services, scheduler, audio, input, and GPU
renderer. The AOT module provides native implementations of guest Allegrex code blocks.
PPSSPP dispatches to those blocks at the corresponding guest PC and falls back to its
existing native JIT/IR backend for code not present in the module. This keeps partial AOT
coverage from forcing instruction-by-instruction interpretation.

The host module is architecture-specific. An ARM64 build is loaded only by an ARM64
PPSSPP build; an x86-64 module is loaded only by x86-64 PPSSPP. Modules are not portable
between host architectures.

## Per-game layout

The runtime looks for one module in PPSSPP's private cache directory:

- `AOT/<GameID>/source/` — editable generated C++ and user patches (reserved for the
  upcoming project exporter).
- `AOT/<GameID>/project.json` — project metadata (reserved for the upcoming exporter).
- `AOT/<GameID>/ppsspp-aot.dll` on Windows.
- `AOT/<GameID>/libppsspp-aot.so` on Android/Linux.
- `AOT/<GameID>/libppsspp-aot.dylib` on macOS.

The module is loaded into the existing PPSSPP process. It must export the C symbol
`ppsspp_aot_get_module_v1`, returning an `MIPSComp::AOTModuleDescriptor` defined in
`Core/MIPS/AOT/AOTModule.h`.

## ABI contract

The descriptor identifies the module ABI version, target host architecture, game ID,
PPSSPP source revision, and a table of native code blocks sorted by canonical PSP guest
address. Multiple records may share one guest address: those records represent different
code images or PRX/overlay variants that have occupied the same PSP memory slot. Each block
includes its byte size, a source-code hash, and an entry point. The dispatcher selects the
variant whose hash matches the bytes currently loaded in PSP memory.

The source hash is FNV-1a 64-bit over the exact bytes present in emulated PSP memory
after PPSSPP has loaded and relocated the ELF/PRX image. This prevents a precompiled
block from running against a different game revision or a changed overlay. PPSSPP checks
the hash before the first dispatch and invalidates the check when the emulated I-cache
is invalidated. Replacement hooks in a block also force interpreter fallback.

A block entry has this signature:

```cpp
s32 ExecuteBlock(MIPSState *mips, const MIPSComp::AOTHostAPI *host, u32 *nextPC);
```

Return a positive guest-cycle count and set `*nextPC` to the next PSP PC on success.
Return zero or a negative value to decline execution. A declined block must not change
guest registers, PC, timing state, or memory. PPSSPP then executes that timing slice through
its existing JIT/IR fallback. The host callbacks provide memory accesses and I-cache
invalidation without importing PPSSPP implementation symbols from the shared library.

Every block must preserve the Allegrex-visible state, including GPR/FPU/VFPU state,
HI/LO, delay-slot behavior, and PSP cycle accounting. A compiler must not emit a native
block that crosses an unsupported operation, syscall, replacement hook, exception
boundary, or a control-flow exit that it cannot reproduce correctly.

## Minimal module skeleton

The following illustrates the descriptor shape; it is not a compiler output or a complete
game implementation:

```cpp
#include "Core/MIPS/AOT/AOTModule.h"
#include "Core/MIPS/MIPS.h"

static s32 AddTwo(MIPSState *mips, const MIPSComp::AOTHostAPI *, u32 *nextPC) {
    mips->r[2] = mips->r[4] + mips->r[5];
    *nextPC = 0x08801004;
    return 1;
}

static const MIPSComp::AOTBlockRecord blocks[] = {
    { 0x08801000, 4, 0x0123456789abcdefull, &AddTwo, "add_two" },
};

static const MIPSComp::AOTModuleDescriptor module = {
    MIPSComp::AOT_MODULE_MAGIC,
    MIPSComp::AOT_MODULE_ABI_VERSION,
    sizeof(MIPSComp::AOTModuleDescriptor),
    (u32)MIPSComp::AOTHostArchitecture::ARM64,
    "ULUS10484",
    "the-exact-PPSSPP_GIT_VERSION",
    blocks,
    1,
    {},
};

extern "C" const MIPSComp::AOTModuleDescriptor *ppsspp_aot_get_module_v1() {
    return &module;
}
```

The example's hash and revision are placeholders. PPSSPP will reject the module until
the hashes, target architecture, Game ID, and exact build revision match.

## First native source-emission slice

`Core/MIPS/AOT/AOTSourceEmitter` can now compile a block directly from the live PSP
memory image by invoking PPSSPP's own `IRFrontend`, then convert the resulting already-lowered
IR into editable C++ functions. The initial strict subset handles common integer-register
operations, integer comparisons/branches, and guest cycle accounting. It deliberately
rejects memory, FPU, VFPU, syscall, replacement, debugger, and other IR operations that
do not yet have a proven standalone native lowering. The entire block is rejected rather
than emitting a partially correct function. A variant index is included in generated
function names so different overlays at the same PSP address can coexist.

This emitter is a first compiler component, not yet a complete project exporter: the
game-memory scanner, block enumeration, module manifest/table generator, target-specific
build packaging, import UI, and end-to-end game validation remain unfinished.

## Safety and correctness constraints

- Modules are loaded only from the per-game PPSSPP cache directory, never from a path
  supplied by game data or the ISO.
- The descriptor ABI, game ID, PPSSPP revision, host architecture, block count, block
  alignment, sizes, address ordering, and overlaps between distinct block starts are validated
  before use. Duplicate start addresses are supported for overlay variants; variants at one
  address may have different lengths, and the next distinct block must begin after the longest.
- Guest code hashes are checked before native dispatch and rechecked after code-cache
  invalidation. Dynamically loaded overlays can therefore use the same guest addresses with
  different code: the module may contain multiple records at that address, and the runtime
  tests each record against the live guest-code hash. If no variant matches, execution falls back to the normal PPSSPP JIT/IR backend.
- AOT modules are executable native code. Only install modules from sources you trust.
- If no AOT module is installed, the normal PPSSPP JIT/IR backend handles the game. If an
  AOT module covers only part of a game, AOT blocks take priority and uncovered code is handed
  to the normal JIT/IR backend for the remainder of that timing slice.
- This initial runtime does not yet generate the editable C++ project, compile the native
  module, cover all Allegrex/VFPU instructions, or automatically export overlays. Those are
  the next milestones.
- AOT reduces CPU emulation overhead only for blocks that are correctly compiled and
  covered by a compatible module. No performance improvement is assumed without game
  benchmarks.
