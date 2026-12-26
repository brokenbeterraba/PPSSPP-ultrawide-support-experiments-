// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <cstddef>
#include <string>

#include "Core/MIPS/AOT/AOTAnalysis.h"

namespace MIPSComp::AOT {

// Runs the file-backed ELF -> symbol inventory -> Allegrex translation -> source fingerprint
// -> native module source pipeline. This is an explicit offline/developer operation only.
// It does not load the game, access live PSP memory, compile a shared library, or run in gameplay.
bool BuildELFNativeModuleSource(const void *elfData, std::size_t elfSize,
	ModuleIdentity targetIdentity, std::string *nativeModuleSource,
	FunctionInventory *inventory = nullptr, std::string *executableHash = nullptr,
	std::string *error = nullptr);

}  // namespace MIPSComp::AOT
