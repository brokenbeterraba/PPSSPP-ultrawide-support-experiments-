# Graphics enhancements — backend and contact-shadow hardening

This phase corrects two problems found during the review of the native graphics UI and the experimental post-processing path.

## Native PPSSPP settings restored

The standard **Graphics** page retains its normal PPSSPP controls. The fork-specific **Melhorias** page remains separate and only contains experimental effects.

Restored controls:
- Internal rendering resolution.
- Replace textures.
- 3D camera hacks and their field-of-view, aspect-ratio, distance, height, side and pitch controls.
- Stereo rendering settings, shown only when the active device reports multiview support.

The custom `RenderDistance` option was removed because it had a configuration field and UI control but no renderer-side use. It must not be presented as functional until a correct projection/far-plane implementation is added.

## Backend support

FrameEffects can now run on:
- Vulkan.
- OpenGL ES 3.0+ (`GLSL_3xx`, GLES and `glslES30`).

Older GLES profiles remain disabled. The shared path still respects the existing restrictions for software rendering, skipped buffer effects, MSAA and persistent safe mode.

OpenGL's framebuffer texture binding uses the framebuffer's depth texture for the depth aspect. Contact shadows are enabled only when the active backend reports depth-texture support and full fragment-float precision. TAA and the simple temporal motion blend do not require the depth texture.

## Contact-shadow behavior

The previous shader applied a depth-edge darkening fallback when no usable GE light was captured. That was not a shadow: it darkened arbitrary depth discontinuities and could create outlines.

The fallback was removed. Contact shading now requires:
- A stable captured GE depth convention.
- A captured enabled light with a valid screen-space light vector.
- A sampleable depth attachment.
- Full fragment-shader float precision.

The shader performs five depth samples along the captured light direction/position and only applies the directional contact-shadow term. When no usable light is available, the shadow pass is skipped rather than inventing an outline.

**Important limitation:** this is still screen-space contact shading, not a full shadow-map implementation. It cannot reliably cast shadows from off-screen occluders and does not replay the full 3D scene into a light-space depth map.

## Remaining work for true shadow maps

A real shadow-map pass needs a separate, validated architecture:
1. Preserve eligible hardware-transform draw packets, including vertex/index ranges, decoded vertex format, descriptors, dynamic uniform snapshots and raster state.
2. Replay eligible opaque geometry into a light-space depth framebuffer before the Vulkan/OpenGL frame is submitted.
3. Add a stable light-space projection for directional and supported positional lights, with bias and filtering.
4. Keep HUD/through-mode, alpha-blended, skinned and unsupported clipping paths out until their replay behavior is implemented and tested.
5. Add backend-specific depth-target validation, memory budgeting, fallback and GPU timing.
6. Validate visual output on at least one Vulkan device and one GLES 3 device, including a PowerVR-class GPU.

The current scene census is diagnostic preflight only. It does not constitute a shadow-map draw replay and must not be described as one.

## Validation status

Source-level integration checks were extended for restored native settings, GLES 3 support, precision gating and the removal of the fake render-distance setting. A successful Android build and runtime visual validation are still required after these changes. The previous successful build predates this phase and does not validate these commits.
