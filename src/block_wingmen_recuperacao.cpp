/* v38.99 wingmen recuperacao 30s fixos (decisao Joelmir
 * 2026-12-17; base v38.98, rollback v38.98).
 *
 * Censo corrigido: as 277 naves do plantel JA resolvem
 * AutoRecovery por heranca Template_Player_*_Base ->
 * Template_Player_Base (critico 0,001, tempo base 1,
 * volta 100%); entrada directa 0/277, resolvido 277/277.
 * Clonar Saya/Kyrrk seria errado: critico 1, tempo
 * 0,0001 = companheiro scriptado quase invulneravel.
 * Jogador seguro: createAndActivateShip destroi
 * AutoRecoveryComponent e handleDamage exclui jogador.
 *
 * Defeitos reais:
 * 1) setAutoRecoveryProperties_ multiplica tempo base1
 *    pelo factor dificuldade (30/70/90/60) em TODOS os
 *    wingmen a cada createWingman: slot0 fica ao
 *    quadrado (As 4900s), slot1 70s. Joelmir escolheu
 *    30s fixos sempre: wrap pos-original atribui
 *    comp+0xc=30 absoluto a cada wingman (idempotente,
 *    sem quadrado, wingman-only via getWingmen_).
 * 2) WingmanBehaviorDoNothing::start poe state0 e reset
 *    steering, mas NAO chama stopAttacking: alvo em
 *    ArmingAgent+0x50 e grupos de armas ficam vivos e
 *    ele continua a disparar durante a recuperacao
 *    (o que Joelmir viu). Wrap pos-original chama
 *    WingmanBehavior::stopAttacking(comp), que limpa
 *    alvo (-1) e grupos. makeDecision state0 nao
 *    procura alvo novo; fim da recuperacao repoe
 *    casco/escudo cheios e stopCurrentBehavior.
 * Fail-closed: simbolo/prologo/lookup divergente nao
 * escreve, log ASSERT, comportamento anterior fica. */
