// Copyright (c) 2026 PPSSPP Project contributors.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

#include "Core/MIPS/AOT/AOTSourceEmitter.h"
#include "Core/MIPS/AOT/AOTModule.h"

#include "Core/MemMap.h"
#include "Core/MIPS/IR/IRFrontend.h"
#include "Core/MIPS/MIPS.h"

#include <iomanip>
#include <sstream>

namespace MIPSComp {
namespace {

std::string FunctionName(u32 guestAddress, u32 variantIndex) {
	std::ostringstream out;
	out << "aot_block_" << std::hex << std::setfill('0') << std::setw(8) << guestAddress
		<< "_v" << std::dec << variantIndex;
	return out.str();
}

std::string Reg(IRReg reg) {
	return "mips->r[" + std::to_string((unsigned)reg) + "]";
}

std::string Hex(u32 value) {
	std::ostringstream out;
	out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value << "u";
	return out.str();
}

bool EmitInstruction(std::ostringstream &out, const IRInst &inst, const IRInst *next, u32 *cycles, std::string *reason) {
	const std::string d = Reg(inst.dest);
	const std::string a = Reg(inst.src1);
	const std::string b = Reg(inst.src2);
	const std::string c = Hex(inst.constant);
	auto binary = [&](const char *op) { out << "	" << d << " = " << a << " " << op << " " << b << ";\n"; };
	auto immediate = [&](const char *op) { out << "	" << d << " = " << a << " " << op << " " << c << ";\n"; };
	auto conditionalExit = [&](const std::string &condition) {
		out << "	if (" << condition << ") { *nextPC = " << c << "; return (s32)guestCycles; }\n";
	};

	switch (inst.op) {
	case IROp::Nop:
		out << "\t// NOP\n";
		return true;
	case IROp::SetConst:
		out << "\t" << d << " = " << c << ";\n";
		return true;
	case IROp::Mov:
		out << "\t" << d << " = " << a << ";\n";
		return true;
	case IROp::Add: binary("+"); return true;
	case IROp::Sub: binary("-"); return true;
	case IROp::And: binary("&"); return true;
	case IROp::Or: binary("|"); return true;
	case IROp::Xor: binary("^"); return true;
	case IROp::AddConst: immediate("+"); return true;
	case IROp::OptAddConst:
		out << "\t" << d << " += " << c << ";\n";
		return true;
	case IROp::SubConst: immediate("-"); return true;
	case IROp::AndConst: immediate("&"); return true;
	case IROp::OptAndConst:
		out << "\t" << d << " &= " << c << ";\n";
		return true;
	case IROp::OrConst: immediate("|"); return true;
	case IROp::OptOrConst:
		out << "\t" << d << " |= " << c << ";\n";
		return true;
	case IROp::XorConst: immediate("^"); return true;
	case IROp::Neg:
		out << "\t" << d << " = 0u - " << a << ";\n";
		return true;
	case IROp::Not:
		out << "\t" << d << " = ~" << a << ";\n";
		return true;
	case IROp::Ext8to32:
		out << "\t" << d << " = (u32)(s32)(s8)" << a << ";\n";
		return true;
	case IROp::Ext16to32:
		out << "\t" << d << " = (u32)(s32)(s16)" << a << ";\n";
		return true;
	case IROp::Shl:
		out << "\t" << d << " = " << a << " << (" << b << " & 31);\n";
		return true;
	case IROp::Shr:
		out << "\t" << d << " = " << a << " >> (" << b << " & 31);\n";
		return true;
	case IROp::Sar:
		out << "\t" << d << " = (u32)((s32)" << a << " >> (" << b << " & 31));\n";
		return true;
	case IROp::ShlImm:
		out << "\t" << d << " = " << a << " << (" << (unsigned)inst.src2 << " & 31);\n";
		return true;
	case IROp::ShrImm:
		out << "\t" << d << " = " << a << " >> (" << (unsigned)inst.src2 << " & 31);\n";
		return true;
	case IROp::SarImm:
		out << "\t" << d << " = (u32)((s32)" << a << " >> (" << (unsigned)inst.src2 << " & 31));\n";
		return true;
	case IROp::Slt:
		out << "\t" << d << " = (s32)" << a << " < (s32)" << b << ";\n";
		return true;
	case IROp::SltU:
		out << "\t" << d << " = " << a << " < " << b << ";\n";
		return true;
	case IROp::SltConst:
		out << "\t" << d << " = (s32)" << a << " < (s32)" << c << ";\n";
		return true;
	case IROp::SltUConst:
		out << "\t" << d << " = " << a << " < " << c << ";\n";
		return true;
	case IROp::Clz:
		out << "\t{ u32 v = " << a << "; u32 n = 0; if (v == 0) n = 32; else while ((v & 0x80000000u) == 0) { ++n; v <<= 1; } " << d << " = n; }\n";
		return true;
	case IROp::Max:
		out << "\t" << d << " = (s32)" << a << " > (s32)" << b << " ? " << a << " : " << b << ";\n";
		return true;
	case IROp::Min:
		out << "\t" << d << " = (s32)" << a << " < (s32)" << b << " ? " << a << " : " << b << ";\n";
		return true;
	case IROp::Downcount:
		*cycles += inst.constant;
		out << "\tguestCycles += " << c << ";\n";
		return true;
	case IROp::ExitToConst:
		out << "\t*nextPC = " << c << ";\n\treturn (s32)guestCycles;\n";
		return true;
	case IROp::ExitToReg:
		out << "\t*nextPC = " << a << ";\n\treturn (s32)guestCycles;\n";
		return true;
	case IROp::ExitToConstIfEq: conditionalExit(a + " == " + b); return true;
	case IROp::ExitToConstIfNeq: conditionalExit(a + " != " + b); return true;
	case IROp::ExitToConstIfGtZ: conditionalExit("(s32)" + a + " > 0"); return true;
	case IROp::ExitToConstIfGeZ: conditionalExit("(s32)" + a + " >= 0"); return true;
	case IROp::ExitToConstIfLtZ: conditionalExit("(s32)" + a + " < 0"); return true;
	case IROp::ExitToConstIfLeZ: conditionalExit("(s32)" + a + " <= 0"); return true;
	case IROp::OptExitToConstIfEqElse:
		if (!next) { *reason = "optimized conditional exit has no fallthrough exit"; return false; }
		out << "\t*nextPC = (" << a << " == " << b << ") ? " << c << " : " << Hex(next->constant) << ";\n\treturn (s32)guestCycles;\n";
		return true;
	case IROp::OptExitToConstIfNeqElse:
		if (!next) { *reason = "optimized conditional exit has no fallthrough exit"; return false; }
		out << "\t*nextPC = (" << a << " != " << b << ") ? " << c << " : " << Hex(next->constant) << ";\n\treturn (s32)guestCycles;\n";
		return true;
	case IROp::OptExitToConstIfGtZElse:
		if (!next) { *reason = "optimized conditional exit has no fallthrough exit"; return false; }
		out << "\t*nextPC = ((s32)" << a << " > 0) ? " << c << " : " << Hex(next->constant) << ";\n\treturn (s32)guestCycles;\n";
		return true;
	case IROp::OptExitToConstIfGeZElse:
		if (!next) { *reason = "optimized conditional exit has no fallthrough exit"; return false; }
		out << "\t*nextPC = ((s32)" << a << " >= 0) ? " << c << " : " << Hex(next->constant) << ";\n\treturn (s32)guestCycles;\n";
		return true;
	case IROp::OptExitToConstIfLtZElse:
		if (!next) { *reason = "optimized conditional exit has no fallthrough exit"; return false; }
		out << "\t*nextPC = ((s32)" << a << " < 0) ? " << c << " : " << Hex(next->constant) << ";\n\treturn (s32)guestCycles;\n";
		return true;
	case IROp::OptExitToConstIfLeZElse:
		if (!next) { *reason = "optimized conditional exit has no fallthrough exit"; return false; }
		out << "\t*nextPC = ((s32)" << a << " <= 0) ? " << c << " : " << Hex(next->constant) << ";\n\treturn (s32)guestCycles;\n";
		return true;
	default:
		*reason = "unsupported IR operation id " + std::to_string((unsigned)inst.op);
		return false;
	}
}

}  // namespace

AOTSourceEmitResult EmitAOTBlockSource(u32 guestAddress, u32 variantIndex, const std::vector<IRInst> &instructions) {
	AOTSourceEmitResult result{};
	InitIR();
	if (instructions.empty()) {
		result.reason = "empty IR block";
		return result;
	}

	std::ostringstream body;
	body << "// Guest PSP block 0x" << std::hex << guestAddress << ". Generated from PPSSPP IR.\n";
	body << "s32 " << FunctionName(guestAddress, variantIndex)
		<< "(MIPSState *mips, const MIPSComp::AOTHostAPI *host, u32 *nextPC) {\n";
	body << "\t(void)host;\n\tif (!mips || !nextPC) return 0;\n";
	body << "\tu32 guestCycles = 0;\n";

	const IROp terminal = instructions.back().op;
	const bool hasTerminalExit = terminal == IROp::ExitToConst || terminal == IROp::ExitToReg;
	if (!hasTerminalExit) {
		result.reason = "block does not end with a supported unconditional exit";
		return result;
	}
	bool hasExit = false;
	bool hasDowncount = false;
	for (size_t i = 0; i < instructions.size(); ++i) {
		const IRInst &inst = instructions[i];
		const IRInst *next = i + 1 < instructions.size() ? &instructions[i + 1] : nullptr;

		// IR GPR operands can also refer to PPSSPP's internal temporaries and
		// pseudo-registers. This first emitter maps only the 32 real Allegrex GPRs.
		const IRMeta *meta = GetIRMeta(inst.op);
		if (!meta) {
			result.reason = "IR metadata is unavailable";
			return result;
		}
		for (int operand = 0; operand < 3; ++operand) {
			if (meta->types[operand] != 'G')
				continue;
			const IRReg reg = operand == 0 ? inst.dest : operand == 1 ? inst.src1 : inst.src2;
			if (reg >= 32) {
				result.reason = "IR operand uses a non-GPR pseudo-register or temporary";
				return result;
			}
		}

		if (inst.op == IROp::Downcount)
			hasDowncount = true;
		const bool isExit = inst.op == IROp::ExitToConst || inst.op == IROp::ExitToReg ||
			inst.op == IROp::ExitToConstIfEq || inst.op == IROp::ExitToConstIfNeq ||
			inst.op == IROp::ExitToConstIfGtZ || inst.op == IROp::ExitToConstIfGeZ ||
			inst.op == IROp::ExitToConstIfLtZ || inst.op == IROp::ExitToConstIfLeZ ||
			(inst.op >= IROp::OptExitToConstIfEqElse && inst.op <= IROp::OptExitToConstIfLeZElse);
		if (isExit) {
			hasExit = true;
			if (!hasDowncount) {
				result.reason = "control-flow exit appears before guest cycle accounting";
				return result;
			}
		}
		const bool optimizedExit = inst.op >= IROp::OptExitToConstIfEqElse && inst.op <= IROp::OptExitToConstIfLeZElse;
		if (optimizedExit && (!next || next->op != IROp::ExitToConst)) {
			result.reason = "optimized conditional exit is not followed by ExitToConst";
			return result;
		}
		std::string reason;
		if (!EmitInstruction(body, inst, next, &result.guestCycles, &reason)) {
			result.reason = reason + " at IR instruction " + std::to_string(i);
			return result;
		}
		++result.nativeInstructionCount;
		if ((inst.op >= IROp::OptExitToConstIfEqElse && inst.op <= IROp::OptExitToConstIfLeZElse) && next)
			++i;
	}
	if (!hasExit || !hasDowncount || result.guestCycles == 0) {
		result.reason = !hasExit ? "IR block has no supported control-flow exit" :
			"IR block has no positive guest cycle accounting";
		return result;
	}
	body << "\treturn 0; // Unreachable after the terminal exit.\n}\n";
	result.source = body.str();
	result.supported = true;
	return result;
}

AOTSourceEmitResult EmitAOTBlockSourceFromMemory(MIPSState *mips, u32 guestAddress, u32 variantIndex) {
	AOTSourceEmitResult result{};
	if (!mips || !mips->space) {
		result.reason = "PSP memory address space is unavailable";
		return result;
	}
	if (mips->IsMediaEngine()) {
		result.reason = "Media Engine AOT source emission is not supported yet";
		return result;
	}
	if (!mips->space->IsValid4AlignedAddress(guestAddress)) {
		result.reason = "guest address is not a valid aligned PSP code address";
		return result;
	}

	IRFrontend frontend(true);
	frontend.SetAddressSpace(mips->space);
	std::vector<IRInst> instructions;
	u32 guestBytes = 0;
	frontend.DoJit(guestAddress, instructions, guestBytes);
	if (frontend.LastBlockHadBreakpoints()) {
		result.reason = "block contains debugger breakpoints and cannot be exported";
		return result;
	}
	if (guestBytes < 4 || guestBytes > AOT_MAX_BLOCK_SIZE || instructions.empty()) {
		result.reason = "IRFrontend did not produce a bounded executable block";
		return result;
	}

	result = EmitAOTBlockSource(guestAddress, variantIndex, instructions);
	result.guestBytes = guestBytes;
	return result;
}

}  // namespace MIPSComp
