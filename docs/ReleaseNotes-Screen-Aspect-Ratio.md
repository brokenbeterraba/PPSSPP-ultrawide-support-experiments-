# PPSSPP — Automatic Screen Aspect Ratio Experiments

## Upstream base

- Official PPSSPP buildbot: **v2.0.1-162**
- Build date shown by the PPSSPP development-build page: **21 December 2026**
- Upstream source commit: `ee224a78aaec4f103eb1fc0cc41f6273b3336f10`
- Buildbot version identifier: `gee224a78aaec`

## Scope retained

- Automatic screen-aspect adjustment based on the active output dimensions and device orientation.
- A separate enable switch and Automatic/Custom mode.
- Custom mode reuses PPSSPP's existing projection-aspect value.
- Preserve the official field-of-view and aspect controls.
- Adjust the 3D projection and presentation rectangle together, aiming to reveal more scene content without stretching pixels.
- Keep the work focused on screen aspect and extra render area. Free-camera and unrelated camera experiments are out of scope.

## Experiment status

This repository generates a reproducible source patch against the pinned upstream buildbot revision. The workflow applying the patch and running `git diff --check` is a source-port validation step only; it is **not** an Android or Windows compilation and does not prove runtime correctness.

After the patch applies cleanly, the next experiment is to compile Android and Windows targets and test Vulkan/OpenGL, portrait/landscape rotation, square screens, tablets, and conventional/ultrawide displays.


## Graphics experiments added

### FPS limit and Unlimited mode

- The former Developer **Display refresh rate** control is moved into **Graphics → Frame Rate Control** and presented as **FPS limit**.
- Positive values are limited to **1–1000 FPS**.
- **0 = Unlimited** is a sentinel, not a 0 Hz display rate. In this mode the internal PSP VBlank timing base remains at 60 Hz, while host frame pacing is not capped by this setting.
- The emulated display clock therefore never divides by zero. Online speed restrictions and alternative-speed controls keep their existing precedence.
- Unlimited mode removes this artificial cap; it cannot guarantee a specific FPS or make the device render faster than its hardware allows.

### Generic render distance

- Adds **Graphics → Render distance**, per game, with a default of **1.0×**.
- The slider scales the far clipping plane of supported perspective projection matrices while preserving the near plane. The projection is shared with the renderer's transform/culling path.
- The supported experimental range is **0.1×–5.0×**. Values below 1.0× shorten the range; values above 1.0× extend it.
- Orthographic projections and perspective matrices that cannot be safely interpreted are left unchanged.
- This is a generic far-plane control, not a game-specific LOD system. It cannot restore geometry that the game itself never submits to PPSSPP.

## Validation status for these experiments

The patch script now includes the FPS and render-distance changes and checks for the additional timing source file. The source patch has **not yet been run against a fresh checkout, compiled, or verified in-game**. The changes are ready for source-port validation and device testing, not yet a confirmed release build.
