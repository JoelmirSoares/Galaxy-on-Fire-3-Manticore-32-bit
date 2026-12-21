/* v38.35-opengl-wingmen-faccao: faccao Player=2 directa nas
 * wingmen Saya/Kyrrk no spawn (desvio declarado: wingmen
 * fabricadas, faccao forcada; base v38.34-opengl-wingmen-falas-fix,
 * rollback v38.34).
 *
 * Causa provada (WINGMEN-NAO-ATACAM.md / WINGMEN-NAO-FALAM.md +
 * analise estatica v38.35): wingman so ataca alvo com
 * getStanding==3 Hostile (isAPotentialTarget 0x159e014, cmp #3) e
 * inimigo idem (getEnemiesInRange 0x13b7224). O prototipo jogavel
 * do pool CHANGE (277/277 censados em data-v38.25.pdb) tem
 * Identity mas so com campo de raca (3/4/6); sem campo de faccao,
 * o IdentityComponent nasce Neutral=1 (ctor do buffer
 * 0x1085118: +8=1, +0xc=2, flags 0). Standing Neutral<->HostileA/B
 * =1 na StandingList dos dados (Player2<->HostileA3/HostileB4=3),
 * logo nao atacam, nao sao atacados e as falas de combate
 * (KILL/KILLED/NEED_HELP/THANKS) nunca disparam.
 * spawnWingman_ 0x119e2d0 nao cria nem define Identity.
 *
 * Componentes de mira NAO sao a causa e NAO sao criados aqui:
 * pool 277/277 ja tem ArmingAgent (startAttacking 0x159a5c4 exige
 * ArmingAgentComponent e escreve o alvo em +0x50),
 * InterestSource (updateInterestSources 0x14e9484) e
 * Arming/Aiming; Perception e adicionada pelo spawnWingman_ com
 * sensorRange +0x30=1500.0. Criar duplicados seria invencao.
 *
 * Correccao: wrap em spawnWingman_ (unico chamador
 * createWingman_ 0x119dc42, so wingmen, nunca jogador/NPC).
 * Apos o original devolver a entidade (r0), replicar o padrao
 * nativo NPCFactory::overrideFaction 0x116bc94: sistema Identity
 * via world, newComponent (devolve o existente; descriptor
 * ignorado pela implementacao 0x1084ffc, r2 nao lido), escrever
 * Identity+8=2 (Player) e +0x10=1 (flag faccao definida, como
 * convertWingmanIntoFriend 0x159db7c). Raca +0xc intocada.
 * Presenca de WingmanComponent verificada antes de escrever
 * (fail-closed). Qualquer simbolo/offset divergente ou lookup
 * falhado: log ASSERT, entidade intacta, comportamento passivo
 * actual, nunca crash. Mind-control posterior continua a poder
 * converter (convertWingmanIntoEnemy/Friend escrevem +8).
 * Pain/armas rating 0 intocados (dano fraco, nao bloqueio). */
