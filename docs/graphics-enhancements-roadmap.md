# Graphics enhancements roadmap

This document separates enhancements that can reuse PPSSPP's current rendering path from features that need frame editing and per-game geometry metadata.

## Available in the current UI

- Internal rendering resolution and texture filtering controls.
- Anisotropic filtering.
- Existing texture replacement and texture upscaling/deposterization.
- Experimental screen-space contact shading, with explicit strength and maximum screen-space ray reach controls.
- Existing temporal color stabilization and frame-blend motion approximation.

The shadow reach control is measured in output-buffer pixels. It is intentionally not presented as a world-space distance: the current pass does not reconstruct a reliable linear world depth or use each game's camera near/far planes.

## Current limitations

The current `FrameEffects` pass runs after the game's displayed framebuffer is assembled. It can sample final color/depth attachments, but cannot reliably distinguish the 3D world from HUD elements. Its contact shadow is therefore a depth-based screen-space approximation, not a full light-space shadow map, and it depends on the game's depth convention and available GE light metadata.

Texture replacement is per-game and hash-based. It improves texture detail but does not alter the game's vertex meshes, skeletons, or animation data. Generic mesh subdivision/model replacement is not exposed as a toggle because it would need safe per-draw identity, topology, UV, skinning, and animation handling.

## Work required for reDS-style shadows and model improvements

1. Record GE draws into a shared frame command list, preserving framebuffer/depth addresses, through-mode boundaries, transforms, texture/shader identities, and a stable per-draw key.
2. Identify the 3D scene end and HUD start, with per-game overrides for render-to-texture/reflection/shadow-map games.
3. Add a depth-only replay or Z prepass, resolve/sample depth on each backend, then calculate AO and shadow terms before HUD composition.
4. For true dynamic shadows, build light-space shadow maps from supported PSP GE lights and replay relevant occluder draws into those maps. Keep screen-space AO as a separate optional effect.
5. Add a per-game model asset pipeline only after draw identities and transform/skin metadata are stable; use explicit replacement manifests instead of guessing model matches.
6. Test frame captures and reference games on OpenGL, Vulkan, and Metal. GLES devices without sampleable depth should gracefully disable depth-based effects.

The render-manager unification design in `docs/render-manager-unification.md` already identifies shared frame editing, scene/HUD separation, depth prepasses, and replay as the architectural foundation. Implement these stages independently so every backend remains usable after each step.