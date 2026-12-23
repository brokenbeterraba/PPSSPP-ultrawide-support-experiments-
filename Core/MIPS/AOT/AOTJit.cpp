// Copyright (c) 2026 PPSSPP Project contributors.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.
//
// This file is part of PPSSPP and is licensed under GPL-2.0-or-later.

#include "ppsspp_config.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#if PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)
#define NOMINMAX
#include <windows.h>
#elif PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(MACOS)
#include <dlfcn.h>
#endif

#include "Common/CommonTypes.h"
#include "Common/Log.h"
#include "Common/File/FileUtil.h"
#include "Core/Config.h"
#include "Core/Debugger/Breakpoints.h"
#include "Core/Core.h"
#include "Core/CoreTiming.h"
#include "Core/MemMap.h"
#include "Core/MIPS/AOT/AOTJit.h"
#include "Core/MIPS/AOT/AOTModule.h"
#include "Core/MIPS/Interpreter.h"
#include "Core/MIPS/MIPS.h"
#include "Core/MIPS/JitCommon/JitCommon.h"
#include "Core/MIPS/JitCommon/JitBlockCache.h"
#include "Core/HLE/ReplaceTables.h"
#include "Core/Reporting.h"
#include "Core/Util/PathUtil.h"

namespace MIPSComp {
namespace {

constexpr u64 FNV1A64_OFFSET_BASIS = 14695981039346656037ull;
constexpr u64 FNV1A64_PRIME = 1099511628211ull;

static u32 NormalizeGuestAddress(u32 address) {
	return address & 0x3FFFFFFF;
}

static u64 HashGuestCode(const Memory::AddressSpace &space, u32 address, u32 size) {
	const u8 *bytes = space.GetPointerUnchecked(address);
	u64 hash = FNV1A64_OFFSET_BASIS;
	for (u32 i = 0; i < size; ++i) {
		hash ^= bytes[i];
		hash *= FNV1A64_PRIME;
	}
	return hash;
}

static AOTHostArchitecture GetHostArchitecture() {
#if PPSSPP_ARCH(ARM64)
	return AOTHostArchitecture::ARM64;
#elif PPSSPP_ARCH(ARM)
	return AOTHostArchitecture::ARM32;
#elif PPSSPP_ARCH(AMD64)
	return AOTHostArchitecture::X86_64;
#elif PPSSPP_ARCH(X86)
	return AOTHostArchitecture::X86;
#elif PPSSPP_ARCH(RISCV64)
	return AOTHostArchitecture::RISCV64;
#elif PPSSPP_ARCH(LOONGARCH64)
	return AOTHostArchitecture::LOONGARCH64;
#else
	return AOTHostArchitecture::Unknown;
#endif
}

static const char *GetModuleFilename() {
#if PPSSPP_PLATFORM(WINDOWS)
	return "ppsspp-aot.dll";
#elif PPSSPP_PLATFORM(MACOS)
	return "libppsspp-aot.dylib";
#else
	return "libppsspp-aot.so";
#endif
}

static u8 HostReadU8(MIPSState *, u32 address) {
	return Memory::ReadOrException_U8(address);
}

static u16 HostReadU16(MIPSState *, u32 address) {
	return Memory::ReadOrException_U16(address);
}

static u32 HostReadU32(MIPSState *, u32 address) {
	return Memory::ReadOrException_U32(address);
}

static void HostWriteU8(MIPSState *, u32 address, u8 value) {
	Memory::WriteOrException_U8(value, address);
}

static void HostWriteU16(MIPSState *, u32 address, u16 value) {
	Memory::WriteOrException_U16(value, address);
}

static void HostWriteU32(MIPSState *, u32 address, u32 value) {
	Memory::WriteOrException_U32(value, address);
}

static void HostInvalidateICache(MIPSState *mips, u32 address, u32 size) {
	if (mips)
		mips->InvalidateICacheRangeDeferred(address, size, true);
}

struct RuntimeBlock {
	AOTBlockRecord record{};
	std::string name;
	bool checked = false;
	bool sourceMatches = false;
	bool hooksChecked = false;
	bool hasReplacementHook = false;
};

class AOTJit final : public JitInterface {
public:
	explicit AOTJit(MIPSState *mips) : mips_(mips), debugInterface_(*this) {
		// Keep PPSSPP's normal host JIT as the fast fallback for blocks that have
		// not been statically recompiled or whose overlay hash does not match.
		fallbackJit_ = CreateNativeJit(mips_);
		hostAPI_.structSize = sizeof(hostAPI_);
		hostAPI_.abiVersion = AOT_HOST_API_VERSION;
		hostAPI_.readU8 = &HostReadU8;
		hostAPI_.readU16 = &HostReadU16;
		hostAPI_.readU32 = &HostReadU32;
		hostAPI_.writeU8 = &HostWriteU8;
		hostAPI_.writeU16 = &HostWriteU16;
		hostAPI_.writeU32 = &HostWriteU32;
		hostAPI_.invalidateICache = &HostInvalidateICache;
		LoadModule();
	}

