#include "ppsspp_config.h"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <sstream>

#include "Common/Crypto/sha256.h"
#include "Core/MemMap.h"
#include "Core/MIPS/AOT/AOTRuntimeHash.h"

namespace MIPSComp::AOT {

static bool SetRuntimeHashError(std::string *error, const char *message) {
	if (error) *error = message;
	return false;
}

bool ComputeExecutableHashForRanges(const std::vector<CodeRange> &ranges, std::string *hash, std::string *error) {
	if (!hash) {
		return SetRuntimeHashError(error, "The executable hash output pointer is null.");
	}
	hash->clear();
	if (!Memory::IsActive() || ranges.empty()) {
		return SetRuntimeHashError(error, "Loaded PSP memory and at least one code range are required to fingerprint native entries.");
	}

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
			return SetRuntimeHashError(error, "A native code range has invalid address or size metadata.");
		}
		const uint64_t rangeEnd = static_cast<uint64_t>(range.guestAddress) + range.guestSize;
		if (!firstRange && static_cast<uint64_t>(range.guestAddress) < previousEnd) {
			return SetRuntimeHashError(error, "Executable code ranges overlap or contain duplicate starts.");
		}
		firstRange = false;
		previousEnd = rangeEnd;
		totalBytes += range.guestSize;
		if (totalBytes > 64u * 1024u * 1024u) {
			return SetRuntimeHashError(error, "The native code ranges are too large to fingerprint safely.");
		}
	}

	sha256_context context{};
	sha256_starts(&context);
	for (const CodeRange &range : sorted) {
		const u32 end = range.guestAddress + range.guestSize;
		for (u32 address = range.guestAddress; address < end; address += 4) {
			if (!Memory::IsValid4AlignedAddress(address)) {
				return SetRuntimeHashError(error, "A native code range contains an unmapped PSP instruction address.");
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
			const u32 instruction = Memory::ReadUnchecked_Instruction(address).encoding;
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
