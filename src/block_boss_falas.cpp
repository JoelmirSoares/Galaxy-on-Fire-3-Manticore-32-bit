/* v38.61-opengl-ulrus-falas (Joelmir 2026-12-15 "Ativa tudo"):
 * falas boss/informante inativas.
 *
 * 1) Provocacoes TauntTable (52 falas, 6 tabelas): sistema morto
 *    no original - fillMessageBoxTauntData zero chamadores, so
 *    Khador com tabela ligada, texto EN sem voz/PT
 *    (PROVOCACOES-VOZ-PROFUNDA.md). Hook pos-original em
 *    handleBossIntroduction (1 chamador, 1x por spawn bem
 *    sucedido; FALAS-V38.60-TAUNT-HOOK.md): constroi ObjectRef
 *    stack (ctor/dtor nativos, uid+tipo 6218352 - so esses dois
 *    words sao lidos, FALAS-V38.60-TAUNT-HOOK-2.md), chama o
 *    fill morto do jogo (sorteia fala + nome do alvo via
 *    getBossData), substitui texto EN pela traducao PT DECLARADA
 *    (boss_taunts_pt.inc), poe duracao (palavras*0.4 clamp
 *    2.5-6.0s, fila missao; original calcDisplayDuration 150wpm
 *    floor1 sem tecto - tecto declarado anti-fila) e enfileira
 *    enqueueMissionCallout (copia por valor, dtor sempre).
 *    Sem voz: nao existe audioKey/gravacao (provado 3 vias).
 *    Mapeamento DECLARADO: tabela do proto se ligada (Khador
 *    original), senao tabela = bossUid%6 (activa as 5 orfas).
 *    Gate: showBossIntroduction=1 (boss nomeado) dispara taunt;
 *    grind boss contrato (showIntro=0, prefab Tripura, nao
 *    entourage) dispara entourage intro (abaixo) - ignorar o
 *    gate nesse spawn e adaptacao declarada. Entourage spawn
 *    (proto+0x54=1) nunca dispara. Cooldown 20s entre falas
 *    desta build (proteccao fila, declarado).
 * 2) Gen_BossEntourageIntro_01-05 (Kyyrrk, voz+PT, orfas):
 *    momento desenhado = aparecimento do informante/grind boss.
 *    Callout nome Kyyrrk, texto PT do pack, tableKey audioKey
 *    original (voz via tipo29 + listenUI v38.41; audibilidade
 *    so telefone prova), sorteio bossUid%5 declarado.
 *    Prefab Tripura/Anila = informante/grind; resto = boss.
 * 3) Interludio Ica'Brn: dados (build_data_v38_60.py), nao aqui.
 * Informante em si nunca teve falas (censo: zero snippets);
 * nada inventado para ele alem do entourage desenhado.
 * Fail-closed: qualquer simbolo/leitura em falta = sem fala,
 * original intacto. Lookup CalloutMessageSystem replicado com
 * bounds (getSystemRef aborta se ausente - nao chamar). */
