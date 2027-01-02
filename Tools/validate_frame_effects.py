#!/usr/bin/env python3
"""Static integration guard for PPSSPP's optional real shadow-map pipeline.

This catches broken source/API/UI/build wiring before a native build. It does not
replace compilation, GPU shader compilation, or testing on physical devices.
"""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
errors = []
checks = 0

def require(path, needles):
    global checks
    file_path = ROOT / path
    if not file_path.is_file():
        errors.append(f"{path}: file is missing")
        return ""
    data = file_path.read_text(encoding="utf-8", errors="replace")
    for needle in needles:
        checks += 1
        if needle not in data:
            errors.append(f"{path}: missing {needle!r}")
    return data

def require_count(path, needle, minimum):
    global checks
    file_path = ROOT / path
    if not file_path.is_file():
        errors.append(f"{path}: file is missing")
        return
    data = file_path.read_text(encoding="utf-8", errors="replace")
    checks += 1
    count = data.count(needle)
    if count < minimum:
        errors.append(f"{path}: expected at least {minimum} occurrences of {needle!r}, found {count}")

# A framebuffer may own depth without exposing it to shaders. The capability must be explicit.
require("Common/GPU/thin3d.h", [
    "bool HasDepthStencil() const { return hasDepthStencil_; }",
    "bool CanSampleDepth() const { return canSampleDepth_; }",
    "bool canSampleDepth_ = false;",
])
require("Common/GPU/OpenGL/thin3d_gl.cpp", [
    "OpenGLFramebuffer(GLRenderManager *render, GLRFramebuffer *framebuffer, bool canSampleDepth)",
    "canSampleDepth_ = canSampleDepth && hasDepthStencil_;",
    "desc.z_stencil && GetDeviceCaps().textureDepthSupported",
    "new OpenGLFramebuffer(&renderManager_, framebuffer, canSampleDepth)",
])
require("Common/GPU/OpenGL/GLQueueRunner.cpp", [
    "(gl_extensions.OES_packed_depth_stencil || gl_extensions.GLES3) && (gl_extensions.OES_depth_texture || gl_extensions.GLES3)",
    "initFBOTexture(fbo->z_stencil_texture, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, false)",
    "glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, fbo->z_stencil_texture.texture, 0)",
])
require("Common/GPU/Vulkan/thin3d_vulkan.cpp", [
    "canSampleDepth_ = fb->HasDepth() && multiSampleLevel == 0;",
])
require("Common/GPU/Vulkan/VulkanFramebuffer.cpp", [
    "if (sampleCount == VK_SAMPLE_COUNT_1_BIT || color)",
    "ici.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;",
    "ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT",
])

# Real 3D shadow pass: capture real PSP geometry, render a light-space depth map,
# reconstruct visible receivers from the game's depth, then composite the shadow mask.
require("GPU/Common/DrawEngineCommon.cpp", [
    "void DrawEngineCommon::CaptureShadowDraw(",
    "frameScene_.CaptureShadowGeometry(decoded, decodedVertexCount, fmt.stride, fmt.posoff",
    "const bool supportedBackend = framebufferManager && framebufferManager->AreFrameEffectsContactShadowsSupported();",
    "frameScene_.BeginFrame(captureScene, captureScene);",
    "frameScene_.CaptureViewProjection(gstate.viewMatrix, shadowProjection,",
    "frameScene_.CaptureViewport(",
])
require_count("GPU/GLES/DrawEngineGLES.cpp", "CaptureShadowDraw(", 2)
require_count("GPU/Vulkan/DrawEngineVulkan.cpp", "CaptureShadowDraw(", 2)
require("GPU/Common/GEFrameScene.h", [
    "kMaxShadowGeometryBytes = 8 * 1024 * 1024",
    "kMaxShadowDraws = 2048",
    "CaptureShadowGeometry(",
    "ShadowGeometryOverflowed()",
    "positionOffset > stride",
])
require("GPU/Common/FrameEffects.cpp", [
    "bool FrameEffects::RenderShadowMap(",
    "BuildShadowDepthPipeline",
    "BuildShadowReceiverPipeline",
    "FrameEffectsShadowDepth",
    "FrameEffectsShadowReceiversFromGameDepth",
    "BindFramebufferAsTexture(source, 0, Draw::Aspect::DEPTH_BIT, -1)",
    "BindFramebufferAsTexture(shadowMap_, 1, Draw::Aspect::COLOR_BIT, -1)",
    "occlusion * (1.0 / 9.0)",
    "std::clamp(shadowRangeScale, 0.01f, 100.0f)",
    "std::max(0.05f, ((lightMax[0] - lightMin[0]) * 0.5f + lightPadding) * rangeScale)",
    "if (!source || !source->CanSampleDepth() || !draw_->GetDeviceCaps().textureDepthSupported)",
    "if (contactShadows && (!source->CanSampleDepth() || !caps.textureDepthSupported))",
    "source->CanSampleDepth() &&",
    "FrameEffectsShadowStatus::UNSUPPORTED_SOURCE",
    "melhorias_modo_seguro.marker",
])
require("GPU/Common/FramebufferManagerCommon.cpp", [
    "static bool FrameEffectsBackendSupported(const Draw::DrawContext *draw)",
    "language.shaderLanguage == GLSL_VULKAN",
    "language.shaderLanguage == GLSL_3xx && language.gles && language.glslES30",
    "frameEffects_.Process(vfb->fbo,",
    "FrameEffects::SafeModeActive()",
])
require("Common/GPU/Vulkan/VulkanRenderManager.cpp", [
    "finalDepthStencilLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL",
])
require("Common/GPU/OpenGL/thin3d_gl.cpp", [
    "caps_.textureDepthSupported = gl_extensions.GLES3 ||",
    "(gl_extensions.OES_packed_depth_stencil && gl_extensions.OES_depth_texture)",
])

