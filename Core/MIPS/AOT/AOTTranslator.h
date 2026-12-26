// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <vector>

#include "Core/MIPS/AOT/AOTAnalysis.h"

namespace MIPSComp::AOT {

// One immutable executable segment supplied by an offline reader. Words are stored as
// canonical Allegrex 32-bit instruction values, with their original guest virtual address.
struct CodeImageSegment {
	u32 guestAddress = 0;
	std::vector<u32> instructions;
};

// Translate from caller-owned executable data. This function does not access PPSSPP's
// live PSP memory map and is the intended input boundary for a standalone offline builder.
bool TranslateCodeImage(const FunctionInventory &inventory, const std::vector<CodeImageSegment> &image,
	std::vector<NativeBlockRecord> *blocks, std::string *error = nullptr);

// Computes the same canonical source-range SHA-256 used by the runtime module loader,
// but reads the supplied offline executable image instead of PPSSPP's live PSP memory.
bool ComputeExecutableHashForImage(const std::vector<CodeRange> &ranges,
	const std::vector<CodeImageSegment> &image, std::string *hash, std::string *error = nullptr);

}  // namespace MIPSComp::AOT
