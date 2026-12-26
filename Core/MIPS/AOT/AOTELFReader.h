// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "Core/MIPS/AOT/AOTTranslator.h"

class FileLoader;

namespace MIPSComp::AOT {

// Reads a raw ELF file or extracts/decrypts the EBOOT executable subfile from a PBP,
// then returns the decrypted ELF bytes. A caller-owned FileLoader remains owned by its caller.
bool ReadPSPExecutableELF(FileLoader *fileLoader, std::vector<u8> *elfBytes,
	std::string *error = nullptr);

struct ELFImageInfo {
	u32 entryPoint = 0;
	u32 elfFlags = 0;
	bool relocatable = false;
};

// Extracts executable PT_LOAD segments from an already decrypted PSP ELF32 file.
// This is file-backed only: it does not initialize or write PPSSPP's emulated memory.
bool ExtractELFCodeImage(const void *data, std::size_t size, std::vector<CodeImageSegment> *image,
	ELFImageInfo *info, std::string *error = nullptr);

// Builds a conservative function inventory from bounded STT_FUNC records in executable
// ELF sections. Symbols whose complete range is not present in the supplied code image are
// ignored; stripped files are rejected rather than guessed into native code.
bool ExtractELFFunctionInventory(const void *data, std::size_t size,
	const std::vector<CodeImageSegment> &image, FunctionInventory *inventory,
	std::string *error = nullptr);

}  // namespace MIPSComp::AOT
