# Graphics enhancements — native UI and backend hardening

This phase restored native PPSSPP Graphics settings and established the guarded backend path for the experimental frame effects.

## Native PPSSPP settings restored

The standard **Graphics** page retains its normal PPSSPP controls. The fork-specific **Melhorias** page remains separate.

Restored controls include internal rendering resolution, replacement textures, 3D camera hacks (FOV, projection aspect ratio and camera offsets), and stereo rendering settings when the active device supports multiview.

The custom `RenderDistance` setting was removed because it had a configuration field and UI control but no renderer-side use. It must not be shown as functional until a correct projection/far-plane implementation exists.

## Supported backends

The experimental frame effects can run on:
- Vulkan.
- OpenGL ES 3.0+ (`GLSL_3xx`, GLES and `glslES30`).

Older GLES profiles remain disabled. The shared path respects the restrictions for software rendering, skipped buffer effects, MSAA and persistent safe mode. Contact shadows additionally require sampleable depth and full fragment float precision.

The previous screen-space depth-edge darkening fallback was removed. It could darken arbitrary depth discontinuities and was not a real shadow.

## What changed in the subsequent shadow-map implementation

The follow-up phase now captures a bounded subset of real PSP GE geometry, renders it into a directional-light depth map, replays that geometry in the game camera to produce a receiver mask, and composites that mask into the framebuffer.

This is no longer the old screen-space depth-edge approximation. Details and current coverage are recorded in `graphics-enhancements-phase-e-shadow-mapping.md`.

## Validation

The source checks and Android build workflow are maintained separately. Any build or runtime claim must be based on an execution of the current branch; older builds do not validate later shadow-map changes.
