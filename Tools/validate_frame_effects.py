#!/usr/bin/env python3
"""Static integration guard for the optional GPU-resident frame effects.

This does not replace platform compilation or runtime shader validation. It catches
missing source registration and broken integration contracts before expensive builds.
"""
from pathlib import Path
import sys
import re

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

# Vulkan framebuffer creation must return a boolean on every control-flow path.
require("Common/GPU/Vulkan/VulkanFramebuffer.cpp", [
    "bool VKRFramebuffer::CreateImage(",
    "default:\n\t\tCrash();\n\t\treturn false;\n\t}",
    "if (res != VK_SUCCESS)",
    "if (sampleCount == VK_SAMPLE_COUNT_1_BIT || color)",
    "ici.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;",
    "ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT",
    "failed to create framebuffer render-target view",
    "failed to create framebuffer array texture view",
])

# Core implementation and shader/pipeline contract.
require("GPU/Common/FrameEffects.h", [
    "class FrameEffects", "Draw::Framebuffer *Process(", "targets_[3]",
    "lastProcessedFrame_", "historyValid_",
])
require("GPU/Common/FrameEffects.cpp", [
    '#include "Core/Util/PathUtil.h"',
    "BuildFrameEffectsPipeline", "BuildShadowDepthPipeline", "BuildShadowReceiverPipeline",
    "CreateShaderModule(ShaderStage::Vertex", "CreateShaderModule(ShaderStage::Fragment",
    "CreateGraphicsPipeline", "bool FrameEffects::RenderShadowMap(",
    "FrameEffectsShadowDepth", "FrameEffectsShadowReceivers",
    "BindFramebufferAsTexture(source, 0, Draw::Aspect::DEPTH_BIT, -1)",
    "BindFramebufferAsTexture(shadowMap_, 1, Draw::Aspect::COLOR_BIT, -1)",
    "gameDepth", "inverseCameraViewProj", "BuildShadowCasterGeometry", "batch.cameraGroup != (u32)selectedCameraGroup", "FrameEffectsShadowReceiversFromGameDepth",
    "shadowMaskTex", "occlusion * (1.0 / 9.0)",
    "shadowParams[3]", "shadowFilterRadius",
    "effectMode < 0.5", "effectMode > 0.5", "historyWeight",
    "EnsureShadowTargets(width, height, requestedMapSize)", "shadowMapSize_",
    "kFrameEffectsMaxTargetBytes",
    "EnsureTargets(width, height, requiredTargets)", "MultiSampleLevel() != 0",
    "sizeof(FrameEffectsVertex) == 16", "sizeof(FrameEffectsUniforms) == 32",
    "sizeof(ShadowDepthUniforms) == 64", "sizeof(ShadowReceiverUniforms) == 224",
    "char fragmentCode[16384]", "pipelineAttempted_", "samplerAttempted_", "targetAllocationFailed_",
    "void FrameEffects::Prepare", "shadowTargetFailedWidth_",
    "requiredTargets = 2",
    "shadowFallbackWidth_ == width && shadowFallbackHeight_ == height",
    "shadowFallbackWidth_ = width",
    "shadowFallbackWidth_ = shadowFallbackHeight_ = 0",
    "const uint64_t bytesPerPixel = 4ull * (uint64_t)targetCount",
    "const uint64_t maxPixels = kFrameEffectsMaxTargetBytes / bytesPerPixel",
    "const bool exceedsBudget = (uint64_t)width > maxPixels / (uint64_t)height",
    "ReleaseShadowTargets()", "DeviceLost()",
])
require("GPU/Common/FrameEffects.cpp", [
    "static bool BuildShadowMatrices(",
    "if (scene->ShadowGeometryOverflowed())",
    "scene.ShadowGeometryOverflowed() ||",
    "CameraGroupLimitExceeded()",
    "lightProjection[10] = -1.0f / (farPlane - nearPlane)",
    "virtualLight.geDirection[0] = std::cos(elevation) * std::sin(azimuth)",
    "virtualLight.geDirection[1] = std::sin(elevation)",
    "virtualLight.geDirection[2] = std::cos(elevation) * std::cos(azimuth)",
    "receiverUniforms.shadowParams[2] = std::clamp(g_Config.fFrameEffectsShadowDepthBias, 0.0001f, 0.02f)",
    "cameraNdcDepth = (sceneDepth - cameraParams.y) / cameraParams.x",
    "lightProjection[10] = -1.0f / (farPlane - nearPlane)",
    "gl_Position.z = gl_Position.z * 2.0 - gl_Position.w",
    "depthDesc.depthCompare = Comparison::LESS",
])

