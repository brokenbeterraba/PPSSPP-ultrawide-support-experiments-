#pragma once

#include "Common/CommonTypes.h"
#include "GPU/ge_constants.h"

// Fixed-size snapshot of PSP GE lights for the optional screen-space contact effect.
// This deliberately stores no guest geometry: the current effect samples the existing
// GPU depth attachment, so copying decoded vertices would add CPU/RAM cost without use.
struct GEFrameSceneLight {
	float screenVector[2]{};
	u32 type = 0;
	bool enabled = false;
	bool directional = false;
	bool screenVectorIsPosition = false;
	bool screenVectorValid = false;
};

class GEFrameScene {
public:
	static constexpr int MAX_LIGHTS = 4;

	void BeginFrame(bool enabled) {
		enabled_ = enabled;
		lightMask_ = 0;
		preferredLight_ = -1;
		for (GEFrameSceneLight &light : lights_)
			light = {};
	}

	bool Enabled() const {
		return enabled_;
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

	void CaptureLight(int index, const GEFrameSceneLight &light) {
		if (!enabled_ || index < 0 || index >= MAX_LIGHTS)
			return;

		lights_[index] = light;
		if (light.enabled)
			lightMask_ |= 1u << index;
		else
			lightMask_ &= ~(1u << index);

		// Prefer a directional light because its projected direction is useful over
		// the whole frame; point/spot lights are only a screen-space approximation.
		if (light.enabled && light.screenVectorValid && preferredLight_ < 0)
			preferredLight_ = index;
		if (light.enabled && light.screenVectorValid && light.directional && preferredLight_ >= 0 &&
			!lights_[preferredLight_].directional)
			preferredLight_ = index;
	}

private:
	bool enabled_ = false;
	u32 lightMask_ = 0;
	int preferredLight_ = -1;
	GEFrameSceneLight lights_[MAX_LIGHTS]{};
};
