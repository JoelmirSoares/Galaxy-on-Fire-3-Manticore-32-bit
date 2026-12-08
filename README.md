# Galaxy on Fire 3: Manticore — 32-bit

![Galaxy on Fire 3: Manticore](https://media.pocketgamer.com/artwork/na-iabx/gof3manticore_announcement_screen_3.jpg)

Reconstrução nativa em 32-bit de *Galaxy on Fire 3: Manticore* para Android, para o jogo voltar a funcionar **100% offline**.

O jogo original, da Deep Silver Fishlabs, ficou injogável quando os servidores fecharam. Este projeto reconstrói o jogo, substitui o que dependia do servidor e preserva o progresso e os saves a cada nova versão.

*Galaxy on Fire 3: Manticore* é um shooter espacial no setor Neox. O jogador é um caçador de recompensas que opera a partir da nave-base Manticore, aceita contratos, enfrenta chefes, melhora naves e armas e avança pela história, acompanhado por dois wingmen. Há três classes de naves — Scouts, Fighters e Gunships — e armas de plasma, laser e balísticas.

## Galeria

![Combate espacial em Galaxy on Fire 3](https://media.pocketgamer.com/images/featimgs/gof-3-gof3.jpg)

![Screenshot de Galaxy on Fire 3: Manticore](https://static.wikia.nocookie.net/galaxyonfire/images/3/39/Galaxy-On-Fire-3-Manticore-2.jpg/revision/latest/scale-to-width-down/670?cb=20150910202548)

![Screenshot de Galaxy on Fire 3: Manticore](https://static.wikia.nocookie.net/galaxyonfire/images/4/44/Galaxy-On-Fire-3-Manticore-1.jpg/revision/latest/scale-to-width-down/670?cb=20150910202457)

Créditos das imagens: Pocket Gamer e Galaxy on Fire Wiki — ver [Fontes](#fontes).

## O que já funciona

- **Jogo base offline** — o jogo abre, joga e completa missões no telefone sem servidor.
- **Tutorial** — o tutorial original está presente e ativo no jogo.
- **Eventos completos** — as 4 épocas estão completas, com 8 séries e 48 desafios.
- **Eventos: saltar e bilhetes** — o botão de skip funciona e a compra de bilhetes funciona. Completar os 12 desafios de uma época concede as naves dessa época.
- **Wingmen com contratação local** — como os wingmen originais dependiam do servidor, a contratação passou a ser feita localmente no jogo.
- **Botão ALTERAR** — Jonas e Draak são os wingmen por defeito. Cada pressão em ALTERAR custa 50 créditos, só cobrados em caso de sucesso, e gera um piloto novo para aquela posição, com nome, retrato e nave diferentes do piloto atual e do outro wingman.
- **Saya e Kyrrk** — também podem aparecer na contratação, sempre com as suas naves próprias: Saya no Styx e Kyrrk no Shamash II. A Saya usa a sua foto da história e os retratos aparecem corretamente, sem ficarem em branco.
- **Chefes** — numa partida nova, fica desbloqueado um chefe no mapa: Vh'arus Tengs.

## O que estamos a trabalhar para funcionar

- **Naves dos wingmen ao nível do jogador** — estamos a ajustar a contratação para a nave gerada seguir o Power Rating do jogador, nem muito mais forte nem muito mais fraca.
- **Retrato do Kyrrk** — o Kyrrk vai passar a usar um retrato aleatório de wingman. A Saya mantém a sua foto da história.
- **Dificuldade** — estamos a aumentar um nível a dificuldade dos inimigos, sem alterar os tutoriais e sem alterar quantos inimigos nascem em cada missão. Na missão de defender a Manticore, os drones continuam a nascer um de cada vez.
- **Progressão offline** — estamos a trabalhar para as recompensas de progressão depois do informante serem concedidas também offline, pela via normal do jogo.

## Aviso

Projeto de fã, sem afiliação com a Deep Silver Fishlabs. *Galaxy on Fire 3: Manticore* e todos os recursos do jogo original pertencem aos seus respetivos detentores. Este repositório documenta o trabalho de reconstrução; não distribui o jogo original.

## Fontes

- [GDC 2016: Hands-on with Galaxy on Fire 3 - Manticore — Pocket Gamer](https://www.pocketgamer.com/galaxy-on-fire-3-manticore/gdc-2016-hands-on-with-the-jaw-droppingly-gorgeous-galaxy-on-fire-3-manticore/)
- [Galaxy on Fire 3 — Galaxy on Fire Wiki](https://galaxyonfire.fandom.com/wiki/Galaxy_on_Fire_3)
- [Galaxy on Fire 3: Manticore — MobyGames](https://www.mobygames.com/game/94764/galaxy-on-fire-3-manticore/releases/)
