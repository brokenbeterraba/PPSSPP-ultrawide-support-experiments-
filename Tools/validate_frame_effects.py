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

if errors:
    print(f"FrameEffects integration validation FAILED ({len(errors)} issue(s), {checks} checks):")
    for error in errors:
        print(f"  - {error}")
    sys.exit(1)

print(f"FrameEffects integration validation passed: {checks} source, config, UI, pipeline and build-registration checks.")
print("Note: platform builds and runtime GPU shader compilation are separate required validations.")
