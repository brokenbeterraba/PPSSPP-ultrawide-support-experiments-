#include "ppsspp_config.h"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <utility>

#include "Core/MIPS/AOT/AOTTranslator.h"
#include "Core/MIPS/AOT/AOTTranslatorInternal.h"
#include "Common/Crypto/sha256.h"
#include "Core/MIPS/MIPSTables.h"

namespace MIPSComp::AOT {

// Explicit developer/offline translation only. The CPU dispatcher never calls this file.

static bool SetError(std::string *error, const char *message) {
	if (error) {
		*error = message;
	}
	return false;
}

namespace Internal {

// Emits one instruction from the deliberately conservative, straight-line integer subset.
bool IsGuestMemoryInstruction(u32 op) {
	// All Allegrex load/store opcode groups remain on PPSSPP's normal JIT/interpreter path.
	// AOT memory access is disabled until bus semantics, exceptions, watchpoints, and
	// deferred self-modifying-code invalidation can be preserved without unloading a
	// module while one of its own entry points is still executing.
	const u32 primary = op >> 26;
	return primary >= 32 && primary <= 63;
}

bool EmitSimpleAluInstruction(u32 op, size_t index, std::ostringstream &out) {
	const u32 primary = op >> 26;
	const u32 rs = (op >> 21) & 31;
	const u32 rt = (op >> 16) & 31;
	const u32 rd = (op >> 11) & 31;
	const u32 sa = (op >> 6) & 31;
	const u32 funct = op & 63;
	const u32 imm = op & 0xFFFF;

	auto emitA = [&] { out << "\tconst std::uint32_t a" << index << " = mips->r[" << rs << "];\n"; };
	auto emitB = [&] { out << "\tconst std::uint32_t b" << index << " = mips->r[" << rt << "];\n"; };
	auto emitResult = [&](u32 dest, const std::string &expression) {
		if (dest != 0) {
			out << "\tmips->r[" << dest << "] = " << expression << ";\n";
		}
	};

	// Memory instructions are never emitted by this translator; reject them before
	// reaching any integer or coprocessor decoder.
	if (IsGuestMemoryInstruction(op)) {
		return false;
	}


	// COP1 transfers operate on the raw 32-bit FPR/control-register representation.
	// Floating arithmetic and comparisons remain on PPSSPP's normal JIT path.
	if (primary == 17) {
		// Move/control-transfer encodings reserve the low eleven bits.
		if (sa != 0 || funct != 0) return false;
		switch (rs) {
		case 0:  // MFC1.
			if (rt != 0) out << "\tmips->r[" << rt << "] = mips->fi[" << rd << "];\n";
			return true;
		case 2:  // CFC1.
			if (rt == 0) return true;
			if (rd == 0) {
				out << "\tmips->r[" << rt << "] = MIPSState::FCR0_VALUE;\n";
				return true;
			}
			if (rd == 31) {
				out << "\tmips->fcr31 = (mips->fcr31 & ~(1u << 23)) | ((mips->fpcond & 1u) << 23);\n";
				out << "\tmips->r[" << rt << "] = mips->fcr31;\n";
				return true;
			}
			return false;
		case 4:  // MTC1.
			out << "\tmips->fi[" << rd << "] = mips->r[" << rt << "];\n";
			return true;
		case 6:  // CTC1, supported only for FCR31.
			if (rd != 31) return false;
			out << "\tmips->fcr31 = mips->r[" << rt << "] & 0x0181FFFFu;\n";
			out << "\tmips->fpcond = (mips->fcr31 >> 23) & 1u;\n";
			out << "\tif (mips->jit) mips->jit->UpdateFCR31();\n";
			return true;
		default:
			return false;
		}
	}

	if (primary == 0) {
		switch (funct) {
		case 0:  // SLL, including NOP.
			if (rs != 0) return false;
			if (rd == 0) return true;
			emitB();
			emitResult(rd, "b" + std::to_string(index) + " << " + std::to_string(sa) + "u");
			return true;
		case 2:  // SRL / ROTR.
			// ROTR is encoded with rs == 1; all other nonzero values are reserved.
			if (rs != 0 && rs != 1) return false;
			if (rd == 0) return true;
			emitB();
			if (rs == 1) {
				const u32 rotate = sa & 31;
				const std::string value = "b" + std::to_string(index);
				const std::string expression = rotate == 0 ? value :
					"(" + value + " >> " + std::to_string(rotate) + "u) | (" + value + " << " + std::to_string(32 - rotate) + "u)";
				emitResult(rd, expression);
			} else {
				emitResult(rd, "b" + std::to_string(index) + " >> " + std::to_string(sa) + "u");
			}
			return true;
		case 3:  // SRA.
			if (rs != 0) return false;
			if (rd == 0) return true;
			emitB();
			if (sa == 0) {
				emitResult(rd, "b" + std::to_string(index));
			} else {
				emitResult(rd, "AotArithmeticShiftRight(b" + std::to_string(index) + ", " + std::to_string(sa) + "u)");
			}
			return true;
		case 4:  // SLLV.
			if (sa != 0) return false;
			if (rd == 0) return true;
			emitA(); emitB();
			emitResult(rd, "b" + std::to_string(index) + " << (a" + std::to_string(index) + " & 31u)");
			return true;
		case 6:  // SRLV / ROTRV.
			// ROTRV is encoded with sa == 1; all other nonzero values are reserved.
			if (sa != 0 && sa != 1) return false;
			if (rd == 0) return true;
			emitA(); emitB();
			if (sa == 1) {
				const std::string shift = "(a" + std::to_string(index) + " & 31u)";
				const std::string value = "b" + std::to_string(index);
				emitResult(rd, "(" + value + " >> " + shift + ") | (" + value + " << ((32u - " + shift + ") & 31u))");
			} else {
				emitResult(rd, "b" + std::to_string(index) + " >> (a" + std::to_string(index) + " & 31u)");
			}
			return true;
		case 7:  // SRAV.
			if (sa != 0) return false;
			if (rd == 0) return true;
			emitA(); emitB();
			emitResult(rd, "AotArithmeticShiftRight(b" + std::to_string(index) + ", a" + std::to_string(index) + ")");
			return true;
		case 22:  // CLZ.
		case 23:  // CLO.
			if (rt != 0 || sa != 0) return false;
			if (rd != 0) {
				emitA();
				out << "\tmips->r[" << rd << "] = AotCountLeadingZeros("
					<< (funct == 23 ? "~" : "") << "a" << index << ");\n";
			}
			return true;
		case 16:  // MFHI.
			if (rs != 0 || rt != 0 || sa != 0) return false;
			if (rd != 0) out << "\tmips->r[" << rd << "] = mips->hi;\n";
			return true;
		case 17:  // MTHI.
			if (rt != 0 || rd != 0 || sa != 0) return false;
			emitA();
			out << "\tmips->hi = a" << index << ";\n";
			return true;
		case 18:  // MFLO.
			if (rs != 0 || rt != 0 || sa != 0) return false;
			if (rd != 0) out << "\tmips->r[" << rd << "] = mips->lo;\n";
			return true;
		case 19:  // MTLO.
			if (rt != 0 || rd != 0 || sa != 0) return false;
			emitA();
			out << "\tmips->lo = a" << index << ";\n";
			return true;
		case 24:  // MULT (signed 32 x 32 -> HI:LO).
			if (rd != 0 || sa != 0) return false;
			emitA(); emitB();
			out << "\tconst std::uint64_t productBits" << index
				<< " = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(a" << index
				<< ")) * static_cast<std::int64_t>(static_cast<std::int32_t>(b" << index << ")));\n";
			out << "\tmips->lo = static_cast<std::uint32_t>(productBits" << index << ");\n";
			out << "\tmips->hi = static_cast<std::uint32_t>(productBits" << index << " >> 32);\n";
			return true;
		case 25:  // MULTU (unsigned 32 x 32 -> HI:LO).
			if (rd != 0 || sa != 0) return false;
			emitA(); emitB();
			out << "\tconst std::uint64_t productBits" << index << " = static_cast<std::uint64_t>(a" << index
				<< ") * static_cast<std::uint64_t>(b" << index << ");\n";
			out << "\tmips->lo = static_cast<std::uint32_t>(productBits" << index << ");\n";
			out << "\tmips->hi = static_cast<std::uint32_t>(productBits" << index << " >> 32);\n";
			return true;
		case 26:  // DIV (signed, with PSP zero-divisor and overflow behavior).
			if (rd != 0 || sa != 0) return false;
			emitA(); emitB();
			out << "\tconst std::int32_t dividend" << index << " = static_cast<std::int32_t>(a" << index << ");\n";
			out << "\tconst std::int32_t divisor" << index << " = static_cast<std::int32_t>(b" << index << ");\n";
			out << "\tif (divisor" << index << " == 0) {\n";
			out << "\t\tmips->lo = dividend" << index << " < 0 ? 1u : 0xFFFFFFFFu;\n";
			out << "\t\tmips->hi = a" << index << ";\n";
			out << "\t} else if (a" << index << " == 0x80000000u && b" << index << " == 0xFFFFFFFFu) {\n";
			out << "\t\tmips->lo = 0x80000000u;\n";
			out << "\t\tmips->hi = 0;\n";
			out << "\t} else {\n";
			out << "\t\tmips->lo = static_cast<std::uint32_t>(dividend" << index << " / divisor" << index << ");\n";
			out << "\t\tmips->hi = static_cast<std::uint32_t>(dividend" << index << " % divisor" << index << ");\n";
			out << "\t}\n";
			return true;
		case 28:  // MADD (signed product added to the HI:LO accumulator).
		case 29:  // MADDU (unsigned product added to the HI:LO accumulator).
		case 46:  // MSUB (signed product subtracted from the HI:LO accumulator).
		case 47:  // MSUBU (unsigned product subtracted from the HI:LO accumulator).
			if (rd != 0 || sa != 0) return false;
			emitA(); emitB();
			out << "\tconst std::uint64_t accumulatorBits" << index
				<< " = (static_cast<std::uint64_t>(mips->hi) << 32) | mips->lo;\n";
			if (funct == 28 || funct == 46) {
				out << "\tconst std::uint64_t productBits" << index
					<< " = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(a" << index
					<< ")) * static_cast<std::int64_t>(static_cast<std::int32_t>(b" << index << ")));\n";
			} else {
				out << "\tconst std::uint64_t productBits" << index << " = static_cast<std::uint64_t>(a" << index
					<< ") * static_cast<std::uint64_t>(b" << index << ");\n";
			}
			out << "\tconst std::uint64_t resultBits" << index << " = accumulatorBits" << index
				<< (funct == 28 || funct == 29 ? " + " : " - ") << "productBits" << index << ";\n";
			out << "\tmips->lo = static_cast<std::uint32_t>(resultBits" << index << ");\n";
			out << "\tmips->hi = static_cast<std::uint32_t>(resultBits" << index << " >> 32);\n";
			return true;
		case 27:  // DIVU (unsigned, with PSP zero-divisor behavior).
			if (rd != 0 || sa != 0) return false;
			emitA(); emitB();
			out << "\tif (b" << index << " != 0) {\n";
			out << "\t\tmips->lo = a" << index << " / b" << index << ";\n";
			out << "\t\tmips->hi = a" << index << " % b" << index << ";\n";
			out << "\t} else {\n";
			out << "\t\tmips->lo = a" << index << " <= 0xFFFFu ? 0xFFFFu : 0xFFFFFFFFu;\n";
			out << "\t\tmips->hi = a" << index << ";\n";
			out << "\t}\n";
			return true;
		case 10:  // MOVZ.
		case 11:  // MOVN.
			if (sa != 0 || rd == 0) return sa == 0;
			emitA(); emitB();
			out << "\tif (b" << index << (funct == 10 ? " == 0" : " != 0") << ") mips->r[" << rd << "] = a" << index << ";\n";
			return true;
		case 33:  // ADDU.
		case 35:  // SUBU.
		case 36:  // AND.
		case 37:  // OR.
		case 38:  // XOR.
		case 39:  // NOR.
		case 42:  // SLT.
		case 43:  // SLTU.
		case 44:  // MAX.
		case 45:  // MIN.
			if (sa != 0 || rd == 0) return sa == 0;
			emitA(); emitB();
			switch (funct) {
			case 33: emitResult(rd, "a" + std::to_string(index) + " + b" + std::to_string(index)); break;
			case 35: emitResult(rd, "a" + std::to_string(index) + " - b" + std::to_string(index)); break;
			case 36: emitResult(rd, "a" + std::to_string(index) + " & b" + std::to_string(index)); break;
			case 37: emitResult(rd, "a" + std::to_string(index) + " | b" + std::to_string(index)); break;
			case 38: emitResult(rd, "a" + std::to_string(index) + " ^ b" + std::to_string(index)); break;
			case 39: emitResult(rd, "~(a" + std::to_string(index) + " | b" + std::to_string(index) + ")"); break;
			case 42: emitResult(rd, "((a" + std::to_string(index) + " ^ 0x80000000u) < (b" + std::to_string(index) + " ^ 0x80000000u)) ? 1u : 0u"); break;
			case 43: emitResult(rd, "(a" + std::to_string(index) + " < b" + std::to_string(index) + ") ? 1u : 0u"); break;
			case 44: emitResult(rd, "((a" + std::to_string(index) + " ^ 0x80000000u) > (b" + std::to_string(index) + " ^ 0x80000000u)) ? a" + std::to_string(index) + " : b" + std::to_string(index)); break;
			case 45: emitResult(rd, "((a" + std::to_string(index) + " ^ 0x80000000u) < (b" + std::to_string(index) + " ^ 0x80000000u)) ? a" + std::to_string(index) + " : b" + std::to_string(index)); break;
			}
			return true;
		default:
			return false;
		}
	}

	// Allegrex SPECIAL3 integer operations.
	if (primary == 31) {
		const u32 saValue = sa;
		const u32 bitOp = AllegrexBitOp(MIPSOpcode(op));
		if (funct == 0) {  // EXT.
			if (saValue + rd >= 32) return false;
			if (rt == 0) return true;
			const u32 size = rd + 1;
			const u32 mask = 0xFFFFFFFFu >> (32u - size);
			emitA();
			emitResult(rt, "(a" + std::to_string(index) + " >> " + std::to_string(saValue) + "u) & 0x" + [&]() {
				std::ostringstream value;
				value << std::hex << std::uppercase << mask;
				return value.str();
			}() + "u");
			return true;
		}
		if (funct == 4) {  // INS.
			if (rd < saValue) return false;
			if (rt == 0) return true;
			const u32 mask = 0xFFFFFFFFu >> (31u - rd);
			const u32 sourceMask = mask >> saValue;
			const u32 destinationMask = sourceMask << saValue;
			emitB();
			// Read rs directly: emitted temporary indices can be reused by earlier split blocks,
			// while INS must consume the current architectural source register value.
			out << "\tmips->r[" << rt << "] = (b" << index << " & ~0x"
				<< std::hex << std::uppercase << destinationMask << "u) | ((mips->r[" << rs
				<< "] & 0x" << sourceMask << "u) << " << std::dec << saValue << "u);\n";
			return true;
		}
		if (funct == 0x20) {  // Allegrex SEB/SEH/BITREV/WSBH/WSBW.
			if (rd == 0) return true;
			emitB();
			std::string expression;
			switch (bitOp) {
			case 2:  // WSBH.
				expression = "((b" + std::to_string(index) + " & 0xFF00FF00u) >> 8) | ((b" + std::to_string(index) + " & 0x00FF00FFu) << 8)";
				break;
			case 3:  // WSBW.
				expression = "((b" + std::to_string(index) + " & 0x000000FFu) << 24) | ((b" + std::to_string(index) + " & 0x0000FF00u) << 8) | ((b" + std::to_string(index) + " & 0x00FF0000u) >> 8) | ((b" + std::to_string(index) + " & 0xFF000000u) >> 24)";
				break;
			case 16:  // SEB.
				expression = "(b" + std::to_string(index) + " & 0x80u) ? (b" + std::to_string(index) + " | 0xFFFFFF00u) : (b" + std::to_string(index) + " & 0xFFu)";
				break;
			case 20:  // BITREV.
				expression = "AotReverseBits32(b" + std::to_string(index) + ")";
				break;
			case 24:  // SEH.
				expression = "(b" + std::to_string(index) + " & 0x8000u) ? (b" + std::to_string(index) + " | 0xFFFF0000u) : (b" + std::to_string(index) + " & 0xFFFFu)";
				break;
			default:
				return false;
			}
			emitResult(rd, expression);
			return true;
		}
		return false;
	}

	// Immediate integer instructions. ADDI (with overflow exception) is deliberately not included.
	switch (primary) {
	case 9:  // ADDIU.
		if (rt == 0) return true;
		emitA();
		out << "\tmips->r[" << rt << "] = a" << index
			<< " + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x"
			<< std::hex << std::uppercase << imm << std::dec << "u)));\n";
		return true;
	case 10:  // SLTI.
		if (rt == 0) return true;
		emitA();
		out << "\tconst std::uint32_t imm" << index << " = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x"
			<< std::hex << std::uppercase << imm << std::dec << "u)));\n";
		out << "\tmips->r[" << rt << "] = ((a" << index << " ^ 0x80000000u) < (imm" << index << " ^ 0x80000000u)) ? 1u : 0u;\n";
		return true;
	case 11:  // SLTIU (the immediate is sign-extended before the unsigned compare).
		if (rt == 0) return true;
		emitA();
		out << "\tmips->r[" << rt << "] = (a" << index
			<< " < static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x"
			<< std::hex << std::uppercase << imm << std::dec << "u)))) ? 1u : 0u;\n";
		return true;
	case 12:  // ANDI.
	case 13:  // ORI.
	case 14:  // XORI.
		if (rt == 0) return true;
		emitA();
		out << "\tmips->r[" << rt << "] = a" << index << (primary == 12 ? " & " : primary == 13 ? " | " : " ^ ")
			<< "0x" << std::hex << std::uppercase << imm << std::dec << "u;\n";
		return true;
	case 15:  // LUI.
		if (rs != 0) return false;
		if (rt == 0) return true;
		out << "\tmips->r[" << rt << "] = 0x" << std::hex << std::uppercase << (imm << 16) << std::dec << "u;\n";
		return true;
	default:
		return false;
	}
}

bool IsSupportedBranchInstruction(u32 op) {
	const u32 primary = op >> 26;
	const u32 rs = (op >> 21) & 31;
	const u32 rt = (op >> 16) & 31;
	const u32 rd = (op >> 11) & 31;
	const u32 sa = (op >> 6) & 31;
	const u32 funct = op & 63;
	switch (primary) {
	case 1:  // BLTZ/BGEZ and link variants (not likely).
		return rt == 0 || rt == 1 || rt == 16 || rt == 17;
	case 2:  // J.
	case 3:  // JAL.
		return true;
	case 4:  // BEQ.
	case 5:  // BNE.
		return true;
	case 6:  // BLEZ.
	case 7:  // BGTZ.
		return rt == 0;
	case 17:  // BC1F/BC1T (branch-likely forms deliberately fall back).
		return rs == 8 && (rt == 0 || rt == 1) && rd == 0 && sa == 0;
	case 0:
		if (funct == 8) return rt == 0 && rd == 0 && sa == 0;  // JR.
		if (funct == 9) return rt == 0 && sa == 0;              // JALR.
		return false;
	default:
		return false;
	}
}

bool EmitBranchAndDelaySlot(u32 branchOp, u32 delayOp, size_t index, std::ostringstream &out) {
	if (!IsSupportedBranchInstruction(branchOp) || IsSupportedBranchInstruction(delayOp) || IsGuestMemoryInstruction(delayOp)) {
		return false;
	}
	const u32 primary = branchOp >> 26;
	const u32 rs = (branchOp >> 21) & 31;
	const u32 rt = (branchOp >> 16) & 31;
	const u32 rd = (branchOp >> 11) & 31;
	const u32 funct = branchOp & 63;
	const u32 imm = branchOp & 0xFFFF;
	std::string condition = "true";
	std::string target;
	bool linkToRA = false;
	bool linkToRD = false;

	switch (primary) {
	case 1:
		if (rt == 0) {
			condition = "static_cast<std::int32_t>(mips->r[" + std::to_string(rs) + "]) < 0";
		} else if (rt == 1) {
			condition = "static_cast<std::int32_t>(mips->r[" + std::to_string(rs) + "]) >= 0";
		} else if (rt == 16) {
			condition = "static_cast<std::int32_t>(mips->r[" + std::to_string(rs) + "]) < 0";
			linkToRA = true;
		} else {
			condition = "static_cast<std::int32_t>(mips->r[" + std::to_string(rs) + "]) >= 0";
			linkToRA = true;
		}
		target = "branchPC" + std::to_string(index) + " + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x" +
			[&]() { std::ostringstream v; v << std::hex << std::uppercase << imm; return v.str(); }() + "u)) * 4)";
		break;
	case 2:
	case 3:
		target = "((branchPC" + std::to_string(index) + " + 4u) & 0xF0000000u) | (0x" +
			[&]() { std::ostringstream v; v << std::hex << std::uppercase << (branchOp & 0x03FFFFFFu); return v.str(); }() + "u << 2)";
		linkToRA = primary == 3;
		break;
	case 4:
		condition = "mips->r[" + std::to_string(rs) + "] == mips->r[" + std::to_string(rt) + "]";
		target = "branchPC" + std::to_string(index) + " + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x" +
			[&]() { std::ostringstream v; v << std::hex << std::uppercase << imm; return v.str(); }() + "u)) * 4)";
		break;
	case 5:
		condition = "mips->r[" + std::to_string(rs) + "] != mips->r[" + std::to_string(rt) + "]";
		target = "branchPC" + std::to_string(index) + " + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x" +
			[&]() { std::ostringstream v; v << std::hex << std::uppercase << imm; return v.str(); }() + "u)) * 4)";
		break;
	case 6:
		condition = "static_cast<std::int32_t>(mips->r[" + std::to_string(rs) + "]) <= 0";
		target = "branchPC" + std::to_string(index) + " + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x" +
			[&]() { std::ostringstream v; v << std::hex << std::uppercase << imm; return v.str(); }() + "u)) * 4)";
		break;
	case 7:
		condition = "static_cast<std::int32_t>(mips->r[" + std::to_string(rs) + "]) > 0";
		target = "branchPC" + std::to_string(index) + " + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x" +
			[&]() { std::ostringstream v; v << std::hex << std::uppercase << imm; return v.str(); }() + "u)) * 4)";
		break;
	case 17:
		if (rs != 8 || (rt != 0 && rt != 1) || rd != 0 || ((branchOp >> 6) & 31) != 0) return false;
		condition = rt == 0 ? "!mips->fpcond" : "mips->fpcond";
		target = "branchPC" + std::to_string(index) + " + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(0x" +
			[&]() { std::ostringstream v; v << std::hex << std::uppercase << imm; return v.str(); }() + "u)) * 4)";
		break;
	case 0:
		// JR/JALR use the raw register target. An unaligned target must fall back so
		// PPSSPP can raise the architectural address exception instead of rounding it down.
		target = "(mips->r[" + std::to_string(rs) + "])";
		linkToRD = funct == 9 && rd != 0;
		break;
	default:
		return false;
	}

	out << "\tconst std::uint32_t branchPC" << index << " = mips->pc;\n";
	out << "\tconst bool branchTaken" << index << " = " << condition << ";\n";
	out << "\tconst std::uint32_t branchTarget" << index << " = " << target << ";\n";
	out << "\tstd::uint32_t branchTargetProbe" << index << " = 0;\n";
	out << "\tif (branchTaken" << index << " && !runtime->readU32(opaque, branchTarget" << index << ", &branchTargetProbe" << index << ")) return NativeEntryResult::Fallback;\n";
	if (linkToRA) {
		out << "\tmips->r[31] = branchPC" << index << " + 8u;\n";
	}
	if (linkToRD) {
		out << "\tmips->r[" << rd << "] = branchPC" << index << " + 8u;\n";
	}
	out << "\tif (branchTaken" << index << ") mips->nextPC = branchTarget" << index << ";\n";
	out << "\tmips->inDelaySlot = branchTaken" << index << ";\n";
	out << "\tmips->pc = branchPC" << index << " + 4u;\n";
	std::ostringstream delayCode;
	if (!EmitSimpleAluInstruction(delayOp, index + 1, delayCode)) {
		return false;
	}
	out << delayCode.str();
	out << "\tmips->inDelaySlot = false;\n";
	out << "\tmips->pc = branchTaken" << index << " ? mips->nextPC : branchPC" << index << " + 8u;\n";
	return true;
}




}  // namespace Internal

static bool HasCodeImageInstruction(const std::vector<CodeImageSegment> &image, u32 address) {
	if ((address & 3) != 0 || image.empty()) return false;
	const auto it = std::upper_bound(image.begin(), image.end(), address,
		[](u32 value, const CodeImageSegment &segment) { return value < segment.guestAddress; });
	if (it == image.begin()) return false;
	const CodeImageSegment &segment = *(it - 1);
	const u64 byteOffset = static_cast<u64>(address) - segment.guestAddress;
	return (byteOffset & 3) == 0 && byteOffset / 4 < segment.instructions.size();
}

static u32 ReadCodeImageInstruction(const std::vector<CodeImageSegment> &image, u32 address) {
	const auto it = std::upper_bound(image.begin(), image.end(), address,
		[](u32 value, const CodeImageSegment &segment) { return value < segment.guestAddress; });
	if (it == image.begin()) return 0;
	const CodeImageSegment &segment = *(it - 1);
	const u64 byteOffset = static_cast<u64>(address) - segment.guestAddress;
	if ((byteOffset & 3) != 0 || byteOffset / 4 >= segment.instructions.size()) return 0;
	return segment.instructions[static_cast<size_t>(byteOffset / 4)];
}

static bool ValidateCodeImageSegments(const std::vector<CodeImageSegment> &image, std::string *error) {
	constexpr size_t MAX_IMAGE_SEGMENTS = 65536;
	constexpr uint64_t MAX_IMAGE_BYTES = 128u * 1024u * 1024u;
	if (image.size() > MAX_IMAGE_SEGMENTS) {
		return SetError(error, "The executable image contains too many segments.");
	}
	uint64_t previousImageEnd = 0;
	uint64_t totalImageBytes = 0;
	bool firstImageSegment = true;
	for (const CodeImageSegment &segment : image) {
		if (segment.instructions.empty() || (segment.guestAddress & 3) != 0 ||
			segment.instructions.size() > 0x3FFFFFFFu ||
			segment.guestAddress > 0xFFFFFFFFu - static_cast<u32>(segment.instructions.size() * 4)) {
			return SetError(error, "An executable image segment has invalid address or size metadata.");
		}
		const uint64_t segmentBytes = static_cast<uint64_t>(segment.instructions.size()) * 4u;
		const uint64_t imageEnd = static_cast<uint64_t>(segment.guestAddress) + segmentBytes;
		if (!firstImageSegment && segment.guestAddress < previousImageEnd) {
			return SetError(error, "Executable image segments must be sorted and non-overlapping.");
		}
		firstImageSegment = false;
		previousImageEnd = imageEnd;
		totalImageBytes += segmentBytes;
		if (totalImageBytes > MAX_IMAGE_BYTES) {
			return SetError(error, "The executable image exceeds the maximum supported size.");
		}
	}
	return true;
}


bool TranslateCodeImage(const FunctionInventory &inventory, const std::vector<CodeImageSegment> &image, std::vector<NativeBlockRecord> *blocks, std::string *error) {
	if (!blocks) {
		return SetError(error, "The native block output pointer is null.");
	}
	blocks->clear();
	if (inventory.functions.empty()) {
		return SetError(error, "No analyzed PSP functions are available for translation.");
	}

	if (!ValidateCodeImageSegments(image, error)) return false;

	// Keep translation bounded, but don't stop after an arbitrary 64-instruction prefix.
	// Export is an explicit developer action, so a larger bounded scan is preferable to
	// silently omitting most of a normal game function.
	constexpr size_t MAX_FUNCTION_INSTRUCTIONS = 1024;
	constexpr size_t MAX_TOTAL_NATIVE_INSTRUCTIONS = 262144;
	constexpr size_t MAX_NATIVE_ENTRIES = 65536;
	size_t totalTranslatedInstructions = 0;
	for (const FunctionRecord &function : inventory.functions) {
		if (blocks->size() >= MAX_NATIVE_ENTRIES || totalTranslatedInstructions >= MAX_TOTAL_NATIVE_INSTRUCTIONS) {
			break;
		}
		if (function.size < 4 || (function.guestAddress & 3) != 0 ||
			(function.size & 3) != 0 || function.guestAddress > 0xFFFFFFFFu - function.size) {
			continue;
		}

		NativeBlockRecord block;
		block.guestAddress = function.guestAddress;
		const u32 end = function.guestAddress + function.size;
		const u32 translationEnd = function.guestAddress + static_cast<u32>(std::min<size_t>(function.size, MAX_FUNCTION_INSTRUCTIONS * 4));
		std::vector<u32> directBranchTargets;
		for (u32 scan = function.guestAddress; scan < translationEnd; scan += 4) {
			if (!HasCodeImageInstruction(image, scan)) {
				break;
			}
			const u32 op = ReadCodeImageInstruction(image, scan);
			if (Internal::IsSupportedBranchInstruction(op)) {
				const u32 primary = op >> 26;
				const u32 immediate = op & 0xFFFFu;
				u32 target = 0;
				bool hasDirectTarget = false;
				if (primary == 1 || (primary >= 4 && primary <= 7) || primary == 17) {
					target = scan + 4u + static_cast<u32>(static_cast<std::int32_t>(static_cast<std::int16_t>(immediate)) * 4);
					hasDirectTarget = true;
				} else if (primary == 2 || primary == 3) {
					target = ComputeDirectJumpTarget(scan, op);
					hasDirectTarget = true;
				}
				if (hasDirectTarget && target >= function.guestAddress && target < end && (target & 3) == 0) {
					directBranchTargets.push_back(target);
				}
				// A branch in a delay slot is not a supported nested control-flow form.
				if (end - scan >= 8) scan += 4;
			}
		}
		std::sort(directBranchTargets.begin(), directBranchTargets.end());
		directBranchTargets.erase(std::unique(directBranchTargets.begin(), directBranchTargets.end()), directBranchTargets.end());
		size_t translatedInstructionCount = 0;
		bool entryLimitReached = false;
		auto flushBlock = [&]() {
			if (block.instructions.empty()) {
				return;
			}
			if (blocks->size() >= MAX_NATIVE_ENTRIES) {
				entryLimitReached = true;
				block = NativeBlockRecord{};
				return;
			}
			block.guestSize = static_cast<u32>(block.instructions.size() * 4);
			blocks->push_back(std::move(block));
			block = NativeBlockRecord{};
		};

		for (u32 address = function.guestAddress;
			address < translationEnd && translatedInstructionCount < MAX_FUNCTION_INSTRUCTIONS &&
			totalTranslatedInstructions < MAX_TOTAL_NATIVE_INSTRUCTIONS &&
			blocks->size() < MAX_NATIVE_ENTRIES && !entryLimitReached;
			address += 4) {
			if (!HasCodeImageInstruction(image, address)) {
				break;
			}
						const u32 opcode = ReadCodeImageInstruction(image, address);
			const bool memoryInstruction = Internal::IsGuestMemoryInstruction(opcode);
			if (!block.instructions.empty() && std::binary_search(directBranchTargets.begin(), directBranchTargets.end(), address)) {
				flushBlock();
			}

			if (Internal::IsSupportedBranchInstruction(opcode)) {
				if (!block.instructions.empty()) {
					flushBlock();
				}
				if (translationEnd - function.guestAddress < 8 || address > translationEnd - 8 || !HasCodeImageInstruction(image, address + 4)) {
					break;
				}
				const u32 delayOp = ReadCodeImageInstruction(image, address + 4);
				std::ostringstream delayCheck;
				if (Internal::IsGuestMemoryInstruction(delayOp) || Internal::IsSupportedBranchInstruction(delayOp) ||
					!Internal::EmitSimpleAluInstruction(delayOp, 1, delayCheck)) {
					break;
				}
				const int branchCycles = MIPSGetInstructionCycleEstimate(MIPSOpcode(opcode));
				const int delayCycles = MIPSGetInstructionCycleEstimate(MIPSOpcode(delayOp));
				if (branchCycles <= 0 || delayCycles <= 0 || blocks->size() >= MAX_NATIVE_ENTRIES) {
					break;
				}
				NativeBlockRecord branchBlock;
				branchBlock.guestAddress = address;
				branchBlock.guestSize = 8;
				branchBlock.instructions = { opcode, delayOp };
				branchBlock.downcountAmount = branchCycles + delayCycles;
				blocks->push_back(std::move(branchBlock));
				translatedInstructionCount += 2;
				totalTranslatedInstructions += 2;
				address += 4;
				continue;
			}

			// Split before a memory operation. Its native entry must be independently
			// callable so an invalid/MMIO fallback cannot leave earlier instructions committed.
			if (memoryInstruction && !block.instructions.empty()) {
				flushBlock();
				if (entryLimitReached) {
					break;
				}
			}
			if (block.instructions.empty()) {
				block.guestAddress = address;
			}

			std::ostringstream ignored;
			if (!Internal::EmitSimpleAluInstruction(opcode, 0, ignored)) {
				break;
			}
			const int instructionCycles = MIPSGetInstructionCycleEstimate(MIPSOpcode(opcode));
			if (instructionCycles <= 0) {
				break;
			}
			block.instructions.push_back(opcode);
			block.downcountAmount += instructionCycles;
			++translatedInstructionCount;
			++totalTranslatedInstructions;

			if (memoryInstruction) {
				flushBlock();
				if (address <= 0xFFFFFFFFu - 4) {
					block.guestAddress = address + 4;
				}
			}
		}
		flushBlock();
	}

	std::sort(blocks->begin(), blocks->end(), [](const NativeBlockRecord &a, const NativeBlockRecord &b) {
		return a.guestAddress < b.guestAddress;
	});
	// A function analyzer can report overlapping aliases. Keep the earliest, non-overlapping entry.
	std::vector<NativeBlockRecord> nonOverlapping;
	for (NativeBlockRecord &block : *blocks) {
		if (!nonOverlapping.empty()) {
			const NativeBlockRecord &previous = nonOverlapping.back();
			if (block.guestAddress < previous.guestAddress + previous.guestSize) {
				continue;
			}
		}
		nonOverlapping.push_back(std::move(block));
	}
	*blocks = std::move(nonOverlapping);

	if (blocks->empty()) {
		return SetError(error, "No analyzed function starts with the supported straight-line Allegrex integer subset; all entries were left for the ordinary JIT.");
	}
	if (error) error->clear();
	return true;
}



bool ComputeExecutableHashForImage(const std::vector<CodeRange> &ranges,
	const std::vector<CodeImageSegment> &image, std::string *hash, std::string *error) {
	if (!hash) {
		return SetError(error, "The executable image hash output pointer is null.");
	}
	hash->clear();
	if (ranges.empty()) {
		return SetError(error, "No executable ranges were supplied for fingerprinting.");
	}
	if (!ValidateCodeImageSegments(image, error)) return false;

	std::vector<CodeRange> sorted = ranges;
	std::sort(sorted.begin(), sorted.end(), [](const CodeRange &a, const CodeRange &b) {
		if (a.guestAddress != b.guestAddress) return a.guestAddress < b.guestAddress;
		return a.guestSize < b.guestSize;
	});

	uint64_t totalBytes = 0;
	uint64_t previousEnd = 0;
	bool firstRange = true;
	for (const CodeRange &range : sorted) {
		if (range.guestSize < 4 || (range.guestAddress & 3) != 0 || (range.guestSize & 3) != 0 ||
			range.guestAddress > 0xFFFFFFFFu - range.guestSize) {
			return SetError(error, "An executable image range has invalid address or size metadata.");
		}
		const uint64_t rangeEnd = static_cast<uint64_t>(range.guestAddress) + range.guestSize;
		if (!firstRange && static_cast<uint64_t>(range.guestAddress) < previousEnd) {
			return SetError(error, "Executable image ranges overlap or contain duplicate starts.");
		}
		firstRange = false;
		previousEnd = rangeEnd;
		totalBytes += range.guestSize;
		if (totalBytes > 64u * 1024u * 1024u) {
			return SetError(error, "Executable image ranges are too large to fingerprint safely.");
		}
	}

	sha256_context context{};
	sha256_starts(&context);
	for (const CodeRange &range : sorted) {
		const u32 end = range.guestAddress + range.guestSize;
		for (u32 address = range.guestAddress; address < end; address += 4) {
			if (!HasCodeImageInstruction(image, address)) {
				return SetError(error, "An executable image range is not completely present in the supplied image.");
			}
		}

		const u8 metadata[8] = {
			(u8)range.guestAddress, (u8)(range.guestAddress >> 8),
			(u8)(range.guestAddress >> 16), (u8)(range.guestAddress >> 24),
			(u8)range.guestSize, (u8)(range.guestSize >> 8),
			(u8)(range.guestSize >> 16), (u8)(range.guestSize >> 24),
		};
		sha256_update(&context, metadata, sizeof(metadata));

		for (u32 address = range.guestAddress; address < end; address += 4) {
			const u32 instruction = ReadCodeImageInstruction(image, address);
			const u8 bytes[4] = {
				(u8)instruction, (u8)(instruction >> 8),
				(u8)(instruction >> 16), (u8)(instruction >> 24),
			};
			sha256_update(&context, bytes, sizeof(bytes));
		}
	}

	u8 digest[32];
	sha256_finish(&context, digest);
	std::ostringstream out;
	out << std::hex << std::nouppercase << std::setfill('0');
	for (u8 byte : digest) {
		out << std::setw(2) << (unsigned int)byte;
	}
	*hash = out.str();
	if (error) error->clear();
	return true;
}





}  // namespace MIPSComp::AOT
