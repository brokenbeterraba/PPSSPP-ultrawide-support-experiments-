// Copyright (c) 2026- PPSSPP project contributors.
// Licensed under GPL-2.0-or-later.

#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <atomic>
#include <mutex>

#include "Common/File/FileUtil.h"
#include "Common/GPU/ShaderWriter.h"
#include "Common/System/System.h"
#include "Core/Instance.h"
#include "Core/Util/PathUtil.h"
#include "Common/Log.h"
#include "GPU/Common/FrameEffects.h"

namespace {

static std::atomic<bool> g_frameEffectsSafeMode{ false };
static std::atomic<bool> g_frameEffectsSafeModePersisted{ false };
static std::atomic<int> g_frameEffectsCrashGuardRequest{ -1 };
static std::mutex g_frameEffectsCrashGuardMutex;

static Path FrameEffectsCrashGuardPath() {
	return GetSysDirectory(DIRECTORY_DUMP) / "melhorias_em_execucao.marker";
}

static Path FrameEffectsSafeModePath() {
	return GetSysDirectory(DIRECTORY_DUMP) / "melhorias_modo_seguro.marker";
}

}  // namespace

bool FrameEffects::SafeModeActive() {
	// Only the primary process owns the shared crash-guard marker. Secondary
	// instances must not run experimental effects without an independent guard.
	return !IsFirstInstance() || g_frameEffectsSafeMode.load();
}

bool FrameEffects::SafeModeCanBeCleared() {
	return IsFirstInstance() && g_frameEffectsSafeMode.load();
}

bool FrameEffects::RecoverCrashGuard() {
	if (!IsFirstInstance())
		return false;
	std::lock_guard<std::mutex> lock(g_frameEffectsCrashGuardMutex);

	const Path safeModePath = FrameEffectsSafeModePath();
	if (File::Exists(safeModePath)) {
		g_frameEffectsSafeModePersisted.store(true);
		g_frameEffectsSafeMode.store(true);
		NOTICE_LOG(Log::System, "Graphics enhancements safe mode remains active until explicitly disabled in the Improvements settings");
		return true;
	}

	const Path markerPath = FrameEffectsCrashGuardPath();
	if (!File::Exists(markerPath))
		return false;

	g_frameEffectsSafeMode.store(true);
	File::CreateFullPath(safeModePath.NavigateUp());
	bool safeModePersisted = File::Exists(safeModePath);
	if (!safeModePersisted)
		safeModePersisted = File::CreateEmptyFile(safeModePath);
	g_frameEffectsSafeModePersisted.store(safeModePersisted);
	if (!safeModePersisted) {
		// Keep the crash marker armed. Archiving it or clearing it during shutdown
		// would allow the next launch to re-enable the effect and repeat the crash.
		WARN_LOG(Log::System, "Could not persist graphics enhancements safe mode; keeping the crash marker for the next launch");
		return true;
	}
	const Path recoveredPath = markerPath.NavigateUp() / "melhorias_crash_detectado.txt";
	File::Delete(recoveredPath, true);
	bool preserved = File::Move(markerPath, recoveredPath);
	if (!preserved) {
		preserved = File::Copy(markerPath, recoveredPath);
		if (preserved)
			File::Delete(markerPath, true);
	}
	if (!preserved) {
		// Leave the active marker in place: repeated safe startups are preferable to
		// silently re-enabling effects when storage cannot preserve the crash record.
		WARN_LOG(Log::System, "Graphics enhancements crash marker could not be archived; safe mode remains armed");
	} else {
		NOTICE_LOG(Log::System, "Previous session ended unexpectedly with graphics enhancements active; entering persistent safe mode");
	}
	return true;
}

bool FrameEffects::ClearSafeMode() {
	if (!IsFirstInstance())
		return false;
	std::lock_guard<std::mutex> lock(g_frameEffectsCrashGuardMutex);

	const Path safeModePath = FrameEffectsSafeModePath();
	const Path crashMarkerPath = FrameEffectsCrashGuardPath();
	if (File::Exists(safeModePath) && !File::Delete(safeModePath, true)) {
		WARN_LOG(Log::System, "Could not remove graphics enhancements safe-mode marker: %s", safeModePath.c_str());
		return false;
	}

	// A crash marker may remain when the previous session could not archive it.
	// Remove it before enabling effects again, or RecoverCrashGuard() would re-arm
	// safe mode on the next launch.
	if (File::Exists(crashMarkerPath) && !File::Delete(crashMarkerPath, true)) {
		File::CreateFullPath(safeModePath.NavigateUp());
		bool restored = File::Exists(safeModePath);
		if (!restored)
			restored = File::CreateEmptyFile(safeModePath);
		g_frameEffectsSafeMode.store(true);
		g_frameEffectsSafeModePersisted.store(restored);
		g_frameEffectsCrashGuardRequest.store(-1);
		WARN_LOG(Log::System, "Could not clear the previous graphics crash marker; safe mode remains active");
		return false;
	}

	g_frameEffectsSafeMode.store(false);
	g_frameEffectsSafeModePersisted.store(false);
	g_frameEffectsCrashGuardRequest.store(-1);
	NOTICE_LOG(Log::System, "Graphics enhancements safe mode disabled by user");
	return true;
}

