// Copyright (c) 2013- PPSSPP Project.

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

// Hack around name collisions between UI and xlib
// Only affects this file.
#undef VK_USE_PLATFORM_XLIB_KHR
#undef VK_USE_PLATFORM_XCB_KHR
#undef VK_USE_PLATFORM_DIRECTFB_EXT
#undef VK_USE_PLATFORM_XLIB_XRANDR_EXT

#include <algorithm>
#include <cstring>
#include <utility>

#include "ppsspp_config.h"

#if PPSSPP_PLATFORM(ANDROID)
#include <sys/stat.h>
#endif

#include "Common/Common.h"
#include "Common/System/Display.h"
#include "Common/System/OSD.h"
#include "Common/Audio/AudioBackend.h"

#include "Common/File/AndroidStorage.h"
#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Core/MIPS/MIPS.h"
#include "Core/Debugger/SymbolMap.h"
#include "Common/System/Request.h"
#include "Common/Data/Text/I18n.h"
#include "Common/Data/Text/Parsers.h"
#include "Common/Data/Encoding/Utf8.h"
#include "Common/Net/HTTPClient.h"
#include "Common/UI/Context.h"
#include "Common/UI/PopupScreens.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"
#include "Common/UI/UI.h"
#include "Common/UI/IconCache.h"
#include "Common/UI/ScreenManager.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/Render/Text/draw_text.h"
#include "Common/Profiler/Profiler.h"

#include "Common/Log/LogManager.h"
#include "Common/CPUDetect.h"
#include "Common/StringUtils.h"
#include "Common/GPU/ShaderWriter.h"
#include "Common/VR/PPSSPPVR.h"

#include "Core/WebServer.h"
#include "Core/MemMap.h"
#include "Core/Config.h"
#include "Core/ConfigValues.h"
#include "Core/System.h"
#include "Core/Reporting.h"
#include "Core/RetroAchievements.h"
#include "Core/CoreParameter.h"
#include "Core/HLE/sceKernel.h"  // GPI/GPO
#include "Core/MIPS/MIPSTables.h"
#include "Core/MIPS/MIPSAnalyst.h"
#include "Core/MIPS/AOT/AOTAnalysis.h"
#include "Core/Util/PathUtil.h"
#include "Core/MIPS/JitCommon/JitBlockCache.h"
#include "Core/MIPS/JitCommon/JitCommon.h"
#include "Core/MIPS/JitCommon/JitState.h"
#include "GPU/Debugger/Record.h"
#include "GPU/GPUCommon.h"
#include "GPU/GPUState.h"

// These two are for pipeline analysis, maybe should move elsewhere.
#include "GPU/Vulkan/PipelineManagerVulkan.h"
#include "GPU/Vulkan/GPU_Vulkan.h"
#include "UI/BaseScreens.h"
#include "UI/DevScreens.h"
#include "UI/MainScreen.h"
#include "UI/EmuScreen.h"
#include "UI/OnScreenDisplay.h"
#include "UI/ControlMappingScreen.h"
#include "UI/GameSettingsScreen.h"
#include "UI/JitCompareScreen.h"
#include "UI/ShareFiles.h"
#include "android/jni/app-android.h"


static const char *logLevelList[] = {
	"Notice",
	"Error",
	"Warn",
	"Info",
	"Debug",
	"Verb."
};

static const char *g_debugOverlayList[] = {
	"Off",
	"Debug stats",
	"Draw Frametimes Graph",
	"Frame timing",
	"Frame profile",
	"Control Debug",
	"Audio Debug",
	"GPU Profile",
	"GPU Allocator Viewer",
	"Framebuffer list",
	"JIT stats",
};

void AddOverlayList(UI::ViewGroup *items, ScreenManager *screenManager) {
	using namespace UI;
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);
	static_assert(ARRAY_SIZE(g_debugOverlayList) == (int)DebugOverlay::JIT_STATS + 1, "g_debugOverlayList must match DebugOverlay");
	PopupMultiChoice *choice = items->Add(new PopupMultiChoice((int *)&g_Config.iDebugOverlay, dev->T("Debug overlay"), g_debugOverlayList, 0, ARRAY_SIZE(g_debugOverlayList), I18NCat::DEVELOPER, screenManager));
	if (!(g_Config.iGPUBackend == (int)GPUBackend::VULKAN || g_Config.iGPUBackend == (int)GPUBackend::OPENGL)) {
		choice->HideChoice((int)DebugOverlay::GPU_PROFILE);
		choice->HideChoice((int)DebugOverlay::GPU_ALLOCATOR);
	}
}

// Zipped, so apps that only take known file types accept it. The zip import recognizes it too.
static void ShareFrameDump(const Path &dumpPath) {
	std::string name = dumpPath.GetFilename();
	if (endsWithNoCase(name, ".ppdmp")) {
		name.resize(name.size() - strlen(".ppdmp"));
	}
	if (!ShareFilesAsZip(name, { { dumpPath, "" } })) {
		auto sy = GetI18NCategory(I18NCat::SYSTEM);
		g_OSD.Show(OSDType::MESSAGE_ERROR, sy->T("Failed"));
	}
}

static bool CopyFileContents(const Path &src, const Path &dest) {
	FILE *in = File::OpenCFile(src, "rb");
	if (!in) {
		return false;
	}
	// Content URIs can be written but not created this way, so this works on a document the picker made.
	FILE *out = File::OpenCFile(dest, "wb");
	if (!out) {
		fclose(in);
		return false;
	}
	bool success = true;
	char buffer[65536];
	size_t count;
	while ((count = fread(buffer, 1, sizeof(buffer), in)) > 0) {
		if (fwrite(buffer, 1, count, out) != count) {
			success = false;
			break;
		}
	}
	if (ferror(in)) {
		success = false;
	}
	fclose(in);
	if (fclose(out) != 0) {
		success = false;
	}
	return success;
}

static bool WriteAOTProjectFile(const Path &path, const std::string &contents, std::string *error) {
	FILE *file = File::OpenCFile(path, "wb");
	if (!file) {
		if (error) *error = "Could not create AOT project file: " + path.ToVisualString();
		return false;
	}
	bool success = fwrite(contents.data(), 1, contents.size(), file) == contents.size();
	if (fclose(file) != 0) success = false;
	if (!success && error) *error = "Could not completely write AOT project file: " + path.ToVisualString();
	return success;
}

static bool WriteAOTProjectFileIfMissing(const Path &path, const std::string &contents, std::string *error) {
	if (File::Exists(path)) {
		return true;
	}
	return WriteAOTProjectFile(path, contents, error);
}

