#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "Common/CommonTypes.h"
#include "GPU/ge_constants.h"

// Bounded, per-PSP-frame record of the Geometry Engine (GE) work submitted to the
// shared draw engine. Geometry is captured only while a new frame effect is enabled.
struct GEFrameSceneVertex {
	float x;
	float y;
	float z;
};

struct GEFrameSceneLight {
	float positionOrDirection[3]{};
	float spotDirection[3]{};
	float attenuation[3]{};
	float screenVector[2]{};
	float diffuse[3]{};
	float cutoff = 0.0f;
	float spotExponent = 0.0f;
	u32 type = 0;
	bool enabled = false;
	bool screenVectorIsPosition = false;
};

struct GEFrameSceneBatch {
	u32 firstVertex = 0;
	u32 vertexCount = 0;
	u32 firstIndex = 0;
	u32 indexCount = 0;
};

struct GEFrameSceneDraw {
	u32 vertexAddress = 0;
	u32 indexAddress = 0;
	u32 vertexType = 0;
	u32 vertexCount = 0;
	u32 framebufferAddress = 0;
	u32 textureAddress = 0;
	u32 vertexStart = 0;
	u32 indexStart = 0;
	u32 indexCount = 0;
	u32 batchIndex = 0xFFFFFFFF;
	u32 lightMask = 0;
	u32 primitive = 0;
	bool throughMode = false;
	bool lightingEnabled = false;
	float worldMatrix[12]{};
};

class GEFrameScene {
public:
	static constexpr u32 INVALID_DRAW = 0xFFFFFFFF;
	static constexpr size_t MAX_DRAWS = 256;
	static constexpr size_t MAX_BATCHES = 64;
	static constexpr size_t MAX_VERTICES = 16384;
	static constexpr size_t MAX_INDICES = 32768;

	void BeginFrame(bool enabled, bool captureGeometry = true) {
		enabled_ = enabled;
		captureGeometry_ = enabled && captureGeometry;
		++frameNumber_;
		draws_.clear();
		batches_.clear();
		vertices_.clear();
		indices_.clear();
		currentDecodedVertices_.clear();
		currentBatchFirstDraw_ = INVALID_DRAW;
		droppedDraws_ = 0;
		droppedGeometryBatches_ = 0;
		cameraValid_ = false;
		lightMask_ = 0;
		preferredLight_ = -1;
		std::memset(viewProjection_, 0, sizeof(viewProjection_));
		std::memset(viewMatrix_, 0, sizeof(viewMatrix_));
		std::memset(projectionMatrix_, 0, sizeof(projectionMatrix_));
		for (GEFrameSceneLight &light : lights_)
			light = {};
		if (enabled_) {
			// Allocate once and retain capacity between frames. No allocation is done
			// for every draw, and capture has hard per-frame limits.
			draws_.reserve(MAX_DRAWS);
			batches_.reserve(MAX_BATCHES);
			vertices_.reserve(MAX_VERTICES);
			indices_.reserve(MAX_INDICES);
			currentDecodedVertices_.reserve(MAX_VERTICES);
		}
	}

	bool Enabled() const {
		return enabled_;
	}

	u32 FrameNumber() const {
		return frameNumber_;
	}

	u32 DrawCount() const {
		return (u32)draws_.size();
	}

	u32 DroppedDrawCount() const {
		return droppedDraws_;
	}

	u32 DroppedGeometryBatchCount() const {
		return droppedGeometryBatches_;
	}

	bool HasCamera() const {
		return cameraValid_;
	}

	const float *ViewProjection() const {
		return viewProjection_;
	}

	const float *ViewMatrix() const {
		return viewMatrix_;
	}

