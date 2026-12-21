/* v38.31-opengl-inimigos50 (Joelmir 2026-12-13): inimigos +50%
 * mais fortes APENAS -- recompensa e informante iguais, abaixo
 * do Veterano/Hard (+125% danger). Desvio declarado NAO-original.
 *
 * Danger de inimigo provado no binario pristino 116 (distinto do
 * 0.85/1/1.25 do power esperado v38.4, que NAO e tocado):
 * NPCFactory::getDangerLevelFactors() 0x0116c96c devolve
 * DangerLevelFactors{float hull, shield, damage} da tabela
 * DangerDependentAttributes (ConfigNpc, danger 0..40 + eventos
 * 9000+), escolhida por tipo de missao e, no grind, por
 * dificuldade Easy/Medium/Hard = 0.66/1/2.25 x base (censo
 * data-v38.25.pdb: 106 registos, ex. danger10 base 1.260983,
 * Easy 0.832249, Hard 2.837213 na lista normal; gemeo Chn Hard
 * 1.52x). NPCFactory::applyDangerLevelFactors(Entity)
 * 0x0116a724 soma os 3 factores aos modificadores Hull (+40),
 * Shield (+12/+84) e armas Arming (projectil/beam/bomba) e
 * recalcula max/current. E o UNICO caminho hull/shield/dano via
 * DangerLevel; recompensa XP/creditos/pecas, bounty, chance de
 * informante e power esperado/Pain nao leem estes factores
 * (tabelas proprias em block_b.cpp, intactas).
 *
 * Isolamento (getDangerLevelFactors sozinho NAO serve: tambem e
 * lido por DeviceLogicFactory p/ devices de qualquer nave e por
 * MissionSetDamageOnCollisionLaserScaledValue -- escalar ai
 * fortalecia jogador/wingmen/comboio): flag levantada SO
 * durante applyDangerLevelFactors de entidade HOSTIL
 * (IdentityComponent factionType +8 == HostileA3/HostileB4, enum
 * provado na v38.29; lookup de componente replicado do padrao
 * getStanding/apply: world=[entity], typeId IdentitySystem,
 * desc=[[world+4]+typeId*4], idx=[entity+[desc+0xc]] !=
 * Component::InvalidId, comp=[[desc+0x2c]+idx*4]). Nesse
 * instante getDangerLevelFactors devolve copia estatica com os
 * 3 factores x1.5; fora dele devolve o ponteiro original
 * intacto (tabela partilhada nunca mutada). Player2 (jogador,
 * Saya/Kyrrk, comboio/aliados), Neutral1, ausente ou lookup
 * falhado = x1 fail-closed.
 *
 * Quem entra: tudo o que passa por applyDangerLevelFactorsAsync
 * (fila NPCFactory::update) com faction hostil no spawn --
 * inimigos SpawnNPCs, boss + entourage (SpawnBoss), big ships
 * hostis (SpawnBigShip/SpawnEntities), killer drones, anexos
 * hostis. Tutorial/evento hostis tambem (danger0 factor 0 na
 * maioria dos triples: x1.5 de 0 = 0; sem prova de quebra).
 * Mudanca de faction depois do spawn nao re-aplica (aliado que
 * vira hostil fica x1, hostil que vira aliado mantem x1.5).
 * Devices inimigos (DeviceLogicFactory le getDanger fora do
 * apply, sem contexto de entidade) e laser de colisao de script
 * ficam x1 -- declarado, fail-closed.
 *
 * Escala declarada: factor danger x1.5 (Easy 0.66->0.99,
 * Medium 1->1.5, Hard 2.25->3.375 em unidades de base; o
 * incremento +50% fica abaixo dos +125% do Hard/Veterano).
 * Como o stat efectivo e base*(modificador+factor) com
 * modificador ~1, o ganho efectivo hull/shield/dano e
 * (1+1.5f)/(1+f): danger1 Medium f=0.085 -> +3.9%, danger10
 * f=1.261 -> +27.9%, danger20 f=4.112 -> +40.2%, danger40
 * f=25.133 -> +48.1% (tende p/ +50%). Interacao v38.29:
 * quantidade hostil x2 (cap12) E forca danger x1.5 ao mesmo
 * tempo -- guerra dobrada mais dura, recompensa igual.
 *
 * v38.35 (Joelmir): perigo por dificuldade escolhida Facil=1,
 * As=2, Veterano=3 (ajuste NAO-original declarado), substituindo
 * o efectivo v38.31-v38.34 0.99/1.5/3.375 (=original
 * 0.66/1/2.25 x1.5). Ambito exacto provado no binario:
 * getDangerLevelFactors 0x116c96c so usa a dificuldade
 * (MissionController+0xac, de MissionData+0x20) no tipo 0
 * grind/contrato (MissionController+0xa8 tipo, de
 * MissionData+0x1c; listas +0x14/+0x20/+0x2c). Freelance2
 * (+0x38), distress5 (+0x44), tipo4 (+0x50), evento6 (+0x5c),
 * boss1/outros (+0x68) tem listas fixas sem escolha de
 * dificuldade no perigo, tutorial3 factores zero: esses mantem
 * o x1.5 hostil v38.34, sem escala inventada. No tipo 0 o
 * multiplicador sobre os factores devolvidos passa a
 * alvo/original: Facil 1/0.66, As 2/1, Veterano 3/2.25, logo
 * perigo final 1/2/3 exacto sobre a tabela base. Recompensas,
 * bounty, XP e matriz de informante nao leem estes factores
 * (tabelas proprias block_b) e ficam inalterados. Lookup da
 * missao falhado/tipo!=0/dificuldade fora de 0..2: x1.5
 * v38.34 fail-closed.
 * v38.45 (Joelmir): perigo contrato tipo0 Facil=1.5, As=2.5,
 * Veterano=3.5 (antes 1/2/3 v38.35); multiplicador
 * alvo/original 1.5/0.66, 2.5/1, 3.5/2.25. Ambito igual:
 * so tipo0 alimenta perigo nativo por dificuldade;
 * boss/freelance/distress/evento/tutorial/outros mantem
 * x1.5 v38.34 sem escala inventada. Recompensas/bounty/XP
 * e matriz informante inalterados (nao leem factores).
 * v38.53-opengl-ia-ajuste (base/rollback v38.52; log
 * wave1_3_xim7 contrato As bandaB 10 hostis factor0.9646
 * morte ~10-20s): perigo contrato volta aos valores
 * v38.35 (acima do original 0.66/1/2.25). Outros tipos
 * x1.5 v38.34 intactos. So numeros: IA v38.52 intacta.
 * v38.63-opengl-dificuldade-wingmen-fracas (base/rollback
 * v38.62; log wave1_0_k8bo tudo As, jogador fragil forca
 * 874 vs esperado 1050, wingmen tanques): perigo contrato
 * tipo0 baixa para 0.75 / 1.5 / 2.5 por dificuldade
 * (Facil/As/Veterano, multiplicador alvo/original
 * 0.75/0.66, 1.5/1, 2.5/2.25; As fica abaixo do
 * Veterano original 2.25) e chefe/historia tipo1 passa
 * de x1.5 para x1.25 sobre os factores da sua lista
 * fixa. Outros tipos e lookup falhado mantem x1.5
 * fail-closed. Recompensas/bounty/XP/informante/power
 * nao leem estes factores e ficam inalterados. */