	~AOTJit() override {
		UnloadModule();
		delete fallbackJit_;
		fallbackJit_ = nullptr;
	}

	void GetStats(JitStats *stats) const override {
		if (!stats)
			return;
		*stats = {};
		if (fallbackJit_)
			fallbackJit_->GetStats(stats);
		stats->numBlocks += (int)blocks_.size();
		for (const RuntimeBlock &block : blocks_) {
			if (block.checked && block.sourceMatches)
				stats->numValidBlocks++;
		}
	}

	const u8 *GetCodeBase() const override { return fallbackJit_ ? fallbackJit_->GetCodeBase() : nullptr; }
	bool CodeInRange(const u8 *ptr) const override { return fallbackJit_ && fallbackJit_->CodeInRange(ptr); }
	bool DescribeCodePtr(const u8 *ptr, std::string &name) override { return fallbackJit_ && fallbackJit_->DescribeCodePtr(ptr, name); }
	const u8 *GetDispatcher() const override { return fallbackJit_ ? fallbackJit_->GetDispatcher() : nullptr; }
	const u8 *GetCrashHandler() const override { return fallbackJit_ ? fallbackJit_->GetCrashHandler() : nullptr; }
	u32 GetBlockShadowHookValue() const override {
		return fallbackJit_ ? fallbackJit_->GetBlockShadowHookValue() : Memory::BLOCK_SHADOW_HOOK_NO_JIT;
	}

	JitBlockCacheDebugInterface *GetBlockCacheDebugInterface() override {
		return &debugInterface_;
	}

	void InvalidateCacheAt(u32 em_address, int length = 4) override {
		if (length <= 0)
			return;
		const u64 start = NormalizeGuestAddress(em_address);
		const u64 end = start + (u32)length;
		for (RuntimeBlock &block : blocks_) {
			const u64 blockStart = block.record.guestAddress;
			const u64 blockEnd = blockStart + block.record.guestSize;
			if (start < blockEnd && blockStart < end) {
				block.checked = false;
				block.hooksChecked = false;
			}
		}
		if (fallbackJit_)
			fallbackJit_->InvalidateCacheAt(em_address, length);
	}

	void InvalidateCacheExcept(const std::vector<std::pair<u32, u32>> &keep) override {
		for (RuntimeBlock &block : blocks_) {
			const u64 blockStart = block.record.guestAddress;
			const u64 blockEnd = blockStart + block.record.guestSize;
			bool preserved = false;
			for (const auto &range : keep) {
				const u64 keepStart = NormalizeGuestAddress(range.first);
				const u64 keepEnd = keepStart + range.second;
				if (blockStart >= keepStart && blockEnd <= keepEnd) {
					preserved = true;
					break;
				}
			}
			if (!preserved) {
				block.checked = false;
				block.hooksChecked = false;
			}
		}
		if (fallbackJit_)
			fallbackJit_->InvalidateCacheExcept(keep);
	}

	void InvalidateChangedBlocks() override {
		InvalidateAll();
		if (fallbackJit_)
			fallbackJit_->InvalidateChangedBlocks();
	}

	void DoState(PointerWrap &p) override {
		if (fallbackJit_)
			fallbackJit_->DoState(p);
		else
			DoDummyJitState(p, mips_);
	}

	void RunLoopUntil(u64 globalTicks) override {
		(void)globalTicks;
		while (true) {
			RestoreHostRoundingMode();
			CoreTiming::Advance(mips_);
			if (coreState != 0)
				break;

			ApplyHostRoundingMode(mips_);
			RunUntilDowncount();
			RestoreHostRoundingMode();
			if (coreState != 0)
				break;
		}
		RestoreHostRoundingMode();
	}

	void RunDowncount() override {
		ApplyHostRoundingMode(mips_);
		RunUntilDowncount();
		RestoreHostRoundingMode();
	}

	void Compile(u32 em_address) override {
		if (fallbackJit_)
			fallbackJit_->Compile(em_address);
	}

	void ClearCache() override {
		InvalidateAll();
		if (fallbackJit_)
			fallbackJit_->ClearCache();
	}