void FrameEffects::UpdateCrashGuard(bool effectsActive) {
	if (!IsFirstInstance())
		return;
	std::lock_guard<std::mutex> lock(g_frameEffectsCrashGuardMutex);
	if (SafeModeActive())
		return;

	const int requested = effectsActive ? 1 : 0;
	if (g_frameEffectsCrashGuardRequest.load() == requested)
		return;

	const Path markerPath = FrameEffectsCrashGuardPath();
	bool updated = false;
	if (effectsActive) {
		File::CreateFullPath(markerPath.NavigateUp());
		updated = File::Exists(markerPath);
		if (!updated)
			updated = File::CreateEmptyFile(markerPath);
		if (!updated) {
			WARN_LOG(Log::System, "Could not arm graphics enhancements crash guard: %s", markerPath.c_str());
		} else {
			INFO_LOG(Log::G3D, "Graphics enhancements crash guard armed");
		}
	} else if (File::Exists(markerPath) && !File::Delete(markerPath, true)) {
		WARN_LOG(Log::System, "Could not clear graphics enhancements crash guard: %s", markerPath.c_str());
	} else {
		updated = true;
		INFO_LOG(Log::G3D, "Graphics enhancements crash guard disarmed");
	}
	// Failed I/O must remain retryable on the next renderer initialization/frame.
	g_frameEffectsCrashGuardRequest.store(updated ? requested : -1);
}

void FrameEffects::ClearCrashGuard() {
	if (!IsFirstInstance())
		return;
	std::lock_guard<std::mutex> lock(g_frameEffectsCrashGuardMutex);
	if (SafeModeActive() && !g_frameEffectsSafeModePersisted.load()) {
		// Without a persistent safe-mode marker, the original crash marker is the
		// only durable protection against re-enabling effects on the next launch.
		WARN_LOG(Log::System, "Keeping graphics enhancements crash marker because safe mode could not be persisted");
		g_frameEffectsCrashGuardRequest.store(-1);
		return;
	}
	const Path markerPath = FrameEffectsCrashGuardPath();
	if (File::Exists(markerPath) && !File::Delete(markerPath, true)) {
		WARN_LOG(Log::System, "Could not clear graphics enhancements crash guard during clean shutdown: %s", markerPath.c_str());
	}
	g_frameEffectsCrashGuardRequest.store(-1);
}