/* v38.104 (Joelmir 2026-12-18): perigo ORIGINAL em tudo --
 * contrato tipo0 0.66/1/2.25 (lista nativa, escala 1.0),
 * chefe/historia tipo1 x1.0, outros tipos/lookup falhado
 * x1.0 (antes x1.5 nosso; falha = original, sem bonus de
 * perigo inventado). Por cima, bonus Pain invertido
 * proporcional: inimigos vida/escudo/regen/dano +defice de
 * power do jogador, teto +25%, mirando o multiplicador
 * EFECTIVO 1+f: f'=(1+f)*(1+b)-1. Jogador/wingmen sem nerf
 * (block_b). Devices inimigos e laser de colisao de script
 * fora deste caminho, declarado. */
extern "C" float p116_pain_bonus();
/* v38.123 logs quentes: danger por fluxo separado (factores/
 * x1/perigo-original; antes chave unica alternava get/apply e
 * nunca suprimia: 87 linhas no log v38.121). Funcao perigo/Pain
 * intacta; log so quando a chave do fluxo muda ou a cada 500
 * repeticoes, suprimidos reais contados na linha. Sincrono. */
static int g_danger_log_suprimidos[3] = {0, 0, 0};
static int g_danger_log_ultimo_suprimidos = 0;
static long long g_danger_log_chave[3] = {-1, -1, -1};
static bool DangerLogPassa(int fluxo, long long chave) {
    if (chave != g_danger_log_chave[fluxo]) {
        g_danger_log_chave[fluxo] = chave;
        g_danger_log_ultimo_suprimidos = g_danger_log_suprimidos[fluxo];
        g_danger_log_suprimidos[fluxo] = 0;
        return true;
    }
    if (++g_danger_log_suprimidos[fluxo] >= 500) {
        g_danger_log_ultimo_suprimidos = g_danger_log_suprimidos[fluxo];
        g_danger_log_suprimidos[fluxo] = 0;
        return true;
    }
    return false;
}
static uintptr_t g_danger_get_tramp = 0;
static uintptr_t g_danger_apply_tramp = 0;
static uintptr_t g_danger_identity_typeid = 0;
static uintptr_t g_danger_invalid_id = 0;
static int g_danger_boost_active = 0;
static float g_danger_scaled[3] = {0.0f, 0.0f, 0.0f};
static uintptr_t g_danger_mission_controller = 0;
static float g_danger_scale = 1.0f;
static float g_danger_target = -1.0f;
static int g_danger_mission_type = -1;
static int g_danger_difficulty = -1;

