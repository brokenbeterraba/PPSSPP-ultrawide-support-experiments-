// Copyright (c) 2026 PPSSPP Project contributors.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.
//
// This file defines the in-process ABI for precompiled PSP code modules.
// A module is a native shared library loaded by PPSSPP itself; it is not a
// standalone game executable.

#pragma once

#include "Core/MIPS/MIPS.h"

namespace MIPSComp {

constexpr u32 AOT_MODULE_MAGIC = 0x31544F41;  // "AOT1" in little-endian.
constexpr u32 AOT_MODULE_ABI_VERSION = 1;
constexpr u32 AOT_HOST_API_VERSION = 1;
constexpr u32 AOT_MAX_MODULE_BLOCKS = 1'000'000;
constexpr u32 AOT_MAX_BLOCK_SIZE = 0x10000;

enum class AOTHostArchitecture : u32 {
	Unknown = 0,
	ARM32 = 1,
	ARM64 = 2,
	X86 = 3,
	X86_64 = 4,
	RISCV64 = 5,
	LOONGARCH64 = 6,
};

struct AOTHostAPI;
using AOTBlockFunction = s32 (*)(MIPSState *mips, const AOTHostAPI *host, u32 *nextPC);

// Modules use these callbacks for memory access and I-cache invalidation.
// This avoids imports of PPSSPP implementation symbols from the shared library.
struct AOTHostAPI {
	u32 structSize;
	u32 abiVersion;
	u8 (*readU8)(MIPSState *mips, u32 address);
	u16 (*readU16)(MIPSState *mips, u32 address);
	u32 (*readU32)(MIPSState *mips, u32 address);
	void (*writeU8)(MIPSState *mips, u32 address, u8 value);
	void (*writeU16)(MIPSState *mips, u32 address, u16 value);
	void (*writeU32)(MIPSState *mips, u32 address, u32 value);
	void (*invalidateICache)(MIPSState *mips, u32 address, u32 size);
};

// guestAddress must be a canonical PSP address (mirror bits in the top two
// address bits are clear). Multiple records may use the same guestAddress to
// describe overlay variants; records must be sorted by guestAddress.
// sourceHash is FNV-1a 64-bit over guestSize bytes
// as they appear in PSP memory after ELF/PRX relocations have been applied.
struct AOTBlockRecord {
	u32 guestAddress;
	u32 guestSize;
	u64 sourceHash;
	AOTBlockFunction execute;
	const char *name;
};

// Export the C symbol "ppsspp_aot_get_module_v1". All strings and arrays must
// remain valid for the lifetime of the loaded shared library.
struct AOTModuleDescriptor {
	u32 magic;
	u32 abiVersion;
	u32 structSize;
	u32 targetArchitecture;
	const char *gameID;
	const char *ppssppVersion;
	const AOTBlockRecord *blocks;
	u32 blockCount;
	u32 reserved[4];
};

using AOTGetModuleFunction = const AOTModuleDescriptor *(*)();

}  // namespace MIPSComp