namespace wingmen_faccao {
static uintptr_t g_spawn_tramp = 0;
static uintptr_t g_identity_typeid = 0;
static uintptr_t g_wingman_typeid = 0;
static uintptr_t g_identity_new = 0;
static uintptr_t g_invalid_id = 0;
static uintptr_t g_get_standing = 0;
static uintptr_t g_aidanger_typeid = 0; /* v38.42 defenseLevel */

/* Componente do sistema typeid_fn na entidade, ou 0. Padrao de
 * lookup do jogo (getStanding 0x14aec84 / block_danger):
 * world=[entity], desc=[[world+4]+typeId*4],
 * idx=[entity+[desc+0xc]] != InvalidId, comp=[[desc+0x2c]+idx*4].
 * Devolve tambem o sistema (desc) em *sys_out quando valido. */
static uintptr_t FaccaoComponent(uintptr_t entity, uintptr_t typeid_fn,
                                 uintptr_t *sys_out)
{
    if (sys_out) *sys_out = 0;
    if (!entity || (entity & 3u) || !typeid_fn || !g_invalid_id)
        return 0;
    const uintptr_t world = *(const uintptr_t *)entity;
    if (!world || (world & 3u)) return 0;
    using TypeIdFn = uint32_t (*)();
    const uint32_t type_id = ((TypeIdFn)typeid_fn)();
    if (type_id >= *(const uint32_t *)(world + 0x74)) return 0;
    const uintptr_t descs = *(const uintptr_t *)(world + 4);
    if (!descs || (descs & 3u)) return 0;
    const uintptr_t desc = *(const uintptr_t *)(descs + type_id * 4);
    if (!desc || (desc & 3u)) return 0;
    if (sys_out) *sys_out = desc;
    const uint32_t idx =
        *(const uint32_t *)(entity + *(const uint32_t *)(desc + 0xc));
    if (idx == *(const uint32_t *)g_invalid_id || idx >= 1000000u)
        return 0;
    const uintptr_t comps = *(const uintptr_t *)(desc + 0x2c);
    if (!comps || (comps & 3u)) return 0;
    const uintptr_t comp = *(const uintptr_t *)(comps + idx * 4);
    if (!comp || (comp & 3u)) return 0;
    return comp;
}

static void FaccaoSetPlayer(int slot, uint32_t uid, uintptr_t entity,
                            uintptr_t player)
{
    const char *pilot = slot == 0 ? "slot0" : slot == 1 ? "slot1" : "?";
    /* So entidades wingmen: spawnWingman_ so e chamado por
     * createWingman_, e mesmo assim exige WingmanComponent. */
    if (!FaccaoComponent(entity, g_wingman_typeid, 0)) {
        glog("faccao-wing: ASSERT FAILED v38.35 slot=%d %s uid=%u entidade=0x%lx sem WingmanComponent, faccao NAO forcada (fail-closed, passivo)",
             slot, pilot, uid, (unsigned long)entity);
        return;
    }
    uintptr_t identity_sys = 0;
    const uintptr_t before =
        FaccaoComponent(entity, g_identity_typeid, &identity_sys);
    const int old_faction =
        before ? *(const int32_t *)(before + 8) : -1;
    if (!identity_sys || !g_identity_new) {
        glog("faccao-wing: ASSERT FAILED v38.35 slot=%d %s uid=%u entidade=0x%lx sem IdentitySystem/newComponent, faccao NAO forcada (fail-closed, passivo)",
             slot, pilot, uid, (unsigned long)entity);
        return;
    }
    /* Padrao overrideFaction: newComponent devolve o Identity
     * existente do prototipo (ou cria Neutral=1 se ausente);
     * descriptor ignorado pela implementacao, buffer zerado. */
    alignas(8) unsigned char descriptor[16] = {};
    using NewFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t);
    const uintptr_t comp = ((NewFn)g_identity_new)(
        identity_sys, entity, (uintptr_t)descriptor);
    if (!comp || (comp & 3u)) {
        glog("faccao-wing: ASSERT FAILED v38.35 slot=%d %s uid=%u entidade=0x%lx newComponent Identity falhou, faccao NAO forcada (fail-closed, passivo)",
             slot, pilot, uid, (unsigned long)entity);
        return;
    }
    *(int32_t *)(comp + 8) = 2;        /* FactionType Player */
    *(unsigned char *)(comp + 0x10) = 1; /* faccao definida */
    const int now_faction = *(const int32_t *)(comp + 8);
    int standing_player = -1;
    if (g_get_standing && player && !(player & 3u)) {
        using StandingFn = int (*)(uintptr_t, uintptr_t, uintptr_t);
        standing_player =
            ((StandingFn)g_get_standing)(identity_sys, entity, player);
    }
    glog("faccao-wing: v38.35 slot=%d %s uid=%u entidade=0x%lx Identity faccao %d->%d Player (standing p/ jogador=%d Friendly esperado 2; HostileA/B=3 pela StandingList; desvio declarado wingmen fabricadas)",
         slot, pilot, uid, (unsigned long)entity, old_faction,
         now_faction, standing_player);
    if (now_faction != 2)
        glog("faccao-wing: ASSERT FAILED v38.35 slot=%d %s faccao lida %d != 2 apos escrita",
             slot, pilot, now_faction);
}