# User-facing, per-game controls: toggle, opacity, softness, light angles, range and resolution.
require("Core/Config.h", [
    "bool bFrameEffectsContactShadows = false;",
    "float fFrameEffectsShadowStrength = 0.55f;",
    "float fFrameEffectsShadowDistance = 2.5f;",
    "float fFrameEffectsShadowAzimuth = 45.0f;",
    "float fFrameEffectsShadowElevation = 55.0f;",
    "float fFrameEffectsShadowRange = 1.0f;",
    "int iFrameEffectsShadowResolution = 512;",
])
require("Core/Config.cpp", [
    '.Label(I18NCat::GRAPHICS, "Opacidade das sombras").Range(0.0f, 1.0f, 0.05f)',
    '.Label(I18NCat::GRAPHICS, "Suavidade das sombras (PCF)").Range(1.0f, 5.0f, 0.5f)',
    '.Label(I18NCat::GRAPHICS, "Ângulo horizontal da luz").Range(0.0f, 360.0f, 1.0f)',
    '.Label(I18NCat::GRAPHICS, "Elevação da luz").Range(15.0f, 90.0f, 1.0f)',
    '.Label(I18NCat::GRAPHICS, "Alcance de renderização das sombras").Range(0.01f, 100.0f, 0.01f).Units("x")',
    '.Label(I18NCat::GRAPHICS, "Resolução do mapa de sombras").Range(64, 2048, 64).Units("px")',
])
require("UI/Settings/GraphicsPage.cpp", [
    'page->Header("Sombras 3D reais")',
    "page->Setting(&g_Config.bFrameEffectsContactShadows)",
    "page->Setting(&g_Config.fFrameEffectsShadowStrength)",
    "0 = totalmente transparente, 1 = opacidade máxima",
    "0,01x (muito próxima) até 100x (muito ampla)",
    "page->Setting(&g_Config.fFrameEffectsShadowAzimuth)",
    "page->Setting(&g_Config.fFrameEffectsShadowElevation)",
    "page->Setting(&g_Config.fFrameEffectsShadowRange)",
    "page->Setting(&g_Config.iFrameEffectsShadowResolution)",
    "FrameEffectsContactShadowsAvailable(host)",
    "FrameEffects::SafeModeActive()",
])
require("UI/GameSettingsScreen.cpp", [
    '"GameSettingsEnhancements", "Melhorias"',
    "&BuildEnhancementsSettings",
])

# Keep the latest upstream PSP stencil/alpha fix, needed by titles that read shadow-mask bits back.
require("GPU/Common/GPUStateUtils.cpp", [
    "i == 3 && channelMask < 0x80 && (gstate.pmskc & 0xFFFFFF) == 0xFFFFFF",
    "gstate.FrameBufFormat() != GE_FORMAT_5551",
    "ReplaceAlphaWithStencilType() != STENCIL_VALUE_KEEP",
    "while games read them back (including shadow masks)",
])

# Every native build system used by the project must include FrameEffects.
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
    require(path, needles)

if errors:
    print(f"FrameEffects integration validation FAILED ({len(errors)} issue(s), {checks} checks):")
    for error in errors:
        print(f"  - {error}")
    sys.exit(1)

print(f"FrameEffects integration validation passed: {checks} source, API, config, UI and build-registration checks.")
print("Native compilation, driver shader compilation and in-game visual validation remain separate checks.")
