#pragma once

#include <cmath>
#include <cstring>
#include <cstddef>
#include <vector>

#include "Common/CommonTypes.h"
#include "GPU/ge_constants.h"

// Per-frame PSP GE scene snapshot for the virtual-light shadow-map pass.
// It stores a bounded subset of ordinary 3D triangle geometry in world space; material
// alpha/blend state is intentionally ignored by the independent shadow renderer.
struct GEFrameShadowVertex {
	float position[3]{};
};

struct GEFrameShadowDraw {
	u32 cameraGroup = 0;
	size_t firstVertex = 0;
	size_t vertexCount = 0;
	size_t firstIndex = 0;
	size_t indexCount = 0;
};

struct GEFrameSceneLight {
	float screenVector[2]{};
	float geDirection[3]{};
	float viewDirection[3]{};
	bool direction3DValid = false;
	bool enabled = false;
	bool directional = false;
	bool screenVectorIsPosition = false;
	bool screenVectorValid = false;
};

struct GEFrameSceneCameraSnapshot {
	float viewMatrix[12]{};
	float projectionMatrix[16]{};
	bool viewportCaptured = false;
	bool viewportStable = true;
	float viewportXScale = 0.0f;
	float viewportXCenter = 0.0f;
	float viewportYScale = 0.0f;
	float viewportYCenter = 0.0f;
	bool rasterStateCaptured = false;
	bool rasterStateStable = true;
	float rasterOffsetX = 0.0f;
	float rasterOffsetY = 0.0f;
	bool nonBufferedFlip = false;
	bool preRotation = false;
	int displayRotation = 0;
	bool renderTargetCaptured = false;
	bool renderTargetStable = true;
	u32 renderTargetColorAddress = 0;
	u32 renderTargetDepthAddress = 0;
	int renderTargetWidth = 0;
	int renderTargetHeight = 0;
	int renderTargetOffsetX = 0;
	int renderTargetOffsetY = 0;
	bool depthConventionCaptured = false;
	bool depthConventionValid = true;
	bool depthReversed = false;
	float depthFar = 1.0f;
	float depthScale = 1.0f;
	float viewportZScale = 0.0f;
	float viewportZCenter = 0.0f;
	u64 triangleScore = 0;

	bool HasCompleteState() const {
		return viewportCaptured && viewportStable && rasterStateCaptured && rasterStateStable &&
			renderTargetCaptured && renderTargetStable && depthConventionCaptured && depthConventionValid;
	}
};
class GEFrameScene {
public:
	static constexpr int MAX_LIGHTS = 4;

	void BeginFrame(bool enabled, bool captureLights) {
		enabled_ = enabled;
		captureLights_ = enabled && captureLights;
		lightMask_ = 0;
		preferredLight_ = -1;
		submittedDrawBatches_ = 0;
		threeDDrawBatches_ = 0;
		hardwareTransformDraws_ = 0;
		shadowReplayCandidates_ = 0;
		shadowReplayRejectedSkinned_ = 0;
		shadowReplayRejectedClipped_ = 0;
		shadowReplayRejectedState_ = 0;
		shadowReplayRejectedPrimitive_ = 0;
		shadowReplayRejectedMaterial_ = 0;
		softwareTransformBatches_ = 0;
		throughModeBatches_ = 0;
		skinnedDrawBatches_ = 0;
		submittedElements_ = 0;
		depthConventionCaptured_ = false;
		depthConventionValid_ = true;
		viewProjectionCaptured_ = false;
		viewProjectionStable_ = true;
		viewProjectionInvertible_ = true;
		depthReversed_ = false;
		depthFar_ = 1.0f;
		depthScale_ = 1.0f;
		viewportZScale_ = 0.0f;
		viewportZCenter_ = 0.0f;
		rasterStateCaptured_ = false;
		rasterOffsetX_ = rasterOffsetY_ = 0.0f;
		nonBufferedFlip_ = false;
		preRotation_ = false;
		displayRotation_ = 0;
		viewportCaptured_ = false;
		viewportStable_ = true;
		viewportXScale_ = viewportYScale_ = 0.0f;
		viewportXCenter_ = viewportYCenter_ = 0.0f;
		renderTargetCaptured_ = false;
		renderTargetStable_ = true;
		renderTargetWidth_ = renderTargetHeight_ = 0;
		renderTargetOffsetX_ = renderTargetOffsetY_ = 0;
		shadowGeometryBytes_ = 0;
		shadowGeometryOverflow_ = false;
		shadowGeometryHardwareDraws_ = 0;
		shadowGeometrySoftwareDraws_ = 0;
		shadowVertices_.clear();
		shadowIndices_.clear();
		cameraSnapshots_.clear();
		activeCameraSnapshot_ = -1;
		selectedCameraSnapshot_ = -1;
		selectedCameraScore_ = 0;
		cameraGroupLimitExceeded_ = false;
		shadowDraws_.clear();
		for (GEFrameSceneLight &light : lights_)
			light = {};
	}

