#include "ppsspp_config.h"

#include <algorithm>
#include <cstring>

#if PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(MAC)
#include <dlfcn.h>
#endif

#include "Core/MIPS/AOT/AOTNativeModule.h"
#include "Core/MIPS/AOT/AOTAnalysis.h"
#include "Core/MIPS/MIPS.h"

namespace MIPSComp::AOT {

static bool RuntimeReadU8(void *opaque, uint32_t address, uint32_t *value) {
	MIPSState *mips = static_cast<MIPSState *>(opaque);
	if (!mips || !mips->space || !value || !mips->space->IsValidAddress(address)) return false;
	*value = mips->space->ReadUnchecked_U8(address);
	return true;
}

static bool RuntimeReadU16(void *opaque, uint32_t address, uint32_t *value) {
	MIPSState *mips = static_cast<MIPSState *>(opaque);
	if (!mips || !mips->space || !value || !mips->space->IsValid2AlignedAddress(address)) return false;
	*value = mips->space->ReadUnchecked_U16(address);
	return true;
}

static bool RuntimeReadU32(void *opaque, uint32_t address, uint32_t *value) {
	MIPSState *mips = static_cast<MIPSState *>(opaque);
	if (!mips || !mips->space || !value || !mips->space->IsValid4AlignedAddress(address)) return false;
	*value = mips->space->ReadUnchecked_U32(address);
	return true;
}

static bool RuntimeWriteU8(void *opaque, uint32_t address, uint32_t value) {
	MIPSState *mips = static_cast<MIPSState *>(opaque);
	if (!mips || !mips->space || !mips->space->IsValidAddress(address)) return false;
	mips->space->WriteUnchecked_U8(static_cast<u8>(value), address);
	return true;
}

static bool RuntimeWriteU16(void *opaque, uint32_t address, uint32_t value) {
	MIPSState *mips = static_cast<MIPSState *>(opaque);
	if (!mips || !mips->space || !mips->space->IsValid2AlignedAddress(address)) return false;
	mips->space->WriteUnchecked_U16(static_cast<u16>(value), address);
	return true;
}

static bool RuntimeWriteU32(void *opaque, uint32_t address, uint32_t value) {
	MIPSState *mips = static_cast<MIPSState *>(opaque);
	if (!mips || !mips->space || !mips->space->IsValid4AlignedAddress(address)) return false;
	mips->space->WriteUnchecked_U32(value, address);
	return true;
}

const NativeRuntimeAPIv1 *GetNativeRuntimeAPIv1() {
	static const NativeRuntimeAPIv1 api = {
		sizeof(NativeRuntimeAPIv1),
		&RuntimeReadU8,
		&RuntimeReadU16,
		&RuntimeReadU32,
		&RuntimeWriteU8,
		&RuntimeWriteU16,
		&RuntimeWriteU32,
	};
	return &api;
}

static bool SetError(std::string *error, const char *message) {
	if (error) {
		*error = message;
	}
	return false;
}

static bool SameString(const char *moduleValue, const std::string &expected) {
	return moduleValue && expected == moduleValue;
}

static bool ValidateNativeModuleTable(const NativeModuleDescriptorV1 *descriptor, std::string *error) {
	if (!descriptor) {
		return SetError(error, "The native module returned a null descriptor.");
	}
	if (descriptor->structSize < sizeof(NativeModuleDescriptorV1)) {
		return SetError(error, "The native module descriptor is smaller than ABI v1 requires.");
	}
	if (descriptor->abiVersion != ModuleIdentity::CURRENT_ABI_VERSION) {
		return SetError(error, "The native module ABI version does not match PPSSPP.");
	}
	if (descriptor->entryCount == 0 || descriptor->entryCount > MAX_NATIVE_FUNCTION_ENTRIES || !descriptor->entries) {
		return SetError(error, "The native module has an empty, oversized, or missing function table.");
	}

	uint64_t previousEnd = 0;
	for (uint32_t i = 0; i < descriptor->entryCount; ++i) {
		const NativeFunctionEntryV1 &entry = descriptor->entries[i];
		if ((entry.guestAddress & 3) != 0 || entry.guestSize == 0 || (entry.guestSize & 3) != 0 ||
			entry.guestAddress > 0xFFFFFFFFu - entry.guestSize || !entry.entry) {
			return SetError(error, "The native module contains an invalid guest function record.");
		}
		const uint64_t entryEnd = static_cast<uint64_t>(entry.guestAddress) + entry.guestSize;
		if (i > 0 && static_cast<uint64_t>(entry.guestAddress) < previousEnd) {
			return SetError(error, "The native module function table must be sorted and contain no overlapping guest ranges.");
		}
		previousEnd = entryEnd;
	}
	return true;
}

bool NativeModuleOverlapsCodeRange(const NativeModuleDescriptorV1 *descriptor, uint32_t address, uint32_t size) {
	if (!descriptor || !descriptor->entries || descriptor->entryCount == 0 ||
		descriptor->entryCount > MAX_NATIVE_FUNCTION_ENTRIES || size == 0) {
		return false;
	}

	const uint64_t rangeStart = address;
	const uint64_t rangeEnd = rangeStart + static_cast<uint64_t>(size);
	for (uint32_t i = 0; i < descriptor->entryCount; ++i) {
		const NativeFunctionEntryV1 &entry = descriptor->entries[i];
		const uint64_t entryStart = entry.guestAddress;
		const uint64_t entryEnd = entryStart + static_cast<uint64_t>(entry.guestSize);
		if (rangeStart < entryEnd && entryStart < rangeEnd) {
			return true;
		}
	}
	return false;
}

bool ValidateNativeModuleDescriptor(const NativeModuleDescriptorV1 *descriptor, const ModuleIdentity &expected, std::string *error) {
	if (!IsIdentityComplete(expected) || !IsCompatibleWithHost(expected)) {
		return SetError(error, "The expected module identity is incomplete or incompatible with this host.");
	}
	if (!ValidateNativeModuleTable(descriptor, error)) {
		return false;
	}
	if (descriptor->abiVersion != expected.abiVersion ||
		descriptor->architecture != static_cast<uint32_t>(expected.architecture)) {
		return SetError(error, "The native module ABI version or architecture does not match this host.");
	}
	if (!SameString(descriptor->gameID, expected.gameID) ||
		!SameString(descriptor->executableHash, expected.executableHash) ||
		!SameString(descriptor->translatorVersion, expected.translatorVersion) ||
		!SameString(descriptor->projectRevision, expected.projectRevision)) {
		return SetError(error, "The native module identity does not match the currently loaded game project.");
	}

	if (error) error->clear();
	return true;
}

LoadedNativeModule::~LoadedNativeModule() {
	Unload();
}

void LoadedNativeModule::Unload() {
	// The cached entry points into the shared library; clear it before dlclose/FreeLibrary.
	lastLookupAddress_ = 0xFFFFFFFFu;
	lastLookupEntry_ = nullptr;
	descriptor_ = nullptr;
	if (!libraryHandle_) {
		return;
	}
#if PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)
	FreeLibrary(reinterpret_cast<HMODULE>(libraryHandle_));
#elif PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(MAC)
	dlclose(libraryHandle_);
#endif
	libraryHandle_ = nullptr;
}

bool LoadedNativeModule::Load(const Path &nativeModulePath, const ModuleIdentity &expected, std::string *error) {
	Unload();
	if (expected.abiVersion != ModuleIdentity::CURRENT_ABI_VERSION || !IsCompatibleWithHost(expected) ||
		expected.gameID.empty() || expected.translatorVersion.empty() || expected.projectRevision.empty()) {
		return SetError(error, "Refusing to load a native module with incomplete or incompatible game/host identity.");
	}

	GetNativeModuleDescriptorV1 getDescriptor = nullptr;
#if PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)
	const std::wstring widePath = nativeModulePath.ToWString();
	HMODULE library = LoadLibraryW(widePath.c_str());
	if (!library) {
		return SetError(error, "Windows could not load the native AOT module library.");
	}
	libraryHandle_ = reinterpret_cast<void *>(library);
	getDescriptor = reinterpret_cast<GetNativeModuleDescriptorV1>(GetProcAddress(library, NATIVE_MODULE_DESCRIPTOR_SYMBOL));
#elif PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(LINUX) || PPSSPP_PLATFORM(MAC)
	const std::string path = nativeModulePath.ToCString();
	libraryHandle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
	if (!libraryHandle_) {
		const char *loadError = dlerror();
		return SetError(error, loadError ? loadError : "The host dynamic loader could not open the native AOT module.");
	}
	getDescriptor = reinterpret_cast<GetNativeModuleDescriptorV1>(dlsym(libraryHandle_, NATIVE_MODULE_DESCRIPTOR_SYMBOL));
#else
	(void)nativeModulePath;
	return SetError(error, "Dynamic native AOT modules are not supported on this platform.");
#endif

	if (!getDescriptor) {
		Unload();
		return SetError(error, "The native module does not export ppsspp_aot_get_module_v1.");
	}

	descriptor_ = getDescriptor();
	if (!ValidateNativeModuleTable(descriptor_, error)) {
		Unload();
		return false;
	}
	if (descriptor_->architecture != static_cast<uint32_t>(expected.architecture) ||
		!SameString(descriptor_->gameID, expected.gameID) ||
		!SameString(descriptor_->translatorVersion, expected.translatorVersion) ||
		!SameString(descriptor_->projectRevision, expected.projectRevision)) {
		Unload();
		return SetError(error, "The selected module targets a different game, architecture, translator, or project revision.");
	}

	std::vector<CodeRange> ranges;
	ranges.reserve(descriptor_->entryCount);
	for (uint32_t i = 0; i < descriptor_->entryCount; ++i) {
		ranges.push_back({ descriptor_->entries[i].guestAddress, descriptor_->entries[i].guestSize });
	}
	std::string currentCodeHash;
	if (!ComputeExecutableHashForRanges(ranges, &currentCodeHash, error)) {
		Unload();
		return false;
	}
	if (!expected.executableHash.empty() && expected.executableHash != currentCodeHash) {
		Unload();
		return SetError(error, "The selected AOT module does not match the code currently loaded in PSP memory.");
	}

	ModuleIdentity resolvedIdentity = expected;
	resolvedIdentity.executableHash = currentCodeHash;
	if (!ValidateNativeModuleDescriptor(descriptor_, resolvedIdentity, error)) {
		Unload();
		return false;
	}
	return true;
}

const NativeFunctionEntryV1 *LoadedNativeModule::FindFunction(uint32_t guestAddress) const {
	if (!IsLoaded()) {
		return nullptr;
	}
	if (guestAddress == lastLookupAddress_) {
		return lastLookupEntry_;
	}
	const NativeFunctionEntryV1 *begin = descriptor_->entries;
	const NativeFunctionEntryV1 *end = begin + descriptor_->entryCount;
	const NativeFunctionEntryV1 *found = std::lower_bound(begin, end, guestAddress,
		[](const NativeFunctionEntryV1 &entry, uint32_t address) {
			return entry.guestAddress < address;
		});
	lastLookupAddress_ = guestAddress;
	lastLookupEntry_ = found != end && found->guestAddress == guestAddress ? found : nullptr;
	return lastLookupEntry_;
}

}  // namespace MIPSComp::AOT
