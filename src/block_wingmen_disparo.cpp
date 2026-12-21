/* v38.38 wingmen disparo (correcao behaviors vazios).
 * Sonda-disparo (log wave1_15, SONDA-DISPARO-RESULTADO.md):
 * wingmen escolhem alvo e aproximam (estado3, alvo a 35.7),
 * mas evaluateFiring wing=1958 sel=0; behaviors 336/336
 * engaged=0 weight=0 which=lixo; hostil engaged=1 which=0
 * weight=1 hitProb 0/1 sel=578/807. Causa: geracao de
 * behaviors vazia e presa -- factory emplace 0x13e751c com
 * clone !=1 componente de agente devolve tuple vazio e
 * generateWeaponGroupBehaviors 0x13e23cc poe lateGenerated=0
 * incondicionalmente, nunca regenera sozinho.
 * Correcao nativa uma vez por wingman de missao:
 * Arming+0xa4=1 (dirty, recria clones frescos com ArmingSalvo
 * pelo ArmingSystem) + resetLateGenerated(agent) 0x13e2c64
 * (API morta no pristino, zero callers). Ordem nao importa:
 * agent update salta/adianta enquanto dirty=1.
 * Pre-condicoes fail-closed: WingmanComponent com leader
 * valido resolvido (exclui preview hangar), estado preso
 * (behaviors>0 todos engaged=0 weight=0, lateGenerated=0,
 * Arming+0xa4=0), mapping +0x98 nao-vazio, templates +0x8c
 * primarios !=0, clones existentes nos slots primarios
 * (prova HelperObject na criacao; sem helper dirty prenderia
 * o agente). Latch por handle+generation marcado ANTES de
 * agir: nunca repete, mesmo se continuar vazio (dados). */
