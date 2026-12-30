# PPSSPP Melhorado — Fase B: modo seguro após encerramento inesperado

Data: 30/12/2026  
Branch: `work/moto-e7-native-render-foundation`

## Objetivo

Evitar que uma configuração experimental que tenha contribuído para um crash cause um ciclo de inicialização e crash repetido. O modo seguro é de sessão única: desativa os efeitos experimentais durante a próxima execução, sem sobrescrever as opções salvas de cada jogo.

## Funcionamento

1. Quando o caminho experimental está realmente ativo no Vulkan e pelo menos um destes efeitos está ligado — sombras de contato, estabilização temporal ou mistura temporal — o subsistema `FrameEffects` cria `PSP/SYSTEM/DUMP/melhorias_em_execucao.marker` (ou o diretório DUMP equivalente da instalação).
2. O estado é atualizado tanto na inicialização do framebuffer quanto no início dos frames, porque as configurações específicas de jogo podem ser aplicadas depois da criação do renderer.
3. Num encerramento normal, `FrameEffects::ClearCrashGuard()` remove o marcador.
4. Se o aplicativo encerrar inesperadamente, o marcador fica no disco. Na próxima inicialização, antes da criação dos pipelines gráficos, `FrameEffects::RecoverCrashGuard()` detecta-o, tenta arquivá-lo como `melhorias_crash_detectado.txt` e ativa o modo seguro para aquela sessão.
5. O renderer e a aba Melhorias consultam o mesmo estado. Enquanto o modo seguro estiver ativo, os três efeitos experimentais ficam bloqueados, inclusive quando um jogo carrega suas próprias configurações.
6. Ao fechar normalmente essa sessão protegida, o marcador ativo é removido. Na próxima inicialização normal, os perfis salvos voltam a valer e o usuário pode tentar os efeitos novamente.

O marcador é limitado à instância principal do PPSSPP para não confundir a sessão de um segundo processo com o encerramento inesperado da primeira instância.

## O que o modo seguro não faz

- Não muda o backend gráfico nem força OpenGL.
- Não desativa opções nativas do PPSSPP.
- Não apaga nem sobrescreve configurações individuais dos jogos.
- Não prova que o último crash foi causado pelos efeitos; apenas evita repetir a mesma combinação experimental na sessão seguinte.
- Não substitui o mecanismo existente de fallback para crashes de inicialização do backend Vulkan.

Se o diretório DUMP não puder ser escrito, o log registra que não foi possível armar o marcador. Nesse caso a recuperação automática não pode ser garantida.

## Verificação manual

1. Com Vulkan ativo, ligar um efeito experimental e confirmar a criação de `melhorias_em_execucao.marker`.
2. Fechar o PPSSPP normalmente e confirmar que o marcador desaparece.
3. Ligar um efeito novamente, deixar o marcador presente e simular uma interrupção não limpa do processo. Não é necessário forçar um crash gráfico real: pode-se preservar o marcador manualmente para a execução seguinte.
4. Abrir o PPSSPP. A aba Melhorias deve explicar que o modo seguro está ativo, os efeitos devem estar desabilitados e o relatório deve indicar a recuperação.
5. Fechar normalmente e abrir novamente. O modo seguro temporário deve estar desativado.
6. Repetir com um jogo que possua configurações por jogo, para confirmar que seus valores salvos não foram sobrescritos.

## Estado da validação

As verificações estáticas do código foram ampliadas em `Tools/validate_frame_effects.py`. Ainda falta compilar Android/desktop e validar o ciclo em aparelho real; o GitHub Actions não foi disparado nesta sessão. A existência do código e dos checks não deve ser confundida com uma execução de build bem-sucedida.
