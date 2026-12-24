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

// Scans a loaded PSP code range with PPSSPP's existing function analyzer when no
// function entries are known yet, then copies the discovered function metadata.
// This exports analysis metadata only; it does not translate or execute native code.
bool AnalyzeCodeRange(u32 startAddress, u32 size, FunctionInventory *inventory, std::string *error = nullptr);

// Creates an editable C++ inventory source file for an AOT project. The resulting
// file records guest function boundaries and provenance, not host-native instructions.
std::string GenerateEditableInventorySource(const FunctionInventory &inventory, const ModuleIdentity &identity);

}  // namespace MIPSComp::AOT