	bool Enabled() const {
		return enabled_;
	}

	bool CapturesLights() const {
		return captureLights_;
	}

	void CaptureDepthConvention(float viewportZScale, float viewportZCenter) {
	if (!captureLights_ || activeCameraSnapshot_ < 0)
		return;
	GEFrameSceneCameraSnapshot &camera = cameraSnapshots_[activeCameraSnapshot_];
	const float absScale = std::fabs(viewportZScale);
	// Initial zero/uninitialized PSP Z registers must not poison this camera group.
	if (!std::isfinite(viewportZScale) || !std::isfinite(viewportZCenter) || absScale < 1.0f)
		return;
	const bool reversed = viewportZScale < 0.0f;
	const float scale = 32767.5f / absScale;
	const float nearDepth = (viewportZCenter - viewportZScale) / 65536.0f;
	const float farDepth = (viewportZCenter + viewportZScale) / 65536.0f;
	if (!std::isfinite(scale) || !std::isfinite(nearDepth) || !std::isfinite(farDepth) ||
		nearDepth < 0.0f || nearDepth > 1.0f || farDepth < 0.0f || farDepth > 1.0f) {
		camera.depthConventionValid = false;
		UpdateSelectedCamera();
		return;
	}
	if (!camera.depthConventionCaptured) {
		camera.depthReversed = reversed;
		camera.depthScale = scale;
		camera.depthFar = farDepth;
		camera.viewportZScale = viewportZScale;
		camera.viewportZCenter = viewportZCenter;
		camera.depthConventionCaptured = true;
	} else if (camera.depthReversed != reversed || std::fabs(camera.depthScale - scale) > 0.001f ||
		std::fabs(camera.depthFar - farDepth) > 0.001f ||
		std::fabs(camera.viewportZScale - viewportZScale) > 0.01f ||
		std::fabs(camera.viewportZCenter - viewportZCenter) > 0.01f) {
		camera.depthConventionValid = false;
	}
	UpdateSelectedCamera();
}

void CaptureRasterState(float rasterOffsetX, float rasterOffsetY, bool nonBufferedFlip,
	bool preRotation, int displayRotation) {
	if (!captureLights_ || activeCameraSnapshot_ < 0 ||
		!std::isfinite(rasterOffsetX) || !std::isfinite(rasterOffsetY))
		return;
	if (preRotation && (displayRotation < 0 || displayRotation > 3))
		return;
	GEFrameSceneCameraSnapshot &camera = cameraSnapshots_[activeCameraSnapshot_];
	if (!camera.rasterStateCaptured) {
		camera.rasterOffsetX = rasterOffsetX;
		camera.rasterOffsetY = rasterOffsetY;
		camera.nonBufferedFlip = nonBufferedFlip;
		camera.preRotation = preRotation;
		camera.displayRotation = displayRotation;
		camera.rasterStateCaptured = true;
	} else if (std::fabs(camera.rasterOffsetX - rasterOffsetX) > 0.01f ||
		std::fabs(camera.rasterOffsetY - rasterOffsetY) > 0.01f ||
		camera.nonBufferedFlip != nonBufferedFlip || camera.preRotation != preRotation ||
		camera.displayRotation != displayRotation) {
		camera.rasterStateStable = false;
	}
	UpdateSelectedCamera();
}

void CaptureViewport(float xScale, float xCenter, float yScale, float yCenter) {
	if (!captureLights_ || activeCameraSnapshot_ < 0 ||
		!std::isfinite(xScale) || !std::isfinite(xCenter) ||
		!std::isfinite(yScale) || !std::isfinite(yCenter) ||
		std::fabs(xScale) < 0.0001f || std::fabs(yScale) < 0.0001f)
		return;
	GEFrameSceneCameraSnapshot &camera = cameraSnapshots_[activeCameraSnapshot_];
	if (!camera.viewportCaptured) {
		camera.viewportXScale = xScale;
		camera.viewportXCenter = xCenter;
		camera.viewportYScale = yScale;
		camera.viewportYCenter = yCenter;
		camera.viewportCaptured = true;
	} else if (std::fabs(camera.viewportXScale - xScale) > 0.01f ||
		std::fabs(camera.viewportXCenter - xCenter) > 0.01f ||
		std::fabs(camera.viewportYScale - yScale) > 0.01f ||
		std::fabs(camera.viewportYCenter - yCenter) > 0.01f) {
		camera.viewportStable = false;
	}
	UpdateSelectedCamera();
}

bool HasStableViewport() const {
		return viewportCaptured_ && viewportStable_;
	}

