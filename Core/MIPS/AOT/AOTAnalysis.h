// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <string>
#include <vector>

#include "Common/CommonTypes.h"
#include "Core/MIPS/AOT/AOTModule.h"

namespace MIPSComp::AOT {

struct FunctionRecord {
	u32 guestAddress = 0;
	u32 size = 0;
	u64 ppssppHash = 0;
	bool hasHash = false;
	bool usesVFPU = false;
	bool isStraightLeaf = false;
	std::string name;
};

struct FunctionInventory {
	u32 rangeStart = 0;
	u32 rangeEnd = 0;
	std::vector<FunctionRecord> functions;
};

// A native Allegrex block is a straight-line sequence, a supported branch plus its safe delay
// slot, or a standalone memory operation. Branch pairs are terminal control-flow blocks.
struct CodeRange {
	u32 guestAddress = 0;
	u32 guestSize = 0;
};

struct NativeBlockRecord {
	u32 guestAddress = 0;
	u32 guestSize = 0;
	int downcountAmount = 0;
	std::vector<u32> instructions;
};

// Scans a loaded PSP code range with PPSSPP's existing function analyzer when no
// function entries are known yet, then copies the discovered function metadata.
// This exports analysis metadata only; it does not translate or execute native code.
bool AnalyzeCodeRange(u32 startAddress, u32 size, FunctionInventory *inventory, std::string *error = nullptr);

// Creates an editable C++ inventory source file for an AOT project. The resulting
// file records guest function boundaries and provenance, not host-native instructions.
std::string GenerateEditableInventorySource(const FunctionInventory &inventory, const ModuleIdentity &identity);

// Computes the Allegrex J/JAL target using the high address bits of PC+4.
u32 ComputeDirectJumpTarget(u32 branchPC, u32 instruction);

// Fingerprints guest code ranges using canonical PSP little-endian instruction bytes.
// Module hashes cover exactly the native entries, so they can be revalidated at import time.
bool ComputeExecutableHashForRanges(const std::vector<CodeRange> &ranges, std::string *hash, std::string *error = nullptr);
bool ComputeExecutableHash(const FunctionInventory &inventory, std::string *hash, std::string *error = nullptr);
bool ComputeExecutableHash(const std::vector<NativeBlockRecord> &blocks, std::string *hash, std::string *error = nullptr);

// Translates supported integer sequences into dispatcher-visible native blocks. Basic RAM
// accesses split the sequence into standalone entries; simple branches are paired with a safe
// delay-slot instruction. Unsupported control flow remains on the ordinary JIT path.
bool TranslateStraightLinePrefixes(const FunctionInventory &inventory, std::vector<NativeBlockRecord> *blocks, std::string *error = nullptr);

// Emits an editable C++ shared-module source file with actual native entry functions and the
// PPSSPP AOT ABI descriptor. It must be compiled for the same host architecture as PPSSPP.
std::string GenerateEditableNativeModuleSource(const std::vector<NativeBlockRecord> &blocks, const ModuleIdentity &identity);


}  // namespace MIPSComp::AOT