static bool ExportEditableAOTProject(const Path &gamePath, std::vector<ShareZipEntry> *shareEntries, size_t *nativeBlockCount, std::string *error) {
	if (!shareEntries || !nativeBlockCount) {
		if (error) *error = "The AOT project output parameters are unavailable.";
		return false;
	}
	shareEntries->clear();
	*nativeBlockCount = 0;
	const auto analyzed = MIPSAnalyst::GetAnalyzedFunctionsInRange(0, 0xFFFFFFFFu);
	if (analyzed.empty()) {
		if (error) *error = "PPSSPP has not discovered any functions yet. Run the game for a while, then try again.";
		return false;
	}

	std::vector<std::pair<u32, u32>> capturedBlockRanges;
	if (g_Config.bAOTProgressiveCapture) {
		if (currentMIPS) currentMIPS->GetAOTCapturedBlockRanges(&capturedBlockRanges);
		if (capturedBlockRanges.empty()) {
			if (error) *error = "Progressive AOT capture has not recorded any JIT-compiled blocks for this game yet. Enable the per-game capture option, play until code has been compiled, then export again.";
			return false;
		}
	}

	MIPSComp::AOT::FunctionInventory inventory;
	inventory.rangeStart = 0xFFFFFFFFu;
	inventory.rangeEnd = 0;
	for (const MIPSAnalyst::AnalyzedFunction &function : analyzed) {
		if (function.size == 0 || function.start > 0xFFFFFFFFu - function.size) continue;
		MIPSComp::AOT::FunctionRecord record;
		record.guestAddress = function.start;
		record.size = function.size;
		record.ppssppHash = function.hash;
		record.hasHash = function.hasHash;
		record.usesVFPU = function.usesVFPU;
		record.isStraightLeaf = function.isStraightLeaf;
		std::string symbolName = function.name[0] ? function.name : "";
		if (g_symbolMap) {
			const std::string mappedName = g_symbolMap->GetLabelString(function.start);
			if (!mappedName.empty()) symbolName = mappedName;
		}
		const bool defaultSymbol = symbolName.empty() || symbolName.rfind("z_un_", 0) == 0 ||
			symbolName.rfind("u_un_", 0) == 0 || symbolName.rfind("[UNK:", 0) == 0;
		record.hasSymbol = !defaultSymbol;
		record.name = record.hasSymbol ? symbolName : "sub_" + StringFromFormat("%08x", function.start);
		inventory.functions.push_back(std::move(record));
		inventory.rangeStart = std::min(inventory.rangeStart, function.start);
		inventory.rangeEnd = std::max(inventory.rangeEnd, function.start + function.size);
	}
	if (!capturedBlockRanges.empty()) {
		const size_t analyzedFunctionCount = inventory.functions.size();
		inventory.functions.erase(std::remove_if(inventory.functions.begin(), inventory.functions.end(),
			[&capturedBlockRanges](const MIPSComp::AOT::FunctionRecord &function) {
				const u64 functionStart = function.guestAddress;
				const u64 functionEnd = functionStart + function.size;
				return std::none_of(capturedBlockRanges.begin(), capturedBlockRanges.end(),
					[functionStart, functionEnd](const std::pair<u32, u32> &captured) {
						const u64 capturedStart = captured.first;
						const u64 capturedEnd = capturedStart + captured.second;
						return functionStart < capturedEnd && capturedStart < functionEnd;
					});
			}), inventory.functions.end());
		if (inventory.functions.empty()) {
			if (error) *error = "The progressive capture contains no blocks overlapping PPSSPP's analyzed function map. Run the game again with capture enabled so the function analyzer can identify the executed code.";
			return false;
		}
		INFO_LOG(Log::JIT, "AOT export selected %zu of %zu analyzed functions from %zu captured JIT blocks",
			inventory.functions.size(), analyzedFunctionCount, capturedBlockRanges.size());
	}
	if (inventory.functions.empty()) {
		if (error) *error = "The analyzed function records were invalid or incomplete.";
		return false;
	}
	std::sort(inventory.functions.begin(), inventory.functions.end(), [](const auto &a, const auto &b) {
		return a.guestAddress < b.guestAddress;
	});

	MIPSComp::AOT::ModuleIdentity identity;
	identity.architecture = MIPSComp::AOT::GetHostArchitecture();
	identity.gameID = g_Config.GetGameID();
	identity.translatorVersion = MIPSComp::AOT::CURRENT_TRANSLATOR_VERSION;
	identity.projectRevision = std::string("editable-aot-project-v1:") + PPSSPP_GIT_VERSION;
	MIPSComp::AOT::FunctionInventory translationInventory;
	const MIPSComp::AOT::FunctionInventory *translationSource = &inventory;
	if (!capturedBlockRanges.empty()) {
		translationInventory.rangeStart = 0xFFFFFFFFu;
		translationInventory.rangeEnd = 0;
		translationInventory.functions.reserve(capturedBlockRanges.size());
		for (const auto &captured : capturedBlockRanges) {
			if (captured.second < 4 || captured.first > 0xFFFFFFFFu - captured.second) continue;
			MIPSComp::AOT::FunctionRecord record;
			record.guestAddress = captured.first;
			record.size = captured.second;
			record.name = "jit_block_" + StringFromFormat("%08x", captured.first);
			translationInventory.rangeStart = std::min(translationInventory.rangeStart, record.guestAddress);
			translationInventory.rangeEnd = std::max(translationInventory.rangeEnd, record.guestAddress + record.size);
			translationInventory.functions.push_back(std::move(record));
		}
		if (translationInventory.functions.empty()) {
			if (error) *error = "The progressive capture inventory contains no valid JIT block ranges.";
			return false;
		}
		translationSource = &translationInventory;
	}
	std::vector<MIPSComp::AOT::NativeBlockRecord> nativeBlocks;
	if (!MIPSComp::AOT::TranslateStraightLinePrefixes(*translationSource, &nativeBlocks, error)) return false;
	if (!MIPSComp::AOT::ComputeExecutableHash(nativeBlocks, &identity.executableHash, error)) return false;
	const std::string inventorySource = MIPSComp::AOT::GenerateEditableInventorySource(inventory, identity);
	const std::string moduleSource = MIPSComp::AOT::GenerateEditableNativeModuleSource(nativeBlocks, identity);
	const std::string gameAnalysisJSON = MIPSComp::AOT::GenerateSemanticProjectJSON(inventory, nativeBlocks, identity, error);
	if (inventorySource.empty() || moduleSource.empty() || gameAnalysisJSON.empty()) {
		if (error) *error = "The AOT source generator could not create a complete editable project.";
		return false;
	}

	std::string gameFolder = SanitizeString(identity.gameID.empty() ? gamePath.GetFilename() : identity.gameID, StringRestriction::FileName);
	if (gameFolder.empty()) gameFolder = "UnknownGame";
	const Path folder = GetSysDirectory(DIRECTORY_DUMP) / "AOT" / gameFolder;
	if (!File::CreateFullPath(folder)) {
		if (error) *error = "Could not create the AOT project folder: " + folder.ToVisualString();
		return false;
	}
	const Path inventoryPath = folder / "functions.generated.cpp";
	const Path generatedModulePath = folder / "module.generated.cpp";
	const Path modulePath = folder / "module.cpp";
	const Path cmakePath = folder / "CMakeLists.txt";
	const Path readmePath = folder / "README.md";
	const Path androidBuildScriptPath = folder / "build-android-aot.sh";
	const Path projectManifestPath = folder / "project.json";
	const Path gameAnalysisJSONPath = folder / "game-analysis.json";
	const std::string expectedGitVersion = identity.projectRevision.substr(std::string("editable-aot-project-v1:").size());
	const std::string projectManifest = StringFromFormat(
		"{\n  \"format_version\": 1,\n  \"game_id\": \"%s\",\n  \"executable_sha256\": \"%s\",\n  \"translator_version\": \"%s\",\n  \"project_revision\": \"%s\",\n  \"host_architecture\": \"%s\",\n  \"native_block_count\": %u,\n  \"generated_files\": [\n    \"functions.generated.cpp\", \"module.generated.cpp\", \"CMakeLists.txt\", \"build-android-aot.sh\", \"README.md\", \"project.json\", \"game-analysis.json\", \"module.cpp\"\n  ]\n}\n",
		identity.gameID.c_str(), identity.executableHash.c_str(), identity.translatorVersion.c_str(),
		identity.projectRevision.c_str(), MIPSComp::AOT::HostArchitectureName(identity.architecture), static_cast<unsigned int>(nativeBlocks.size()));
	const std::string cmake = R"AOTCMAKE(cmake_minimum_required(VERSION 3.18)
project(PPSSPP_AOT_Module LANGUAGES CXX)

if(NOT DEFINED ENV{PPSSPP_SOURCE_DIR} OR NOT DEFINED ENV{PPSSPP_BUILD_DIR})
	message(FATAL_ERROR "Set PPSSPP_SOURCE_DIR and PPSSPP_BUILD_DIR in the environment")
endif()
if(NOT EXISTS "$ENV{PPSSPP_SOURCE_DIR}/Core/MIPS/MIPS.h")
	message(FATAL_ERROR "PPSSPP_SOURCE_DIR must point to the matching PPSSPP source root")
endif()
if(NOT EXISTS "$ENV{PPSSPP_BUILD_DIR}/ppsspp_config.h")
	message(FATAL_ERROR "PPSSPP_BUILD_DIR must contain the matching ppsspp_config.h")
endif()
if(NOT EXISTS "$ENV{PPSSPP_BUILD_DIR}/git-version.cpp")
	message(FATAL_ERROR "PPSSPP_BUILD_DIR must contain the generated git-version.cpp")
endif()
file(READ "$ENV{PPSSPP_BUILD_DIR}/git-version.cpp" PPSSPP_VERSION_SOURCE)
string(REGEX MATCH "PPSSPP_GIT_VERSION = \\"([^\\"]+)\\"" _ "${PPSSPP_VERSION_SOURCE}")
if(NOT CMAKE_MATCH_1 STREQUAL ")AOTCMAKE" + expectedGitVersion + R"AOTCMAKE(")
	message(FATAL_ERROR "This AOT source project targets a different PPSSPP Git revision")
endif()

add_library(ppsspp_aot_module MODULE module.cpp)
target_include_directories(ppsspp_aot_module PRIVATE "$ENV{PPSSPP_SOURCE_DIR}" "$ENV{PPSSPP_BUILD_DIR}")
target_compile_features(ppsspp_aot_module PRIVATE cxx_std_17)
set_target_properties(ppsspp_aot_module PROPERTIES
	PREFIX ""
	OUTPUT_NAME "ppsspp_aot_module"
	POSITION_INDEPENDENT_CODE ON
)
if(ANDROID OR (UNIX AND NOT APPLE))
	target_link_options(ppsspp_aot_module PRIVATE "-Wl,-z,defs")
elseif(APPLE)
	target_link_options(ppsspp_aot_module PRIVATE "-Wl,-undefined,error")
endif()
)AOTCMAKE";
	const std::string androidBuildScript = R"AOTSCRIPT(#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NDK_DIR="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [[ -z "$NDK_DIR" ]]; then
  echo "Set ANDROID_NDK_HOME (or ANDROID_NDK_ROOT) to your Android NDK directory." >&2
  exit 1
fi
: "${PPSSPP_SOURCE_DIR:?Set PPSSPP_SOURCE_DIR to the exact PPSSPP source checkout}"
: "${PPSSPP_BUILD_DIR:?Set PPSSPP_BUILD_DIR to the matching configured build directory}"

ABI="${ANDROID_ABI:-arm64-v8a}"
PLATFORM="${ANDROID_PLATFORM:-android-21}"
BUILD_DIR="${AOT_BUILD_DIR:-$SCRIPT_DIR/build-aot-$ABI}"

cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK_DIR/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI="$ABI" \
  -DANDROID_PLATFORM="$PLATFORM" \
  -DANDROID_STL=c++_shared
BUILD_JOBS="${AOT_BUILD_JOBS:-1}"
if ! [[ "$BUILD_JOBS" =~ ^[1-9][0-9]*$ ]]; then
  echo "AOT_BUILD_JOBS must be a positive integer." >&2
  exit 1
fi
cmake --build "$BUILD_DIR" --config Release --parallel "$BUILD_JOBS"

echo "Built native AOT module: $BUILD_DIR/ppsspp_aot_module.so"
)AOTSCRIPT";
	const std::string readme = R"AOTREADME(# PPSSPP editable AOT project

This folder was generated by the PPSSPP developer tools.

Game ID: )AOTREADME" + identity.gameID + R"AOTREADME(
Loaded-code fingerprint: )AOTREADME" + identity.executableHash + R"AOTREADME(
Native translated blocks: )AOTREADME" + std::to_string(nativeBlocks.size()) + R"AOTREADME(
Progressively captured JIT blocks used for selection: )AOTREADME" + std::to_string(capturedBlockRanges.size()) + R"AOTREADME(
Host architecture: )AOTREADME" + MIPSComp::AOT::HostArchitectureName(identity.architecture) + R"AOTREADME(
PPSSPP build revision: )AOTREADME" + identity.projectRevision + R"AOTREADME(

## Build the native module

Use the exact PPSSPP source revision and matching configured build directory.

Linux:
PPSSPP_SOURCE_DIR=/path/to/PPSSPP PPSSPP_BUILD_DIR=/path/to/PPSSPP/build cmake -S . -B build-aot
cmake --build build-aot --config Release

Windows (Visual Studio x64):
set PPSSPP_SOURCE_DIR=C:\path\to\PPSSPP
set PPSSPP_BUILD_DIR=C:\path\to\PPSSPP\build
cmake -S . -B build-aot -A x64
cmake --build build-aot --config Release

Android:
Use the same Android NDK toolchain and ABI as PPSSPP. The exported project includes `build-android-aot.sh`; for an ARM64 PPSSPP build, run:
ANDROID_NDK_HOME=/path/to/ndk PPSSPP_SOURCE_DIR=/path/to/PPSSPP PPSSPP_BUILD_DIR=/path/to/PPSSPP/build bash build-android-aot.sh
The script defaults to `arm64-v8a`; set `ANDROID_ABI=armeabi-v7a` or `ANDROID_ABI=x86_64` to build another host module. It links against `c++_shared`, matching the Android application build.

The resulting shared library must match the architecture, ABI, exact PPSSPP Git revision, translator version, game ID, and loaded executable fingerprint of the running PPSSPP build. The generated CMake target rejects unresolved PPSSPP symbols at link time on Linux and Android.

`game-analysis.json` contains the loaded function inventory, guest addresses, per-function source hashes, raw Allegrex instruction previews, and AOT/fallback coverage. The current analyzer does not yet identify data objects, imports, exports, or variable meanings; those fields remain explicitly marked as not analyzed.

## Translation coverage

The current prototype translates a conservative subset of straight-line Allegrex integer operations, HI/LO multiply/divide/accumulate operations, shifts/rotates, CLZ/CLO, MAX/MIN, bitfield and byte/bit operations, plus selected branches paired with safe integer delay slots. Safe bit-preserving COP1 register transfers (MFC1/MTC1, CFC1 for FCR0/FCR31, and CTC1 for FCR31) are also supported. All guest load/store memory instruction groups, including LWC1/SWC1 and unaligned accesses, deliberately remain on PPSSPP's normal JIT/interpreter path; the same applies to floating-point arithmetic/comparisons/conversions, VFPU, branch-likely forms, unsafe delay slots, syscalls, LL/SC, MMIO, and unrecognized instructions. This conservative fallback preserves PPSSPP memory, exception, watchpoint and self-modifying-code behavior.

`module.generated.cpp` is the freshly generated baseline. `module.cpp` is the actual editable native source compiled into the shared module. Edit `module.cpp` directly to change game behavior; the next export refreshes `module.generated.cpp` but deliberately preserves `module.cpp` so your changes are not overwritten. To discard your edits and return to the latest generated baseline, replace `module.cpp` with `module.generated.cpp`. `functions.generated.cpp` is the function inventory and provenance report; it is not a runtime translation unit.

module.cpp is editable native source, not a ready-made binary. Review changes and compile only trusted projects. Native modules execute with PPSSPP's process permissions; identity checks are not a sandbox.

All game-specific modifications belong directly in `module.cpp`. There is no separate patch file or patch parser. Keep a copy of your edited source before replacing it with a newly generated baseline.
)AOTREADME";
	if (!WriteAOTProjectFile(inventoryPath, inventorySource, error) ||
		!WriteAOTProjectFile(generatedModulePath, moduleSource, error) ||
		!WriteAOTProjectFileIfMissing(modulePath, moduleSource, error) ||
		!WriteAOTProjectFile(cmakePath, cmake, error) ||
		!WriteAOTProjectFile(readmePath, readme, error) ||
		!WriteAOTProjectFile(androidBuildScriptPath, androidBuildScript, error) ||
		!WriteAOTProjectFile(projectManifestPath, projectManifest, error) ||
		!WriteAOTProjectFile(gameAnalysisJSONPath, gameAnalysisJSON, error)) {
		return false;
	}
	*shareEntries = {
		{ modulePath, "module.cpp" },
		{ generatedModulePath, "module.generated.cpp" },
		{ inventoryPath, "functions.generated.cpp" },
		{ cmakePath, "CMakeLists.txt" },
		{ readmePath, "README.md" },
		{ androidBuildScriptPath, "build-android-aot.sh" },
		{ projectManifestPath, "project.json" },
		{ gameAnalysisJSONPath, "game-analysis.json" },
	};
	*nativeBlockCount = nativeBlocks.size();
	if (error) error->clear();
	return true;
}