namespace wingmen_recuperacao {
static uintptr_t g_setauto_tramp = 0;
static uintptr_t g_donothing_tramp = 0;
static uintptr_t g_location_controller = 0;
static uintptr_t g_active_world = 0;
static uintptr_t g_get_wingmen = 0;
static uintptr_t g_autorecovery_typeid = 0;
static uintptr_t g_wingman_typeid = 0;
static uintptr_t g_invalid_id = 0;
static uintptr_t g_stop_attacking = 0;

static uintptr_t RecComponent(uintptr_t entity, uintptr_t typeid_fn)
{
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

static void SetAutoRecoveryHook(uintptr_t self)
{
    using Fn = void (*)(uintptr_t);
    ((Fn)g_setauto_tramp)(self);
    if (!self || (self & 3u)) return;
    const uintptr_t game_logic = *(const uintptr_t *)(self + 4);
    if (!game_logic || (game_logic & 3u) ||
        !g_location_controller || !g_active_world ||
        !g_get_wingmen || !g_autorecovery_typeid ||
        !g_wingman_typeid) {
        glog("recuperacao-wing: ASSERT FAILED v38.99 setAuto sem GameLogic/lookup, tempo original fica (fail-closed)");
        return;
    }
    using CtrlFn = uintptr_t (*)(uintptr_t);
    const uintptr_t location =
        ((CtrlFn)g_location_controller)(game_logic);
    if (!location || (location & 3u)) return;
    const uintptr_t world = ((CtrlFn)g_active_world)(location);
    if (!world || (world & 3u)) return;
    using GetFn = uintptr_t (*)(uintptr_t);
    const uintptr_t vec = ((GetFn)g_get_wingmen)(world);
    if (!vec || (vec & 3u)) {
        glog("recuperacao-wing: ASSERT FAILED v38.99 getWingmen_ nulo, tempo original fica (fail-closed)");
        return;
    }
    const uintptr_t begin = *(const uintptr_t *)vec;
    const uintptr_t end = *(const uintptr_t *)(vec + 4);
    if ((begin & 3u) || (end & 3u) || end < begin ||
        (end - begin) / 4 > 16) {
        glog("recuperacao-wing: ASSERT FAILED v38.99 lista wingmen invalida begin=0x%lx end=0x%lx, tempo original fica (fail-closed)",
             (unsigned long)begin, (unsigned long)end);
        return;
    }
    int fixed = 0, missing = 0;
    for (uintptr_t p = begin; p < end; p += 4) {
        const uintptr_t entity = *(const uintptr_t *)p;
        if (!entity || (entity & 3u) ||
            !RecComponent(entity, g_wingman_typeid)) {
            missing++;
            continue;
        }
        const uintptr_t comp =
            RecComponent(entity, g_autorecovery_typeid);
        if (!comp) {
            missing++;
            glog("recuperacao-wing: ASSERT FAILED v38.99 wingman entidade=0x%lx sem AutoRecoveryComponent, nao criar (fail-closed)",
                 (unsigned long)entity);
            continue;
        }
        const float crit = *(const float *)(comp + 8);
        const float old_time = *(const float *)(comp + 0xc);
        const float hull = *(const float *)(comp + 0x10);
        const int active = *(const unsigned char *)(comp + 0x14);
        *(float *)(comp + 0xc) = 30.0f;
        const float now_time = *(const float *)(comp + 0xc);
        fixed++;
        glog("recuperacao-wing: v38.99 wingman entidade=0x%lx AutoRecovery critico=%.4f tempo %.3f->%.1fs fixos volta=%.2f ativo=%d (parado invulneravel ate voltar cheio; sem quadrado slot0)",
             (unsigned long)entity, (double)crit,
             (double)old_time, (double)now_time, (double)hull,
             active);
        if (now_time != 30.0f)
            glog("recuperacao-wing: ASSERT FAILED v38.99 tempo lido %.3f != 30 apos escrita",
                 (double)now_time);
    }
    glog("recuperacao-wing: v38.99 setAutoRecoveryProperties_ wingmen=%d fixados30s=%d em_falta=%d",
         (int)((end - begin) / 4), fixed, missing);
}

static void DoNothingStartHook(uintptr_t self, uintptr_t comp)
{
    using Fn = void (*)(uintptr_t, uintptr_t);
    ((Fn)g_donothing_tramp)(self, comp);
    if (!self || (self & 3u) || !comp || (comp & 3u) ||
        !g_stop_attacking) {
        glog("recuperacao-wing: ASSERT FAILED v38.99 DoNothing sem comp/stopAttacking, armas como antes (fail-closed)");
        return;
    }
    using StopFn = void (*)(uintptr_t, uintptr_t);
    ((StopFn)g_stop_attacking)(self, comp);
    glog("recuperacao-wing: v38.99 DoNothing start state0 + stopAttacking (alvo armas limpo, parado sem disparar ate voltar)");
}
}  // namespace wingmen_recuperacao

static void InstallWingmenRecuperacao()
{
    using namespace wingmen_recuperacao;
    g_location_controller = resolve_sym2(
        "_ZNK9GameLogic16getControllerRefI18LocationControllerEERT_v");
    g_active_world = resolve_sym2(
        "_ZNK18LocationController11activeWorldEv");
    g_get_wingmen = resolve_sym2(
        "_ZN17WingmanController11getWingmen_ERKN2ae3ecs5WorldE");
    g_autorecovery_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS18AutoRecoverySystemEE9getTypeIdEv");
    g_wingman_typeid = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS13WingmanSystemEE9getTypeIdEv");
    g_invalid_id = resolve_sym2("_ZN2ae3ecs9Component9InvalidIdE");
    g_stop_attacking = resolve_sym2(
        "_ZNK3ECS15WingmanBehavior13stopAttackingERNS_16WingmanComponentE");

    /* setAutoRecoveryProperties_ 0x119dfc8 mod4=0:
     * push.w+add+sub=8B, sem PC-relative. */
    static const uint16_t kSetAutoHead[] = {0xe92d, 0x43f0, 0xaf03, 0xb081};
    const uintptr_t fn1 = resolve_sym2(
        "_ZN17WingmanController26setAutoRecoveryProperties_Ev") & ~1u;
    if (!fn1 || (fn1 & 3u) || check_hook(fn1, kSetAutoHead, 4, 0) != 1 ||
        !g_location_controller || !g_active_world || !g_get_wingmen ||
        !g_autorecovery_typeid || !g_wingman_typeid || !g_invalid_id) {
        g_hooks_expected++;
        hook_failed("recuperacao::setAutoRecoveryProperties_");
        glog("recuperacao-wingmen: v38.99 tempo30 NAO instalado (simbolo/prologo divergente, fail-closed, tempo original dificuldade/quadrado)");
    } else {
        g_setauto_tramp = make_trampoline(fn1, 8);
        if (!g_setauto_tramp ||
            !install_hook_stub(fn1, (uintptr_t)&SetAutoRecoveryHook,
                               "recuperacao::setAutoRecoveryProperties_")) {
            g_setauto_tramp = 0;
            glog("recuperacao-wingmen: v38.99 tempo30 hook falhou, NAO instalado (fail-closed)");
        } else {
            glog("recuperacao-wingmen: v38.99 tempo30 instalado (pos-original atribui 30s fixos cada wingman, critico0,001 volta100%% herdado 277/277, sem clone Saya)");
        }
    }

    /* WingmanBehaviorDoNothing::start 0x159a90c mod4=0:
     * push.w+add+mov=8B, sem PC-relative. */
    static const uint16_t kDoNothingHead[] = {0xe92d, 0x41f0, 0xaf03, 0x460c};
    const uintptr_t fn2 = resolve_sym2(
        "_ZNK3ECS24WingmanBehaviorDoNothing5startERNS_16WingmanComponentE") & ~1u;
    if (!fn2 || (fn2 & 3u) || check_hook(fn2, kDoNothingHead, 4, 0) != 1 ||
        !g_stop_attacking) {
        g_hooks_expected++;
        hook_failed("recuperacao::DoNothing.start");
        glog("recuperacao-wingmen: v38.99 parar-armas NAO instalado (simbolo/prologo divergente, fail-closed, DoNothing original)");
        return;
    }
    g_donothing_tramp = make_trampoline(fn2, 8);
    if (!g_donothing_tramp ||
        !install_hook_stub(fn2, (uintptr_t)&DoNothingStartHook,
                           "recuperacao::DoNothing.start")) {
        g_donothing_tramp = 0;
        glog("recuperacao-wingmen: v38.99 parar-armas hook falhou, NAO instalado (fail-closed)");
        return;
    }
    glog("recuperacao-wingmen: v38.99 parar-armas instalado (DoNothing start + stopAttacking alvo limpo)");
}
