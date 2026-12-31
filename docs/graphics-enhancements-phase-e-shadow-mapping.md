# Graphics enhancements — first real directional shadow-map pass

## Overview

The experimental **Mapas de sombra** control now uses a real light-space depth map, not the retired screen-space depth-edge approximation.

The first implementation is deliberately conservative. It handles directional PSP GE lights and only replays opaque, ordinary hardware-transform triangle geometry whose raster state can be reproduced safely.

## Per-frame geometry capture

`GEFrameScene` receives a copy of eligible geometry after the active renderer has queued the real game draw.

For each accepted draw:
- Vertex positions are decoded into a stable host buffer.
- PSP world-matrix transforms are applied at capture time.
- The generated indices are copied into an independent triangle-list range.
- No guest memory or transient Vulkan/OpenGL push-buffer pointer is retained.

Safety bounds:
- Maximum captured geometry payload: 4 MiB per emulated frame.
- Maximum captured draw packets: 1024.
- Invalid indices, non-finite transforms, unsupported formats and buffer overflow reject the capture.
- If the geometry budget overflows, the frame does not use a partial/incomplete shadow map.

The Vulkan and GLES paths use the same capture rules. The capture path is active only when contact shadows are requested and safe mode is inactive.

## Shadow rendering passes

### 1. Directional light depth map

A stable directional-light camera is built from the selected GE light and the bounds of captured world-space geometry. An orthographic projection is fitted around those bounds.

The pass renders the captured triangle lists into a depth framebuffer with depth writes enabled and a LESS comparison. The map is capped at 512×512.

### 2. Camera-visible receiver mask

The same captured geometry is replayed using the effective game camera matrices, including PPSSPP's projection hacks and the PSP viewport transform.

A camera-space depth is generated from view-space distance, so the receiver pass keeps the nearest captured surface at each pixel. The fragment shader projects each receiver into the light map and compares its depth against the stored light-space depth.

A 3×3 percentage-closer filter (PCF) smooths the result. The UI's shadow smoothing control adjusts its texel radius.

### 3. Frame composite

The receiver mask is sampled by the existing frame-effects compositor and darkens only the mask's shadowed pixels. If geometry, light, viewport or depth prerequisites are unavailable, the shadow pass is skipped and the unmodified game image is preserved.

## Coverage limits

This is a real directional shadow map, but the first pass does not attempt to reproduce every PSP draw mode.

Currently excluded:
- Software-transformed draws.
- Skinned or morph/skinning paths.
- Alpha-tested and alpha-blended geometry.
- Color-test, stencil, clear-mode and anti-aliased draws.
- CPU-clipped or special-clipping geometry.
- Point and spot lights.
- Multiple simultaneous shadow-casting lights, cascades and large-scene stabilization.

Only stable view/projection and viewport state across the captured frame is accepted. Games that change camera state between draws may therefore skip shadowing rather than receive an incorrect mask.

## Resource limits and fallback

- Shadow map plus receiver mask have a separate estimated allocation budget of 8 MiB.
- Existing frame-effects intermediate targets retain their own 16 MiB budget.
- Failed shadow target allocation is remembered for the current resolution to avoid retrying every frame.
- Shadow resources and pipelines are released on device loss and restored lazily.
- Temporal effects can fall back without shadows when their combined target set cannot be allocated.

The budgets are separate and their worst-case combined memory use is not yet globally unified; monitor low-memory devices carefully.

## Validation status

The source and workflow validators are being updated to check the new pipeline and geometry capture. The build workflow remains manual-only.

**Not yet verified:** native compilation of this exact branch, runtime shader compilation on Vulkan/GLES, and visible output in a game. These checks are required before treating the implementation as stable.

The first runtime tests should use a game scene with a directional GE light and opaque static geometry, then inspect the diagnostic scene census and compare screenshots with shadows enabled/disabled.
