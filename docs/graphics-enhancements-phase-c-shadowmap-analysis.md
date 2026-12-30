# PPSSPP Melhorado — Fase C: análise para Shadow Mapping

Data: 30/12/2026  
Branch: `work/moto-e7-native-render-foundation`

## Estado desta fase

Foi adicionado um censo leve por frame para medir quantos draws o jogo envia ao GE e quantos parecem candidatos à futura passagem de sombra. **Nenhum shadow map foi implementado nesta fase.** O censo não copia nem mantém buffers de vértices ou índices, não retém handles Vulkan e não altera a renderização do jogo.

## Descobertas no código

### 1. Onde a geometria passa

`DrawEngineCommon::SubmitPrim` registra os draws deferidos (`DeferredVerts` e `DeferredInds`) e decodifica os dados antes do envio. O Vulkan faz o flush em `DrawEngineVulkan::Flush`.

Quando a decisão final usa transformação por hardware, o caminho Vulkan:
- decodifica/organiza os vértices;
- envia os dados para o `pushVertex_` pool da GPU;
- envia os índices para `pushIndex_`;
- atualiza os UBOs com matrizes/estado do draw;
- emite `Draw` ou `DrawIndexed`.

Isto é uma base promissora para uma passagem adicional de profundidade na própria GPU. O futuro passe deverá reutilizar os buffers e offsets que já foram produzidos, em vez de copiar geometria para a CPU e voltar a carregá-la.

### 2. Censo dos draws elegíveis e filtros mínimos

O censo agora conta draws depois que `DrawEngineVulkan::Flush` enfileira efetivamente o comando `Draw`/`DrawIndexed`, não em `SubmitPrim` nem antes da emissão. `hardwareTransformDraws` representa a rota de hardware real. Além disso, `shadowReplayCandidates` conta apenas draws triangulares em HW transform que não usam skinning (incluindo pesos processados pela GPU) e não apresentam estado especial de clipping (incluindo fallback por CPU), alpha test, blending, color test, clear mode, stencil test ou anti-aliasing. Os rejeitados são separados por motivo no log. Isso é apenas pré-seleção conservadora: ainda não comprova que os draws possam ser reproduzidos num pipeline de luz.

### 3. Nem todo draw serve como caster

O motor tem pelo menos três categorias que precisam de tratamento diferente:

- **Draws com transformação por hardware:** a rota efetiva é classificada em `DrawEngineVulkan::Flush`, após as decisões de flat shading e clipping. Apenas os draws cujo comando `Draw`/`DrawIndexed` foi enfileirado entram nas estatísticas.
- **Draws com transformação por software:** o caminho `RunSoftwareTransform` produz vértices transformados para a tela. Isso não fornece diretamente posições de mundo reutilizáveis para shadow mapping.
- **Through mode:** frequentemente representa HUD, texto e elementos 2D. Não deve projetar sombras 3D na primeira versão.

Todos os draws com pesos de skinning são excluídos da pré-seleção, independentemente de o skinning ser executado pelo decoder na CPU ou pelo shader no Vulkan. O teste combina `dec_->skinInDecode` com `lastVType_ & GE_VTYPE_WEIGHT_MASK`; isso evita tratar meshes com skinning por hardware como casters estáticos. Mesmo os draws elegíveis ainda precisam de compatibilidade validada com o pipeline de luz.

### 4. Luzes atuais não bastam para uma matriz de sombra

O `GEFrameScene` agora também guarda o vetor direcional 3D da luz usado pelo estado GE e sua transformação para o espaço de vista. Captura ainda a matriz de vista e a projeção da câmera, marcando o frame como instável quando elas variam entre draws ou contêm valores não finitos. Esses dados permitem um pré-requisito mais confiável para o futuro cálculo da matriz de luz, mas ainda não fornecem limites de caster, matriz de mundo de cada objeto nem uma projeção de sombra pronta. O vetor 2D de contato continua sendo usado apenas pelo efeito screen-space.

### 5. O passe atual acontece depois da composição