	void CaptureRenderTarget(int width, int height, int offsetX, int offsetY) {
	if (!captureLights_ || activeCameraSnapshot_ < 0 || width <= 0 || height <= 0)
		return;
	GEFrameSceneCameraSnapshot &camera = cameraSnapshots_[activeCameraSnapshot_];
	if (!camera.renderTargetCaptured) {
		camera.renderTargetWidth = width;
		camera.renderTargetHeight = height;
		camera.renderTargetOffsetX = offsetX;
		camera.renderTargetOffsetY = offsetY;
		camera.renderTargetCaptured = true;
	} else if (camera.renderTargetWidth != width || camera.renderTargetHeight != height ||
		camera.renderTargetOffsetX != offsetX || camera.renderTargetOffsetY != offsetY) {
		camera.renderTargetStable = false;
	}
	UpdateSelectedCamera();
}

bool HasStableRenderTarget() const {
		return renderTargetCaptured_ && renderTargetStable_;
	}

	// Queued GE draws must be flushed before changing cameras. CaptureShadowDraw is
	// called by the backend when that queue is finally submitted, so changing the
	// active camera earlier would otherwise attach old vertices to the new camera.
	bool WouldChangeActiveCamera(const float *view, const float *projection, u32 colorAddress,
		u32 depthAddress, int width, int height, int offsetX, int offsetY) const {
		if (activeCameraSnapshot_ < 0)
			return !cameraSnapshots_.empty();
		if (activeCameraSnapshot_ >= (int)cameraSnapshots_.size())
			return true;
		const GEFrameSceneCameraSnapshot &camera = cameraSnapshots_[activeCameraSnapshot_];
		if ((camera.renderTargetColorAddress & 0x3FFFFFFFu) != (colorAddress & 0x3FFFFFFFu) ||
			(camera.renderTargetDepthAddress & 0x3FFFFFFFu) != (depthAddress & 0x3FFFFFFFu))
			return true;
		if (camera.renderTargetWidth > 0 && width > 0 &&
			(camera.renderTargetWidth != width || camera.renderTargetHeight != height))
			return true;
		if (camera.renderTargetCaptured && (camera.renderTargetOffsetX != offsetX || camera.renderTargetOffsetY != offsetY))
			return true;
		if (!view || !projection)
			return true;
		for (int i = 0; i < 12; ++i) {
			if (!std::isfinite(view[i]) || std::fabs(camera.viewMatrix[i] - view[i]) > 0.001f)
				return true;
		}
		for (int i = 0; i < 16; ++i) {
			if (!std::isfinite(projection[i]) || std::fabs(camera.projectionMatrix[i] - projection[i]) > 0.001f)
				return true;
		}
		return false;
	}

	// Finalize dimensions after PPSSPP has selected the framebuffer that is actually
	// presented. GE may submit draws before its current render-target size is known.
	void CapturePresentedRenderTarget(u32 colorAddress, u32 depthAddress, int width, int height) {
		if (!captureLights_ || width <= 0 || height <= 0)
			return;
		const u32 normalizedColor = colorAddress & 0x3FFFFFFFu;
		const u32 normalizedDepth = depthAddress & 0x3FFFFFFFu;
		bool matched = false;
		for (GEFrameSceneCameraSnapshot &camera : cameraSnapshots_) {
			const bool sameTarget = (camera.renderTargetColorAddress & 0x3FFFFFFFu) == normalizedColor &&
				(camera.renderTargetDepthAddress & 0x3FFFFFFFu) == normalizedDepth;
			if (!sameTarget) {
				// The receiver pass samples the depth attachment of the presented source.
				// Never pair it with geometry recorded from another framebuffer/camera.
				camera.renderTargetStable = false;
				continue;
			}
			if (camera.renderTargetCaptured &&
				(camera.renderTargetWidth != width || camera.renderTargetHeight != height)) {
				// Do not silently mix two target sizes into one camera/depth snapshot.
				camera.renderTargetStable = false;
			} else {
				camera.renderTargetWidth = width;
				camera.renderTargetHeight = height;
				camera.renderTargetCaptured = true;
			}
			matched = true;
		}
		if (!matched) {
			// A 3D scene was rendered to an auxiliary target and copied elsewhere, or
			// its PSP addresses were not resolved to the output framebuffer this frame.
			for (GEFrameSceneCameraSnapshot &camera : cameraSnapshots_)
				camera.renderTargetStable = false;
		}
		UpdateSelectedCamera();
	}
	int RenderTargetWidth() const { return renderTargetWidth_; }
	int RenderTargetHeight() const { return renderTargetHeight_; }
	int RenderTargetOffsetX() const { return renderTargetOffsetX_; }
	int RenderTargetOffsetY() const { return renderTargetOffsetY_; }

