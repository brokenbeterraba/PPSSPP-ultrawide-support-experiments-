#pragma once

#include "Common/GPU/thin3d.h"
// GetSysDirectory() and DIRECTORY_DUMP, used by FrameEffects.cpp.
#include "Core/Util/PathUtil.h"
#include "GPU/Common/GEFrameScene.h"

// Optional GPU-resident display effects, independent of the legacy user post-shader chain.
class FrameEffects {
public:
	explicit FrameEffects(Draw::DrawContext *draw) : draw_(draw) {}

	// Process-wide crash recovery shared by all FrameEffects instances.
	static bool SafeModeActive();
	static bool SafeModeCanBeCleared();
	static bool RecoverCrashGuard();
	static bool ClearSafeMode();
	static void UpdateCrashGuard(bool effectsActive);
	static void ClearCrashGuard();
	~FrameEffects();

	FrameEffects(const FrameEffects &) = delete;
	FrameEffects &operator=(const FrameEffects &) = delete;

	void DeviceLost();
	void DeviceRestore(Draw::DrawContext *draw);
	void Reset();
	void Prepare(bool contactShadows, bool temporalAA, bool motionBlur);

	Draw::Framebuffer *Process(Draw::Framebuffer *source, bool contactShadows, bool temporalAA, bool motionBlur, bool videoPlaying, const GEFrameScene *scene, int frameNumber, float shadowStrength, float shadowDistancePixels, float shadowAzimuthDegrees, float shadowElevationDegrees, float shadowRangeScale, int shadowMapResolution, float shadowVerticalScale);

private:
	bool EnsurePipeline();
	bool EnsureTargets(int width, int height, int targetCount);
	void ReleaseTargets();

	bool EnsureShadowPipelines();
	bool EnsureShadowTargets(int width, int height, int requestedMapSize);
	bool RenderShadowMap(const GEFrameScene &scene, int width, int height, float filterRadius, float shadowAzimuthDegrees, float shadowElevationDegrees, float shadowRangeScale, int requestedMapSize, float shadowVerticalScale);
	void ReleaseShadowTargets();

	Draw::DrawContext *draw_ = nullptr;
	Draw::Pipeline *pipeline_ = nullptr;
	Draw::SamplerState *sampler_ = nullptr;
	Draw::Pipeline *shadowDepthPipeline_ = nullptr;
	Draw::Pipeline *shadowReceiverPipeline_ = nullptr;
	Draw::Pipeline *shadowReceiverReversePipeline_ = nullptr;
	Draw::SamplerState *shadowMapSampler_ = nullptr;
	Draw::Framebuffer *shadowMap_ = nullptr;
	Draw::Framebuffer *shadowMask_ = nullptr;
	int shadowMapSize_ = 0;
	int shadowMaskWidth_ = 0;
	int shadowMaskHeight_ = 0;
	bool shadowPipelineAttempted_ = false;
	int shadowTargetFailedWidth_ = 0;
	int shadowTargetFailedHeight_ = 0;
	int shadowTargetFailedMapSize_ = 0;
	// Temporal history ping-pong targets plus a separate intermediate for the
	// shadow pass when both shadowing and temporal effects are enabled.
	Draw::Framebuffer *targets_[3]{};
	int targetCount_ = 0;
	int width_ = 0;
	int height_ = 0;
	int writeIndex_ = 0;
	int lastOutputIndex_ = 0;
	int lastProcessedFrame_ = -1;
	bool historyValid_ = false;
	bool pipelineAttempted_ = false;
	bool samplerAttempted_ = false;
	bool targetAllocationFailed_ = false;
	int failedTargetWidth_ = 0;
	int failedTargetHeight_ = 0;
	int failedTargetCount_ = 0;
	int shadowFallbackWidth_ = 0;
	int shadowFallbackHeight_ = 0;
	int lastSceneStatsLogFrame_ = -1;
};
