#include "ppsspp_config.h"

#include <algorithm>
#include <utility>

#include "Core/MIPS/AOT/AOTBuildPipeline.h"
#include "Core/MIPS/AOT/AOTELFReader.h"
#include "Core/MIPS/AOT/AOTTranslator.h"

namespace MIPSComp::AOT {

static bool SetBuildPipelineError(std::string *error, const char *message) {
	if (error) *error = message;
	return false;
}

bool BuildELFNativeModuleSource(const void *elfData, std::size_t elfSize,
	ModuleIdentity targetIdentity, std::string *nativeModuleSource,
	FunctionInventory *inventory, std::string *executableHash, std::string *error) {
	if (!nativeModuleSource) {
		return SetBuildPipelineError(error, "The generated native module source output pointer is null.");
	}
	nativeModuleSource->clear();
	if (executableHash) executableHash->clear();
	if (inventory) *inventory = FunctionInventory{};

	if (targetIdentity.abiVersion != ModuleIdentity::CURRENT_ABI_VERSION ||
		targetIdentity.architecture == HostArchitecture::Unknown ||
		targetIdentity.gameID.empty() || targetIdentity.gameID.size() > 64 ||
		targetIdentity.translatorVersion.empty() || targetIdentity.projectRevision.empty()) {
		return SetBuildPipelineError(error, "Offline build identity is incomplete or uses an unsupported AOT ABI.");
	}
	if (targetIdentity.translatorVersion != CURRENT_TRANSLATOR_VERSION) {
		return SetBuildPipelineError(error, "Offline build translator version does not match this source tree.");
	}
	for (unsigned char ch : targetIdentity.gameID) {
		if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
			(ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) {
			return SetBuildPipelineError(error, "Game ID contains characters that are not valid in a PPSSPP AOT identity.");
		}
	}

	std::vector<CodeImageSegment> image;
	ELFImageInfo imageInfo;
	if (!ExtractELFCodeImage(elfData, elfSize, &image, &imageInfo, error)) return false;

	FunctionInventory discoveredInventory;
	if (!ExtractELFFunctionInventory(elfData, elfSize, image, &discoveredInventory, error)) return false;

	std::vector<NativeBlockRecord> nativeBlocks;
	if (!TranslateCodeImage(discoveredInventory, image, &nativeBlocks, error)) return false;

	std::vector<CodeRange> nativeRanges;
	nativeRanges.reserve(nativeBlocks.size());
	for (const NativeBlockRecord &block : nativeBlocks) {
		nativeRanges.push_back({ block.guestAddress, block.guestSize });
	}
	std::string moduleCodeHash;
	if (!ComputeExecutableHashForImage(nativeRanges, image, &moduleCodeHash, error)) return false;
	targetIdentity.executableHash = moduleCodeHash;

	std::string generated = GenerateEditableNativeModuleSource(nativeBlocks, targetIdentity);
	if (generated.empty()) {
		return SetBuildPipelineError(error, "The native module source generator returned an empty result.");
	}
	*nativeModuleSource = std::move(generated);
	if (inventory) *inventory = std::move(discoveredInventory);
	if (executableHash) *executableHash = std::move(moduleCodeHash);
	if (error) error->clear();
	return true;
}

bool BuildPSPExecutableNativeModuleSource(FileLoader *fileLoader,
	ModuleIdentity targetIdentity, std::string *nativeModuleSource,
	FunctionInventory *inventory, std::string *executableHash, std::string *error) {
	std::vector<u8> decryptedELF;
	if (!ReadPSPExecutableELF(fileLoader, &decryptedELF, error)) return false;
	return BuildELFNativeModuleSource(decryptedELF.data(), decryptedELF.size(),
		std::move(targetIdentity), nativeModuleSource, inventory, executableHash, error);
}

}  // namespace MIPSComp::AOT
