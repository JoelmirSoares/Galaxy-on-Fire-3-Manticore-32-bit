/* v38.72 portal feixe (uid ConfigVfx.jumpeffect em this+0x4c,
 * ctor original descarta uint) + v38.128-portais-som (Joelmir
 * 2026-12-20 "Ative o som de todos os portais", adaptacao
 * DECLARADA sobre v38.127-audio-80):
 *
 * Provado antes (PORTAIS-SOM-VERIFICACAO.md): todos os sistemas
 * de portal ja tem som original -- portal grande
 * scenery_jumpgate_in->jump_gate_npc 6,74s mas SO 1x por
 * sequencia continua (latch +0x3c em startBigJumpgateEffect
 * 0x158eb4c, chamado a cada update com fila cheia: 2150
 * chamadas = 1 som); jogador exploracao jump_gate por
 * transicao; inicio/fim missao wormhole_*; cenario
 * scenery_wormhole_in/out; ambiente estacao loop prio192;
 * device chefe wormhole por ativacao. Excecoes sem som:
 * (a) levas seguintes na mesma sequencia (latch), (b) spawns
 * de script de chefe/historia (D'rak reforcos: zero chamadas
 * startBigJumpgateEffect em 6 logs, spawn direto sem fila de
 * transicao), (c) device gerador wormhole dinamico stub vazio
 * -- consumiveis em pausa por ordem do Joelmir, fora de scope.
 *
 * v38.128, sem hook novo (hooks123), sem spam:
 * 1) Latch rearmado por leva: no hook existente, por
 *    (self,portao) regista a ultima ativacao; latch=1 ha
 *    >=7000ms (som dura 6,74s, tubo Lifetime5s) -> limpa o
 *    latch ANTES do original, que repete dissolve+som+tubo
 *    originais. Maximo 1 som/7s/portao, nunca por nave/frame.
 * 2) Spawn de script sem portal (block_spawn hostis proto2
 *    chefe + block_b SpawnBoss): pede o som original
 *    event:/sfx/general/jump_gate_npc (prio128 original, sem
 *    subir prioridade -- segura, nao rouba musica/fala) com
 *    atraso 600ms e teto 1/7s global; se o portal grande
 *    ativar entretanto (caminho normal), o pedido cancela --
 *    sem som duplicado. Quem toca e o wrapper GOT
 *    Studio::update existente (block_c, thread de audio, so
 *    getEvent/createInstance/start/release, sem censo/grafo).
 * Fail-closed: self nulo/desalinhado, simbolos FMOD em falta
 * ou getEvent falhar = comportamento v38.127 intacto. */