Hoje `FramebufferManagerCommon` executa `FrameEffects::Process` no framebuffer apresentado, depois de o jogo já ter desenhado a cena e seus elementos 2D. Portanto, os efeitos de tela podem afetar HUD/texto.

A futura arquitetura de sombras precisa preservar a cena 3D separadamente ou inserir o passe de sombra antes do primeiro grupo de draws que compõe o HUD. Não basta executar um shadow map no framebuffer final e chamá-lo de scene-only.
### 6. Vida útil dos buffers, descritores e comandos Vulkan

A análise de `VulkanPushPool` e `VulkanRenderManager` confirmou uma janela possível de replay, mas com limites rígidos:

- `VulkanPushPool::BeginFrame` seleciona blocos pelo índice do frame em voo. Os blocos são reutilizados quando esse slot volta a ser usado; o pool não é thread-safe e deve continuar sendo acessado pela thread que registra os draws.
- `DrawEngineVulkan::pushVertex_` e `pushIndex_` devolvem `VkBuffer` e offsets de cada alocação. Esses handles podem ser referenciados por comandos adicionais durante o mesmo frame, mas não podem ser guardados para frames seguintes.
- `VulkanRenderManager::Draw` e `DrawIndexed` não executam o draw imediatamente: eles adicionam comandos à lista do render step, copiando buffer handles, offsets, descriptor-set index, offsets dinâmicos de UBO e o segundo stream opcional.
- `PushDescriptorSet` guarda os descritores em `VKRPipelineLayout::FrameData`. `ResetDescriptorLists(frame)` limpa essas listas quando o slot do frame começa a ser reutilizado. Portanto, o replay precisa ser gravado antes de `VulkanRenderManager::Finish`, no mesmo slot e usando um pipeline layout compatível.
- `UB_VS_FS_Base` inclui `proj`, `view`, `world`, `vpScale`, `vpOffset`, raster offset e faixa de profundidade. `ShaderManagerVulkan::PushBaseBuffer` copia um snapshot desse bloco para o push pool. Um passe de luz não pode alterar um UBO já enviado: precisa criar um snapshot próprio com as matrizes/viewport da luz.
- `PipelineManagerVulkan` identifica pipelines por raster state, shader IDs, formato de vértice e caminho HW/SW. O futuro pipeline precisa respeitar o `DecVtxFormat` de cada draw ou usar um vertex shader de profundidade que aceite explicitamente os mesmos atributos.

Conclusão: guardar apenas `VkBuffer`/offset não é suficiente. Um draw packet completo deverá preservar os streams, índices, formato, descritores, UBOs relevantes, primitiva e estado de raster, e só poderá ser consumido na mesma janela de frame. Qualquer retenção além disso corre risco de usar buffers/descritores reciclados.

## Censo introduzido

`GEFrameScene::CaptureDraw` registra contagens por frame:
- draws enfileirados;
- draws 3D;
- draws efetivamente enviados pelo caminho de hardware transform;
- draws no caminho de transformação por software;
- draws em through mode;
- draws com skinning no decoder;
- número de elementos enviados aos draws (vértices não indexados ou índices em draws indexados);
- candidatos conservadores a replay de sombra e rejeições por skinning, estados especiais de clipping, estado do pixel pipeline e primitiva não triangular.

`FrameEffects::Process` escreve uma linha de diagnóstico no log de gráficos na primeira amostra e, depois, periodicamente (aproximadamente a cada 1.800 frames). Como o log já é anexado a `melhorias_diagnostico.txt`, o usuário pode enviar esse TXT para identificar quais jogos têm candidatos úteis.