namespace {

struct FrameEffectsVertex {
	float x;
	float y;
	float u;
	float v;
};

static_assert(sizeof(FrameEffectsVertex) == 16, "FrameEffects vertex layout must match the input offsets");

struct alignas(16) FrameEffectsUniforms {
	float texelSizeX;
	float texelSizeY;
	float shadowStrength;
	float temporalStrength;
	float motionBlurStrength;
	float historyValid;
	float lightVectorX;
	float lightVectorY;
	float lightIsPosition;
	float shadowStepPixels;
	float shadowDepthBias;
	float lightValid;
	float effectMode;
	float depthReversed;
	float depthFar;
	float depthScale;
};
static_assert(sizeof(FrameEffectsUniforms) == 64, "FrameEffects uniform offsets must match the 64-byte buffer");

static const InputDef g_frameEffectsInputs[] = {
	{ "vec2", "a_position", Draw::SEM_POSITION },
	{ "vec2", "a_texcoord0", Draw::SEM_TEXCOORD0 },
};
static const VaryingDef g_frameEffectsVaryings[] = {
	{ "vec2", "v_texcoord", Draw::SEM_TEXCOORD0, 0, "highp" },
};
static const UniformDef g_frameEffectsUniformDefs[] = {
	{ "vec2", "texelSize", 0 },
	{ "float", "shadowStrength", 1 },
	{ "float", "temporalStrength", 2 },
	{ "float", "motionBlurStrength", 3 },
	{ "float", "historyValid", 4 },
	{ "vec2", "lightVector", 5 },
	{ "float", "lightIsPosition", 6 },
	{ "float", "shadowStepPixels", 7 },
	{ "float", "shadowDepthBias", 8 },
	{ "float", "lightValid", 9 },
	{ "float", "effectMode", 10 },
	{ "float", "depthReversed", 11 },
	{ "float", "depthFar", 12 },
	{ "float", "depthScale", 13 },
};
static const UniformBufferDesc g_frameEffectsUniformDesc = {
	sizeof(FrameEffectsUniforms),
	{
		{ "texelSize", -1, 0, UniformType::FLOAT2, 0 },
		{ "shadowStrength", -1, 1, UniformType::FLOAT1, 8 },
		{ "temporalStrength", -1, 2, UniformType::FLOAT1, 12 },
		{ "motionBlurStrength", -1, 3, UniformType::FLOAT1, 16 },
		{ "historyValid", -1, 4, UniformType::FLOAT1, 20 },
		{ "lightVector", -1, 5, UniformType::FLOAT2, 24 },
		{ "lightIsPosition", -1, 6, UniformType::FLOAT1, 32 },
		{ "shadowStepPixels", -1, 7, UniformType::FLOAT1, 36 },
		{ "shadowDepthBias", -1, 8, UniformType::FLOAT1, 40 },
		{ "lightValid", -1, 9, UniformType::FLOAT1, 44 },
		{ "effectMode", -1, 10, UniformType::FLOAT1, 48 },
		{ "depthReversed", -1, 11, UniformType::FLOAT1, 52 },
		{ "depthFar", -1, 12, UniformType::FLOAT1, 56 },
		{ "depthScale", -1, 13, UniformType::FLOAT1, 60 },
	}
};
static constexpr uint64_t kFrameEffectsMaxTargetBytes = 16ull * 1024ull * 1024ull;

static const SamplerDef g_frameEffectsSamplers[] = {
	{ 0, "sourceTex", SamplerFlags::ARRAY_ON_VULKAN },
	{ 1, "depthTex", SamplerFlags::ARRAY_ON_VULKAN },
	{ 2, "historyTex", SamplerFlags::ARRAY_ON_VULKAN },
};

static bool BuildFrameEffectsPipeline(Draw::DrawContext *draw, Draw::Pipeline **pipeline) {
	using namespace Draw;
	const ShaderLanguageDesc &language = draw->GetShaderLanguageDesc();

	char vertexCode[2048];
	ShaderWriter vertexWriter(vertexCode, language, ShaderStage::Vertex);
	vertexWriter.BeginVSMain(g_frameEffectsInputs, g_frameEffectsUniformDefs, g_frameEffectsVaryings);
	vertexWriter.C("  v_texcoord = a_texcoord0;\n");
	// PowerVR Rogue drivers can overrun the dynamic-UBO stage table when a stage skips
	// a bound UBO. Consume a real, always-positive dimension uniform in the vertex stage.
	vertexWriter.C("  float texelGuard = texelSize.x > 0.0 ? 1.0 : 0.0;\n");
	vertexWriter.C("  gl_Position = vec4(a_position, 0.0, texelGuard);\n");
	vertexWriter.EndVSMain(g_frameEffectsVaryings);

	// ShaderWriter appends without capacity checks; leave headroom for backend-specific expansions.
	char fragmentCode[16384];
	ShaderWriter fragmentWriter(fragmentCode, language, ShaderStage::Fragment);
	fragmentWriter.HighPrecisionFloat();
	fragmentWriter.DeclareSamplers(g_frameEffectsSamplers);
	fragmentWriter.BeginFSMain(g_frameEffectsUniformDefs, g_frameEffectsVaryings);
	fragmentWriter.C("  vec4 currentColor = ");
	fragmentWriter.SampleTexture2D("sourceTex", "v_texcoord");
	fragmentWriter.C(";\n");

	// Use real PSP GE light state to orient a bounded screen-space ray march.
	// This is a depth-buffer shadow approximation, not yet a replayed light-space map.
	fragmentWriter.C("  if (effectMode < 0.5 && shadowStrength > 0.0) {\n    float rawCenterDepth = ");
	fragmentWriter.SampleTexture2D("depthTex", "v_texcoord");
	fragmentWriter.C(".r;\n    float centerDepth = depthReversed > 0.5 ? 1.0 - rawCenterDepth : rawCenterDepth;\n");
	fragmentWriter.C("    float surfaceMask = step(0.001, abs(centerDepth - depthFar));\n");
	fragmentWriter.C("    float contact = 0.0;\n");
	fragmentWriter.C("    float directionalShadow = 0.0;\n");
	fragmentWriter.C("    if (lightValid > 0.5) {\n");
	fragmentWriter.C("      vec2 toLightUV = lightIsPosition > 0.5 ? (lightVector - v_texcoord) : lightVector;\n");
	fragmentWriter.C("      float lightLength = length(toLightUV);\n");
	fragmentWriter.C("      vec2 rayDirection = lightLength > 0.0001 ? toLightUV / lightLength : vec2(0.0);\n");
	fragmentWriter.C("      for (int rayStep = 1; rayStep <= 5; ++rayStep) {\n");
	fragmentWriter.C("        float stepScale = float(rayStep) * shadowStepPixels;\n");
	fragmentWriter.C("        vec2 sampleUV = v_texcoord + rayDirection * texelSize * stepScale;\n");
	fragmentWriter.C("        if (sampleUV.x > 0.0 && sampleUV.x < 1.0 && sampleUV.y > 0.0 && sampleUV.y < 1.0) {\n");
	fragmentWriter.C("          float rawBlockerDepth = ");
	fragmentWriter.SampleTexture2D("depthTex", "sampleUV");
	fragmentWriter.C(".r;\n          float blockerDepth = depthReversed > 0.5 ? 1.0 - rawBlockerDepth : rawBlockerDepth;\n");
	fragmentWriter.C("          float depthDelta = max((centerDepth - blockerDepth - shadowDepthBias) * depthScale, 0.0);\n");
	fragmentWriter.C("          float blocker = smoothstep(0.002, 0.030, depthDelta);\n");
	fragmentWriter.C("          directionalShadow = max(directionalShadow, blocker * (1.0 - float(rayStep) * 0.16));\n");
	fragmentWriter.C("        }\n      }\n    } else {\n");
	fragmentWriter.C("      float rawDepthLeft = ");
	fragmentWriter.SampleTexture2D("depthTex", "v_texcoord - vec2(texelSize.x * shadowStepPixels, 0.0)");
	fragmentWriter.C(".r;\n      float depthLeft = depthReversed > 0.5 ? 1.0 - rawDepthLeft : rawDepthLeft;\n");
	fragmentWriter.C("      float rawDepthRight = ");
	fragmentWriter.SampleTexture2D("depthTex", "v_texcoord + vec2(texelSize.x * shadowStepPixels, 0.0)");
	fragmentWriter.C(".r;\n      float depthRight = depthReversed > 0.5 ? 1.0 - rawDepthRight : rawDepthRight;\n");
	fragmentWriter.C("      float rawDepthUp = ");
	fragmentWriter.SampleTexture2D("depthTex", "v_texcoord - vec2(0.0, texelSize.y * shadowStepPixels)");
	fragmentWriter.C(".r;\n      float depthUp = depthReversed > 0.5 ? 1.0 - rawDepthUp : rawDepthUp;\n");
	fragmentWriter.C("      float rawDepthDown = ");
	fragmentWriter.SampleTexture2D("depthTex", "v_texcoord + vec2(0.0, texelSize.y * shadowStepPixels)");
	fragmentWriter.C(".r;\n      float depthDown = depthReversed > 0.5 ? 1.0 - rawDepthDown : rawDepthDown;\n");
	fragmentWriter.C("      float depthEdge = max(max(abs(centerDepth - depthLeft), abs(centerDepth - depthRight)), max(abs(centerDepth - depthUp), abs(centerDepth - depthDown))) * depthScale;\n");
	fragmentWriter.C("      contact = smoothstep(0.0025, 0.0200, depthEdge);\n    }\n");
	fragmentWriter.C("    float shadow = max(contact * 0.35, directionalShadow) * surfaceMask;\n");
	fragmentWriter.C("    currentColor.rgb *= 1.0 - shadow * shadowStrength;\n  }\n");

	// Neighborhood clamping limits history ghosting. No general PSP GE motion-vector buffer exists.
	fragmentWriter.C("  if (effectMode > 0.5 && historyValid > 0.5 && (temporalStrength > 0.0 || motionBlurStrength > 0.0)) {\n");
	fragmentWriter.C("    vec3 neighborhoodMin = currentColor.rgb;\n    vec3 neighborhoodMax = currentColor.rgb;\n    vec3 neighborColor = ");
	fragmentWriter.SampleTexture2D("sourceTex", "v_texcoord - vec2(texelSize.x, 0.0)");
	fragmentWriter.C(".rgb;\n    neighborhoodMin = min(neighborhoodMin, neighborColor);\n    neighborhoodMax = max(neighborhoodMax, neighborColor);\n");
	fragmentWriter.C("    neighborColor = ");
	fragmentWriter.SampleTexture2D("sourceTex", "v_texcoord + vec2(texelSize.x, 0.0)");
	fragmentWriter.C(".rgb;\n    neighborhoodMin = min(neighborhoodMin, neighborColor);\n    neighborhoodMax = max(neighborhoodMax, neighborColor);\n");
	fragmentWriter.C("    neighborColor = ");
	fragmentWriter.SampleTexture2D("sourceTex", "v_texcoord - vec2(0.0, texelSize.y)");
	fragmentWriter.C(".rgb;\n    neighborhoodMin = min(neighborhoodMin, neighborColor);\n    neighborhoodMax = max(neighborhoodMax, neighborColor);\n");
	fragmentWriter.C("    neighborColor = ");
	fragmentWriter.SampleTexture2D("sourceTex", "v_texcoord + vec2(0.0, texelSize.y)");
	fragmentWriter.C(".rgb;\n    neighborhoodMin = min(neighborhoodMin, neighborColor);\n    neighborhoodMax = max(neighborhoodMax, neighborColor);\n");
	fragmentWriter.C("    vec3 historyColor = ");
	fragmentWriter.SampleTexture2D("historyTex", "v_texcoord");
	fragmentWriter.C(".rgb;\n");
	fragmentWriter.C("    float frameDifference = dot(abs(currentColor.rgb - historyColor), vec3(0.3333333));\n");
	fragmentWriter.C("    historyColor = clamp(historyColor, neighborhoodMin - vec3(0.035), neighborhoodMax + vec3(0.035));\n");
	fragmentWriter.C("    float historyDifference = dot(abs(currentColor.rgb - historyColor), vec3(0.3333333));\n");
	fragmentWriter.C("    float neighborhoodStability = clamp(1.0 - historyDifference * 10.0, 0.0, 1.0);\n");
	fragmentWriter.C("    float sceneChangeRejection = 1.0 - smoothstep(0.10, 0.35, frameDifference);\n");
	fragmentWriter.C("    float stability = neighborhoodStability * sceneChangeRejection;\n");
	fragmentWriter.C("    float temporalWeight = clamp(temporalStrength, 0.0, 0.12) * stability;\n");
	fragmentWriter.C("    float movingPixels = smoothstep(0.015, 0.10, frameDifference) * (1.0 - smoothstep(0.20, 0.45, frameDifference));\n");
	fragmentWriter.C("    float motionTrailWeight = clamp(motionBlurStrength, 0.0, 0.08) * movingPixels * 0.30;\n");
	fragmentWriter.C("    float historyWeight = temporalWeight + motionTrailWeight * (1.0 - temporalWeight);\n");
	fragmentWriter.C("    currentColor.rgb = mix(currentColor.rgb, historyColor, historyWeight);\n  }\n");
	fragmentWriter.EndFSMain("currentColor");

	ShaderModule *vs = draw->CreateShaderModule(ShaderStage::Vertex, language.shaderLanguage,
		(const uint8_t *)vertexCode, strlen(vertexCode), "frame_effects_vs");
	if (!vs) {
		ERROR_LOG(Log::G3D, "FrameEffects: failed to create vertex shader module");
		return false;
	}
	ShaderModule *fs = draw->CreateShaderModule(ShaderStage::Fragment, language.shaderLanguage,
		(const uint8_t *)fragmentCode, strlen(fragmentCode), "frame_effects_fs");
	if (!fs) {
		ERROR_LOG(Log::G3D, "FrameEffects: failed to create fragment shader module");
		vs->Release();
		return false;
	}

	const InputLayoutDesc inputDesc = {
		sizeof(FrameEffectsVertex),
		{
			{ SEM_POSITION, DataFormat::R32G32_FLOAT, 0 },
			{ SEM_TEXCOORD0, DataFormat::R32G32_FLOAT, 8 },
		},
	};
	InputLayout *inputLayout = draw->CreateInputLayout(inputDesc);
	DepthStencilStateDesc depthDesc{};
	DepthStencilState *depth = draw->CreateDepthStencilState(depthDesc);
	BlendState *blend = draw->CreateBlendState({ false, 0xF });
	RasterState *raster = draw->CreateRasterState({});
	if (!inputLayout || !depth || !blend || !raster) {
		if (inputLayout) inputLayout->Release();
		if (depth) depth->Release();
		if (blend) blend->Release();
		if (raster) raster->Release();
		ERROR_LOG(Log::G3D, "FrameEffects: failed to create input/depth/blend/raster state");
		vs->Release();
		fs->Release();
		return false;
	}

	const PipelineDesc pipelineDesc{
		Primitive::TRIANGLE_STRIP, { vs, fs }, inputLayout, depth, blend, raster,
		&g_frameEffectsUniformDesc, g_frameEffectsSamplers,
	};
	*pipeline = draw->CreateGraphicsPipeline(pipelineDesc, "frame_effects");
	inputLayout->Release();
	depth->Release();
	blend->Release();
	raster->Release();
	vs->Release();
	fs->Release();
	if (!*pipeline)
		ERROR_LOG(Log::G3D, "FrameEffects: graphics pipeline creation failed");
	return *pipeline != nullptr;
}

template <typename T>
static void ReleaseObject(T *&object) {
	if (object) {
		object->Release();
		object = nullptr;
	}
}

}  // namespace

