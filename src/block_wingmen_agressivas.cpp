/* v38.36 wingmen agressivas sempre (decisao Joelmir, desvio
 * declarado): stance WingmanSystem+0x104 forcada a 0 apos update
 * original. Original: makeDecision usa stance frame anterior;
 * update escreve 0 so se getAttackPlayerCount()>0, senao 2, logo
 * comboio/contrato sem atacante directo = IdleFollow/BACK.
 * Mapping Arming das 58 naves sem slots vai nos dados v38.36
 * (padrao Scout/Fighter 0,0,1,1,-1,-1,2), sem clones nao ha
 * disparo mesmo com alvo. Blacklist/standing/Perception/cloak/
 * Destructable/WingmanAttackStop/distancia lider intactos. */
namespace wingmen_agressivas {
static uintptr_t g_update_tramp = 0;
static int g_last_stance = -999;
static int g_last_blacklist = -999;
static void UpdateHook(uintptr_t self)
{
    using Fn = void (*)(uintptr_t);
    ((Fn)g_update_tramp)(self);
    ia_eq::TickFromWingmanUpdate(self); /* v38.52 IA tick */
    if (!self || (self & 3u)) return;
    int32_t *stance = (int32_t *)(self + 0x104);
    const int32_t before = *stance;
    *stance = 0;
    const uintptr_t bl_begin = *(const uintptr_t *)(self + 0x11c);
    const uintptr_t bl_end = *(const uintptr_t *)(self + 0x120);
    const float max_dist = *(const float *)(self + 0xcc);
    int blacklist = -1;
    if (!(bl_begin & 3u) && !(bl_end & 3u) && bl_end >= bl_begin &&
        (bl_end - bl_begin) / 4 <= 4096)
        blacklist = (int)((bl_end - bl_begin) / 4);
    if (before != g_last_stance || blacklist != g_last_blacklist) {
        glog("agressivas-wing: v38.36 stance %d->0 blacklist=%d maxDist=%.1f apos update (procura alvo sempre; blacklist/standing/Perception intactos; desvio declarado)",
             (int)before, blacklist, (double)max_dist);
        g_last_stance = before;
        g_last_blacklist = blacklist;
    }
}
}  // namespace wingmen_agressivas

static void InstallWingmenAgressivas()
{
    using namespace wingmen_agressivas;
    /* WingmanSystem::update 0x159c828 mod4=0:
     * push.w(4)+add(2)+vpush(4)=10B fronteira Thumb. Hook8
     * patch, trampolim copia 10B e salta fn+10. */
    static const uint16_t kUpdateHead[] = {0xe92d, 0x41f0, 0xaf03, 0xed2d, 0x8b02};
    const uintptr_t fn = resolve_sym2(
        "_ZN3ECS13WingmanSystem6updateEv") & ~1u;
    if (!fn || (fn & 3u) || check_hook(fn, kUpdateHead, 5, 0) != 1) {
        g_hooks_expected++;
        hook_failed("agressivas::WingmanSystem.update");
        glog("agressivas-wingmen: v38.36 NAO instalado (simbolo/prologo divergente, fail-closed, stance original v38.35)");
        return;
    }
    g_update_tramp = make_trampoline(fn, 10);
    if (!g_update_tramp ||
        !install_hook_stub(fn, (uintptr_t)&UpdateHook,
                           "agressivas::WingmanSystem.update")) {
        g_update_tramp = 0;
        glog("agressivas-wingmen: v38.36 trampolim/hook falhou, NAO instalado (fail-closed, stance original v38.35)");
        return;
    }
    glog("agressivas-wingmen: v38.36 instalado (stance0 sempre apos update + mapping Arming 58 naves dados; comboio/contrato/boss alvo hostil Perception; desvio declarado)");
}