namespace boss_falas {
static uintptr_t g_intro_tramp = 0;
static uintptr_t g_fill = 0, g_enqueue_mission = 0;
static uintptr_t g_callout_ctor = 0, g_callout_dtor = 0;
static uintptr_t g_ref_ctor = 0, g_ref_dtor = 0;
static uintptr_t g_world_fn = 0, g_typeid_fn = 0;
static uintptr_t g_string_assign = 0;
static long g_last_fala_sec = -100;
#include "boss_taunts_pt.inc"
struct EntourageLine { const char *pt; const char *audio_key; };
static const EntourageLine kEntourageIntro[5] = {
    {"Caçador, precisamos saber para quem este cretino trabalha. Pegue-o!",
     "Gen_BossEntourageIntro_01_vo_Kyyrrk"},
    {"Esta é uma boa pista. Vá atrás dele, vejamos que tipo de info ele tem.",
     "Gen_BossEntourageIntro_02_vo_Kyyrrk"},
    {"Mais rápido, caçador! O que ela sabe pode nos levar ao chefe!",
     "Gen_BossEntourageIntro_03_vo_Kyyrrk"},
    {"Esta cretina pode ser a chave pra encontrar o chefe. Pegue-a!",
     "Gen_BossEntourageIntro_04_vo_Kyyrrk"},
    {"Caçador, precisamos saber para quem este cretino trabalha. Pegue-o!",
     "Gen_BossEntourageIntro_05_vo_Kyyrrk"},
};
static const char *StrAt(uintptr_t s, char *buf, int cap) {
    return wingmen_falas::StdStr(s, buf, cap);
}
static int StrLenAt(uintptr_t s) {
    if (!s) return -1;
    const unsigned char *p = (const unsigned char *)s;
    int len = (p[0] & 1) ? *(const int *)(s + 4) : (p[0] >> 1);
    return (len < 0 || len > 4096) ? -1 : len;
}
static float DurationFor(const char *text) {
    int words = 1;
    for (const char *p = text; *p; p++) if (*p == ' ') words++;
    float dur = words * 0.4f; /* 150 wpm original */
    if (dur < 2.5f) dur = 2.5f;
    if (dur > 6.0f) dur = 6.0f; /* tecto fila declarado */
    return dur;
}
static uintptr_t CalloutSystem(uintptr_t self) {
    using WorldFn = uintptr_t (*)(uintptr_t);
    using TypeIdFn = int (*)();
    uintptr_t world = ((WorldFn)g_world_fn)(self);
    if (!world || (world & 3u)) return 0;
    int id = ((TypeIdFn)g_typeid_fn)();
    if (id < 0) return 0;
    uintptr_t *begin = *(uintptr_t **)(world + 0x04);
    uintptr_t *end = *(uintptr_t **)(world + 0x08);
    uint32_t count74 = *(uint32_t *)(world + 0x74);
    if (!begin || (uint32_t)id >= count74) return 0;
    if (end <= begin || id >= (int)(end - begin)) return 0;
    return begin[id];
}
static void AssignStr(uintptr_t s, const char *text) {
    using Assign = void (*)(uintptr_t, const char *, unsigned);
    ((Assign)g_string_assign)(s, text, (unsigned)strlen(text));
}
/* Enfileira CalloutData local ja preenchido; dtor sempre. */
static int EnqueueLocal(uintptr_t self, uintptr_t data, const char *what) {
    uintptr_t sys = CalloutSystem(self);
    if (!sys) {
        glog("falas-boss: v38.61 %s sem CalloutMessageSystem, nao enfileira (fail-closed)", what);
        return 0;
    }
    using Enq = void (*)(uintptr_t, uintptr_t);
    ((Enq)g_enqueue_mission)(sys, data);
    return 1;
}
static void TauntFala(uintptr_t self, uint32_t boss_uid, uint32_t table_uid,
                      const char *origem) {
    alignas(4) unsigned char refbuf[0x2c];
    alignas(4) unsigned char data[0x5c];
    using Ctor = void (*)(uintptr_t);
    ((Ctor)g_ref_ctor)((uintptr_t)refbuf);
    *(uint32_t *)(refbuf + 0x10) = table_uid;
    *(int32_t *)(refbuf + 0x14) = 6218352;
    *(uint32_t *)(refbuf + 0x08) |= 0x3u;
    ((Ctor)g_callout_ctor)((uintptr_t)data);
    using Fill = void (*)(uintptr_t, uintptr_t, uintptr_t, uint32_t);
    ((Fill)g_fill)(self, (uintptr_t)refbuf, (uintptr_t)data, boss_uid);
    ((Ctor)g_ref_dtor)((uintptr_t)refbuf);
    char nb[96], tb[512];
    const char *name = StrAt((uintptr_t)data, nb, sizeof(nb));
    const char *text = StrAt((uintptr_t)data + 0xc, tb, sizeof(tb));
    int name_len = StrLenAt((uintptr_t)data);
    int text_len = StrLenAt((uintptr_t)data + 0xc);
    if (name_len <= 0 || text_len <= 0 ||
        name_len != (int)strlen(name) || text_len != (int)strlen(text)) {
        glog("falas-boss: v38.61 taunt bossUid=%u tabela=%u %s nome/texto vazio, nao enfileira (fail-closed)",
             boss_uid, table_uid, origem);
        ((Ctor)g_callout_dtor)((uintptr_t)data);
        return;
    }
    const char *pt = nullptr;
    for (size_t i = 0; i < sizeof(kTauntPt) / sizeof(kTauntPt[0]); i++)
        if (!strcmp(text, kTauntPt[i].en)) { pt = kTauntPt[i].pt; break; }
    if (pt) AssignStr((uintptr_t)data + 0xc, pt);
    const char *shown = pt ? pt : text;
    float dur = DurationFor(shown);
    *(float *)(data + 0x18) = dur;
    int queued = EnqueueLocal(self, (uintptr_t)data, "taunt");
    glog("falas-boss: v38.61 taunt bossUid=%u tabela=%u %s nome='%s' texto='%s' pt=%d dur=%.1f enfileirado=%d sem-voz",
         boss_uid, table_uid, origem, name, shown, pt ? 1 : 0, dur, queued);
    ((Ctor)g_callout_dtor)((uintptr_t)data);
    if (queued) g_last_fala_sec = (long)time(nullptr);
}
static void EntourageFala(uintptr_t self, uint32_t boss_uid) {
    alignas(4) unsigned char data[0x5c];
    using Ctor = void (*)(uintptr_t);
    ((Ctor)g_callout_ctor)((uintptr_t)data);
    const EntourageLine &line = kEntourageIntro[boss_uid % 5];
    AssignStr((uintptr_t)data, "Kyyrrk");
    AssignStr((uintptr_t)data + 0xc, line.pt);
    AssignStr((uintptr_t)data + 0x24, line.audio_key);
    float dur = DurationFor(line.pt);
    *(float *)(data + 0x18) = dur;
    int queued = EnqueueLocal(self, (uintptr_t)data, "entourage-intro");
    glog("falas-boss: v38.61 entourage-intro bossUid=%u idx=%u nome='Kyyrrk' texto='%s' audioKey='%s' dur=%.1f enfileirado=%d",
         boss_uid, boss_uid % 5, line.pt, line.audio_key, dur, queued);
    ((Ctor)g_callout_dtor)((uintptr_t)data);
    if (queued) g_last_fala_sec = (long)time(nullptr);
}
static void HandleBossIntroductionHook(uintptr_t self) {
    using Fn = void (*)(uintptr_t);
    ((Fn)g_intro_tramp)(self);
    if (!self || (self & 3u)) return;
    if (!g_fill || !g_enqueue_mission || !g_callout_ctor ||
        !g_callout_dtor || !g_ref_ctor || !g_ref_dtor ||
        !g_world_fn || !g_typeid_fn || !g_string_assign) return;
    uintptr_t proto = *(uintptr_t *)(self + 0x3c);
    uintptr_t entity = *(uintptr_t *)(self + 0x38);
    uint32_t boss_uid = *(uint32_t *)(self + 0x2c);
    if (!proto || (proto & 3u) || !entity || !boss_uid) return;
    if (*(const unsigned char *)(proto + 0x54)) return; /* entourage spawn */
    long now = (long)time(nullptr);
    if (now - g_last_fala_sec < 20) {
        glog("falas-boss: v38.61 bossUid=%u cooldown fila 20s, sem fala", boss_uid);
        return;
    }
    uintptr_t prefab_ref = *(uintptr_t *)(proto + 0x30);
    uint32_t prefab_uid = prefab_ref ? *(uint32_t *)(prefab_ref + 0x10) : 0;
    int informante = prefab_uid == 1465422925u || /* Tripura grind */
                     prefab_uid == 531169187u;    /* Anila tutorial */
    int show_intro = *(const unsigned char *)(proto + 0x55) != 0;
    if (informante) {
        EntourageFala(self, boss_uid);
        return;
    }
    if (!show_intro) return; /* gate original respeitado fora grind */
    uint32_t table_uid = kTauntTableUids[boss_uid % 6];
    const char *origem = "mapeamento bossUid%6 declarado";
    if ((*(const unsigned char *)(proto + 0x09) & 1) &&
        *(uintptr_t *)(proto + 0x3c)) {
        table_uid = *(uint32_t *)(*(uintptr_t *)(proto + 0x3c) + 0x10);
        origem = "tauntTable proto original";
    }
    TauntFala(self, boss_uid, table_uid, origem);
}
}  // namespace boss_falas

