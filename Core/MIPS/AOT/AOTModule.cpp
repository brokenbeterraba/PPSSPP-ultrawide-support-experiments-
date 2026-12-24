#include "ppsspp_config.h"

#include "Core/MIPS/AOT/AOTModule.h"

namespace MIPSComp::AOT {

HostArchitecture GetHostArchitecture() {
#if defined(__aarch64__) || defined(_M_ARM64)
	return HostArchitecture::ARM64;
#elif defined(__arm__) || defined(_M_ARM)
	return HostArchitecture::ARM32;
#elif defined(__x86_64__) || defined(_M_X64)
	return HostArchitecture::X86_64;
#elif defined(__i386__) || defined(_M_IX86)
	return HostArchitecture::X86;
#elif defined(__riscv) && __riscv_xlen == 64
	return HostArchitecture::RiscV64;
#elif defined(__loongarch64)
	return HostArchitecture::LoongArch64;
#else
	return HostArchitecture::Unknown;
#endif
}

const char *HostArchitectureName(HostArchitecture architecture) {
	switch (architecture) {
	case HostArchitecture::ARM32: return "arm32";
	case HostArchitecture::ARM64: return "arm64";
	case HostArchitecture::X86: return "x86";
	case HostArchitecture::X86_64: return "x86_64";
	case HostArchitecture::RiscV64: return "riscv64";
	case HostArchitecture::LoongArch64: return "loongarch64";
	default: return "unknown";
	}
}

bool IsIdentityComplete(const ModuleIdentity &identity) {
	return identity.abiVersion == ModuleIdentity::CURRENT_ABI_VERSION &&
		identity.architecture != HostArchitecture::Unknown &&
		!identity.gameID.empty() &&
		!identity.executableHash.empty() &&
		!identity.translatorVersion.empty() &&
		!identity.projectRevision.empty();
}

bool IsCompatibleWithHost(const ModuleIdentity &identity) {
	// Import requests may omit the executable hash: the loader derives it from the module's
	// declared guest ranges and compares that live-memory fingerprint with the module descriptor.
	return identity.abiVersion == ModuleIdentity::CURRENT_ABI_VERSION &&
		identity.architecture != HostArchitecture::Unknown &&
		identity.architecture == GetHostArchitecture() &&
		!identity.gameID.empty() &&
		!identity.translatorVersion.empty() &&
		!identity.projectRevision.empty();
}

}  // namespace MIPSComp::AOT
