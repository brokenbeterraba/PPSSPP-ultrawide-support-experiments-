# PPSSPP — Automatic Screen Aspect Ratio

## What changed

- Removed the free-camera feature and all related settings, touch gestures, and developer menu entries from this build.
- Added Automatic and Custom screen-aspect modes inside the existing **Graphics → 3D projection hacks** section.
- Preserved the official **Field of view scale** and **Aspect Ratio** controls.
- Custom mode reuses the official Aspect Ratio setting; no duplicate slider is added.
- Automatic mode follows the active output dimensions and device orientation.
- Adjusts the 3D perspective and final presentation rectangle together, revealing more of the scene instead of stretching pixels.
- Uses PPSSPP's shared projection-matrix path for Vulkan and OpenGL/GLES.
- Leaves orthographic 2D/HUD projections unchanged.
- Invalidates cached projection uniforms when display size, orientation, or aspect settings change, covering the shared uniform path used by Vulkan and the GLES-specific shader cache.

## Build targets

- Android ARM64 NormalOptimized APK.
- Android LegacyOptimized APK.
- Windows x64 Release package.

## Base revision

PPSSPP 2.0.2 upstream commit: facf1f401c5fe1cf56c66463352c80ec1f2f7419.

## Validation status

CI compilation and packaging are automated. A successful build confirms build integrity only; runtime testing on physical Android devices and multiple games is still required for Vulkan and OpenGL/GLES, portrait/landscape transitions, and square displays.
