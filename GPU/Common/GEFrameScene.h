#pragma once

#include <cmath>

#include "Common/CommonTypes.h"
#include "GPU/ge_constants.h"

// Fixed-size snapshot of PSP GE lights for the optional screen-space contact effect.
// This deliberately stores no guest geometry: the current effect samples the existing
// GPU depth attachment, so copying decoded vertices would add CPU/RAM cost without use.
struct GEFrameSceneLight {
	float screenVector[2]{};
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
		hardwareTransformCandidates_ = 0;
		softwareTransformBatches_ = 0;
		throughModeBatches_ = 0;
		skinnedDrawBatches_ = 0;
		submittedVertices_ = 0;
		depthConventionCaptured_ = false;
		depthConventionValid_ = true;
		depthReversed_ = false;
		depthFar_ = 1.0f;
		depthScale_ = 1.0f;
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

	// Lightweight census of draw batches suitable for later shadow-map replay.
	// A hardware-transform candidate is not yet a proven shadow caster: clipping and
	// backend-specific fallbacks can still move it to the software path.
	void CaptureDraw(bool throughMode, bool hardwareTransformCandidate, bool skinned, int vertexCount) {
		if (!captureLights_)
			return;
		++submittedDrawBatches_;
		if (throughMode) {
			++throughModeBatches_;
		} else if (hardwareTransformCandidate) {
			++threeDDrawBatches_;
			++hardwareTransformCandidates_;
		} else {
			++threeDDrawBatches_;
			++softwareTransformBatches_;
		}
		if (skinned)
			++skinnedDrawBatches_;
		if (vertexCount > 0)
			submittedVertices_ += (u32)vertexCount;
	}

	u32 SubmittedDrawBatches() const { return submittedDrawBatches_; }
	u32 ThreeDDrawBatches() const { return threeDDrawBatches_; }
	u32 HardwareTransformCandidates() const { return hardwareTransformCandidates_; }
	u32 SoftwareTransformBatches() const { return softwareTransformBatches_; }
	u32 ThroughModeBatches() const { return throughModeBatches_; }
	u32 SkinnedDrawBatches() const { return skinnedDrawBatches_; }
	u32 SubmittedVertices() const { return submittedVertices_; }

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
			if (!current.enabled || !current.screenVectorValid)
				continue;
			if (preferredLight_ < 0 || (current.directional && !lights_[preferredLight_].directional))
				preferredLight_ = candidate;
		}
	}

private:
	bool enabled_ = false;
	bool captureLights_ = false;
	bool depthConventionCaptured_ = false;
	bool depthConventionValid_ = true;
	bool depthReversed_ = false;
	float depthFar_ = 1.0f;
	float depthScale_ = 1.0f;
	u32 lightMask_ = 0;
	int preferredLight_ = -1;
	u32 submittedDrawBatches_ = 0;
	u32 threeDDrawBatches_ = 0;
	u32 hardwareTransformCandidates_ = 0;
	u32 softwareTransformBatches_ = 0;
	u32 throughModeBatches_ = 0;
	u32 skinnedDrawBatches_ = 0;
	u32 submittedVertices_ = 0;
	GEFrameSceneLight lights_[MAX_LIGHTS]{};
};
