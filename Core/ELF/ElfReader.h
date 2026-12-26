// Copyright (c) 2012- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

#pragma once

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include "Common/CommonTypes.h"
#include "Common/File/Path.h"
#include "Core/ELF/PSPElfTypes.h"

enum {
	R_MIPS_NONE,
	R_MIPS_16,
	R_MIPS_32,
	R_MIPS_REL32,
	R_MIPS_26,
	R_MIPS_HI16,
	R_MIPS_LO16,
	R_MIPS_GPREL16,
	R_MIPS_LITERAL,
	R_MIPS_GOT16,
	R_MIPS_PC16,
	R_MIPS_CALL16,
	R_MIPS_GPREL32
};

enum KnownElfTypes {
	KNOWNELF_PSP = 0,
	KNOWNELF_DS = 1,
	KNOWNELF_GBA = 2,
};

typedef int SectionID;

// Placeholder in segmentVAddr for a program header that isn't PT_LOAD. Those have no address to
// relocate against, and a relocation naming one is a defect in the file rather than something to
// quietly treat as segment zero. Not a plausible load address, and distinct from 0, which a
// prerelocated module's first segment could in principle have.
constexpr u32 SEGMENT_NOT_LOADED = 0xFFFFFFFF;

class BlockAllocator;
// EXPERIMENT: when set, LoadInto allocates from this partition.
extern BlockAllocator *g_elfAllocatorOverride;

struct ElfLoadableSegmentView {
	u32 virtualAddress = 0;
	u32 fileOffset = 0;
	u32 fileSize = 0;
	u32 memorySize = 0;
	u32 flags = 0;
	u32 alignment = 0;
	const u8 *data = nullptr;  // View into the caller-owned ELF buffer.
};

struct ElfFunctionSymbolView {
	u32 address = 0;
	u32 size = 0;
	const char *name = nullptr;  // Null-terminated view into the caller-owned ELF buffer.
};

class ElfReader {
public:
	ElfReader(const void *ptr, size_t size) {
		base = (const char*)ptr;
		base32 = (const u32 *)ptr;
		size_ = size;
		// Don't read the header to find the segment and section tables before we know it's there.
		// LoadInto() rejects anything this small; header stays null so nothing else can use it either.
		if (size < sizeof(Elf32_Ehdr))
			return;
		header = (const Elf32_Ehdr*)ptr;
		// Avoid forming out-of-bounds table pointers from untrusted ELF offsets. LoadInto() and
		// GetLoadableSegments() report the truncation after checking these same bounds.
		const u64 programHeaderEnd = static_cast<u64>(header->e_phoff) +
			static_cast<u64>(sizeof(Elf32_Phdr)) * header->e_phnum;
		const u64 sectionHeaderEnd = static_cast<u64>(header->e_shoff) +
			static_cast<u64>(sizeof(Elf32_Shdr)) * header->e_shnum;
		if (programHeaderEnd <= size_ && (header->e_phoff & 3) == 0)
			segments = (const Elf32_Phdr *)(base + header->e_phoff);
		if (sectionHeaderEnd <= size_ && (header->e_shoff & 3) == 0)
			sections = (const Elf32_Shdr *)(base + header->e_shoff);
	}

	~ElfReader() {
		delete[] sectionOffsets;
		delete[] sectionAddrs;
	}

	u32 Read32(int off) const {
		return base32[off >> 2];
	}

	// Quick accessors. header is null if we weren't even handed a full ELF header, see the
	// constructor - so these all have to cope with that.
	ElfType GetType() const { return header ? (ElfType)(u16)(header->e_type) : (ElfType)0; }
	ElfMachine GetMachine() const { return header ? (ElfMachine)(u16)(header->e_machine) : (ElfMachine)0; }
	u32 GetEntryPoint() const { return entryPoint; }
	// Original ELF virtual entry point, before any PPSSPP load-base relocation.
	u32 GetFileEntryPoint() const { return header ? (u32)header->e_entry : 0; }
	u32 GetFlags() const { return header ? (u32)(header->e_flags) : 0; }