static void InstallBossFalas()
{
    using namespace boss_falas;
    g_fill = resolve_sym2("_ZN7Mission16MissionSpawnBoss23fillMessageBoxTauntDataERKN5proto9ObjectRefER11CalloutDataj");
    g_enqueue_mission = resolve_sym2("_ZN3ECS20CalloutMessageSystem21enqueueMissionCalloutERK11CalloutData");
    g_callout_ctor = resolve_sym2("_ZN11CalloutDataC2Ev");
    g_callout_dtor = resolve_sym2("_ZN11CalloutDataD2Ev");
    g_ref_ctor = resolve_sym2("_ZN5proto9ObjectRefC2Ev");
    g_ref_dtor = resolve_sym2("_ZN5proto9ObjectRefD2Ev");
    g_world_fn = resolve_sym2("_ZN17MissionScriptItem5worldEv");
    g_typeid_fn = resolve_sym2("_ZN2ae3ecs6SystemIN3ECS20CalloutMessageSystemEE9getTypeIdEv");
    g_string_assign = resolve_sym2("_ZNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6assignEPKcj");
    static const uint16_t kIntro[] = {0xb5d0, 0xaf02, 0xb086, 0x4604};
    uintptr_t fn = resolve_sym2("_ZN7Mission16MissionSpawnBoss22handleBossIntroductionEv") & ~1u;
    if (!g_fill || !g_enqueue_mission || !g_callout_ctor ||
        !g_callout_dtor || !g_ref_ctor || !g_ref_dtor ||
        !g_world_fn || !g_typeid_fn || !g_string_assign ||
        !fn || (fn & 3) || check_hook(fn, kIntro, 4, 0) != 1) {
        g_hooks_expected++; hook_failed("falas-boss::handleBossIntroduction");
        g_fill = 0;
        return;
    }
    g_intro_tramp = make_trampoline(fn, 8);
    if (!g_intro_tramp ||
        !install_hook_stub(fn, (uintptr_t)&HandleBossIntroductionHook,
                           "falas-boss::handleBossIntroduction")) {
        g_intro_tramp = 0; g_fill = 0;
        return;
    }
    glog("falas-boss: v38.61 instalado taunt52 PT declarado sem-voz tabelas6 bossUid%%6 proto-original-Khador duracao palavras*0.4 clamp2.5-6 fila cooldown20s entourage-intro Kyyrrk5 voz-tableKey grind/informante Tripura/Anila gate-intro respeitado entourage-spawn fora fail-closed");
}
