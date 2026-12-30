# PPSSPP Melhorado — Fase A: estabilização do Vulkan

Data: 30/12/2026  
Branch: `work/moto-e7-native-render-foundation`  
Commit-base da revisão: `bed079a1341fb339e556bc1bb639a058a1efb936`

## Escopo

Esta etapa implementa somente a Fase A do guia de revisão. Ela prepara o caminho de efeitos para falhar de forma controlada no Vulkan; não implementa shadow maps nem transforma o sombreamento atual em sombras 3D reais.

## Problemas confirmados no código

1. **Views de textura array:** os três samplers de FrameEffects são declarados com `ARRAY_ON_VULKAN`. O caminho Vulkan mantém uma view de array (`texAllLayersView`) mesmo quando o framebuffer tem uma única camada. Os binds estavam passando camada `0`, que seleciona a view 2D de uma camada. Agora os três binds usam `-1`, que seleciona a view de todas as camadas.
2. **UBO dinâmico no PowerVR:** o código Vulkan contém o bug `PVR_UNUSED_DYNAMIC_UBO_OVERRUN`, documentado no próprio backend. O vertex shader de FrameEffects era criado sem uniforms, embora o pipeline tivesse UBO dinâmico. Agora o estágio de vértice declara o bloco e consome `texelSize.x` numa guarda que mantém a posição original para dimensões válidas.
3. **Falha de alocação sem fallback:** a criação de imagem Vulkan usava asserts após `vmaCreateImage` e `vkCreateImageView`; o wrapper de framebuffer era retornado mesmo quando a imagem não era válida. A criação de imagem agora retorna sucesso/falha, o framebuffer registra validade e `VKContext::CreateFramebuffer` retorna `nullptr` quando a alocação falha. Isso permite que FrameEffects abandone os efeitos e mantenha o framebuffer original.
4. **Memória dos alvos:** antes de criar alvos, FrameEffects estima o custo RGBA8 agregado e recusa alocações acima de 16 MiB. Ao redimensionar, os alvos antigos são liberados antes de alocar novos, evitando o pico de memória por duplicação temporária.
5. **Relatório sobrescrito:** antes de abrir o relatório atual com `wt`, o arquivo da execução anterior é movido para `melhorias_diagnostico_anterior.txt`. Se a movimentação falhar, tenta-se cópia; se ambas falharem, o relatório existente não é truncado.
6. **Backends não testados:** os efeitos experimentais são agora preparados e executados somente quando o contexto usa Vulkan. Os controles da aba Melhorias também ficam desativados fora do Vulkan, ou quando renderização por software, buffer effects desativados ou MSAA tornam o caminho incompatível.

## Limite de 16 MiB

A estimativa considera quatro bytes por pixel por alvo de cor, multiplicados pelo número de alvos que o efeito precisa. É um limite preventivo, não uma promessa de que toda GPU terá essa memória livre. Ao ultrapassar o orçamento, os efeitos são ignorados e o framebuffer original continua sendo apresentado.

## O que esta etapa ainda não implementa

- Modo seguro com marcador persistente e recuperação automática após crash.
- Gravador dos draws 3D, separação de cena/HUD e seleção de objetos casters.
- Shadow map direcional, PCF ou depuração de casters.
- Sombras reais presas à geometria do mundo.
- SSAO, Bloom, nitidez ou motion blur/TAA com vetores de movimento.

O efeito de sombras existente continua sendo uma aproximação em screen space. Não deve ser descrito como shadow mapping.

## Validação necessária antes da Fase B

A alteração de código foi registrada, mas **não houve compilação nem teste em aparelho nesta etapa**. O workflow do repositório não iniciou execução para este push de branch; não há ferramenta de dispatch disponível nesta sessão.

Depois de gerar um APK Vulkan para Android, verificar:

1. Iniciar um jogo com todos os efeitos desligados e confirmar que a imagem permanece igual à renderização original.
2. No Vulkan, ligar e desligar individualmente sombras de contato, estabilização temporal e a mistura temporal atual. Repetir por aproximadamente 30 minutos, observando travamentos, artefatos e congelamentos.
3. Trocar resolução interna, girar a tela, minimizar/restaurar o app, carregar um save state e abrir um vídeo.
4. Confirmar que, fora do Vulkan, os controles experimentais ficam indisponíveis e nenhum efeito é aplicado.
5. Conferir no diretório `PSP/SYSTEM/DUMP` (ou diretório DUMP equivalente da instalação) os arquivos `melhorias_diagnostico.txt` e `melhorias_diagnostico_anterior.txt`. Enviar ambos se ocorrer crash; o arquivo atual contém os logs da execução atual quando o log em arquivo está habilitado.

**Critério de saída:** 30 minutos alternando os efeitos no Vulkan sem fechar o emulador e sem erro novo no relatório. Só depois disso iniciar a Fase B (modo seguro).


## Histórico temporal entre buffers

A estabilização temporal preserva o histórico quando o jogo alterna normalmente entre framebuffers de apresentação — comportamento comum em PSP com double buffering. O histórico é invalidado quando o contador de quadros retrocede (por exemplo, após reinício ou carregamento de estado), para evitar misturar imagens de sessões/linhas do tempo diferentes. A deduplicação por número de quadro continua evitando avançar o histórico mais de uma vez quando a mesma apresentação é processada repetidamente.


## Fallback de memória para efeitos combinados

Quando sombras de contato e efeitos temporais estão ativos ao mesmo tempo, o caminho completo usa três targets intermediários. Se essa alocação falhar ou ultrapassar o orçamento de memória, o emulador tenta novamente com dois targets e mantém TAA/desfoque temporal, desativando apenas as sombras. A resolução que falhou fica marcada para evitar repetir a tentativa de três targets a cada quadro; o caminho temporal permanece usando dois targets até a resolução mudar, os efeitos serem desligados ou o dispositivo Vulkan ser recriado. Se a segunda alocação também falhar, os efeitos retornam ao framebuffer original sem interromper o jogo.