require("android/build.gradle.kts", [
    '"-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON"',
])
require("GPU/Common/DrawEngineCommon.h", [
    "virtual void BeginFrame();",
])
require("GPU/Common/GEFrameScene.h", [
    "#include <cstring>",
    "CaptureDepthConvention", "HasStableDepthConvention",
    "DepthReversed()", "DepthFar()", "DepthScale()",
    "CaptureViewport", "HasStableViewport",
    "CaptureShadowGeometry", "kMaxShadowGeometryBytes",
    "ShadowVertices()", "ShadowIndices()", "ShadowDraws()",
    "shadowGeometryOverflow_",
    "ShadowGeometryDraws()", "ShadowGeometryVertices()",
    "ShadowGeometryIndices()", "ShadowGeometryBytes()",
    "ShadowGeometryOverflowed()", "CameraGroupLimitExceeded()", "SelectedCameraGroup()", "cameraSnapshots_", "renderTargetColorAddress != renderTargetColorAddress", "renderTargetDepthAddress != renderTargetDepthAddress",
    "positionOffset > stride",
    "memcpy(position, decoded",
    "shadowGeometryOverflow_ = true", "if (shadowDraws_.size() >= kMaxShadowDraws)",
])

# The shadow-map replay begins with a deliberately conservative hardware-transform geometry capture.
require("GPU/Common/GEFrameScene.h", [
    "void CaptureDraw(bool throughMode, bool hardwareTransform, bool skinned, bool skinningResolved, bool materialEligible",
    "bool colorTest, bool clearMode, bool stencilTest, bool antiAlias",
    "HardwareTransformDraws()", "ShadowReplayCandidates()", "SubmittedElements()",
    "ShadowReplayRejectedSkinned()", "ShadowReplayRejectedClipped()",
    "ShadowReplayRejectedState()", "ShadowReplayRejectedPrimitive()", "ShadowReplayRejectedMaterial()",
    "clipSpecialState", "trianglePrimitive",
])
require("GPU/Common/DrawEngineCommon.cpp", [
    '#include "GPU/Common/FrameEffects.h"',
    "const bool supportedBackend = g_Config.iGPUBackend == (int)GPUBackend::VULKAN",
    "g_Config.iGPUBackend == (int)GPUBackend::OPENGL",
    "g_Config.bFrameEffectsContactShadows &&",
    "!g_Config.bSoftwareRendering && !g_Config.bSkipBufferEffects && g_Config.iMultiSampleLevel == 0",
    "bool DrawEngineCommon::IsShadowProjection3D() const",
    "bool DrawEngineCommon::CanReplayShadowGeometry() const",
    "IsProjection2DForShadowCapture(gstate.projMatrix)",
    "ClipInfoFlags::SoftClipCull | ClipInfoFlags::FlatZ",
    "ClipInfoFlags::CpuCull | ClipInfoFlags::CpuLit | ClipInfoFlags::MinMaxZCheck",
    "frameScene_.CaptureViewport(",
    "gstate.viewMatrix",
    "GetRenderProjMatrix(renderProjection)",
])
require("GPU/Vulkan/DrawEngineVulkan.cpp", [
    "const bool hasSkinning = dec_->skinInDecode || (lastVType_ & GE_VTYPE_WEIGHT_MASK) != 0;",
    "const bool captureShadowCandidate = frameScene_.CapturesLights()",
    "const bool skinningResolved = !hasSkinning || dec_->skinInDecode",
    "const bool replayMaterialEligible = !gstate.isAlphaTestEnabled()",
    "IsShadowProjection3D() && !gstate.isModeClear()",
    "CanReplayShadowGeometry()",
    "const bool forceIndexed = draw_->GetDeviceCaps().verySlowShaderCompiler || captureShadowCandidate",
    "DecodeIndsAndGetData(&prim, &vertexCount, &maxIndex, &useElements, forceIndexed)",
    "frameScene_.CaptureShadowGeometry(decoded_, (u32)cpuClip.numVerts",
    "frameScene_.CaptureDraw(gstate.isModeThrough(), true, hasSkinning,",
    "frameScene_.CaptureDraw(gstate.isModeThrough(), false, hasSkinning,",
    "gstate.isAlphaTestEnabled()", "gstate.isAlphaBlendEnabled()", "gstate.isColorTestEnabled()",
    "gstate.isStencilTestEnabled()", "gstate.isAntiAliasEnabled()", "GE_VTYPE_WEIGHT_MASK",
    "clipInfoFlags_ != ClipInfoFlags::Empty", "result.drawIndexCount > 0",
])
require("GPU/GLES/DrawEngineGLES.cpp", [
    "const bool captureShadowCandidate = frameScene_.CapturesLights()",
    "const bool skinningResolved = !hasSkinning || dec_->skinInDecode",
    "const bool replayMaterialEligible = !gstate.isAlphaTestEnabled()",
    "IsShadowProjection3D() && !gstate.isModeClear()",
    "const bool forceIndexed = captureShadowCandidate",
    "DecodeIndsAndGetData(&prim, &vertexCount, &maxIndex, &useElements, forceIndexed)",
    "frameScene_.CaptureShadowGeometry(decoded_, (u32)cpuClip.numVerts",
])

