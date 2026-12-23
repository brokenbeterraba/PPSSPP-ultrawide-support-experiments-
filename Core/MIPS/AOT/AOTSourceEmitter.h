// Copyright (c) 2026 PPSSPP Project contributors.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

#pragma once

#include <string>
#include <vector>

#include "Core/MIPS/IR/IRInst.h"

class MIPSState;

namespace MIPSComp {

// Converts a single PPSSPP IR block into editable C++ that executes directly
// against MIPSState. Unsupported IR ops reject the entire block; the caller
// must keep it on the regular PPSSPP JIT path.
struct AOTSourceEmitResult {
	bool supported = false;
	u32 nativeInstructionCount = 0;
	u32 guestCycles = 0;
	u32 guestBytes = 0;
	std::string source;
	std::string reason;
};

AOTSourceEmitResult EmitAOTBlockSource(u32 guestAddress, u32 variantIndex, const std::vector<IRInst> &instructions);

// Compiles the currently loaded PSP memory block through the official IRFrontend,
// then emits an editable native C++ implementation for the supported IR subset.
// Call on the emulation thread while the guest memory image is stable.
AOTSourceEmitResult EmitAOTBlockSourceFromMemory(MIPSState *mips, u32 guestAddress, u32 variantIndex);

}  // namespace MIPSComp
