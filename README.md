# Galaxy on Fire 3: Manticore — 32-bit

![Galaxy on Fire 3: Manticore](https://media.pocketgamer.com/artwork/na-iabx/gof3manticore_announcement_screen_3.jpg)

Reconstrução nativa em 32-bit de *Galaxy on Fire 3: Manticore* para Android, para o jogo voltar a funcionar **100% offline**.

O jogo original, da Deep Silver Fishlabs, ficou injogável quando os servidores fecharam. Este projeto reconstrói o jogo, substitui o que dependia do servidor e preserva o progresso e os saves a cada nova versão.

*Galaxy on Fire 3: Manticore* é um shooter espacial no setor Neox. O jogador é um caçador de recompensas que opera a partir da nave-base Manticore, aceita contratos, enfrenta chefes, melhora naves e armas e avança pela história, acompanhado por dois wingmen. Há três classes de naves — Scouts, Fighters e Gunships — e armas de plasma, laser e balísticas.

## Versão atual

**Wave 38.13** — 2026-12-08. Instala por cima da 38.12, sem desinstalar, e mantém o progresso e os saves.

- **Pacote "ALL Golden Ships"** — um pacote na loja com todas as 28 naves douradas, por 1 Mhaan-Tiq no total (preço de teste). Aparece no separador "PACOTES ESP." (pacotes especiais), com o banner do dragão vermelho e o subtítulo "28 GOLDEN SHIPS". Comprar o pacote concede as 28 naves, que aparecem no hangar; o pacote desaparece depois de comprado.
- **Teste no telefone ainda por fazer.**
- **A 38.12 não mostrou as naves** — as 28 ofertas individuais da 38.12 (1 Mhaan-Tiq cada, APK `deb378565862a3cb45b7621971bac3a1e97a2a2ed40c121c648b4aae3cc4df7b`) não apareciam na loja do telefone: a loja listava-as por dentro, mas a interface não as desenhava, porque faltavam os dados de item de loja. Essa versão foi substituída pela 38.13; as 28 ofertas individuais já não existem.
- SHA-256 do APK: `6b425069a9ece14ef8152a7e7166bdc9c0e13f39cd33193ea71a0acd6f7c6744` (109 839 882 bytes). Simulação: 1 980 testes a passar (os 3 erros são antigos e conhecidos, sem relação com esta versão).

Na 38.11, a dificuldade ficou confirmada no teste do telefone de 2026-12-08; falta só confirmar no Cerco que os drones continuam a nascer um de cada vez. Na 38.10, a tentativa de destacar o primeiro chefe no mapa dos bosses não apareceu no ecrã no teste do telefone — fica como um detalhe menor; tudo o resto funciona.

## Galeria

![Combate espacial em Galaxy on Fire 3](https://media.pocketgamer.com/images/featimgs/gof-3-gof3.jpg)

![Screenshot de Galaxy on Fire 3: Manticore](https://static.wikia.nocookie.net/galaxyonfire/images/3/39/Galaxy-On-Fire-3-Manticore-2.jpg/revision/latest/scale-to-width-down/670?cb=20150910202548)

![Screenshot de Galaxy on Fire 3: Manticore](https://static.wikia.nocookie.net/galaxyonfire/images/4/44/Galaxy-On-Fire-3-Manticore-1.jpg/revision/latest/scale-to-width-down/670?cb=20150910202457)

Créditos das imagens: Pocket Gamer e Galaxy on Fire Wiki — ver [Fontes](#fontes).

## O que já funciona

### Jogo base e estabilidade

- **Reconstrução nativa em 32-bit** — o jogo corre direto no telefone, sem a ponte de tradução 32→64 bits, e **100% offline**: abre, joga e completa missões sem servidor.
- **Base de arranque preservada** — a correção que faz o motor de áudio arrancar junto com o jogo está presente em todas as versões desde o início do projeto e nunca se perde de uma versão para a seguinte.
- **Desempenho** — o jogo corre a 59–61 FPS. O loop em pausa já não consome um núcleo inteiro, a interface já não recalcula a cada frame o que não mudou e os buffers de áudio foram alargados para o som não estalar com muitos sons ao mesmo tempo.
- **Resolução corrigida** — acabou a faixa espelhada na borda do ecrã.
- **Ícones do hangar de volta** — os ícones que faltavam no hangar voltaram a aparecer.
- **Sessões longas sem congelar** — a fuga de cercas de sincronização da GPU, que fazia o jogo congelar ao fim de cerca de 10 minutos, está corrigida: uma sessão de 21,7 minutos correu sem congelar. A varredura que limpa essas cercas também já não fecha ficheiros que estão em uso, por isso não provoca fechos do jogo.
- **Missões terminam com pagamento** — o fecho que acontecia no fim de algumas missões está corrigido e as missões pagam normalmente.
- **Progresso preservado** — cada nova versão instala por cima da anterior, sem desinstalar, e mantém o progresso e os saves.

### História, loja e contratos

- **Tutorial** — o tutorial original está presente e ativo no jogo.
- **Missão do informante** — a história progride depois da derrota do chefe, em vez de ficar parada nesse ponto.
- **Chefes** — numa partida nova, fica desbloqueado um chefe no mapa: Vh'arus Tengs.
- **Loja a funcionar** — a loja mostra 21 ofertas, sem o aviso que a bloqueava.
- **Contratos** — aparecem até 3 contratos no mapa, com a experiência no ritmo certo em relação às missões de história.
- **Dificuldade base corrigida** — a dificuldade normal é mesmo normal e a do tutorial é a mais baixa, em vez de todas as missões serem forçadas para o nível difícil. Nos contratos, os inimigos voltaram ao ritmo normal, sem nascerem dois drones de cada vez onde devia nascer um.

### Eventos

- **As 4 épocas completas** — as épocas de eventos de 2018 estão todas no jogo: 4 épocas, 8 séries e 48 desafios, encadeadas uma de cada vez e com 30 dias cada.
- **Saltar desafio** — o botão de saltar funciona, pelo preço de cada desafio, e o desafio saltado conta para fechar a série e a época.
- **Comprar bilhetes** — a compra de bilhetes funciona, a 2 Mhaan-Tiq cada, até ao limite de 30 — tanto na tela do desafio como no popup que aparece depois de uma derrota.
- **Débito ao iniciar** — começar um desafio desconta o seu custo em bilhetes, uma única vez.
- **Recarga de bilhetes** — os bilhetes grátis voltam a encher, 1 por minuto, e o temporizador da recarga funciona e atualiza na tela.
- **Repetir e reiniciar** — repetir uma missão de evento a partir da tela de derrota funciona, com o custo em Mhaan-Tiq, e a vitória na repetição conta. O botão de reiniciar também deixou de mostrar "não implementado".
- **Saldo real na tela de derrota** — a tela de derrota mostra o saldo verdadeiro de Mhaan-Tiq.
- **Naves das épocas** — completar os 12 desafios de uma época concede as naves dessa época.
- **Comprar a recompensa da época** — a compra da recompensa com Mhaan-Tiq funcionou nas builds de teste feitas para isso.

### Wingmen

- **Contratação local** — como os wingmen originais dependiam do servidor, a contratação passou a ser feita localmente no jogo, sem servidor.
- **Botão ALTERAR** — Jonas e Draak são os wingmen por defeito. Cada pressão em ALTERAR custa 50 créditos, só cobrados em caso de sucesso, e o valor fica guardado no save e atualizado na hora na barra de créditos.
- **Piloto novo de cada vez** — cada contratação gera um piloto novo só para aquela posição, com nome, retrato e nave diferentes do piloto atual e do outro wingman. Há dezenas de combinações possíveis em qualquer nível, e o bónus do piloto é o da nave dele.
- **Saya e Kyrrk** — também podem aparecer na contratação, sempre com as suas naves próprias: Saya no Styx e Kyrrk no Shamash II. Essas duas naves não entram no sorteio normal das outras contratações.
- **Retratos sem ficarem em branco** — os retratos aparecem corretamente em todas as contratações: a Saya usa a sua foto da história e, quando uma foto não carrega, o jogo mostra o capacete por defeito em vez de ficar em branco.
- **Servidor local de teste** — numa build de teste separada, o servidor no PC ligou-se ao jogo no telefone e colocou 6 pilotos vindos do servidor como wingmen suplentes.

### Provado em builds de teste separados

- **Blueprints** — numa build de teste separada, comprar com Mhaan-Tiq uma peça em falta para montar um equipamento funcionou no telefone. Este sistema ainda não entrou na linha principal do jogo.

## O que estamos a trabalhar para funcionar

- **Naves dos wingmen ao nível do jogador** — estamos a ajustar a contratação para a nave gerada seguir o Power Rating do jogador, nem muito mais forte nem muito mais fraca.
- **Retrato do Kyrrk** — o Kyrrk vai passar a usar um retrato aleatório de wingman. A Saya mantém a sua foto da história.
- **Dificuldade** — a Wave 38.11 já traz os inimigos um nível mais duros, e o teste no telefone confirmou que a dificuldade está boa (ver Versão atual); falta só confirmar no Cerco que os drones continuam a nascer um de cada vez.
- **Progressão offline** — estamos a trabalhar para as recompensas de progressão depois do informante serem concedidas também offline, pela via normal do jogo.

## Aviso

Projeto de fã, sem afiliação com a Deep Silver Fishlabs. *Galaxy on Fire 3: Manticore* e todos os recursos do jogo original pertencem aos seus respetivos detentores. Este repositório documenta o trabalho de reconstrução; não distribui o jogo original.

## Fontes

- [GDC 2016: Hands-on with Galaxy on Fire 3 - Manticore — Pocket Gamer](https://www.pocketgamer.com/galaxy-on-fire-3-manticore/gdc-2016-hands-on-with-the-jaw-droppingly-gorgeous-galaxy-on-fire-3-manticore/)
- [Galaxy on Fire 3 — Galaxy on Fire Wiki](https://galaxyonfire.fandom.com/wiki/Galaxy_on_Fire_3)
- [Galaxy on Fire 3: Manticore — MobyGames](https://www.mobygames.com/game/94764/galaxy-on-fire-3-manticore/releases/)