	float ViewportXScale() const { return viewportXScale_; }
	float ViewportXCenter() const { return viewportXCenter_; }
	float ViewportYScale() const { return viewportYScale_; }
	float ViewportYCenter() const { return viewportYCenter_; }
	float ViewportZScale() const { return viewportZScale_; }
	float ViewportZCenter() const { return viewportZCenter_; }
	float RasterOffsetX() const { return rasterOffsetX_; }
	float RasterOffsetY() const { return rasterOffsetY_; }
	bool NonBufferedFlip() const { return nonBufferedFlip_; }
	bool PreRotation() const { return preRotation_; }
	int DisplayRotationValue() const { return displayRotation_; }
	bool HasStableRasterState() const { return rasterStateCaptured_; }

	void CaptureViewProjection(const float *view, const float *projection, u32 renderTargetColorAddress,
	u32 renderTargetDepthAddress, int renderTargetWidth, int renderTargetHeight, int renderTargetOffsetX, int renderTargetOffsetY) {
	activeCameraSnapshot_ = -1;
	if (!captureLights_ || !view || !projection)
		return;
	for (int i = 0; i < 12; ++i) {
		if (!std::isfinite(view[i]))
			return;
	}
	for (int i = 0; i < 16; ++i) {
		if (!std::isfinite(projection[i]))
			return;
	}
	const float viewDet = view[0] * (view[4] * view[8] - view[7] * view[5]) -
		view[3] * (view[1] * view[8] - view[7] * view[2]) +
		view[6] * (view[1] * view[5] - view[4] * view[2]);
	const float projDet = projection[0] * (projection[5] * (projection[10] * projection[15] - projection[11] * projection[14]) -
		projection[6] * (projection[9] * projection[15] - projection[11] * projection[13]) +
		projection[7] * (projection[9] * projection[14] - projection[10] * projection[13])) -
		projection[1] * (projection[4] * (projection[10] * projection[15] - projection[11] * projection[14]) -
		projection[6] * (projection[8] * projection[15] - projection[11] * projection[12]) +
		projection[7] * (projection[8] * projection[14] - projection[10] * projection[12])) +
		projection[2] * (projection[4] * (projection[9] * projection[14] - projection[11] * projection[13]) -
		projection[5] * (projection[8] * projection[14] - projection[11] * projection[12]) +
		projection[7] * (projection[8] * projection[13] - projection[9] * projection[12])) -
		projection[3] * (projection[4] * (projection[9] * projection[14] - projection[10] * projection[13]) -
		projection[5] * (projection[8] * projection[13] - projection[9] * projection[12]) +
		projection[6] * (projection[8] * projection[13] - projection[9] * projection[12]));
	if (!std::isfinite(viewDet) || !std::isfinite(projDet) ||
		std::fabs(viewDet) < 0.00000001f || std::fabs(projDet) < 0.000000000001f)
		return;

	// Group draws that share the same camera matrices and framebuffer. This keeps
	// auxiliary cameras, reflections, and separate render targets from contaminating
	// the scene snapshot chosen for the shadow receiver pass.
	for (size_t index = 0; index < cameraSnapshots_.size(); ++index) {
		const GEFrameSceneCameraSnapshot &candidate = cameraSnapshots_[index];
		if (candidate.renderTargetColorAddress != renderTargetColorAddress || candidate.renderTargetDepthAddress != renderTargetDepthAddress ||
			candidate.renderTargetWidth > 0 && renderTargetWidth > 0 && (candidate.renderTargetWidth != renderTargetWidth || candidate.renderTargetHeight != renderTargetHeight) ||
			candidate.renderTargetCaptured && (candidate.renderTargetOffsetX != renderTargetOffsetX || candidate.renderTargetOffsetY != renderTargetOffsetY))
			continue;
		bool same = true;
		for (int i = 0; i < 12 && same; ++i)
			same = std::fabs(candidate.viewMatrix[i] - view[i]) <= 0.001f;
		for (int i = 0; i < 16 && same; ++i)
			same = std::fabs(candidate.projectionMatrix[i] - projection[i]) <= 0.001f;
		if (same) {
			activeCameraSnapshot_ = (int)index;
			GEFrameSceneCameraSnapshot &matched = cameraSnapshots_[index];
			if (!matched.renderTargetCaptured && renderTargetWidth > 0 && renderTargetHeight > 0) {
				matched.renderTargetWidth = renderTargetWidth;
				matched.renderTargetHeight = renderTargetHeight;
				matched.renderTargetOffsetX = renderTargetOffsetX;
				matched.renderTargetOffsetY = renderTargetOffsetY;
				matched.renderTargetCaptured = true;
			}
			UpdateSelectedCamera();
			return;
		}
	}
	if (cameraSnapshots_.size() >= MAX_CAMERA_SNAPSHOTS) {
		cameraGroupLimitExceeded_ = true;
		return;
	}
	GEFrameSceneCameraSnapshot candidate{};
	memcpy(candidate.viewMatrix, view, sizeof(candidate.viewMatrix));
	memcpy(candidate.projectionMatrix, projection, sizeof(candidate.projectionMatrix));
	candidate.renderTargetColorAddress = renderTargetColorAddress;
	candidate.renderTargetDepthAddress = renderTargetDepthAddress;
	candidate.renderTargetWidth = renderTargetWidth;
	candidate.renderTargetHeight = renderTargetHeight;
	candidate.renderTargetOffsetX = renderTargetOffsetX;
	candidate.renderTargetOffsetY = renderTargetOffsetY;
	candidate.renderTargetCaptured = renderTargetWidth > 0 && renderTargetHeight > 0;
	cameraSnapshots_.push_back(candidate);
	activeCameraSnapshot_ = (int)cameraSnapshots_.size() - 1;
}

bool HasStableViewProjection() const {
		return viewProjectionCaptured_ && viewProjectionStable_;
	}