static bool CanSaveFileAs() {
#if PPSSPP_PLATFORM(ANDROID)
	return System_GetPropertyBool(SYSPROP_HAS_FILE_BROWSER);
#else
	return false;
#endif
}

// Where a dump can't be shown in its folder: share it, save it somewhere the user picks, or neither.
class FrameDumpPopupScreen : public UI::PopupScreen {
public:
	FrameDumpPopupScreen(const Path &dumpPath) : PopupScreen(dumpPath.GetFilename()), dumpPath_(dumpPath) {}
	const char *tag() const override { return "FrameDumpPopup"; }

protected:
	bool ShowButtons() const override { return false; }
	void CreatePopupContents(UI::ViewGroup *parent) override {
		using namespace UI;
		auto di = GetI18NCategory(I18NCat::DIALOG);
		auto pa = GetI18NCategory(I18NCat::PAUSE);
		if (CanShareFiles()) {
			parent->Add(new Choice(di->T("Share"), ImageID("I_SHARE")))->OnClick.Add([this](UI::EventParams &e) {
				ShareFrameDump(dumpPath_);
				TriggerFinish(DR_OK);
			});
		}
		if (CanSaveFileAs()) {
			parent->Add(new Choice(di->T("Save"), ImageID("I_FILE_SAVE")))->OnClick.Add([this, di](UI::EventParams &e) {
				// Stays open until the picker answers, since the answer is dropped once the screen is gone.
				System_BrowseForFileSave(GetRequesterToken(), di->T("Save"), dumpPath_.GetFilename(), BrowseFileType::ANY, [this](std::string_view value, int) {
					auto sy = GetI18NCategory(I18NCat::SYSTEM);
					const Path dest(value);
					if (CopyFileContents(dumpPath_, dest)) {
						// A picked document's URI ends in an ID, so ask for its name.
						File::FileInfo info;
						std::string name = dumpPath_.GetFilename();
						if (File::GetFileInfo(dest, &info) && !info.name.empty()) {
							name = info.name;
						}
						g_OSD.Show(OSDType::MESSAGE_SUCCESS, name);
					} else {
						g_OSD.Show(OSDType::MESSAGE_ERROR, sy->T("Failed"));
					}
					TriggerFinish(DR_OK);
				});
			});
		}
		parent->Add(new Choice(pa->T("Continue")))->OnClick.Add([this](UI::EventParams &e) {
			TriggerFinish(DR_CANCEL);
		});
	}

private:
	Path dumpPath_;
};

extern ScreenManager *g_screenManager;

void OnFrameDumpCreated(const Path &dumpPath, bool openNow) {
	NOTICE_LOG(Log::System, "Frame dump created at '%s'", dumpPath.c_str());
	std::function<void()> open;
	if (System_GetPropertyBool(SYSPROP_CAN_SHOW_FILE)) {
		open = [dumpPath]() { System_ShowFileInFolder(dumpPath); };
	} else if (CanShareFiles() || CanSaveFileAs()) {
		open = [dumpPath]() { g_screenManager->push(new FrameDumpPopupScreen(dumpPath)); };
	}
	g_OSD.Show(OSDType::MESSAGE_SUCCESS, GetFriendlyPath(dumpPath), 7.0f, "framedump");
	if (!open) {
		return;
	}
	if (openNow) {
		// The recorder calls back on the emulation thread.
		System_RunOnMainThread(open);
	} else {
		g_OSD.SetClickCallback("framedump", open);
	}
}

void SaveFrameDump() {
	if (!gpu) {
		return;
	}
	gpu->GetRecorder()->RecordNextFrame([](const Path &dumpPath) {
		OnFrameDumpCreated(dumpPath, true);
	});
}

