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

namespace MIPSComp::AOT {

static bool SetError(std::string *error, const char *message) {
	if (error) {
		*error = message;
	}
	return false;
}

static bool SameString(const char *moduleValue, const std::string &expected) {
	return moduleValue && expected == moduleValue;
}

bool ValidateNativeModuleDescriptor(const NativeModuleDescriptorV1 *descriptor, const ModuleIdentity &expected, std::string *error) {
	if (!IsIdentityComplete(expected) || !IsCompatibleWithHost(expected)) {
		return SetError(error, "The expected module identity is incomplete or incompatible with this host.");
	}
	if (!descriptor) {
		return SetError(error, "The native module returned a null descriptor.");
	}
	if (descriptor->structSize < sizeof(NativeModuleDescriptorV1)) {
		return SetError(error, "The native module descriptor is smaller than ABI v1 requires.");
	}
	if (descriptor->abiVersion != expected.abiVersion || descriptor->abiVersion != ModuleIdentity::CURRENT_ABI_VERSION) {
		return SetError(error, "The native module ABI version does not match PPSSPP.");
	}
	if (descriptor->architecture != static_cast<uint32_t>(expected.architecture)) {
		return SetError(error, "The native module was compiled for a different host architecture.");
	}
	if (!SameString(descriptor->gameID, expected.gameID) ||
		!SameString(descriptor->executableHash, expected.executableHash) ||
		!SameString(descriptor->translatorVersion, expected.translatorVersion) ||
		!SameString(descriptor->projectRevision, expected.projectRevision)) {
		return SetError(error, "The native module identity does not match the currently loaded game project.");
	}
	if (descriptor->entryCount == 0 || descriptor->entryCount > MAX_NATIVE_FUNCTION_ENTRIES || !descriptor->entries) {
		return SetError(error, "The native module has an empty, oversized, or missing function table.");
	}

	uint32_t previousAddress = 0;
	for (uint32_t i = 0; i < descriptor->entryCount; ++i) {
		const NativeFunctionEntryV1 &entry = descriptor->entries[i];
		if ((entry.guestAddress & 3) != 0 || entry.guestSize == 0 || (entry.guestSize & 3) != 0 ||
			entry.guestAddress > 0xFFFFFFFFu - entry.guestSize || !entry.entry) {
			return SetError(error, "The native module contains an invalid guest function record.");
		}
		if (i > 0 && entry.guestAddress <= previousAddress) {
			return SetError(error, "The native module function table must be strictly sorted by guest address.");
		}
		previousAddress = entry.guestAddress;
	}

	if (error) {
		error->clear();
	}
	return true;
}

LoadedNativeModule::~LoadedNativeModule() {
	Unload();
}

void LoadedNativeModule::Unload() {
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
	if (!IsIdentityComplete(expected) || !IsCompatibleWithHost(expected)) {
		return SetError(error, "Refusing to load a native module without a complete identity compatible with this host.");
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
	if (!ValidateNativeModuleDescriptor(descriptor_, expected, error)) {
		Unload();
		return false;
	}
	return true;
}

const NativeFunctionEntryV1 *LoadedNativeModule::FindFunction(uint32_t guestAddress) const {
	if (!IsLoaded()) {
		return nullptr;
	}
	const NativeFunctionEntryV1 *begin = descriptor_->entries;
	const NativeFunctionEntryV1 *end = begin + descriptor_->entryCount;
	const NativeFunctionEntryV1 *found = std::lower_bound(begin, end, guestAddress,
		[](const NativeFunctionEntryV1 &entry, uint32_t address) {
			return entry.guestAddress < address;
		});
	return found != end && found->guestAddress == guestAddress ? found : nullptr;
}

}  // namespace MIPSComp::AOT
