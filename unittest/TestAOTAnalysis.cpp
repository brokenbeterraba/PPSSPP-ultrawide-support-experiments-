// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#include "ppsspp_config.h"

#include <cstdio>
#include <string>
#if PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(MAC)
#include <dlfcn.h>
#endif

#include "Core/MIPS/MIPS.h"
#include "Core/MIPS/Interpreter.h"
#include "Core/MIPS/JitCommon/JitCommon.h"
#include "Core/Core.h"
#include "Core/System.h"
#include "Core/MemMap.h"

#include "Core/MIPS/AOT/AOTAnalysis.h"
#include <vector>
#include "Core/MIPS/AOT/AOTNativeModule.h"
#include "unittest/UnitTest.h"

bool TestAOTInventorySource() {
	using namespace MIPSComp::AOT;

	ModuleIdentity identity;
	identity.abiVersion = ModuleIdentity::CURRENT_ABI_VERSION;
	identity.architecture = HostArchitecture::ARM64;
	identity.gameID = "ULUS12345";
	identity.executableHash = "2dd400eec4e49a31efcf74fc832c77418ef04772ebca0da3475117761fde641e";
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

	std::vector<NativeBlockRecord> nativeBlocks;
	NativeBlockRecord block;
	block.guestAddress = 0x08804000;
	block.guestSize = 20;
	block.downcountAmount = 5;
	block.instructions = { 0x24020001u, 0x24430002u, 0x2864FFFFu, 0x00052903u, 0x00653007u };  // ADDIU, ADDIU, SLTI, SRA, SRAV.
	nativeBlocks.push_back(block);
	identity.architecture = GetHostArchitecture();
	identity.executableHash = "2dd400eec4e49a31efcf74fc832c77418ef04772ebca0da3475117761fde641e";
	const std::string nativeSource = GenerateEditableNativeModuleSource(nativeBlocks, identity);
	EXPECT_TRUE(!nativeSource.empty());
	EXPECT_TRUE(nativeSource.find("AotBlock_8804000") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->downcount -= 5") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotArithmeticShiftRight(b4, a4)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("NativeEntryResult::CompletedBlock") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("ppsspp_aot_get_module_v1") != std::string::npos);
	EXPECT_TRUE(nativeSource.find(std::to_string(static_cast<uint32_t>(identity.architecture)) + "u,") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->r[2] = a0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->r[3] = a1") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("0x80000000u") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("imm2") != std::string::npos);

	FILE *generatedModule = std::fopen("aot_generated_module_smoke.cpp", "wb");
	EXPECT_TRUE(generatedModule != nullptr);
	if (!generatedModule) {
		return false;
	}
	const size_t written = std::fwrite(nativeSource.data(), 1, nativeSource.size(), generatedModule);
	const int closeResult = std::fclose(generatedModule);
	EXPECT_TRUE(written == nativeSource.size());
	EXPECT_TRUE(closeResult == 0);

	identity.executableHash.clear();
	EXPECT_FALSE(IsIdentityComplete(identity));
	return true;
}


static MIPSComp::AOT::NativeEntryResult TestAOTNativeEntry(void *) {
	return MIPSComp::AOT::NativeEntryResult::Fallback;
}

bool TestAOTModuleRequestRequiresNativeJit() {
	using namespace MIPSComp::AOT;
	MIPSState mips;
	ModuleIdentity identity;
	identity.architecture = GetHostArchitecture();
	identity.gameID = "ULUS12345";
	identity.executableHash = "0123456789abcdef";
	identity.translatorVersion = "test-translator";
	identity.projectRevision = "test-revision";
	Path unusedPath{ std::string("unused-aot-test.so") };
	std::string error;
	EXPECT_FALSE(mips.RequestAOTModuleLoad(unusedPath, identity, &error));
	EXPECT_TRUE(!error.empty());
	return true;
}

bool TestAOTNativeModuleDescriptor() {
	using namespace MIPSComp::AOT;

	ModuleIdentity expected;
	expected.abiVersion = ModuleIdentity::CURRENT_ABI_VERSION;
	expected.architecture = GetHostArchitecture();
	expected.gameID = "ULUS12345";
	expected.executableHash = "0123456789abcdef";
	expected.translatorVersion = "test-translator";
	expected.projectRevision = "test-revision";

	const NativeFunctionEntryV1 entries[] = {
		{ 0x08804000, 0x10, &TestAOTNativeEntry },
		{ 0x08804100, 0x20, &TestAOTNativeEntry },
	};
	NativeModuleDescriptorV1 descriptor{};
	descriptor.structSize = sizeof(descriptor);
	descriptor.abiVersion = expected.abiVersion;
	descriptor.architecture = static_cast<uint32_t>(expected.architecture);
	descriptor.gameID = expected.gameID.c_str();
	descriptor.executableHash = expected.executableHash.c_str();
	descriptor.translatorVersion = expected.translatorVersion.c_str();
	descriptor.projectRevision = expected.projectRevision.c_str();
	descriptor.entries = entries;
	descriptor.entryCount = sizeof(entries) / sizeof(entries[0]);

	std::string error;
	ModuleIdentity importRequest = expected;
	importRequest.executableHash.clear();
	EXPECT_FALSE(IsIdentityComplete(importRequest));
	EXPECT_TRUE(IsCompatibleWithHost(importRequest));
	EXPECT_TRUE(NativeModuleOverlapsCodeRange(&descriptor, 0x08804008, 4));
	EXPECT_TRUE(NativeModuleOverlapsCodeRange(&descriptor, 0x08804110, 4));
	EXPECT_FALSE(NativeModuleOverlapsCodeRange(&descriptor, 0x08804010, 0xF0));
	EXPECT_FALSE(NativeModuleOverlapsCodeRange(&descriptor, 0x08805000, 0));
	EXPECT_TRUE(ValidateNativeModuleDescriptor(&descriptor, expected, &error));
	EXPECT_TRUE(error.empty());

	ModuleIdentity wrongHash = expected;
	wrongHash.executableHash = "different-hash";
	EXPECT_FALSE(ValidateNativeModuleDescriptor(&descriptor, wrongHash, &error));
	EXPECT_TRUE(!error.empty());
	descriptor.architecture = static_cast<uint32_t>(HostArchitecture::Unknown);
	EXPECT_FALSE(ValidateNativeModuleDescriptor(&descriptor, expected, &error));

	descriptor.architecture = static_cast<uint32_t>(expected.architecture);
	const NativeFunctionEntryV1 unsorted[] = {
		{ 0x08804100, 0x20, &TestAOTNativeEntry },
		{ 0x08804000, 0x10, &TestAOTNativeEntry },
	};
	descriptor.entries = unsorted;
	EXPECT_FALSE(ValidateNativeModuleDescriptor(&descriptor, expected, &error));

	descriptor.entries = entries;
	const NativeFunctionEntryV1 invalid[] = {
		{ 0x08804001, 0x10, &TestAOTNativeEntry },
	};
	descriptor.entries = invalid;
	descriptor.entryCount = 1;
	EXPECT_FALSE(ValidateNativeModuleDescriptor(&descriptor, expected, &error));
	return true;
}

bool TestAOTGeneratedNativeModuleExecution() {
#if PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(MAC)
	using namespace MIPSComp::AOT;
	const Path modulePath{ std::string("./build/libaot_generated_module_smoke.so") };
	ModuleIdentity expected;
	expected.architecture = GetHostArchitecture();
	expected.gameID = "ULUS12345";
	expected.executableHash = "2dd400eec4e49a31efcf74fc832c77418ef04772ebca0da3475117761fde641e";
	expected.translatorVersion = "test-translator";
	expected.projectRevision = "test-revision";

	// Recreate the guest memory containing the exact instructions translated into the .so.
	EXPECT_FALSE(Memory::IsActive());
	if (Memory::IsActive()) return false;
	Memory::g_MemorySize = Memory::RAM_NORMAL_SIZE;
	const bool memoryReady = Memory::Init(Memory::MemMapSetupFlags::Default);
	EXPECT_TRUE(memoryReady);
	if (!memoryReady) return false;
	const u32 codeAddress = 0x08804000u;
	const u32 code[] = { 0x24020001u, 0x24430002u, 0x2864FFFFu, 0x00052903u, 0x00653007u };
	for (u32 i = 0; i < ARRAY_SIZE(code); ++i) {
		Memory::WriteUnchecked_U32(code[i], codeAddress + i * 4);
	}

	const CPUCore oldCPUCore = PSP_CoreParameter().cpuCore;
	MIPSState *oldCurrentMIPS = currentMIPS;
	const CoreState oldCoreState = coreState;
	PSP_CoreParameter().cpuCore = CPUCore::JIT;
	coreState = CORE_RUNNING_CPU;

	bool success = true;
	{
		MIPSState mips;
		currentMIPS = &mips;
		mips.Init();
		EXPECT_TRUE(mips.jit != nullptr);
		if (!mips.jit) {
			success = false;
		} else {
			std::string error;
			const bool loaded = mips.LoadAOTModule(modulePath, expected, &error);
			if (!loaded) {
				printf("AOT module load failed: %s\n", error.c_str());
				success = false;
			} else {
				EXPECT_TRUE(mips.FindAOTFunction(codeAddress) != nullptr);
				const u32 aotHookValue = mips.jit->GetBlockShadowHookValue();
				EXPECT_TRUE(Memory::ReadBlockShadow(codeAddress) == aotHookValue);
				mips.pc = codeAddress;
				mips.downcount = 100;
				mips.inDelaySlot = false;
				mips.r[5] = 0x80000000u;

				// Exercise the CPU-dispatch callback reached by the native JIT's block-shadow hook.
				// The main CPU normally enters via RunLoopUntil(), whose CoreTiming scheduler is
				// initialized by the running Core. Call JitAt directly here to isolate the callback
				// and verify native-module execution without an incomplete CoreTiming loop.
				MIPSComp::JitAt(&mips);

				MIPSState interpreted;
				interpreted.InitRegisters();
				interpreted.pc = codeAddress;
				interpreted.r[5] = 0x80000000u;
				MIPSInt::Int_IType(&interpreted, MIPSOpcode(code[0]));
				MIPSInt::Int_IType(&interpreted, MIPSOpcode(code[1]));
				MIPSInt::Int_IType(&interpreted, MIPSOpcode(code[2]));
				MIPSInt::Int_ShiftType(&interpreted, MIPSOpcode(code[3]));
				MIPSInt::Int_ShiftType(&interpreted, MIPSOpcode(code[4]));

				EXPECT_TRUE(mips.r[0] == 0);
				for (int i = 0; i <= 6; ++i) {
					EXPECT_TRUE(mips.r[i] == interpreted.r[i]);
				}
				EXPECT_TRUE(mips.r[2] == 1u);
				EXPECT_TRUE(mips.r[3] == 3u);
				EXPECT_TRUE(mips.r[4] == 0u);
				EXPECT_TRUE(mips.r[5] == 0xF8000000u);
				EXPECT_TRUE(mips.r[6] == 0xFF000000u);
				EXPECT_TRUE(mips.pc == interpreted.pc);
				EXPECT_TRUE(mips.pc == codeAddress + sizeof(code));
				EXPECT_TRUE(mips.downcount == 95);

				mips.UnloadAOTModule();
				EXPECT_TRUE(mips.FindAOTFunction(codeAddress) == nullptr);
				EXPECT_TRUE(Memory::ReadBlockShadow(codeAddress) != aotHookValue);
			}
		}
		mips.Shutdown();
	}
	currentMIPS = oldCurrentMIPS;
	PSP_CoreParameter().cpuCore = oldCPUCore;
	coreState = oldCoreState;
	Memory::Shutdown();
	return success;
#else
	return true;
#endif
}