static uintptr_t DangerGetFactorsHook(uintptr_t self)
{
    using Fn = uintptr_t (*)(uintptr_t);
    const uintptr_t factors = ((Fn)g_danger_get_tramp)(self);
    if (!g_danger_boost_active || !factors) return factors;
    const float *f = (const float *)factors;
    float bonus = p116_pain_bonus();
    if (!(bonus >= 0.0f) || bonus > 0.25f) bonus = 0.0f;  // fail-closed
    for (int i = 0; i < 3; i++) {
        const float fi = f[i];
        /* f negativo/nao-finito: sem bonus, factor original. */
        g_danger_scaled[i] = (fi >= 0.0f && fi < 1.0e6f)
            ? (1.0f + fi) * (1.0f + bonus) - 1.0f
            : fi;
    }
    if (DangerLogPassa(0, ((long long)(g_danger_mission_type + 2) << 40) |
                       ((long long)(g_danger_difficulty + 2) << 32) |
                       (long long)(bonus * 10000.0f)))
        glog("danger: v38.123 teto500 factores hull %.4f->%.4f shield %.4f->%.4f dano %.4f->%.4f (perigo original x1.0 tipo=%d dificuldade=%d perigo-alvo=%.2f bonus-pain=+%.2f%% suprimidos=%d)",
             (double)f[0], (double)g_danger_scaled[0],
             (double)f[1], (double)g_danger_scaled[1],
             (double)f[2], (double)g_danger_scaled[2],
             g_danger_mission_type, g_danger_difficulty,
             (double)g_danger_target, (double)(bonus * 100.0f),
             g_danger_log_ultimo_suprimidos);
    return (uintptr_t)g_danger_scaled;
}