require("GPU/Common/FrameEffects.cpp", [
    "FrameEffects scene census:", "hardwareTransformDraws=%u",
    "shadowReplayCandidates=%u", "shadowGeometryDraws=%u",
    "shadowGeometryVertices=%u", "shadowGeometryIndices=%u",
    "shadowGeometryBytes=%u", "geometryOverflow=%d", "capturedGeometry=%d",
    "viewportStable=%d", "shadowRejectSkinned=%u",
    "shadowRejectClipped=%u", "shadowRejectState=%u", "shadowRejectPrimitive=%u shadowRejectMaterial=%u",
    "softwareTransformBatches=%u", "throughModeBatches=%u",
    "viewProjStable=%d", "viewProjInvertible=%d", "directionalLight3D=%d", "shadowPreflightReady=%d", "elements=%u", "frameNumber < lastSceneStatsLogFrame_",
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
    'ConfigSetting("FrameEffectsShadowAzimuth", SETTING(g_Config, fFrameEffectsShadowAzimuth), 45.0f, CfgFlag::PER_GAME | CfgFlag::REPORT)',
    'ConfigSetting("FrameEffectsShadowElevation", SETTING(g_Config, fFrameEffectsShadowElevation), 55.0f, CfgFlag::PER_GAME | CfgFlag::REPORT)',
    '"FrameEffectsContactShadows"', '"FrameEffectsTemporalAA"',
    '"FrameEffectsMotionBlur"', "CfgFlag::PER_GAME",
])
require("UI/Settings/GraphicsPage.cpp", [
    "bFrameEffectsContactShadows", "bFrameEffectsTemporalAA",
    "bFrameEffectsMotionBlur",
    "Para visualizar os efeitos experimentais, selecione Vulkan ou OpenGL ES 3.0+ compatível",
    "Backend gráfico compatível ativo. Ative pelo menos um efeito abaixo",
])