	int GetNumSegments() const { return header ? (int)(header->e_phnum) : 0; }
	int GetNumSections() const { return header ? (int)(header->e_shnum) : 0; }
	const char *GetSectionName(int section) const;
	const u8 *GetPtr(u32 offset) const {
		return (const u8*)base + offset;
	}
	// Note: zero is not a valid output, means unavailable.
	u32 GetSectionDataOffset(int section) const {
		if (section < 0 || section >= GetNumSections())
			return 0;
		if (sections[section].sh_type == SHT_NOBITS)
			return 0;
		return sections[section].sh_offset;
	}
	const u8 *GetSectionDataPtr(int section) const {
		u32 offset = GetSectionDataOffset(section);
		// Note >=: an offset exactly at the end of the file addresses no bytes at all.
		if (offset == 0 || offset >= size_)
			return nullptr;
		return GetPtr(offset);
	}
	const u8 *GetSegmentPtr(int segment) const {
		if (segment < 0 || segment >= GetNumSegments())
			return nullptr;
		if (segments[segment].p_offset >= size_)
			return nullptr;
		return GetPtr(segments[segment].p_offset);
	}

	// Reads bounded STT_FUNC records from ELF symbol tables without loading symbols into
	// PPSSPP's global debug symbol map. Returned names point into the caller-owned ELF buffer.
	bool GetFunctionSymbols(std::vector<ElfFunctionSymbolView> *out, std::string *error = nullptr) const {
		auto fail = [error](const char *message) {
			if (error) *error = message;
			return false;
		};
		if (!out) return fail("ELF function-symbol output pointer is null.");
		out->clear();
		if (!header || !sections || GetNumSections() == 0 ||
			header->e_shentsize != sizeof(Elf32_Shdr) ||
			header->e_shoff < sizeof(Elf32_Ehdr) || (header->e_shoff & 3) != 0) {
			return fail("ELF section-header table is absent, misaligned, or unsupported.");
		}
		const u64 sectionTableEnd = static_cast<u64>(header->e_shoff) +
			static_cast<u64>(sizeof(Elf32_Shdr)) * header->e_shnum;
		if (sectionTableEnd > size_) return fail("ELF section-header table extends past the input.");

		constexpr size_t MAX_ELF_FUNCTION_SYMBOLS = 262144;
		for (int sectionIndex = 0; sectionIndex < GetNumSections(); ++sectionIndex) {
			const Elf32_Shdr &symbolSection = sections[sectionIndex];
			if (symbolSection.sh_type != SHT_SYMTAB && symbolSection.sh_type != SHT_DYNSYM) continue;
			if (symbolSection.sh_entsize != sizeof(Elf32_Sym) ||
				symbolSection.sh_size % sizeof(Elf32_Sym) != 0 ||
				(symbolSection.sh_offset & 3) != 0 ||
				symbolSection.sh_link >= header->e_shnum) {
				out->clear();
				return fail("ELF symbol-table entry size or string-table link is invalid.");
			}
			const Elf32_Shdr &stringSection = sections[symbolSection.sh_link];
			if (stringSection.sh_type != SHT_STRTAB ||
				static_cast<u64>(symbolSection.sh_offset) + symbolSection.sh_size > size_ ||
				static_cast<u64>(stringSection.sh_offset) + stringSection.sh_size > size_) {
				out->clear();
				return fail("ELF symbol or string table extends past the input.");
			}
			if (symbolSection.sh_size == 0 || stringSection.sh_size == 0) continue;
			const auto *symbols = reinterpret_cast<const Elf32_Sym *>(base + symbolSection.sh_offset);
			const char *strings = base + stringSection.sh_offset;
			const size_t symbolCount = symbolSection.sh_size / sizeof(Elf32_Sym);
			for (size_t i = 0; i < symbolCount; ++i) {
				const Elf32_Sym &symbol = symbols[i];
				if (ELF32_ST_TYPE(symbol.st_info) != STT_FUNC || symbol.st_size == 0 ||
					symbol.st_shndx == SHN_UNDEF || symbol.st_shndx >= SHN_LORESERVE || symbol.st_shndx >= GetNumSections() ||
					symbol.st_name >= stringSection.sh_size) {
					continue;
				}
				const Elf32_Shdr &functionSection = sections[symbol.st_shndx];
				if ((functionSection.sh_flags & (SHF_ALLOC | SHF_EXECINSTR)) != (SHF_ALLOC | SHF_EXECINSTR)) continue;
				const u64 functionEnd = static_cast<u64>(symbol.st_value) + symbol.st_size;
				const u64 sectionEnd = static_cast<u64>(functionSection.sh_addr) + functionSection.sh_size;
				if (functionEnd > 0x100000000ULL || symbol.st_value < functionSection.sh_addr ||
					functionEnd > sectionEnd) continue;

				const char *name = strings + symbol.st_name;
				const size_t remaining = stringSection.sh_size - symbol.st_name;
				size_t nameLength = 0;
				while (nameLength < remaining && name[nameLength] != '\0') ++nameLength;
				if (nameLength == 0 || nameLength == remaining) continue;

				if (out->size() >= MAX_ELF_FUNCTION_SYMBOLS) {
					out->clear();
					return fail("ELF contains too many function symbols.");
				}
				out->push_back({ static_cast<u32>(symbol.st_value), static_cast<u32>(symbol.st_size), name });
			}
		}
		if (out->empty()) return fail("ELF has no usable function symbols in allocated executable sections.");
		std::sort(out->begin(), out->end(), [](const ElfFunctionSymbolView &a, const ElfFunctionSymbolView &b) {
			if (a.address != b.address) return a.address < b.address;
			if (a.size != b.size) return a.size > b.size;
			return std::strcmp(a.name, b.name) < 0;
		});
		if (error) error->clear();
		return true;
	}