/* faction da entidade ou -1 (fail-closed). Padrao de lookup
 * provado em IdentitySystem::getStanding 0x14aec84. */
static int DangerEntityFaction(uintptr_t entity)
{
    if (!entity || !g_danger_identity_typeid || !g_danger_invalid_id)
        return -1;
    const uintptr_t world = *(const uintptr_t *)entity;
    if (!world) return -1;
    using TypeIdFn = uint32_t (*)();
    const uint32_t type_id = ((TypeIdFn)g_danger_identity_typeid)();
    if (type_id >= *(const uint32_t *)(world + 0x74)) return -1;
    const uintptr_t descs = *(const uintptr_t *)(world + 4);
    if (!descs) return -1;
    const uintptr_t desc = *(const uintptr_t *)(descs + type_id * 4);
    if (!desc) return -1;
    const uint32_t idx =
        *(const uint32_t *)(entity + *(const uint32_t *)(desc + 0xc));
    if (idx == *(const uint32_t *)g_danger_invalid_id) return -1;
    const uintptr_t comps = *(const uintptr_t *)(desc + 0x2c);
    if (!comps) return -1;
    const uintptr_t comp = *(const uintptr_t *)(comps + idx * 4);
    if (!comp) return -1;
    return *(const int32_t *)(comp + 8);
}

/* v38.104: perigo original em tudo. Escala sobre os
 * factores nativos sempre 1.0; perigo-alvo so para log:
 * contrato tipo0 0.66/1/2.25 por dificuldade, chefe tipo1
 * 1.0, outros tipos 1.0, lookup falhado 1.0. */
static void DangerMissionScale(uintptr_t npc_factory)
{
    g_danger_scale = 1.0f;
    g_danger_target = 1.0f;
    g_danger_mission_type = -1;
    g_danger_difficulty = -1;
    if (!npc_factory || !g_danger_mission_controller) return;
    const uintptr_t game_logic = *(const uintptr_t *)(npc_factory + 0x48);
    if (!game_logic || (game_logic & 3u)) return;
    using CtrlFn = uintptr_t (*)(uintptr_t);
    const uintptr_t mission =
        ((CtrlFn)g_danger_mission_controller)(game_logic);
    if (!mission || (mission & 3u)) return;
    g_danger_mission_type = *(const int32_t *)(mission + 0xa8);
    g_danger_difficulty = *(const int32_t *)(mission + 0xac);
    if (g_danger_mission_type == 0) {
        if (g_danger_difficulty == 0) g_danger_target = 0.66f;
        else if (g_danger_difficulty == 1) g_danger_target = 1.0f;
        else if (g_danger_difficulty == 2) g_danger_target = 2.25f;
    }
}
static const char *DangerDifficultyName(int difficulty)
{
    return difficulty == 0 ? "Facil" : difficulty == 1 ? "As"
           : difficulty == 2 ? "Veterano" : "?";
}

