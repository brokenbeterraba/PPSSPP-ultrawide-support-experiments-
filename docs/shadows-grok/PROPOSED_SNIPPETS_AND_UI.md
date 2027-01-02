# Trechos propostos e UI — referência, não patches aplicados

Este arquivo registra as propostas recebidas nos ZIPs. Os snippets originais eram esboços/pseudocódigo e não foram aplicados literalmente: usam nomes de configs e métodos que podem não existir na branch, e alguns pressupõem APIs de depth ainda não confirmadas.

## Bias e PCF
O código atual observado em FrameEffects.cpp usa bias fixo 0.0015 e calcula PCF radius a partir de filterRadius. Proposta:
- Configurar bias (faixa sugerida 0.0001–0.02; ponto inicial 0.0025).
- Permitir soft 0.5–8 texels, dividido pela resolução real do mapa.
- Clamp de mapa aos tamanhos suportados e ao maxTextureSize real.

Implementar somente depois de adicionar a configuração ao sistema nativo e conectar a UI e Process/RenderShadowMap sem duplicar estado.

## Captura skinned
O snippet propõe flag experimental OFF por padrão. Antes de adicionar, confirmar o estado dos vértices no call site GLES e Vulkan. Não usar apenas `(!skinned || allowSkinned)` se a pose não foi aplicada na CPU.

## Contact shadow (B)
O shader entregue é GLSL-like e pseudocódigo. Não está pronto para compilar no shader writer do PPSSPP. Exige depth texture válida do framebuffer que corresponde à cor final. Não ligar enquanto não existir esse contrato de recurso.

## Ambient/edge (C)
O shader entregue é uma ideia baseada em contraste de luminância. Não é oclusão nem sombra real. Deve ser uma opção separada e claramente descrita. A proteção simples para pixels claros e pouco saturados não garante preservar UI; testar e limitar intensidade.

## UI proposta
- Sombras híbridas (experimental)
- Modo: Automático / Só mapa / Só contact / Só ambient / Tudo
- Incluir personagens skinned (experimental, pode falhar/pesar)
- Resolução do mapa de sombra
- Intensidade global
- Suavidade / blur
- Ângulo horizontal (azimute)
- Ângulo vertical (elevação)
- Escala de distância
- Bias (reduz manchas/acne)
- Intensidade ambient/edge (Camada C)
- Contact shadow screen-space (Camada B)
- Modo seguro das melhorias
- Limpar modo seguro

A UI deve permanecer simples. Não adicionar controles de B/C até os respectivos passes existirem e serem testados. Preservar o armazenamento nativo por jogo do PPSSPP; não criar um sistema paralelo.
