// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#include <string>

#include "Core/MIPS/AOT/AOTAnalysis.h"
#include "unittest/UnitTest.h"

bool TestAOTInventorySource() {
	using namespace MIPSComp::AOT;

	ModuleIdentity identity;
	identity.abiVersion = ModuleIdentity::CURRENT_ABI_VERSION;
	identity.architecture = HostArchitecture::ARM64;
	identity.gameID = "ULUS12345";
	identity.executableHash = "0123456789abcdef";
	identity.translatorVersion = "test-translator";
	identity.projectRevision = "test-revision";
	EXPECT_TRUE(IsIdentityComplete(identity));
	EXPECT_TRUE(IsCompatibleWithHost(identity) == (GetHostArchitecture() == HostArchitecture::ARM64));

	FunctionInventory inventory;
	inventory.rangeStart = 0x08804000;
	inventory.rangeEnd = 0x08804010;
	FunctionRecord function;
	function.guestAddress = 0x08804000;
	function.size = 0x10;
	function.ppssppHash = 0x123456789ABCDEF0ULL;
	function.hasHash = true;
	function.usesVFPU = true;
	function.isStraightLeaf = false;
	function.name = "quoted\\\"name\n\x01";
	inventory.functions.push_back(function);

	const std::string source = GenerateEditableInventorySource(inventory, identity);
	EXPECT_TRUE(source.find("kAotAbiVersion = 1") != std::string::npos);
	EXPECT_TRUE(source.find("kGameId[] = \"ULUS12345\"") != std::string::npos);
	EXPECT_TRUE(source.find("0x8804000u") != std::string::npos);
	EXPECT_TRUE(source.find("0x123456789ABCDEF0ULL") != std::string::npos);
	EXPECT_TRUE(source.find("EDITABLE METADATA ONLY") != std::string::npos);
	EXPECT_TRUE(source.find("quoted") != std::string::npos);
	EXPECT_TRUE(source.find("\\\\") != std::string::npos);
	EXPECT_TRUE(source.find("\\001") != std::string::npos);

	identity.executableHash.clear();
	EXPECT_FALSE(IsIdentityComplete(identity));
	return true;
}