	// Extracts validated PT_LOAD metadata without allocating PSP memory or applying relocations.
	// Returned data pointers remain valid only while the input file buffer stays alive.
	bool GetLoadableSegments(std::vector<ElfLoadableSegmentView> *out, std::string *error = nullptr) const {
		auto fail = [error](const char *message) {
			if (error) *error = message;
			return false;
		};
		if (!out) return fail("ELF segment output pointer is null.");
		out->clear();
		if (!header || size_ < sizeof(Elf32_Ehdr)) return fail("ELF header is truncated.");
		if (header->e_ident[EI_MAG0] != ELFMAG0 || header->e_ident[EI_MAG1] != ELFMAG1 ||
			header->e_ident[EI_MAG2] != ELFMAG2 || header->e_ident[EI_MAG3] != ELFMAG3) {
			return fail("Input does not have an ELF signature.");
		}
		if (header->e_ident[EI_CLASS] != ELFCLASS32 || header->e_ident[EI_DATA] != ELFDATA2LSB) {
			return fail("Only little-endian ELF32 inputs are supported.");
		}
		if (header->e_machine != EM_MIPS) return fail("ELF machine is not MIPS.");
		if (header->e_ehsize != sizeof(Elf32_Ehdr) || header->e_phentsize != sizeof(Elf32_Phdr)) {
			return fail("ELF header or program-header size is not supported.");
		}
		const u64 programHeaderEnd = static_cast<u64>(header->e_phoff) +
			static_cast<u64>(sizeof(Elf32_Phdr)) * header->e_phnum;
		if (header->e_phoff < sizeof(Elf32_Ehdr) || (header->e_phoff & 3) != 0 ||
			programHeaderEnd > size_ || !segments) {
			return fail("ELF program-header table is misaligned or extends past the input.");
		}
		if (header->e_phnum == 0) return fail("ELF contains no program headers.");

		constexpr u64 MAX_LOADABLE_MEMORY_BYTES = 256u * 1024u * 1024u;
		u64 totalMemoryBytes = 0;
		for (int i = 0; i < GetNumSegments(); ++i) {
			const Elf32_Phdr &program = segments[i];
			if (program.p_type != PT_LOAD) continue;
			const u64 fileEnd = static_cast<u64>(program.p_offset) + program.p_filesz;
			const u64 memoryEnd = static_cast<u64>(program.p_vaddr) + program.p_memsz;
			if (program.p_filesz > program.p_memsz || fileEnd > size_ || memoryEnd > 0x100000000ULL) {
				out->clear();
				return fail("ELF loadable segment has invalid file or memory bounds.");
			}
			const u32 align = program.p_align;
			if (align > 1 && ((align & (align - 1)) != 0 ||
				((program.p_vaddr - program.p_offset) & (align - 1)) != 0)) {
				out->clear();
				return fail("ELF loadable segment alignment is invalid.");
			}
			totalMemoryBytes += program.p_memsz;
			if (totalMemoryBytes > MAX_LOADABLE_MEMORY_BYTES) {
				out->clear();
				return fail("ELF loadable segments exceed the supported memory bound.");
			}
			ElfLoadableSegmentView view;
			view.virtualAddress = program.p_vaddr;
			view.fileOffset = program.p_offset;
			view.fileSize = program.p_filesz;
			view.memorySize = program.p_memsz;
			view.flags = program.p_flags;
			view.alignment = align;
			view.data = program.p_filesz != 0 ? reinterpret_cast<const u8 *>(base) + program.p_offset : nullptr;
			out->push_back(view);
		}
		if (out->empty()) return fail("ELF contains no loadable segments.");
		if (error) error->clear();
		return true;
	}
	u32 GetSectionAddr(SectionID section) const {
		if (section < 0 || section >= GetNumSections() || !sectionAddrs)
			return 0;
		return sectionAddrs[section];
	}
	int GetSectionSize(SectionID section) const {
		if (section < 0 || section >= GetNumSections())
			return 0;
		return sections[section].sh_size;
	}

