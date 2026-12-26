// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "Core/MIPS/AOT/AOTTranslator.h"

namespace MIPSComp::AOT {

struct ELFImageInfo {
	u32 entryPoint = 0;
	u32 elfFlags = 0;
	bool relocatable = false;
};

// Extracts executable PT_LOAD segments from an already decrypted PSP ELF32 file.
// This is file-backed only: it does not initialize or write PPSSPP's emulated memory.
bool ExtractELFCodeImage(const void *data, std::size_t size, std::vector<CodeImageSegment> *image,
	ELFImageInfo *info, std::string *error = nullptr);

}  // namespace MIPSComp::AOT