/* v38.45 defenseLevel wingmen 2->6 (v38.42 pos 4; desvio
 * declarado): Joelmir reportou wingmen quase nao atacados/
 * inimigos nao acertam. Orcamento AIDanger: soma attackLevel
 * (tipico1) dos atacantes registados + candidato <=
 * defenseLevel do alvo (canBeAttackedBy 0x13b3168 pristino:
 * comparacao inteira pura, sem clamp/indexacao; getDefense
 * DangerLevel devolve comp+8, default1). Dados: jogavel2,
 * turret/boss4, NPC0 -- 6 acima do maximo dados mas seguro
 * na semantica (so orcamento). Com 4-8 hostis vivos
 * (dobrados) 4/alvo ainda deixava maioria em FightIdle miss
 * forcado; 6 deixa maioria acertar em cada wingman.
 * Jogador fica 2. Outro elo precisao hostil vs wingman: nao
 * provado (hostis sem quota killRatio, miss scriptado por
 * job AIJob+0x12; FightIdle e consequencia do orcamento).
 * AIDangerComponent+8 lido ao vivo, sem cache. Escrita so
 * instancia wingman, guardas entity!=player +
 * WingmanComponent; old so 2/4/6 idempotente; comp ausente
 * nao cria, fail-closed. */
static void DefesaSet6(int slot, uint32_t uid, uintptr_t entity,
                       uintptr_t player)
{
    if (!g_aidanger_typeid || !entity || entity == player ||
        !FaccaoComponent(entity, g_wingman_typeid, 0)) {
        glog("defesa-wing: ASSERT FAILED v38.45 slot=%d uid=%u entidade=0x%lx sem AIDanger typeid/WingmanComponent ou ==jogador, defense NAO forcada (fail-closed)",
             slot, uid, (unsigned long)entity);
        return;
    }
    const uintptr_t comp = FaccaoComponent(entity, g_aidanger_typeid, 0);
    if (!comp) {
        glog("defesa-wing: ASSERT FAILED v38.45 slot=%d uid=%u entidade=0x%lx sem AIDangerComponent, nao criar (fail-closed, orcamento original)",
             slot, uid, (unsigned long)entity);
        return;
    }
    const int32_t old = *(const int32_t *)(comp + 8);
    if (old != 2 && old != 4 && old != 6) {
        glog("defesa-wing: ASSERT FAILED v38.45 slot=%d uid=%u defense=%d inesperado (esperado 2/4/6), nao escrever (fail-closed)",
             slot, uid, old);
        return;
    }
    *(int32_t *)(comp + 8) = 6;
    int32_t player_def = -1;
    if (player && !(player & 3u)) {
        const uintptr_t pc = FaccaoComponent(player, g_aidanger_typeid, 0);
        if (pc) player_def = *(const int32_t *)(pc + 8);
    }
    glog("defesa-wing: v38.45 slot=%d uid=%u entidade=0x%lx defenseLevel %d->6 attackLevel=%d jogador defense=%d (esperado 2 v38.67 distribuicao 2 jogador resto wingmen; ate 6 atacantes reais attackLevel1 por wingman, resto dos vivos cabe nas wingmen)",
         slot, uid, (unsigned long)entity, old,
         *(const int32_t *)(comp + 0xc), player_def);
}