	bool HasInvertibleViewProjection() const {
		return viewProjectionCaptured_ && viewProjectionInvertible_;
	}

	const float *ViewMatrix() const { return viewMatrix_; }
	const float *ProjectionMatrix() const { return projectionMatrix_; }

	bool HasStableDepthConvention() const {
		return depthConventionCaptured_ && depthConventionValid_;
	}

	bool DepthReversed() const {
		return depthReversed_;
	}

	float DepthFar() const {
		return depthFar_;
	}

	float DepthScale() const {
		return depthScale_;
	}

	u32 LightMask() const {
		return lightMask_;
	}

	int PreferredLightIndex() const {
		return preferredLight_;
	}

	const GEFrameSceneLight *PreferredLight() const {
		return preferredLight_ >= 0 ? &lights_[preferredLight_] : nullptr;
	}

	bool HasDirectional3DLight() const {
		for (const GEFrameSceneLight &light : lights_) {
			if (light.enabled && light.directional && light.direction3DValid)
				return true;
		}
		return false;
	}

	// Diagnostic summary for the virtual-light shadow path. The effect does not
	// require a directional light from the emulated PSP game.
	bool ShadowReplayPreflightReady() const {
		return HasShadowGeometry() && !ShadowGeometryOverflowed() && !CameraGroupLimitExceeded() && HasStableViewProjection() &&
			HasStableViewport() && HasStableRenderTarget() && HasStableDepthConvention() && HasStableRasterState();
	}

	// Lightweight census of draw batches; geometry capture below is stricter than
	// these counters and is the only source used by the actual light-space passes.
	void CaptureDraw(bool throughMode, bool hardwareTransform, bool skinned, bool skinningResolved, bool materialEligible,
		bool alphaTest, bool alphaBlend, bool colorTest, bool clearMode, bool stencilTest, bool antiAlias, bool clipSpecialState, bool trianglePrimitive, int submittedElements) {
		if (!captureLights_)
			return;
		++submittedDrawBatches_;
		if (throughMode) {
			++throughModeBatches_;
		} else if (hardwareTransform) {
			++threeDDrawBatches_;
			++hardwareTransformDraws_;
		} else {
			++threeDDrawBatches_;
			++softwareTransformBatches_;
		}
		if (skinned)
			++skinnedDrawBatches_;
		if (submittedElements > 0)
			submittedElements_ += (u32)submittedElements;
		if (activeCameraSnapshot_ >= 0 && !throughMode && !clearMode && trianglePrimitive &&
			materialEligible && (!skinned || skinningResolved) && !clipSpecialState && submittedElements > 0) {
			GEFrameSceneCameraSnapshot &camera = cameraSnapshots_[activeCameraSnapshot_];
			camera.triangleScore += (u64)submittedElements;
			UpdateSelectedCamera();
		}

		// Only admit opaque depth-writing meshes. Alpha-tested surfaces need original texture
		// alpha in the light pass; until that exists, omit them rather than making solid
		// blocks for fences, foliage, glass, and particles.
		if (!throughMode) {
			if (skinned && !skinningResolved) {
				++shadowReplayRejectedSkinned_;
			} else if (!materialEligible) {
				++shadowReplayRejectedMaterial_;
			} else if (clipSpecialState) {
				++shadowReplayRejectedClipped_;
			} else if (clearMode) {
				++shadowReplayRejectedState_;
			} else if (!trianglePrimitive) {
				++shadowReplayRejectedPrimitive_;
			} else {
				++shadowReplayCandidates_;
			}
		}
		(void)alphaTest;
		(void)alphaBlend;
		(void)colorTest;
		(void)stencilTest;
		(void)antiAlias;
	}