	void UpdateFCR31() override {
		if (fallbackJit_)
			fallbackJit_->UpdateFCR31();
	}

	void FlushProfile() override {
		if (fallbackJit_)
			fallbackJit_->FlushProfile();
	}

private:
	class DebugInterface final : public JitBlockCacheDebugInterface {
	public:
		explicit DebugInterface(const AOTJit &jit) : jit_(jit) {}

		int GetNumBlocks() const override {
			return (int)jit_.blocks_.size();
		}
		int GetBlockNumberFromStartAddress(u32 address) const override {
			const RuntimeBlock *block = jit_.FindBlock(address);
			return block ? (int)(block - jit_.blocks_.data()) : -1;
		}
		JitBlockDebugInfo GetBlockDebugInfo(int blockNum) const override {
			JitBlockDebugInfo info{};
			if (blockNum >= 0 && blockNum < (int)jit_.blocks_.size()) {
				const RuntimeBlock &block = jit_.blocks_[blockNum];
				info.originalAddress = block.record.guestAddress;
				if (!block.name.empty())
					info.targetDisasm.push_back("AOT native: " + block.name);
			}
			return info;
		}
		JitBlockMeta GetBlockMeta(int blockNum) const override {
			JitBlockMeta meta{};
			if (blockNum >= 0 && blockNum < (int)jit_.blocks_.size()) {
				const RuntimeBlock &block = jit_.blocks_[blockNum];
				meta.valid = block.checked && block.sourceMatches;
				meta.addr = block.record.guestAddress;
				meta.sizeInBytes = block.record.guestSize;
			}
			return meta;
		}
		JitBlockProfileStats GetBlockProfileStats(int) const override {
			return {};
		}
		void ComputeStats(BlockCacheStats &stats) const override {
			stats = {};
			stats.numBlocks = (int)jit_.blocks_.size();
		}
		bool IsValidBlock(int blockNum) const override {
			return blockNum >= 0 && blockNum < (int)jit_.blocks_.size() &&
				jit_.blocks_[blockNum].checked && jit_.blocks_[blockNum].sourceMatches;
		}

	private:
		const AOTJit &jit_;
	};

	void InvalidateAll() {
		for (RuntimeBlock &block : blocks_) {
			block.checked = false;
			block.hooksChecked = false;
		}
	}

	const RuntimeBlock *FindBlock(u32 address) const {
		const u32 normalized = NormalizeGuestAddress(address);
		auto it = std::lower_bound(blocks_.begin(), blocks_.end(), normalized,
			[](const RuntimeBlock &block, u32 target) {
				return block.record.guestAddress < target;
			});
		if (it == blocks_.end() || it->record.guestAddress != normalized)
			return nullptr;
		return &*it;
	}

	RuntimeBlock *FindBlock(u32 address) {
		return const_cast<RuntimeBlock *>(static_cast<const AOTJit *>(this)->FindBlock(address));
	}

	bool HasReplacementHook(RuntimeBlock &block) {
		// Replacement installation/removal queues an I-cache invalidation at the hook
		// address. Cache the scan so a large native block does not walk every instruction
		// on every dispatch; the invalidation path resets this result before the next run.
		if (!block.hooksChecked) {
			block.hooksChecked = true;
			block.hasReplacementHook = false;
			const u32 end = block.record.guestAddress + block.record.guestSize;
			for (u32 address = block.record.guestAddress; address < end; address += 4) {
				if (Replacement_IsHooked(address)) {
					block.hasReplacementHook = true;
					break;
				}
			}
		}
		return block.hasReplacementHook;
	}

	bool ValidateBlock(RuntimeBlock &block) {
		if (!block.checked) {
			block.checked = true;
			block.sourceMatches = Memory::IsValidRange(block.record.guestAddress, block.record.guestSize) &&
				HashGuestCode(*mips_->space, block.record.guestAddress, block.record.guestSize) == block.record.sourceHash;
			if (!block.sourceMatches) {
				WARN_LOG(Log::JIT, "AOT: guest code hash mismatch at %08x (%s); using PPSSPP JIT fallback",
					block.record.guestAddress, block.name.c_str());
			}
		}
		return block.sourceMatches;
	}

	void ExecuteOneStep() {
		const int cycles = MIPS_InterpretSingleStep(mips_);
		mips_->downcount -= cycles;
		mips_->r[0] = 0;
	}

