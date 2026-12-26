# PPSSPP — Automatic Screen Aspect Ratio

A focused PPSSPP source port that adapts the 3D projection and final presentation area to the active display, without stretching or distorting the rendered image.

## Features

- **Automatic screen aspect ratio** follows the active output dimensions and device orientation.
- Expands the 3D view horizontally on wider displays and vertically on taller or narrower displays.
- Supports phones, tablets, square displays, foldables, and desktop windows.
- **Custom mode** reuses PPSSPP's existing **Aspect Ratio** control; no duplicate slider is added.
- Keeps the official **Field of view scale** control intact.
- Keeps the feature inside **Graphics → 3D projection hacks**.
- Applies through PPSSPP's shared projection-matrix path for Vulkan and OpenGL/GLES.
- Leaves orthographic 2D/HUD projections unchanged.
- Updates the final presentation rectangle together with the 3D projection, so the output uses the available display area.

## Settings

Under **Graphics → 3D projection hacks**:

- **Field of view scale**: the official PPSSPP control; unchanged.
- **Aspect Ratio**: the official PPSSPP custom projection ratio. It remains available when automatic aspect is disabled or Custom mode is selected.
- **Automatic screen aspect ratio**: enables display-aware aspect handling.
- **Screen aspect mode**:
  - **Automatic**: follows the current display ratio and orientation.
  - **Custom**: uses the existing Aspect Ratio control.

The settings are per-game, following PPSSPP's existing configuration conventions.

## Implementation

The patch extends PPSSPP's existing GetRenderProjMatrix() path in GPU/GPUState.cpp. This is shared by the rendering backends, so the aspect adjustment does not require enabling the VR renderer or introducing a separate renderer.

Only perspective projections are changed. Orthographic projections (commonly used by game HUDs and 2D elements) are left untouched. The official FOV scale is applied in the same projection calculation.

GPU/Common/PresentationCommon.cpp adjusts the final output rectangle. The GLES shader manager also invalidates its cached projection when the display dimensions, orientation, or aspect settings change.

## Build and validation

The CI workflow pins a specific upstream PPSSPP commit and applies screen_aspect_ratio_port.py before building.

Current CI targets:
- Android ARM64 optimized APK.
- Android legacy optimized APK.
- Windows x64 Release package.

A successful CI build confirms compilation and packaging only. It does not prove correct behavior in every game or on every physical device. Runtime validation is still required for Vulkan and OpenGL/GLES, portrait and landscape orientation, square/tablet displays, and games with unusual camera behavior.

## Development assistance

The implementation was developed and iterated with assistance from ChatGPT and Claude. The repository's commit history records the project changes; the upstream pull request will describe the exact code contribution and validation results.

## Documentation
- [Native AOT runtime architecture and implementation roadmap](docs/AOTNativeRuntimeArchitecture.md)

- [Implementation proposal and validation checklist](docs/DisplayAspectRatioProposal.md)
- [Build and release notes](docs/ReleaseNotes-Screen-Aspect-Ratio.md)
- [PPSSPP upstream](https://github.com/hrydgard/ppsspp)

---

# Português

Uma implementação focada em adaptar a projeção 3D e a área final de apresentação do PPSSPP à tela atual, sem esticar ou deformar a imagem.

- O modo **Automático** acompanha a proporção e a orientação da tela.
- Telas largas revelam mais da cena horizontalmente; telas altas ou estreitas revelam mais verticalmente.
- Compatível como objetivo de projeto com celulares, tablets, telas quadradas, dobráveis e janelas de computador.
- O modo **Personalizado** reutiliza o controle oficial **Aspect Ratio**.
- O controle oficial **Field of view scale** permanece intacto.
- Tudo fica em **Graphics → 3D projection hacks**.
- A projeção compartilhada atende Vulkan e OpenGL/GLES.
- Elementos 2D/HUD com projeção ortográfica não são alterados.

**Importante:** compilação bem-sucedida não substitui testes em dispositivos reais. A validação visual em diferentes jogos, orientações e renderizadores ainda é necessária.