void DevMenuScreen::CreatePopupContents(UI::ViewGroup *parent) {
	using namespace UI;
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);
	auto sy = GetI18NCategory(I18NCat::SYSTEM);

	ScrollView *scroll = parent->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f)));
	PopupChoiceGroupList *groups = scroll->Add(new PopupChoiceGroupList());
	groups->SetSpacing(12.0f);

	// Debuggers and the developer settings.
	ChoiceGroup *debugGroup = groups->Add(new ChoiceGroup());

	debugGroup->Add(new Choice(dev->T("Debugger"), ImageID("I_DEBUGGER")))->OnClick.Add([](UI::EventParams &e) {
		g_Config.bShowImDebugger = !g_Config.bShowImDebugger;
	});

	if (WebServerRunning(WebServerFlags::DEBUGGER)) {
		debugGroup->Add(new Choice(dev->T("Remote debugger"), ImageID("I_NETWORK")))->OnClick.Add([](UI::EventParams &e) {
			int port = g_Config.iRemoteISOPort;  // Also used for serving a local remote debugger.
			if (g_Config.bRemoteDebuggerLocal) {
				// TODO: Need to modify this URL to add /cpu when we upgrade to the latest version of the web debugger.
				char uri[64];
				snprintf(uri, sizeof(uri), "http://localhost:%d/debugger/", port);
				System_LaunchUrl(LaunchUrlType::BROWSER_URL, uri);
			} else {
				System_LaunchUrl(LaunchUrlType::BROWSER_URL, "http://ppsspp-debugger.unknownbrackets.org/cpu");  // NOTE: https doesn't work
			}
		});
	}

	debugGroup->Add(new Choice(sy->T("Developer Tools")))->OnClick.Add([this](UI::EventParams &e) {
		UpdateUIState(UISTATE_PAUSEMENU);
		GameSettingsScreen *settings = new GameSettingsScreen(gamePath_);
		settings->OpenDeveloperTools();
		screenManager()->push(settings);
	});

	// Graphics.
	ChoiceGroup *graphicsGroup = groups->Add(new ChoiceGroup());

	if (PSP_CoreParameter().fileType != IdentifiedFileType::PPSSPP_GE_DUMP) {
		graphicsGroup->Add(new Choice(dev->T("Create frame dump")))->OnClick.Add([](UI::EventParams &e) {
			SaveFrameDump();
		});
	}

	// Debug overlay
	AddOverlayList(graphicsGroup, screenManager());

	ChoiceGroup *genCodeGroup = groups->Add(new ChoiceGroup());

	genCodeGroup->Add(new Choice(dev->T("Shader Viewer")))->OnClick.Add([this](UI::EventParams &e) {
		UpdateUIState(UISTATE_PAUSEMENU);
		if (gpu) { // Avoid crashing if chosen while the game is being loaded.
			screenManager()->push(new ShaderListScreen());
		}
	});

	genCodeGroup->Add(new Choice(dev->T("Generate editable AOT project")))->OnClick.Add([this, dev](UI::EventParams &e) {
		UpdateUIState(UISTATE_PAUSEMENU);
		std::vector<ShareZipEntry> projectFiles;
		size_t nativeBlockCount = 0;
		std::string error;
		if (!ExportEditableAOTProject(gamePath_, &projectFiles, &nativeBlockCount, &error)) {
			screenManager()->push(new MessagePopupScreen(dev->T("AOT export"), error, GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
			return;
		}
		std::string message = "Generated " + std::to_string(nativeBlockCount) + " editable native AOT blocks. It uses one compiler job by default to reduce memory pressure; set `AOT_BUILD_JOBS=2` only on a machine with sufficient RAM.\nProject files saved under PSP/SYSTEM/DUMP/AOT/<GameID>.";
		if (g_Config.bAOTProgressiveCapture) {
			message += "\nNative translation used the exact guest block ranges recorded by this game's JIT capture inventory; analyzed functions are included as project metadata.";
		}
		message += "\n\nmodule.cpp contains the editable native code compiled into the module. Edit it directly to change behavior; exports preserve this file and refresh module.generated.cpp as the clean baseline. functions.generated.cpp is the inventory of analyzed PSP functions and provenance metadata. Compile the module with the exact matching PPSSPP/NDK toolchain. Selected common branches with safe integer delay slots and supported RAM accesses are native; branch-likely forms, unsafe delay slots, FPU/VFPU, syscalls, and unsupported accesses remain on the normal JIT path.";
		if (CanShareFiles() && ShareFilesAsZip("PPSSPP_Editable_AOT_Project", projectFiles)) {
			message += "\n\nThe complete editable project was also sent to the system share menu.";
		}
		screenManager()->push(new MessagePopupScreen(dev->T("AOT export"), message, GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
	});

	genCodeGroup->Add(new Choice(dev->T("Load trusted AOT module...")))->OnClick.Add([this, dev](UI::EventParams &e) {
		UpdateUIState(UISTATE_PAUSEMENU);
		System_BrowseForFile(GetRequesterToken(), "Select a trusted PPSSPP AOT native module", BrowseFileType::ANY,
			[this, dev](std::string_view response, int) {
				if (response.empty()) {
					return;
				}
				if (!currentMIPS) {
					screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "No active PSP CPU is available.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
					return;
				}

				const Path source{ std::string(response) };
				const std::string gameID = g_Config.GetGameID();
				if (gameID.empty() || gameID.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos) {
					screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "The active game has no safe Game ID for a per-game AOT module.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
					return;
				}
				const Path moduleDirectory = GetSysDirectory(DIRECTORY_APP_CACHE) / "AOT" / gameID;
				if (!File::CreateFullPath(moduleDirectory)) {
					screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "Could not create the per-game AOT module directory.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
					return;
				}

				std::string extension = ".so";
#if PPSSPP_PLATFORM(WINDOWS) && !PPSSPP_PLATFORM(UWP)
					extension = ".dll";
#elif PPSSPP_PLATFORM(MAC)
					extension = ".dylib";
#endif
				const Path privateModulePath = moduleDirectory / ("ppsspp_aot_module" + extension);
				if (File::Exists(privateModulePath)) {
#if PPSSPP_PLATFORM(ANDROID)
					const std::string existingModulePath = privateModulePath.ToCString();
					chmod(existingModulePath.c_str(), S_IRUSR | S_IWUSR);
#endif
					if (!File::Delete(privateModulePath)) {
						screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "Could not replace the previously installed per-game AOT module.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
						return;
					}
				}
				if (!File::Copy(source, privateModulePath)) {
					screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "Could not copy the selected module into app-private storage. Select a local native module built for this PPSSPP version and architecture.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
					return;
				}
#if PPSSPP_PLATFORM(ANDROID)
				// Android 14+ requires dynamically loaded code files to be read-only.
				// The module remains in app-private storage and is made immutable before dlopen().
				const std::string privateModulePathString = privateModulePath.ToCString();
				if (chmod(privateModulePathString.c_str(), S_IRUSR | S_IRGRP | S_IROTH) != 0) {
					screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "Could not mark the copied native module as read-only. Android requires this for dynamically loaded code.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
					return;
				}
#endif

				MIPSComp::AOT::ModuleIdentity identity;
				identity.architecture = MIPSComp::AOT::GetHostArchitecture();
				identity.gameID = g_Config.GetGameID();
				identity.translatorVersion = MIPSComp::AOT::CURRENT_TRANSLATOR_VERSION;
				identity.projectRevision = std::string("editable-aot-project-v1:") + PPSSPP_GIT_VERSION;
				// The loader recomputes the selected module's code-range fingerprint from live PSP memory.
				if (!currentMIPS->RequestAOTModuleLoad(privateModulePath, identity)) {
					screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "The module is incompatible with the active PSP CPU or host architecture.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
					return;
				}

				screenManager()->push(new MessagePopupScreen(dev->T("AOT import queued"),
					"Only load native modules you built or fully trust. They execute with PPSSPP's app permissions; identity checks are not a sandbox.\n\nThe module was installed in the per-game AOT cache and queued. It will also be discovered automatically on future launches while native AOT is enabled.",
					GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
			},
			[this, dev](int) {
				screenManager()->push(new MessagePopupScreen(dev->T("AOT import"), "The native module picker could not be opened.", GetI18NCategory(I18NCat::DIALOG)->T("OK"), ""));
			});
	});
	genCodeGroup->Add(new Choice(dev->T("Jit Compare")))->OnClick.Add([this](UI::EventParams &e) {
		UpdateUIState(UISTATE_PAUSEMENU);
		screenManager()->push(new JitCompareScreen());
	});

	// Logging.
	ChoiceGroup *logGroup = groups->Add(new ChoiceGroup());

	logGroup->Add(new Choice(dev->T("Log View")))->OnClick.Add([this](UI::EventParams & e) {
		UpdateUIState(UISTATE_PAUSEMENU);
		screenManager()->push(new LogViewScreen());
	});

	logGroup->Add(new Choice(dev->T("Logging Channels")))->OnClick.Add([this](UI::EventParams & e) {
		UpdateUIState(UISTATE_PAUSEMENU);
		screenManager()->push(new LogConfigScreen());
	});

	logGroup->Add(new Choice(dev->T("Reset limited logging")))->OnClick.Add([](UI::EventParams &e) {
		Reporting::ResetCounts();
	});

	// This one is not very useful these days, and only really on desktop. Hide it on other platforms.
	if (System_GetPropertyInt(SYSPROP_DEVICE_TYPE) == DEVICE_TYPE_DESKTOP) {
		logGroup->Add(new Choice(dev->T("Dump next frame to log")))->OnClick.Add([](UI::EventParams &e) {
			if (gpu) {
				gpu->DumpNextFrame();
			}
		});
	}

	// The emulated system.
	ChoiceGroup *systemGroup = groups->Add(new ChoiceGroup());

	systemGroup->Add(new Choice(dev->T("Toggle Freeze")))->OnClick.Add([](UI::EventParams &e) {
		// Freezing restores a savestate every frame, so it's not allowed in hardcore mode.
		if (Achievements::WarnUserIfHardcoreModeActive(false)) {
			return;
		}
		if (PSP_CoreParameter().frozen) {
			PSP_CoreParameter().frozen = false;
		} else {
			PSP_CoreParameter().freezeNext = true;
		}
	});

	systemGroup->Add(new Choice(dev->T("GPI/GPO switches/LEDs")))->OnClick.Add([this, dev](UI::EventParams &e) {
		screenManager()->push(new GPIGPOScreen(dev->T("GPI/GPO switches/LEDs")));
	});

	systemGroup->Add(new Choice(dev->T("Compatibility flags")))->OnClick.Add([this](UI::EventParams &e) {
		auto dev = GetI18NCategory(I18NCat::DEVELOPER);
		auto di = GetI18NCategory(I18NCat::DIALOG);
		std::string activeFlags = PSP_CoreParameter().compat.GetActiveFlagsString();
		std::string compatText = join(di->T("Enabled"), "\n");
		compatText += activeFlags.empty() ? "None" : activeFlags;
		compatText += "\n\n";
		std::string ignored = g_Config.sIgnoreCompatSettings;
		compatText += join(di->T("Ignored"), ":");
		if (ignored.empty()) {
			compatText += " None";
		} else {
			compatText += "\n" + ignored;
		}
		compatText += "\n\n";
		compatText += "Loaded files: ";
		for (const auto &file : PSP_CoreParameter().compat.filesLoaded()) {
			compatText += "\n" + file;
		}
		screenManager()->push(new MessagePopupScreen(dev->T("Compatibility flags"), compatText, di->T("OK"), ""));
	});

	g_logManager.EnableOutput(LogOutput::RingBuffer);
}

void DevMenuScreen::dialogFinished(const Screen *dialog, DialogResult result) {
	UpdateUIState(UISTATE_INGAME);
	// Close when a subscreen got closed.
	// TODO: a bug in screenmanager causes this not to work here.
	// TriggerFinish(DR_OK);
}

void GPIGPOScreen::CreatePopupContents(UI::ViewGroup *parent) {
	using namespace UI;
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);
	ScrollView *scroll = parent->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f)));
	ChoiceGroup *content = scroll->Add(new ChoiceGroup());
	content->Add(new CheckBox(&g_Config.bShowGPOLEDs, dev->T("Show GPO LEDs")));
	for (int i = 0; i < 8; i++) {
		std::string name = ApplySafeSubstitutions(dev->T("GPI switch %1"), i);
		content->Add(new BitCheckBox(&g_GPIBits, 1 << i, name));
	}
}

void LogViewScreen::UpdateLog() {
	using namespace UI;
	const RingbufferLog &ring = g_logManager.GetRingbuffer();
	vert_->Clear();

	// TODO: Direct rendering without TextViews.
	for (int i = ring.GetCount() - 1; i >= 0; i--) {
		TextView *v = vert_->Add(new TextView(StripSpaces(ring.TextAt(i)), FLAG_DYNAMIC_ASCII, true));
		uint32_t color = LogManager::GetLevelColor(ring.LevelAt(i));
		v->SetTextColor(0xFF000000 | color);
	}
	toBottom_ = true;
}

void LogViewScreen::update() {
	UISimpleBaseDialogScreen::update();
	if (toBottom_) {
		toBottom_ = false;
		scroll_->ScrollToBottom();
	}
}

std::string_view LogViewScreen::GetTitle() const {
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);
	return dev->T("Log View");
}