	void RunUntilDowncount() {
		while (mips_->downcount >= 0 && coreState == 0) {
			if (!mips_->space->IsValid4AlignedAddress(mips_->pc)) {
				const u32 badPC = mips_->pc;
				RestoreHostRoundingMode();
				Core_ExecException(badPC, badPC, ExecExceptionType::JUMP);
				return;
			}

			// The module table stores canonical guest addresses, while the live PC may
			// use a PSP mirror (for example, cached kernel space at 0x88xxxxxx).
			// Normalize only for lookup; keep mips_->pc unchanged for execution,
			// privilege checks, and debugger breakpoints.
			const u32 guestPC = NormalizeGuestAddress(mips_->pc);
			auto first = std::lower_bound(blocks_.begin(), blocks_.end(), guestPC,
				[](const RuntimeBlock &block, u32 target) {
					return block.record.guestAddress < target;
				});
			auto last = std::upper_bound(first, blocks_.end(), guestPC,
				[](u32 target, const RuntimeBlock &block) {
					return target < block.record.guestAddress;
				});
			bool executedNative = false;
			for (auto it = first; it != last; ++it) {
				RuntimeBlock &block = *it;
				// Native blocks do not yet contain dynamic debugger instrumentation.
				// Keep single-step, memory-watchpoint, register-watchpoint and breakpoint
				// behavior correct by routing those sessions through the interpreter.
				if (g_breakpoints.HasMemChecks() || g_breakpoints.HasRegBreakpoints() ||
					g_breakpoints.RangeContainsBreakPoint(mips_->pc, block.record.guestSize))
					continue;
				if (HasReplacementHook(block) || !ValidateBlock(block))
					continue;

				u32 nextPC = mips_->pc;
				const s32 cycles = block.record.execute(mips_, &hostAPI_, &nextPC);
				if (coreState != 0)
					return;
				if (cycles > 0) {
					mips_->pc = nextPC;
					mips_->downcount -= cycles;
					mips_->r[0] = 0;
					executedNative = true;
					break;
				}
				// A declined variant must leave guest state untouched; another overlay
				// variant at this same PC may still match the bytes in guest memory.
			}
			if (executedNative)
				continue;

			// Let PPSSPP's existing JIT/IR backend handle the rest of this timing
			// slice. Unsupported or uncovered blocks stay fast instead of falling
			// back to one interpreted Allegrex instruction per dispatch.
			if (fallbackJit_) {
				RestoreHostRoundingMode();
				fallbackJit_->RunDowncount();
				ApplyHostRoundingMode(mips_);
				return;
			}
			ExecuteOneStep();
		}
	}

	bool LoadModule() {
		if (loadAttempted_)
			return moduleLoaded_;
		loadAttempted_ = true;

		if (!AOTJitSupported() || mips_->IsMediaEngine())
			return false;

		const std::string gameID = g_Config.GetGameID();
		if (gameID.empty() || !IsSafePathComponent(gameID))
			return false;

		Path moduleDirectory = GetSysDirectory(DIRECTORY_CACHE) / "AOT" / gameID;
		if (!File::CreateFullPath(moduleDirectory)) {
			WARN_LOG(Log::JIT, "AOT: unable to create module directory '%s'", moduleDirectory.c_str());
			return false;
		}
		const Path modulePath = moduleDirectory / GetModuleFilename();
		if (!File::Exists(modulePath)) {
			INFO_LOG(Log::JIT, "AOT: no native module installed for %s; normal PPSSPP JIT fallback is active", gameID.c_str());
			return false;
		}

		AOTGetModuleFunction getModule = nullptr;
#if PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)
		libraryHandle_ = (void *)LoadLibraryA(modulePath.c_str());
		if (!libraryHandle_) {
			WARN_LOG(Log::JIT, "AOT: LoadLibrary failed for '%s' (error %lu)", modulePath.c_str(), (unsigned long)GetLastError());
			return false;
		}
		getModule = reinterpret_cast<AOTGetModuleFunction>(GetProcAddress((HMODULE)libraryHandle_, "ppsspp_aot_get_module_v1"));
#elif PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(MACOS)
		libraryHandle_ = dlopen(modulePath.c_str(), RTLD_NOW | RTLD_LOCAL);
		if (!libraryHandle_) {
			const char *error = dlerror();
			WARN_LOG(Log::JIT, "AOT: dlopen failed for '%s': %s", modulePath.c_str(), error ? error : "unknown error");
			return false;
		}
		getModule = reinterpret_cast<AOTGetModuleFunction>(dlsym(libraryHandle_, "ppsspp_aot_get_module_v1"));
#else
		return false;
#endif
		if (!getModule) {
			WARN_LOG(Log::JIT, "AOT: module has no ppsspp_aot_get_module_v1 entry point");
			UnloadModule();
			return false;
		}

		const AOTModuleDescriptor *descriptor = getModule();
		if (!ValidateDescriptor(descriptor, gameID)) {
			UnloadModule();
			return false;
		}

		blocks_.reserve(descriptor->blockCount);
		for (u32 i = 0; i < descriptor->blockCount; ++i) {
			RuntimeBlock block{};
			block.record = descriptor->blocks[i];
			block.name = block.record.name ? block.record.name : "";
			block.record.name = nullptr;
			blocks_.push_back(std::move(block));
		}
		moduleLoaded_ = true;
		INFO_LOG(Log::JIT, "AOT: loaded %u native blocks for %s (%s)", descriptor->blockCount,
			gameID.c_str(), modulePath.c_str());
		return true;
	}

