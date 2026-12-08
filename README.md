# Galaxy on Fire 3: Manticore — 32-bit

![Galaxy on Fire 3: Manticore](https://media.pocketgamer.com/artwork/na-iabx/gof3manticore_announcement_screen_3.jpg)

Reconstrução nativa em 32-bit de *Galaxy on Fire 3: Manticore* para Android, feita para o jogo voltar a funcionar **100% offline**.

O jogo original, da Deep Silver Fishlabs, ficou injogável no telemóvel quando os servidores fecharam a 21 de agosto de 2020. Este projeto reconstrói o APK, corrige o que dependia do servidor e preserva o progresso, os mods e os saves ao longo de cada nova versão (wave).

> Estado atual: linha **Wave 38** — a Wave 38.6 é a referência estável testada no telefone, a 38.9 foi confirmada a funcionar e a 38.10 foi entregue a 8 de dezembro de 2026. A próxima frente autorizada é a Wave 38.11, de dificuldade.

## Sobre o jogo original

*Galaxy on Fire 3: Manticore* é um shooter espacial passado no setor Neox, uma zona sem lei dominada por senhores da guerra e mercenários. O jogador é um caçador de recompensas que opera a partir da nave-base Manticore, aceita contratos, enfrenta chefes, melhora naves e armas e avança pela história — que começa com a caça a Sh'Gaal, líder do gangue pirata Gr'Gath.

O jogo tem três classes de naves — Scouts, Fighters e Gunships — armas primárias de plasma, laser e balísticas, e missões acompanhadas por dois wingmen.

## Galeria

![Combate espacial em Galaxy on Fire 3](https://media.pocketgamer.com/images/featimgs/gof-3-gof3.jpg)

![Screenshot de Galaxy on Fire 3: Manticore](https://static.wikia.nocookie.net/galaxyonfire/images/3/39/Galaxy-On-Fire-3-Manticore-2.jpg/revision/latest/scale-to-width-down/670?cb=20150910202548)

![Screenshot de Galaxy on Fire 3: Manticore](https://static.wikia.nocookie.net/galaxyonfire/images/4/44/Galaxy-On-Fire-3-Manticore-1.jpg/revision/latest/scale-to-width-down/670?cb=20150910202457)

Créditos das imagens: Pocket Gamer e Galaxy on Fire Wiki — ver [Fontes](#fontes) no fim desta página.

## O que já funciona

### Jogo base offline

- O jogo abre, joga e completa o ciclo de eventos no telefone sem servidor.
- A Wave 38.6 completou o ciclo completo de eventos no teste de telefone de 7 de dezembro de 2026, e a 38.9 foi confirmada pelo jogador: está tudo a funcionar, com o bug de áudio como único problema aberto nessa linha.
- O tutorial original está presente nos dados do jogo e ativo: nave encalhada, a Sia a ensinar voo e joystick, boost com barra de energia, waypoints, tiro automático, calor das armas, escolta e o desastre da conferência até ao informante e a Sh'Gaal. Ainda não foi jogado do início ao fim nesta build — esse teste faz-se numa partida nova.

### Eventos

- As 4 épocas de 2018 estão completas nos dados: 4 épocas, 8 séries e 48 desafios, reinjetadas a cada arranque.
- O botão de skip está implementado desde a Wave 34.
- A compra de bilhetes funciona desde a Wave 38.
- Completar os 12 desafios na Wave 36 concede as naves da época pela via normal de jogo.

### Wingmen — sistema de contratação local

Como os wingmen originais eram cópias de jogadores reais e o servidor morreu, a contratação passou a ser local e simulada:

- Jonas e Draak são os wingmen por defeito até o jogador carregar em **ALTERAR**.
- Cada pressão em ALTERAR custa **50 créditos**, cobrados só em caso de sucesso, e gera um piloto novo só para aquela posição: nome diferente, foto de perfil diferente e uma nave escolhida para o nível do jogador — diferente do piloto atual dessa posição e do da outra posição. A leitura do Power Rating do jogador, que devia guiar essa escolha, está a ser corrigida — ver [O que estamos a trabalhar para funcionar](#o-que-estamos-a-trabalhar-para-funcionar).
- Saya e Kyrrk também podem aparecer, sempre com as suas naves próprias: Saya no Styx e Kyrrk no Shamash II. Na pool atual: 12,5% Saya, 12,5% Kyrrk e 75% piloto novo. Nos retratos, a Saya usa a sua foto da história; para o Kyrrk, a decisão mais recente (a entrar na Hire v4) é usar um retrato aleatório de wingman — ver abaixo.
- A versão Hire v3, entregue e testada no telefone a 8 de dezembro de 2026, corrigiu os retratos em branco: o caminho de reset repõe o capacete por defeito e as fotos da história carregam a partir do diretório de imagens da história do próprio jogo, com o capacete como recurso se a foto falhar — nunca um retrato vazio. A 8 de dezembro, o jogador pediu uma alteração para a Hire v4: retirar a imagem própria do Kyrrk e dar-lhe um retrato aleatório de wingman (capacete), mantendo a Saya com a sua foto da história.
- Saya e Kyrrk não têm diálogo de voz nas missões — nas missões originais os wingmen falavam só por texto no ecrã. As vozes que eles têm nos dados são de NPCs do hangar.

### Chefes e mapa

- Os nossos hooks da Boss Ladder desbloqueiam 1 chefe numa partida nova: um chefe ajudante, Vh'arus Tengs.
- A Wave 38.10 chamou o destaque do botão do chefe depois de retirar o cadeado, sem mexer em cadeados, progressão nem no watchdog.

## O que estamos a trabalhar para funcionar

### Power Rating dos wingmen — Hire v4, em curso

Na sessão de teste da Hire v3, os wingmen contratados ficaram demasiado fortes em relação ao jogador. A leitura em tempo real do Power Rating falhou em todas as contratações dessa sessão e o sistema caiu sempre no valor de recurso (fallback) de 2500, acima do poder real do jogador, de cerca de 1525.

A correção — Hire v4, autorizada e em construção sobre a Hire v3 — tem de fazer a contratação usar o Power Rating real do jogador a cada pressão no ALTERAR, garantir que o valor de recurso nunca ultrapassa o poder do jogador e verificar que a nave escolhida fica ao nível do jogador. A Hire v4 ainda não está provada no telefone. Dedução dos 50 créditos, pool de pilotos e reescala por Power Rating ficam intocados; nos retratos, a única alteração é a do Kyrrk descrita acima.

### Dificuldade — Wave 38.11, autorizada

Na dificuldade Ás (média/normal), os inimigos ao DangerLevel 1 estão demasiado fáceis de abater. A Wave 38.11, autorizada a 8 de dezembro de 2026 e baseada na 38.10, sobe o DangerLevel em +1 nível, com os tutoriais excluídos.

Restrição absoluta: na missão de Cerco a defender a Manticore, os drones que atacam a Manticore têm de continuar a nascer **um de cada vez**. A subida de dificuldade não pode alterar o número de inimigos que nascem em nenhuma missão.

### Progressão depois do informante — por fechar offline

As recompensas de nível de progressão (PL) depois do informante ainda não são concedidas offline. É a mesma lacuna que alimenta os destaques do mapa de chefes: os eventos de progressão que os disparavam não acontecem sem servidor. Fechar esta lacuna é o que falta para desbloquear, por exemplo, o chefe inicial Sh'Gaal pela via normal — por agora, o chefe desbloqueado numa partida nova é o ajudante Vh'arus Tengs.

## Em pausa e planeado

### Em pausa, à espera de decisão

- **Bug de áudio:** a música por vezes para e volta. É o único problema aberto na linha 38.9, mas a investigação está **em pausa** desde 6 de dezembro de 2026 — não está em curso ativo. Já está confirmado que o mixer corre a 24 kHz e que todas as faixas dos bancos de áudio são 24 kHz, por isso uma correção para 48 kHz criaria reamostragem em vez de a remover.
- **Destaque do chefe no mapa:** a chamada da Wave 38.10 correu, mas o destaque visual não apareceu no teste de telefone. O jogador considerou-o um detalhe e o assunto ficou estacionado.
- **Hangar dos wingmen:** por decisão de 8 de dezembro de 2026, fica como está por enquanto — sem nova investigação sobre as naves 3D que por vezes desaparecem no hangar.
- **Blueprints:** sistema real desenhado (peças que caem em missões e montagem no hangar), com um primeiro teste de compra aprovado no telefone. Pausado desde 6 de dezembro de 2026.
- **Compra de recompensa nos eventos:** provada nas Waves 38.7/38.8 com preço provisório, mas estacionada na linha atual por decisão do jogador. A via que continua a valer é completar os 12 desafios.

### Planeado, ainda sem build

- **Economia v5:** upgrades de naves e armas só em créditos, missões a pagar mais créditos e menos Mhaan-Tiq, e Mhaan-Tiq reservado à loja. Desenhada e testada numa linha separada; a fusão com a linha principal fica para mais tarde.
- **Servidor local de pilotos:** um programa no PC que simula o servidor morto, com sincronização só quando há ligação e wingmen como cópias assíncronas de dados de outros pilotos — sem co-op em direto. A ligação e a injeção de 6 pilotos já foram provadas no telefone, mas **a seleção de um piloto do servidor no ecrã de wingmen ainda está por provar no telefone**.
- **Gamepad:** suporte nativo completo por hooks binários, pensado para um comando telescópico USB-C (GameSir X5 Lite). É a última prioridade, depois dos wingmen e da dificuldade.
- **Piratas nas arenas Explore a 100%:** plano apenas, sem build autorizada — ataques para treino em arenas já esvaziadas, com saque reduzido.

## Princípios do projeto

- Nenhuma wave perde o progresso da Wave 11: todos os marcos e mods dessa linha são preservados em cada versão seguinte.
- O jogo tem de funcionar 100% offline. Sincronização, quando existir, é extra e nunca um requisito para jogar.
- Saves e dados são protegidos antes de qualquer instalação que mude a chave de assinatura.
- Nenhum diagnóstico é fechado com um único sinal: cada causa é cruzada com vários sinais independentes — bytes do ficheiro, várias linhas de registo e comportamento no telefone — antes de ser afirmada.
- Cada build é explicada antes de ser autorizada: o que muda, o que fica preservado e qual é o próximo teste no telefone.

## Aviso

Projeto de fã, sem afiliação com a Deep Silver Fishlabs. *Galaxy on Fire 3: Manticore* e todos os recursos do jogo original pertencem aos seus respetivos detentores. Este repositório documenta o trabalho de reconstrução; não distribui o jogo original.

## Fontes

- [GDC 2016: Hands-on with Galaxy on Fire 3 - Manticore — Pocket Gamer](https://www.pocketgamer.com/galaxy-on-fire-3-manticore/gdc-2016-hands-on-with-the-jaw-droppingly-gorgeous-galaxy-on-fire-3-manticore/)
- [Galaxy on Fire 3 — Galaxy on Fire Wiki](https://galaxyonfire.fandom.com/wiki/Galaxy_on_Fire_3)
- [Galaxy on Fire 3: Manticore — MobyGames](https://www.mobygames.com/game/94764/galaxy-on-fire-3-manticore/releases/)