FrameEffects::~FrameEffects() {
	DeviceLost();
}

bool FrameEffects::EnsurePipeline() {
	if (!draw_)
		return false;
	if (!pipeline_ && !pipelineAttempted_) {
		pipelineAttempted_ = true;
		if (!BuildFrameEffectsPipeline(draw_, &pipeline_)) {
			ERROR_LOG(Log::G3D, "FrameEffects: pipeline unavailable; effects will remain disabled until graphics device restore");
			return false;
		}
	}
	if (!pipeline_)
		return false;
	if (!sampler_ && !samplerAttempted_) {
		samplerAttempted_ = true;
		Draw::SamplerStateDesc desc{};
		// Source and history targets match the output dimensions exactly. Nearest sampling
		// preserves texel centers and avoids unnecessary filtering on mobile tile GPUs.
		desc.magFilter = Draw::TextureFilter::NEAREST;
		desc.minFilter = Draw::TextureFilter::NEAREST;
		desc.mipFilter = Draw::TextureFilter::NEAREST;
		desc.wrapU = Draw::TextureAddressMode::CLAMP_TO_EDGE;
		desc.wrapV = Draw::TextureAddressMode::CLAMP_TO_EDGE;
		desc.wrapW = Draw::TextureAddressMode::CLAMP_TO_EDGE;
		sampler_ = draw_->CreateSamplerState(desc);
	}
	return pipeline_ && sampler_;
}