A classificação de transformação ocorre em `DrawEngineVulkan::Flush`, depois da decisão final `useHWTransform` e dos fallbacks de clipping/flat shading. O caminho HW registra o draw somente depois que `Draw`/`DrawIndexed` é enfileirado; o caminho SW registra somente depois do `DrawIndexed` de vértices transformados. Os candidatos preliminares são filtrados para excluir todos os draws com pesos de skinning, qualquer estado especial de clipping, alpha test, blending, color test, clear mode, stencil test, anti-aliasing e primitivas não triangulares. Ainda não é uma lista de casters validados: falta verificar compatibilidade real do shader, matrizes, profundidade e textura alfa no futuro passe. O censo é ligado somente quando Vulkan está selecionado, sombras de contato estão habilitadas e o modo seguro não está ativo. A linha de log é emitida antes de verificar suporte de depth/allocação dos efeitos, para ainda registrar jogos sem um caminho de profundidade compatível; repete-se a cada 1.800 frames e quando o contador de frames reinicia.

## Próxima arquitetura proposta

1. Validar quais shaders/estados Vulkan podem ser repetidos sem depender de texturas, blending, clip planes ou UBOs que mudem o resultado de profundidade.
2. Calcular bounds de cena/casters a partir das geometrias compatíveis e construir a matriz de vista/projeção da luz direcional. A câmera e o vetor 3D da luz já são capturados para diagnóstico, mas ainda não há bounds nem matriz de luz.
3. Criar uma estrutura de draw packet temporária que preserve streams, índices, formato `DecVtxFormat`, descriptor-set index, offsets dinâmicos, snapshots de UBO e estado de raster. O packet deve ser consumido antes de `Finish` no mesmo slot de frame; não pode sobreviver à reutilização do slot.
4. Alocar um target de profundidade dedicado com formato/uso suportados, limites de memória e fallback automático. A implementação precisa confirmar como o render pass Vulkan do fork permite depth-only ou um attachment de cor descartável.
5. Reexecutar apenas os draws que passaram pela validação real num passe de profundidade da luz, mantendo consistência de viewport, winding, depth convention e clipping.
6. Separar a imagem da cena do HUD para aplicar a sombra antes da composição 2D.
7. Aplicar PCF de baixo custo, diagnóstico da depth map e habilitação por jogo, sempre com fallback desligado para jogos incompatíveis.

## Perfil inicial recomendado para hardware móvel

Para o primeiro protótipo, limitar a:
- Vulkan;
- uma luz direcional;
- um mapa 512×512;
- PCF 3×3;
- sem cascatas;
- sem cópia de geometria para a CPU;
- desativado quando a cena não fornece draws compatíveis ou quando a alocação falha.

A resolução poderá ser ajustada após medições. Não há benchmark neste momento que prove que 512×512 atende a todos os aparelhos.

## Testes previstos

O censo deve ser coletado em jogos com cenas 3D, jogos com muitos objetos skinned, títulos com HUD through-mode intenso e títulos que renderizam muito em software. Os primeiros candidatos ao shadow map devem apresentar:
- profundidade estável;
- ao menos uma luz 3D válida;
- draws 3D suficientes;
- candidatos reais ao caminho Vulkan de hardware transform;
- comportamento consistente ao trocar de câmera.

O teste de referência será feito com `frametests.py`/homebrew de teste e depois em aparelho real. Ainda é obrigatório compilar Android e validar o APK antes de ativar qualquer passe adicional.

## Limitações atuais

- O censo e a pré-seleção conservadora estão implementados; a elegibilidade final de cada caster ainda não é conhecida, pois não existe replay.
- A estabilidade e invertibilidade de view/projection, a presença de uma direção de luz direcional 3D válida e `shadowPreflightReady` são registradas no diagnóstico. Esse último campo só indica que há ao menos um draw pré-selecionado, profundidade estável, câmera estável e luz direcional 3D; não prova que os draws podem ser reproduzidos num passe de luz. Ainda não há bounds de cena nem matriz de luz para o passe de sombras.
- Não existe lista temporária de draw packets, passe adicional, shadow texture ou PCF.
- Os recursos Vulkan são frame-scoped; não há estrutura para replay nem cópia isolada de UBOs da luz.
- A separação cena/HUD ainda não está implementada.
- O relatório de censo só aparece quando o caminho de efeitos consegue executar `FrameEffects::Process`.
- Compilação e teste no Moto E7 ainda não foram realizados.
