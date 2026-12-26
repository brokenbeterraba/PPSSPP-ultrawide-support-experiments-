#include "ppsspp_config.h"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "Core/ELF/ElfReader.h"
#include "Core/ELF/PBPReader.h"
#include "Core/ELF/PrxDecrypter.h"
#include "Core/Loaders.h"
#include "Core/MIPS/AOT/AOTELFReader.h"

namespace MIPSComp::AOT {

static bool SetELFImageError(std::string *error, const char *message);

bool ReadPSPExecutableELF(FileLoader *fileLoader, std::vector<u8> *elfBytes, std::string *error) {
	if (!elfBytes) return SetELFImageError(error, "PSP executable ELF output pointer is null.");
	elfBytes->clear();
	if (!fileLoader || !fileLoader->Exists()) {
		return SetELFImageError(error, "PSP executable input file is unavailable.");
	}
	const s64 signedFileSize = fileLoader->FileSize();
	if (signedFileSize <= 0 || signedFileSize > 256ll * 1024 * 1024) {
		return SetELFImageError(error, "PSP executable input file is empty or exceeds the 256 MiB limit.");
	}

	u8 fileMagic[4] = {};
	if (fileLoader->ReadAt(0, sizeof(fileMagic), fileMagic) != sizeof(fileMagic)) {
		return SetELFImageError(error, "PSP executable input header could not be read.");
	}
	std::vector<u8> payload;
	if (fileMagic[0] == 0 && fileMagic[1] == 'P' && fileMagic[2] == 'B' && fileMagic[3] == 'P') {
		PBPReader pbp(fileLoader);
		if (!pbp.IsValid()) return SetELFImageError(error, "PBP container header is invalid.");
		const std::size_t expectedSize = pbp.GetSubFileSize(PBP_EXECUTABLE_PSP);
		if (expectedSize == 0 || expectedSize > 256u * 1024u * 1024u) {
			return SetELFImageError(error, "PBP does not contain a valid PSP executable subfile.");
		}
		if (!pbp.GetSubFile(PBP_EXECUTABLE_PSP, &payload) || payload.size() != expectedSize) {
			return SetELFImageError(error, "PBP executable subfile is truncated or unreadable.");
		}
	} else {
		payload.resize(static_cast<std::size_t>(signedFileSize));
		if (fileLoader->ReadAt(0, payload.size(), payload.data()) != payload.size()) {
			return SetELFImageError(error, "Raw executable input could not be read completely.");
		}
	}

	const bool isELF = payload.size() >= 4 &&
		payload[0] == 0x7F && payload[1] == 'E' && payload[2] == 'L' && payload[3] == 'F';
	if (!isELF) {
		if (payload.size() > 0xFFFFFFFFu) {
			return SetELFImageError(error, "PRX input is too large for the PPSSPP decryptor.");
		}
		std::vector<u8> decrypted(payload.size());
		const int decryptedSize = pspDecryptPRX(payload.data(), decrypted.data(), static_cast<u32>(payload.size()));
		if (decryptedSize <= 0 || static_cast<std::size_t>(decryptedSize) > decrypted.size()) {
			return SetELFImageError(error, "PRX could not be decrypted with the available PPSSPP keys; some files require additional per-game or console keys.");
		}
		decrypted.resize(static_cast<std::size_t>(decryptedSize));
		payload = std::move(decrypted);
	}

	if (payload.size() < sizeof(Elf32_Ehdr) ||
		payload[0] != 0x7F || payload[1] != 'E' || payload[2] != 'L' || payload[3] != 'F') {
		return SetELFImageError(error, "Input did not produce a decrypted ELF executable.");
	}
	*elfBytes = std::move(payload);
	if (error) error->clear();
	return true;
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


bool ExtractELFFunctionInventory(const void *data, std::size_t size,
	const std::vector<CodeImageSegment> &image, FunctionInventory *inventory, std::string *error) {
	if (!inventory) return SetELFImageError(error, "ELF function inventory output pointer is null.");
	*inventory = FunctionInventory{};
	if (!data || size < sizeof(Elf32_Ehdr)) {
		return SetELFImageError(error, "ELF input is empty or truncated.");
	}
	if (image.empty()) return SetELFImageError(error, "No executable code image was supplied for symbol validation.");

	ElfReader reader(data, size);
	if (reader.GetType() != ET_EXEC) {
		return SetELFImageError(error, "Function extraction currently supports fixed-address ET_EXEC ELF files only.");
	}
	std::vector<ElfLoadableSegmentView> loadableSegments;
	if (!reader.GetLoadableSegments(&loadableSegments, error)) return false;

	// Validate the caller-supplied image independently: this API may be used by tools other
	// than ExtractELFCodeImage(), and must not trust offsets or vector sizes from its caller.
	uint64_t previousImageEnd = 0;
	uint64_t totalImageBytes = 0;
	bool firstImageSegment = true;
	for (const CodeImageSegment &code : image) {
		if (code.instructions.empty() || (code.guestAddress & 3) != 0 ||
			code.instructions.size() > 0x3FFFFFFFu ||
			code.guestAddress > 0xFFFFFFFFu - static_cast<u32>(code.instructions.size() * 4u)) {
			return SetELFImageError(error, "Supplied ELF code image has invalid segment metadata.");
		}
		const uint64_t codeBytes = static_cast<uint64_t>(code.instructions.size()) * 4u;
		const uint64_t codeEnd = static_cast<uint64_t>(code.guestAddress) + codeBytes;
		if (!firstImageSegment && code.guestAddress < previousImageEnd) {
			return SetELFImageError(error, "Supplied ELF code image segments overlap or are not sorted.");
		}
		firstImageSegment = false;
		previousImageEnd = codeEnd;
		totalImageBytes += codeBytes;
		if (totalImageBytes > 128u * 1024u * 1024u) {
			return SetELFImageError(error, "Supplied ELF code image exceeds the supported size.");
		}
		const bool isExecutableLoad = std::any_of(loadableSegments.begin(), loadableSegments.end(),
			[&](const ElfLoadableSegmentView &segment) {
				const uint64_t segmentEnd = static_cast<uint64_t>(segment.virtualAddress) + segment.fileSize;
				return (segment.flags & PF_X) != 0 && code.guestAddress >= segment.virtualAddress && codeEnd <= segmentEnd;
			});
		if (!isExecutableLoad) {
			return SetELFImageError(error, "Supplied code image does not match a file-backed executable ELF segment.");
		}
	}

	std::vector<ElfFunctionSymbolView> symbols;
	if (!reader.GetFunctionSymbols(&symbols, error)) return false;

	std::vector<FunctionRecord> functions;
	functions.reserve(symbols.size());
	for (const ElfFunctionSymbolView &symbol : symbols) {
		if (symbol.size < 4 || (symbol.address & 3) != 0 || (symbol.size & 3) != 0 ||
			symbol.address > 0xFFFFFFFFu - symbol.size) {
			continue;
		}
		const u64 functionEnd = static_cast<u64>(symbol.address) + symbol.size;
		const auto segment = std::upper_bound(image.begin(), image.end(), symbol.address,
			[](u32 address, const CodeImageSegment &candidate) { return address < candidate.guestAddress; });
		if (segment == image.begin()) continue;
		const CodeImageSegment &code = *(segment - 1);
		const u64 codeEnd = static_cast<u64>(code.guestAddress) + code.instructions.size() * 4u;
		if (symbol.address < code.guestAddress || functionEnd > codeEnd) continue;

		FunctionRecord function;
		function.guestAddress = symbol.address;
		function.size = symbol.size;
		function.hasSymbol = true;
		function.name = symbol.name ? symbol.name : "";
		functions.push_back(std::move(function));
	}
	if (functions.empty()) {
		return SetELFImageError(error, "No complete, aligned function symbols were found inside executable file-backed segments.");
	}

	std::sort(functions.begin(), functions.end(), [](const FunctionRecord &a, const FunctionRecord &b) {
		if (a.guestAddress != b.guestAddress) return a.guestAddress < b.guestAddress;
		if (a.size != b.size) return a.size > b.size;
		return a.name < b.name;
	});
	std::vector<FunctionRecord> nonOverlapping;
	nonOverlapping.reserve(functions.size());
	for (FunctionRecord &function : functions) {
		if (!nonOverlapping.empty()) {
			const FunctionRecord &previous = nonOverlapping.back();
			const u64 previousEnd = static_cast<u64>(previous.guestAddress) + previous.size;
			if (function.guestAddress < previousEnd) continue;
		}
		nonOverlapping.push_back(std::move(function));
	}
	if (nonOverlapping.empty()) {
		return SetELFImageError(error, "ELF function symbols overlap and no safe inventory remains.");
	}
	inventory->rangeStart = nonOverlapping.front().guestAddress;
	inventory->rangeEnd = nonOverlapping.front().guestAddress + nonOverlapping.front().size;
	for (const FunctionRecord &function : nonOverlapping) {
		inventory->rangeStart = std::min(inventory->rangeStart, function.guestAddress);
		inventory->rangeEnd = std::max(inventory->rangeEnd, function.guestAddress + function.size);
	}
	inventory->functions = std::move(nonOverlapping);
	if (error) error->clear();
	return true;
}

}  // namespace MIPSComp::AOT
