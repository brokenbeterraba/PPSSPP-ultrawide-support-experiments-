// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <string>
#include <vector>

#include "Common/CommonTypes.h"

namespace MIPSComp::AOT {

// Lightweight guest code range metadata shared by runtime verifier and offline builder.
struct CodeRange {
	u32 guestAddress = 0;
	u32 guestSize = 0;
};

// Runtime-only verifier: hashes exact PSP instruction bytes for already-built native entries.
// Kept separate from offline decoding, analysis, and source generation.
bool ComputeExecutableHashForRanges(const std::vector<CodeRange> &ranges,
	std::string *hash, std::string *error = nullptr);

}  // namespace MIPSComp::AOT