	// Keep a bounded copy of eligible hardware-transformed geometry. Vertices are
	// converted to world space at capture time so later passes do not depend on the
	// lifetime of PPSSPP's transient decoded/push buffers or per-draw GE matrices.
	bool CaptureShadowGeometry(const u8 *decoded, u32 vertexCount, u32 stride, u32 positionOffset,
		const u16 *indices, u32 indexCount, const float *worldMatrix, bool hardwareTransform = true) {
		constexpr size_t kMaxShadowGeometryBytes = 8 * 1024 * 1024;
		constexpr size_t kMaxShadowDraws = 2048;
		if (!captureLights_ || activeCameraSnapshot_ < 0 || shadowGeometryOverflow_ || !decoded || !indices || !worldMatrix ||
			vertexCount < 3 || vertexCount > 65535 || positionOffset > stride || stride - positionOffset < sizeof(float) * 3 ||
			indexCount < 3 || indexCount % 3 != 0)
			return false;
		if (shadowDraws_.size() >= kMaxShadowDraws) {
			// Stop adding geometry, but keep the already captured subset usable for this frame.
			shadowGeometryOverflow_ = true;
			return false;
		}
		const size_t bytes = (size_t)vertexCount * sizeof(GEFrameShadowVertex) + (size_t)indexCount * sizeof(u16) + sizeof(GEFrameShadowDraw);
		if (bytes > kMaxShadowGeometryBytes - shadowGeometryBytes_) {
			shadowGeometryOverflow_ = true;
			return false;
		}
		for (int i = 0; i < 12; ++i) {
			if (!std::isfinite(worldMatrix[i]))
				return false;
		}
		for (u32 i = 0; i < indexCount; ++i) {
			if (indices[i] >= vertexCount)
				return false;
		}
		for (u32 i = 0; i < vertexCount; ++i) {
			float position[3];
			memcpy(position, decoded + (size_t)i * stride + positionOffset, sizeof(position));
			const float x = worldMatrix[0] * position[0] + worldMatrix[3] * position[1] + worldMatrix[6] * position[2] + worldMatrix[9];
			const float y = worldMatrix[1] * position[0] + worldMatrix[4] * position[1] + worldMatrix[7] * position[2] + worldMatrix[10];
			const float z = worldMatrix[2] * position[0] + worldMatrix[5] * position[1] + worldMatrix[8] * position[2] + worldMatrix[11];
			if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
				return false;
		}
		GEFrameShadowDraw draw{};
		draw.cameraGroup = (u32)activeCameraSnapshot_;
		draw.firstVertex = shadowVertices_.size();
		draw.vertexCount = vertexCount;
		draw.firstIndex = shadowIndices_.size();
		draw.indexCount = indexCount;
		// Let std::vector grow geometrically. Reserving the exact new size for every
		// draw would repeatedly reallocate/copy the full capture on scenes with many
		// small batches, adding avoidable CPU overhead on mobile devices.
		for (u32 i = 0; i < vertexCount; ++i) {
			float position[3];
			memcpy(position, decoded + (size_t)i * stride + positionOffset, sizeof(position));
			GEFrameShadowVertex vertex{};
			vertex.position[0] = worldMatrix[0] * position[0] + worldMatrix[3] * position[1] + worldMatrix[6] * position[2] + worldMatrix[9];
			vertex.position[1] = worldMatrix[1] * position[0] + worldMatrix[4] * position[1] + worldMatrix[7] * position[2] + worldMatrix[10];
			vertex.position[2] = worldMatrix[2] * position[0] + worldMatrix[5] * position[1] + worldMatrix[8] * position[2] + worldMatrix[11];
			shadowVertices_.push_back(vertex);
		}
		shadowIndices_.insert(shadowIndices_.end(), indices, indices + indexCount);
		shadowDraws_.push_back(draw);
		shadowGeometryBytes_ += bytes;
		if (hardwareTransform)
			++shadowGeometryHardwareDraws_;
		else
			++shadowGeometrySoftwareDraws_;
		return true;
	}

