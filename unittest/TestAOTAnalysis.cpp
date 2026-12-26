// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#include "ppsspp_config.h"

#include <cstdio>
#include <algorithm>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>
#if PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(MAC)
#include <dlfcn.h>
#endif

#include "Common/Data/Format/JSONReader.h"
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
#include "Core/MIPS/AOT/AOTBuildPipeline.h"
#include "Core/MIPS/AOT/AOTTranslator.h"
#include "Core/MIPS/AOT/AOTELFReader.h"
#include "Core/ELF/PSPElfTypes.h"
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
	// A decrypted ET_EXEC ELF can be converted to a caller-owned code image without
	// initializing or writing the emulated PSP memory map.
	std::vector<u8> elfBytes(sizeof(Elf32_Ehdr) + sizeof(Elf32_Phdr) + 8, 0);
	auto *elfHeader = reinterpret_cast<Elf32_Ehdr *>(elfBytes.data());
	elfHeader->e_ident[EI_MAG0] = ELFMAG0;
	elfHeader->e_ident[EI_MAG1] = ELFMAG1;
	elfHeader->e_ident[EI_MAG2] = ELFMAG2;
	elfHeader->e_ident[EI_MAG3] = ELFMAG3;
	elfHeader->e_ident[EI_CLASS] = ELFCLASS32;
	elfHeader->e_ident[EI_DATA] = ELFDATA2LSB;
	elfHeader->e_type = ET_EXEC;
	elfHeader->e_machine = EM_MIPS;
	elfHeader->e_version = EV_CURRENT;
	elfHeader->e_entry = 0x08806000u;
	elfHeader->e_phoff = sizeof(Elf32_Ehdr);
	elfHeader->e_ehsize = sizeof(Elf32_Ehdr);
	elfHeader->e_phentsize = sizeof(Elf32_Phdr);
	elfHeader->e_phnum = 1;
	auto *elfProgram = reinterpret_cast<Elf32_Phdr *>(elfBytes.data() + sizeof(Elf32_Ehdr));
	elfProgram->p_type = PT_LOAD;
	elfProgram->p_offset = sizeof(Elf32_Ehdr) + sizeof(Elf32_Phdr);
	elfProgram->p_vaddr = 0x08806000u;
	elfProgram->p_filesz = 8;
	elfProgram->p_memsz = 8;
	elfProgram->p_flags = PF_R | PF_X;
	elfProgram->p_align = 4;
	const u8 sampleCode[] = { 0x01, 0x00, 0x02, 0x24, 0x02, 0x00, 0x63, 0x24 };
	memcpy(elfBytes.data() + elfProgram->p_offset, sampleCode, sizeof(sampleCode));
	std::vector<CodeImageSegment> elfImage;
	ELFImageInfo elfInfo;
	std::string elfError;
	const bool elfReady = ExtractELFCodeImage(elfBytes.data(), elfBytes.size(), &elfImage, &elfInfo, &elfError);
	EXPECT_TRUE(elfReady);
	EXPECT_TRUE(elfImage.size() == 1);
	EXPECT_TRUE(elfInfo.entryPoint == 0x08806000u);
	if (elfReady && elfImage.size() == 1) {
		EXPECT_TRUE(elfImage[0].guestAddress == 0x08806000u);
		EXPECT_TRUE(elfImage[0].instructions.size() == 2);
		EXPECT_TRUE(elfImage[0].instructions[0] == 0x24020001u);
		EXPECT_TRUE(elfImage[0].instructions[1] == 0x24630002u);
	}

	// A second file includes bounded ELF section/symbol tables. The offline reader should
	// recover a symbol-backed function inventory without calling LoadInto() or touching RAM.
	std::vector<u8> symbolELF = elfBytes;
	const u32 symbolTableOffset = static_cast<u32>(symbolELF.size());
	const u32 stringTableOffset = symbolTableOffset + 2 * sizeof(Elf32_Sym);
	const u32 sectionHeaderOffset = (stringTableOffset + 6 + 3) & ~3u;
	symbolELF.resize(sectionHeaderOffset + 4 * sizeof(Elf32_Shdr), 0);
	auto *symbolHeader = reinterpret_cast<Elf32_Ehdr *>(symbolELF.data());
	symbolHeader->e_shoff = sectionHeaderOffset;
	symbolHeader->e_shentsize = sizeof(Elf32_Shdr);
	symbolHeader->e_shnum = 4;
	symbolHeader->e_shstrndx = 0;
	auto *symbolSections = reinterpret_cast<Elf32_Shdr *>(symbolELF.data() + sectionHeaderOffset);
	symbolSections[1].sh_type = SHT_PROGBITS;
	symbolSections[1].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
	symbolSections[1].sh_addr = 0x08806000u;
	symbolSections[1].sh_offset = elfProgram->p_offset;
	symbolSections[1].sh_size = 8;
	symbolSections[1].sh_addralign = 4;
	symbolSections[2].sh_type = SHT_SYMTAB;
	symbolSections[2].sh_offset = symbolTableOffset;
	symbolSections[2].sh_size = 2 * sizeof(Elf32_Sym);
	symbolSections[2].sh_link = 3;
	symbolSections[2].sh_info = 1;
	symbolSections[2].sh_addralign = 4;
	symbolSections[2].sh_entsize = sizeof(Elf32_Sym);
	symbolSections[3].sh_type = SHT_STRTAB;
	symbolSections[3].sh_offset = stringTableOffset;
	symbolSections[3].sh_size = 6;
	symbolSections[3].sh_addralign = 1;
	const u8 functionNameTable[] = { 0, 'm', 'a', 'i', 'n', 0 };
	memcpy(symbolELF.data() + stringTableOffset, functionNameTable, sizeof(functionNameTable));
	auto *elfSymbols = reinterpret_cast<Elf32_Sym *>(symbolELF.data() + symbolTableOffset);
	elfSymbols[1].st_name = 1;
	elfSymbols[1].st_value = 0x08806000u;
	elfSymbols[1].st_size = 8;
	elfSymbols[1].st_info = ELF32_ST_INFO(1, STT_FUNC);
	elfSymbols[1].st_shndx = 1;
	FunctionInventory elfInventory;
	EXPECT_TRUE(ExtractELFFunctionInventory(symbolELF.data(), symbolELF.size(), elfImage, &elfInventory, &elfError));
	EXPECT_TRUE(elfInventory.functions.size() == 1);
	if (elfInventory.functions.size() == 1) {
		EXPECT_TRUE(elfInventory.functions[0].guestAddress == 0x08806000u);
		EXPECT_TRUE(elfInventory.functions[0].size == 8);
		EXPECT_TRUE(elfInventory.functions[0].hasSymbol);
		EXPECT_TRUE(elfInventory.functions[0].name == "main");
	}

	FunctionInventory strippedInventory;
	EXPECT_FALSE(ExtractELFFunctionInventory(elfBytes.data(), elfBytes.size(), elfImage, &strippedInventory, &elfError));
	EXPECT_TRUE(strippedInventory.functions.empty());  // No guessing when the ELF has no function symbols.

	std::vector<u8> outOfRangeSymbolELF = symbolELF;
	auto *outOfRangeSymbols = reinterpret_cast<Elf32_Sym *>(outOfRangeSymbolELF.data() + symbolTableOffset);
	outOfRangeSymbols[1].st_value = 0x08806004u;
	outOfRangeSymbols[1].st_size = 8;
	FunctionInventory outOfRangeInventory;
	EXPECT_FALSE(ExtractELFFunctionInventory(outOfRangeSymbolELF.data(), outOfRangeSymbolELF.size(),
		elfImage, &outOfRangeInventory, &elfError));
	EXPECT_TRUE(outOfRangeInventory.functions.empty());

	std::vector<CodeImageSegment> rejectedELFImage;
	ELFImageInfo rejectedELFInfo;
	std::string rejectedELFError;
	EXPECT_FALSE(ExtractELFCodeImage(elfBytes.data(), sizeof(Elf32_Ehdr) - 1,
		&rejectedELFImage, &rejectedELFInfo, &rejectedELFError));
	EXPECT_TRUE(rejectedELFImage.empty());

	std::vector<u8> truncatedTableELF = elfBytes;
	auto *truncatedHeader = reinterpret_cast<Elf32_Ehdr *>(truncatedTableELF.data());
	truncatedHeader->e_phoff = 0xFFFFFFF0u;
	EXPECT_FALSE(ExtractELFCodeImage(truncatedTableELF.data(), truncatedTableELF.size(),
		&rejectedELFImage, &rejectedELFInfo, &rejectedELFError));
	EXPECT_TRUE(rejectedELFImage.empty());

	std::vector<u8> relocatableELF = elfBytes;
	auto *relocatableHeader = reinterpret_cast<Elf32_Ehdr *>(relocatableELF.data());
	relocatableHeader->e_type = ET_DYN;
	EXPECT_FALSE(ExtractELFCodeImage(relocatableELF.data(), relocatableELF.size(),
		&rejectedELFImage, &rejectedELFInfo, &rejectedELFError));
	EXPECT_TRUE(rejectedELFImage.empty());
	if (Memory::IsActive()) return false;
	Memory::g_MemorySize = Memory::RAM_NORMAL_SIZE;
	const bool memoryReady = Memory::Init(Memory::MemMapSetupFlags::Default);
	EXPECT_TRUE(memoryReady);
	if (!memoryReady) return false;

	ModuleIdentity pipelineIdentity;
	pipelineIdentity.architecture = HostArchitecture::ARM64;
	pipelineIdentity.gameID = "TEST00001";
	pipelineIdentity.translatorVersion = CURRENT_TRANSLATOR_VERSION;
	pipelineIdentity.projectRevision = "offline-pipeline-test";
	std::string pipelineSource;
	std::string pipelineHash;
	FunctionInventory pipelineInventory;
	std::string pipelineError;
	const bool pipelineReady = BuildELFNativeModuleSource(symbolELF.data(), symbolELF.size(),
		pipelineIdentity, &pipelineSource, &pipelineInventory, &pipelineHash, &pipelineError);
	EXPECT_TRUE(pipelineReady);
	EXPECT_TRUE(pipelineHash.size() == 64);
	EXPECT_TRUE(!pipelineSource.empty());
	EXPECT_TRUE(pipelineSource.find("ppsspp_aot_get_module_v1") != std::string::npos);
	EXPECT_TRUE(pipelineInventory.functions.size() == 1);
	for (size_t i = 0; i < block.instructions.size(); ++i) {
		const u32 address = block.guestAddress + static_cast<u32>(i * 4);
		Memory::WriteUnchecked_U32(block.instructions[i], address);
		block.downcountAmount += MIPSGetInstructionCycleEstimate(Memory::ReadUnchecked_Instruction(address));
	}
	// Exercise the file/image-facing translator API using only caller-owned executable
	// words. This path must not read the live PSP memory map.
	FunctionInventory imageInventory;
	FunctionRecord imageFunction;
	imageFunction.guestAddress = block.guestAddress;
	imageFunction.size = block.guestSize;
	imageInventory.functions.push_back(imageFunction);
	CodeImageSegment imageSegment;
	imageSegment.guestAddress = block.guestAddress;
	imageSegment.instructions = block.instructions;
	std::vector<NativeBlockRecord> imageBlocks;
	std::string imageError;
	const bool imageReady = TranslateCodeImage(imageInventory, { imageSegment }, &imageBlocks, &imageError);
	EXPECT_TRUE(imageReady);
	EXPECT_TRUE(imageBlocks.size() == 1);
	std::string imageHash;
	std::string liveHash;
	const bool imageHashReady = ComputeExecutableHashForImage(
		{ { block.guestAddress, block.guestSize } }, { imageSegment }, &imageHash, &imageError);
	const bool liveHashReady = ComputeExecutableHashForRanges(
		{ { block.guestAddress, block.guestSize } }, &liveHash, &imageError);
	EXPECT_TRUE(imageHashReady);
	EXPECT_TRUE(liveHashReady);
	EXPECT_TRUE(imageHash == liveHash);  // Offline and runtime fingerprints must be byte-identical.
	if (imageReady && imageBlocks.size() == 1) {
		EXPECT_TRUE(imageBlocks[0].guestAddress == block.guestAddress);
		EXPECT_TRUE(imageBlocks[0].guestSize == block.guestSize);
		EXPECT_TRUE(imageBlocks[0].instructions == block.instructions);
		EXPECT_TRUE(imageBlocks[0].downcountAmount == block.downcountAmount);
	}
	CodeImageSegment overlappingSegment;
	overlappingSegment.guestAddress = block.guestAddress + 4;
	overlappingSegment.instructions = { 0x24020001u };
	EXPECT_FALSE(TranslateCodeImage(imageInventory, { imageSegment, overlappingSegment }, &imageBlocks, &imageError));
	EXPECT_TRUE(imageBlocks.empty());  // Invalid image input must not publish partial native blocks.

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
	const u32 invalidRotrAddress = 0x08805220u;
	const u32 invalidRotrvAddress = 0x08805230u;
	Memory::WriteUnchecked_U32(0x7C62F840u, invalidExtAddress);  // EXT size crosses bit 31.
	Memory::WriteUnchecked_U32(0x7C621104u, invalidInsAddress);  // INS msb is below lsb.
	Memory::WriteUnchecked_U32(0x00611042u, invalidRotrAddress);  // Reserved rs field in SRL/ROTR.
	Memory::WriteUnchecked_U32(0x002218C6u, invalidRotrvAddress);  // Reserved sa field in SRLV/ROTRV.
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
	FunctionRecord invalidRotrFunction;
	invalidRotrFunction.guestAddress = invalidRotrAddress;
	invalidRotrFunction.size = 4;
	translationInventory.functions.push_back(invalidRotrFunction);
	FunctionRecord invalidRotrvFunction;
	invalidRotrvFunction.guestAddress = invalidRotrvAddress;
	invalidRotrvFunction.size = 4;
	translationInventory.functions.push_back(invalidRotrvFunction);
	FunctionRecord longFunction;
	longFunction.guestAddress = longFunctionAddress;
	longFunction.size = static_cast<u32>(longFunctionInstructions.size() * sizeof(u32));
	translationInventory.functions.push_back(longFunction);
	std::vector<NativeBlockRecord> translatedBlocks;
	std::string translationError;
	const bool translationReady = TranslateStraightLinePrefixes(translationInventory, &translatedBlocks, &translationError);
	EXPECT_TRUE(translationReady);
	// Memory operations are intentionally excluded until runtime memory semantics and
	// deferred self-modifying-code invalidation are safe. Only the straight-line prefix
	// before the first unsupported memory instruction may be emitted.
	EXPECT_TRUE(translatedBlocks.size() == 9);
	if (!translationReady || translatedBlocks.size() != 9) {
		Memory::Shutdown();
		return false;
	}
	EXPECT_TRUE(translatedBlocks[0].instructions == block.instructions);
	EXPECT_TRUE(translatedBlocks[0].downcountAmount == block.downcountAmount);
	for (size_t i = 0; i < ARRAY_SIZE(memoryInstructions); ++i) {
		EXPECT_TRUE(std::none_of(translatedBlocks.begin(), translatedBlocks.end(), [&](const NativeBlockRecord &entry) {
			return entry.guestAddress == memoryFunctionAddresses[i];
		}));
	}
	// The split function begins with an integer instruction, then a load. Its safe
	// prefix is retained, while the load and all following instructions fall back.
	const size_t splitBlockIndex = 1;
	const size_t branchBlockIndex = splitBlockIndex + 1;
	EXPECT_TRUE(translatedBlocks[splitBlockIndex].guestAddress == splitFunctionAddress);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex].guestSize == 4);
	EXPECT_TRUE(translatedBlocks[splitBlockIndex].instructions == std::vector<u32>{ splitInstructions[0] });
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
	EXPECT_TRUE(std::none_of(translatedBlocks.begin(), translatedBlocks.end(), [&](const NativeBlockRecord &entry) { return entry.guestAddress == invalidRotrAddress; }));
	EXPECT_TRUE(std::none_of(translatedBlocks.begin(), translatedBlocks.end(), [&](const NativeBlockRecord &entry) { return entry.guestAddress == invalidRotrvAddress; }));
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
	std::string overlapHash;
	EXPECT_FALSE(ComputeExecutableHashForRanges({ { 0x08804000u, 8 }, { 0x08804004u, 8 } }, &overlapHash, &hashError));
	EXPECT_TRUE(overlapHash.empty());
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
	NativeBlockRecord jalrBlock;
	jalrBlock.guestAddress = 0x08806100u;
	jalrBlock.guestSize = 8;
	jalrBlock.downcountAmount = 2;
	jalrBlock.instructions = { 0x0100F809u, 0x00000000u };  // JALR r31, r8; NOP.
	const std::string jalrSource = GenerateEditableNativeModuleSource({ jalrBlock }, identity);
	EXPECT_TRUE(!jalrSource.empty());
	EXPECT_TRUE(jalrSource.find("branchTarget0 = (mips->r[8])") != std::string::npos);
	EXPECT_TRUE(jalrSource.find("branchTarget0 = (mips->r[8] & ~3u)") == std::string::npos);
	EXPECT_TRUE(GenerateEditableNativeModuleSource({ jumpBlock, jalrBlock }, identity).empty());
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
	// Native output must not contain entries or memory callbacks for guest loads/stores.
	for (u32 address : memoryFunctionAddresses) {
		std::ostringstream blockName;
		blockName << "AotBlock_" << std::hex << std::uppercase << address;
		EXPECT_TRUE(nativeSource.find(blockName.str()) == std::string::npos);
	}
	EXPECT_TRUE(nativeSource.find("memoryValue") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU8") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU16") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->writeU8") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->writeU16") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->writeU32") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805100") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805104") == std::string::npos);  // LW must remain on the PPSSPP memory path.
	EXPECT_TRUE(nativeSource.find("AotBlock_8805108") == std::string::npos);  // Do not skip past the unsupported load.
	EXPECT_TRUE(nativeSource.find("AotBlock_8805300") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_8805308") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("AotBlock_880530C") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("branchTaken0") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->nextPC = branchTaken0 ? branchTarget0 : branchPC0 + 8u;") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("mips->pc = branchPC0 + 4u;") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU32(opaque, branchTarget0, &branchTargetProbe0)") != std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU32(opaque, address0, &memoryValue0)") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU8(opaque, address0, &memoryValue0)") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("runtime->readU16(opaque, address0, &memoryValue0)") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("alignedAddress0") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("mergeAddressProbe0") == std::string::npos);
	EXPECT_TRUE(nativeSource.find("return NativeEntryResult::Fallback") != std::string::npos);

	// Merge encodings are unsupported and must not be emitted in a hand-built block.
	for (u32 memoryOp : { 0x88000000u, 0x98000000u, 0xA8000000u, 0xB8000000u }) {
		NativeBlockRecord mergeBlock;
		mergeBlock.guestAddress = 0x08806000u;
		mergeBlock.guestSize = 4;
		mergeBlock.downcountAmount = 1;
		mergeBlock.instructions = { memoryOp };
		EXPECT_TRUE(GenerateEditableNativeModuleSource({ mergeBlock }, identity).empty());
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



bool TestAOTSemanticProjectJSON() {
	using namespace MIPSComp::AOT;
	if (Memory::IsActive()) Memory::Shutdown();
	Memory::g_MemorySize = Memory::RAM_NORMAL_SIZE;
	if (!Memory::Init(Memory::MemMapSetupFlags::Default)) {
		EXPECT_TRUE(false);
		return false;
	}
	const u32 start = 0x08807000u;
	const u32 words[] = { 0x24020001u, 0x24430002u, 0x8D4B0000u };
	for (size_t i = 0; i < ARRAY_SIZE(words); ++i)
		Memory::WriteUnchecked_U32(words[i], start + static_cast<u32>(i * 4));

	FunctionInventory inventory;
	inventory.rangeStart = start;
	inventory.rangeEnd = start + sizeof(words);
	FunctionRecord function;
	function.guestAddress = start;
	function.size = sizeof(words);
	function.name = "sub_08807000";
	function.hasSymbol = false;
	inventory.functions.push_back(function);

	NativeBlockRecord nativeBlock;
	nativeBlock.guestAddress = start;
	nativeBlock.guestSize = 8;
	nativeBlock.downcountAmount = 2;
	nativeBlock.instructions = { words[0], words[1] };

	ModuleIdentity identity;
	identity.abiVersion = ModuleIdentity::CURRENT_ABI_VERSION;
	identity.architecture = GetHostArchitecture();
	identity.gameID = "ULUS12345";
	identity.translatorVersion = CURRENT_TRANSLATOR_VERSION;
	identity.projectRevision = "editable-aot-project-v1:test";

	std::string error;
	const std::string output = GenerateSemanticProjectJSON(inventory, { nativeBlock }, identity, &error);
	EXPECT_FALSE(output.empty());
	EXPECT_TRUE(error.empty());
	json::JsonReader reader(output.c_str(), output.size());
	EXPECT_TRUE(reader.ok());
	if (reader.ok()) {
		json::JsonGet root = reader.root();
		std::string format;
		EXPECT_TRUE(root.getString("format", &format));
		EXPECT_TRUE(format == "ppsspp-aot-project");
		EXPECT_TRUE(root.getInt("schema_version", 0) == 1);
		EXPECT_TRUE(root.hasChild("modules", JSON_ARRAY));
		EXPECT_TRUE(root.hasChild("functions", JSON_ARRAY));
		EXPECT_TRUE(root.hasChild("data_objects", JSON_ARRAY));
	}
	EXPECT_TRUE(output.find("\"symbol\": null") != std::string::npos);
	EXPECT_TRUE(output.find("\"instruction_count\": 3") != std::string::npos);
	EXPECT_TRUE(output.find("\"instruction_preview_complete\": true") != std::string::npos);
	EXPECT_TRUE(output.find("\"status\": \"partial\"") != std::string::npos);
	EXPECT_TRUE(output.find("\"imports_exports_status\": \"not_analyzed\"") != std::string::npos);
	EXPECT_TRUE(output.find("0x08807008") != std::string::npos);
	Memory::Shutdown();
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
	}
	for (size_t i = 0; i < ARRAY_SIZE(splitInstructions); ++i) {
		const u32 address = splitFunctionAddress + static_cast<u32>(i * 4);
		Memory::WriteUnchecked_U32(splitInstructions[i], address);
	}
	// Only the integer prefix before the unsupported LW is emitted as native AOT.
	executableRanges.push_back({ splitFunctionAddress, 4 });
	for (size_t i = 0; i < ARRAY_SIZE(branchInstructions); ++i) {
		Memory::WriteUnchecked_U32(branchInstructions[i], branchFunctionAddress + static_cast<u32>(i * 4));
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

				// Guest memory operations must not be native AOT entries. JitAt may only compile
				// the ordinary JIT fallback here; the compile callback must leave guest state intact.
				for (size_t i = 0; i < ARRAY_SIZE(memoryInstructions); ++i) {
					const u32 address = memoryFunctionAddresses[i];
					mips.pc = address;
					mips.nextPC = address + 4;
					mips.downcount = 100;
					mips.inDelaySlot = false;
					u32 beforeRegs[32];
					u32 beforeFpr[32];
					std::memcpy(beforeRegs, mips.r, sizeof(beforeRegs));
					std::memcpy(beforeFpr, mips.fi, sizeof(beforeFpr));
					const u32 beforeHI = mips.hi;
					const u32 beforeLO = mips.lo;
					const u32 beforeFCR31 = mips.fcr31;
					const u32 beforeFPCond = mips.fpcond;
					EXPECT_TRUE(mips.FindAOTFunction(address) == nullptr);
					MIPSComp::JitAt(&mips);
					EXPECT_TRUE(mips.pc == address);
					EXPECT_TRUE(mips.nextPC == address + 4);
					EXPECT_TRUE(mips.downcount == 100);
					EXPECT_FALSE(mips.inDelaySlot);
					EXPECT_TRUE(mips.hi == beforeHI);
					EXPECT_TRUE(mips.lo == beforeLO);
					EXPECT_TRUE(mips.fcr31 == beforeFCR31);
					EXPECT_TRUE(mips.fpcond == beforeFPCond);
					EXPECT_TRUE(std::memcmp(beforeRegs, mips.r, sizeof(beforeRegs)) == 0);
					EXPECT_TRUE(std::memcmp(beforeFpr, mips.fi, sizeof(beforeFpr)) == 0);
				}

				// A real function has a native integer prefix and JIT fallback after its LW.
				const u32 dataAddress = 0x08806000u;
				Memory::WriteUnchecked_U32(0x2D3CA1B2u, dataAddress);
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
					const Memory::Opcode opcode = Memory::ReadUnchecked_Instruction(address);
					if (i == 0) {
						// The supported integer prefix is executed by the AOT entry.
						MIPSComp::JitAt(&mips);
					} else {
						// The load and suffix have no AOT entry. JitAt selects ordinary JIT
						// compilation; emulate its instruction here without the full timing loop.
						EXPECT_TRUE(mips.FindAOTFunction(address) == nullptr);
						MIPSComp::JitAt(&mips);
						if (i == 1) {
							MIPSInt::Int_ITypeMem(&mips, MIPSOpcode(opcode));
						} else {
							MIPSInt::Int_IType(&mips, MIPSOpcode(opcode));
						}
						mips.downcount -= MIPSGetInstructionCycleEstimate(opcode);
					}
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

				// Memory operations must not be installed as native AOT entries yet.
				// They are executed by PPSSPP's normal JIT/interpreter path instead.
				for (size_t i = 0; i < ARRAY_SIZE(memoryInstructions); ++i) {
					EXPECT_TRUE(mips.FindAOTFunction(memoryFunctionAddresses[i]) == nullptr);
				}
				EXPECT_TRUE(mips.FindAOTFunction(splitFunctionAddress) != nullptr);
				EXPECT_TRUE(mips.FindAOTFunction(splitFunctionAddress + 4) == nullptr);
				EXPECT_TRUE(mips.FindAOTFunction(splitFunctionAddress + 8) == nullptr);
				EXPECT_TRUE(mips.FindAOTFunction(splitFunctionAddress + 12) == nullptr);
				// An LW to r0 remains on the regular memory path and is never bypassed by AOT.
				EXPECT_TRUE(mips.FindAOTFunction(memoryFunctionAddresses[12]) == nullptr);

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