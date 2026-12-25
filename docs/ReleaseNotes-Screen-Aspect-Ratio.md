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
