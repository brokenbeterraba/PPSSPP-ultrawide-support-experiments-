// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <string>

namespace MIPSComp::AOT {

// Bump this whenever the emitted native translation semantics or ABI contract changes.
constexpr char CURRENT_TRANSLATOR_VERSION[] = "allegrex-offline-straightline-v20-safe-memory-fallback";

// AOT output is host-native. An artifact built for one host architecture must never be
// loaded on another, even when both builds originate from the same editable game project.
enum class HostArchitecture {
	Unknown,
	ARM32,
	ARM64,
	X86,
	X86_64,
	RiscV64,
	LoongArch64,
};

struct ModuleIdentity {
	static constexpr unsigned int CURRENT_ABI_VERSION = 2;

	unsigned int abiVersion = CURRENT_ABI_VERSION;
	HostArchitecture architecture = HostArchitecture::Unknown;
	std::string gameID;
	std::string executableHash;
	std::string translatorVersion;
	std::string projectRevision;
};

// Describes the current PPSSPP host process, not the emulated PSP CPU.
HostArchitecture GetHostArchitecture();
const char *HostArchitectureName(HostArchitecture architecture);

// Identity completeness requires the executable hash. Host compatibility permits an
// import request without the hash because the loader derives and verifies it from live PSP code.
bool IsIdentityComplete(const ModuleIdentity &identity);
bool IsCompatibleWithHost(const ModuleIdentity &identity);

}  // namespace MIPSComp::AOT