# Experimental effects are gated to Vulkan or compatible OpenGL ES 3.0 in both UI and render paths.
require("UI/Settings/GraphicsPage.cpp", [
    "FrameEffectsBackendAvailable(SettingsPageHost *host)",
    "FrameEffectsContactShadowsAvailable(SettingsPageHost *host)",
    "caps.textureDepthSupported && caps.fragmentShaderFullPrecisionFloat",
    "language.shaderLanguage == GLSL_VULKAN",
    "language.shaderLanguage == GLSL_3xx && language.gles && language.glslES30",
    "Gera sombras 3D com uma luz virtual própria.",
    "Mapas de sombra",
    "return caps.textureDepthSupported && caps.fragmentShaderFullPrecisionFloat",
    # The checkbox remains activatable while off; dependent sliders require the
    # per-game toggle plus the stricter depth-texture/fragment-precision capability gate.
    "!FrameEffects::SafeModeActive() && FrameEffectsContactShadowsAvailable(host)",
    "!FrameEffects::SafeModeActive() && g_Config.bFrameEffectsContactShadows && FrameEffectsContactShadowsAvailable(host)",
    "!FrameEffects::SafeModeActive() && FrameEffectsBackendAvailable(host)",
    "!FrameEffects::SafeModeActive() && g_Config.bFrameEffectsContactShadows",
])
require("Common/GPU/thin3d.h", [
    "const ShaderLanguageDesc &GetShaderLanguageDesc() const",
])
require("Common/GPU/OpenGL/GLQueueRunner.cpp", [
    "(gl_extensions.OES_packed_depth_stencil || gl_extensions.GLES3) && (gl_extensions.OES_depth_texture || gl_extensions.GLES3)",
    "GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8",
])
require("Common/GPU/OpenGL/thin3d_gl.cpp", [
    "caps_.textureDepthSupported = gl_extensions.GLES3 ||",
    "(gl_extensions.OES_packed_depth_stencil && gl_extensions.OES_depth_texture)",
])
require("Common/GPU/Vulkan/VulkanFramebuffer.cpp", [
    "if (sampleCount == VK_SAMPLE_COUNT_1_BIT || color)",
    "ici.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;",
    "ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT",
])
require("Common/GPU/Vulkan/VulkanRenderManager.cpp", [
    "steps_[i]->render.finalDepthStencilLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL",
    "VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL",
])


