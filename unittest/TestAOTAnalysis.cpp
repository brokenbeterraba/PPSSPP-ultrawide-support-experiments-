// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#include "ppsspp_config.h"

#include <cstdio>
#include <algorithm>
#include <cstring>
#include <string>
#if PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(MAC)
#include <dlfcn.h>
#endif

#include "Core/Config.h"
#include "Core/MIPS/MIPS.h"
#include "Core/MIPS/Interpreter.h"
#include "Core/MIPS/MIPSTables.h"
#include "Core/MIPS/MIPSCodeUtils.h"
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
	EXPECT_TRUE(source.find("kAotAbiVersion = 2") != std::string::npos);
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
	block.instructions = {
		0x24020001u, 0x24430002u, 0x2864FFFFu, 0x00052903u, 0x00653007u,  // ADDIU, ADDIU, SLTI, SRA, SRAV.
		0x01090018u, 0x00005012u, 0x00005810u,  // MULT, MFLO, MFHI.
		0x0109001Au, 0x00006012u, 0x00006810u,  // DIV, MFLO, MFHI.
		0x01CF001Bu, 0x00008012u, 0x00008810u,  // DIVU, MFLO, MFHI.
		0x0112001Au, 0x0000A012u, 0x0000A810u,  // DIV by zero, MFLO, MFHI.
		0x02D7001Au, 0x0000C012u, 0x0000C810u,  // signed DIV overflow, MFLO, MFHI.
		0x035B0019u, 0x0000E012u, 0x0000E810u,  // MULTU, MFLO, MFHI.
		0x01000011u, 0x01200013u, 0x0000F010u, 0x0000F812u,  // MTHI, MTLO, MFHI, MFLO.
		0x0352001Bu, 0x00003812u, 0x00009810u,  // DIVU by zero, MFLO, MFHI.
		0x0109001Cu, 0x01CF001Du, 0x02D7002Eu, 0x035B002Fu,  // MADD, MADDU, MSUB, MSUBU.
		0x02400816u, 0x02E0B017u, 0x0109902Cu, 0x0109B82Du,  // CLZ, CLO, MAX, MIN.
		0x7DD83A00u, 0x7D397A04u,  // EXT, INS.
		0x7C08D0A0u, 0x7C08D8E0u, 0x7C08E420u, 0x7C09ED20u, 0x7C0EF620u,  // WSBH, WSBW, SEB, BITREV, SEH.
		0x00281202u, 0x01281846u,  // ROTR, ROTRV.
		0x441E6000u,  // MFC1 r30, f12.
		0x449F6800u,  // MTC1 r31, f13.
		0x445DF800u,  // CFC1 r29, FCR31.
		0x44C0F800u,  // CTC1 r0, FCR31.
	};
	block.guestSize = static_cast<u32>(block.instructions.size() * 4);
	EXPECT_FALSE(Memory::IsActive());
	if (Memory::IsActive()) return false;
	Memory::g_MemorySize = Memory::RAM_NORMAL_SIZE;
	const bool memoryReady = Memory::Init(Memory::MemMapSetupFlags::Default);
	EXPECT_TRUE(memoryReady);
	if (!memoryReady) return false;
	for (size_t i = 0; i < block.instructions.size(); ++i) {
		const u32 address = block.guestAddress + static_cast<u32>(i * 4);
		Memory::WriteUnchecked_U32(block.instructions[i], address);
		block.downcountAmount += MIPSGetInstructionCycleEstimate(Memory::ReadUnchecked_Instruction(address));
	}
	const u32 memoryFunctionAddresses[] = {
		0x08805000u, 0x08805010u, 0x08805020u, 0x08805030u,
		0x08805040u, 0x08805050u, 0x08805060u, 0x08805070u,
		0x08805080u, 0x08805090u, 0x088050A0u, 0x088050B0u,
		0x088050C0u, 0x088050D0u, 0x088050E0u,
	};
	const u32 memoryInstructions[] = {
		0x8D4B0000u,  // LW r11, 0(r10)
		0xAD4C0008u,  // SW r12, 8(r10)
		0x814D0000u,  // LB r13, 0(r10)
		0x914E0001u,  // LBU r14, 1(r10)
		0x854F0002u,  // LH r15, 2(r10)
		0x95500004u,  // LHU r16, 4(r10)
		0xA151000Cu,  // SB r17, 12(r10)
		0xA552000Eu,  // SH r18, 14(r10)
		0x89530001u,  // LWL r19, 1(r10)
		0x99540002u,  // LWR r20, 2(r10)
		0xA9550001u,  // SWL r21, 1(r10)
		0xB9560002u,  // SWR r22, 2(r10)
		0x8D400000u,  // LW r0, 0(r10): must still perform/validate the memory access.
		0xC54D0018u,  // LWC1 f13, 24(r10).
		0xE54E001Cu,  // SWC1 f14, 28(r10).
	};
	const u32 splitFunctionAddress = 0x08805100u;
	const u32 splitInstructions[] = {
		0x24050007u,  // ADDIU r5, r0, 7
		0x8D460000u,  // LW r6, 0(r10)
		0x24A70001u,  // ADDIU r7, r5, 1
	};
	const u32 branchFunctionAddress = 0x08805300u;
	const u32 branchInstructions[] = {
		0x10220002u,  // BEQ r1, r2, +2 (target at +12).
		0x24030009u,  // Delay slot: ADDIU r3, r0, 9.
		0x24040001u,  // Fallthrough: ADDIU r4, r0, 1.
		0x24050002u,  // Fallthrough: ADDIU r5, r0, 2.
		0x24060003u,  // Branch target: ADDIU r6, r0, 3.
	};
	const u32 fpBranchFunctionAddress = 0x08805400u;
	const u32 fpBranchInstructions[] = {
		0x45000002u,  // BC1F +2 (target at +12).
		0x24030009u,  // Delay slot: ADDIU r3, r0, 9.
		0x24040001u,  // Fallthrough.
		0x24050002u,  // Branch target.
	};
	// Ensure the translator no longer silently stops at the old 64-instruction limit.
	const u32 longFunctionAddress = 0x08807000u;
	const std::vector<u32> longFunctionInstructions(96, 0x24A50001u);  // ADDIU r5, r5, 1.
	FunctionInventory translationInventory;
	FunctionRecord translationFunction;
	translationFunction.guestAddress = block.guestAddress;
	translationFunction.size = block.guestSize;
	translationInventory.functions.push_back(translationFunction);
	for (size_t i = 0; i < ARRAY_SIZE(memoryInstructions); ++i) {
		Memory::WriteUnchecked_U32(memoryInstructions[i], memoryFunctionAddresses[i]);
		FunctionRecord memoryFunction;
		memoryFunction.guestAddress = memoryFunctionAddresses[i];
		memoryFunction.size = 4;
		translationInventory.functions.push_back(memoryFunction);
	}
	for (size_t i = 0; i < ARRAY_SIZE(splitInstructions); ++i) {
		Memory::WriteUnchecked_U32(splitInstructions[i], splitFunctionAddress + static_cast<u32>(i * 4));
	}
	for (size_t i = 0; i < ARRAY_SIZE(branchInstructions); ++i) {
		Memory::WriteUnchecked_U32(branchInstructions[i], branchFunctionAddress + static_cast<u32>(i * 4));
	}
	for (size_t i = 0; i < ARRAY_SIZE(fpBranchInstructions); ++i) {
		Memory::WriteUnchecked_U32(fpBranchInstructions[i], fpBranchFunctionAddress + static_cast<u32>(i * 4));
	}
	for (size_t i = 0; i < longFunctionInstructions.size(); ++i) {
		Memory::WriteUnchecked_U32(longFunctionInstructions[i], longFunctionAddress + static_cast<u32>(i * 4));
	}
	const u32 invalidExtAddress = 0x08805200u;
	const u32 invalidInsAddress = 0x08805210u;
	Memory::WriteUnchecked_U32(0x7C62F840u, invalidExtAddress);  // EXT size crosses bit 31.
	Memory::WriteUnchecked_U32(0x7C621104u, invalidInsAddress);  // INS msb is below lsb.
	FunctionRecord splitFunction;
	splitFunction.guestAddress = splitFunctionAddress;
	splitFunction.size = static_cast<u32>(sizeof(splitInstructions));
	translationInventory.functions.push_back(splitFunction);
	FunctionRecord branchFunction;
	branchFunction.guestAddress = branchFunctionAddress;
	branchFunction.size = static_cast<u32>(sizeof(branchInstructions));
	translationInventory.functions.push_back(branchFunction);
	FunctionRecord fpBranchFunction;
	fpBranchFunction.guestAddress = fpBranchFunctionAddress;
	fpBranchFunction.size = static_cast<u32>(sizeof(fpBranchInstructions));
	translationInventory.functions.push_back(fpBranchFunction);
	FunctionRecord invalidExtFunction;
	invalidExtFunction.guestAddress = invalidExtAddress;
	invalidExtFunction.size = 4;
	translationInventory.functions.push_back(invalidExtFunction);
	FunctionRecord invalidInsFunction;
	invalidInsFunction.guestAddress = invalidInsAddress;
	invalidInsFunction.size = 4;
	translationInventory.functions.push_back(invalidInsFunction);
	FunctionRecord longFunction;
	longFunction.guestAddress = longFunctionAddress;
	longFunction.size = static_cast<u32>(longFunctionInstructions.size() * sizeof(u32));
	translationInventory.functions.push_back(longFunction);
	std::vector<NativeBlockRecord> translatedBlocks;
	std::string translationError;
	const bool translationReady = TranslateStraightLinePrefixes(translationInventory, &translatedBlocks, &translationError);
	EXPECT_TRUE(translationReady);
	EXPECT_TRUE(translatedBlocks.size() == 1 + ARRAY_SIZE(memoryInstructions) + 10);
	if (!translationReady || translatedBlocks.size() != 1 + ARRAY_SIZE(memoryInstructions) + 10) {
		Memory::Shutdown();
		return false;
	}
	EXPECT_TRUE(translatedBlocks[0].instructions == block.instructions);
	EXPECT_TRUE(translatedBlocks[0].downcountAmount == block.downcountAmount);
	for (size_t i = 0; i < ARRAY_SIZE(memoryInstructions); ++i) {
		EXPECT_TRUE(translatedBlocks[i + 1].guestAddress == memoryFunctionAddresses[i]);
		EXPECT_TRUE(translatedBlocks[i + 1].guestSize == 4);
		EXPECT_TRUE(translatedBlocks[i + 1].instructions.size() == 1);
		EXPECT_TRUE(translatedBlocks[i + 1].instructions[0] == memoryInstructions[i]);
	}
	const size_t splitBlockIndex = 1 + ARRAY_SIZE(memoryInstructions);
	const size_t branchBlockIndex = splitBlockIndex + 3;
	EXPECT_TRUE(translatedBlocks[splitBlockIndex].guestAddress == splitFunctionAddress);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex].guestSize == 4);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex].instructions == std::vector<u32>{ splitInstructions[0] });
	EXPECT_TRUE(translatedBlocks[splitBlockIndex + 1].guestAddress == splitFunctionAddress + 4);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex + 1].guestSize == 4);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex + 1].instructions == std::vector<u32>{ splitInstructions[1] });
	EXPECT_TRUE(translatedBlocks[splitBlockIndex + 2].guestAddress == splitFunctionAddress + 8);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex + 2].guestSize == 4);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex + 2].instructions == std::vector<u32>{ splitInstructions[2] });
	EXPECT_TRUE(translatedBlocks[branchBlockIndex].guestAddress == branchFunctionAddress);
	EXPECT_TRUE(translatedBlocks[branchBlockIndex].guestSize == 8);
	EXPECT_TRUE(translatedBlocks[branchBlockIndex].instructions == std::vector<u32>({ branchInstructions[0], branchInstructions[1] }));
	EXPECT_TRUE(translatedBlocks[branchBlockIndex + 1].guestAddress == branchFunctionAddress + 8);
	EXPECT_TRUE(translatedBlocks[branchBlockIndex + 1].guestSize == 4);
	EXPECT_TRUE(translatedBlocks[branchBlockIndex + 1].instructions == std::vector<u32>{ branchInstructions[2] });
	EXPECT_TRUE(translatedBlocks[branchBlockIndex + 2].guestAddress == branchFunctionAddress + 12);
	EXPECT_TRUE(translatedBlocks[branchBlockIndex + 2].guestSize == 8);
	EXPECT_TRUE(translatedBlocks[branchBlockIndex + 2].instructions == std::vector<u32>({ branchInstructions[3], branchInstructions[4] }));
	const size_t fpBranchBlockIndex = branchBlockIndex + 3;
	EXPECT_TRUE(translatedBlocks[fpBranchBlockIndex].guestAddress == fpBranchFunctionAddress);
	EXPECT_TRUE(translatedBlocks[fpBranchBlockIndex].guestSize == 8);
	EXPECT_TRUE(translatedBlocks[fpBranchBlockIndex].instructions == std::vector<u32>({ fpBranchInstructions[0], fpBranchInstructions[1] }));
	EXPECT_TRUE(translatedBlocks[fpBranchBlockIndex + 1].guestAddress == fpBranchFunctionAddress + 8);
	EXPECT_TRUE(translatedBlocks[fpBranchBlockIndex + 1].instructions == std::vector<u32>{ fpBranchInstructions[2] });
	EXPECT_TRUE(translatedBlocks[fpBranchBlockIndex + 2].guestAddress == fpBranchFunctionAddress + 12);
	EXPECT_TRUE(translatedBlocks[fpBranchBlockIndex + 2].instructions == std::vector<u32>{ fpBranchInstructions[3] });
	EXPECT_TRUE(std::none_of(translatedBlocks.begin(), translatedBlocks.end(), [&](const NativeBlockRecord &entry) { return entry.guestAddress == invalidExtAddress; }));
	EXPECT_TRUE(std::none_of(translatedBlocks.begin(), translatedBlocks.end(), [&](const NativeBlockRecord &entry) { return entry.guestAddress == invalidInsAddress; }));
	const auto longFunctionBlock = std::find_if(translatedBlocks.begin(), translatedBlocks.end(), [&](const NativeBlockRecord &entry) {
		return entry.guestAddress == longFunctionAddress;
	});
	EXPECT_TRUE(longFunctionBlock != translatedBlocks.end());
	if (longFunctionBlock != translatedBlocks.end()) {
		EXPECT_TRUE(longFunctionBlock->instructions.size() == longFunctionInstructions.size());
		EXPECT_TRUE(longFunctionBlock->guestSize == longFunctionInstructions.size() * sizeof(u32));
	}
	nativeBlocks = translatedBlocks;
	std::string executableHash;
	std::string hashError;
	const bool hashReady = ComputeExecutableHash(translatedBlocks, &executableHash, &hashError);
	EXPECT_TRUE(hashReady);
	if (!hashReady) {
		Memory::Shutdown();
		return false;
	}
	// Generate the shared module from the translator's actual output, not a hand-built block.
	identity.architecture = GetHostArchitecture();
	identity.executableHash = executableHash;
	const std::string nativeSource = GenerateEditableNativeModuleSource(nativeBlocks, identity);
	// This exact instruction is INS r25, r9, 8..15 (opcode 0x7D397A04).
	const std::string expectedIns = "mips->r[25] = (b39 & ~0xFF00u) | ((mips->r[9] & 0xFFu) << 8u);";
	EXPECT_TRUE(nativeSource.find(expectedIns) != std::string::npos);
	Memory::Shutdown();
	EXPECT_TRUE(!nativeSource.empty());

	// J/JAL targets use the upper bits of PC+4, including a 256 MiB boundary crossing.
	NativeBlockRecord jumpBlock;
	jumpBlock.guestAddress = 0x0FFFFFFCu;
	jumpBlock.guestSize = 8;
	jumpBlock.downcountAmount = 2;
	jumpBlock.instructions = { 0x08000000u, 0x00000000u };  // J 0; NOP delay slot.
	const std::string jumpSource = GenerateEditableNativeModuleSource({ jumpBlock }, identity);
	EXPECT_TRUE(jumpSource.find("((branchPC0 + 4u) & 0xF0000000u)") != std::string::npos);
	EXPECT_TRUE(jumpSource.find("0x0u << 2") != std::string::npos);
	EXPECT_TRUE(ComputeDirectJumpTarget(0x0FFFFFFCu, 0x08000000u) == 0x10000000u);
	EXPECT_TRUE(ComputeDirectJumpTarget(0x8FFFFFFCu, 0x08000000u) == 0x90000000u);

	EXPECT_TRUE(nativeSource.find("AotBlock_8804000") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->downcount -= " + std::to_string(block.downcountAmount)) != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotArithmeticShiftRight(b4, a4)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("NativeEntryResult::CompletedBlock") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("ppsspp_aot_get_module_v1") != std::string::npos);
	EXPECT_TRUE(nativeSource.find(std::to_string(static_cast<uint32_t>(identity.architecture)) + "u,") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->r[2] = a0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->r[3] = a1") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("0x80000000u") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("imm2") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("productBits5") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("divisor8 == 0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->lo = a11 / b11") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("productBits20") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->lo = a27 <= 0xFFFFu ? 0xFFFFu : 0xFFFFFFFFu") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("accumulatorBits30") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("productBits31") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("resultBits33") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotCountLeadingZeros(a34)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotCountLeadingZeros(~a35)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotReverseBits32(b43)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("b45 >> 8u") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("((32u - (a46 & 31u)) & 31u)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("0xFFu") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("destinationMask") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("a36 ^ 0x80000000u") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805000") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805080") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805090") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_88050A0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_88050B0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_88050C0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_88050D0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_88050E0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->fi[13] = memoryValue0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->fi[14]") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805100") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805104") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805108") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805300") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805308") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_880530C") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("branchTaken0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->pc = branchPC0 + 4u;") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU32(opaque, branchTarget0, &branchTargetProbe0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU32(opaque, address0, &memoryValue0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU8(opaque, address0, &memoryValue0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU16(opaque, address0, &memoryValue0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->writeU8(opaque, address0, b0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->writeU16(opaque, address0, b0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->writeU32(opaque, address0, b0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mergedValue0 = (b0 <<") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->writeU32(opaque, alignedAddress0, mergedValue0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("alignedAddress0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("0x00FFFFFFu >>") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("0xFFFFFF00u <<") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mergeAddressProbe0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("return NativeEntryResult::Fallback") != std::string::npos);

	// Merge loads must read only; merge stores must emit a single validated write.
	for (u32 memoryOp : { 0x88000000u, 0x98000000u, 0xA8000000u, 0xB8000000u }) {
		NativeBlockRecord mergeBlock;
		mergeBlock.guestAddress = 0x08806000u;
		mergeBlock.guestSize = 4;
		mergeBlock.downcountAmount = 1;
		mergeBlock.instructions = { memoryOp };
		const std::string mergeSource = GenerateEditableNativeModuleSource({ mergeBlock }, identity);
		EXPECT_TRUE(!mergeSource.empty());
		const bool mergeLoad = (memoryOp >> 26) == 34 || (memoryOp >> 26) == 38;
		EXPECT_TRUE(mergeSource.find("runtime->readU32(opaque, alignedAddress0") != std::string::npos);
		EXPECT_TRUE((mergeSource.find("runtime->writeU32(opaque, alignedAddress0") == std::string::npos) == mergeLoad);
		EXPECT_TRUE((mergeSource.find("mergedValue0") != std::string::npos) == !mergeLoad);
	}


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


static MIPSComp::AOT::NativeEntryResult TestAOTNativeEntry(void *, const MIPSComp::AOT::NativeRuntimeAPIv1 *) {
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

	const NativeFunctionEntryV1 overlapping[] = {
		{ 0x08804000, 0x20, &TestAOTNativeEntry },
		{ 0x08804010, 0x10, &TestAOTNativeEntry },
	};
	descriptor.entries = overlapping;
	descriptor.entryCount = sizeof(overlapping) / sizeof(overlapping[0]);
	EXPECT_FALSE(ValidateNativeModuleDescriptor(&descriptor, expected, &error));

	descriptor.entries = entries;
	descriptor.entryCount = sizeof(entries) / sizeof(entries[0]);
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
	expected.executableHash.clear();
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
	const u32 code[] = {
		0x24020001u, 0x24430002u, 0x2864FFFFu, 0x00052903u, 0x00653007u,
		0x01090018u, 0x00005012u, 0x00005810u,
		0x0109001Au, 0x00006012u, 0x00006810u,
		0x01CF001Bu, 0x00008012u, 0x00008810u,
		0x0112001Au, 0x0000A012u, 0x0000A810u,
		0x02D7001Au, 0x0000C012u, 0x0000C810u,
		0x035B0019u, 0x0000E012u, 0x0000E810u,
		0x01000011u, 0x01200013u, 0x0000F010u, 0x0000F812u,
		0x0352001Bu, 0x00003812u, 0x00009810u,
		0x0109001Cu, 0x01CF001Du, 0x02D7002Eu, 0x035B002Fu,
		0x02400816u, 0x02E0B017u, 0x0109902Cu, 0x0109B82Du,
		0x7DD83A00u, 0x7D397A04u,
		0x7C08D0A0u, 0x7C08D8E0u, 0x7C08E420u, 0x7C09ED20u, 0x7C0EF620u,
		0x00281202u, 0x01281846u,
		0x441E6000u, 0x449F6800u, 0x445DF800u, 0x44C0F800u,
	};
	int totalCycles = 0;
	for (u32 i = 0; i < ARRAY_SIZE(code); ++i) {
		const u32 address = codeAddress + i * 4;
		Memory::WriteUnchecked_U32(code[i], address);
		totalCycles += MIPSGetInstructionCycleEstimate(Memory::ReadUnchecked_Instruction(address));
	}
	const u32 memoryFunctionAddresses[] = {
		0x08805000u, 0x08805010u, 0x08805020u, 0x08805030u,
		0x08805040u, 0x08805050u, 0x08805060u, 0x08805070u,
		0x08805080u, 0x08805090u, 0x088050A0u, 0x088050B0u,
		0x088050C0u, 0x088050D0u, 0x088050E0u,
	};
	const u32 memoryInstructions[] = {
		0x8D4B0000u, 0xAD4C0008u, 0x814D0000u, 0x914E0001u,
		0x854F0002u, 0x95500004u, 0xA151000Cu, 0xA552000Eu,
		0x89530001u, 0x99540002u, 0xA9550001u, 0xB9560002u,
		0x8D400000u, 0xC54D0018u, 0xE54E001Cu,
	};
	const u32 splitFunctionAddress = 0x08805100u;
	const u32 splitInstructions[] = { 0x24050007u, 0x8D460000u, 0x24A70001u };
	const u32 branchFunctionAddress = 0x08805300u;
	const u32 branchInstructions[] = { 0x10220002u, 0x24030009u, 0x24040001u, 0x24050002u, 0x24060003u };
	const u32 fpBranchFunctionAddress = 0x08805400u;
	const u32 fpBranchInstructions[] = {
		0x45000002u,  // BC1F +2 (target at +12).
		0x24030009u,  // Delay slot: ADDIU r3, r0, 9.
		0x24040001u,  // Fallthrough.
		0x24050002u,  // Branch target.
	};
	const u32 longFunctionAddress = 0x08807000u;
	const std::vector<u32> longFunctionInstructions(96, 0x24A50001u);
	std::vector<CodeRange> executableRanges;
	executableRanges.push_back({ codeAddress, static_cast<u32>(sizeof(code)) });
	for (size_t i = 0; i < ARRAY_SIZE(memoryInstructions); ++i) {
		Memory::WriteUnchecked_U32(memoryInstructions[i], memoryFunctionAddresses[i]);
		executableRanges.push_back({ memoryFunctionAddresses[i], 4 });
	}
	for (size_t i = 0; i < ARRAY_SIZE(splitInstructions); ++i) {
		const u32 address = splitFunctionAddress + static_cast<u32>(i * 4);
		Memory::WriteUnchecked_U32(splitInstructions[i], address);
		executableRanges.push_back({ address, 4 });
	}
	for (size_t i = 0; i < ARRAY_SIZE(branchInstructions); ++i) {
		Memory::WriteUnchecked_U32(branchInstructions[i], branchFunctionAddress + static_cast<u32>(i * 4));
	}
	for (size_t i = 0; i < ARRAY_SIZE(fpBranchInstructions); ++i) {
		Memory::WriteUnchecked_U32(fpBranchInstructions[i], fpBranchFunctionAddress + static_cast<u32>(i * 4));
	}
	for (size_t i = 0; i < ARRAY_SIZE(fpBranchInstructions); ++i) {
		Memory::WriteUnchecked_U32(fpBranchInstructions[i], fpBranchFunctionAddress + static_cast<u32>(i * 4));
	}
	for (size_t i = 0; i < longFunctionInstructions.size(); ++i) {
		Memory::WriteUnchecked_U32(longFunctionInstructions[i], longFunctionAddress + static_cast<u32>(i * 4));
	}
	executableRanges.push_back({ longFunctionAddress, static_cast<u32>(longFunctionInstructions.size() * sizeof(u32)) });
	executableRanges.push_back({ branchFunctionAddress, 8 });
	executableRanges.push_back({ branchFunctionAddress + 8, 4 });
	executableRanges.push_back({ branchFunctionAddress + 12, 8 });
	executableRanges.push_back({ fpBranchFunctionAddress, 8 });
	executableRanges.push_back({ fpBranchFunctionAddress + 8, 4 });
	executableRanges.push_back({ fpBranchFunctionAddress + 12, 4 });
	std::string currentExecutableHash;
	std::string hashError;
	const bool hashReady = ComputeExecutableHashForRanges(executableRanges, &currentExecutableHash, &hashError);
	EXPECT_TRUE(hashReady);
	if (!hashReady) {
		Memory::Shutdown();
		return false;
	}
	expected.executableHash = currentExecutableHash;

	const bool oldAOTEnabled = g_Config.bEnableAOTRecompiler;
	g_Config.bEnableAOTRecompiler = true;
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
				mips.downcount = 1000;
				mips.inDelaySlot = false;
				mips.r[5] = 0x80000000u;
				mips.r[8] = 0xFFFFFFF9u;
				mips.r[9] = 3u;
				mips.r[14] = 0xFFFFFFFFu;
				mips.r[15] = 3u;
				mips.r[18] = 0u;
				mips.r[22] = 0x80000000u;
				mips.r[23] = 0xFFFFFFFFu;
				mips.r[26] = 0x80000000u;
				mips.r[27] = 2u;
				mips.fi[12] = 0x12345678u;
				mips.fcr31 = 0;
				mips.fpcond = 1;
				mips.hi = 0x12345678u;
				mips.lo = 0x89ABCDEFu;

				// Exercise the CPU-dispatch callback reached by the native JIT's block-shadow hook.
				// The main CPU normally enters via RunLoopUntil(), whose CoreTiming scheduler is
				// initialized by the running Core. Call JitAt directly here to isolate the callback
				// and verify native-module execution without an incomplete CoreTiming loop.
				MIPSComp::JitAt(&mips);

				MIPSState interpreted;
				interpreted.InitRegisters();
				interpreted.pc = codeAddress;
				interpreted.downcount = 1000;
				interpreted.r[5] = 0x80000000u;
				interpreted.r[8] = 0xFFFFFFF9u;
				interpreted.r[9] = 3u;
				interpreted.r[14] = 0xFFFFFFFFu;
				interpreted.r[15] = 3u;
				interpreted.r[18] = 0u;
				interpreted.r[22] = 0x80000000u;
				interpreted.r[23] = 0xFFFFFFFFu;
				interpreted.r[26] = 0x80000000u;
				interpreted.r[27] = 2u;
				interpreted.fi[12] = 0x12345678u;
				interpreted.fcr31 = 0;
				interpreted.fpcond = 1;
				interpreted.hi = 0x12345678u;
				interpreted.lo = 0x89ABCDEFu;
				MIPSInt::Int_IType(&interpreted, MIPSOpcode(code[0]));
				MIPSInt::Int_IType(&interpreted, MIPSOpcode(code[1]));
				MIPSInt::Int_IType(&interpreted, MIPSOpcode(code[2]));
				MIPSInt::Int_ShiftType(&interpreted, MIPSOpcode(code[3]));
				MIPSInt::Int_ShiftType(&interpreted, MIPSOpcode(code[4]));
				for (size_t i = 0; i < ARRAY_SIZE(code); ++i) {
					interpreted.downcount -= MIPSGetInstructionCycleEstimate(Memory::ReadUnchecked_Instruction(codeAddress + static_cast<u32>(i * 4)));
					if (i >= 5 && i < 34) {
						MIPSInt::Int_MulDivType(&interpreted, MIPSOpcode(code[i]));
					} else if (i < 36 && i >= 34) {
						MIPSInt::Int_RType2(&interpreted, MIPSOpcode(code[i]));
					} else if (i >= 36 && i < 38) {
						MIPSInt::Int_RType3(&interpreted, MIPSOpcode(code[i]));
					} else if (i == 38 || i == 39) {
						MIPSInt::Int_Special3(&interpreted, MIPSOpcode(code[i]));
					} else if (i == 40 || i == 41) {
						MIPSInt::Int_Allegrex2(&interpreted, MIPSOpcode(code[i]));
					} else if (i >= 42 && i < 45) {
						MIPSInt::Int_Allegrex(&interpreted, MIPSOpcode(code[i]));
					} else if (i >= 45 && i < 47) {
						MIPSInt::Int_ShiftType(&interpreted, MIPSOpcode(code[i]));
					} else if (i >= 47) {
						MIPSInt::Int_mxc1(&interpreted, MIPSOpcode(code[i]));
					}
				}

				// CTC1 ran through the interpreter on a state without a JIT; restore host FPU mode.
				RestoreHostRoundingMode(true);
				EXPECT_TRUE(mips.r[0] == 0);
				for (int i = 0; i < 32; ++i) {
					if (mips.r[i] != interpreted.r[i]) {
						printf("AOT GPR mismatch: r%d native=%08x interpreter=%08x\n", i, mips.r[i], interpreted.r[i]);
					}
					EXPECT_TRUE(mips.r[i] == interpreted.r[i]);
				}
				EXPECT_TRUE(mips.r[2] == 0xF9FFFFFFu);
				EXPECT_TRUE(mips.r[3] == 0x3FFFFFFFu);
				EXPECT_TRUE(mips.r[4] == 0u);
				EXPECT_TRUE(mips.r[5] == 0xF8000000u);
				EXPECT_TRUE(mips.r[6] == 0xFF000000u);
				for (int i = 0; i < 32; ++i) {
					EXPECT_TRUE(mips.fi[i] == interpreted.fi[i]);
				}
				EXPECT_TRUE(mips.fcr31 == interpreted.fcr31);
				EXPECT_TRUE(mips.fpcond == interpreted.fpcond);
				EXPECT_TRUE(mips.hi == interpreted.hi);
				EXPECT_TRUE(mips.lo == interpreted.lo);
				EXPECT_TRUE(mips.hi == 0x80000002u);
				EXPECT_TRUE(mips.lo == 0x7FFFFFE7u);
				EXPECT_TRUE(mips.r[10] == 0xFFFFFFEBu);
				EXPECT_TRUE(mips.r[11] == 0xFFFFFFFFu);
				EXPECT_TRUE(mips.r[12] == 0xFFFFFFFEu);
				EXPECT_TRUE(mips.r[13] == 0xFFFFFFFFu);
				EXPECT_TRUE(mips.r[16] == 0x55555555u);
				EXPECT_TRUE(mips.r[17] == 0u);
				EXPECT_TRUE(mips.r[20] == 1u);
				EXPECT_TRUE(mips.r[21] == 0xFFFFFFF9u);
				EXPECT_TRUE(mips.r[31] == 3u);
				EXPECT_TRUE(mips.r[7] == 0xFFFFFFFFu);
				EXPECT_TRUE(mips.r[19] == 0x80000000u);
				EXPECT_TRUE(mips.r[1] == 32u);
				EXPECT_TRUE(mips.r[22] == 32u);
				EXPECT_TRUE(mips.r[18] == 3u);
				EXPECT_TRUE(mips.r[23] == 0xFFFFFFF9u);
				EXPECT_TRUE(mips.r[24] == 0xFFu);
				EXPECT_TRUE(mips.r[25] == 0x300u);
				EXPECT_TRUE(mips.r[26] == 0xFFFFF9FFu);
				EXPECT_TRUE(mips.r[27] == 0xF9FFFFFFu);
				EXPECT_TRUE(mips.r[28] == 0xFFFFFFF9u);
				EXPECT_TRUE(mips.r[29] == 0x00800000u);
				EXPECT_TRUE(mips.r[30] == 0x12345678u);
				EXPECT_TRUE(mips.fi[13] == mips.r[31]);
				EXPECT_TRUE(mips.fcr31 == interpreted.fcr31);
				EXPECT_TRUE(mips.fpcond == interpreted.fpcond);
				EXPECT_TRUE(mips.r[2] == 0xF9FFFFFFu);
				EXPECT_TRUE(mips.r[3] == 0x3FFFFFFFu);
				EXPECT_TRUE(mips.pc == interpreted.pc);
				EXPECT_TRUE(mips.pc == codeAddress + sizeof(code));
				EXPECT_TRUE(mips.downcount == interpreted.downcount);
				EXPECT_TRUE(mips.downcount == 1000 - totalCycles);

				// Exercise each standalone memory entry against PPSSPP's memory interpreter.
				const u32 dataAddress = 0x08806000u;
				Memory::WriteUnchecked_U32(0x12347F80u, dataAddress);
				Memory::WriteUnchecked_U32(0xFEED8000u, dataAddress + 4);
				Memory::WriteUnchecked_U32(0, dataAddress + 8);
				Memory::WriteUnchecked_U32(0, dataAddress + 12);
				Memory::WriteUnchecked_U32(0xAABBCCDDu, dataAddress + 16);
				Memory::WriteUnchecked_U32(0x11223344u, dataAddress + 20);
				Memory::WriteUnchecked_U32(0x89ABCDEFu, dataAddress + 24);
				Memory::WriteUnchecked_U32(0, dataAddress + 28);
				mips.r[10] = dataAddress;
				mips.r[12] = 0xA1B2C3D4u;
				mips.r[17] = 0xDEADBEEFu;
				mips.r[18] = 0xCAFEBABEu;
				mips.r[19] = 0x11223344u;
				mips.r[20] = 0x55667788u;
				mips.r[21] = 0xA1B2C3D4u;
				mips.r[22] = 0x0F1E2D3Cu;
				mips.fi[13] = 0;
				mips.fi[14] = 0xDEADC0DEu;
				MIPSState interpretedMemory;
				interpretedMemory.InitRegisters();
				std::memcpy(interpretedMemory.fi, mips.fi, sizeof(mips.fi));
				interpretedMemory.space = mips.space;
				for (size_t i = 0; i < ARRAY_SIZE(memoryInstructions); ++i) {
					mips.pc = memoryFunctionAddresses[i];
					mips.downcount = 100;
					interpretedMemory.pc = memoryFunctionAddresses[i];
					interpretedMemory.downcount = 100;
					for (int reg = 0; reg < 32; ++reg) {
						interpretedMemory.r[reg] = mips.r[reg];
					}

					MIPSComp::JitAt(&mips);
					const Memory::Opcode memoryOpcode = Memory::ReadUnchecked_Instruction(memoryFunctionAddresses[i]);
					if (i >= 13) {
						MIPSInt::Int_FPULS(&interpretedMemory, MIPSOpcode(memoryOpcode));
					} else {
						MIPSInt::Int_ITypeMem(&interpretedMemory, MIPSOpcode(memoryOpcode));
					}
					interpretedMemory.downcount -= MIPSGetInstructionCycleEstimate(memoryOpcode);

					EXPECT_TRUE(mips.pc == interpretedMemory.pc);
					EXPECT_TRUE(mips.pc == memoryFunctionAddresses[i] + 4);
					for (int reg = 0; reg < 32; ++reg) {
						EXPECT_TRUE(mips.r[reg] == interpretedMemory.r[reg]);
						EXPECT_TRUE(mips.fi[reg] == interpretedMemory.fi[reg]);
					}
					EXPECT_TRUE(mips.downcount == interpretedMemory.downcount);
				}
				EXPECT_TRUE(mips.r[11] == 0x12347F80u);
				EXPECT_TRUE(mips.r[13] == 0xFFFFFF80u);
				EXPECT_TRUE(mips.r[14] == 0x7Fu);
				EXPECT_TRUE(mips.r[15] == 0x1234u);
				EXPECT_TRUE(mips.r[16] == 0x8000u);
				EXPECT_TRUE(Memory::ReadUnchecked_U32(dataAddress + 8) == 0xA1B2C3D4u);
				EXPECT_TRUE(Memory::ReadUnchecked_U32(dataAddress + 12) == 0xBABE00EFu);
				EXPECT_TRUE(mips.r[19] == 0x7F803344u);
				EXPECT_TRUE(mips.r[20] == 0x55661234u);
				EXPECT_TRUE(mips.fi[13] == 0x89ABCDEFu);
				EXPECT_TRUE(Memory::ReadUnchecked_U32(dataAddress + 28) == 0xDEADC0DEu);
				EXPECT_TRUE(Memory::ReadUnchecked_U32(dataAddress) == 0x2D3CA1B2u);

				// A real function is split into ALU, memory, and ALU entries around its LW.
				mips.r[10] = dataAddress;
				mips.r[5] = 0;
				mips.r[6] = 0;
				mips.r[7] = 0;
				MIPSState interpretedSplit;
				interpretedSplit.InitRegisters();
				interpretedSplit.space = mips.space;
				for (size_t i = 0; i < ARRAY_SIZE(splitInstructions); ++i) {
					const u32 address = splitFunctionAddress + static_cast<u32>(i * 4);
					mips.pc = address;
					mips.downcount = 100;
					interpretedSplit.pc = address;
					interpretedSplit.downcount = 100;
					for (int reg = 0; reg < 32; ++reg) {
						interpretedSplit.r[reg] = mips.r[reg];
					}
					MIPSComp::JitAt(&mips);
					const Memory::Opcode opcode = Memory::ReadUnchecked_Instruction(address);
					if (i == 1) {
						MIPSInt::Int_ITypeMem(&interpretedSplit, MIPSOpcode(opcode));
					} else {
						MIPSInt::Int_IType(&interpretedSplit, MIPSOpcode(opcode));
					}
					interpretedSplit.downcount -= MIPSGetInstructionCycleEstimate(opcode);
					EXPECT_TRUE(mips.pc == interpretedSplit.pc);
					EXPECT_TRUE(mips.pc == address + 4);
					for (int reg = 0; reg < 32; ++reg) {
						EXPECT_TRUE(mips.r[reg] == interpretedSplit.r[reg]);
					}
					EXPECT_TRUE(mips.downcount == interpretedSplit.downcount);
				}
				EXPECT_TRUE(mips.r[5] == 7u);
				EXPECT_TRUE(mips.r[6] == 0x2D3CA1B2u);
				EXPECT_TRUE(mips.r[7] == 8u);

				// A misaligned load must fall back without committing a register or PC change.
				const NativeFunctionEntryV1 *misalignedEntry = mips.FindAOTFunction(memoryFunctionAddresses[0]);
				EXPECT_TRUE(misalignedEntry != nullptr);
				if (misalignedEntry) {
					mips.pc = memoryFunctionAddresses[0];
					mips.downcount = 100;
					mips.r[10] = dataAddress + 1;
					mips.r[11] = 0x13579BDFu;
					const NativeEntryResult fallback = misalignedEntry->entry(&mips, GetNativeRuntimeAPIv1());
					EXPECT_TRUE(fallback == NativeEntryResult::Fallback);
					EXPECT_TRUE(mips.pc == memoryFunctionAddresses[0]);
					EXPECT_TRUE(mips.downcount == 100);
					EXPECT_TRUE(mips.r[11] == 0x13579BDFu);
				}

				// An LW to r0 still has an architectural memory access and must trap/fallback.
				const NativeFunctionEntryV1 *zeroRegisterLoad = mips.FindAOTFunction(memoryFunctionAddresses[12]);
				EXPECT_TRUE(zeroRegisterLoad != nullptr);
				if (zeroRegisterLoad) {
					mips.pc = memoryFunctionAddresses[12];
					mips.downcount = 100;
					mips.r[10] = 0x0A000000u;
					const NativeEntryResult fallback = zeroRegisterLoad->entry(&mips, GetNativeRuntimeAPIv1());
					EXPECT_TRUE(fallback == NativeEntryResult::Fallback);
					EXPECT_TRUE(mips.pc == memoryFunctionAddresses[12]);
					EXPECT_TRUE(mips.downcount == 100);
				}

				// Validate a branch+delay-slot AOT block, then its two possible continuations.
				for (bool taken : { true, false }) {
					mips.pc = branchFunctionAddress;
					mips.nextPC = 0;
					mips.downcount = 100;
					mips.inDelaySlot = false;
					mips.r[1] = 5;
					mips.r[2] = taken ? 5 : 6;
					mips.r[3] = 0;
					mips.r[4] = 0;
					mips.r[5] = 0;
					mips.r[6] = 0;

					MIPSState interpretedBranch;
					interpretedBranch.InitRegisters();
					// Compare only the effects of this branch sequence: begin both CPUs with
					// identical untouched registers left by the preceding translator test.
					std::memcpy(interpretedBranch.r, mips.r, sizeof(mips.r));
					interpretedBranch.pc = branchFunctionAddress;
					interpretedBranch.downcount = 100;
					interpretedBranch.space = mips.space;
					interpretedBranch.r[1] = 5;
					interpretedBranch.r[2] = taken ? 5 : 6;

					MIPSComp::JitAt(&mips);
					const Memory::Opcode branchOpcode = Memory::ReadUnchecked_Instruction(branchFunctionAddress);
					const Memory::Opcode delayOpcode = Memory::ReadUnchecked_Instruction(branchFunctionAddress + 4);
					MIPSInt::Int_RelBranch(&interpretedBranch, MIPSOpcode(branchOpcode));
					interpretedBranch.downcount -= MIPSGetInstructionCycleEstimate(branchOpcode);
					MIPSInt::Int_IType(&interpretedBranch, MIPSOpcode(delayOpcode));
					interpretedBranch.downcount -= MIPSGetInstructionCycleEstimate(delayOpcode);
					if (interpretedBranch.inDelaySlot) {
						interpretedBranch.pc = interpretedBranch.nextPC;
						interpretedBranch.inDelaySlot = false;
					}

					EXPECT_TRUE(mips.pc == interpretedBranch.pc);
					EXPECT_TRUE(mips.nextPC == interpretedBranch.nextPC);
					EXPECT_TRUE(mips.inDelaySlot == interpretedBranch.inDelaySlot);
					EXPECT_TRUE(mips.r[3] == 9u);
					EXPECT_TRUE(mips.downcount == interpretedBranch.downcount);

					if (!taken) {
						MIPSComp::JitAt(&mips);
						const Memory::Opcode fallthroughOpcode = Memory::ReadUnchecked_Instruction(branchFunctionAddress + 8);
						MIPSInt::Int_IType(&interpretedBranch, MIPSOpcode(fallthroughOpcode));
						interpretedBranch.downcount -= MIPSGetInstructionCycleEstimate(fallthroughOpcode);
					}
					MIPSComp::JitAt(&mips);
					for (size_t i = 3; i < 5; ++i) {
						const Memory::Opcode op = Memory::ReadUnchecked_Instruction(branchFunctionAddress + static_cast<u32>(i * 4));
						MIPSInt::Int_IType(&interpretedBranch, MIPSOpcode(op));
						interpretedBranch.downcount -= MIPSGetInstructionCycleEstimate(op);
					}

					for (int reg = 0; reg < 32; ++reg) {
						EXPECT_TRUE(mips.r[reg] == interpretedBranch.r[reg]);
					}
					EXPECT_TRUE(mips.pc == interpretedBranch.pc);
					EXPECT_TRUE(mips.downcount == interpretedBranch.downcount);
					EXPECT_TRUE(mips.r[4] == (taken ? 0u : 1u));
					// The branch target is +12, where r5 is written on both paths.
					EXPECT_TRUE(mips.r[5] == 2u);
					EXPECT_TRUE(mips.r[6] == 3u);
				}
				// BC1F must honor the guest FPU condition flag and still execute its delay slot.
				const NativeFunctionEntryV1 *fpBranchEntry = mips.FindAOTFunction(fpBranchFunctionAddress);
				EXPECT_TRUE(fpBranchEntry != nullptr);
				if (fpBranchEntry) {
					for (bool conditionTrue : { false, true }) {
						mips.pc = fpBranchFunctionAddress;
						mips.nextPC = 0;
						mips.downcount = 100;
						mips.inDelaySlot = false;
						mips.fpcond = conditionTrue ? 1u : 0u;
						mips.r[3] = 0;
						mips.r[4] = 0;
						mips.r[5] = 0;
						MIPSState interpretedFPBranch;
						interpretedFPBranch.InitRegisters();
						interpretedFPBranch.space = mips.space;
						interpretedFPBranch.pc = fpBranchFunctionAddress;
						interpretedFPBranch.downcount = 100;
						interpretedFPBranch.fpcond = conditionTrue ? 1u : 0u;
						std::memcpy(interpretedFPBranch.r, mips.r, sizeof(mips.r));
						MIPSComp::JitAt(&mips);
						const Memory::Opcode branchOpcode = Memory::ReadUnchecked_Instruction(fpBranchFunctionAddress);
						const Memory::Opcode delayOpcode = Memory::ReadUnchecked_Instruction(fpBranchFunctionAddress + 4);
					MIPSInt::Int_FPUBranch(&interpretedFPBranch, MIPSOpcode(branchOpcode));
					interpretedFPBranch.downcount -= MIPSGetInstructionCycleEstimate(branchOpcode);
					MIPSInt::Int_IType(&interpretedFPBranch, MIPSOpcode(delayOpcode));
					interpretedFPBranch.downcount -= MIPSGetInstructionCycleEstimate(delayOpcode);
					if (interpretedFPBranch.inDelaySlot) {
						interpretedFPBranch.pc = interpretedFPBranch.nextPC;
						interpretedFPBranch.inDelaySlot = false;
					}
					EXPECT_TRUE(mips.pc == interpretedFPBranch.pc);
					EXPECT_TRUE(mips.nextPC == interpretedFPBranch.nextPC);
					EXPECT_TRUE(mips.inDelaySlot == interpretedFPBranch.inDelaySlot);
					EXPECT_TRUE(mips.downcount == interpretedFPBranch.downcount);
					EXPECT_TRUE(mips.r[3] == 9u);
					EXPECT_TRUE(mips.pc == (conditionTrue ? fpBranchFunctionAddress + 8 : fpBranchFunctionAddress + 12));
				}
				}

				// Enter through the actual native JIT dispatcher instead of calling JitAt directly.
				// The AOT block should consume the remaining budget and return from RunDowncount.
				mips.pc = codeAddress;
				mips.downcount = totalCycles - 1;
				mips.inDelaySlot = false;
				mips.jit->RunDowncount();
				EXPECT_TRUE(mips.pc == codeAddress + sizeof(code));
				EXPECT_TRUE(mips.downcount == -1);
				EXPECT_TRUE(mips.r[0] == 0);

				mips.UnloadAOTModule();
				EXPECT_TRUE(mips.FindAOTFunction(codeAddress) == nullptr);
				EXPECT_TRUE(mips.FindAOTFunction(memoryFunctionAddresses[0]) == nullptr);
				EXPECT_TRUE(Memory::ReadBlockShadow(codeAddress) != aotHookValue);
			}
		}
		mips.Shutdown();
	}
	currentMIPS = oldCurrentMIPS;
	PSP_CoreParameter().cpuCore = oldCPUCore;
	coreState = oldCoreState;
	g_Config.bEnableAOTRecompiler = oldAOTEnabled;
	Memory::Shutdown();
	return success;
#else
	return true;
#endif
}