/* v38.52 IA equilibrada (decisoes Joelmir 2026-12-15 ponto a
 * ponto; base v38.51, rollback v38.51): distribuicao muda
 * de 5 (v38.51) para 3 atacando o jogador, resto nas
 * wingmen. defenseLevel jogador ->3 no spawnWingman_
 * (entidade explicita, identidade provada). Wingmen mantem
 * defenseLevel6 + miss limpo; excesso no jogador tem
 * canBeAttackedBy falso e calcEnemyValue_ x0,5, resto
 * prefere wingmen. Erro forcado contra jogador menor no
 * hook miss (1/6 consultas limpas v38.53 ajuste, IA
 * ativa). Restritas solo defesa4+pausa metade+miss limpo v38.54
 * (old4 restrita / old6 legado repoem 3 se entidade
 * persistir p/ missao com wingmen). Tutorial/
 * evento sem spawnWingman intactos. Idempotente old
 * 2/3/4/5/6, outro valor nao escreve, fail-closed.
 * Excepcoes nativas: attackLevel0/Energy furam orcamento. */
static void DefesaJogador3(int slot, uintptr_t player)
{
    if (!g_aidanger_typeid || !player || (player & 3u) ||
        FaccaoComponent(player, g_wingman_typeid, 0)) {
        glog("defesa-jogador: ASSERT FAILED v38.52 slot=%d jogador=0x%lx sem AIDanger typeid ou com WingmanComponent, defense NAO forcada (fail-closed, orcamento original2)",
             slot, (unsigned long)player);
        return;
    }
    const uintptr_t comp = FaccaoComponent(player, g_aidanger_typeid, 0);
    if (!comp) {
        glog("defesa-jogador: ASSERT FAILED v38.52 slot=%d sem AIDangerComponent jogador, nao criar (fail-closed, orcamento original2)",
             slot);
        return;
    }
    const int32_t old = *(const int32_t *)(comp + 8);
    if (old != 2 && old != 3 && old != 4 && old != 5 && old != 6) {
        glog("defesa-jogador: ASSERT FAILED v38.52 slot=%d defense jogador=%d inesperado (esperado 2/3/4/5/6), nao escrever (fail-closed)",
             slot, old);
        return;
    }
    *(int32_t *)(comp + 8) = 2; /* v38.67: 2 atacam jogador, resto wingmen */
    glog("defesa-jogador: v38.67 slot=%d defenseLevel jogador %d->2 (distribuicao 2 atacando jogador resto wingmen defesa6, erro forcado jogador 1/12 limpo 11/12 mantido v38.99, so missoes com wingmen, desvio declarado)",
         slot, old);
}

static uintptr_t SpawnWingmanHook(uintptr_t self, int slot, uint32_t uid,
                                  uintptr_t player)
{
    using Fn = uintptr_t (*)(uintptr_t, int, uint32_t, uintptr_t);
    const uintptr_t entity = ((Fn)g_spawn_tramp)(self, slot, uid, player);
    if (entity) {
        FaccaoSetPlayer(slot, uid, entity, player);
        DefesaJogador3(slot, player);
        DefesaSet6(slot, uid, entity, player);
        EscalaWingman42(slot, uid, entity, player);
    }
    else
        glog("faccao-wing: v38.35 slot=%d uid=%u spawnWingman_ devolveu entidade nula, sem faccao (fail-closed)",
             slot, uid);
    return entity;
}
}  // namespace wingmen_faccao