void FrameEffects::Prepare(bool contactShadows, bool temporalAA, bool motionBlur) {
	if (!draw_)
		return;
	const bool depthSamplingAvailable = draw_->GetDeviceCaps().textureDepthSupported;
	if (temporalAA || motionBlur || (contactShadows && depthSamplingAvailable))
		EnsurePipeline();
}

bool FrameEffects::EnsureTargets(int width, int height, int targetCount) {
	if (targetCount < 1 || targetCount > 3)
		return false;
	if (targetCount_ == targetCount && targets_[0] && width_ == width && height_ == height)
		return true;
	if (targetAllocationFailed_ && failedTargetCount_ == targetCount &&
		failedTargetWidth_ == width && failedTargetHeight_ == height)
		return false;
	if (!draw_ || width <= 0 || height <= 0)
		return false;

	// FrameEffects targets are RGBA8 on Vulkan. Bound their aggregate allocation before
	// asking the backend to create images, especially on low-memory mobile GPUs.
	// Check the budget before multiplying all dimensions. Although normal render
	// sizes are small, malformed or extreme dimensions must not wrap uint64_t and
	// accidentally bypass the allocation guard.
	const uint64_t bytesPerPixel = 4ull * (uint64_t)targetCount;
	const uint64_t maxPixels = kFrameEffectsMaxTargetBytes / bytesPerPixel;
	const bool exceedsBudget = (uint64_t)width > maxPixels / (uint64_t)height;
	const uint64_t estimatedBytes = exceedsBudget ? kFrameEffectsMaxTargetBytes + 1 : (uint64_t)width * (uint64_t)height * bytesPerPixel;
	if (exceedsBudget || estimatedBytes > kFrameEffectsMaxTargetBytes) {
		ERROR_LOG(Log::G3D, "FrameEffects: refusing %d targets at %dx%d (estimated %llu bytes; budget %llu bytes)",
			targetCount, width, height, (unsigned long long)estimatedBytes, (unsigned long long)kFrameEffectsMaxTargetBytes);
		ReleaseTargets();
		targetAllocationFailed_ = true;
		failedTargetWidth_ = width;
		failedTargetHeight_ = height;
		failedTargetCount_ = targetCount;
		return false;
	}

	// Drop obsolete targets before allocating replacements to avoid doubling peak GPU memory.
	if (targetCount_ > 0)
		ReleaseTargets();

	Draw::FramebufferDesc desc{ width, height, 1, 1, 0, false, "frame-effects-target" };
	Draw::Framebuffer *created[3]{};
	for (int i = 0; i < targetCount; ++i) {
		created[i] = draw_->CreateFramebuffer(desc);
		if (!created[i]) {
			ERROR_LOG(Log::G3D, "FrameEffects: framebuffer allocation failed (%dx%d, %d targets)", width, height, targetCount);
			for (Draw::Framebuffer *target : created) {
				if (target)
					target->Release();
			}
			ReleaseTargets();
			targetAllocationFailed_ = true;
			failedTargetWidth_ = width;
			failedTargetHeight_ = height;
			failedTargetCount_ = targetCount;
			return false;
		}
	}
	ReleaseTargets();
	targetAllocationFailed_ = false;
	failedTargetWidth_ = failedTargetHeight_ = failedTargetCount_ = 0;
	for (int i = 0; i < targetCount; ++i)
		targets_[i] = created[i];
	targetCount_ = targetCount;
	width_ = width;
	height_ = height;
	Reset();
	return true;
}