namespace portal_feixe {
static uintptr_t g_big_tramp = 0;
static unsigned g_big_calls = 0;
static const uint32_t kJumpEffectUid = 3558704897u;
static const uint64_t kPortalSomGapMs = 7000;
static const uint64_t kPortalSomDelayMs = 600;
static uint64_t PortalSomNowMs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}
static volatile uint64_t g_portal_last_big_ms = 0;
static volatile uint64_t g_portal_last_script_ms = 0;
static volatile uint64_t g_portal_pending_ms = 0;
static volatile unsigned g_portal_queued = 0;
static volatile unsigned g_portal_cancelled = 0;
static volatile unsigned g_portal_throttled = 0;
static unsigned g_portal_rearmed = 0;
struct PortalGateSeen { uintptr_t self; uint32_t gate; uint64_t last_ms; };
static PortalGateSeen g_portal_gates[16] = {};
static PortalGateSeen *PortalGateEntry(uintptr_t self, uint32_t gate, uint64_t now)
{
    PortalGateSeen *oldest = &g_portal_gates[0];
    for (int i = 0; i < 16; i++) {
        PortalGateSeen *e = &g_portal_gates[i];
        if (e->self == self && e->gate == gate) return e;
        if (e->last_ms < oldest->last_ms) oldest = e;
    }
    oldest->self = self; oldest->gate = gate; oldest->last_ms = now;
    return oldest;
}
static void StartBigJumpgateHook(uintptr_t self)
{
    using Orig = void (*)(uintptr_t);
    if (self && !(self & 3u)) {
        uint32_t old_uid = *(uint32_t *)(self + 0x4c);
        if (old_uid != kJumpEffectUid)
            *(uint32_t *)(self + 0x4c) = kJumpEffectUid;
        const uint64_t now = PortalSomNowMs();
        const uint32_t gate = *(uint32_t *)(self + 0x48);
        unsigned latch = *(unsigned char *)(self + 0x3c);
        PortalGateSeen *e = PortalGateEntry(self, gate, now);
        if (latch == 0) {
            e->last_ms = now;
            __sync_lock_test_and_set(&g_portal_last_big_ms, now);
        } else if (e->last_ms && now >= e->last_ms &&
                   now - e->last_ms >= kPortalSomGapMs) {
            *(unsigned char *)(self + 0x3c) = 0;
            e->last_ms = now;
            __sync_lock_test_and_set(&g_portal_last_big_ms, now);
            g_portal_rearmed++;
            glog("portais-som: v38.128 latch rearmado leva seguinte n=%u portao=0x%08x gap7s som jump_gate_npc original dissolve/tubo originais sem-spam",
                 g_portal_rearmed, gate);
            latch = 0;
        }
        g_big_calls++;
        if (g_big_calls <= 20 || (g_big_calls % 50) == 0)
            glog("portal-feixe: v38.72 startBigJumpgateEffect n=%u uid %u->%u portao=0x%08x latch=%u",
                 g_big_calls, old_uid, kJumpEffectUid, gate, latch);
    }
    ((Orig)g_big_tramp)(self);
}
} /* namespace portal_feixe */
static void PortalSomQueueScript(const char *origem)
{
    using namespace portal_feixe;
    const uint64_t now = PortalSomNowMs();
    const uint64_t last_big = g_portal_last_big_ms;
    const uint64_t last_script = g_portal_last_script_ms;
    if ((last_big && now >= last_big && now - last_big < kPortalSomGapMs) ||
        (last_script && now >= last_script && now - last_script < kPortalSomGapMs) ||
        g_portal_pending_ms) {
        __sync_fetch_and_add(&g_portal_throttled, 1);
        return;
    }
    __sync_lock_test_and_set(&g_portal_pending_ms, now + kPortalSomDelayMs);
    const unsigned n = __sync_fetch_and_add(&g_portal_queued, 1) + 1;
    if (n <= 20 || (n % 20) == 0)
        glog("portais-som: v38.128 pedido script n=%u origem=%s atraso600ms teto1/7s cancela-se-portal-grande-ativar", n, origem);
}
static bool PortalSomTakePending()
{
    using namespace portal_feixe;
    const uint64_t due = g_portal_pending_ms;
    if (!due) return false;
    const uint64_t now = PortalSomNowMs();
    if (now < due) return false;
    if (!__sync_bool_compare_and_swap(&g_portal_pending_ms, due, 0)) return false;
    const uint64_t last_big = g_portal_last_big_ms;
    const uint64_t last_script = g_portal_last_script_ms;
    if ((last_big && now >= last_big && now - last_big < kPortalSomGapMs) ||
        (last_script && now >= last_script && now - last_script < kPortalSomGapMs)) {
        const unsigned n = __sync_fetch_and_add(&g_portal_cancelled, 1) + 1;
        if (n <= 20 || (n % 20) == 0)
            glog("portais-som: v38.128 pedido script cancelado n=%u portal-grande-ja-soou sem-duplicado", n);
        return false;
    }
    __sync_lock_test_and_set(&g_portal_last_script_ms, now);
    return true;
}
static void InstallPortalFeixe()
{
    using namespace portal_feixe;
    static const uint16_t kBig[] = {0xe92d, 0x4ff0, 0xaf03, 0xb08f};
    uintptr_t fn = resolve_sym2(
        "_ZN3ECS19VfxTransitionEffect22startBigJumpgateEffectEv") & ~1u;
    if (!fn || (fn & 3) || check_hook(fn, kBig, 4, 0) != 1) {
        g_hooks_expected++; hook_failed("portal-feixe::startBigJumpgateEffect");
        return;
    }
    g_big_tramp = make_trampoline(fn, 8);
    if (!g_big_tramp ||
        !install_hook_stub(fn, (uintptr_t)&StartBigJumpgateHook,
                           "portal-feixe::startBigJumpgateEffect")) {
        g_big_tramp = 0;
        return;
    }
    glog("portal-feixe: v38.72 instalado uid ConfigVfx.jumpeffect=3558704897 tubo vfx_jump_000 em this+0x4c pre-original startBigJumpgateEffect (ctor original descarta uint, +0x4c nunca escrito) dissolve/som/attach/Lifetime5s/latch originais fail-closed");
    glog("portais-som: v38.128 instalado adaptacao declarada latch rearmado por leva gap7s max1/7s/portao + spawn script chefe jump_gate_npc atraso600ms teto1/7s cancela-se-portal-grande prio128 original sem-spam fail-closed hooks123");
}