static void InstallWingmenFaccao()
{
    using namespace wingmen_faccao;
    g_identity_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS14IdentitySystemEE9getTypeIdEv");
    g_wingman_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS13WingmanSystemEE9getTypeIdEv");
    g_identity_new = resolve_sym2(
        "_ZN2ae3ecs17DefaultBaseSystemIN3ECS14IdentitySystemENS2_17IdentityComponentELb0EE12newComponentERNS0_6EntityERKNS0_9Component10DescriptorE");
    g_invalid_id = resolve_sym2("_ZN2ae3ecs9Component9InvalidIdE");
    g_get_standing = resolve_sym2(
        "_ZNK3ECS14IdentitySystem11getStandingERKN2ae3ecs6EntityES5_");
    /* v38.42: simbolo a parte, falta nao derruba faccao */
    g_aidanger_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS14AIDangerSystemEE9getTypeIdEv");
    /* spawnWingman_ 0x119e2d0 mod4=0: push.w(4)+add(2)+sub(2)=8B
     * em fronteira de instrucao Thumb (gate sim deriva dos bytes
     * pristinos; nunca cortar instrucao, licao v38.33). */
    static const uint16_t kSpawnHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb0b9};
    const uintptr_t fn = resolve_sym2(
        "_ZN17WingmanController13spawnWingman_EijRN2ae3ecs6EntityE") & ~1u;
    if (!fn || (fn & 3u) || check_hook(fn, kSpawnHead, 4, 0) != 1 ||
        !g_identity_typeid || !g_wingman_typeid || !g_identity_new ||
        !g_invalid_id || !g_get_standing) {
        g_hooks_expected++;
        hook_failed("faccao::spawnWingman_");
        glog("faccao-wingmen: v38.35 NAO instalado (simbolo/prologo divergente, fail-closed, wingmen passivos como v38.34)");
        return;
    }
    g_spawn_tramp = make_trampoline(fn, 8);
    if (!g_spawn_tramp) {
        g_hooks_expected++;
        hook_failed("faccao::spawnWingman_");
        glog("faccao-wingmen: v38.35 trampolim falhou, NAO instalado (fail-closed, wingmen passivos como v38.34)");
        return;
    }
    if (!install_hook_stub(fn, (uintptr_t)&SpawnWingmanHook,
                           "faccao::spawnWingman_")) {
        g_spawn_tramp = 0;
        glog("faccao-wingmen: v38.35 hook falhou, NAO instalado (fail-closed, wingmen passivos como v38.34)");
        return;
    }
    glog("faccao-wingmen: v38.35 instalado (faccao Player=2 Saya/Kyrrk no spawnWingman_, padrao overrideFaction, so wingmen, fail-closed, sem componentes novos ArmingAgent/InterestSource/Perception ja presentes, desvio declarado)");
}

/* v38.35 aggro/precisao (Joelmir: wingmen mais sujeitas a
 * ataques e a acertarem mais), ajuste declarado moderado e
 * ancorado:
 * - Aggro: sem peso jogador-vs-wingman no binario.
 *   handleThreats 0x13b8a7c -> getEnemiesInRange 0x13b7224
 *   (interest sources em alcance + standing==3 + isValidTarget,
 *   sem ordenacao/peso) -> commandAttack(vector). Com faccao
 *   Player=2 as wingmen entram na mesma lista hostil que o
 *   jogador, em pe de igualdade; nenhum peso extra inventado.
 * - Precisao: ArmingAgent descriptor vazio em todos os 346
 *   registos (defaults iguais NPC/wingman), Aiming igual,
 *   sensorRange 1500 = valor modal NPC (26/44; outros
 *   1200/5000/1000). O limitador especifico das wingmen e o
 *   killRatio (WingmanSystem+0xc4, setKillRatio_ 0x119ddb8 a
 *   partir de ConfigNpc): reachedKillLimit 0x159e52c alimenta
 *   updateEnforceMissMode 0x159cc6c e o comportamento homing,
 *   forcando falhanços depois da quota de kills. Valores
 *   originais nos dados: Facil 0.66, As 0.5, Veterano 0.33,
 *   boss/outros 0.22. Ajuste: subir um degrau original
 *   (0.22->0.33, 0.33->0.5, 0.5->0.66, 0.66 fica), sem numero
 *   novo, sem aimbot: o miss-mode continua a existir, so
 *   comeca mais tarde. Wrap pos-original em setKillRatio_,
 *   lookup WingmanSystem como o original (controller+4
 *   GameLogic -> LocationController -> activeWorld -> desc).
 *   Falha de lookup/valor desconhecido: ratio original fica,
 *   nunca crash. */