void FrameEffects::ReleaseTargets() {
	for (Draw::Framebuffer *&target : targets_)
		ReleaseObject(target);
	targetCount_ = 0;
	width_ = 0;
	height_ = 0;
	targetAllocationFailed_ = false;
	failedTargetWidth_ = failedTargetHeight_ = failedTargetCount_ = 0;
	Reset();
}

void FrameEffects::DeviceLost() {
	ReleaseTargets();
	shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
	ReleaseObject(pipeline_);
	ReleaseObject(sampler_);
	pipelineAttempted_ = false;
	samplerAttempted_ = false;
	draw_ = nullptr;
}

void FrameEffects::DeviceRestore(Draw::DrawContext *draw) {
	draw_ = draw;
	pipelineAttempted_ = false;
	samplerAttempted_ = false;
	targetAllocationFailed_ = false;
	shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
	Reset();
}

void FrameEffects::Reset() {
	historyValid_ = false;
	writeIndex_ = 0;
	lastOutputIndex_ = 0;
	lastProcessedFrame_ = -1;
}

Draw::Framebuffer *FrameEffects::Process(Draw::Framebuffer *source, bool contactShadows, bool temporalAA, bool motionBlur, bool videoPlaying, const GEFrameScene *scene, int frameNumber, float shadowStrength, float shadowDistancePixels) {
	if (!source || !draw_)
		return source;

	// Log before checking depth support/target allocation. A game with a usable draw
	// stream but an unsupported depth path still needs to appear in the census.
	if (contactShadows && scene && (lastSceneStatsLogFrame_ < 0 || frameNumber < lastSceneStatsLogFrame_ || frameNumber - lastSceneStatsLogFrame_ >= 1800)) {
		INFO_LOG(Log::G3D, "FrameEffects scene census: lightMask=0x%X depthStable=%d viewProjStable=%d viewProjInvertible=%d directionalLight3D=%d shadowPreflightReady=%d drawBatches=%u 3DBatches=%u hardwareTransformDraws=%u shadowReplayCandidates=%u shadowRejectSkinned=%u shadowRejectClipped=%u shadowRejectState=%u shadowRejectPrimitive=%u softwareTransformBatches=%u throughModeBatches=%u skinnedBatches=%u elements=%u",
			scene->LightMask(), scene->HasStableDepthConvention() ? 1 : 0,
			scene->HasStableViewProjection() ? 1 : 0, scene->HasInvertibleViewProjection() ? 1 : 0,
			scene->HasDirectional3DLight() ? 1 : 0,
			scene->ShadowReplayPreflightReady() ? 1 : 0, scene->SubmittedDrawBatches(),
			scene->ThreeDDrawBatches(), scene->HardwareTransformDraws(), scene->ShadowReplayCandidates(),
			scene->ShadowReplayRejectedSkinned(), scene->ShadowReplayRejectedClipped(), scene->ShadowReplayRejectedState(),
			scene->ShadowReplayRejectedPrimitive(), scene->SoftwareTransformBatches(), scene->ThroughModeBatches(),
			scene->SkinnedDrawBatches(), scene->SubmittedElements());
		lastSceneStatsLogFrame_ = frameNumber;
	}
	if (videoPlaying || source->MultiSampleLevel() != 0 || source->Layers() != 1) {
		ReleaseTargets();
		shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
		return source;
	}
	const Draw::DeviceCaps &caps = draw_->GetDeviceCaps();
	bool useShadows = contactShadows && source->HasDepthStencil() && caps.textureDepthSupported && scene && scene->HasStableDepthConvention();
	const bool useTemporal = temporalAA || motionBlur;
	if (!useShadows && !useTemporal) {
		ReleaseTargets();
		shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
		return source;
	}
	const int width = source->Width();
	const int height = source->Height();
	if (useShadows && useTemporal) {
		if (shadowFallbackWidth_ == width && shadowFallbackHeight_ == height) {
			// This resolution already failed the combined allocation once. Do not retry
			// three targets on every frame while the temporal-only fallback is active.
			useShadows = false;
		} else {
			shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
		}
	} else {
		shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
	}
	int requiredTargets = useTemporal ? (useShadows ? 3 : 2) : 1;
	const float effectiveShadowStrength = std::clamp(shadowStrength, 0.0f, 1.0f);
	// Five depth samples are taken along each ray; this setting controls their maximum screen-space reach.
	const float shadowStepPixels = std::clamp(shadowDistancePixels, 5.0f, 80.0f) / 5.0f;
	if (!EnsurePipeline()) {
		Reset();
		return source;
	}
	if (!EnsureTargets(width, height, requiredTargets)) {
		// On memory-constrained devices, preserve temporal processing when the combined
		// shadow + temporal target set is too expensive. Shadows are the optional part.
		if (useShadows && useTemporal) {
			shadowFallbackWidth_ = width;
			shadowFallbackHeight_ = height;
			WARN_LOG(Log::G3D, "FrameEffects: combined shadow/temporal targets unavailable; retrying temporal effects without contact shadows");
			useShadows = false;
			requiredTargets = 2;
			if (!EnsureTargets(width, height, requiredTargets)) {
				Reset();
				return source;
			}
		} else {
			Reset();
			return source;
		}
	}

	// A frame counter rollback indicates a reset/load boundary. Invalidate temporal
	// history without treating normal PSP double-buffer alternation as a new scene.
	if (historyValid_ && lastProcessedFrame_ >= 0 && frameNumber < lastProcessedFrame_) {
		historyValid_ = false;
		lastProcessedFrame_ = -1;
		writeIndex_ = 0;
		lastOutputIndex_ = 0;
	}

	float lightVectorX = 0.0f;
	float lightVectorY = 0.0f;
	float lightIsPosition = 0.0f;
	float lightValid = 0.0f;
	const float depthReversed = useShadows && scene->DepthReversed() ? 1.0f : 0.0f;
	const float depthFar = useShadows ? scene->DepthFar() : 1.0f;
	const float depthScale = useShadows ? scene->DepthScale() : 1.0f;
	if (useShadows && scene) {
		const GEFrameSceneLight *light = scene->PreferredLight();
		if (light && light->enabled && light->screenVectorValid) {
			lightVectorX = light->screenVector[0];
			lightVectorY = light->screenVector[1];
			lightIsPosition = light->screenVectorIsPosition ? 1.0f : 0.0f;
			if (lightIsPosition < 0.5f) {
				const float lengthSq = lightVectorX * lightVectorX + lightVectorY * lightVectorY;
				if (lengthSq > 0.000001f) {
					const float invLength = 1.0f / std::sqrt(lengthSq);
					lightVectorX *= invLength;
					lightVectorY *= invLength;
					lightValid = 1.0f;
				}
			} else if (lightVectorX >= -1.0f && lightVectorX <= 2.0f && lightVectorY >= -1.0f && lightVectorY <= 2.0f) {
				lightValid = 1.0f;
			}
		}
	}

	// Both passes share one pipeline, but use separate targets. Temporal clipping
	// therefore sees the already shaded color, not the unshaded source neighbors.
	auto drawPass = [&](Draw::Framebuffer *input, Draw::Framebuffer *output, Draw::Framebuffer *depthInput,
		Draw::Framebuffer *historyInput, float passShadowStrength, float temporalStrength,
		float motionBlurStrength, float passShadowStepPixels, bool historyValid, float effectMode) {
		const FrameEffectsUniforms uniforms{
			1.0f / (float)width, 1.0f / (float)height,
			passShadowStrength, temporalStrength, motionBlurStrength,
			historyValid ? 1.0f : 0.0f,
			lightVectorX, lightVectorY, lightIsPosition,
			passShadowStepPixels, 0.0010f, lightValid, effectMode, depthReversed, depthFar, depthScale,
		};
		Draw::RenderPassInfo pass{};
		pass.color = Draw::RPAction::DONT_CARE;
		pass.depth = Draw::RPAction::DONT_CARE;
		pass.stencil = Draw::RPAction::DONT_CARE;
		pass.clearColor = 0;
		pass.clearDepth = 1.0f;
		pass.clearStencil = 0;
		pass.tag = effectMode < 0.5f ? "FrameEffectsShadow" : "FrameEffectsTemporal";
		draw_->BindFramebufferAsRenderTarget(output, pass, pass.tag);
		// ARRAY_ON_VULKAN samplers require the all-layers 2D-array view, even for a one-layer target.
		draw_->BindFramebufferAsTexture(input, 0, Draw::Aspect::COLOR_BIT, -1);
		draw_->BindFramebufferAsTexture(depthInput ? depthInput : input, 1,
			depthInput ? Draw::Aspect::DEPTH_BIT : Draw::Aspect::COLOR_BIT, -1);
		draw_->BindFramebufferAsTexture(historyInput ? historyInput : input, 2, Draw::Aspect::COLOR_BIT, -1);
		Draw::SamplerState *samplers[3] = { sampler_, sampler_, sampler_ };
		draw_->BindSamplerStates(0, 3, samplers);
		draw_->BindPipeline(pipeline_);
		draw_->UpdateDynamicUniformBuffer(&uniforms, sizeof(uniforms));
		draw_->SetViewport({ 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f });
		draw_->SetScissorRect(0, 0, width, height);
		// Match Draw2D::Blit: top-left is (-1,-1) with UV (0,0).
		const FrameEffectsVertex vertices[4] = {
			{ -1.0f, -1.0f, 0.0f, 0.0f },
			{  1.0f, -1.0f, 1.0f, 0.0f },
			{ -1.0f,  1.0f, 0.0f, 1.0f },
			{  1.0f,  1.0f, 1.0f, 1.0f },
		};
		draw_->DrawUP(vertices, 4);
		draw_->Invalidate(InvalidationFlags::CACHED_RENDER_STATE);
	};

	Draw::Framebuffer *processed = source;
	if (useShadows) {
		Draw::Framebuffer *shadowTarget = useTemporal ? targets_[2] : targets_[0];
		drawPass(source, shadowTarget, source, nullptr, effectiveShadowStrength, 0.0f, 0.0f, shadowStepPixels, false, 0.0f);
		processed = shadowTarget;
	}

	if (useTemporal) {
		// Multiple presentation calls can happen for one PSP flip (for example
		// while paused). Refresh the same output but do not advance history twice.
		const bool duplicateFrame = historyValid_ && lastProcessedFrame_ == frameNumber;
		const int outputIndex = duplicateFrame ? lastOutputIndex_ : writeIndex_;
		const int historyIndex = 1 - outputIndex;
		const bool useHistory = historyValid_;
		drawPass(processed, targets_[outputIndex], nullptr,
			useHistory ? targets_[historyIndex] : processed,
			0.0f, temporalAA ? 0.10f : 0.0f, motionBlur ? 0.08f : 0.0f,
			2.0f, useHistory, 1.0f);
		if (!duplicateFrame) {
			historyValid_ = true;
			lastProcessedFrame_ = frameNumber;
			lastOutputIndex_ = outputIndex;
			writeIndex_ = historyIndex;
		}
		return targets_[outputIndex];
	}

	Reset();
	return processed;
}
