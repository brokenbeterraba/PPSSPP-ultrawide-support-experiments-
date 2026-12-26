// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#include "ppsspp_config.h"

#include <fstream>
#include <iostream>
#include <memory>
#include <string>

#include "Common/File/Path.h"
#include "Core/Loaders.h"
#include "Core/MIPS/AOT/AOTBuildPipeline.h"
#include "Core/MIPS/AOT/AOTModule.h"

using namespace MIPSComp::AOT;

static bool ParseTargetArchitecture(const std::string &value, HostArchitecture *architecture) {
	if (!architecture) return false;
	if (value == "arm64" || value == "arm64-v8a" || value == "aarch64") {
		*architecture = HostArchitecture::ARM64;
	} else if (value == "arm32" || value == "armeabi-v7a") {
		*architecture = HostArchitecture::ARM32;
	} else if (value == "x86") {
		*architecture = HostArchitecture::X86;
	} else if (value == "x86_64" || value == "x86-64") {
		*architecture = HostArchitecture::X86_64;
	} else if (value == "riscv64") {
		*architecture = HostArchitecture::RiscV64;
	} else if (value == "loongarch64") {
		*architecture = HostArchitecture::LoongArch64;
	} else {
		*architecture = HostArchitecture::Unknown;
		return false;
	}
	return true;
}

static void PrintUsage(const char *program) {
	std::cerr
		<< "PPSSPP offline AOT source builder\n"
		<< "Usage: " << program << " <input.elf|prx|pbp> <game-id> <target-arch> <ppsspp-git-version> <output.cpp>\n"
		<< "Architectures: arm64-v8a, armeabi-v7a, x86, x86_64, riscv64, loongarch64\n"
		<< "The output is C++ source. Compile it separately with the matching platform toolchain.\n";
}

int main(int argc, char **argv) {
	if (argc != 6) {
		PrintUsage(argv[0]);
		return 2;
	}

	HostArchitecture architecture = HostArchitecture::Unknown;
	if (!ParseTargetArchitecture(argv[3], &architecture)) {
		std::cerr << "Unsupported target architecture: " << argv[3] << '\n';
		PrintUsage(argv[0]);
		return 2;
	}

	ModuleIdentity identity;
	identity.architecture = architecture;
	identity.gameID = argv[2];
	identity.translatorVersion = CURRENT_TRANSLATOR_VERSION;
	identity.projectRevision = argv[4];
	if (identity.projectRevision.rfind("editable-aot-project-v1:", 0) != 0) {
		identity.projectRevision = "editable-aot-project-v1:" + identity.projectRevision;
	}

	std::unique_ptr<FileLoader> input(ConstructFileLoader(Path(argv[1])));
	if (!input || !input->Exists() || input->IsDirectory()) {
		std::cerr << "Could not open executable input: " << argv[1] << '\n';
		return 3;
	}

	std::string moduleSource;
	std::string executableHash;
	FunctionInventory inventory;
	std::string error;
	if (!BuildPSPExecutableNativeModuleSource(input.get(), identity, &moduleSource, &inventory,
		&executableHash, &error)) {
		std::cerr << "AOT source generation failed: " << error << '\n';
		return 4;
	}

	std::ofstream output(argv[5], std::ios::binary | std::ios::out | std::ios::trunc);
	if (!output) {
		std::cerr << "Could not create output source file: " << argv[5] << '\n';
		return 5;
	}
	output.write(moduleSource.data(), static_cast<std::streamsize>(moduleSource.size()));
	output.close();
	if (!output) {
		std::cerr << "Failed while writing generated source file: " << argv[5] << '\n';
		return 6;
	}

	std::cout << "Generated offline AOT C++ source: " << argv[5] << '\n'
		<< "Game ID: " << identity.gameID << '\n'
		<< "Target: " << HostArchitectureName(identity.architecture) << '\n'
		<< "Translated functions: " << inventory.functions.size() << '\n'
		<< "Executable entry hash: " << executableHash << '\n'
		<< "Source bytes: " << moduleSource.size() << '\n'
		<< "Next step: compile this source for the selected target with the matching PPSSPP ABI/toolchain.\n";
	return 0;
}
