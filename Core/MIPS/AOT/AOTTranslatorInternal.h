// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <cstddef>
#include <sstream>

#include "Common/CommonTypes.h"

namespace MIPSComp::AOT::Internal {

// Shared source-emission primitives used by the offline translator and module source emitter.
// These are build-time helpers, not gameplay runtime APIs.
bool IsGuestMemoryInstruction(u32 op);
bool EmitSimpleAluInstruction(u32 op, std::size_t index, std::ostringstream &out);
bool IsSupportedBranchInstruction(u32 op);
bool EmitBranchAndDelaySlot(u32 branchOp, u32 delayOp, std::size_t index, std::ostringstream &out);

}  // namespace MIPSComp::AOT::Internal
