#pragma once

#include <cmath>
#include <cstring>
#include <cstddef>
#include <vector>

#include "Common/CommonTypes.h"
#include "GPU/ge_constants.h"

// Per-frame PSP GE scene snapshot for the optional directional shadow-map pass.
// It stores only a bounded subset of opaque hardware-transformed geometry in world space;
// all guest memory and backend transient buffers are released from the capture path.
struct GEFrameShadowVertex {
	float position[3]{};
};

struct GEFrameShadowDraw {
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
		shadowVertices_.clear();
		shadowIndices_.clear();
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
		const float absScale = viewportZScale < 0.0f ? -viewportZScale : viewportZScale;
		if (!captureLights_ || !std::isfinite(viewportZScale) || !std::isfinite(viewportZCenter) || absScale < 1.0f) {
			depthConventionValid_ = false;
			return;
		}
		const bool reversed = viewportZScale < 0.0f;
		const float scale = 32767.5f / absScale;
		const float rawFar = (viewportZCenter + viewportZScale) / 65535.0f;
		if (!std::isfinite(scale) || !std::isfinite(rawFar) || rawFar < 0.0f || rawFar > 1.0f) {
			depthConventionValid_ = false;
			return;
		}
		const float farDepth = reversed ? 1.0f - rawFar : rawFar;
		if (!depthConventionCaptured_) {
			depthReversed_ = reversed;
			depthScale_ = scale;
			depthFar_ = farDepth;
			depthConventionCaptured_ = true;
		} else if (depthReversed_ != reversed || std::fabs(depthScale_ - scale) > 0.001f ||
			std::fabs(depthFar_ - farDepth) > 0.001f) {
			depthConventionValid_ = false;
		}
	}

	void CaptureViewport(float xScale, float xCenter, float yScale, float yCenter) {
		if (!captureLights_ || !std::isfinite(xScale) || !std::isfinite(xCenter) ||
			!std::isfinite(yScale) || !std::isfinite(yCenter) ||
			std::fabs(xScale) < 0.0001f || std::fabs(yScale) < 0.0001f) {
			viewportStable_ = false;
			return;
		}
		if (!viewportCaptured_) {
			viewportXScale_ = xScale;
			viewportXCenter_ = xCenter;
			viewportYScale_ = yScale;
			viewportYCenter_ = yCenter;
			viewportCaptured_ = true;
		} else if (std::fabs(viewportXScale_ - xScale) > 0.001f ||
			std::fabs(viewportXCenter_ - xCenter) > 0.001f ||
			std::fabs(viewportYScale_ - yScale) > 0.001f ||
			std::fabs(viewportYCenter_ - yCenter) > 0.001f) {
			viewportStable_ = false;
		}
	}

	bool HasStableViewport() const {
		return viewportCaptured_ && viewportStable_;
	}

	void CaptureRenderTarget(int width, int height, int offsetX, int offsetY) {
		if (!captureLights_ || width <= 0 || height <= 0) {
			renderTargetStable_ = false;
			return;
		}
		if (!renderTargetCaptured_) {
			renderTargetWidth_ = width;
			renderTargetHeight_ = height;
			renderTargetOffsetX_ = offsetX;
			renderTargetOffsetY_ = offsetY;
			renderTargetCaptured_ = true;
		} else if (renderTargetWidth_ != width || renderTargetHeight_ != height ||
			renderTargetOffsetX_ != offsetX || renderTargetOffsetY_ != offsetY) {
			renderTargetStable_ = false;
		}
	}

	bool HasStableRenderTarget() const {
		return renderTargetCaptured_ && renderTargetStable_;
	}
	int RenderTargetWidth() const { return renderTargetWidth_; }
	int RenderTargetHeight() const { return renderTargetHeight_; }
	int RenderTargetOffsetX() const { return renderTargetOffsetX_; }
	int RenderTargetOffsetY() const { return renderTargetOffsetY_; }

	float ViewportXScale() const { return viewportXScale_; }
	float ViewportXCenter() const { return viewportXCenter_; }
	float ViewportYScale() const { return viewportYScale_; }
	float ViewportYCenter() const { return viewportYCenter_; }

	void CaptureViewProjection(const float *view, const float *projection) {
		if (!captureLights_ || !view || !projection)
			return;
		for (int i = 0; i < 12; ++i) {
			if (!std::isfinite(view[i])) {
				viewProjectionStable_ = false;
				return;
			}
		}
		for (int i = 0; i < 16; ++i) {
			if (!std::isfinite(projection[i])) {
				viewProjectionStable_ = false;
				return;
			}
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
			projection[2] * (projection[4] * (projection[9] * projection[15] - projection[11] * projection[13]) -
			projection[5] * (projection[8] * projection[15] - projection[11] * projection[12]) +
			projection[7] * (projection[8] * projection[13] - projection[9] * projection[12])) -
			projection[3] * (projection[4] * (projection[9] * projection[14] - projection[10] * projection[13]) -
			projection[5] * (projection[8] * projection[14] - projection[10] * projection[12]) +
			projection[6] * (projection[8] * projection[13] - projection[9] * projection[12]));
		if (!std::isfinite(viewDet) || !std::isfinite(projDet) || std::fabs(viewDet) < 0.00000001f || std::fabs(projDet) < 0.000000000001f)
			viewProjectionInvertible_ = false;

		if (!viewProjectionCaptured_) {
			for (int i = 0; i < 12; ++i)
				viewMatrix_[i] = view[i];
			for (int i = 0; i < 16; ++i)
				projectionMatrix_[i] = projection[i];
			viewProjectionCaptured_ = true;
			return;
		}
		for (int i = 0; i < 12; ++i) {
			if (std::fabs(viewMatrix_[i] - view[i]) > 0.0001f)
				viewProjectionStable_ = false;
		}
		for (int i = 0; i < 16; ++i) {
			if (std::fabs(projectionMatrix_[i] - projection[i]) > 0.0001f)
				viewProjectionStable_ = false;
		}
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

	// Diagnostic summary of scene state. The actual shadow pass additionally requires
	// bounded geometry captured after the backend has queued each eligible triangle draw.
	bool ShadowReplayPreflightReady() const {
		return shadowReplayCandidates_ > 0 && HasStableDepthConvention() &&
			HasStableViewProjection() && HasInvertibleViewProjection() && HasDirectional3DLight();
	}

	// Lightweight census of draw batches; geometry capture below is stricter than
	// these counters and is the only source used by the actual light-space passes.
	void CaptureDraw(bool throughMode, bool hardwareTransform, bool skinned, bool alphaTest, bool alphaBlend,
		bool colorTest, bool clearMode, bool stencilTest, bool antiAlias, bool clipSpecialState, bool trianglePrimitive, int submittedElements) {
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

		// Conservative first-pass eligibility: triangles only, HW transform, no clip-special state,
		// skinning, alpha/color/stencil tests, blending, AA, or clear-mode behavior.
		if (!throughMode && hardwareTransform) {
			if (skinned) {
				++shadowReplayRejectedSkinned_;
			} else if (clipSpecialState) {
				++shadowReplayRejectedClipped_;
			} else if (alphaTest || alphaBlend || colorTest || clearMode || stencilTest || antiAlias) {
				++shadowReplayRejectedState_;
			} else if (!trianglePrimitive) {
				++shadowReplayRejectedPrimitive_;
			} else {
				++shadowReplayCandidates_;
			}
		}
	}

	// Keep a bounded copy of eligible opaque hardware-transformed geometry. Vertices
	// are converted to world space at capture time so later passes do not depend on
	// the lifetime of PPSSPP's transient decoded/push buffers or per-draw GE matrices.
	bool CaptureShadowGeometry(const u8 *decoded, u32 vertexCount, u32 stride, u32 positionOffset,
		const u16 *indices, u32 indexCount, const float *worldMatrix) {
		constexpr size_t kMaxShadowGeometryBytes = 4 * 1024 * 1024;
		constexpr size_t kMaxShadowDraws = 1024;
		if (!captureLights_ || shadowGeometryOverflow_ || !decoded || !indices || !worldMatrix ||
			vertexCount < 3 || vertexCount > 65535 || positionOffset > stride || stride - positionOffset < sizeof(float) * 3 ||
			indexCount < 3 || indexCount % 3 != 0)
			return false;
		if (shadowDraws_.size() >= kMaxShadowDraws) {
			// Never render a silently truncated shadow map after exhausting the draw table.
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
		draw.firstVertex = shadowVertices_.size();
		draw.vertexCount = vertexCount;
		draw.firstIndex = shadowIndices_.size();
		draw.indexCount = indexCount;
		shadowVertices_.reserve(shadowVertices_.size() + vertexCount);
		shadowIndices_.reserve(shadowIndices_.size() + indexCount);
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
		return true;
	}

	const std::vector<GEFrameShadowVertex> &ShadowVertices() const { return shadowVertices_; }
	const std::vector<u16> &ShadowIndices() const { return shadowIndices_; }
	const std::vector<GEFrameShadowDraw> &ShadowDraws() const { return shadowDraws_; }
	bool HasShadowGeometry() const { return !shadowDraws_.empty() && !shadowGeometryOverflow_; }
	u32 ShadowGeometryDraws() const { return (u32)shadowDraws_.size(); }
	u32 ShadowGeometryVertices() const { return (u32)shadowVertices_.size(); }
	u32 ShadowGeometryIndices() const { return (u32)shadowIndices_.size(); }
	u32 ShadowGeometryBytes() const { return (u32)shadowGeometryBytes_; }
	bool ShadowGeometryOverflowed() const { return shadowGeometryOverflow_; }

	u32 SubmittedDrawBatches() const { return submittedDrawBatches_; }
	u32 ThreeDDrawBatches() const { return threeDDrawBatches_; }
	u32 HardwareTransformDraws() const { return hardwareTransformDraws_; }
	u32 ShadowReplayCandidates() const { return shadowReplayCandidates_; }
	u32 ShadowReplayRejectedSkinned() const { return shadowReplayRejectedSkinned_; }
	u32 ShadowReplayRejectedClipped() const { return shadowReplayRejectedClipped_; }
	u32 ShadowReplayRejectedState() const { return shadowReplayRejectedState_; }
	u32 ShadowReplayRejectedPrimitive() const { return shadowReplayRejectedPrimitive_; }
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
	bool enabled_ = false;
	bool captureLights_ = false;
	bool viewportCaptured_ = false;
	bool viewportStable_ = true;
	float viewportXScale_ = 0.0f;
	float viewportXCenter_ = 0.0f;
	float viewportYScale_ = 0.0f;
	float viewportYCenter_ = 0.0f;
	bool renderTargetCaptured_ = false;
	bool renderTargetStable_ = true;
	int renderTargetWidth_ = 0;
	int renderTargetHeight_ = 0;
	int renderTargetOffsetX_ = 0;
	int renderTargetOffsetY_ = 0;
	size_t shadowGeometryBytes_ = 0;
	bool shadowGeometryOverflow_ = false;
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
	u32 softwareTransformBatches_ = 0;
	u32 throughModeBatches_ = 0;
	u32 skinnedDrawBatches_ = 0;
	u32 submittedElements_ = 0;
	GEFrameSceneLight lights_[MAX_LIGHTS]{};
};
