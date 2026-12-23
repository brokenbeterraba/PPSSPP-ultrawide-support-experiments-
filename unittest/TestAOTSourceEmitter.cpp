// Copyright (c) 2026 PPSSPP Project contributors.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

#include <string>
#include <vector>

#include "unittest/UnitTest.h"
#include "Core/MIPS/AOT/AOTSourceEmitter.h"
#include "Core/MIPS/IR/IRInst.h"

bool TestAOTSourceEmitter() {
	std::vector<IRInst> supportedBlock = {
		{ IROp::SetConst, { MIPS_REG_A0 }, 0, 0, 0x12345678 },
		{ IROp::Add, { MIPS_REG_V0 }, MIPS_REG_A0, MIPS_REG_A1, 0 },
		{ IROp::Downcount, { 0 }, 0, 0, 4 },
		{ IROp::ExitToConst, { 0 }, 0, 0, 0x08801000 },
	};
	AOTSourceEmitResult emitted = MIPSComp::EmitAOTBlockSource(0x08801000, 0, supportedBlock);
	EXPECT_TRUE(emitted.supported);
	EXPECT_EQ_INT(emitted.guestCycles, 4);
	EXPECT_TRUE(emitted.nativeInstructionCount == supportedBlock.size());
	EXPECT_TRUE(emitted.source.find("mips->r[4] = 0x12345678u;") != std::string::npos);
	EXPECT_TRUE(emitted.source.find("mips->r[2] = mips->r[4] + mips->r[5];") != std::string::npos);
	EXPECT_TRUE(emitted.source.find("*nextPC = 0x08801000u;") != std::string::npos);

	std::vector<IRInst> temporaryRegisterBlock = {
		{ IROp::Mov, { IRTEMP_0 }, MIPS_REG_A0, 0, 0 },
		{ IROp::Downcount, { 0 }, 0, 0, 1 },
		{ IROp::ExitToConst, { 0 }, 0, 0, 0x08802000 },
	};
	AOTSourceEmitResult rejectedTemporary = MIPSComp::EmitAOTBlockSource(0x08802000, 0, temporaryRegisterBlock);
	EXPECT_FALSE(rejectedTemporary.supported);
	EXPECT_TRUE(rejectedTemporary.reason.find("pseudo-register or temporary") != std::string::npos);

	std::vector<IRInst> memoryBlock = {
		{ IROp::Load32, { MIPS_REG_V0 }, MIPS_REG_A0, 0, 0 },
		{ IROp::Downcount, { 0 }, 0, 0, 1 },
		{ IROp::ExitToConst, { 0 }, 0, 0, 0x08803000 },
	};
	AOTSourceEmitResult rejectedMemory = MIPSComp::EmitAOTBlockSource(0x08803000, 0, memoryBlock);
	EXPECT_FALSE(rejectedMemory.supported);
	EXPECT_TRUE(rejectedMemory.reason.find("unsupported IR operation") != std::string::npos);

	std::vector<IRInst> noCycleAccounting = {
		{ IROp::Add, { MIPS_REG_V0 }, MIPS_REG_A0, MIPS_REG_A1, 0 },
		{ IROp::ExitToConst, { 0 }, 0, 0, 0x08804000 },
	};
	AOTSourceEmitResult rejectedCycles = MIPSComp::EmitAOTBlockSource(0x08804000, 0, noCycleAccounting);
	EXPECT_FALSE(rejectedCycles.supported);
	EXPECT_TRUE(rejectedCycles.reason.find("cycle accounting") != std::string::npos);
	return true;
}
