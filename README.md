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
- **FPS limit** in Graphics supports 1–1000 FPS and a true **Unlimited** host-pacing mode at 0, while preserving a safe 60 Hz internal VBlank reference.
- **Render distance** scales the generic far clipping plane from 0.1× to 5.0×; 1.0× preserves the original projection.

## Settings

Under **Graphics → 3D projection hacks**:

- **Field of view scale**: the official PPSSPP control; unchanged.
- **Aspect Ratio**: the official PPSSPP custom projection ratio. It remains available when automatic aspect is disabled or Custom mode is selected.
- **Automatic screen aspect ratio**: enables display-aware aspect handling.
- **Screen aspect mode**:
  - **Automatic**: follows the current display ratio and orientation.
  - **Custom**: uses the existing Aspect Ratio control.

The aspect and render-distance settings are per-game, following PPSSPP's existing configuration conventions. The FPS limit reuses PPSSPP's per-game display-rate setting.

## Implementation

The patch extends PPSSPP's existing GetRenderProjMatrix() path in GPU/GPUState.cpp. This is shared by the rendering backends, so the aspect adjustment does not require enabling the VR renderer or introducing a separate renderer.

Only perspective projections are changed. Orthographic projections (commonly used by game HUDs and 2D elements) are left untouched. The official FOV scale is applied in the same projection calculation. The experimental render-distance control changes only the far plane of supported perspective matrices and keeps the near plane fixed; invalid or non-perspective matrices are left untouched. It cannot restore objects culled by the game before they reach the emulator.

GPU/Common/PresentationCommon.cpp adjusts the final output rectangle. The shader managers invalidate cached projection uniforms when display dimensions, orientation, aspect settings, or render distance changes.

The FPS limit is handled in Core/HLE/sceDisplay.cpp. A value of zero disables host frame pacing without setting the emulated display clock to zero, avoiding the previous divide-by-zero/frozen-emulation path.

## Build and validation

The CI workflow pins a specific upstream PPSSPP commit and applies screen_aspect_ratio_port.py as a source-port validation step. The workflow currently does **not** compile Android or Windows packages. The FPS and render-distance additions have not yet been applied to a fresh upstream checkout, compiled, or tested in-game.

After source-port validation, runtime testing is required for Vulkan and OpenGL/GLES, portrait and landscape orientation, square/tablet displays, FPS pacing on different refresh-rate screens, and games with unusual camera behavior or their own object culling.

## Development assistance

The implementation was developed and iterated with assistance from ChatGPT and Claude. The repository's commit history records the project changes; the upstream pull request will describe the exact code contribution and validation results.

## Documentation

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
- **Limite de FPS** em Gráficos: 1–1000 FPS e **Ilimitado** no valor 0. O modo ilimitado remove a espera artificial, mas mantém a referência interna de VBlank em 60 Hz para não dividir por zero.
- **Distância de renderização**: controla genericamente o plano de corte distante da projeção em perspectiva, de 0,1× a 5,0×. O padrão 1,0× mantém o alcance original.

O controle de distância não substitui o LOD do jogo e não consegue recuperar objetos que o próprio jogo deixou de enviar para renderização.

**Importante:** as novas alterações ainda não foram aplicadas em um checkout limpo, compiladas ou testadas em jogos/dispositivos reais.
