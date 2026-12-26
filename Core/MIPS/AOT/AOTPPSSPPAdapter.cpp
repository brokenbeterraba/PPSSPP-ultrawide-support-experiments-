#include "ppsspp_config.h"

#include <algorithm>
#include <utility>

#include "Core/MemMap.h"
#include "Core/MIPS/AOT/AOTTranslator.h"

namespace MIPSComp::AOT {

static bool SetAdapterError(std::string *error, const char *message) {
	if (error) *error = message;
	return false;
}

bool TranslateStraightLinePrefixes(const FunctionInventory &inventory, std::vector<NativeBlockRecord> *blocks, std::string *error) {
	if (!blocks) {
		return SetAdapterError(error, "The native block output pointer is null.");
	}
	blocks->clear();
	if (!Memory::IsActive()) {
		return SetAdapterError(error, "PSP memory is not initialized.");
	}

	// Compatibility adapter for callers still operating inside PPSSPP. The offline builder
	// should call TranslateCodeImage() directly with executable segments from its file reader.
	std::vector<CodeRange> ranges;
	ranges.reserve(inventory.functions.size());
	for (const FunctionRecord &function : inventory.functions) {
		if (function.size == 0 || (function.guestAddress & 3) != 0 || (function.size & 3) != 0 ||
			function.guestAddress > 0xFFFFFFFFu - function.size) {
			continue;
		}
		ranges.push_back({ function.guestAddress, function.size });
	}
	std::sort(ranges.begin(), ranges.end(), [](const CodeRange &a, const CodeRange &b) {
		return a.guestAddress < b.guestAddress;
	});

	std::vector<CodeImageSegment> image;
	for (const CodeRange &range : ranges) {
		const u64 rangeEnd = static_cast<u64>(range.guestAddress) + range.guestSize;
		if (!image.empty()) {
			CodeImageSegment &last = image.back();
			const u64 lastEnd = static_cast<u64>(last.guestAddress) + last.instructions.size() * 4u;
			if (range.guestAddress <= lastEnd) {
				const u64 mergedEnd = std::max(lastEnd, rangeEnd);
				for (u64 address = lastEnd; address < mergedEnd; address += 4) {
					if (!Memory::IsValid4AlignedAddress(static_cast<u32>(address))) {
						return SetAdapterError(error, "An analyzed code range contains unmapped PSP instruction memory.");
					}
					last.instructions.push_back(Memory::ReadUnchecked_Instruction(static_cast<u32>(address)).encoding);
				}
				continue;
			}
		}
		CodeImageSegment segment;
		segment.guestAddress = range.guestAddress;
		segment.instructions.reserve(range.guestSize / 4);
		for (u64 address = range.guestAddress; address < rangeEnd; address += 4) {
			if (!Memory::IsValid4AlignedAddress(static_cast<u32>(address))) {
				return SetAdapterError(error, "An analyzed code range contains unmapped PSP instruction memory.");
			}
			segment.instructions.push_back(Memory::ReadUnchecked_Instruction(static_cast<u32>(address)).encoding);
		}
		image.push_back(std::move(segment));
	}
	return TranslateCodeImage(inventory, image, blocks, error);
}

}  // namespace MIPSComp::AOT
