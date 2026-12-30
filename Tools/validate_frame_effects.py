#!/usr/bin/env python3
"""Static integration guard for the optional GPU-resident frame effects.

This does not replace platform compilation or runtime shader validation. It catches
missing source registration and broken integration contracts before expensive builds.
"""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
errors = []
checks = 0

def require(path, needles, label=None):
    global checks
    path = ROOT / path
    label = label or str(path)
    if not path.is_file():
        errors.append(f"{label}: file is missing")
        return
    data = path.read_text(encoding="utf-8", errors="replace")
    for needle in needles:
        checks += 1
        if needle not in data:
            errors.append(f"{label}: missing {needle!r}")

# Core implementation and shader/pipeline contract.
require("GPU/Common/FrameEffects.h", [
    "class FrameEffects", "Draw::Framebuffer *Process(", "targets_[3]",
    "lastProcessedFrame_", "historyValid_",
])
require("GPU/Common/FrameEffects.cpp", [
    "BuildFrameEffectsPipeline", "CreateShaderModule(ShaderStage::Vertex",
    "CreateShaderModule(ShaderStage::Fragment", "CreateGraphicsPipeline",
    "effectMode < 0.5", "effectMode > 0.5", "historyWeight",
    "EnsureTargets(width, height, requiredTargets)", "MultiSampleLevel() != 0",
    "sizeof(FrameEffectsVertex) == 16", "sizeof(FrameEffectsUniforms) == 64", "char fragmentCode[16384]", "pipelineAttempted_", "samplerAttempted_", "targetAllocationFailed_", "void FrameEffects::Prepare",
])
require("android/build.gradle.kts", [
    '"-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON"',
])
require("GPU/Common/DrawEngineCommon.h", [
    "virtual void BeginFrame();",
])
require("GPU/Common/GEFrameScene.h", [
    "CaptureDepthConvention", "HasStableDepthConvention",
    "DepthReversed()", "DepthFar()", "DepthScale()",
])
require("GPU/Common/FramebufferManagerCommon.cpp", [
    "frameEffects_.Process(", "gpuStats.totals.numFlips",
    "presentation_->RunPostshaderPasses(config, flags",
])
require("GPU/Common/FramebufferManagerCommon.h", ["ResetFrameEffectsHistory"])
require("GPU/GPUCommon.cpp", ["ResetFrameEffectsHistory()"])

# Configuration remains per-game and opt-in; UI exposes all three controls.
require("Core/Config.h", [
    "bool bFrameEffectsContactShadows = false;",
    "bool bFrameEffectsTemporalAA = false;",
    "bool bFrameEffectsMotionBlur = false;",
])
require("Core/Config.cpp", [
    '"FrameEffectsContactShadows"', '"FrameEffectsTemporalAA"',
    '"FrameEffectsMotionBlur"', "CfgFlag::PER_GAME",
])
require("UI/Settings/GraphicsPage.cpp", [
    "bFrameEffectsContactShadows", "bFrameEffectsTemporalAA",
    "bFrameEffectsMotionBlur",
])

# Experimental effects are intentionally gated to Vulkan in both UI and render paths.
require("UI/Settings/GraphicsPage.cpp", [
    "FrameEffectsVulkanBackendAvailable(SettingsPageHost *host)",
    "currentDraw->GetShaderLanguageDesc().shaderLanguage == GLSL_VULKAN",
    "Disponível somente no Vulkan.",
    "g_Config.bFrameEffectsContactShadows && FrameEffectsVulkanBackendAvailable(host)",
])
require("GPU/Common/FramebufferManagerCommon.cpp", [
    "static bool FrameEffectsBackendSupported(const Draw::DrawContext *draw)",
    "draw->GetShaderLanguageDesc().shaderLanguage == GLSL_VULKAN",
    "frameEffectsSupported && g_Config.bFrameEffectsContactShadows",
    "frameEffectsSupported && g_Config.bFrameEffectsTemporalAA",
    "frameEffectsSupported && g_Config.bFrameEffectsMotionBlur",
])

# Every maintained native build system must compile the new translation unit.
registrations = {
    "GPU/CMakeLists.txt": ["Common/FrameEffects.cpp", "Common/FrameEffects.h"],
    "android/jni/Android.mk": ["GPU/Common/FrameEffects.cpp"],
    "libretro/Makefile.common": ["FrameEffects.cpp"],
    "GPU/GPU.vcxproj": ["Common\\FrameEffects.cpp", "Common\\FrameEffects.h"],
    "GPU/GPU.vcxproj.filters": ["Common\\FrameEffects.cpp", "Common\\FrameEffects.h"],
    "UWP/GPU_UWP/GPU_UWP.vcxproj": ["FrameEffects.cpp", "FrameEffects.h"],
    "UWP/GPU_UWP/GPU_UWP.vcxproj.filters": ["FrameEffects.cpp", "FrameEffects.h"],
}
for path, needles in registrations.items():
    require(path, needles, f"build registration {path}")

# The fork's controls must live in a dedicated top-level tab, not as a link inside Graphics.
require("UI/GameSettingsScreen.cpp", [
    '"GameSettingsEnhancements", "Melhorias"', "&BuildEnhancementsSettings",
])
require("UI/Settings/MainSettingsPages.h", ["void BuildEnhancementsSettings(SettingsPage *page);"])