void LogViewScreen::CreateDialogViews(UI::ViewGroup *parent) {
	using namespace UI;

	scroll_ = parent->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, FILL_PARENT, 1.0f, Margins(12))));
	vert_ = scroll_->Add(new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
	vert_->SetSpacing(0);

	UpdateLog();
}

std::string_view LogConfigScreen::GetTitle() const {
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);
	return dev->T("Logging Channels");
}

void LogConfigScreen::CreateSettingsViews(UI::ViewGroup *parent, bool inPopup) {
	using namespace UI;

	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);

	ChoiceGroupList *groupList = parent->Add(new ChoiceGroupList());
	ChoiceGroup *toggles = groupList->Add(new ChoiceGroup());

	toggles->Add(new Choice(di->T("Toggle All")))->OnClick.Handle(this, &LogConfigScreen::OnToggleAll);
	toggles->Add(new Choice(di->T("Enable All")))->OnClick.Handle(this, &LogConfigScreen::OnEnableAll);
	toggles->Add(new Choice(di->T("Disable All")))->OnClick.Handle(this, &LogConfigScreen::OnDisableAll);
	toggles->Add(new Choice(dev->T("Log Level")))->OnClick.Handle(this, &LogConfigScreen::OnLogLevel);
}

void LogConfigScreen::CreateContentViews(UI::ViewGroup *parent) {
	using namespace UI;

	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);

	int cellSize = 350;

	UI::GridLayoutSettings gridsettings(cellSize, 64, 5);
	gridsettings.fillCells = true;
	gridsettings.squeezeColumns = true;
	GridLayout *grid = parent->Add(new GridLayoutList(gridsettings, new LayoutParams(FILL_PARENT, WRAP_CONTENT)));

	for (int i = 0; i < LogManager::GetNumChannels(); i++) {
		Log type = (Log)i;
		LogChannel *chan = g_logManager.GetLogChannel(type);
		LinearLayout *row = new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(cellSize - 50, WRAP_CONTENT));
		row->SetSpacing(0);
		row->Add(new CheckBox(&chan->enabled, "", "", new LinearLayoutParams(50, WRAP_CONTENT)));
		row->Add(new PopupMultiChoice((int *)&chan->level, LogManager::GetLogTypeName(type), logLevelList, 1, 6, I18NCat::NONE, screenManager(), new LinearLayoutParams(1.0)));
		grid->Add(row);
	}
}

void LogConfigScreen::OnToggleAll(UI::EventParams &e) {
	for (int i = 0; i < LogManager::GetNumChannels(); i++) {
		LogChannel *chan = g_logManager.GetLogChannel((Log)i);
		chan->enabled = !chan->enabled;
	}
}

void LogConfigScreen::OnEnableAll(UI::EventParams &e) {
	for (int i = 0; i < LogManager::GetNumChannels(); i++) {
		LogChannel *chan = g_logManager.GetLogChannel((Log)i);
		chan->enabled = true;
	}
}

void LogConfigScreen::OnDisableAll(UI::EventParams &e) {
	for (int i = 0; i < LogManager::GetNumChannels(); i++) {
		LogChannel *chan = g_logManager.GetLogChannel((Log)i);
		chan->enabled = false;
	}
}

void LogConfigScreen::OnLogLevelChange(UI::EventParams &e) {
	RecreateViews();
}

void LogConfigScreen::OnLogLevel(UI::EventParams &e) {
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);

	auto logLevelScreen = new LogLevelScreen(dev->T("Log Level"));
	logLevelScreen->OnChoice.Handle(this, &LogConfigScreen::OnLogLevelChange);
	if (e.v)
		logLevelScreen->SetPopupOrigin(e.v);
	screenManager()->push(logLevelScreen);
}

LogLevelScreen::LogLevelScreen(std::string_view title) : ListPopupScreen(title) {
	int NUMLOGLEVEL = 6;    
	std::vector<std::string> list;
	for (int i = 0; i < NUMLOGLEVEL; ++i) {
		list.push_back(logLevelList[i]);
	}
	adaptor_ = UI::StringVectorListAdaptor(list, -1);

	// CreateViews takes care of, well, that.
}

void LogLevelScreen::OnCompleted(DialogResult result) {
	if (result != DR_OK)
		return;
	int selected = listView_->GetSelected();
	
	for (int i = 0; i < LogManager::GetNumChannels(); ++i) {
		Log type = (Log)i;
		LogChannel *chan = g_logManager.GetLogChannel(type);
		if (chan->enabled)
			chan->level = (LogLevel)(selected + 1);
	}
}

struct JitDisableFlag {
	MIPSComp::JitDisable flag;
	const char *name;
};

// Please do not try to translate these :)
static const JitDisableFlag jitDisableFlags[] = {
	{ MIPSComp::JitDisable::ALU, "ALU" },
	{ MIPSComp::JitDisable::ALU_IMM, "ALU_IMM" },
	{ MIPSComp::JitDisable::ALU_BIT, "ALU_BIT" },
	{ MIPSComp::JitDisable::MULDIV, "MULDIV" },
	{ MIPSComp::JitDisable::FPU, "FPU" },
	{ MIPSComp::JitDisable::FPU_COMP, "FPU_COMP" },
	{ MIPSComp::JitDisable::FPU_XFER, "FPU_XFER" },
	{ MIPSComp::JitDisable::VFPU_VEC, "VFPU_VEC" },
	{ MIPSComp::JitDisable::VFPU_MTX_VTFM, "VFPU_MTX_VTFM" },
	{ MIPSComp::JitDisable::VFPU_MTX_VMSCL, "VFPU_MTX_VMSCL" },
	{ MIPSComp::JitDisable::VFPU_MTX_VMMUL, "VFPU_MTX_VMMUL" },
	{ MIPSComp::JitDisable::VFPU_MTX_VMMOV, "VFPU_MTX_VMMOV" },
	{ MIPSComp::JitDisable::VFPU_COMP, "VFPU_COMP" },
	{ MIPSComp::JitDisable::VFPU_XFER, "VFPU_XFER" },
	{ MIPSComp::JitDisable::LSU, "LSU" },
	{ MIPSComp::JitDisable::LSU_UNALIGNED, "LSU_UNALIGNED" },
	{ MIPSComp::JitDisable::LSU_FPU, "LSU_FPU" },
	{ MIPSComp::JitDisable::LSU_VFPU, "LSU_VFPU" },
	{ MIPSComp::JitDisable::SIMD, "SIMD" },
	{ MIPSComp::JitDisable::BLOCKLINK, "Block Linking" },
	{ MIPSComp::JitDisable::POINTERIFY, "Pointerify" },
	{ MIPSComp::JitDisable::STATIC_ALLOC, "Static regalloc" },
	{ MIPSComp::JitDisable::CACHE_POINTERS, "Cached pointers" },
	{ MIPSComp::JitDisable::REGALLOC_GPR, "GPR Regalloc across instructions" },
	{ MIPSComp::JitDisable::REGALLOC_FPR, "FPR Regalloc across instructions" },
};

void JitDebugScreen::CreateViews() {
	using namespace UI;

	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);

	root_ = new ScrollView(ORIENT_VERTICAL);

	LinearLayout *vert = root_->Add(new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
	vert->SetSpacing(0);

	LinearLayout *topbar = new LinearLayout(ORIENT_HORIZONTAL);
	topbar->Add(new Choice(ImageID("I_CHEVRON_LEFT")))->OnClick.Handle<UIScreen>(this, &UIScreen::OnBack);
	topbar->Add(new Choice(di->T("Disable All")))->OnClick.Handle(this, &JitDebugScreen::OnDisableAll);
	topbar->Add(new Choice(di->T("Enable All")))->OnClick.Handle(this, &JitDebugScreen::OnEnableAll);
	topbar->SetRoundCorners();

	vert->Add(topbar);
	ChoiceGroup *disabledFlags = vert->Add(new ChoiceGroupList())->Add(new ChoiceGroup(dev->T("Disabled JIT functionality")));

	for (auto flag : jitDisableFlags) {
		// Do not add translation of these.
		disabledFlags->Add(new BitCheckBox(&g_Config.uJitDisableFlags, (uint32_t)flag.flag, flag.name));
	}
}

void JitDebugScreen::OnEnableAll(UI::EventParams &e) {
	g_Config.uJitDisableFlags &= ~(uint32_t)MIPSComp::JitDisable::ALL_FLAGS;
}

void JitDebugScreen::OnDisableAll(UI::EventParams &e) {
	g_Config.uJitDisableFlags |= (uint32_t)MIPSComp::JitDisable::ALL_FLAGS;
}

int ShaderListScreen::ListShaders(DebugShaderType shaderType, UI::LinearLayout *view) {
	using namespace UI;
	std::vector<std::string> shaderIds_ = gpu->DebugGetShaderIDs(shaderType);
	int count = 0;
	for (const auto &id : shaderIds_) {
		Choice *choice = view->Add(new Choice(gpu->DebugGetShaderString(id, shaderType, SHADER_STRING_SHORT_DESC)));
		choice->SetTag(id);
		choice->SetDrawTextFlags(FLAG_DYNAMIC_ASCII);
		choice->OnClick.Handle(this, &ShaderListScreen::OnShaderClick);
		count++;
	}
	return count;
}