	const float *ProjectionMatrix() const {
		return projectionMatrix_;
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

	const GEFrameSceneLight &Light(int index) const {
		return lights_[index];
	}

	const std::vector<GEFrameSceneDraw> &Draws() const {
		return draws_;
	}

	const std::vector<GEFrameSceneBatch> &Batches() const {
		return batches_;
	}

	const std::vector<GEFrameSceneVertex> &Vertices() const {
		return vertices_;
	}

	const std::vector<u16> &Indices() const {
		return indices_;
	}

	u32 RecordDraw(const GEFrameSceneDraw &draw) {
		if (!enabled_)
			return INVALID_DRAW;
		if (draws_.size() >= MAX_DRAWS) {
			++droppedDraws_;
			return INVALID_DRAW;
		}
		if (currentBatchFirstDraw_ == INVALID_DRAW)
			currentBatchFirstDraw_ = (u32)draws_.size();
		draws_.push_back(draw);
		return (u32)draws_.size() - 1;
	}

	void SetDrawIndexRange(u32 drawIndex, u32 firstIndex, u32 indexCount, u32 vertexStart) {
		if (drawIndex >= draws_.size())
			return;
		draws_[drawIndex].indexStart = firstIndex;
		draws_[drawIndex].indexCount = indexCount;
		draws_[drawIndex].vertexStart = vertexStart;
	}

	void CaptureCamera(const float viewProjection[16], const float view[12], const float projection[16]) {
		if (!enabled_)
			return;
		std::memcpy(viewProjection_, viewProjection, sizeof(viewProjection_));
		std::memcpy(viewMatrix_, view, sizeof(viewMatrix_));
		std::memcpy(projectionMatrix_, projection, sizeof(projectionMatrix_));
		cameraValid_ = true;
	}

	void CaptureLight(int index, const GEFrameSceneLight &light) {
		if (!enabled_ || index < 0 || index >= 4)
			return;
		lights_[index] = light;
		if (light.enabled)
			lightMask_ |= 1u << index;
		else
			lightMask_ &= ~(1u << index);

		// Prefer a screen-projectable light. Directional lights work across the whole
		// screen; point/spot lights can use their projected screen position as an
		// approximation until a full light-space shadow map is replayed.
		if (light.enabled && preferredLight_ < 0)
			preferredLight_ = index;
		if (light.enabled && light.type == 0 && preferredLight_ >= 0 && lights_[preferredLight_].type != 0)
			preferredLight_ = index;
	}

	void CaptureDecodedVertices(u32 firstVertex, const u8 *decoded, u32 count, u32 stride, u32 positionOffset) {
		if (!captureGeometry_ || !decoded || count == 0 || firstVertex >= MAX_VERTICES || count > MAX_VERTICES - firstVertex)
			return;
		const size_t wanted = (size_t)firstVertex + count;
		if (currentDecodedVertices_.size() < wanted)
			currentDecodedVertices_.resize(wanted);
		for (u32 i = 0; i < count; ++i) {
			const float *position = (const float *)(decoded + (size_t)i * stride + positionOffset);
			GEFrameSceneVertex &out = currentDecodedVertices_[firstVertex + i];
			out.x = position[0];
			out.y = position[1];
			out.z = position[2];
		}
	}

	// Called after the shared index generator has expanded PSP strips/fans/rectangles.
	// Indices refer to the matching decoded-vertex batch, so the captured geometry can
	// later be replayed by a shadow-depth pass without decoding guest memory again.
	u32 CaptureCurrentBatch(const u16 *indices, u32 indexCount) {
		if (!captureGeometry_ || currentBatchFirstDraw_ == INVALID_DRAW)
			return 0xFFFFFFFF;
		const bool validVertices = !currentDecodedVertices_.empty() &&
			currentDecodedVertices_.size() <= MAX_VERTICES;
		const bool validIndices = indices && indexCount > 0 && indexCount <= MAX_INDICES;
		if (!validVertices || !validIndices || batches_.size() >= MAX_BATCHES ||
			vertices_.size() + currentDecodedVertices_.size() > MAX_VERTICES ||
			indices_.size() + indexCount > MAX_INDICES) {
			++droppedGeometryBatches_;
			for (u32 i = currentBatchFirstDraw_; i < draws_.size(); ++i)
				draws_[i].batchIndex = INVALID_DRAW;
			currentDecodedVertices_.clear();
			currentBatchFirstDraw_ = INVALID_DRAW;
			return 0xFFFFFFFF;
		}

		GEFrameSceneBatch batch{};
		batch.firstVertex = (u32)vertices_.size();
		batch.vertexCount = (u32)currentDecodedVertices_.size();
		batch.firstIndex = (u32)indices_.size();
		batch.indexCount = indexCount;
		vertices_.insert(vertices_.end(), currentDecodedVertices_.begin(), currentDecodedVertices_.end());
		for (u32 i = 0; i < indexCount; ++i)
			indices_.push_back((u16)(batch.firstVertex + indices[i]));
		batches_.push_back(batch);
		const u32 batchIndex = (u32)batches_.size() - 1;
		for (u32 i = currentBatchFirstDraw_; i < draws_.size(); ++i) {
			draws_[i].batchIndex = batchIndex;
			draws_[i].vertexStart += batch.firstVertex;
			draws_[i].indexStart += batch.firstIndex;
		}
		// Do not clear staged vertices or the draw range here. Some backends can
		// decode/submit the same deferred batch in multiple pieces; EndBatch owns
		// the single reset after the backend has consumed its final index buffer.
		return batchIndex;
	}

	void EndBatch() {
		currentDecodedVertices_.clear();
		currentBatchFirstDraw_ = INVALID_DRAW;
	}

private:
	bool enabled_ = false;
	bool captureGeometry_ = false;
	u32 frameNumber_ = 0;
	u32 droppedDraws_ = 0;
	u32 droppedGeometryBatches_ = 0;
	bool cameraValid_ = false;
	u32 lightMask_ = 0;
	int preferredLight_ = -1;
	float viewProjection_[16]{};
	float viewMatrix_[12]{};
	float projectionMatrix_[16]{};
	GEFrameSceneLight lights_[4]{};
	u32 currentBatchFirstDraw_ = INVALID_DRAW;
	std::vector<GEFrameSceneDraw> draws_;
	std::vector<GEFrameSceneBatch> batches_;
	std::vector<GEFrameSceneVertex> vertices_;
	std::vector<u16> indices_;
	std::vector<GEFrameSceneVertex> currentDecodedVertices_;
};
