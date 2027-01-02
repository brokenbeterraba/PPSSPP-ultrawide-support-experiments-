// Copyright (c) 2026- PPSSPP project contributors.
// Licensed under GPL-2.0-or-later.

#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <cfloat>
#include <atomic>
#include <mutex>

#include "Common/File/FileUtil.h"
#include "Common/GPU/ShaderWriter.h"
#include "Common/System/System.h"
#include "Core/Instance.h"
#include "Core/Config.h"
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
	float effectMode;
	float padding;
};
static_assert(sizeof(FrameEffectsUniforms) == 32, "FrameEffects uniform offsets must match the 32-byte buffer");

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
	{ "float", "effectMode", 5 },
};
static const UniformBufferDesc g_frameEffectsUniformDesc = {
	sizeof(FrameEffectsUniforms),
	{
		{ "texelSize", -1, 0, UniformType::FLOAT2, 0 },
		{ "shadowStrength", -1, 1, UniformType::FLOAT1, 8 },
		{ "temporalStrength", -1, 2, UniformType::FLOAT1, 12 },
		{ "motionBlurStrength", -1, 3, UniformType::FLOAT1, 16 },
		{ "historyValid", -1, 4, UniformType::FLOAT1, 20 },
		{ "effectMode", -1, 5, UniformType::FLOAT1, 24 },
	}
};
static constexpr uint64_t kFrameEffectsMaxTargetBytes = 16ull * 1024ull * 1024ull;