static constexpr struct { DebugShaderType type; const char *name; } shaderTypes[] = {
	{ SHADER_TYPE_VERTEX, "Vertex" },
	{ SHADER_TYPE_FRAGMENT, "Fragment" },
	{ SHADER_TYPE_VERTEXLOADER, "VertexLoader" },
	{ SHADER_TYPE_PIPELINE, "Pipeline" },
	{ SHADER_TYPE_TEXTURE, "Texture" },
	{ SHADER_TYPE_SAMPLER, "Sampler" },
};

void ShaderListScreen::CreateTabs() {
	using namespace UI;

	for (size_t i = 0; i < ARRAY_SIZE(shaderTypes); i++) {
		int count = (int)gpu->DebugGetShaderIDs(shaderTypes[i].type).size();
		AddTab(shaderTypes[i].name, StringFromFormat("%s (%d)", shaderTypes[i].name, count), [this, i](UI::LinearLayout *tabContent) {
			if (g_Config.iGPUBackend == (int)GPUBackend::VULKAN && shaderTypes[i].type == SHADER_TYPE_PIPELINE) {
				CollapsibleSection *pipelineAnalysisSection = tabContent->Add(new CollapsibleSection("Pipeline Analysis"));
				AddPipelineAnalysis(pipelineAnalysisSection);
				pipelineAnalysisSection->SetOpen(false);
			}

			LinearLayout *shaderList = new LinearLayoutList(ORIENT_VERTICAL, new LayoutParams(FILL_PARENT, WRAP_CONTENT));
			int count = ListShaders(shaderTypes[i].type, shaderList);
			tabContent->Add(shaderList);
		});
	}
}

const bool IsSameExceptForShaders(const VulkanPipelineKey &a, const VulkanPipelineKey &b) {
	return a.useHWTransform == b.useHWTransform && a.raster == b.raster && a.vtxFmtId == b.vtxFmtId;
}

const bool IsSameExceptForVertexFormat(const VulkanPipelineKey &a, const VulkanPipelineKey &b) {
	return a.useHWTransform == b.useHWTransform && a.raster == b.raster && a.vid == b.vid && a.fid == b.fid;
}

void ShaderListScreen::AddPipelineAnalysis(UI::LinearLayout *tabContent) {
#if !PPSSPP_PLATFORM(UWP)
	GPU_Vulkan *vgpu = dynamic_cast<GPU_Vulkan *>(gpu);
	// The software renderer can run on the Vulkan backend too.
	if (!vgpu) {
		return;
	}
	const PipelineManagerVulkan *pipelineManager = vgpu->GetPipelineManager();
	// Collect all pipeline keys in a vector.
	std::vector<VulkanPipelineKey> keys;
	pipelineManager->GetPipelines().Iterate([&keys](const VulkanPipelineKey &key, VulkanPipeline *pipeline) {
		keys.push_back(key);
	});

	using namespace UI;

	// Now, see if there are two pipelines that are identical except for the shader IDs. If so, we may be able to
	// merge them by making the shaders a bit more "uber".
	for (size_t i = 0; i < keys.size(); i++) {
		std::string toBeMerged;
		for (size_t j = i + 1; j < keys.size(); j++) {
			const VulkanPipelineKey &keyA = keys[i];
			const VulkanPipelineKey &keyB = keys[j];
			if (IsSameExceptForShaders(keyA, keyB)) {
				// Found a pair of pipelines that are identical except for the shaders.
				if (keyA.vid != keyB.vid) {
					toBeMerged += "VShader: " + keyA.vid.Description(false) + " vs " + keyB.vid.Description(false) + "\n";
				}
				if (keyA.fid != keyB.fid) {
					toBeMerged += "FShader: " + keyA.fid.Description(false) + " vs " + keyB.fid.Description(false) + "\n";
				}
			}
			if (IsSameExceptForVertexFormat(keyA, keyB)) {
				if (keyA.vtxFmtId != 0 && keyB.vtxFmtId != 0 && keyA.vtxFmtId != keyB.vtxFmtId) {
					DecVtxFormat fmtA;
					DecVtxFormat fmtB;
					fmtA.InitializeFromID(keyA.vtxFmtId);
					fmtB.InitializeFromID(keyB.vtxFmtId);
					toBeMerged += "VertexFmt: " + fmtA.ToString() + " vs " + fmtB.ToString() + "\n";
				}
			}
		}
		if (!toBeMerged.empty()) {
			tabContent->Add(new UI::TextView(keys[i].GetDescription(SHADER_STRING_SHORT_DESC), FLAG_DYNAMIC_ASCII, true));
			tabContent->Add(new UI::TextView(toBeMerged, FLAG_DYNAMIC_ASCII, true));
		}
	}
#endif
}

void ShaderListScreen::OnShaderClick(UI::EventParams &e) {
	using namespace UI;
	std::string id = e.v->Tag();
	DebugShaderType type = shaderTypes[GetCurrentTab()].type;
	screenManager()->push(new ShaderViewScreen(id, type));
}

void ShaderViewScreen::CreateViews() {
	using namespace UI;

	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);

	LinearLayout *layout = new LinearLayout(ORIENT_VERTICAL);
	root_ = layout;

	LinearLayout *topbar = new LinearLayout(ORIENT_HORIZONTAL);
	topbar->Add(new Choice(ImageID("I_CHEVRON_LEFT"), new LinearLayoutParams(ITEM_HEIGHT, ITEM_HEIGHT)))->OnClick.Handle<UIScreen>(this, &UIScreen::OnBack);
	topbar->Add(new Choice(ImageID("I_FILE_COPY"), new LinearLayoutParams(ITEM_HEIGHT, ITEM_HEIGHT)))->OnClick.Add([this](UI::EventParams &e) {
		System_CopyStringToClipboard(gpu->DebugGetShaderString(id_, type_, SHADER_STRING_SHORT_DESC));
	});
	topbar->Add(new Choice(dev->T("Copy source code"), ImageID("I_FILE_COPY"), new LinearLayoutParams(WRAP_CONTENT, ITEM_HEIGHT)))->OnClick.Add([this](UI::EventParams &e) {
		System_CopyStringToClipboard(gpu->DebugGetShaderString(id_, type_, SHADER_STRING_SOURCE_CODE));
	});
	topbar->Add(new TextView(gpu->DebugGetShaderString(id_, type_, SHADER_STRING_SHORT_DESC), FLAG_DYNAMIC_ASCII | FLAG_WRAP_TEXT, false, new LinearLayoutParams(0.0f, Gravity::G_VCENTER)));
	topbar->SetRoundCorners();
	layout->Add(topbar);

	ScrollView *scroll = new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(1.0));
	scroll->SetTag("DevShaderView");
	layout->Add(scroll);

	LinearLayout *lineLayout = new LinearLayoutList(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));
	lineLayout->SetSpacing(0.0);
	scroll->Add(lineLayout);

	std::vector<std::string> lines;
	SplitString(gpu->DebugGetShaderString(id_, type_, SHADER_STRING_SOURCE_CODE), '\n', lines);

	for (const auto &line : lines) {
		lineLayout->Add(new TextView(line, FLAG_DYNAMIC_ASCII | FLAG_WRAP_TEXT, true));
	}
}

bool ShaderViewScreen::key(const KeyInput &ki) {
	if (ki.flags & KeyInputFlags::CHAR) {
		if (ki.unicodeChar == 'C' || ki.unicodeChar == 'c') {
			System_CopyStringToClipboard(gpu->DebugGetShaderString(id_, type_, SHADER_STRING_SHORT_DESC));
		}
	}
	return UIBaseDialogScreen::key(ki);
}

static const std::string g_framedumpsBaseUrl = "http://framedump.ppsspp.org/repro/";

FrameDumpTestScreen::~FrameDumpTestScreen() {
	if (listing_) {
		listing_->Cancel();
	}
	if (dumpDownload_) {
		dumpDownload_->Cancel();
	}
}

void FrameDumpTestScreen::CreateTabs() {
	using namespace UI;

	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);

	AddTab("General", di->T("Dumps"), [this](UI::LinearLayout *parent) {
		ChoiceGroup *dumps = parent->Add(new ChoiceGroupList())->Add(new ChoiceGroup("GE Frame Dumps"));

		for (auto &file : files_) {
			const std::string url = g_framedumpsBaseUrl + file;
			Choice *c = dumps->Add(new Choice(file));
			c->SetTag(url);
			c->OnClick.Add([this, url = Path(url)](UI::EventParams &e) {
				INFO_LOG(Log::Common, "Trying to launch '%s'", url.c_str());
				// Our disc streaming functionality detects the URL and takes over and handles loading framedumps well,
				// except for some reason the game ID.
				// TODO: Fix that since it can be important for compat settings.
				screenManager()->switchScreen(new EmuScreen(url));
			});
		}
	});

	EnsureTabs();
}

void FrameDumpTestScreen::update() {
	UITabbedBaseDialogScreen::update();

	if (!listing_) {
		const char *acceptMime = "text/html, */*; q=0.8";
		listing_ = g_DownloadManager.StartDownload(g_framedumpsBaseUrl, Path(), http::RequestFlags::ProgressBar | http::RequestFlags::ProgressBarDelayed, acceptMime);
	}

	// Once: an empty or failed listing would otherwise come back here every frame.
	if (listing_ && listing_->Done() && !listingHandled_) {
		listingHandled_ = true;
		if (listing_->ResultCode() == 200) {
			std::string listingHtml;
			listing_->buffer().TakeAll(&listingHtml);

			std::vector<std::string> lines;
			// We rely slightly on nginx listing format here. Not great.
			SplitString(listingHtml, '\n', lines);
			for (auto &line : lines) {
				std::string trimmed(StripSpaces(line));
				if (startsWith(trimmed, "<a href=\"")) {
					trimmed = trimmed.substr(strlen("<a href=\""));
					size_t offset = trimmed.find('\"');
					if (offset != std::string::npos) {
						trimmed = trimmed.substr(0, offset);
						if (endsWith(trimmed, ".ppdmp")) {
							INFO_LOG(Log::Common, "Found ppdmp: '%s'", trimmed.c_str());
							files_.push_back(trimmed);
						}
					}
				}
			}
		} else {
			// something went bad. Too lazy to make UI, so let's just finish this screen.
			TriggerFinish(DialogResult::DR_CANCEL);
		}
		RecreateViews();
	}
}

