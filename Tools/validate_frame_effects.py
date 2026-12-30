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

# Shadow-map feasibility census: metadata only, no guest geometry copies.
require("GPU/Common/GEFrameScene.h", [
    "void CaptureDraw(bool throughMode, bool hardwareTransform, bool skinned, bool alphaTest, bool alphaBlend",
    "cpuClipped", "trianglePrimitive", "ShadowReplayCandidates()", "ShadowReplayRejectedSkinned()",
    "ShadowReplayRejectedClipped()", "ShadowReplayRejectedState()", "ShadowReplayRejectedPrimitive()",
    "HardwareTransformDraws()",
    "HardwareTransformCandidates()",
    "SoftwareTransformBatches()",
    "ThroughModeBatches()",
    "SkinnedDrawBatches()",
    "SubmittedVertices()",
    "A hardware-transform candidate is not yet a proven shadow caster",
])
require("GPU/Common/DrawEngineCommon.cpp", [
    '#include "GPU/Common/FrameEffects.h"',
    "g_Config.iGPUBackend == (int)GPUBackend::VULKAN",
    "g_Config.bFrameEffectsContactShadows && !FrameEffects::SafeModeActive()",
    "without copying guest geometry to the CPU",
])
require("GPU/Common/FrameEffects.cpp", [
    "FrameEffects scene census:",
    "hardwareTransformDraws=%u",
    "shadowReplayCandidates=%u",
    "shadowRejectSkinned=%u",
    "shadowRejectClipped=%u",
    "shadowRejectState=%u",
    "shadowRejectPrimitive=%u",
    "softwareTransformBatches=%u",
    "throughModeBatches=%u",
    "skinnedBatches=%u",
    "frameNumber < lastSceneStatsLogFrame_",
])

# Shadow-map feasibility census: metadata only, no guest geometry copies.
require("GPU/Common/GEFrameScene.h", [
    "void CaptureDraw(bool throughMode, bool hardwareTransformCandidate, bool skinned, int vertexCount)",
    "HardwareTransformCandidates()",
    "SoftwareTransformBatches()",
    "ThroughModeBatches()",
    "SkinnedDrawBatches()",
    "SubmittedVertices()",
    "A hardware-transform candidate is not yet a proven shadow caster",
])
require("GPU/Common/DrawEngineCommon.cpp", [
    "frameScene_.CaptureDraw(gstate.isModeThrough(), CanUseHardwareTransform(prim), dec_->skinInDecode, vertexCount)",
    "without copying guest geometry to the CPU",
])
require("GPU/Common/FrameEffects.cpp", [
    "FrameEffects scene census:",
    "hardwareTransformCandidates=%u",
    "softwareTransformBatches=%u",
    "throughModeBatches=%u",
    "skinnedBatches=%u",
    "lastSceneStatsLogFrame_",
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

# Persistent crash recovery is owned by FrameEffects, not the UI layer.
require("GPU/Common/FrameEffects.h", [
    "static bool SafeModeActive();",
    "static bool RecoverCrashGuard();",
    "static bool ClearSafeMode();",
    "static void UpdateCrashGuard(bool effectsActive);",
    "static void ClearCrashGuard();",
])
require("GPU/Common/FrameEffects.cpp", [
    "melhorias_em_execucao.marker",
    "melhorias_crash_detectado.txt",
    "melhorias_modo_seguro.marker",
    "FrameEffects::RecoverCrashGuard()",
    "FrameEffects::ClearSafeMode()",
    "FrameEffects::UpdateCrashGuard(bool effectsActive)",
    "FrameEffects::ClearCrashGuard()",
    "if (!IsFirstInstance())",
    "g_frameEffectsSafeMode.store(true)",
])
require("UI/NativeApp.cpp", [
    "FrameEffects::RecoverCrashGuard();",
    "FrameEffects::SafeModeActive()",
    "FrameEffects::ClearCrashGuard();",
])
require("GPU/Common/FramebufferManagerCommon.cpp", [
    "FrameEffects::SafeModeActive()",
    "static bool FrameEffectsRequested()",
    "FrameEffects::UpdateCrashGuard(frameEffectsSupported && FrameEffectsRequested());",
])
frame_manager_source = (ROOT / "GPU/Common/FramebufferManagerCommon.cpp").read_text(encoding="utf-8", errors="replace")
checks += 1
if frame_manager_source.count("FrameEffects::UpdateCrashGuard(frameEffectsSupported && FrameEffectsRequested());") != 2:
    errors.append("Crash guard: must update state at initialization and after per-game settings are applied in BeginFrame")
require("UI/Settings/GraphicsPage.cpp", [
    "FrameEffects::SafeModeActive()",
    "GraphicsEnhancementsSafeModeDescription",
    "Sair do modo seguro e reativar os efeitos experimentais",
])

if errors:
    print(f"FrameEffects integration validation FAILED ({len(errors)} issue(s), {checks} checks):")
    for error in errors:
        print(f"  - {error}")
    sys.exit(1)

print(f"FrameEffects integration validation passed: {checks} source, config, UI, pipeline and build-registration checks.")
print("Note: platform builds and runtime GPU shader compilation are separate required validations.")

# Vulkan draw census must use the final HW/SW decision made in Flush().
require("GPU/Vulkan/DrawEngineVulkan.cpp", [
    "frameScene_.CaptureDraw(gstate.isModeThrough(), true, dec_->skinInDecode, vertexCount)",
    "frameScene_.CaptureDraw(gstate.isModeThrough(), false, dec_->skinInDecode, vertexCount)",
])
