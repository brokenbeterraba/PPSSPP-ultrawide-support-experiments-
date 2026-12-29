#pragma once

#include "Common/GPU/thin3d.h"
#include "GPU/Common/GEFrameScene.h"

// Optional GPU-resident display effects, independent of the legacy user post-shader chain.
class FrameEffects {
public:
	explicit FrameEffects(Draw::DrawContext *draw) : draw_(draw) {}
	~FrameEffects();

	FrameEffects(const FrameEffects &) = delete;
	FrameEffects &operator=(const FrameEffects &) = delete;

	void DeviceLost();
	void DeviceRestore(Draw::DrawContext *draw);
	void Reset();

	Draw::Framebuffer *Process(Draw::Framebuffer *source, bool contactShadows, bool temporalAA, bool motionBlur, bool videoPlaying, const GEFrameScene *scene);

private:
	bool EnsurePipeline();
	bool EnsureTargets(int width, int height, bool needHistory);
	void ReleaseTargets();

	Draw::DrawContext *draw_ = nullptr;
	Draw::Pipeline *pipeline_ = nullptr;
	Draw::SamplerState *sampler_ = nullptr;
	Draw::Framebuffer *targets_[2]{};
	int width_ = 0;
	int height_ = 0;
	int writeIndex_ = 0;
	bool historyValid_ = false;
	Draw::Framebuffer *historySource_ = nullptr;
};