bool TouchTestScreen::touch(const TouchInput &touch) {
	UIBaseDialogScreen::touch(touch);
	if (touch.flags & TouchInputFlags::DOWN) {
		bool found = false;
		for (int i = 0; i < MAX_TOUCH_POINTS; i++) {
			if (touches_[i].id == touch.id) {
				WARN_LOG(Log::System, "Double touch");
				touches_[i].x = touch.x;
				touches_[i].y = touch.y;
				found = true;
			}
		}
		if (!found) {
			for (int i = 0; i < MAX_TOUCH_POINTS; i++) {
				if (touches_[i].id == -1) {
					touches_[i].id = touch.id;
					touches_[i].x = touch.x;
					touches_[i].y = touch.y;
					break;
				}
			}
		}
	}
	if (touch.flags & TouchInputFlags::MOVE) {
		bool found = false;
		for (int i = 0; i < MAX_TOUCH_POINTS; i++) {
			if (touches_[i].id == touch.id) {
				touches_[i].x = touch.x;
				touches_[i].y = touch.y;
				found = true;
			}
		}
		if (!found && touch.buttons) {
			WARN_LOG(Log::System, "Move with buttons %d without touch down: %d", touch.buttons, touch.id);
		}
	}
	if (touch.flags & TouchInputFlags::UP) {
		bool found = false;
		for (int i = 0; i < MAX_TOUCH_POINTS; i++) {
			if (touches_[i].id == touch.id) {
				found = true;
				touches_[i].id = -1;
				break;
			}
		}
		if (!found) {
			WARN_LOG(Log::System, "Touch release without touch down");
		}
	}
	return true;
}

void RecreateActivity() {
	const int SYSTEM_JELLYBEAN = 16;
	if (System_GetPropertyInt(SYSPROP_SYSTEMVERSION) >= SYSTEM_JELLYBEAN) {
		INFO_LOG(Log::System, "Sending recreate");
		System_Notify(SystemNotification::FORCE_RECREATE_ACTIVITY);
		INFO_LOG(Log::System, "Got back from recreate");
	} else {
		auto gr = GetI18NCategory(I18NCat::GRAPHICS);
		System_Toast(gr->T_cstr("Must Restart", "You must restart PPSSPP for this change to take effect"));
	}
}

// TODO: Move this screen out into its own file.
void TouchTestScreen::CreateViews() {
	using namespace UI;

	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto gr = GetI18NCategory(I18NCat::GRAPHICS);
	root_ = new LinearLayout(ORIENT_VERTICAL);
	LinearLayout *theTwo = new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(1.0f));

	// TODO: This one should use DYNAMIC_ASCII. Though doesn't matter much.
	lastKeyEvents_ = theTwo->Add(new TextView("-", new LayoutParams(FILL_PARENT, WRAP_CONTENT)));

	root_->Add(theTwo);

	ChoiceGroupList *choices = root_->Add(new ChoiceGroupList());
	ChoiceGroup *choiceGroup = choices->Add(new ChoiceGroup());

#if !PPSSPP_PLATFORM(UWP)
	static const char *renderingBackend[] = { "OpenGL", "(n/a)", "Direct3D 11", "Vulkan", "Metal" };
	PopupMultiChoice *renderingBackendChoice = choiceGroup->Add(new PopupMultiChoice(&g_Config.iGPUBackend, gr->T("Backend"), renderingBackend, (int)GPUBackend::OPENGL, ARRAY_SIZE(renderingBackend), I18NCat::GRAPHICS, screenManager()));
	renderingBackendChoice->OnChoice.Handle(this, &TouchTestScreen::OnRenderingBackend);

	if (!g_Config.IsBackendEnabled(GPUBackend::OPENGL))
		renderingBackendChoice->HideChoice((int)GPUBackend::OPENGL);
	renderingBackendChoice->HideChoice(1);   // previously D3D9
	if (!g_Config.IsBackendEnabled(GPUBackend::DIRECT3D11))
		renderingBackendChoice->HideChoice((int)GPUBackend::DIRECT3D11);
	if (!g_Config.IsBackendEnabled(GPUBackend::VULKAN))
		renderingBackendChoice->HideChoice((int)GPUBackend::VULKAN);
	if (!g_Config.IsBackendEnabled(GPUBackend::METAL))
		renderingBackendChoice->HideChoice((int)GPUBackend::METAL);
#endif

#if PPSSPP_PLATFORM(ANDROID)
	choiceGroup->Add(new Choice(gr->T("Recreate Activity"), new LinearLayoutParams(WRAP_CONTENT, ITEM_HEIGHT)))->OnClick.Add([this](UI::EventParams&) {
		RecreateActivity();
	});
#endif
	choiceGroup->Add(new Choice(di->T("Back"), ImageID("I_CHEVRON_LEFT"), new LinearLayoutParams(WRAP_CONTENT, ITEM_HEIGHT)))->OnClick.Handle<UIScreen>(this, &UIScreen::OnBack);
}

void TouchTestScreen::UpdateLogView() {
	while (keyEventLog_.size() > 8) {
		keyEventLog_.erase(keyEventLog_.begin());
	}

	std::string text;
	for (auto &iter : keyEventLog_) {
		text += iter + "\n";
	}

	if (lastKeyEvents_) {
		lastKeyEvents_->SetText(text);
	}
}

bool TouchTestScreen::key(const KeyInput &key) {
	UIBaseDialogScreen::key(key);
	char buf[512];
	snprintf(buf, sizeof(buf), "%s (%d) Device ID: %d [%s%s%s%s%s%s%s%s]", KeyMap::GetKeyName(key.keyCode).c_str(), key.keyCode, key.deviceId,
		(key.flags & KeyInputFlags::IS_REPEAT) ? "REP " : "",
		(key.flags & KeyInputFlags::UP) ? "UP " : "",
		(key.flags & KeyInputFlags::DOWN) ? "DOWN " : "",
		(key.flags & KeyInputFlags::CHAR) ? "CHAR " : "",
		(key.flags & KeyInputFlags::ModCtrl) ? "CTRL " : "",
		(key.flags & KeyInputFlags::ModShift) ? "SHIFT " : "",
		(key.flags & KeyInputFlags::ModAlt) ? "ALT " : "",
		(key.flags & KeyInputFlags::ModMeta) ? "META " : "");
	keyEventLog_.push_back(buf);
	UpdateLogView();
	return true;
}

void TouchTestScreen::axis(const AxisInput &axis) {
	if (axis.deviceId == DEVICE_ID_MOUSE && (axis.axisId == JOYSTICK_AXIS_MOUSE_REL_X || axis.axisId == JOYSTICK_AXIS_MOUSE_REL_Y)) {
		// These spam a lot, don't log for now.
		return;
	}

	char buf[512];
	snprintf(buf, sizeof(buf), "Axis: %s (%d) (value %1.3f) Device ID: %d",
		KeyMap::GetAxisName(axis.axisId).c_str(), axis.axisId, axis.value, axis.deviceId);

	keyEventLog_.push_back(buf);
	if (keyEventLog_.size() > 8) {
		keyEventLog_.erase(keyEventLog_.begin());
	}
	UpdateLogView();
}

#undef DrawText

void TouchTestScreen::DrawForeground(UIContext &dc) {
	Bounds bounds = GetLayoutBounds(dc);

	double now = dc.FrameStartTime();
	double delta = now - lastFrameTime_;
	lastFrameTime_ = now;

	dc.BeginNoTex();
	for (int i = 0; i < MAX_TOUCH_POINTS; i++) {
		if (touches_[i].id != -1) {
			dc.Draw()->Circle(touches_[i].x, touches_[i].y, 100.0, 3.0, 80, 0.0f, 0xFFFFFFFF, 1.0);
		}
	}
	dc.Flush();

	dc.Begin();

	char buffer[4096];
	for (int i = 0; i < MAX_TOUCH_POINTS; i++) {
		if (touches_[i].id != -1) {
			dc.Draw()->Circle(touches_[i].x, touches_[i].y, 100.0, 3.0, 80, 0.0f, 0xFFFFFFFF, 1.0);
			snprintf(buffer, sizeof(buffer), "%0.1fx%0.1f", touches_[i].x, touches_[i].y);
			dc.DrawText(dc.GetTheme().uiFont, buffer, touches_[i].x, touches_[i].y + (touches_[i].y > g_display.dp_yres - 100.0f ? -135.0f : 95.0f), 0xFFFFFFFF, ALIGN_HCENTER | FLAG_DYNAMIC_ASCII);
		}
	}

	char extra_debug[2048]{};
	truncate_cpy(extra_debug, Android_GetInputDeviceDebugString());

	snprintf(buffer, sizeof(buffer),
		"display_res: %dx%d\n"
		"dp_res: %dx%d pixel_res: %dx%d\n"
		"dpi_scale: %0.3fx%0.3f\n"
		"dpi_scale_real: %0.3fx%0.3f\n"
		"delta: %0.2f ms fps: %0.3f\n%s",
		(int)System_GetPropertyInt(SYSPROP_DISPLAY_XRES), (int)System_GetPropertyInt(SYSPROP_DISPLAY_YRES),
		g_display.dp_xres, g_display.dp_yres, g_display.pixel_xres, g_display.pixel_yres,
		g_display.dpi_scale_x, g_display.dpi_scale_y,
		g_display.dpi_scale_real_x, g_display.dpi_scale_real_y,
		delta * 1000.0, 1.0 / delta,
		extra_debug);

	// On Android, also add joystick debug data.
	dc.DrawTextShadow(dc.GetTheme().uiFont, buffer, bounds.centerX(), bounds.y + 20.0f, 0xFFFFFFFF, FLAG_DYNAMIC_ASCII);
	dc.Flush();
}

