# Automatic screen aspect ratio — implementation proposal

## Goal

Use the available display area on phones, tablets, square screens, foldables, and desktop windows without stretching or distorting the rendered image. The feature should reveal more of the 3D scene on the axis where the output has additional space.

## User-facing behavior

The controls live in the existing **Graphics → 3D projection hacks** section:

- Keep the official **Field of view scale** control unchanged.
- Keep the official **Aspect Ratio** control and reuse it for Custom mode.
- Add **Automatic screen aspect ratio** as the master switch.
- Add **Screen aspect mode** with Automatic and Custom choices.
- Automatic mode follows current output dimensions and orientation.
- Custom mode uses the existing Aspect Ratio control; no duplicate custom slider is introduced.

The settings are per-game, consistent with PPSSPP's existing projection controls.

## Projection behavior

The implementation extends the shared GetRenderProjMatrix() function in GPU/GPUState.cpp.

- Only perspective projections are modified. Orthographic projections are returned unchanged, protecting the common 2D/HUD path.
- The official FOV percentage remains the base scale.
- When the active output is wider than the native orientation, the horizontal projection scale is reduced to reveal more horizontally.
- When the active output is narrower/taller, the vertical projection scale is reduced to reveal more vertically.
- The Custom mode uses the existing fProjectionAspectRatio setting.

This is a shared projection-matrix path used by the rendering backends. The feature does not enable VR mode, change camera controls, or introduce an OpenXR dependency.

## Presentation behavior

GPU/Common/PresentationCommon.cpp adjusts the final presentation rectangle to the active frame ratio in Automatic mode. Projection and presentation must use matching ratios; changing only the projection would leave unused output space.

## Dynamic display changes

The OpenGL/GLES shader manager tracks:
- automatic aspect enable state;
- selected mode;
- custom projection aspect;
- output width-to-height ratio;
- device orientation.

When any value changes, the cached projection uniform is marked dirty so orientation and window-size changes take effect without requiring the emulated game to change its projection matrix.

The same shared projection helper is used by Vulkan, so a separate VR shader path is not needed.

## Scope

This proposal intentionally contains only screen-aspect behavior. Free camera, camera input gestures, and unrelated developer tools are excluded to keep the upstream change small and reviewable.

## Validation checklist

- [ ] Build Android ARM64.
- [ ] Build Android legacy target.
- [ ] Build Windows x64.
- [ ] Runtime test Vulkan.
- [ ] Runtime test OpenGL/GLES.
- [ ] Test landscape and portrait orientation.
- [ ] Test a square or near-square display.
- [ ] Test dynamic rotation and window resizing.
- [ ] Confirm HUD/2D elements retain their original scale.
- [ ] Test representative games with perspective and fixed/pre-rendered cameras.

A successful CI build is not a substitute for the runtime checks above.