	const std::vector<GEFrameShadowVertex> &ShadowVertices() const { return shadowVertices_; }
	const std::vector<u16> &ShadowIndices() const { return shadowIndices_; }
	const std::vector<GEFrameShadowDraw> &ShadowDraws() const { return shadowDraws_; }
	bool HasShadowGeometry() const {
		if (selectedCameraSnapshot_ < 0)
			return false;
		for (const GEFrameShadowDraw &draw : shadowDraws_) {
			if (draw.cameraGroup == (u32)selectedCameraSnapshot_)
				return true;
		}
		return false;
	}
	u32 ShadowGeometryDraws() const { return (u32)shadowDraws_.size(); }
	u32 ShadowGeometryVertices() const { return (u32)shadowVertices_.size(); }
	u32 ShadowGeometryIndices() const { return (u32)shadowIndices_.size(); }
	u32 ShadowGeometryBytes() const { return (u32)shadowGeometryBytes_; }
	u32 ShadowGeometryHardwareDraws() const { return shadowGeometryHardwareDraws_; }
	u32 ShadowGeometrySoftwareDraws() const { return shadowGeometrySoftwareDraws_; }
	bool ShadowGeometryOverflowed() const { return shadowGeometryOverflow_; }
	bool CameraGroupLimitExceeded() const { return cameraGroupLimitExceeded_; }
	int SelectedCameraGroup() const { return selectedCameraSnapshot_; }
	u32 CameraGroupCount() const { return (u32)cameraSnapshots_.size(); }
	u32 SelectedCameraScore() const { return selectedCameraScore_ > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)selectedCameraScore_; }

	u32 SubmittedDrawBatches() const { return submittedDrawBatches_; }
	u32 ThreeDDrawBatches() const { return threeDDrawBatches_; }
	u32 HardwareTransformDraws() const { return hardwareTransformDraws_; }
	u32 ShadowReplayCandidates() const { return shadowReplayCandidates_; }
	u32 ShadowReplayRejectedSkinned() const { return shadowReplayRejectedSkinned_; }
	u32 ShadowReplayRejectedClipped() const { return shadowReplayRejectedClipped_; }
	u32 ShadowReplayRejectedState() const { return shadowReplayRejectedState_; }
	u32 ShadowReplayRejectedPrimitive() const { return shadowReplayRejectedPrimitive_; }
	u32 ShadowReplayRejectedMaterial() const { return shadowReplayRejectedMaterial_; }
	u32 SoftwareTransformBatches() const { return softwareTransformBatches_; }
	u32 ThroughModeBatches() const { return throughModeBatches_; }
	u32 SkinnedDrawBatches() const { return skinnedDrawBatches_; }
	u32 SubmittedElements() const { return submittedElements_; }

	void CaptureLight(int index, const GEFrameSceneLight &light) {
		if (!captureLights_ || index < 0 || index >= MAX_LIGHTS)
			return;

		lights_[index] = light;
		if (light.enabled)
			lightMask_ |= 1u << index;
		else
			lightMask_ &= ~(1u << index);

		// Recompute the preferred light so changes later in the frame cannot leave
		// a stale light selected after it is disabled or loses a valid projection.
		preferredLight_ = -1;
		for (int candidate = 0; candidate < MAX_LIGHTS; ++candidate) {
			const GEFrameSceneLight &current = lights_[candidate];
			// The implemented shadow-map camera supports directional lights. A light
			// pointing straight toward/away from the camera is still valid even when
			// its old screen-space XY projection was zero.
			if (current.enabled && current.directional && current.direction3DValid) {
				preferredLight_ = candidate;
				break;
			}
		}
	}

