// Copyright (c) 2026 PPSSPP Project.
// This program is free software: you can redistribute it and/or modify it
// under the terms of the GNU General Public License version 2.0 or later.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "Common/File/Path.h"
#include "Core/MIPS/AOT/AOTModule.h"

namespace MIPSComp::AOT {

// A translated entry returns to the PPSSPP CPU dispatcher at every block boundary.
// FALLBACK must leave the guest state in a form the existing CPU core can resume.
enum class NativeEntryResult : uint32_t {
	CompletedBlock = 0,
	Fallback = 1,
	Exception = 2,
};

// Validated host memory operations are passed as callbacks. Generated modules must not
// directly reference private PPSSPP globals or inline AddressSpace implementation symbols.
struct NativeRuntimeAPIv1 {
	uint32_t structSize;
	bool (*readU8)(void *mipsState, uint32_t address, uint32_t *value);
	bool (*readU16)(void *mipsState, uint32_t address, uint32_t *value);
	bool (*readU32)(void *mipsState, uint32_t address, uint32_t *value);
	bool (*writeU8)(void *mipsState, uint32_t address, uint32_t value);
	bool (*writeU16)(void *mipsState, uint32_t address, uint32_t value);
	bool (*writeU32)(void *mipsState, uint32_t address, uint32_t value);
};

// ABI v2 passes this table explicitly at every native block entry.
using NativeFunction = NativeEntryResult (*)(void *mipsState, const NativeRuntimeAPIv1 *runtime);
const NativeRuntimeAPIv1 *GetNativeRuntimeAPIv1();

struct NativeFunctionEntryV1 {
	uint32_t guestAddress;
	uint32_t guestSize;
	NativeFunction entry;
};

struct NativeModuleDescriptorV1 {
	uint32_t structSize;
	uint32_t abiVersion;
	uint32_t architecture;
	const char *gameID;
	const char *executableHash;
	const char *translatorVersion;
	const char *projectRevision;
	const NativeFunctionEntryV1 *entries;
	uint32_t entryCount;
};

using GetNativeModuleDescriptorV1 = const NativeModuleDescriptorV1 *(*)();
constexpr const char *NATIVE_MODULE_DESCRIPTOR_SYMBOL = "ppsspp_aot_get_module_v1";
constexpr uint32_t MAX_NATIVE_FUNCTION_ENTRIES = 65536;

// Validates the module manifest without loading executable code.
bool ValidateNativeModuleDescriptor(const NativeModuleDescriptorV1 *descriptor, const ModuleIdentity &expected, std::string *error = nullptr);
// Returns whether a guest code invalidation intersects any translated entry in the module.
bool NativeModuleOverlapsCodeRange(const NativeModuleDescriptorV1 *descriptor, uint32_t address, uint32_t size);

class LoadedNativeModule {
public:
	LoadedNativeModule() = default;
	~LoadedNativeModule();
	LoadedNativeModule(const LoadedNativeModule &) = delete;
	LoadedNativeModule &operator=(const LoadedNativeModule &) = delete;

	bool Load(const Path &nativeModulePath, const ModuleIdentity &expected, std::string *error = nullptr);
	void Unload();
	bool IsLoaded() const { return libraryHandle_ != nullptr && descriptor_ != nullptr; }
	const NativeModuleDescriptorV1 *Descriptor() const { return descriptor_; }
	const NativeFunctionEntryV1 *FindFunction(uint32_t guestAddress) const;

private:
	void *libraryHandle_ = nullptr;
	const NativeModuleDescriptorV1 *descriptor_ = nullptr;
	// The dispatcher commonly revisits the same AOT entry in loops. Cache the last
	// lookup to avoid a binary search on every iteration. Cleared before module unload.
	mutable uint32_t lastLookupAddress_ = 0xFFFFFFFFu;
	mutable const NativeFunctionEntryV1 *lastLookupEntry_ = nullptr;
};

}  // namespace MIPSComp::AOT

// Loading a native module executes code with PPSSPP's process permissions. Only load modules built from trusted source.
// Add this to a generated module's descriptor getter definition.
#if defined(_WIN32)
#define PPSSPP_AOT_MODULE_EXPORT extern "C" __declspec(dllexport)
#else
#define PPSSPP_AOT_MODULE_EXPORT extern "C" __attribute__((visibility("default")))
#endif
