#pragma once

#include <vector>

#include "Common/GPU/thin3d.h"
// GetSysDirectory() and DIRECTORY_DUMP, used by FrameEffects.cpp.
#include "Core/Util/PathUtil.h"
#include "GPU/Common/GEFrameScene.h"

enum class FrameEffectsShadowStatus {
	DISABLED,
	WAITING_FOR_SCENE,
	SAFE_MODE,
	UNSUPPORTED_BACKEND,
	UNSUPPORTED_SOURCE,
	UNSUPPORTED_PRECISION,
	MISSING_SCENE,
	MISSING_CAMERA,
	MISSING_VIEWPORT,
	MISSING_RENDER_TARGET,
	MISSING_RASTER_STATE,
	INVALID_DEPTH_CONVENTION,
	NO_GEOMETRY,
	GEOMETRY_OVERFLOW,
	CAMERA_GROUP_LIMIT,
	MATRIX_FAILURE,
	PIPELINE_FAILURE,
	TARGET_FAILURE,
	COMPOSITE_PIPELINE_FAILURE,
	COMPOSITE_TARGET_FAILURE,
	SHADOW_MAP_READY,
	COMPOSITED,
};

struct FrameEffectsShadowDiagnostics {
	FrameEffectsShadowStatus status = FrameEffectsShadowStatus::DISABLED;
	bool enabled = false;
	bool depthReversed = false;
	bool geometryOverflow = false;
	bool depthPassSubmitted = false;
	bool receiverPassSubmitted = false;
	bool compositeSubmitted = false;
	u32 capturedDraws = 0;
	u32 hardwareCaptureDraws = 0;
	u32 softwareCaptureDraws = 0;
	u32 hardwareTransformDraws = 0;
	u32 softwareTransformBatches = 0;
	u32 capturedVertices = 0;
	u32 capturedIndices = 0;
	u32 captureBytes = 0;
	u32 replayCandidates = 0;
	u32 rejectedSkinned = 0;
	u32 rejectedClipped = 0;
	u32 rejectedState = 0;
	u32 rejectedPrimitive = 0;
	u32 rejectedMaterial = 0;
	u32 clippedTrianglesAccepted = 0;
	u32 clippedTrianglesRejected = 0;
	int renderTargetWidth = 0;
	int renderTargetHeight = 0;
	int renderTargetOffsetX = 0;
	int renderTargetOffsetY = 0;
	int receiverWidth = 0;
	int receiverHeight = 0;
	int mapResolution = 0;
	int cameraGroup = -1;
	u32 cameraGroupCount = 0;
	u32 cameraTriangleScore = 0;
	bool cameraGroupOverflow = false;
	float viewportXScale = 0.0f;
	float viewportXCenter = 0.0f;
	float viewportYScale = 0.0f;
	float viewportYCenter = 0.0f;
	float viewportZScale = 0.0f;
	float viewportZCenter = 0.0f;
	float rasterOffsetX = 0.0f;
	float rasterOffsetY = 0.0f;
	bool nonBufferedFlip = false;
	bool preRotation = false;
	int displayRotation = 0;
	float depthFar = 1.0f;
	float cameraNear = 0.0f;
	float cameraRange = 0.0f;
	float cameraPosition[3]{};
	float lightDirection[3]{};
	float lightBoundsMin[3]{};
	float lightBoundsMax[3]{};
};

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
	FrameEffectsShadowDiagnostics GetShadowDiagnostics() const { return shadowDiagnostics_; }

	Draw::Framebuffer *Process(Draw::Framebuffer *source, bool contactShadows, bool temporalAA, bool motionBlur, bool videoPlaying, const GEFrameScene *scene, int frameNumber, float shadowStrength, float shadowDistancePixels, float shadowAzimuthDegrees, float shadowElevationDegrees, float shadowRangeScale, int shadowMapResolution, float shadowVerticalScale);

private:
	bool EnsurePipeline();
	bool EnsureTargets(int width, int height, int targetCount);
	void ReleaseTargets();

	bool EnsureShadowPipelines();
	bool EnsureShadowTargets(int width, int height, int requestedMapSize);
	bool RenderShadowMap(Draw::Framebuffer *source, const GEFrameScene &scene, int width, int height, float filterRadius, float shadowAzimuthDegrees, float shadowElevationDegrees, float shadowRangeScale, int requestedMapSize, float shadowVerticalScale);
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
	FrameEffectsShadowDiagnostics shadowDiagnostics_{};
	std::vector<GEFrameShadowVertex> shadowReplayVertices_;
};
