# Sombras 3D — mapa de profundidade e composição sobre a cena PSP

## Objetivo e arquitetura

O recurso adiciona sombras projetadas em tempo real sem modificar as engines dos jogos PSP. Ele observa a geometria que passa pelo GE (Graphics Engine) do PPSSPP, guarda uma cópia limitada das malhas 3D elegíveis, cria um mapa de profundidade a partir de uma luz virtual e compõe a máscara de sombra sobre a imagem do jogo.

Não é um filtro de bordas aplicado à imagem final: a posição das sombras vem de geometria 3D capturada e a visibilidade dos receptores vem da profundidade real do framebuffer do jogo.

## Caminho por quadro

1. **Captura da cena:** o caminho comum do DrawEngine coleta vértices/índices depois que os draws Vulkan ou GLES são submetidos. As posições são transformadas para espaço de mundo e copiadas para memória própria; nenhum ponteiro de push-buffer transitório é mantido.
2. **Mapa de profundidade da luz:** um passe separado renderiza triângulos aceitos a partir de uma câmera ortográfica alinhada à luz virtual. O ângulo horizontal e a elevação são editáveis por jogo.
3. **Receptores visíveis:** o passe reconstrói a posição de cada pixel visível usando a depth texture original do jogo e a matriz inversa da câmera. Essa posição é projetada no mapa da luz para decidir onde a sombra cai.
4. **Suavização e composição:** uma filtragem PCF 3×3 reduz serrilhado; a máscara é combinada com a cor original usando o controle de opacidade. Se qualquer pré-condição falhar, o passe é ignorado e o framebuffer original continua sendo apresentado.

## Controles na aba Melhorias

- **Ativar sombras 3D:** chave principal, salva individualmente por jogo.
- **Opacidade:** 0 significa totalmente transparente; 1 significa escurecimento máximo.
- **Suavidade (PCF):** controla o raio de filtragem no mapa.
- **Ângulo horizontal e elevação:** orientam a luz virtual.
- **Alcance de renderização:** escala da cobertura no espaço da luz, de **0,01× a 100×**. A faixa ampla existe porque cada jogo usa uma escala de mundo diferente; valores extremos podem cortar a cena ou reduzir muito a densidade de texels.
- **Resolução:** solicitação de 64 a 2048 pixels. O limite real pode ser reduzido conforme o máximo de textura e o orçamento de memória do dispositivo.
- **Escala vertical e bias:** ajudam a ajustar corredores/cenários altos e a reduzir acne de sombra.

## Segurança dos backends

A API compartilhada de framebuffer agora diferencia ter um attachment de profundidade (HasDepthStencil) de poder amostrá-lo no shader (CanSampleDepth).

- **OpenGL ES:** o recurso só prossegue com a capability de depth texture ativa e framebuffer solicitado com depth. O backend GLES 3.0+ usa uma textura DEPTH24_STENCIL8 quando o caminho de profundidade amostrável está disponível.
- **Vulkan:** o depth image tem uso SAMPLED no caminho single-sample; framebuffers multisample não entram neste passe.
- **Fallback:** fontes de profundidade não amostráveis, MSAA, vídeo, falta de precisão, câmera/viewport inconsistentes, overflow de geometria ou falha de recursos fazem o efeito ser ignorado; a imagem normal do jogo é preservada.
- **Crash guard:** o modo seguro existente continua controlando a recuperação de falhas anteriores. O passe de sombras e os shaders são inicializados de forma preguiçosa, quando há uma cena e fontes válidas.

## Limites reais de cobertura

O sistema não injeta código nas engines dos jogos, portanto não consegue garantir sombras corretas em absolutamente todo título PSP. A cobertura atual depende de a cena expor profundidade e geometria que possa ser reproduzida com segurança.

Ainda ficam de fora, ou podem ser rejeitados por quadro:
- materiais alpha-test/transparentes e efeitos de partículas;
- skinning executado exclusivamente na GPU;
- draws em clear/color-test/stencil-test, clipping especial e alguns estados de raster;
- pontos/holofotes, múltiplas luzes simultâneas e cascatas;
- jogos que mudam câmera, viewport ou convenção de profundidade no meio dos draws;
- dispositivos/backend sem profundidade amostrável ou precisão de fragmento suficiente.

Quando esses casos forem detectados, a prioridade é não corromper a imagem nem derrubar o renderizador. Ampliar a cobertura para todos os materiais e estados exige capturar e reproduzir corretamente os shaders/texturas/alpha dos jogos; um passe genérico não pode inferir isso apenas da cor final.

## Limites de recursos

A geometria capturada é limitada a 8 MiB e 2048 pacotes de draw por quadro. O mapa e a máscara são alocados separadamente do pipeline temporal; o pedido de resolução pode ser reduzido em potências de dois até caber no orçamento estimado de 40 MiB e nos limites do dispositivo. Falhas de alocação são memorizadas para a mesma resolução para evitar repetir a tentativa a cada quadro.

## Estado de validação

A integração de código, configuração e interface pode ser verificada pelo script Tools/validate_frame_effects.py. Isso não equivale a compilação nativa nem à compilação de shaders pelo driver.

**Ainda obrigatório antes de declarar estável:** compilar Android arm64, abrir o PPSSPP em OpenGL ES 3.0+ no Moto E7, ativar/desativar o efeito repetidamente, verificar retorno ao framebuffer normal, e testar cenas com geometrias/escala diferentes. Também é necessário comparar Vulkan e GLES e examinar melhorias_diagnostico.txt quando um jogo não produzir sombras.