require("GPU/Common/FramebufferManagerCommon.cpp", [
    "static bool FrameEffectsBackendSupported(const Draw::DrawContext *draw)",
    "language.shaderLanguage == GLSL_VULKAN",
    "language.shaderLanguage == GLSL_3xx && language.gles && language.glslES30",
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

# The standard Graphics page must retain native PPSSPP controls alongside the fork tab.
require("UI/Settings/GraphicsPage.cpp", [
    "g_Config.iInternalResolution",
    "g_Config.bReplaceTextures",
    "g_Config.bStereoRendering",
    "g_Config.sStereoToMonoShader",
    "BuildStereoPage",
    "multiViewSupported",
])

# Keep native PPSSPP options out of the fork-specific Improvements page.
ui = (ROOT / "UI/Settings/GraphicsPage.cpp").read_text(encoding="utf-8", errors="replace")
start = ui.find("void BuildEnhancementsSettings(SettingsPage *page)")
end = ui.find("void BuildGraphicsSettings(SettingsPage *page)", start)
checks += 1
if start < 0 or end < 0:
    errors.append("Improvements page: function boundary is missing")
else:
    improvements_page = ui[start:end]
    for native_setting in ("iInternalResolution", "bReplaceTextures", "iTexFiltering", "iAnisotropyLevel", "iTexScalingLevel", "bTexDeposterize", "bStereoRendering", "sStereoToMonoShader"):
        checks += 1
        if native_setting in improvements_page:
            errors.append(f"Improvements page: native PPSSPP setting {native_setting!r} leaked into the fork page")

# Never present an unimplemented render-distance multiplier as a working graphics feature.
require("UI/Settings/GraphicsPage.cpp", ['page->Header("Mapas de sombra")'])
config_source = (ROOT / "Core/Config.cpp").read_text(encoding="utf-8", errors="replace")
gpu_state_source = (ROOT / "GPU/GPUState.cpp").read_text(encoding="utf-8", errors="replace")
checks += 1
if "fRenderDistance" in ui or "RenderDistance" in config_source or "fRenderDistance" in gpu_state_source or "fRenderDistance" in (ROOT / "UI/NativeApp.cpp").read_text(encoding="utf-8", errors="replace"):
    errors.append("Graphics projection: unwired render-distance setting must not be referenced by UI, config, or GPU state")

# A diagnostic TXT must be generated in the emulator's dump folder, and pipeline failures must be logged.
require("UI/NativeApp.cpp", [
    "GraphicsEnhancementsDiagnosticPath", "melhorias_diagnostico.txt",
    "WriteGraphicsEnhancementsDiagnosticReport()", "GetSysDirectory(DIRECTORY_DUMP)",
])

# Persistent crash recovery is owned by FrameEffects, not the UI layer.
require("GPU/Common/FrameEffects.h", [
    "static bool SafeModeActive();",
    "static bool SafeModeCanBeCleared();",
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
    "#include <mutex>",
    "static std::mutex g_frameEffectsCrashGuardMutex",
    "std::lock_guard<std::mutex> lock(g_frameEffectsCrashGuardMutex)",
    "FrameEffects::ClearSafeMode()",
    "const Path crashMarkerPath = FrameEffectsCrashGuardPath()",
    "Could not clear the previous graphics crash marker; safe mode remains active",
    "g_frameEffectsSafeModePersisted.store(restored)",
    "FrameEffects::UpdateCrashGuard(bool effectsActive)",
    "FrameEffects::ClearCrashGuard()",
    "if (!IsFirstInstance())",
    "g_frameEffectsSafeMode.store(true)",
    "return !IsFirstInstance() || g_frameEffectsSafeMode.load();",
    "bool FrameEffects::SafeModeCanBeCleared()",
    "g_frameEffectsSafeModePersisted",
    "bool safeModePersisted = File::Exists(safeModePath)",
    "keeping the crash marker for the next launch",
    "if (SafeModeActive() && !g_frameEffectsSafeModePersisted.load())",
    "g_frameEffectsCrashGuardRequest.store(updated ? requested : -1)",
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
    "FrameEffects::SafeModeCanBeCleared()",
    "GraphicsEnhancementsSafeModeDescription",
    "GraphicsEnhancementsSecondaryInstanceDescription",
    "FrameEffects::SafeModeCanBeCleared()",
    "Sair do modo seguro e reativar os efeitos experimentais",
])


# Camera/light capture and the bounded GE geometry snapshot feed the actual directional light-space passes.
# The capture must use the exact native GE matrix dimensions and projection accessor.
require("GPU/GPUState.h", [
    "float viewMatrix[12];",
    "const float *GetRenderProjMatrix(float temp[16]);",
])
require("GPU/Common/DrawEngineCommon.cpp", [
    "float renderProjection[16];",
    "gstate.getFrameBufRawAddress(), gstate.getDepthBufRawAddress()",
])
draw_engine_source = (ROOT / "GPU/Common/DrawEngineCommon.cpp").read_text(encoding="utf-8", errors="replace")
checks += 1
if "GetRenderViewMatrix" in draw_engine_source:
    errors.append("Frame scene capture: removed GetRenderViewMatrix API must not be referenced")

require("GPU/Common/GEFrameScene.h", [
    "void CaptureViewProjection(const float *view, const float *projection, u32 renderTargetColorAddress",
    "const float viewDet", "const float projDet",
    "HasStableViewProjection()", "HasInvertibleViewProjection()",
    "HasDirectional3DLight()", "ShadowReplayPreflightReady()",
    "HasStableDepthConvention()",
])
require("GPU/Common/DrawEngineCommon.cpp", [
    "frameScene_.CaptureViewProjection(gstate.viewMatrix, GetRenderProjMatrix(renderProjection),",
    "gstate.getFrameBufRawAddress(), gstate.getDepthBufRawAddress()",
    "light.geDirection[0] = x", "light.geDirection[1] = y", "light.geDirection[2] = z",
    "light.viewDirection[0]", "light.viewDirection[1]", "light.viewDirection[2]",
])
require("GPU/Common/FrameEffects.cpp", [
    "viewProjInvertible=%d", "directionalLight3D=%d",
    "shadowPreflightReady=%d", "scene->HasInvertibleViewProjection() ? 1 : 0",
    "scene->HasDirectional3DLight() ? 1 : 0",
    "scene->ShadowReplayPreflightReady() ? 1 : 0",
])


# Census calls must follow the Vulkan command enqueue, never count failed pipeline attempts.
vulkan_source = (ROOT / "GPU/Vulkan/DrawEngineVulkan.cpp").read_text(encoding="utf-8", errors="replace")
hw_capture = vulkan_source.find("frameScene_.CaptureDraw(gstate.isModeThrough(), true, hasSkinning,")
hw_draw_indexed = vulkan_source.find("renderManager->DrawIndexed(")
hw_draw = vulkan_source.find("renderManager->Draw(")
checks += 1
if min(hw_capture, hw_draw_indexed, hw_draw) < 0 or hw_capture < max(hw_draw_indexed, hw_draw):
    errors.append("Vulkan census: HW draw must be counted only after the actual Draw/DrawIndexed enqueue")

sw_branch = vulkan_source.find("if (action == SW_DRAW_INDEXED)")
sw_draw = vulkan_source.find("renderManager->DrawIndexed(", sw_branch) if sw_branch >= 0 else -1
sw_capture = vulkan_source.find("frameScene_.CaptureDraw(gstate.isModeThrough(), false, hasSkinning,", sw_branch) if sw_branch >= 0 else -1
checks += 1
if min(sw_branch, sw_draw, sw_capture) < 0 or sw_capture < sw_draw:
    errors.append("Vulkan census: SW draw must be counted only after the transformed DrawIndexed enqueue")


# Verify that every visible activation key is persisted and reaches the renderer.
require("Core/Config.h", [
    "bool bFrameEffectsContactShadows = false;",
    "bool bFrameEffectsTemporalAA = false;",
    "bool bFrameEffectsMotionBlur = false;",
    "float fFrameEffectsShadowStrength = 0.35f;",
    "float fFrameEffectsShadowDistance = 2.5f;",
    "float fFrameEffectsShadowAzimuth = 45.0f;",
    "float fFrameEffectsShadowElevation = 55.0f;",
    "float fFrameEffectsShadowRange = 1.0f;",
])
require("Core/Config.cpp", [
    'ConfigSetting("FrameEffectsContactShadows", SETTING(g_Config, bFrameEffectsContactShadows), false, CfgFlag::PER_GAME | CfgFlag::REPORT)',
    'ConfigSetting("FrameEffectsTemporalAA", SETTING(g_Config, bFrameEffectsTemporalAA), false, CfgFlag::PER_GAME | CfgFlag::REPORT)',
    'ConfigSetting("FrameEffectsMotionBlur", SETTING(g_Config, bFrameEffectsMotionBlur), false, CfgFlag::PER_GAME | CfgFlag::REPORT)',
    'ConfigSetting("FrameEffectsShadowStrength", SETTING(g_Config, fFrameEffectsShadowStrength),',
    'ConfigSetting("FrameEffectsShadowDistance", SETTING(g_Config, fFrameEffectsShadowDistance),',
    'ConfigSetting("FrameEffectsShadowAzimuth", SETTING(g_Config, fFrameEffectsShadowAzimuth),',
    'ConfigSetting("FrameEffectsShadowElevation", SETTING(g_Config, fFrameEffectsShadowElevation),',
    'ConfigSetting("FrameEffectsShadowRange", SETTING(g_Config, fFrameEffectsShadowRange),',
])
require("UI/GameSettingsScreen.cpp", [
    '"GameSettingsEnhancements", "Melhorias"',
    "&BuildEnhancementsSettings",
])
require("UI/Settings/GraphicsPage.cpp", [
    "void BuildEnhancementsSettings(SettingsPage *page)",
    "page->Setting(&g_Config.bFrameEffectsContactShadows)",
    "page->Setting(&g_Config.bFrameEffectsTemporalAA)",
    "page->Setting(&g_Config.bFrameEffectsMotionBlur)",
    "page->Setting(&g_Config.fFrameEffectsShadowStrength)",
    "page->Setting(&g_Config.fFrameEffectsShadowDistance)",
    "page->Setting(&g_Config.fFrameEffectsShadowAzimuth)",
    "page->Setting(&g_Config.fFrameEffectsShadowElevation)",
    "page->Setting(&g_Config.fFrameEffectsShadowRange)",
    "FrameEffectsContactShadowsAvailable(host)",
    "FrameEffectsBackendAvailable(host)",
])
require("GPU/Common/FramebufferManagerCommon.cpp", [
    "return g_Config.bFrameEffectsContactShadows || g_Config.bFrameEffectsTemporalAA || g_Config.bFrameEffectsMotionBlur;",
    "frameEffects_.Process(vfb->fbo,",
    "frameEffectsSupported && g_Config.bFrameEffectsContactShadows",
    "frameEffectsSupported && g_Config.bFrameEffectsTemporalAA",
    "frameEffectsSupported && g_Config.bFrameEffectsMotionBlur",
])
require("GPU/Common/DrawEngineCommon.cpp", [
    "supportedBackend && g_Config.bFrameEffectsContactShadows",
    "frameScene_.BeginFrame(captureScene, captureScene);",
])

# Every experimental UI control must be disabled while safe mode is active.
enhancements_ui = (ROOT / "UI/Settings/GraphicsPage.cpp").read_text(encoding="utf-8", errors="replace")
enhancements_start = enhancements_ui.find("void BuildEnhancementsSettings(SettingsPage *page)")
enhancements_end = enhancements_ui.find("void BuildGraphicsSettings(SettingsPage *page)", enhancements_start)
checks += 1
if enhancements_start < 0 or enhancements_end < 0:
    errors.append("Improvements page: safe-mode gating boundary is missing")
else:
    enhancements_block = enhancements_ui[enhancements_start:enhancements_end]
    if enhancements_block.count("!FrameEffects::SafeModeActive()") != 8:
        errors.append("Improvements page: all eight experimental effect controls must be disabled in safe mode")



# Temporal history must invalidate on frame counter rollback, not framebuffer pointer swaps.
require("GPU/Common/FrameEffects.cpp", [
    "frameNumber < lastProcessedFrame_",
    "historyValid_ = false",
    "lastProcessedFrame_ = -1",
    "const bool duplicateFrame = historyValid_ && lastProcessedFrame_ == frameNumber",
])
require("GPU/Common/FrameEffects.h", [
    "int lastProcessedFrame_ = -1;",
])


# Keep the scene-census printf format and its variadic arguments in lockstep.
effects_source = (ROOT / "GPU/Common/FrameEffects.cpp").read_text(encoding="utf-8", errors="replace")
census_prefix = 'INFO_LOG(Log::G3D, "FrameEffects scene census: '
census_start = effects_source.find(census_prefix)
format_end = effects_source.find('",', census_start + len(census_prefix)) if census_start >= 0 else -1
call_end = effects_source.find(");", format_end) if format_end >= 0 else -1
checks += 1
if min(census_start, format_end, call_end) < 0:
    errors.append("Scene census log: INFO_LOG call or format string is missing")
else:
    census_format = effects_source[census_start + len(census_prefix):format_end]
    format_count = len(re.findall(r"%(?:0?\d+)?[diuXxf]", census_format))
    argument_text = effects_source[format_end + 2:call_end]
    depth = 0
    commas = 0
    in_string = False
    escaped = False
    for char in argument_text:
        if in_string:
            if escaped:
                escaped = False
            elif char == "\\":
                escaped = True
            elif char == '"':
                in_string = False
        elif char == '"':
            in_string = True
        elif char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
        elif char == "," and depth == 0:
            commas += 1
    argument_count = commas + 1 if argument_text.strip() else 0
    if format_count != argument_count:
        errors.append(f"Scene census log: {format_count} format specifier(s) but {argument_count} argument(s)")

require("GPU/Common/FrameEffects.cpp", [
    "!scene.HasStableRenderTarget()",
    "scene->HasStableRenderTarget()",
])

if errors:
    print(f"FrameEffects integration validation FAILED ({len(errors)} issue(s), {checks} checks):")
    for error in errors:
        print(f"  - {error}")
    sys.exit(1)

print(f"FrameEffects integration validation passed: {checks} source, config, UI, pipeline and build-registration checks.")
print("Note: platform builds and runtime GPU shader compilation are separate required validations.")