static uintptr_t g_kr_tramp = 0;
static uintptr_t g_kr_location_controller = 0;
static uintptr_t g_kr_active_world = 0;
static uintptr_t g_kr_wingman_typeid = 0;

static void KillRatioHook(uintptr_t self)
{
    using Fn = void (*)(uintptr_t);
    ((Fn)g_kr_tramp)(self);
    if (!self || (self & 3u)) return;
    const uintptr_t game_logic = *(const uintptr_t *)(self + 4);
    if (!game_logic || (game_logic & 3u)) return;
    using CtrlFn = uintptr_t (*)(uintptr_t);
    const uintptr_t location =
        ((CtrlFn)g_kr_location_controller)(game_logic);
    if (!location || (location & 3u)) return;
    const uintptr_t world = ((CtrlFn)g_kr_active_world)(location);
    if (!world || (world & 3u)) return;
    using TypeIdFn = uint32_t (*)();
    const uint32_t type_id = ((TypeIdFn)g_kr_wingman_typeid)();
    const uint32_t count = *(const uint32_t *)(world + 0x74);
    if (type_id >= count) return;
    const uintptr_t descs = *(const uintptr_t *)(world + 4);
    if (!descs) return;
    const uintptr_t desc = *(const uintptr_t *)(descs + type_id * 4);
    if (!desc || (desc & 3u)) return;
    float *ratio = (float *)(desc + 0xc4);
    const float old = *ratio;
    float novo = old;
    if (old > 0.60f && old < 0.72f) novo = 0.66f;
    else if (old > 0.44f && old < 0.56f) novo = 0.66f;
    else if (old > 0.28f && old < 0.38f) novo = 0.5f;
    else if (old > 0.17f && old < 0.27f) novo = 0.33f;
    else {
        glog("killratio-wing: v38.35 ratio=%.3f fora dos degraus originais 0.22/0.33/0.5/0.66, fica original", (double)old);
        return;
    }
    *ratio = novo;
    glog("killratio-wing: v38.35 killRatio %.3f->%.3f (um degrau original acima; miss-mode comeca mais tarde, sem aimbot; aggro igual ao jogador pela faccao, sem peso inventado)",
         (double)old, (double)novo);
}

static void InstallWingmenKillRatio()
{
    const uintptr_t fn = resolve_sym2(
        "_ZN17WingmanController13setKillRatio_Ev") & ~1u;
    g_kr_location_controller = resolve_sym2(
        "_ZNK9GameLogic16getControllerRefI18LocationControllerEERT_v");
    g_kr_active_world = resolve_sym2(
        "_ZNK18LocationController11activeWorldEv");
    g_kr_wingman_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS13WingmanSystemEE9getTypeIdEv");
    /* prologo pristino 0x119ddb8: push.w {r4-r8,lr}; add r7,sp,#12;
     * sub sp,#16 = 8B, fronteira exacta. */
    static const uint16_t kKrHead[] = {0xe92d, 0x41f0, 0xaf03, 0xb084};
    if (!fn || (fn & 3) != 0 || check_hook(fn, kKrHead, 4, 0) != 1 ||
        !g_kr_location_controller || !g_kr_active_world ||
        !g_kr_wingman_typeid) {
        g_hooks_expected++;
        hook_failed("faccao::setKillRatio_");
        glog("killratio-wing: setKillRatio_/lookup nao encontrado ou prologo inesperado, killRatio original fica");
        return;
    }
    g_kr_tramp = make_trampoline(fn, 8);
    if (!g_kr_tramp ||
        !install_hook_stub(fn, (uintptr_t)&KillRatioHook,
                           "faccao::setKillRatio_")) {
        g_kr_tramp = 0;
        glog("killratio-wing: hook setKillRatio_ falhou, killRatio original fica");
        return;
    }
    glog("killratio-wing: v38.35 instalado (0.22->0.33, 0.33->0.5, 0.5->0.66, 0.66 fica; degraus originais ConfigNpc)");
}