namespace wingmen_disparo {
static uintptr_t g_gen_tramp = 0;
static uintptr_t g_reset_late = 0;
static uintptr_t g_tid_wingman = 0;
static uintptr_t g_invalid_id = 0;
static uintptr_t g_entity_world = 0;
static uintptr_t g_get_handle = 0;
static uint32_t g_latched[64];
static int g_latched_n = 0;

static int PtrOk(uintptr_t p) { return p && !(p & 3u) && p > 0x10000u; }

/* Lookup componente padrao (FaccaoComponent), comp+4 dono. */
static uintptr_t Comp(uintptr_t entity, uintptr_t typeid_fn)
{
    if (!PtrOk(entity) || !typeid_fn || !g_invalid_id) return 0;
    const uintptr_t world = *(const uintptr_t *)entity;
    if (!PtrOk(world)) return 0;
    using TypeIdFn = uint32_t (*)();
    const uint32_t type_id = ((TypeIdFn)typeid_fn)();
    if (type_id >= *(const uint32_t *)(world + 0x74)) return 0;
    const uintptr_t descs = *(const uintptr_t *)(world + 4);
    if (!PtrOk(descs)) return 0;
    const uintptr_t desc = *(const uintptr_t *)(descs + type_id * 4);
    if (!PtrOk(desc)) return 0;
    const uint32_t off = *(const uint32_t *)(desc + 0xc);
    if (off > 0x10000u) return 0;
    const uint32_t idx = *(const uint32_t *)(entity + off);
    if (idx == *(const uint32_t *)g_invalid_id || idx >= 1000000u)
        return 0;
    const uintptr_t comps = *(const uintptr_t *)(desc + 0x2c);
    if (!PtrOk(comps)) return 0;
    const uintptr_t comp = *(const uintptr_t *)(comps + idx * 4);
    if (!PtrOk(comp)) return 0;
    if (*(const uintptr_t *)(comp + 4) != entity) return 0;
    return comp;
}

static uintptr_t HandleEntity(uintptr_t anchor, uint32_t handle)
{
    if (!PtrOk(anchor) || handle == 0xffffffffu) return 0;
    const uintptr_t world = *(const uintptr_t *)anchor;
    if (!PtrOk(world)) return 0;
    const uintptr_t begin = *(const uintptr_t *)(world + 0x90);
    const uintptr_t end = *(const uintptr_t *)(world + 0x94);
    if (!PtrOk(begin) || !PtrOk(end) || end < begin) return 0;
    const uint32_t count = (uint32_t)((end - begin) / 8);
    if (count > 262144u) return 0;
    const uint32_t idx = handle & 0x3ffffu;
    if (idx >= count) return 0;
    const uint32_t gen = *(const uint32_t *)(begin + idx * 8 + 4);
    if (gen != (handle >> 18)) return 0;
    const uintptr_t ent = *(const uintptr_t *)(begin + idx * 8);
    return PtrOk(ent) ? ent : 0;
}

static uint32_t OwnHandle(uintptr_t entity)
{
    if (!PtrOk(entity) || !g_entity_world || !g_get_handle)
        return 0xffffffffu;
    using WorldFn = uintptr_t (*)(uintptr_t);
    using GetHandleFn = uint32_t (*)(uintptr_t, uintptr_t);
    const uintptr_t world = ((WorldFn)g_entity_world)(entity);
    if (!PtrOk(world)) return 0xffffffffu;
    const uint32_t h = ((GetHandleFn)g_get_handle)(world + 0x90, entity);
    if (h == 0 || h == 0xffffffffu) return 0xffffffffu;
    if (HandleEntity(entity, h) != entity) return 0xffffffffu;
    return h;
}

static int Latched(uint32_t h)
{
    for (int i = 0; i < g_latched_n; i++)
        if (g_latched[i] == h) return 1;
    return 0;
}

static void GenerateHookInner(uintptr_t self, uintptr_t arming, uintptr_t agent)
{
    using Fn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    ((Fn)g_gen_tramp)(self, arming, agent);
    if (!PtrOk(self) || !PtrOk(arming) || !PtrOk(agent)) return;
    /* Estado preso: dirty=0, lateGenerated=0, behaviors>0
     * todos engaged=0 weight=0 (stride 0xa8). */
    if (*(const unsigned char *)(arming + 0xa4) != 0) return;
    if (*(const unsigned char *)(agent + 0x4c) != 0) return;
    const uintptr_t beh_begin = *(const uintptr_t *)(agent + 0x40);
    const uintptr_t beh_end = *(const uintptr_t *)(agent + 0x44);
    if (!PtrOk(beh_begin) || !PtrOk(beh_end) || beh_end <= beh_begin)
        return;
    const uintptr_t beh_bytes = beh_end - beh_begin;
    if (beh_bytes % 0xa8u || beh_bytes / 0xa8u > 16) return;
    const int nbeh = (int)(beh_bytes / 0xa8u);
    for (int i = 0; i < nbeh; i++) {
        const uintptr_t t = beh_begin + i * 0xa8u;
        if (*(const unsigned char *)t != 0) return; /* engaged */
        if (*(const float *)(t + 0xa4) != 0.0f) return; /* weight */
    }
    /* So wingman de missao: entidade dona + WingmanComponent
     * com leader valido resolvido (preview hangar fora). */
    const uintptr_t entity = *(const uintptr_t *)(agent + 4);
    if (!PtrOk(entity)) return;
    if (*(const uintptr_t *)(arming + 4) != entity) return;
    const uintptr_t wing = Comp(entity, g_tid_wingman);
    if (!wing) return;
    const uint32_t leader = *(const uint32_t *)(wing + 0xf0);
    if (!HandleEntity(entity, leader)) return;
    /* Mapping nao-vazio, templates primarios !=0, clones
     * existentes nos slots primarios (helper provado). */
    const uintptr_t map_begin = *(const uintptr_t *)(arming + 0x98);
    const uintptr_t map_end = *(const uintptr_t *)(arming + 0x9c);
    if (!PtrOk(map_begin) || !PtrOk(map_end) || map_end <= map_begin ||
        (map_end - map_begin) / 4 > 64) return;
    const uintptr_t tpl_begin = *(const uintptr_t *)(arming + 0x8c);
    const uintptr_t tpl_end = *(const uintptr_t *)(arming + 0x90);
    if (!PtrOk(tpl_begin) || !PtrOk(tpl_end) || tpl_end - tpl_begin < 8)
        return;
    if (*(const uint32_t *)tpl_begin == 0 ||
        *(const uint32_t *)(tpl_begin + 4) == 0) return;
    const uintptr_t slots_begin = *(const uintptr_t *)(arming + 8);
    const uintptr_t slots_end = *(const uintptr_t *)(arming + 0xc);
    if (!PtrOk(slots_begin) || !PtrOk(slots_end) ||
        slots_end - slots_begin < 0x50) return;
    for (int s = 0; s < 2; s++) {
        const uintptr_t slot = slots_begin + s * 0x28u;
        const uintptr_t cl_begin = *(const uintptr_t *)(slot + 0x10);
        const uintptr_t cl_end = *(const uintptr_t *)(slot + 0x14);
        if (!PtrOk(cl_begin) || !PtrOk(cl_end) || cl_end <= cl_begin)
            return;
    }
    const uint32_t own = OwnHandle(entity);
    if (own == 0xffffffffu || Latched(own)) return;
    if (g_latched_n >= 64) return;
    g_latched[g_latched_n++] = own; /* latch antes de agir */
    *(unsigned char *)(arming + 0xa4) = 1; /* recriar armas */
    using ResetFn = void (*)(uintptr_t, uintptr_t);
    ((ResetFn)g_reset_late)(self, agent);
    glog("disparo-wing: v38.38 wingman missao handle=0x%x behaviors=%d vazios engaged=0 weight=0 -> Arming+0xa4=1 + resetLateGenerated (uma vez, clones frescos com Salvo, fail-closed)",
         own, nbeh);
}

/* v38.43: apos o original (e apos a decisao disparo acima),
 * retry da escala de dano pendente do spawn: aqui os clones
 * ja existem (pre-condicao provada da sonda v38.38). Se o
 * disparo marcou dirty=1 (recriar clones), TentaEscalaDanoWing
 * adia outra vez (guarda dirty) para nao escalar clones que
 * vao ser substituidos; quota e segundo retry. */
static void GenerateHook(uintptr_t self, uintptr_t arming, uintptr_t agent)
{
    GenerateHookInner(self, arming, agent);
    if (!PtrOk(agent)) return;
    const uintptr_t entity = *(const uintptr_t *)(agent + 4);
    if (PtrOk(entity)) TentaEscalaDanoWing(entity, "generate");
}
}  // namespace wingmen_disparo

