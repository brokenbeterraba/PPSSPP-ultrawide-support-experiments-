#include "ppsspp_config.h"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "Core/ELF/ElfReader.h"
#include "Core/MIPS/AOT/AOTELFReader.h"

namespace MIPSComp::AOT {

static bool SetELFImageError(std::string *error, const char *message) {
	if (error) *error = message;
	return false;
}

bool ExtractELFCodeImage(const void *data, std::size_t size, std::vector<CodeImageSegment> *image,
	ELFImageInfo *info, std::string *error) {
	if (!image) return SetELFImageError(error, "ELF code image output pointer is null.");
	image->clear();
	if (info) *info = ELFImageInfo{};
	if (!data || size < sizeof(Elf32_Ehdr)) {
		return SetELFImageError(error, "ELF input is empty or truncated.");
	}

	ElfReader reader(data, size);
	std::vector<ElfLoadableSegmentView> loadableSegments;
	if (!reader.GetLoadableSegments(&loadableSegments, error)) return false;
	if (reader.GetType() != ET_EXEC) {
		return SetELFImageError(error, "Only fixed-address ET_EXEC ELF files are supported; relocatable PRX images need load-base support.");
	}

	std::vector<CodeImageSegment> extracted;
	std::size_t totalInstructionWords = 0;
	for (const ElfLoadableSegmentView &segment : loadableSegments) {
		if ((segment.flags & PF_X) == 0 || segment.fileSize == 0) continue;
		if ((segment.virtualAddress & 3) != 0 || !segment.data) {
			return SetELFImageError(error, "Executable ELF segment is not four-byte aligned or has no file data.");
		}
		if ((segment.fileSize & 3) != 0) {
			return SetELFImageError(error, "Executable ELF segment size is not a whole number of Allegrex instructions.");
		}
		const std::size_t wordCount = segment.fileSize / 4;
		if (wordCount == 0) continue;
		if (wordCount > (128u * 1024u * 1024u) / 4 - totalInstructionWords) {
			return SetELFImageError(error, "Executable ELF image exceeds the supported code-size bound.");
		}
		CodeImageSegment code;
		code.guestAddress = segment.virtualAddress;
		code.instructions.reserve(wordCount);
		for (std::size_t i = 0; i < wordCount; ++i) {
			const u8 *bytes = segment.data + i * 4;
			const u32 instruction = static_cast<u32>(bytes[0]) |
				(static_cast<u32>(bytes[1]) << 8) |
				(static_cast<u32>(bytes[2]) << 16) |
				(static_cast<u32>(bytes[3]) << 24);
			code.instructions.push_back(instruction);
		}
		totalInstructionWords += wordCount;
		extracted.push_back(std::move(code));
	}
	if (extracted.empty()) {
		return SetELFImageError(error, "ELF contains no file-backed executable PT_LOAD segments.");
	}

	std::sort(extracted.begin(), extracted.end(), [](const CodeImageSegment &a, const CodeImageSegment &b) {
		return a.guestAddress < b.guestAddress;
	});
	uint64_t previousEnd = 0;
	bool firstSegment = true;
	bool entryPointFound = false;
	for (const CodeImageSegment &segment : extracted) {
		const uint64_t segmentEnd = static_cast<uint64_t>(segment.guestAddress) + segment.instructions.size() * 4u;
		if (!firstSegment && segment.guestAddress < previousEnd) {
			return SetELFImageError(error, "Executable ELF PT_LOAD segments overlap.");
		}
		firstSegment = false;
		previousEnd = segmentEnd;
		if (reader.GetFileEntryPoint() >= segment.guestAddress && reader.GetFileEntryPoint() < segmentEnd &&
			((reader.GetFileEntryPoint() - segment.guestAddress) & 3) == 0) {
			entryPointFound = true;
		}
	}
	if (!entryPointFound) {
		return SetELFImageError(error, "ELF entry point is not inside a file-backed executable segment.");
	}
	const bool relocatable = false;  // ET_DYN/PSP PRX is rejected above until relocation support exists.
	if (info) {
		info->entryPoint = reader.GetFileEntryPoint();
		info->elfFlags = reader.GetFlags();
		info->relocatable = relocatable;
	}
	*image = std::move(extracted);
	if (error) error->clear();
	return true;
}

}  // namespace MIPSComp::AOT