static const SamplerDef g_frameEffectsSamplers[] = {
	{ 0, "sourceTex", SamplerFlags::ARRAY_ON_VULKAN },
	{ 1, "shadowMaskTex", SamplerFlags::ARRAY_ON_VULKAN },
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

	// The receiver pass has already compared camera-visible geometry against a
	// real light-space depth map. This pass only composites its PCF mask.
	fragmentWriter.C("  if (effectMode < 0.5 && shadowStrength > 0.0) {\n    float shadow = ");
	fragmentWriter.SampleTexture2D("shadowMaskTex", "v_texcoord");
	fragmentWriter.C(".r;\n    currentColor.rgb *= 1.0 - clamp(shadow, 0.0, 1.0) * shadowStrength;\n  }\n");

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


struct alignas(16) ShadowDepthUniforms {
	float lightViewProj[16];
};
static_assert(sizeof(ShadowDepthUniforms) == 64);

struct alignas(16) ShadowReceiverUniforms {
	float cameraViewProj[16];
	float inverseCameraViewProj[16];
	float lightViewProj[16];
	float shadowParams[4];
	float cameraParams[4];
};
static_assert(sizeof(ShadowReceiverUniforms) == 224);

static const InputDef g_shadowInputs[] = {
	{ "vec3", "a_position", Draw::SEM_POSITION },
};
static const VaryingDef g_shadowDepthVaryings[] = {
	{ "float", "v_unused", Draw::SEM_TEXCOORD0, 0, "highp" },
};
static const VaryingDef g_shadowReceiverVaryings[] = {
	{ "vec4", "v_lightClip", Draw::SEM_TEXCOORD0, 0, "highp" },
};
static const UniformDef g_shadowDepthUniforms[] = {
	{ "mat4", "lightViewProj", 0 },
};
static const UniformBufferDesc g_shadowDepthUniformDesc = {
	sizeof(ShadowDepthUniforms),
	{
		{ "lightViewProj", 0, -1, UniformType::MATRIX4X4, 0 },
	},
};
static const UniformDef g_shadowReceiverUniforms[] = {
	{ "mat4", "cameraViewProj", 0 },
	{ "mat4", "inverseCameraViewProj", 1 },
	{ "mat4", "lightViewProj", 2 },
	{ "vec4", "shadowParams", 0 },
	{ "vec4", "cameraParams", 1 },
};
static const UniformBufferDesc g_shadowReceiverUniformDesc = {
	sizeof(ShadowReceiverUniforms),
	{
		{ "cameraViewProj", 0, -1, UniformType::MATRIX4X4, 0 },
		{ "inverseCameraViewProj", 1, -1, UniformType::MATRIX4X4, 64 },
		{ "lightViewProj", 2, -1, UniformType::MATRIX4X4, 128 },
		{ "shadowParams", -1, 0, UniformType::FLOAT4, 192 },
		{ "cameraParams", -1, 1, UniformType::FLOAT4, 208 },
	},
};
static const SamplerDef g_shadowReceiverSamplers[] = {
	{ 0, "gameDepth", SamplerFlags::ARRAY_ON_VULKAN },
	{ 1, "shadowMap", SamplerFlags::ARRAY_ON_VULKAN },
};

static bool BuildShadowDepthPipeline(Draw::DrawContext *draw, Draw::Pipeline **pipeline) {
	using namespace Draw;
	const ShaderLanguageDesc &language = draw->GetShaderLanguageDesc();
	char vertexCode[2048];
	ShaderWriter vertexWriter(vertexCode, language, ShaderStage::Vertex);
	vertexWriter.BeginVSMain(g_shadowInputs, g_shadowDepthUniforms, g_shadowDepthVaryings);
	vertexWriter.C("  v_unused = 0.0;\n");
	vertexWriter.C("  gl_Position = lightViewProj * vec4(a_position, 1.0);\n");
	if (language.viewportYSign[0] != '\0' && language.shaderLanguage != ShaderLanguage::HLSL_D3D11)
		vertexWriter.C("  gl_Position.y *= -1.0;\n");
	if (language.depthMinusOneToOne && ShaderLanguageIsOpenGL(language.shaderLanguage)) {
		// The shadow matrix uses 0..1 depth. GLES clips in -1..1; convert only
		// the raster position, while gl_FragCoord.z remains normalized 0..1.
		vertexWriter.C("  gl_Position.z = gl_Position.z * 2.0 - gl_Position.w;\n");
	}
	vertexWriter.EndVSMain(g_shadowDepthVaryings);

	char fragmentCode[1024];
	ShaderWriter fragmentWriter(fragmentCode, language, ShaderStage::Fragment);
	fragmentWriter.HighPrecisionFloat();
	fragmentWriter.BeginFSMain(Slice<UniformDef>(), g_shadowDepthVaryings);
	// The color attachment is RGBA8 on the supported backends. Store 24-bit
	// normalized depth across RGB instead of losing precision in the red channel.
	fragmentWriter.C("  float depthValue = min(clamp(gl_FragCoord.z, 0.0, 1.0), 0.99999994);\n");
	fragmentWriter.C("  vec3 encodedDepth = fract(depthValue * vec3(1.0, 256.0, 65536.0));\n");
	fragmentWriter.C("  encodedDepth -= encodedDepth.yzx * vec3(1.0 / 256.0, 1.0 / 256.0, 0.0);\n");
	fragmentWriter.C("  vec4 shadowDepthColor = vec4(encodedDepth, 1.0);\n");
	fragmentWriter.EndFSMain("shadowDepthColor");

	ShaderModule *vs = draw->CreateShaderModule(ShaderStage::Vertex, language.shaderLanguage,
		(const uint8_t *)vertexCode, strlen(vertexCode), "shadow_map_depth_vs");
	if (!vs)
		return false;
	ShaderModule *fs = draw->CreateShaderModule(ShaderStage::Fragment, language.shaderLanguage,
		(const uint8_t *)fragmentCode, strlen(fragmentCode), "shadow_map_depth_fs");
	if (!fs) {
		vs->Release();
		return false;
	}

	const InputLayoutDesc inputDesc = {
		sizeof(GEFrameShadowVertex),
		{
			{ SEM_POSITION, DataFormat::R32G32B32_FLOAT, 0 },
		},
	};
	InputLayout *inputLayout = draw->CreateInputLayout(inputDesc);
	DepthStencilStateDesc depthDesc{};
	depthDesc.depthTestEnabled = true;
	depthDesc.depthWriteEnabled = true;
	depthDesc.depthCompare = Comparison::LESS;
	DepthStencilState *depth = draw->CreateDepthStencilState(depthDesc);
	BlendStateDesc blendDesc{};
	blendDesc.colorMask = 0xF;
	BlendState *blend = draw->CreateBlendState(blendDesc);
	RasterState *raster = draw->CreateRasterState({ CullMode::NONE, Facing::CCW });
	if (!inputLayout || !depth || !blend || !raster) {
		if (inputLayout) inputLayout->Release();
		if (depth) depth->Release();
		if (blend) blend->Release();
		if (raster) raster->Release();
		vs->Release();
		fs->Release();
		ERROR_LOG(Log::G3D, "FrameEffects: failed to create shadow depth pipeline state");
		return false;
	}

	const PipelineDesc pipelineDesc{
		Primitive::TRIANGLE_LIST, { vs, fs }, inputLayout, depth, blend, raster,
		&g_shadowDepthUniformDesc, Slice<SamplerDef>(),
	};
	*pipeline = draw->CreateGraphicsPipeline(pipelineDesc, "shadow_map_depth");
	inputLayout->Release();
	depth->Release();
	blend->Release();
	raster->Release();
	vs->Release();
	fs->Release();
	if (!*pipeline)
		ERROR_LOG(Log::G3D, "FrameEffects: shadow depth pipeline creation failed");
	return *pipeline != nullptr;
}

static bool BuildShadowReceiverPipeline(Draw::DrawContext *draw, Draw::Pipeline **pipeline, bool depthReversed) {
	using namespace Draw;
	(void)depthReversed;
	const ShaderLanguageDesc &language = draw->GetShaderLanguageDesc();
	char vertexCode[4096];
	ShaderWriter vertexWriter(vertexCode, language, ShaderStage::Vertex);
	vertexWriter.BeginVSMain(g_frameEffectsInputs, g_shadowReceiverUniforms, g_frameEffectsVaryings);
	vertexWriter.C("  v_texcoord = a_texcoord0;\n");
	// Consume the dynamic UBO in the vertex stage for PowerVR driver compatibility.
	vertexWriter.C("  float depthGuard = abs(cameraParams.x) > 0.00000001 ? 1.0 : 0.0;\n");
	vertexWriter.C("  gl_Position = vec4(a_position, 0.0, depthGuard);\n");
	vertexWriter.EndVSMain(g_frameEffectsVaryings);

	char fragmentCode[8192];
	ShaderWriter fragmentWriter(fragmentCode, language, ShaderStage::Fragment);
	fragmentWriter.HighPrecisionFloat();
	fragmentWriter.DeclareSamplers(g_shadowReceiverSamplers);
	fragmentWriter.BeginFSMain(g_shadowReceiverUniforms, g_frameEffectsVaryings);
	fragmentWriter.C("  float shadowAmount = 0.0;\n");
	fragmentWriter.C("  float sceneDepth = ");
	fragmentWriter.SampleTexture2D("gameDepth", "v_texcoord");
	fragmentWriter.C(".r;\n");
	// Reconstruct the actual visible receiver from the game's depth attachment.
	fragmentWriter.C("  if (abs(sceneDepth - cameraParams.z) > 0.00001 && abs(cameraParams.x) > 0.00000001) {\n");
	fragmentWriter.C("    float cameraNdcDepth = (sceneDepth - cameraParams.y) / cameraParams.x;\n");
	fragmentWriter.C("    vec2 cameraNdcXY = v_texcoord * 2.0 - vec2(1.0);\n");
	fragmentWriter.C("    vec4 worldH = inverseCameraViewProj * vec4(cameraNdcXY, cameraNdcDepth, 1.0);\n");
	fragmentWriter.C("    if (abs(worldH.w) > 0.0000001) {\n");
	fragmentWriter.C("      vec3 worldPosition = worldH.xyz / worldH.w;\n");
	fragmentWriter.C("      vec4 lightClip = lightViewProj * vec4(worldPosition, 1.0);\n");
	fragmentWriter.C("      if (lightClip.w > 0.0001) {\n");
	fragmentWriter.C("        vec3 lightNdc = lightClip.xyz / lightClip.w;\n");
	fragmentWriter.C("        vec2 shadowUV = lightNdc.xy * 0.5 + vec2(0.5);\n");
	if (language.viewportYSign[0] != '\0')
		fragmentWriter.C("        shadowUV.y = 1.0 - shadowUV.y;\n");
	fragmentWriter.C("        float receiverDepth = lightNdc.z * shadowParams.x + shadowParams.y;\n");
	fragmentWriter.C("        if (shadowUV.x >= 0.0 && shadowUV.x <= 1.0 && shadowUV.y >= 0.0 && shadowUV.y <= 1.0 && receiverDepth >= 0.0 && receiverDepth <= 1.0) {\n");
	fragmentWriter.C("          float occlusion = 0.0;\n");
	fragmentWriter.C("          for (int y = -1; y <= 1; ++y) {\n");
	fragmentWriter.C("            for (int x = -1; x <= 1; ++x) {\n");
	fragmentWriter.C("              vec2 sampleUV = shadowUV + vec2(float(x), float(y)) * shadowParams.ww;\n");
	fragmentWriter.C("              vec3 encodedMapDepth = ");
	fragmentWriter.SampleTexture2D("shadowMap", "sampleUV");
	fragmentWriter.C(".rgb;\n");
	fragmentWriter.C("              float mapDepth = dot(encodedMapDepth, vec3(1.0, 1.0 / 256.0, 1.0 / 65536.0));\n");
	fragmentWriter.C("              occlusion += receiverDepth - shadowParams.z > mapDepth ? 1.0 : 0.0;\n");
	fragmentWriter.C("            }\n          }\n");
	fragmentWriter.C("          shadowAmount = occlusion * (1.0 / 9.0);\n");
	fragmentWriter.C("        }\n      }\n    }\n  }\n");
	fragmentWriter.C("  vec4 shadowMaskColor = vec4(shadowAmount, shadowAmount, shadowAmount, 1.0);\n");
	fragmentWriter.EndFSMain("shadowMaskColor");

	ShaderModule *vs = draw->CreateShaderModule(ShaderStage::Vertex, language.shaderLanguage,
		(const uint8_t *)vertexCode, strlen(vertexCode), "shadow_map_receiver_vs");
	if (!vs)
		return false;
	ShaderModule *fs = draw->CreateShaderModule(ShaderStage::Fragment, language.shaderLanguage,
		(const uint8_t *)fragmentCode, strlen(fragmentCode), "shadow_map_receiver_fs");
	if (!fs) {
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
	BlendStateDesc blendDesc{};
	blendDesc.colorMask = 0xF;
	BlendState *blend = draw->CreateBlendState(blendDesc);
	RasterState *raster = draw->CreateRasterState({ CullMode::NONE, Facing::CCW });
	if (!inputLayout || !depth || !blend || !raster) {
		if (inputLayout) inputLayout->Release();
		if (depth) depth->Release();
		if (blend) blend->Release();
		if (raster) raster->Release();
		vs->Release();
		fs->Release();
		ERROR_LOG(Log::G3D, "FrameEffects: failed to create fullscreen shadow receiver pipeline state");
		return false;
	}
	const PipelineDesc pipelineDesc{
		Primitive::TRIANGLE_STRIP, { vs, fs }, inputLayout, depth, blend, raster,
		&g_shadowReceiverUniformDesc, g_shadowReceiverSamplers,
	};
	*pipeline = draw->CreateGraphicsPipeline(pipelineDesc, "shadow_map_receiver");
	inputLayout->Release();
	depth->Release();
	blend->Release();
	raster->Release();
	vs->Release();
	fs->Release();
	if (!*pipeline)
		ERROR_LOG(Log::G3D, "FrameEffects: fullscreen shadow receiver pipeline creation failed");
	return *pipeline != nullptr;
}

static void MultiplyMatrix4(const float a[16], const float b[16], float out[16]) {
	float result[16]{};
	for (int column = 0; column < 4; ++column) {
		for (int row = 0; row < 4; ++row) {
			for (int k = 0; k < 4; ++k)
				result[column * 4 + row] += a[k * 4 + row] * b[column * 4 + k];
		}
	}
	memcpy(out, result, sizeof(result));
}

static bool InvertMatrix4(const float input[16], float output[16]) {
	double augmented[4][8]{};
	for (int row = 0; row < 4; ++row) {
		for (int column = 0; column < 4; ++column)
			augmented[row][column] = input[column * 4 + row];
		augmented[row][4 + row] = 1.0;
	}
	for (int column = 0; column < 4; ++column) {
		int pivot = column;
		for (int row = column + 1; row < 4; ++row) {
			if (std::fabs(augmented[row][column]) > std::fabs(augmented[pivot][column]))
				pivot = row;
		}
		if (!std::isfinite(augmented[pivot][column]) || std::fabs(augmented[pivot][column]) < 1.0e-12)
			return false;
		if (pivot != column) {
			for (int k = 0; k < 8; ++k)
				std::swap(augmented[pivot][k], augmented[column][k]);
		}
		const double divisor = augmented[column][column];
		for (int k = 0; k < 8; ++k)
			augmented[column][k] /= divisor;
		for (int row = 0; row < 4; ++row) {
			if (row == column)
				continue;
			const double factor = augmented[row][column];
			for (int k = 0; k < 8; ++k)
				augmented[row][k] -= factor * augmented[column][k];
		}
	}
	for (int row = 0; row < 4; ++row) {
		for (int column = 0; column < 4; ++column) {
			const double value = augmented[row][4 + column];
			if (!std::isfinite(value))
				return false;
			output[column * 4 + row] = (float)value;
		}
	}
	return true;
}

static void BuildViewMatrix43(const float view43[12], float view[16]) {
	view[0] = view43[0]; view[1] = view43[1]; view[2] = view43[2]; view[3] = 0.0f;
	view[4] = view43[3]; view[5] = view43[4]; view[6] = view43[5]; view[7] = 0.0f;
	view[8] = view43[6]; view[9] = view43[7]; view[10] = view43[8]; view[11] = 0.0f;
	view[12] = view43[9]; view[13] = view43[10]; view[14] = view43[11]; view[15] = 1.0f;
}

static bool Normalize3(float v[3]) {
	float lengthSq = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
	if (!std::isfinite(lengthSq) || lengthSq < 0.000001f)
		return false;
	float invLength = 1.0f / std::sqrt(lengthSq);
	v[0] *= invLength;
	v[1] *= invLength;
	v[2] *= invLength;
	return true;
}

static float Dot3(const float a[3], const float b[3]) {
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void Cross3(const float a[3], const float b[3], float out[3]) {
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

// Expand the canonical triangle indices without clipping by the current camera.
// Objects outside the visible frustum may still cast into the visible receiver area.
static bool BuildShadowCasterGeometry(const GEFrameScene &scene,
	std::vector<GEFrameShadowVertex> &casterVertices, size_t *acceptedTriangles, size_t *rejectedTriangles) {
	constexpr size_t kMaxReplayBytes = 16 * 1024 * 1024;
	constexpr size_t kMaxReplayVertices = kMaxReplayBytes / sizeof(GEFrameShadowVertex);
	const auto &vertices = scene.ShadowVertices();
	const auto &indices = scene.ShadowIndices();
	const auto &draws = scene.ShadowDraws();
	const int selectedCameraGroup = scene.SelectedCameraGroup();
	casterVertices.clear();
	if (acceptedTriangles) *acceptedTriangles = 0;
	if (rejectedTriangles) *rejectedTriangles = 0;
	if (selectedCameraGroup < 0 || vertices.empty() || indices.empty() || draws.empty())
		return false;
	casterVertices.reserve(std::min(indices.size(), kMaxReplayVertices));
	for (const GEFrameShadowDraw &batch : draws) {
		if (batch.cameraGroup != (u32)selectedCameraGroup)
			continue;
		if (batch.vertexCount < 3 || batch.indexCount < 3 || batch.indexCount % 3 != 0 ||
			batch.firstVertex > vertices.size() || batch.vertexCount > vertices.size() - batch.firstVertex ||
			batch.firstIndex > indices.size() || batch.indexCount > indices.size() - batch.firstIndex) {
			if (rejectedTriangles) *rejectedTriangles += batch.indexCount / 3;
			continue;
		}
		for (size_t index = 0; index < batch.indexCount; index += 3) {
			const u16 a = indices[batch.firstIndex + index + 0];
			const u16 b = indices[batch.firstIndex + index + 1];
			const u16 c = indices[batch.firstIndex + index + 2];
			if (a >= batch.vertexCount || b >= batch.vertexCount || c >= batch.vertexCount) {
				if (rejectedTriangles) ++*rejectedTriangles;
				continue;
			}
			if (casterVertices.size() > kMaxReplayVertices - 3) {
				WARN_LOG(Log::G3D, "FrameEffects shadows: caster geometry exceeded the %u MiB replay budget",
					(unsigned)(kMaxReplayBytes / (1024 * 1024)));
				casterVertices.clear();
				return false;
			}
			const GEFrameShadowVertex *triangle[3] = {
				&vertices[batch.firstVertex + a], &vertices[batch.firstVertex + b], &vertices[batch.firstVertex + c],
			};
			bool finiteTriangle = true;
			for (const GEFrameShadowVertex *vertex : triangle) {
				for (float component : vertex->position)
					finiteTriangle = finiteTriangle && std::isfinite(component);
			}
			if (!finiteTriangle) {
				if (rejectedTriangles) ++*rejectedTriangles;
				continue;
			}
			for (const GEFrameShadowVertex *vertex : triangle)
				casterVertices.push_back(*vertex);
			if (acceptedTriangles) ++*acceptedTriangles;
		}
	}
	return casterVertices.size() >= 3 && casterVertices.size() % 3 == 0;
}

static bool BuildShadowMatrices(const GEFrameScene &scene, const GEFrameSceneLight &light,
	float cameraViewProj[16], float cameraView[16], float lightViewProj[16], float *cameraNear, float *cameraRange,
	float shadowAzimuthDegrees, float shadowElevationDegrees, float shadowRangeScale, float shadowVerticalScale,
	int shadowMapResolution, bool backendFlipY, std::vector<GEFrameShadowVertex> &clippedVertices,
	float inverseCameraViewProj[16], FrameEffectsShadowDiagnostics *diagnostics) {
	if (scene.CameraGroupLimitExceeded() || scene.SelectedCameraGroup() < 0 || scene.ShadowGeometryOverflowed() || !scene.HasShadowGeometry() || !scene.HasStableViewProjection() || !scene.HasStableViewport() ||
		!scene.HasStableRenderTarget() || !scene.HasStableDepthConvention() || !scene.HasStableRasterState())
		return false;

	BuildViewMatrix43(scene.ViewMatrix(), cameraView);
	MultiplyMatrix4(scene.ProjectionMatrix(), cameraView, cameraViewProj);
	const float rtScaleX = 2.0f / (float)scene.RenderTargetWidth();
	const float rtScaleY = 2.0f / (float)scene.RenderTargetHeight();
	const float rtOffsetX = (scene.ViewportXCenter() + (float)scene.RenderTargetOffsetX() -
		scene.ViewportXScale() * scene.RasterOffsetX()) * rtScaleX - 1.0f;
	const float rtOffsetY = (scene.ViewportYCenter() + (float)scene.RenderTargetOffsetY() -
		scene.ViewportYScale() * scene.RasterOffsetY()) * rtScaleY - 1.0f;
	for (int column = 0; column < 4; ++column) {
		const float w = cameraViewProj[column * 4 + 3];
		cameraViewProj[column * 4 + 0] = scene.ViewportXScale() * rtScaleX * cameraViewProj[column * 4 + 0] + rtOffsetX * w;
		cameraViewProj[column * 4 + 1] = scene.ViewportYScale() * rtScaleY * cameraViewProj[column * 4 + 1] + rtOffsetY * w;
	}

	if (scene.PreRotation()) {
		for (int column = 0; column < 4; ++column) {
			const float x = cameraViewProj[column * 4 + 0];
			const float y = cameraViewProj[column * 4 + 1];
			switch (scene.DisplayRotationValue()) {
			case 1:
				cameraViewProj[column * 4 + 0] = -y;
				cameraViewProj[column * 4 + 1] = x;
				break;
			case 2:
				cameraViewProj[column * 4 + 0] = -x;
				cameraViewProj[column * 4 + 1] = -y;
				break;
			case 3:
				cameraViewProj[column * 4 + 0] = y;
				cameraViewProj[column * 4 + 1] = -x;
				break;
			default:
				break;
			}
		}
	}

	const bool flipCameraY = backendFlipY != scene.NonBufferedFlip();
	if (flipCameraY) {
		for (int column = 0; column < 4; ++column)
			cameraViewProj[column * 4 + 1] = -cameraViewProj[column * 4 + 1];
	}
	for (int i = 0; i < 16; ++i) {
		if (!std::isfinite(cameraViewProj[i]))
			return false;
	}

	size_t acceptedTriangles = 0;
	size_t rejectedTriangles = 0;
	if (!BuildShadowCasterGeometry(scene, clippedVertices, &acceptedTriangles, &rejectedTriangles)) {
		if (diagnostics) {
			diagnostics->clippedTrianglesAccepted = (u32)acceptedTriangles;
			diagnostics->clippedTrianglesRejected = (u32)rejectedTriangles;
		}
		WARN_LOG(Log::G3D, "FrameEffects shadows: caster expansion produced no valid triangles (accepted=%llu rejected=%llu)",
			(unsigned long long)acceptedTriangles, (unsigned long long)rejectedTriangles);
		return false;
	}
	if (diagnostics) {
		diagnostics->clippedTrianglesAccepted = (u32)acceptedTriangles;
		diagnostics->clippedTrianglesRejected = (u32)rejectedTriangles;
	}

	float boundsMin[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
	float boundsMax[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
	for (const GEFrameShadowVertex &vertex : clippedVertices) {
		for (int axis = 0; axis < 3; ++axis) {
			boundsMin[axis] = std::min(boundsMin[axis], vertex.position[axis]);
			boundsMax[axis] = std::max(boundsMax[axis], vertex.position[axis]);
		}
	}
	const float center[3] = {
		(boundsMin[0] + boundsMax[0]) * 0.5f,
		(boundsMin[1] + boundsMax[1]) * 0.5f,
		(boundsMin[2] + boundsMax[2]) * 0.5f,
	};
	const float extentX = boundsMax[0] - boundsMin[0];
	const float extentY = boundsMax[1] - boundsMin[1];
	const float extentZ = boundsMax[2] - boundsMin[2];
	const float radius = std::max(0.5f, 0.5f * std::sqrt(extentX * extentX + extentY * extentY + extentZ * extentZ));

	float lightDirection[3] = { light.geDirection[0], light.geDirection[1], light.geDirection[2] };
	if (!light.directional || !light.direction3DValid || !Normalize3(lightDirection))
		return false;
// The virtual light vector already reflects the UI angles; do not rotate it twice.
	if (diagnostics) {
		for (int axis = 0; axis < 3; ++axis)
			diagnostics->lightDirection[axis] = lightDirection[axis];
		const float tx = cameraView[12];
		const float ty = cameraView[13];
		const float tz = cameraView[14];
		diagnostics->cameraPosition[0] = -(cameraView[0] * tx + cameraView[4] * ty + cameraView[8] * tz);
		diagnostics->cameraPosition[1] = -(cameraView[1] * tx + cameraView[5] * ty + cameraView[9] * tz);
		diagnostics->cameraPosition[2] = -(cameraView[2] * tx + cameraView[6] * ty + cameraView[10] * tz);
	}

	const float forward[3] = { -lightDirection[0], -lightDirection[1], -lightDirection[2] };
	float upReference[3] = { 0.0f, 1.0f, 0.0f };
	if (std::fabs(Dot3(forward, upReference)) > 0.95f) {
		upReference[0] = 0.0f;
		upReference[1] = 0.0f;
		upReference[2] = 1.0f;
	}
	float right[3];
	Cross3(forward, upReference, right);
	if (!Normalize3(right))
		return false;
	float lightUp[3];
	Cross3(right, forward, lightUp);
	if (!Normalize3(lightUp))
		return false;

	const float eyeDistance = radius * 2.0f + 1.0f;
	const float eye[3] = {
		center[0] + lightDirection[0] * eyeDistance,
		center[1] + lightDirection[1] * eyeDistance,
		center[2] + lightDirection[2] * eyeDistance,
	};
	float lightView[16] = {
		right[0], lightUp[0], lightDirection[0], 0.0f,
		right[1], lightUp[1], lightDirection[1], 0.0f,
		right[2], lightUp[2], lightDirection[2], 0.0f,
		-Dot3(right, eye), -Dot3(lightUp, eye), -Dot3(lightDirection, eye), 1.0f,
	};

	float lightMin[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
	float lightMax[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
	float minCameraDepth = FLT_MAX;
	float maxCameraDepth = 0.0f;
	for (const GEFrameShadowVertex &vertex : clippedVertices) {
		const float *p = vertex.position;
		const float x = lightView[0] * p[0] + lightView[4] * p[1] + lightView[8] * p[2] + lightView[12];
		const float y = lightView[1] * p[0] + lightView[5] * p[1] + lightView[9] * p[2] + lightView[13];
		const float z = lightView[2] * p[0] + lightView[6] * p[1] + lightView[10] * p[2] + lightView[14];
		lightMin[0] = std::min(lightMin[0], x); lightMax[0] = std::max(lightMax[0], x);
		lightMin[1] = std::min(lightMin[1], y); lightMax[1] = std::max(lightMax[1], y);
		lightMin[2] = std::min(lightMin[2], z); lightMax[2] = std::max(lightMax[2], z);
		const float cameraZ = cameraView[2] * p[0] + cameraView[6] * p[1] + cameraView[10] * p[2] + cameraView[14];
		const float distance = -cameraZ;
		if (std::isfinite(distance) && distance > 0.01f) {
			minCameraDepth = std::min(minCameraDepth, distance);
			maxCameraDepth = std::max(maxCameraDepth, distance);
		}
	}
	// Receiver reconstruction now uses the game's depth buffer and inverse camera
	// matrix. Off-screen casters do not need to overlap the camera's positive-Z range.
	// Keep a finite diagnostic range when every captured caster is outside that range.
	const bool hasCameraDepthRange = std::isfinite(minCameraDepth) && std::isfinite(maxCameraDepth) &&
		maxCameraDepth > 0.01f && minCameraDepth < FLT_MAX;
	if (diagnostics) {
		for (int axis = 0; axis < 3; ++axis) {
			diagnostics->lightBoundsMin[axis] = lightMin[axis];
			diagnostics->lightBoundsMax[axis] = lightMax[axis];
		}
	}

	const float lightPadding = std::max(0.05f, radius * 0.04f);
	const float rangeScale = std::clamp(shadowRangeScale, 0.1f, 10.0f);
	const float centerX = (lightMin[0] + lightMax[0]) * 0.5f;
	const float centerY = (lightMin[1] + lightMax[1]) * 0.5f;
	const float halfWidth = std::max(0.05f, (lightMax[0] - lightMin[0]) * 0.5f + lightPadding) * rangeScale;
	const float verticalScale = std::clamp(shadowVerticalScale, 0.1f, 3.0f);
	const float halfHeight = std::max(0.05f, (lightMax[1] - lightMin[1]) * 0.5f + lightPadding) * rangeScale * verticalScale;
	// Snap the map center to texel increments to reduce projection shimmer.
	const float mapResolution = (float)std::max(64, shadowMapResolution);
	const float texelSizeX = (2.0f * halfWidth) / mapResolution;
	const float texelSizeY = (2.0f * halfHeight) / mapResolution;
	const float stableCenterX = std::floor(centerX / texelSizeX + 0.5f) * texelSizeX;
	const float stableCenterY = std::floor(centerY / texelSizeY + 0.5f) * texelSizeY;
	const float left = stableCenterX - halfWidth;
	const float rightBound = stableCenterX + halfWidth;
	const float bottom = stableCenterY - halfHeight;
	const float top = stableCenterY + halfHeight;
	const float depthNear = std::max(0.01f, -lightMax[2] - lightPadding);
	const float depthFar = std::max(depthNear + 0.1f, -lightMin[2] + lightPadding);
	const float depthCenter = (depthNear + depthFar) * 0.5f;
	const float depthHalfRange = std::max(0.05f, (depthFar - depthNear) * 0.5f) * rangeScale;
	const float nearPlane = std::max(0.01f, depthCenter - depthHalfRange);
	const float farPlane = std::max(nearPlane + 0.1f, depthCenter + depthHalfRange);
	if (rightBound - left < 0.01f || top - bottom < 0.01f || farPlane <= nearPlane)
		return false;

	float lightProjection[16]{};
	lightProjection[0] = 2.0f / (rightBound - left);
	lightProjection[5] = 2.0f / (top - bottom);
	lightProjection[12] = -(rightBound + left) / (rightBound - left);
	lightProjection[13] = -(top + bottom) / (top - bottom);
	lightProjection[10] = -1.0f / (farPlane - nearPlane);
	lightProjection[14] = -nearPlane / (farPlane - nearPlane);
	lightProjection[15] = 1.0f;
	MultiplyMatrix4(lightProjection, lightView, lightViewProj);

	const float cameraPadding = std::max(0.05f, radius * 0.025f);
	*cameraNear = hasCameraDepthRange ? std::max(0.01f, minCameraDepth - cameraPadding) : 0.01f;
	*cameraRange = hasCameraDepthRange ? std::max(0.1f, maxCameraDepth - *cameraNear + cameraPadding) : std::max(0.1f, radius * 2.0f);
	if (!InvertMatrix4(cameraViewProj, inverseCameraViewProj))
		return false;
	if (diagnostics) {
		diagnostics->cameraNear = *cameraNear;
		diagnostics->cameraRange = *cameraRange;
	}
	return true;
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


bool FrameEffects::EnsureShadowPipelines() {
	if (!draw_)
		return false;
	if (!shadowPipelineAttempted_) {
		shadowPipelineAttempted_ = true;
		const bool depthReady = BuildShadowDepthPipeline(draw_, &shadowDepthPipeline_);
		const bool receiverReady = depthReady && BuildShadowReceiverPipeline(draw_, &shadowReceiverPipeline_, false);
		const bool reverseReceiverReady = receiverReady && BuildShadowReceiverPipeline(draw_, &shadowReceiverReversePipeline_, true);
		if (!depthReady || !receiverReady || !reverseReceiverReady) {
			// Pipeline creation is not transactional. Release any object created before
			// a later shader/pipeline failure so a device restore starts from a clean state.
			ReleaseObject(shadowDepthPipeline_);
			ReleaseObject(shadowReceiverPipeline_);
			ReleaseObject(shadowReceiverReversePipeline_);
			ERROR_LOG(Log::G3D, "FrameEffects: real shadow-map pipelines unavailable; shadow pass disabled for this device session");
			return false;
		}
	}
	if (!shadowDepthPipeline_ || !shadowReceiverPipeline_ || !shadowReceiverReversePipeline_)
		return false;
	if (!shadowMapSampler_) {
		Draw::SamplerStateDesc desc{};
		desc.magFilter = Draw::TextureFilter::NEAREST;
		desc.minFilter = Draw::TextureFilter::NEAREST;
		desc.mipFilter = Draw::TextureFilter::NEAREST;
		desc.maxAniso = 1.0f;
		desc.wrapU = Draw::TextureAddressMode::CLAMP_TO_EDGE;
		desc.wrapV = Draw::TextureAddressMode::CLAMP_TO_EDGE;
		desc.wrapW = Draw::TextureAddressMode::CLAMP_TO_EDGE;
		desc.shadowCompareEnabled = false;
		shadowMapSampler_ = draw_->CreateSamplerState(desc);
	}
	return shadowMapSampler_ != nullptr;
}

void FrameEffects::ReleaseShadowTargets() {
	ReleaseObject(shadowMap_);
	ReleaseObject(shadowMask_);
	shadowMapSize_ = 0;
	shadowMaskWidth_ = 0;
	shadowMaskHeight_ = 0;
	shadowTargetFailedWidth_ = 0;
	shadowTargetFailedHeight_ = 0;
	shadowTargetFailedMapSize_ = 0;
}

bool FrameEffects::EnsureShadowTargets(int width, int height, int requestedMapSize) {
	if (!draw_ || width <= 0 || height <= 0)
		return false;
	const uint32_t maxTextureSize = draw_->GetDeviceCaps().maxTextureSize;
	const int safeRequest = std::clamp(requestedMapSize, 64, 2048);
	int mapSize = (int)std::min<uint32_t>((uint32_t)safeRequest, maxTextureSize);
	if (mapSize < 64 || width > (int)maxTextureSize || height > (int)maxTextureSize) {
		ReleaseShadowTargets();
		shadowTargetFailedWidth_ = width;
		shadowTargetFailedHeight_ = height;
		shadowTargetFailedMapSize_ = safeRequest;
		WARN_LOG(Log::G3D, "FrameEffects: device texture limit prevents shadow targets at %dx%d (max %u)",
			width, height, maxTextureSize);
		return false;
	}

	// The map resolution is a request, not a reason to disable shadows. Reduce it
	// in powers of two until the map plus receiver mask fits the mobile memory budget.
	const uint64_t maskPixels = (uint64_t)width * (uint64_t)height;
	uint64_t bytes = 0;
	while (mapSize >= 64) {
		const uint64_t mapPixels = (uint64_t)mapSize * (uint64_t)mapSize;
		bytes = (mapPixels + maskPixels) * 8ull;
		if (bytes <= 40ull * 1024ull * 1024ull)
			break;
		mapSize /= 2;
	}
	if (mapSize < 64) {
		ReleaseShadowTargets();
		shadowTargetFailedWidth_ = width;
		shadowTargetFailedHeight_ = height;
		shadowTargetFailedMapSize_ = safeRequest;
		WARN_LOG(Log::G3D, "FrameEffects: even the 64px shadow map exceeds the receiver memory budget at %dx%d", width, height);
		return false;
	}
	if (mapSize != safeRequest) {
		INFO_LOG(Log::G3D, "FrameEffects: shadow map request %dpx reduced to %dpx by device limits/memory budget", safeRequest, mapSize);
	}
	if (shadowMap_ && shadowMask_ && shadowMapSize_ == mapSize &&
		shadowMaskWidth_ == width && shadowMaskHeight_ == height)
		return true;
	if (shadowTargetFailedWidth_ == width && shadowTargetFailedHeight_ == height &&
		shadowTargetFailedMapSize_ == safeRequest)
		return false;

	ReleaseShadowTargets();
	Draw::FramebufferDesc mapDesc{ mapSize, mapSize, 1, 1, 0, true, "frame-effects-shadow-map" };
	Draw::FramebufferDesc maskDesc{ width, height, 1, 1, 0, false, "frame-effects-shadow-mask" };
	Draw::Framebuffer *newMap = draw_->CreateFramebuffer(mapDesc);
	Draw::Framebuffer *newMask = newMap ? draw_->CreateFramebuffer(maskDesc) : nullptr;
	if (!newMap || !newMask || !newMap->HasDepthStencil()) {
		if (newMap)
			newMap->Release();
		if (newMask)
			newMask->Release();
		shadowTargetFailedWidth_ = width;
		shadowTargetFailedHeight_ = height;
		shadowTargetFailedMapSize_ = safeRequest;
		ERROR_LOG(Log::G3D, "FrameEffects: failed to allocate sampleable shadow-map or receiver-mask framebuffer");
		return false;
	}
	shadowMap_ = newMap;
	shadowMask_ = newMask;
	shadowMapSize_ = mapSize;
	shadowMaskWidth_ = width;
	shadowMaskHeight_ = height;
	shadowTargetFailedWidth_ = 0;
	shadowTargetFailedHeight_ = 0;
	shadowTargetFailedMapSize_ = 0;
	return true;
}

bool FrameEffects::RenderShadowMap(Draw::Framebuffer *source, const GEFrameScene &scene, int width, int height, float filterRadius,
	float shadowAzimuthDegrees, float shadowElevationDegrees, float shadowRangeScale, int requestedMapSize, float shadowVerticalScale) {
	if (!source || !source->HasDepthStencil() || !draw_->GetDeviceCaps().textureDepthSupported)
		return false;
	GEFrameSceneLight virtualLight{};
	virtualLight.enabled = true;
	virtualLight.directional = true;
	virtualLight.direction3DValid = true;
	float azimuthDegrees = std::fmod(shadowAzimuthDegrees, 360.0f);
	if (azimuthDegrees < 0.0f)
		azimuthDegrees += 360.0f;
	const float azimuth = azimuthDegrees * 0.017453292519943295f;
	// Avoid grazing-angle light vectors saved by older per-game settings.
	const float elevation = std::clamp(shadowElevationDegrees, 15.0f, 90.0f) * 0.017453292519943295f;
	virtualLight.geDirection[0] = std::cos(elevation) * std::sin(azimuth);
	virtualLight.geDirection[1] = std::sin(elevation);
	virtualLight.geDirection[2] = std::cos(elevation) * std::cos(azimuth);
	if (scene.CameraGroupLimitExceeded() || scene.SelectedCameraGroup() < 0 || scene.ShadowGeometryOverflowed() || !scene.HasShadowGeometry() || !scene.HasStableViewProjection() ||
		!scene.HasStableViewport() || !scene.HasStableRenderTarget() || !scene.HasStableDepthConvention() || !scene.HasStableRasterState())
		return false;

	if (!EnsureShadowTargets(width, height, requestedMapSize)) {
		shadowDiagnostics_.status = FrameEffectsShadowStatus::TARGET_FAILURE;
		return false;
	}
	if (!EnsureShadowPipelines()) {
		shadowDiagnostics_.status = FrameEffectsShadowStatus::PIPELINE_FAILURE;
		return false;
	}

	ShadowDepthUniforms depthUniforms{};
	ShadowReceiverUniforms receiverUniforms{};
	float cameraView[16]{};
	float cameraNear = 0.0f;
	float cameraRange = 0.0f;
	shadowReplayVertices_.clear();
	std::vector<GEFrameShadowVertex> &casterGeometry = shadowReplayVertices_;
	const ShaderLanguageDesc &language = draw_->GetShaderLanguageDesc();
	if (!BuildShadowMatrices(scene, virtualLight,
		receiverUniforms.cameraViewProj, cameraView, receiverUniforms.lightViewProj,
		&cameraNear, &cameraRange, shadowAzimuthDegrees, shadowElevationDegrees,
		shadowRangeScale, shadowVerticalScale, shadowMapSize_,
		language.viewportYSign[0] != '\0' && language.shaderLanguage != ShaderLanguage::HLSL_D3D11,
		casterGeometry, receiverUniforms.inverseCameraViewProj, &shadowDiagnostics_)) {
		shadowDiagnostics_.status = FrameEffectsShadowStatus::MATRIX_FAILURE;
		return false;
	}

	shadowDiagnostics_.mapResolution = shadowMapSize_;
	shadowDiagnostics_.receiverWidth = width;
	shadowDiagnostics_.receiverHeight = height;
	memcpy(depthUniforms.lightViewProj, receiverUniforms.lightViewProj, sizeof(depthUniforms.lightViewProj));
	receiverUniforms.shadowParams[0] = 1.0f;
	receiverUniforms.shadowParams[1] = 0.0f;
	receiverUniforms.shadowParams[2] = std::clamp(g_Config.fFrameEffectsShadowDepthBias, 0.0001f, 0.02f);
	receiverUniforms.shadowParams[3] = std::clamp(filterRadius, 1.0f, 5.0f) / (float)shadowMapSize_;
	receiverUniforms.cameraParams[0] = scene.ViewportZScale() * (1.0f / 65536.0f);
	receiverUniforms.cameraParams[1] = scene.ViewportZCenter() * (1.0f / 65536.0f);
	receiverUniforms.cameraParams[2] = scene.DepthFar();
	receiverUniforms.cameraParams[3] = scene.DepthReversed() ? 1.0f : 0.0f;

	INFO_LOG(Log::G3D, "FrameEffects shadows: casterTriangles=%u casterVertices=%u map=%dx%d receiver=%dx%d depthSource=game",
		(unsigned)(casterGeometry.size() / 3), (unsigned)casterGeometry.size(), shadowMapSize_, width, height);

	Draw::RenderPassInfo depthPass{};
	depthPass.color = Draw::RPAction::CLEAR;
	depthPass.depth = Draw::RPAction::CLEAR;
	depthPass.stencil = Draw::RPAction::DONT_CARE;
	depthPass.clearColor = 0xFFFFFFFFu;
	depthPass.clearDepth = 1.0f;
	depthPass.clearStencil = 0;
	depthPass.tag = "FrameEffectsShadowDepth";
	draw_->BindFramebufferAsRenderTarget(shadowMap_, depthPass, depthPass.tag);
	draw_->SetViewport({ 0.0f, 0.0f, (float)shadowMapSize_, (float)shadowMapSize_, 0.0f, 1.0f });
	draw_->SetScissorRect(0, 0, shadowMapSize_, shadowMapSize_);
	draw_->BindPipeline(shadowDepthPipeline_);
	draw_->UpdateDynamicUniformBuffer(&depthUniforms, sizeof(depthUniforms));
	draw_->DrawUP(casterGeometry.data(), (int)casterGeometry.size());
	shadowDiagnostics_.depthPassSubmitted = true;
	draw_->Invalidate(InvalidationFlags::CACHED_RENDER_STATE);

	// Use the original depth attachment to shade every visible receiver, including
	// characters and objects whose meshes are not included in the caster set.
	draw_->BindFramebufferAsTexture(source, 0, Draw::Aspect::DEPTH_BIT, -1);
	draw_->BindFramebufferAsTexture(shadowMap_, 1, Draw::Aspect::COLOR_BIT, -1);
	Draw::SamplerState *shadowSamplers[2] = { shadowMapSampler_, shadowMapSampler_ };
	draw_->BindSamplerStates(0, 2, shadowSamplers);
	Draw::RenderPassInfo maskPass{};
	maskPass.color = Draw::RPAction::CLEAR;
	maskPass.depth = Draw::RPAction::DONT_CARE;
	maskPass.stencil = Draw::RPAction::DONT_CARE;
	maskPass.clearColor = 0;
	maskPass.clearDepth = 1.0f;
	maskPass.clearStencil = 0;
	maskPass.tag = "FrameEffectsShadowReceiversFromGameDepth";
	draw_->BindFramebufferAsRenderTarget(shadowMask_, maskPass, maskPass.tag);
	draw_->SetViewport({ 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f });
	draw_->SetScissorRect(0, 0, width, height);
	draw_->BindPipeline(shadowReceiverPipeline_);
	draw_->UpdateDynamicUniformBuffer(&receiverUniforms, sizeof(receiverUniforms));
	const FrameEffectsVertex receiverQuad[4] = {
		{ -1.0f, -1.0f, 0.0f, 0.0f },
		{  1.0f, -1.0f, 1.0f, 0.0f },
		{ -1.0f,  1.0f, 0.0f, 1.0f },
		{  1.0f,  1.0f, 1.0f, 1.0f },
	};
	draw_->DrawUP(receiverQuad, 4);
	shadowDiagnostics_.receiverPassSubmitted = true;
	shadowDiagnostics_.status = FrameEffectsShadowStatus::SHADOW_MAP_READY;
	draw_->Invalidate(InvalidationFlags::CACHED_RENDER_STATE);
	return true;
}

void FrameEffects::Prepare(bool contactShadows, bool temporalAA, bool motionBlur) {
	// Keep startup and frame-boundary preparation free of optional shader creation.
	// In particular, some mobile GLES drivers are sensitive to pipeline creation
	// before a real game framebuffer is active. Process() already creates the shadow
	// depth/receiver pipelines only after it has a valid scene, sampleable depth source,
	// and bounded targets; temporal pipelines are likewise created only when requested
	// for an actual presented frame.
	(void)contactShadows;
	(void)temporalAA;
	(void)motionBlur;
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
	ReleaseShadowTargets();
	shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
	ReleaseObject(pipeline_);
	ReleaseObject(sampler_);
	ReleaseObject(shadowDepthPipeline_);
	ReleaseObject(shadowReceiverPipeline_);
	ReleaseObject(shadowReceiverReversePipeline_);
	ReleaseObject(shadowMapSampler_);
	shadowReplayVertices_.clear();
	shadowReplayVertices_.shrink_to_fit();
	pipelineAttempted_ = false;
	samplerAttempted_ = false;
	shadowPipelineAttempted_ = false;
	draw_ = nullptr;
}

void FrameEffects::DeviceRestore(Draw::DrawContext *draw) {
	draw_ = draw;
	pipelineAttempted_ = false;
	samplerAttempted_ = false;
	shadowPipelineAttempted_ = false;
	targetAllocationFailed_ = false;
	shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
	shadowTargetFailedWidth_ = shadowTargetFailedHeight_ = 0;
	Reset();
}

void FrameEffects::Reset() {
	historyValid_ = false;
	writeIndex_ = 0;
	lastOutputIndex_ = 0;
	lastProcessedFrame_ = -1;
}

Draw::Framebuffer *FrameEffects::Process(Draw::Framebuffer *source, bool contactShadows, bool temporalAA, bool motionBlur, bool videoPlaying, const GEFrameScene *scene, int frameNumber, float shadowStrength, float shadowDistancePixels, float shadowAzimuthDegrees, float shadowElevationDegrees, float shadowRangeScale, int shadowMapResolution, float shadowVerticalScale) {
	const float shadowFilterRadius = std::clamp(shadowDistancePixels, 1.0f, 5.0f);
	shadowDiagnostics_ = {};
	shadowDiagnostics_.enabled = contactShadows;
	shadowDiagnostics_.status = contactShadows ? FrameEffectsShadowStatus::WAITING_FOR_SCENE : FrameEffectsShadowStatus::DISABLED;
	if (contactShadows && scene) {
		shadowDiagnostics_.depthReversed = scene->DepthReversed();
		shadowDiagnostics_.depthFar = scene->DepthFar();
		shadowDiagnostics_.geometryOverflow = scene->ShadowGeometryOverflowed();
		shadowDiagnostics_.capturedDraws = scene->ShadowGeometryDraws();
		shadowDiagnostics_.hardwareCaptureDraws = scene->ShadowGeometryHardwareDraws();
		shadowDiagnostics_.softwareCaptureDraws = scene->ShadowGeometrySoftwareDraws();
		shadowDiagnostics_.hardwareTransformDraws = scene->HardwareTransformDraws();
		shadowDiagnostics_.softwareTransformBatches = scene->SoftwareTransformBatches();
		shadowDiagnostics_.capturedVertices = scene->ShadowGeometryVertices();
		shadowDiagnostics_.capturedIndices = scene->ShadowGeometryIndices();
		shadowDiagnostics_.captureBytes = scene->ShadowGeometryBytes();
		shadowDiagnostics_.cameraGroup = scene->SelectedCameraGroup();
		shadowDiagnostics_.cameraGroupCount = scene->CameraGroupCount();
		shadowDiagnostics_.cameraTriangleScore = scene->SelectedCameraScore();
		shadowDiagnostics_.cameraGroupOverflow = scene->CameraGroupLimitExceeded();
		shadowDiagnostics_.replayCandidates = scene->ShadowReplayCandidates();
		shadowDiagnostics_.rejectedSkinned = scene->ShadowReplayRejectedSkinned();
		shadowDiagnostics_.rejectedClipped = scene->ShadowReplayRejectedClipped();
		shadowDiagnostics_.rejectedState = scene->ShadowReplayRejectedState();
		shadowDiagnostics_.rejectedPrimitive = scene->ShadowReplayRejectedPrimitive();
		shadowDiagnostics_.rejectedMaterial = scene->ShadowReplayRejectedMaterial();
		shadowDiagnostics_.renderTargetWidth = scene->RenderTargetWidth();
		shadowDiagnostics_.renderTargetHeight = scene->RenderTargetHeight();
		shadowDiagnostics_.renderTargetOffsetX = scene->RenderTargetOffsetX();
		shadowDiagnostics_.renderTargetOffsetY = scene->RenderTargetOffsetY();
		shadowDiagnostics_.viewportXScale = scene->ViewportXScale();
		shadowDiagnostics_.viewportXCenter = scene->ViewportXCenter();
		shadowDiagnostics_.viewportYScale = scene->ViewportYScale();
		shadowDiagnostics_.viewportYCenter = scene->ViewportYCenter();
		shadowDiagnostics_.viewportZScale = scene->ViewportZScale();
		shadowDiagnostics_.viewportZCenter = scene->ViewportZCenter();
		shadowDiagnostics_.rasterOffsetX = scene->RasterOffsetX();
		shadowDiagnostics_.rasterOffsetY = scene->RasterOffsetY();
		shadowDiagnostics_.nonBufferedFlip = scene->NonBufferedFlip();
		shadowDiagnostics_.preRotation = scene->PreRotation();
		shadowDiagnostics_.displayRotation = scene->DisplayRotationValue();
	}
	if (!source || !draw_) {
		if (contactShadows)
			shadowDiagnostics_.status = FrameEffectsShadowStatus::UNSUPPORTED_SOURCE;
		return source;
	}

	// Log before checking depth support/target allocation. A game with a usable draw
	// stream but an unsupported depth path still needs to appear in the census.
	if (contactShadows && scene && (lastSceneStatsLogFrame_ < 0 || frameNumber < lastSceneStatsLogFrame_ || frameNumber - lastSceneStatsLogFrame_ >= 1800)) {
		INFO_LOG(Log::G3D, "FrameEffects scene census: lightMask=0x%X depthStable=%d viewProjStable=%d viewProjInvertible=%d viewportStable=%d directionalLight3D=%d shadowPreflightReady=%d capturedGeometry=%d geometryOverflow=%d shadowGeometryDraws=%u shadowGeometryVertices=%u shadowGeometryIndices=%u shadowGeometryBytes=%u drawBatches=%u 3DBatches=%u hardwareTransformDraws=%u shadowReplayCandidates=%u shadowRejectSkinned=%u shadowRejectClipped=%u shadowRejectState=%u shadowRejectPrimitive=%u shadowRejectMaterial=%u softwareTransformBatches=%u throughModeBatches=%u skinnedBatches=%u elements=%u",
			scene->LightMask(), scene->HasStableDepthConvention() ? 1 : 0,
			scene->HasStableViewProjection() ? 1 : 0, scene->HasInvertibleViewProjection() ? 1 : 0,
			scene->HasStableViewport() ? 1 : 0, scene->HasDirectional3DLight() ? 1 : 0,
			scene->ShadowReplayPreflightReady() ? 1 : 0, scene->HasShadowGeometry() ? 1 : 0,
			scene->ShadowGeometryOverflowed() ? 1 : 0, scene->ShadowGeometryDraws(),
			scene->ShadowGeometryVertices(), scene->ShadowGeometryIndices(), scene->ShadowGeometryBytes(),
			scene->SubmittedDrawBatches(), scene->ThreeDDrawBatches(), scene->HardwareTransformDraws(),
			scene->ShadowReplayCandidates(), scene->ShadowReplayRejectedSkinned(), scene->ShadowReplayRejectedClipped(),
			scene->ShadowReplayRejectedState(), scene->ShadowReplayRejectedPrimitive(), scene->ShadowReplayRejectedMaterial(),
			scene->SoftwareTransformBatches(), scene->ThroughModeBatches(),
			scene->SkinnedDrawBatches(), scene->SubmittedElements());
		lastSceneStatsLogFrame_ = frameNumber;
	}
	if (videoPlaying || source->MultiSampleLevel() != 0 || source->Layers() != 1) {
		if (contactShadows)
			shadowDiagnostics_.status = FrameEffectsShadowStatus::UNSUPPORTED_SOURCE;
		ReleaseTargets();
		ReleaseShadowTargets();
		shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
		return source;
	}
	const Draw::DeviceCaps &caps = draw_->GetDeviceCaps();
	if (contactShadows && (!source->HasDepthStencil() || !caps.textureDepthSupported)) {
		shadowDiagnostics_.status = FrameEffectsShadowStatus::UNSUPPORTED_SOURCE;
		contactShadows = false;
	}
	const int width = source->Width();
	const int height = source->Height();
	if (contactShadows) {
		if (SafeModeActive()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::SAFE_MODE;
		} else if (!caps.fragmentShaderFullPrecisionFloat) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::UNSUPPORTED_PRECISION;
		} else if (!scene) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::MISSING_SCENE;
		} else if (!scene->HasStableViewProjection()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::MISSING_CAMERA;
		} else if (!scene->HasStableViewport()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::MISSING_VIEWPORT;
		} else if (!scene->HasStableRenderTarget()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::MISSING_RENDER_TARGET;
		} else if (!scene->HasStableDepthConvention()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::INVALID_DEPTH_CONVENTION;
		} else if (!scene->HasStableRasterState()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::MISSING_RASTER_STATE;
		} else if (scene->CameraGroupLimitExceeded()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::CAMERA_GROUP_LIMIT;
		} else if (scene->ShadowGeometryOverflowed()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::GEOMETRY_OVERFLOW;
		} else if (!scene->HasShadowGeometry()) {
			shadowDiagnostics_.status = FrameEffectsShadowStatus::NO_GEOMETRY;
		}
	}
	bool useShadows = contactShadows && caps.fragmentShaderFullPrecisionFloat && caps.textureDepthSupported && source->HasDepthStencil() &&
		scene && !scene->CameraGroupLimitExceeded() && !scene->ShadowGeometryOverflowed() && scene->HasShadowGeometry() && scene->HasStableViewProjection() &&
		scene->HasStableViewport() && scene->HasStableRenderTarget() && scene->HasStableDepthConvention() && scene->HasStableRasterState();
	const bool useTemporal = temporalAA || motionBlur;
	if (useShadows && useTemporal) {
		if (shadowFallbackWidth_ == width && shadowFallbackHeight_ == height) {
			// This resolution already failed the combined allocation once. Do not retry
			// the shadow-composite intermediate on every frame while temporal-only is active.
			useShadows = false;
		} else {
			shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
		}
	} else {
		shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
	}
	if (useShadows && !RenderShadowMap(source, *scene, width, height, shadowFilterRadius,
		shadowAzimuthDegrees, shadowElevationDegrees, shadowRangeScale, shadowMapResolution, shadowVerticalScale))
		useShadows = false;
	// Preserve a same-resolution allocation-failure latch so a low-memory device
	// doesn't attempt the same framebuffer allocation on every emulated frame.
	if (!contactShadows)
		ReleaseShadowTargets();
	if (!useShadows && !useTemporal) {
		ReleaseTargets();
		shadowFallbackWidth_ = shadowFallbackHeight_ = 0;
		return source;
	}
	int requiredTargets = useTemporal ? (useShadows ? 3 : 2) : 1;
	const float effectiveShadowStrength = std::clamp(shadowStrength, 0.0f, 1.0f);
	if (!EnsurePipeline()) {
		if (useShadows)
			shadowDiagnostics_.status = FrameEffectsShadowStatus::COMPOSITE_PIPELINE_FAILURE;
		Reset();
		if (useShadows)
			ReleaseShadowTargets();
		return source;
	}
	if (!EnsureTargets(width, height, requiredTargets)) {
		if (useShadows)
			shadowDiagnostics_.status = FrameEffectsShadowStatus::COMPOSITE_TARGET_FAILURE;
		// On memory-constrained devices, preserve temporal processing when the combined
		// shadow + temporal target set is too expensive. Shadows are the optional part.
		if (useShadows && useTemporal) {
			shadowFallbackWidth_ = width;
			shadowFallbackHeight_ = height;
			WARN_LOG(Log::G3D, "FrameEffects: shadow/temporal targets unavailable; retrying temporal effects without shadows");
			useShadows = false;
			ReleaseShadowTargets();
			requiredTargets = 2;
			if (!EnsureTargets(width, height, requiredTargets)) {
				Reset();
				return source;
			}
		} else {
			Reset();
			ReleaseShadowTargets();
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

	// Both passes share one pipeline, but use separate targets. Temporal clipping
	// therefore sees the already shaded source neighbors from the shadow-composited frame.
	auto drawPass = [&](Draw::Framebuffer *input, Draw::Framebuffer *output, Draw::Framebuffer *shadowMaskInput,
		Draw::Framebuffer *historyInput, float passShadowStrength, float temporalStrength,
		float motionBlurStrength, bool historyValid, float effectMode) {
		const FrameEffectsUniforms uniforms{
			1.0f / (float)width, 1.0f / (float)height,
			passShadowStrength, temporalStrength, motionBlurStrength,
			historyValid ? 1.0f : 0.0f, effectMode, 0.0f,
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
		draw_->BindFramebufferAsTexture(shadowMaskInput ? shadowMaskInput : input, 1, Draw::Aspect::COLOR_BIT, -1);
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
		drawPass(source, shadowTarget, shadowMask_, nullptr, effectiveShadowStrength, 0.0f, 0.0f, false, 0.0f);
		shadowDiagnostics_.compositeSubmitted = true;
		shadowDiagnostics_.status = FrameEffectsShadowStatus::COMPOSITED;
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
			useHistory, 1.0f);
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