static void InstallWingmenDisparo()
{
    using namespace wingmen_disparo;
    g_reset_late = resolve_sym2(
        "_ZNK3ECS17ArmingAgentSystem18resetLateGeneratedERNS_20ArmingAgentComponentE");
    g_tid_wingman = resolve_sym2(
        "_ZN2ae3ecs6SystemIN3ECS13WingmanSystemEE9getTypeIdEv");
    g_invalid_id = resolve_sym2("_ZN2ae3ecs9Component9InvalidIdE");
    g_entity_world = resolve_sym2("_ZNK2ae3ecs6Entity5worldEv");
    g_get_handle = resolve_sym2(
        "_ZN2ae14HandleProviderINS_3ecs6EntityELj18ELj14EE9getHandleEPS2_");
    /* generateWeaponGroupBehaviors 0x13e23cc mod4=0:
     * push.w(4)+add(2)+sub(2)=8B fronteira Thumb, sem PC-rel. */
    static const uint16_t kGenHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb0d7};
    const uintptr_t fn = resolve_sym2(
        "_ZNK3ECS17ArmingAgentSystem28generateWeaponGroupBehaviorsERNS_15ArmingComponentERNS_20ArmingAgentComponentE") & ~1u;
    if (!fn || (fn & 3u) || check_hook(fn, kGenHead, 4, 0) != 1 ||
        !g_reset_late || !g_tid_wingman || !g_invalid_id ||
        !g_entity_world || !g_get_handle) {
        g_hooks_expected++;
        hook_failed("disparo::generateWeaponGroupBehaviors");
        glog("disparo-wingmen: v38.38 NAO instalado (simbolo/prologo divergente, fail-closed, wingmen como v38.37)");
        return;
    }
    g_gen_tramp = make_trampoline(fn, 8);
    if (!g_gen_tramp ||
        !install_hook_stub(fn, (uintptr_t)&GenerateHook,
                           "disparo::generateWeaponGroupBehaviors")) {
        g_gen_tramp = 0;
        glog("disparo-wingmen: v38.38 trampolim/hook falhou, NAO instalado (fail-closed, wingmen como v38.37)");
        return;
    }
    glog("disparo-wingmen: v38.38 instalado (behaviors vazios wingman missao -> recriar armas + resetLateGenerated uma vez por handle, fail-closed, sem sonda)");
}
