# Sombras híbridas — arquitetura e cobertura

Material consolidado dos guias e pacotes externos recebidos em 2027-01-02. Alvo: `work/moto-e7-native-render-foundation`.

## Camadas

### A — Shadow map geométrico (fonte de verdade)
A branch já possui captura limitada de geometria do GE, mapa de profundidade em espaço da luz direcional virtual, replay na câmera, máscara com PCF e composição sobre o frame. Esta é a única camada deste plano que deve ser descrita como sombra projetada geometricamente.

Limitações atuais documentadas:
- Hardware transform e triângulos elegíveis.
- Skinning GPU não deve ser aceito como geometria final sem confirmar que a pose dos bones já foi aplicada aos vértices capturados.
- Software transform e primitivas que não sejam triangle-list podem ficar fora.
- Não há garantia de cobertura de todos os jogos.

### B — Contact shadow screen-space
Fallback complementar baseado em depth da cena e ray march curto (8–16 passos sugeridos no material). Só pode ser implementado quando o depth do framebuffer correto estiver disponível e amostrável. O depth precisa pertencer ao mesmo frame e à imagem de cor composta. A convenção de profundidade (normal/reversa, range e Y) deve ser verificada por backend.

Limitações:
- Contato/local; não substitui sombras longas projetadas.
- Pode falhar quando o jogo apresenta um framebuffer diferente daquele cujo depth foi capturado.
- Custo e bandwidth precisam ser medidos no Moto E7.

### C — Ambient/edge darkening
Fallback baseado apenas em cor/contraste local. Pode gerar escurecimento em cenas 2D e em jogos sem geometria capturada, mas **não é sombra geométrica**, não identifica oclusores e pode escurecer UI/texto. Deve ser rotulado como efeito aproximado e opcional, com intensidade conservadora (referência: 0.15–0.35; default proposto 0.22).

## Seleção de modo
- Automático: A quando há geometria válida; B quando há depth válido e A não está disponível; C como último fallback se habilitado.
- Só mapa: A apenas.
- Só contact: B apenas.
- Só ambient: C apenas.
- Tudo: executa as camadas disponíveis, evitando duplicar força e mantendo cada status separado.

Não afirmar que “sempre há sombra real”: o máximo que C oferece é um escurecimento visual aproximado.

## Compatibilidade e pré-condições
- Vulkan ou OpenGL ES 3.0+; não usar software renderer.
- Skip buffer effects deve estar desligado.
- Depth amostrável é requisito para B.
- A depende de geometria capturada e estado estável de câmera/viewport/render target.
- No Moto E7, iniciar com mapa 256 ou 512; 1024 só após medir memória e estabilidade.
- Modo seguro ativo bloqueia efeitos e deve ser mostrado explicitamente no diagnóstico.

## Segurança da captura
A sugestão de contar draws skinned como candidatos é útil para diagnóstico, mas não torna a geometria capturável. Não remover filtros de skinning no caminho real até verificar se o buffer CPU contém posições já deformadas pela pose do frame. Se estiver em bone space, a captura correta exige skinning CPU/compute dedicado, ou outro caminho que produza vértices finais.

O material sugere reduzir o budget para 6 MiB e 1536 draws no Moto E7. Isso deve ser tratado como hipótese de orçamento, não como patch automático: medir overflow, uso real e custo antes de trocar os limites atuais.

## Princípios
1. Nunca apresentar C como substituto de A.
2. Nunca aceitar skinning só para aumentar contadores.
3. B só roda com depth validado e sincronizado.
4. Cada camada reporta execução/falha separadamente.
5. Desligar efeitos ou falhar um passe não pode quebrar o render normal do jogo.