# Keep native PPSSPP options out of the fork-specific Improvements page.
ui = (ROOT / "UI/Settings/GraphicsPage.cpp").read_text(encoding="utf-8", errors="replace")
start = ui.find("void BuildEnhancementsSettings(SettingsPage *page)")
end = ui.find("void BuildGraphicsSettings(SettingsPage *page)", start)
checks += 1
if start < 0 or end < 0:
    errors.append("Improvements page: function boundary is missing")
else:
    improvements_page = ui[start:end]
    for native_setting in ("iInternalResolution", "bReplaceTextures", "iTexFiltering", "iAnisotropyLevel", "iTexScalingLevel", "bTexDeposterize"):
        checks += 1
        if native_setting in improvements_page:
            errors.append(f"Improvements page: native PPSSPP setting {native_setting!r} leaked into the fork page")

# A diagnostic TXT must be generated in the emulator's dump folder, and pipeline failures must be logged.
require("UI/NativeApp.cpp", [
    "GraphicsEnhancementsDiagnosticPath", "melhorias_diagnostico.txt",
    "WriteGraphicsEnhancementsDiagnosticReport()", "GetSysDirectory(DIRECTORY_DUMP)",
])

# Crash recovery is session-scoped and follows the renderer's actual per-game settings.
require("Common/System/NativeApp.h", [
    "NativeGraphicsEnhancementsSafeModeActive()",
    "NativeUpdateGraphicsEnhancementsCrashGuard(bool effectsActive)",
    "NativeClearGraphicsEnhancementsCrashGuard()",
])
require("UI/NativeApp.cpp", [
    "melhorias_em_execucao.marker",
    "melhorias_crash_detectado.txt",
    "RecoverGraphicsEnhancementsCrashGuard()",
    "NativeGraphicsEnhancementsSafeModeActive()",
    "NativeClearGraphicsEnhancementsCrashGuard();",
    "Modo seguro de Melhorias:",
])
require("GPU/Common/FramebufferManagerCommon.cpp", [
    '#include "Common/System/NativeApp.h"',
    "!NativeGraphicsEnhancementsSafeModeActive()",
    "static bool FrameEffectsRequested()",
    "NativeUpdateGraphicsEnhancementsCrashGuard(frameEffectsSupported && FrameEffectsRequested());",
])
frame_manager_source = (ROOT / "GPU/Common/FramebufferManagerCommon.cpp").read_text(encoding="utf-8", errors="replace")
checks += 1
if frame_manager_source.count("NativeUpdateGraphicsEnhancementsCrashGuard(frameEffectsSupported && FrameEffectsRequested());") != 2:
    errors.append("Crash guard: must update state at initialization and after per-game settings are applied in BeginFrame")
require("UI/Settings/GraphicsPage.cpp", [
    "NativeGraphicsEnhancementsSafeModeActive()",
    "GraphicsEnhancementsSafeModeDescription",
    "Feche o PPSSPP normalmente e abra novamente",
])
require("GPU/Common/FrameEffects.cpp", [
    "FrameEffects: failed to create vertex shader module",
    "FrameEffects: failed to create fragment shader module",
    "FrameEffects: graphics pipeline creation failed",
    "FrameEffects: framebuffer allocation failed",
])

# Vulkan-specific safety requirements from the graphics-enhancements review.
require("GPU/Common/FrameEffects.cpp", [
    "BeginVSMain(g_frameEffectsInputs, g_frameEffectsUniformDefs, g_frameEffectsVaryings)",
    "float texelGuard = texelSize.x > 0.0 ? 1.0 : 0.0;",
    "kFrameEffectsMaxTargetBytes = 16ull * 1024ull * 1024ull",
    "estimatedBytes > kFrameEffectsMaxTargetBytes",
    "estimatedBytes, (unsigned long long)kFrameEffectsMaxTargetBytes",
    "Draw::Aspect::COLOR_BIT, -1",
    "depthInput ? Draw::Aspect::DEPTH_BIT : Draw::Aspect::COLOR_BIT, -1",
])

frame_effects_source = (ROOT / "GPU/Common/FrameEffects.cpp").read_text(encoding="utf-8", errors="replace")
checks += 1
if frame_effects_source.count("draw_->BindFramebufferAsTexture(") != 3 or frame_effects_source.count("-1);") != 3:
    errors.append("Vulkan texture bindings: all three ARRAY_ON_VULKAN samplers must use the all-layers view")
require("Common/GPU/Vulkan/VulkanFramebuffer.h", [
    "bool IsValid() const { return valid_; }",
    "static bool CreateImage(",
])
require("Common/GPU/Vulkan/VulkanFramebuffer.cpp", [
    "if (!CreateImage(vulkan_, barriers, color",
    "if (res != VK_SUCCESS)",
    "failed to allocate framebuffer image",
    "failed to create framebuffer array texture view",
    "valid_ = true;",
])
require("Common/GPU/Vulkan/thin3d_vulkan.cpp", [
    "if (!vkrfb->IsValid())",
    "framebuffer creation failed",
    "return nullptr;",
])
require("UI/NativeApp.cpp", [
    "melhorias_diagnostico_anterior.txt",
    "File::Move(reportPath, previousPath)",
    "File::Copy(reportPath, previousPath)",
])

if errors:
    print(f"FrameEffects integration validation FAILED ({len(errors)} issue(s), {checks} checks):")
    for error in errors:
        print(f"  - {error}")
    sys.exit(1)

print(f"FrameEffects integration validation passed: {checks} source, config, UI, pipeline and build-registration checks.")
print("Note: platform builds and runtime GPU shader compilation are separate required validations.")