static int DangerApplyHook(uintptr_t self, uintptr_t entity)
{
    using Fn = int (*)(uintptr_t, uintptr_t);
    const int faction = DangerEntityFaction(entity);
    if (faction != 3 && faction != 4) {
        if (DangerLogPassa(1, 1000000LL + faction))
            glog("danger: v38.123 teto500 x1 faction=%d (jogador/wingmen/comboio/neutro/ausente, factores originais suprimidos=%d)",
                 faction, g_danger_log_ultimo_suprimidos);
        return ((Fn)g_danger_apply_tramp)(self, entity);
    }
    DangerMissionScale(self);
    g_danger_boost_active = 1;
    const int applied = ((Fn)g_danger_apply_tramp)(self, entity);
    g_danger_boost_active = 0;
    /* v38.52 IA equilibrada: cada hostil novo (incl.
     * reforcos/boss/escolta) regista + sensor maior
     * + sem pausa; excepcoes dentro de OnHostileSpawn
     * (v38.62: KillerDrone excluido, DoNothing=ataque). */
    ia_eq::OnHostileSpawn(entity, g_danger_mission_type);
    if (DangerLogPassa(2, ((long long)(g_danger_mission_type + 2) << 40) |
                       ((long long)(g_danger_difficulty + 2) << 32) |
                       ((long long)faction << 24) |
                       (long long)(p116_pain_bonus() * 10000.0f)))
        glog("danger: v38.123 teto500 perigo-original x%.4f faction=%d applied=%d tipo=%d dificuldade=%d(%s) perigo-alvo=%.2f bonus-pain=+%.2f%% (contrato original0.66/1/2.25; chefe tipo1 x1.0; outros/lookup x1.0; recompensa/bounty/XP/informante iguais suprimidos=%d)",
             (double)g_danger_scale, faction, applied,
             g_danger_mission_type, g_danger_difficulty,
             DangerDifficultyName(g_danger_difficulty),
             (double)g_danger_target, (double)(p116_pain_bonus() * 100.0f),
             g_danger_log_ultimo_suprimidos);
    return applied;
}

static void InstallEnemyDanger50()
{
    const uintptr_t get_fn = resolve_sym2(
        "_ZN10NPCFactory21getDangerLevelFactorsEv") & ~1u;
    const uintptr_t apply_fn = resolve_sym2(
        "_ZN10NPCFactory23applyDangerLevelFactorsERN2ae3ecs6EntityE") & ~1u;
    g_danger_identity_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS14IdentitySystemEE9getTypeIdEv");
    g_danger_invalid_id = resolve_sym2(
        "_ZN2ae3ecs9Component9InvalidIdE");
    g_danger_mission_controller = resolve_sym2(
        "_ZNK9GameLogic16getControllerRefI17MissionControllerEERT_v");
    static const uint16_t kGetHead[] = {0xb5b0, 0xaf02, 0xb088, 0x4605};
    static const uint16_t kApplyHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb083};
    if (!get_fn || (get_fn & 3) != 0 ||
        check_hook(get_fn, kGetHead, 4, 0) != 1 ||
        !apply_fn || (apply_fn & 3) != 0 ||
        check_hook(apply_fn, kApplyHead, 4, 0) != 1 ||
        !g_danger_identity_typeid || !g_danger_invalid_id ||
        !g_danger_mission_controller) {
        glog("danger: getDangerLevelFactors/applyDangerLevelFactors/Identity nao encontrados ou prologo inesperado, factores originais ficam (x1)");
        g_hooks_expected += 2;
        hook_failed("danger::inimigos50");
        return;
    }
    g_danger_get_tramp = make_trampoline(get_fn, 8);
    if (!g_danger_get_tramp ||
        !install_hook_stub(get_fn, (uintptr_t)&DangerGetFactorsHook,
                           "danger::getDangerLevelFactors")) {
        g_danger_get_tramp = 0;
        g_hooks_expected++;
        hook_failed("danger::applyDangerLevelFactors");
        glog("danger: hook getDangerLevelFactors falhou, factores originais ficam (x1)");
        return;
    }
    g_danger_apply_tramp = make_trampoline(apply_fn, 8);
    if (!g_danger_apply_tramp ||
        !install_hook_stub(apply_fn, (uintptr_t)&DangerApplyHook,
                           "danger::applyDangerLevelFactors")) {
        /* get hook instalado mas flag nunca levanta: x1 inerte. */
        g_danger_apply_tramp = 0;
        glog("danger: hook applyDangerLevelFactors falhou, factores originais ficam (x1)");
        return;
    }
    glog("danger: v38.104 perigo original instalado (contrato tipo0 0.66/1/2.25; chefe tipo1 x1.0; freelance/distress/evento/tutorial/outros/lookup x1.0; bonus Pain proporcional teto25 hostis; jogador/wingmen/comboio/neutros sem bonus; recompensa/bounty/XP/informante iguais)");
}
