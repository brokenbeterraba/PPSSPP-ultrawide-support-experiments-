# PPSSPP Melhorado — Fase B: modo seguro após encerramento inesperado

Data: 30/12/2026  
Branch: `work/moto-e7-native-render-foundation`

## Objetivo

Evitar que uma configuração experimental que tenha contribuído para um crash cause um ciclo de inicialização e crash repetido. O modo seguro é persistente até o usuário sair dele pela aba Melhorias, sem sobrescrever as opções salvas de cada jogo.

## Funcionamento

1. Quando o caminho experimental está realmente ativo no Vulkan e pelo menos um destes efeitos está ligado — sombras de contato, estabilização temporal ou mistura temporal — o subsistema `FrameEffects` cria `PSP/SYSTEM/DUMP/melhorias_em_execucao.marker` (ou o diretório DUMP equivalente da instalação).
2. O estado é atualizado tanto na inicialização do framebuffer quanto no início dos frames, porque as configurações específicas de jogo podem ser aplicadas depois da criação do renderer.
3. Num encerramento normal, `FrameEffects::ClearCrashGuard()` remove o marcador.
4. Se o aplicativo encerrar inesperadamente, o marcador fica no disco. Na próxima inicialização, antes da criação dos pipelines gráficos, `FrameEffects::RecoverCrashGuard()` detecta-o, tenta arquivá-lo como `melhorias_crash_detectado.txt`, cria `melhorias_modo_seguro.marker` e ativa o modo seguro.
5. O renderer e a aba Melhorias consultam o mesmo estado. Enquanto o modo seguro estiver ativo, os três efeitos experimentais ficam bloqueados e seus controles permanecem desabilitados na aba Melhorias, inclusive quando um jogo carrega suas próprias configurações.
6. Ao fechar normalmente, o marcador de execução é removido, mas o marcador persistente de modo seguro permanece. A aba Melhorias apresenta a ação **Sair do modo seguro e reativar os efeitos experimentais**. Somente depois dessa ação os perfis salvos voltam a valer.

O marcador é limitado à instância principal do PPSSPP para não confundir a sessão de um segundo processo com o encerramento inesperado da primeira instância. **As instâncias secundárias mantêm as melhorias experimentais bloqueadas**, porque não controlam o marcador compartilhado. Nelas, a aba Melhorias explica o bloqueio e não mostra a ação de saída do modo seguro; apenas a instância principal pode liberar os efeitos.

## O que o modo seguro não faz

- Não muda o backend gráfico nem força OpenGL.
- Não desativa opções nativas do PPSSPP.
- Não apaga nem sobrescreve configurações individuais dos jogos.
- Não prova que o último crash foi causado pelos efeitos; bloqueia os efeitos experimentais até que o usuário libere explicitamente o modo seguro.
- Não substitui o mecanismo existente de fallback para crashes de inicialização do backend Vulkan.
- Não permite que uma instância secundária ignore a proteção da instância principal.

Se o diretório DUMP não puder ser escrito durante a execução normal, o log registra que não foi possível armar o marcador e a recuperação automática de um crash futuro não pode ser garantida. Se um marcador de crash já existir, mas o arquivo persistente de modo seguro não puder ser criado, o PPSSPP **não arquiva nem apaga** o marcador original. Ele mantém o modo seguro na sessão e conserva o marcador no encerramento normal, tentando novamente na próxima inicialização. As operações de gravação/remoção do marcador de execução também são repetidas em frames posteriores quando falham. A leitura, criação, arquivamento e remoção dos marcadores são serializadas com mutex, evitando disputa entre o callback da interface e o thread gráfico.

## Verificação manual

1. Com Vulkan ou OpenGL ES 3.0 compatível ativo, ligar um efeito experimental e confirmar a criação de `melhorias_em_execucao.marker`.
2. Fechar o PPSSPP normalmente e confirmar que o marcador desaparece.
3. Ligar um efeito novamente, deixar o marcador presente e simular uma interrupção não limpa do processo. Não é necessário forçar um crash gráfico real: pode-se preservar o marcador manualmente para a execução seguinte.
4. Abrir o PPSSPP. A aba Melhorias deve explicar que o modo seguro está ativo, os efeitos devem estar desabilitados e o relatório deve indicar a recuperação.
5. Fechar e abrir normalmente. O modo seguro deve continuar ativo até a ação explícita na aba Melhorias. Executar essa ação e confirmar que os controles voltam a ficar disponíveis.
6. Repetir com um jogo que possua configurações por jogo, para confirmar que seus valores salvos não foram sobrescritos.

## Estado da validação

As verificações estáticas do código foram ampliadas em `Tools/validate_frame_effects.py`. Ainda falta compilar Android/desktop e validar o ciclo em aparelho real; o GitHub Actions não foi disparado nesta sessão. A existência do código e dos checks não deve ser confundida com uma execução de build bem-sucedida.