private:
	static constexpr size_t MAX_CAMERA_SNAPSHOTS = 16;

	void ClearSelectedCameraSnapshot() {
		selectedCameraSnapshot_ = -1;
		selectedCameraScore_ = 0;
		viewProjectionCaptured_ = false;
		viewProjectionStable_ = true;
		viewProjectionInvertible_ = true;
		viewportCaptured_ = false;
		viewportStable_ = true;
		renderTargetCaptured_ = false;
		renderTargetStable_ = true;
		rasterStateCaptured_ = false;
		depthConventionCaptured_ = false;
		depthConventionValid_ = true;
	}

	void UpdateSelectedCamera() {
		int bestIndex = -1;
		u64 bestScore = 0;
		for (size_t index = 0; index < cameraSnapshots_.size(); ++index) {
			const GEFrameSceneCameraSnapshot &candidate = cameraSnapshots_[index];
			if (candidate.HasCompleteState() && candidate.triangleScore > bestScore) {
				bestIndex = (int)index;
				bestScore = candidate.triangleScore;
			}
		}
		if (bestIndex < 0) {
			if (selectedCameraSnapshot_ >= 0)
				ClearSelectedCameraSnapshot();
			return;
		}
		const GEFrameSceneCameraSnapshot &camera = cameraSnapshots_[bestIndex];
		selectedCameraSnapshot_ = bestIndex;
		selectedCameraScore_ = camera.triangleScore;
		memcpy(viewMatrix_, camera.viewMatrix, sizeof(viewMatrix_));
		memcpy(projectionMatrix_, camera.projectionMatrix, sizeof(projectionMatrix_));
		viewProjectionCaptured_ = true;
		viewProjectionStable_ = true;
		viewProjectionInvertible_ = true;
		viewportCaptured_ = camera.viewportCaptured;
		viewportStable_ = camera.viewportStable;
		viewportXScale_ = camera.viewportXScale;
		viewportXCenter_ = camera.viewportXCenter;
		viewportYScale_ = camera.viewportYScale;
		viewportYCenter_ = camera.viewportYCenter;
		rasterStateCaptured_ = camera.rasterStateCaptured;
		rasterOffsetX_ = camera.rasterOffsetX;
		rasterOffsetY_ = camera.rasterOffsetY;
		nonBufferedFlip_ = camera.nonBufferedFlip;
		preRotation_ = camera.preRotation;
		displayRotation_ = camera.displayRotation;
		renderTargetCaptured_ = camera.renderTargetCaptured;
		renderTargetStable_ = camera.renderTargetStable;
		renderTargetWidth_ = camera.renderTargetWidth;
		renderTargetHeight_ = camera.renderTargetHeight;
		renderTargetOffsetX_ = camera.renderTargetOffsetX;
		renderTargetOffsetY_ = camera.renderTargetOffsetY;
		depthConventionCaptured_ = camera.depthConventionCaptured;
		depthConventionValid_ = camera.depthConventionValid;
		depthReversed_ = camera.depthReversed;
		depthFar_ = camera.depthFar;
		depthScale_ = camera.depthScale;
		viewportZScale_ = camera.viewportZScale;
		viewportZCenter_ = camera.viewportZCenter;
	}

	std::vector<GEFrameSceneCameraSnapshot> cameraSnapshots_;
	int activeCameraSnapshot_ = -1;
	int selectedCameraSnapshot_ = -1;
	u64 selectedCameraScore_ = 0;
	bool cameraGroupLimitExceeded_ = false;

	bool enabled_ = false;
	bool captureLights_ = false;
	bool viewportCaptured_ = false;
	bool viewportStable_ = true;
	float viewportXScale_ = 0.0f;
	float viewportXCenter_ = 0.0f;
	float viewportYScale_ = 0.0f;
	float viewportYCenter_ = 0.0f;
	float viewportZScale_ = 0.0f;
	float viewportZCenter_ = 0.0f;
	bool rasterStateCaptured_ = false;
	float rasterOffsetX_ = 0.0f;
	float rasterOffsetY_ = 0.0f;
	bool nonBufferedFlip_ = false;
	bool preRotation_ = false;
	int displayRotation_ = 0;
	bool renderTargetCaptured_ = false;
	bool renderTargetStable_ = true;
	int renderTargetWidth_ = 0;
	int renderTargetHeight_ = 0;
	int renderTargetOffsetX_ = 0;
	int renderTargetOffsetY_ = 0;
	size_t shadowGeometryBytes_ = 0;
	bool shadowGeometryOverflow_ = false;
	u32 shadowGeometryHardwareDraws_ = 0;
	u32 shadowGeometrySoftwareDraws_ = 0;
	std::vector<GEFrameShadowVertex> shadowVertices_;
	std::vector<u16> shadowIndices_;
	std::vector<GEFrameShadowDraw> shadowDraws_;
	bool depthConventionCaptured_ = false;
	bool depthConventionValid_ = true;
	bool viewProjectionCaptured_ = false;
	bool viewProjectionStable_ = true;
	bool viewProjectionInvertible_ = true;
	float viewMatrix_[12]{};
	float projectionMatrix_[16]{};
	bool depthReversed_ = false;
	float depthFar_ = 1.0f;
	float depthScale_ = 1.0f;
	u32 lightMask_ = 0;
	int preferredLight_ = -1;
	u32 submittedDrawBatches_ = 0;
	u32 threeDDrawBatches_ = 0;
	u32 hardwareTransformDraws_ = 0;
	u32 shadowReplayCandidates_ = 0;
	u32 shadowReplayRejectedSkinned_ = 0;
	u32 shadowReplayRejectedClipped_ = 0;
	u32 shadowReplayRejectedState_ = 0;
	u32 shadowReplayRejectedPrimitive_ = 0;
	u32 shadowReplayRejectedMaterial_ = 0;
	u32 softwareTransformBatches_ = 0;
	u32 throughModeBatches_ = 0;
	u32 skinnedDrawBatches_ = 0;
	u32 submittedElements_ = 0;
	GEFrameSceneLight lights_[MAX_LIGHTS]{};
};