	//-1 for not found
	SectionID GetSectionByName(const char *name, int firstSection = 0) const;

	u32 GetSegmentPaddr(int segment) const {
		return segments[segment].p_paddr;
	}
	u32 GetSegmentOffset(int segment) const {
		return segments[segment].p_offset;
	}
	u32 GetSegmentVaddr(int segment) const {
		// Answers 0 for a segment we didn't load, which is what this returned back when the table
		// was a zero-initialized array - sceKernelModule stores this straight into the module info.
		if (segment < 0 || (size_t)segment >= segmentVAddr.size() || segmentVAddr[segment] == SEGMENT_NOT_LOADED)
			return 0;
		return segmentVAddr[segment];
	}

	// True if this program header is one we loaded, so relocations can refer to it.
	bool SegmentIsLoaded(int segment) const {
		return segment >= 0 && (size_t)segment < segmentVAddr.size() && segmentVAddr[segment] != SEGMENT_NOT_LOADED;
	}
	u32 GetSegmentDataSize(int segment) const {
		return segments[segment].p_filesz;
	}
	u32 GetSegmentMemSize(int segment) const {
		return segments[segment].p_memsz;
	}

	u32 GetFirstSegmentAlign() const {
		return firstSegAlign;
	}

	bool DidRelocate() const {
		return bRelocate;
	}

	u32 GetVaddr() const {
		return vaddr;
	}

	u32 GetTotalSize() const {
		return totalSize;
	}

	u32 GetTotalTextSize() const;
	u32 GetTotalTextSizeFromSeg() const;
	u32 GetTotalDataSize() const;
	u32 GetTotalSectionSizeByPrefix(const std::string &prefix) const;

	std::vector<SectionID> GetCodeSections() const;

	int LoadInto(u32 vaddr, bool fromTop);

	// Set when LoadInto() rejects the image, so the caller can put the reason in the error it
	// shows instead of only an error code. Untranslated - this is for developers and bug reports.
	const std::string &LoadError() const {
		return loadError_;
	}

	bool LoadSymbols();
	bool LoadRelocations(const Elf32_Rel *rels, int numRelocs);
	void LoadRelocations2(int rel_seg);

private:
	const char *base = nullptr;
	const u32 *base32 = nullptr;
	const Elf32_Ehdr *header = nullptr;
	const Elf32_Phdr *segments = nullptr;
	const Elf32_Shdr *sections = nullptr;
	u32 *sectionOffsets = nullptr;
	u32 *sectionAddrs = nullptr;
	bool bRelocate = false;
	u32 entryPoint = 0;
	u32 totalSize = 0;
	u32 vaddr = 0;
	// One entry per program header, sized in LoadInto(). Real modules have a handful of segments,
	// but not always - PES 2014's EBOOT has 71 - and e_phnum is a u16, so this can't be a fixed
	// array that callers are trusted to stay inside.
	std::vector<u32> segmentVAddr;
	size_t size_ = 0;
	// Relocation data processed so far. Several relocation sections or segments can point at the
	// same table, so this is capped at the file size to keep the total work linear.
	u64 relocBytesProcessed_ = 0;
	bool ConsumeRelocBudget(u64 bytes);
	u32 firstSegAlign = 0;
	std::string loadError_;
};

// Homebrew usually ships the unstripped ELF it was built from next to the EBOOT (app.elf beside
// app.prx, and similar) - prxgen strips the symbol table on the way to the PRX, so the module
// PPSSPP actually loads has no names in it and every function ends up called z_un_<address>.
// This looks for such a companion in the game's own directory and, if one plausibly belongs to
// this module, adds its function and data symbols at the module's load address.
//
// Symbols and DWARF line info both come out of that file, and both load unconditionally -
// bAutoSaveLoadSymbols governs writing .ppsym files back out, not reading debug info that's
// already sitting next to the game. Same reason the main ELF's own symbols aren't gated either.
//
// Returns the number of symbols added, 0 if none were or no matching ELF was found.
int LoadCompanionElfDebugInfo(const Path &gameFile, u32 moduleBase, u32 moduleSize);