void TouchTestScreen::OnRenderingBackend(UI::EventParams &e) {
	// Picking the one that's running comes here too.
	if (g_Config.iGPUBackend == (int)GetGPUBackend()) {
		return;
	}
	g_Config.Save("GameSettingsScreen::RenderingBackend");
	System_RestartApp("--start-screen=touchscreentest");
}

static const float kPi = 3.14159265f;

static uint32_t RGB8(int r, int g, int b) {
	return 0xFF000000 | (b << 16) | (g << 8) | r;
}

static uint32_t Gray8(int v) {
	return RGB8(v, v, v);
}

// Fully saturated, full value. HSV is piecewise linear between multiples of 60 degrees, so a wheel
// with vertices on those angles interpolates to what a texture would show.
static uint32_t HueColor(float degrees) {
	float h = fmodf(degrees, 360.0f) / 60.0f;
	int sector = (int)h;
	float f = h - sector;
	float r = 0.0f, g = 0.0f, b = 0.0f;
	switch (sector) {
	case 0: r = 1.0f; g = f; break;
	case 1: r = 1.0f - f; g = 1.0f; break;
	case 2: g = 1.0f; b = f; break;
	case 3: g = 1.0f - f; b = 1.0f; break;
	case 4: r = f; b = 1.0f; break;
	default: r = 1.0f; b = 1.0f - f; break;
	}
	return RGB8((int)(r * 255.0f + 0.5f), (int)(g * 255.0f + 0.5f), (int)(b * 255.0f + 0.5f));
}

class ColorTestView : public UI::View {
public:
	ColorTestView(UI::LayoutParams *layoutParams) : UI::View(layoutParams) {}
	void Draw(UIContext &dc) override;
	std::string DescribeText() const override { return std::string(T(I18NCat::DEVELOPER, "Color test")); }

private:
	struct Label {
		std::string text;
		float x;
		float y;
		uint32_t color;
	};

	static void HRamp(DrawBuffer *draw, float x, float y, float w, float h, uint32_t left, uint32_t right);
	static void Steps(DrawBuffer *draw, std::vector<Label> &labels, float x, float y, float w, float h, int first, int step, int count);
	static void Wheel(DrawBuffer *draw, float cx, float cy, float radius, uint32_t center);
	static void GammaCheck(DrawBuffer *draw, std::vector<Label> &labels, float x, float y, float w, float h);
};

void ColorTestView::HRamp(DrawBuffer *draw, float x, float y, float w, float h, uint32_t left, uint32_t right) {
	draw->V(x, y, left, 0.0f, 0.0f);
	draw->V(x + w, y, right, 1.0f, 0.0f);
	draw->V(x + w, y + h, right, 1.0f, 1.0f);
	draw->V(x, y, left, 0.0f, 0.0f);
	draw->V(x + w, y + h, right, 1.0f, 1.0f);
	draw->V(x, y + h, left, 0.0f, 1.0f);
}

void ColorTestView::Steps(DrawBuffer *draw, std::vector<Label> &labels, float x, float y, float w, float h, int first, int step, int count) {
	const float stepW = w / count;
	for (int i = 0; i < count; i++) {
		const int v = std::min(first + i * step, 255);
		draw->Rect(x + i * stepW, y, stepW, h, Gray8(v));
		labels.push_back({ StringFromFormat("%d", v), x + (i + 0.5f) * stepW, y + h * 0.5f, v < 128 ? 0xFFFFFFFF : 0xFF000000 });
	}
}

void ColorTestView::Wheel(DrawBuffer *draw, float cx, float cy, float radius, uint32_t center) {
	// A multiple of 6, so the 60 degree corners are vertices.
	const int segments = 360;
	for (int i = 0; i < segments; i++) {
		const float a1 = i * (360.0f / segments);
		const float a2 = (i + 1) * (360.0f / segments);
		const float r1 = a1 * kPi / 180.0f;
		const float r2 = a2 * kPi / 180.0f;
		draw->V(cx, cy, center, 0.0f, 0.0f);
		draw->V(cx + cosf(r1) * radius, cy - sinf(r1) * radius, HueColor(a1), 0.0f, 0.0f);
		draw->V(cx + cosf(r2) * radius, cy - sinf(r2) * radius, HueColor(a2), 0.0f, 0.0f);
	}
}

// Alternating black and white pixel rows average to 50% light. Blurred (by squinting, or resampling
// like a VR compositor's), they match 188 when averaged in linear light, 128 when averaged as encoded.
void ColorTestView::GammaCheck(DrawBuffer *draw, std::vector<Label> &labels, float x, float y, float w, float h) {
	// The height of a pixel in UI coordinates. Not pixel_in_dps_y, which is the inverse.
	const float px = (float)g_display.dp_yres / (float)g_display.pixel_yres;
	const int firstRow = (int)ceilf(y / px);
	const int lastRow = (int)floorf((y + h) / px);
	for (int row = firstRow; row < lastRow; row++) {
		draw->Rect(x, row * px, w, px, (row & 1) ? 0xFFFFFFFF : 0xFF000000);
	}
	const float patchW = w * 0.3f;
	const float patchH = h * 0.5f;
	const float patchY = y + (h - patchH) * 0.5f;
	const int values[2] = { 128, 188 };
	for (int i = 0; i < 2; i++) {
		const float patchX = x + w * (i == 0 ? 0.15f : 0.55f);
		draw->Rect(patchX, patchY, patchW, patchH, Gray8(values[i]));
		labels.push_back({ StringFromFormat("%d", values[i]), patchX + patchW * 0.5f, patchY + patchH * 0.5f, values[i] < 160 ? 0xFFFFFFFF : 0xFF000000 });
	}
}

void ColorTestView::Draw(UIContext &dc) {
	using namespace UI;
	const float margin = 8.0f;
	const float x = bounds_.x + margin;
	const float w = bounds_.w - margin * 2.0f;
	const float headerH = 30.0f;
	float y = bounds_.y + headerH;
	const float h = bounds_.y2() - y - margin;

	std::vector<Label> labels;
	DrawBuffer *draw = dc.Draw();
	dc.Flush();
	dc.BeginNoTex();
	draw->Rect(bounds_.x, bounds_.y, bounds_.w, bounds_.h, 0xFF000000);

	// Smooth ramps.
	const float rampH = h * 0.07f;
	const uint32_t rampColors[4] = { RGB8(255, 0, 0), RGB8(0, 255, 0), RGB8(0, 0, 255), RGB8(255, 255, 255) };
	for (uint32_t color : rampColors) {
		HRamp(draw, x, y, w, rampH, 0xFF000000, color);
		y += rampH + 2.0f;
	}
	y += margin;

	// Steps: the whole range, then the ends, where crushed blacks and clipped whites show.
	const float stepH = h * 0.075f;
	Steps(draw, labels, x, y, w, stepH, 0, 16, 17);
	y += stepH + 2.0f;
	Steps(draw, labels, x, y, w * 0.5f - 1.0f, stepH, 0, 2, 16);
	Steps(draw, labels, x + w * 0.5f + 1.0f, y, w * 0.5f - 1.0f, stepH, 225, 2, 16);
	y += stepH + margin;

	// Bars: white, the secondaries and primaries, black.
	const uint32_t bars[8] = { RGB8(255, 255, 255), RGB8(255, 255, 0), RGB8(0, 255, 255), RGB8(0, 255, 0), RGB8(255, 0, 255), RGB8(255, 0, 0), RGB8(0, 0, 255), RGB8(0, 0, 0) };
	const float barW = w / 8.0f;
	for (int i = 0; i < 8; i++) {
		draw->Rect(x + i * barW, y, barW, stepH, bars[i]);
	}
	y += stepH + margin;

	// The wheels (fading to white and to black in the middle), and the gamma check.
	const float bottomH = bounds_.y2() - margin - y;
	const float radius = std::max(0.0f, std::min(bottomH, w * 0.25f) * 0.5f - margin);
	Wheel(draw, x + radius, y + bottomH * 0.5f, radius, 0xFFFFFFFF);
	Wheel(draw, x + radius * 3.0f + margin * 2.0f, y + bottomH * 0.5f, radius, 0xFF000000);
	const float gammaX = x + radius * 4.0f + margin * 4.0f;
	const float captionH = 24.0f;
	GammaCheck(draw, labels, gammaX, y + captionH, x + w - gammaX, bottomH - captionH);
	dc.Flush();

	dc.Begin();
	const FontStyle &tinyFont = *GetTextStyle(dc, TextSize::Tiny);
	for (const Label &label : labels) {
		dc.DrawText(tinyFont, label.text, label.x, label.y, label.color, ALIGN_CENTER | FLAG_DYNAMIC_ASCII);
	}
	dc.DrawText(tinyFont, "Blurred, the lines match 188 if averaged in linear light, 128 if averaged as encoded", gammaX, y, 0xFFFFFFFF, ALIGN_TOPLEFT);
	const std::string header = StringFromFormat("%s%s, %dx%d pixels", dc.GetDrawContext()->GetInfoString(Draw::InfoField::APINAME).c_str(), IsVREnabled() ? ", VR" : "", g_display.pixel_xres, g_display.pixel_yres);
	dc.DrawText(*GetTextStyle(dc, TextSize::Small), header, bounds_.x + margin, bounds_.y + 4.0f, 0xFFFFFFFF, ALIGN_TOPLEFT);
	dc.Flush();
	dc.Begin();
}

void ColorTestScreen::CreateViews() {
	using namespace UI;
	auto di = GetI18NCategory(I18NCat::DIALOG);
	root_ = new LinearLayout(ORIENT_VERTICAL);
	root_->Add(new ColorTestView(new LinearLayoutParams(FILL_PARENT, FILL_PARENT, 1.0f)));

	ChoiceGroupList *groupList = root_->Add(new ChoiceGroupList());
	ChoiceGroup *group = groupList->Add(new ChoiceGroup());
	group->Add(new Button(di->T("Back"), ImageID("I_CHEVRON_LEFT")))->OnClick.Handle<UIScreen>(this, &UIScreen::OnBack);
}