	bool ValidateDescriptor(const AOTModuleDescriptor *descriptor, const std::string &gameID) const {
		if (!descriptor || descriptor->magic != AOT_MODULE_MAGIC ||
			descriptor->abiVersion != AOT_MODULE_ABI_VERSION ||
			descriptor->structSize < sizeof(AOTModuleDescriptor)) {
			WARN_LOG(Log::JIT, "AOT: invalid module header or ABI");
			return false;
		}
		if (descriptor->targetArchitecture != (u32)GetHostArchitecture()) {
			WARN_LOG(Log::JIT, "AOT: module architecture does not match this PPSSPP build");
			return false;
		}
		if (!descriptor->gameID || gameID != descriptor->gameID) {
			WARN_LOG(Log::JIT, "AOT: module Game ID does not match the running game");
			return false;
		}
		if (!descriptor->ppssppVersion || std::string(PPSSPP_GIT_VERSION) != descriptor->ppssppVersion) {
			WARN_LOG(Log::JIT, "AOT: module was built for a different PPSSPP revision");
			return false;
		}
		if (descriptor->blockCount > AOT_MAX_MODULE_BLOCKS ||
			(descriptor->blockCount != 0 && !descriptor->blocks)) {
			WARN_LOG(Log::JIT, "AOT: invalid native block table");
			return false;
		}

		u32 previousAddress = 0;
		u64 previousEnd = 0;
		for (u32 i = 0; i < descriptor->blockCount; ++i) {
			const AOTBlockRecord &block = descriptor->blocks[i];
			const u64 start = block.guestAddress;
			const u64 end = start + block.guestSize;
			const bool sameAddressVariant = i != 0 && start == previousAddress;
			if ((block.guestAddress & 0x3) != 0 ||
				block.guestAddress != NormalizeGuestAddress(block.guestAddress) ||
				block.guestSize < 4 || block.guestSize > AOT_MAX_BLOCK_SIZE ||
				(block.guestSize & 0x3) != 0 || end > 0x40000000ull ||
				!block.execute || (i != 0 && (start < previousAddress || (!sameAddressVariant && start < previousEnd)))) {
				WARN_LOG(Log::JIT, "AOT: invalid, overlapping, or unsorted block record at index %u", i);
				return false;
			}
			// Duplicate guest addresses are intentional: one PSP address may host
			// different PRX/overlay versions over the lifetime of a game session.
			// Dispatch tests their guest-code hashes against the currently loaded image.
			previousAddress = block.guestAddress;
			previousEnd = sameAddressVariant ? std::max(previousEnd, end) : end;
		}
		return true;
	}

	void UnloadModule() {
#if PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)
		if (libraryHandle_)
			FreeLibrary((HMODULE)libraryHandle_);
#elif PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(MACOS)
		if (libraryHandle_)
			dlclose(libraryHandle_);
#endif
		libraryHandle_ = nullptr;
		blocks_.clear();
		moduleLoaded_ = false;
	}

	MIPSState *mips_;
	JitInterface *fallbackJit_ = nullptr;
	AOTHostAPI hostAPI_{};
	std::vector<RuntimeBlock> blocks_;
	DebugInterface debugInterface_;
	void *libraryHandle_ = nullptr;
	bool loadAttempted_ = false;
	bool moduleLoaded_ = false;
};

}  // namespace

bool AOTJitSupported() {
#if (PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)) || PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(MACOS)
	return GetHostArchitecture() != AOTHostArchitecture::Unknown;
#else
	return false;
#endif
}

JitInterface *CreateAOTJit(MIPSState *mipsState) {
	return new AOTJit(mipsState);
}

}  // namespace MIPSComp
