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
	bool hasSymbol = false;
	bool usesVFPU = false;
	bool isStraightLeaf = false;
	std::string name;
};

struct FunctionInventory {
	u32 rangeStart = 0;
	u32 rangeEnd = 0;
	std::vector<FunctionRecord> functions;
};

// A native Allegrex block is a supported straight-line integer sequence or a supported branch
// paired with its safe delay slot. Guest memory instructions are deliberately left to the JIT.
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

// Exports loaded PSP function facts and conservative AOT coverage as a versioned JSON project.
// Unknown symbols, data objects, calls and imports/exports remain explicitly unidentified.
std::string GenerateSemanticProjectJSON(const FunctionInventory &inventory, const std::vector<NativeBlockRecord> &nativeBlocks, const ModuleIdentity &identity, std::string *error = nullptr);

// Computes the Allegrex J/JAL target using the high address bits of PC+4.
u32 ComputeDirectJumpTarget(u32 branchPC, u32 instruction);

// Fingerprints guest code ranges using canonical PSP little-endian instruction bytes.
// Module hashes cover exactly the native entries, so they can be revalidated at import time.
bool ComputeExecutableHashForRanges(const std::vector<CodeRange> &ranges, std::string *hash, std::string *error = nullptr);
bool ComputeExecutableHash(const FunctionInventory &inventory, std::string *hash, std::string *error = nullptr);
bool ComputeExecutableHash(const std::vector<NativeBlockRecord> &blocks, std::string *hash, std::string *error = nullptr);

// Explicit developer/offline translation step. This must never be called by the gameplay
// dispatcher; guest memory instructions, unsupported control flow, and unsafe delay slots
// remain on the ordinary PPSSPP CPU path.
bool TranslateStraightLinePrefixes(const FunctionInventory &inventory, std::vector<NativeBlockRecord> *blocks, std::string *error = nullptr);

// Emits C++ source for an offline host-toolchain build of a native shared module. The
// generated source is not compiled or interpreted by PPSSPP during gameplay.
std::string GenerateEditableNativeModuleSource(const std::vector<NativeBlockRecord> &blocks, const ModuleIdentity &identity);


}  // namespace MIPSComp::AOT
