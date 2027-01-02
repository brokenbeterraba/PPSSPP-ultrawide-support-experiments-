# Roadmap consolidado de sombras

## P0 — diagnóstico e estabilidade
1. Exibir status de sombra a cada ~60 frames (ou quando mudar), sem flood de log.
2. Expor: status, backend, modo seguro, capturedDraws, capturedVertices, replayCandidates, rejectedSkinned, clippedTrianglesAccepted, mapResolution, overflow, depth convention e falha de pipeline/target.
3. Quando não houver geometria, mostrar “Nenhuma geometria elegível capturada neste frame”.
4. Tornar bias configurável (o código atual usa 0.0015 fixo).
5. Confirmar que sliders da tela Melhorias realmente chegam a FrameEffects::Process e que os valores persistem pelo sistema nativo por jogo do PPSSPP.
6. Garantir fallback para o frame original em qualquer falha opcional.

## P1 — cobertura geométrica
1. Investigar se o caminho de flush GLES/Vulkan já tem vértices skinned na pose final. Só então habilitar captura experimental.
2. Caso contrário, desenhar um caminho de soft-skin CPU apenas para casters, opcional e medido; não habilitar por padrão no Moto E7.
3. Investigar software-transform: reutilizar dados já transformados apenas se coordenadas, espaço e matriz forem conhecidos.
4. Avaliar primitivas strip/fan convertidas para triangle-list, preservando winding e índices.
5. Medir e ajustar limites de draws/bytes com telemetria. O material propõe 6 MiB / 1536 draws como hipótese mobile, não valor comprovado.

## P2 — qualidade e estabilidade
1. Bias de profundidade configurável e limitado (referência 0.0001–0.02; default de teste 0.0025).
2. PCF com raio útil de 0.5–8 texels; avaliar kernels 3x3/5x5 de forma explícita.
3. Resolução em tamanhos suportados (128/256/512/1024) e clamp pelo limite real da textura.
4. Shadow distance clamp independente dos bounds da cena.
5. Avaliar dois níveis de alcance/cascata somente após A funcionar em cenas de teste; custo extra não é prioridade no E7.

## P3 — fallback screen-space e temporal
1. B: localizar caminho de depth texturing upstream, confirmar framebuffer, sincronização e convenção antes de criar shader.
2. C: implementar como efeito separado, intensidade baixa, sem chamar de sombra real; proteger UI/texto e oferecer toggle próprio.
3. TAA/motion blur: expor temporalStrength e motionBlurStrength somente após validar history, clamp e ghosting no pipeline existente.
4. Motion vectors reais ficam para etapa posterior.

## Defaults de teste propostos pelo material
- Mapa: 512 (256 se houver pressão de memória).
- Strength: 0.5–0.55.
- Soft/filter: 2.5.
- Azimuth: 35 graus.
- Elevation: 50 graus.
- Range scale: 1.0.
- Vertical scale: 1.0.
- Bias: 0.0025.
- Ambient strength: 0.22, se C for implementado.

Esses são defaults de teste sugeridos, não valores medidos ou validados. Não alterar automaticamente as configurações atuais sem verificar os bindings e a compatibilidade de configuração.

## Critérios de aceitação
- Compilação Android completa e APK validado.
- OpenGL ES e Vulkan iniciam jogos sem crash com efeitos desligados e ligados.
- Cena com geometria estática apresenta sombra A visível e coerente com a direção da luz.
- Diagnóstico comprova triângulos capturados e replay efetivo.
- Falhas de B/C/A são isoladas; nenhum fallback é reportado como A.
- Testes de memória e frame time no Moto E7.
- Nenhum merge para main antes de evidência visual e diagnóstico.
