/* v38.34 falas wingmen radio nativas; v38.35 cooldown 1.0s;
 * v38.40-opengl-wingmen-radio (Joelmir 2026-12-14, declarado):
 * exibicao 5.0->2.5s + sorteio pool160 _NN PT por categoria de
 * acao (enum WingmanMessage), sem repetir imediato na categoria.
 * Base v38.39-opengl-wingmen-guid (wingmen atacam, telefone).
 * CalloutData provado no pristino: nome+0x00 wingmanA/B, texto
 * +0x0c, duracao+0x18 (fila CalloutMessageSystem timer+0xf8),
 * tableKey+0x24 (vazio wingman), voz+0x30 event:/voice/wingmen/
 * wingmen_*_{male|female}{1|2} (genero comp+0x1c, variante
 * random(0,1) nativos em sendGuiMessage 0x159d410).
 * Audio: fila despacha GuiUpdate tipo30 e
 * AudioController::listenToUISoundEvents trata tipos 29/30 ->
 * VoiceHandler::playMsgBoxVoiceOver (gate cutscene +0x6d nasce
 * 1, VoiceHandler+0x5c criado no init) -> WithPath ->
 * tryPlayingLocalizedVoiceOver/FModSound::play(evento). MAS o
 * chamador nativo onFrameProcessed (0x1023170->PLT 0xde632c)
 * corre pre-dispatch (GameLogic::update -> updateControllers
 * -> dispatchMessages_ commit/dispatch/clearActive): a
 * mensagem 29/30 ainda nao committed ou ja apagada, nunca
 * vista activa. Texto sim (GUI consome no dispatch), voz nao.
 * Dialogo tipo23 funciona: handleMessages corre no dispatch.
 * v38.41: hook handleMessages chama original e depois
 * listenToUISoundEvents(this,bus) se mundo +0x6c e VH+0x5c
 * nao-null (fail-closed anti-terminate pos-shutdown; gate
 * cutscene +0x6d nativo dentro do listenUI). Sem duplicar:
 * produtores 29/30 conhecidos sao pre-dispatch e o caminho
 * nativo nunca os ve activos. Tipos 29 missao + 30 wingman
 * passam a tocar (desenho original do listener). beep_start
 * e PetDrone scan, nao radio wingman. Saya/Kyrrk
 * roteirizadas: dialogo tipo23/tableKey, intactas.
 * Texto sorteado substitui so no enqueue sincrono dentro de
 * sendGuiMessage (categoria pendente), so se texto nativo nao
 * vazio (colisao suprimida 50% continua suprimida), via assign
 * nativo std::string. BACK(2) sem _NN: frase fixa, so duracao.
 * Categorias 0/4/5/>11 intocadas (??? original).
 * HUD Flash fixa 5.0 em HudMessagesView::showWingmanMessage
 * (movt 0x40a0) ao chamar JumpgateMessage::show: hook novo so
 * reduz duracao se widget == view+0x11c capturado no show
 * wingman E nome wingmanA/B; callout missao intocado.
 * Trampolins fronteira instrucao Thumb (crash v38.33 lição):
 * sendGui10 enqueue12 show8 jumpgate10. */
/* v38.45 voz por piloto (desvio declarado): genero do evento
 * segue piloto seleccionado do slot, nao wingmanA/B. Acessor
 * em block_wingmen.cpp (incluido depois). */
namespace block_wingmen {
int WmPilotMaleForSlot(int slot);
const char *WmPilotNameForSlot(int slot);
}
namespace wingmen_falas {
static uintptr_t g_sendgui_tramp = 0, g_enqueue_tramp = 0,
                 g_showmsg_tramp = 0, g_jumpgate_tramp = 0;
static uintptr_t g_handle_tramp = 0, g_listen_ui = 0;
static int g_voz_dispatch_logged = 0;
static uintptr_t g_string_assign = 0;
static uintptr_t g_wingman_widget = 0;
static int g_pending_cat = -1;
#include "wingmen_radio_pool.inc"
static const char *WingMsgName(int c) {
    switch (c) {
    case 1: return "KILLED"; case 2: return "BACK";
    case 3: return "KILL"; case 6: return "NEED_HELP";
    case 7: return "WARN_PLAYER";
    case 8: return "PLAYER_SAVES_WINGMAN/thanks";
    case 9: return "PLAYER_DEATH"; case 10: return "PLAYER_REVIVE";
    case 11: return "COLLIDES_WITH_PLAYER"; default: return "?";
    }
}
inline const char *StdStr(uintptr_t s, char *buf, int cap) {
    if (!s) return "(null)";
    const unsigned char *p = (const unsigned char *)s;
    const char *src; int len;
    if (p[0] & 1) { len = *(const int *)(s + 4);
                     src = *(const char *const *)(s + 8); }
    else { len = p[0] >> 1; src = (const char *)(s + 1); }
    if (!src || len < 0 || len > 4096) return "(badstr)";
    if (len >= cap) len = cap - 1;
    for (int i = 0; i < len; i++) buf[i] = src[i];
    buf[len] = 0; return buf;
}
static int StdStrLen(uintptr_t s) {
    if (!s) return -1;
    const unsigned char *p = (const unsigned char *)s;
    int len = (p[0] & 1) ? *(const int *)(s + 4) : (p[0] >> 1);
    return (len < 0 || len > 4096) ? -1 : len;
}
/* v38.40 sorteio sem repetir imediato por categoria (indice e
 * texto: pool tem PT duplicados dentro da categoria). */
static uint32_t g_radio_rng = 0;
static int g_radio_last[12] = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
static const RadioLine *RadioPick(int cat) {
    int count = 0;
    const RadioLine *pool = RadioPoolFor(cat, &count);
    if (!pool || count <= 0) return nullptr;
    if (!g_radio_rng)
        g_radio_rng = (uint32_t)time(nullptr) ^
                      ((uint32_t)getpid() << 16) ^ 0x9e3779b9u;
    uint32_t x = g_radio_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g_radio_rng = x ? x : 0x9e3779b9u;
    int idx = (int)(g_radio_rng % (uint32_t)count);
    if (count > 1 && cat >= 0 && cat < 12 && g_radio_last[cat] >= 0) {
        int guard = 0;
        while (guard++ < count &&
               (idx == g_radio_last[cat] ||
                !strcmp(pool[idx].pt, pool[g_radio_last[cat]].pt)))
            idx = (idx + 1) % count;
    }
    if (cat >= 0 && cat < 12) g_radio_last[cat] = idx;
    return &pool[idx];
}
/* v38.35 cooldown efectivo 1.0s (metade nativo 2.0s, declarado). */
static float g_falas_last_seen = -1.0f;
static void SendGuiHook(uintptr_t self, uintptr_t comp, int cat, int flag) {
    if (self && !(self & 3u)) {
        float *last = (float *)(self + 0x114);
        if (*last > 0.0f && *last != g_falas_last_seen) {
            *last -= 1.0f;
            g_falas_last_seen = *last;
        }
    }
    glog("falas-wing: sendGuiMessage cat=%d %s comp=0x%lx flag=%d cooldown v38.35 2.0->1.0s",
         cat, WingMsgName(cat), (unsigned long)comp, flag);
    int saved = g_pending_cat;
    g_pending_cat = cat;
    using Fn = void (*)(uintptr_t, uintptr_t, int, int);
    ((Fn)g_sendgui_tramp)(self, comp, cat, flag);
    g_pending_cat = saved;
}
/* Reescreve so segmento _male/_female do evento voz+0x30
 * (event:/voice/wingmen/wingmen_<cat>_{male|female}{1|2})
 * para genero do piloto do slot, preservando categoria e
 * variante. BACK(return) incluido: continua mudo por desenho
 * dos dados (sem categoria audio), sem remapear. Fail-closed:
 * padrao desconhecido/piloto invalido/assign indisponivel =>
 * evento nativo intacto. */
static void VozPiloto45(uintptr_t data, const char *name, int cat) {
    const int slot = !strcmp(name, "wingmanA") ? 0 : 1;
    const int male = block_wingmen::WmPilotMaleForSlot(slot);
    const char *pilot = block_wingmen::WmPilotNameForSlot(slot);
    char evb[128];
    const char *ev = StdStr(data + 0x30, evb, sizeof(evb));
    if (male < 0 || !pilot || !g_string_assign) {
        glog("voz-piloto: v38.45 slot=%d cat=%d %s piloto=%s genero=%d assign=%d evento='%s' intacto (fail-closed)",
             slot, cat, WingMsgName(cat), pilot ? pilot : "(invalido)",
             male, g_string_assign ? 1 : 0, ev);
        return;
    }
    static const char kPrefix[] = "event:/voice/wingmen/wingmen_";
    const int plen = (int)sizeof(kPrefix) - 1;
    const int elen = StdStrLen(data + 0x30);
    const char *gender = nullptr;
    int glen = 0;
    if (elen == (int)strlen(ev) && elen > plen &&
        !strncmp(ev, kPrefix, plen)) {
        const char *tail = ev + elen - 1;
        if (*tail == '1' || *tail == '2') {
            if (elen >= 6 && !strncmp(tail - 5, "_male", 5)) {
                gender = tail - 5; glen = 5;
            } else if (elen >= 8 && !strncmp(tail - 7, "_female", 7)) {
                gender = tail - 7; glen = 7;
            }
        }
    }
    if (!gender || gender <= ev + plen) {
        glog("voz-piloto: v38.45 slot=%d cat=%d %s piloto=%s genero=%s evento='%s' padrao desconhecido intacto (fail-closed)",
             slot, cat, WingMsgName(cat), pilot,
             male ? "male" : "female", ev);
        return;
    }
    char novo[128];
    const char *want = male ? "_male" : "_female";
    const int wlen = male ? 5 : 7;
    const int head = (int)(gender - ev);
    if (head + wlen + 1 >= (int)sizeof(novo)) return;
    memcpy(novo, ev, head);
    memcpy(novo + head, want, wlen);
    novo[head + wlen] = ev[elen - 1];
    novo[head + wlen + 1] = 0;
    if (!strcmp(novo, ev)) {
        glog("voz-piloto: v38.45 slot=%d cat=%d %s piloto=%s genero=%s evento='%s' ja-correcto",
             slot, cat, WingMsgName(cat), pilot,
             male ? "male" : "female", ev);
        return;
    }
    using Assign = void (*)(uintptr_t, const char *, unsigned);
    ((Assign)g_string_assign)(data + 0x30, novo, (unsigned)strlen(novo));
    glog("voz-piloto: v38.45 slot=%d cat=%d %s piloto=%s genero=%s evento '%s'->'%s'",
         slot, cat, WingMsgName(cat), pilot,
         male ? "male" : "female", ev, novo);
    (void)glen;
}
static void EnqueueHook(uintptr_t self, uintptr_t data) {
    int cat = g_pending_cat;
    if (data && !(data & 3u) && cat >= 1 && cat <= 11 &&
        cat != 4 && cat != 5) {
        char nb[64], vb[128], kb[64];
        const char *name = StdStr(data, nb, sizeof(nb));
        float *dur = (float *)(data + 0x18);
        int text_len = StdStrLen(data + 0xc);
        int is_wingman = !strcmp(name, "wingmanA") ||
                         !strcmp(name, "wingmanB");
        if (is_wingman) VozPiloto45(data, name, cat);
        /* v38.42 fila: colisao suprimida (texto vazio) enfileirava
         * entrada invisivel de 5.0s que bloqueava a fila sem
         * limite (backlog, falas minutos atrasadas). dur=0 faz o
         * enqueue nativo descartar; supressao preservada. */
        if (is_wingman && text_len == 0 && *dur > 0.0f) {
            *dur = 0.0f;
            glog("radio-wing: v38.42 cat=%d %s nome=%s texto vazio suprimido dur=0 descartado fila",
                 cat, WingMsgName(cat), name);
        }
        if (is_wingman && text_len > 0 && *dur > 0.0f && *dur <= 30.0f) {
            const RadioLine *line = RadioPick(cat);
            if (line && g_string_assign) {
                using Assign = void (*)(uintptr_t, const char *, unsigned);
                ((Assign)g_string_assign)(data + 0xc, line->pt,
                                          (unsigned)strlen(line->pt));
                *dur = 2.5f;
                glog("radio-wing: v38.40 cat=%d %s nome=%s id=%s texto='%s' dur=2.5 voz='%s' tableKey='%s'",
                     cat, WingMsgName(cat), name, line->id, line->pt,
                     StdStr(data + 0x30, vb, sizeof(vb)),
                     StdStr(data + 0x24, kb, sizeof(kb)));
            } else {
                /* BACK sem pool ou assign indisponivel: so duracao */
                *dur = 2.5f;
                glog("radio-wing: v38.40 cat=%d %s nome=%s sem-pool dur=2.5 voz='%s'",
                     cat, WingMsgName(cat), name,
                     StdStr(data + 0x30, vb, sizeof(vb)));
            }
        }
    }
    glog("falas-wing: enqueueWingmanCallout data=0x%lx",
         (unsigned long)data);
    using Fn = void (*)(uintptr_t, uintptr_t);
    ((Fn)g_enqueue_tramp)(self, data);
}
static void ShowMsgHook(uintptr_t self, uintptr_t name, uintptr_t text,
                        float dur) {
    char nb[64], tb[256];
    if (self && !(self & 3u))
        g_wingman_widget = *(uintptr_t *)(self + 0x11c);
    float show_dur = dur > 0.0f ? 2.5f : dur;
    glog("falas-wing: showWingmanMessage nome='%s' texto='%s' dur=%.1f v38.40 exibicao=2.5 widget=0x%lx",
         StdStr(name, nb, sizeof(nb)), StdStr(text, tb, sizeof(tb)), dur,
         (unsigned long)g_wingman_widget);
    using Fn = void (*)(uintptr_t, uintptr_t, uintptr_t, float);
    ((Fn)g_showmsg_tramp)(self, name, text, show_dur);
}
static void JumpgateShowHook(uintptr_t self, uintptr_t name,
                             uintptr_t text, float dur, int flag) {
    char nb[64];
    const char *n = StdStr(name, nb, sizeof(nb));
    float show_dur = dur;
    if (self && self == g_wingman_widget && dur > 2.5f &&
        (!strcmp(n, "wingmanA") || !strcmp(n, "wingmanB"))) {
        show_dur = 2.5f;
        glog("radio-wing: v38.40 Jumpgate wingman nome=%s dur %.1f->2.5",
             n, dur);
    }
    using Fn = void (*)(uintptr_t, uintptr_t, uintptr_t, float, int);
    ((Fn)g_jumpgate_tramp)(self, name, text, show_dur, flag);
}
/* v38.41 voz: handleMessages original (dialogo tipo23 + mundo
 * destruido) e depois o consumidor nativo morto tipos29/30.
 * Espelha o gate de mundo +0x6c do original (onWorldDestruction
 * poe 0 dentro do original) e exige VoiceHandler+0x5c nao-null
 * (listenUI faria assert/abort com null). Gate cutscene +0x6d e
 * volume/mute continuam nativos dentro de listenUI/FMOD. */
static void HandleMessagesHook(uintptr_t self, uintptr_t bus) {
    using Fn = void (*)(uintptr_t, uintptr_t);
    ((Fn)g_handle_tramp)(self, bus);
    if (!g_listen_ui || !self || (self & 3u) || !bus) return;
    if (!*(const unsigned char *)(self + 0x6c)) return;
    if (!*(uintptr_t *)(self + 0x5c)) return;
    if (!g_voz_dispatch_logged) {
        g_voz_dispatch_logged = 1;
        glog("voz-wing: v38.41 listenToUISoundEvents despachado gate6d=%d vh=0x%lx",
             *(const unsigned char *)(self + 0x6d),
             (unsigned long)*(uintptr_t *)(self + 0x5c));
    }
    ((Fn)g_listen_ui)(self, bus);
}
}  // namespace wingmen_falas

static void InstallFalas()
{
    using namespace wingmen_falas;
    g_string_assign = resolve_sym2("_ZNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6assignEPKcj");
    if (!g_string_assign) {
        g_hooks_expected++; hook_failed("falas::stringAssign");
    }
    static const uint16_t kSendGui[] = {0xe92d, 0x4ff0, 0xaf03, 0xf5ad, 0x7d3b};
    static const uint16_t kShowMsg[] = {0xb5f0, 0xaf03, 0xb083, 0x4606};
    static const uint16_t kJumpgate[] = {0xe92d, 0x47f0, 0xaf03, 0xed2d, 0x8b02};
    {
        uintptr_t fn = resolve_sym2("_ZN3ECS13WingmanSystem14sendGuiMessageEPKNS_16WingmanComponentENS0_14WingmanMessage4EnumEb") & ~1u;
        if (!fn || (fn & 3) || check_hook(fn, kSendGui, 5, 0) != 1) {
            g_hooks_expected++; hook_failed("falas::sendGuiMessage");
        } else {
            g_sendgui_tramp = make_trampoline(fn, 10);
            if (!g_sendgui_tramp || !install_hook_stub(fn, (uintptr_t)&SendGuiHook, "falas::sendGuiMessage"))
                g_sendgui_tramp = 0;
        }
    }
    {
        uintptr_t fn = resolve_sym2("_ZN3ECS20CalloutMessageSystem21enqueueWingmanCalloutERK11CalloutData") & ~1u;
        static const uint16_t kEnq[] = {0xed91, 0x0a06, 0xeeb5, 0x0ac0, 0xeef1, 0xfa10};
        if (!fn || (fn & 3) != 2 || check_hook_10(fn, kEnq, 6, (uintptr_t)&EnqueueHook) != 1) {
            g_hooks_expected++; hook_failed("falas::enqueueWingmanCallout");
        } else {
            g_enqueue_tramp = make_trampoline(fn, 12);
            if (!g_enqueue_tramp || !install_hook_stub_10(fn, (uintptr_t)&EnqueueHook, "falas::enqueueWingmanCallout"))
                g_enqueue_tramp = 0;
        }
    }
    {
        uintptr_t fn = resolve_sym2("_ZN3GUI15HudMessagesView18showWingmanMessageERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEES9_f") & ~1u;
        if (!fn || (fn & 3) || check_hook(fn, kShowMsg, 4, 0) != 1) {
            g_hooks_expected++; hook_failed("falas::showWingmanMessage");
        } else {
            g_showmsg_tramp = make_trampoline(fn, 8);
            if (!g_showmsg_tramp || !install_hook_stub(fn, (uintptr_t)&ShowMsgHook, "falas::showWingmanMessage"))
                g_showmsg_tramp = 0;
        }
    }
    {
        /* JumpgateMessage::show 0x11eeb00 mod4=0: hook8 tramp10
         * push.w/add/vpush fronteira, sem PC-relativo copiado. */
        uintptr_t fn = resolve_sym2("_ZN3GUI15JumpgateMessage4showERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEES9_fb") & ~1u;
        if (!fn || (fn & 3) || check_hook(fn, kJumpgate, 5, 0) != 1) {
            g_hooks_expected++; hook_failed("falas::jumpgateShow");
        } else {
            g_jumpgate_tramp = make_trampoline(fn, 10);
            if (!g_jumpgate_tramp || !install_hook_stub(fn, (uintptr_t)&JumpgateShowHook, "falas::jumpgateShow"))
                g_jumpgate_tramp = 0;
        }
    }
    {
        /* v38.41 voz: AudioController::handleMessages 0x1023054
         * mod4=0 hook8 tramp8 push.w/add/sub sem PC-relativo.
         * listenToUISoundEvents resolvido (codigo morto pristino,
         * zero chamadores) e chamado pelo hook pos-original. */
        g_listen_ui = resolve_sym2("_ZN15AudioController21listenToUISoundEventsERKN2ae7message10MessageBusE");
        if (!g_listen_ui) {
            g_hooks_expected++; hook_failed("falas::listenToUISoundEvents");
        }
        static const uint16_t kHandle[] = {0xe92d, 0x43f0, 0xaf03, 0xb085};
        uintptr_t fn = resolve_sym2("_ZN15AudioController14handleMessagesERKN2ae7message10MessageBusE") & ~1u;
        if (!g_listen_ui || !fn || (fn & 3) ||
            check_hook(fn, kHandle, 4, 0) != 1) {
            g_hooks_expected++; hook_failed("falas::handleMessages");
            g_listen_ui = 0;
        } else {
            g_handle_tramp = make_trampoline(fn, 8);
            if (!g_handle_tramp || !install_hook_stub(fn, (uintptr_t)&HandleMessagesHook, "falas::handleMessages")) {
                g_handle_tramp = 0; g_listen_ui = 0;
            }
        }
    }
    glog("falas-wingmen: v38.35 instalado (cooldown 2.0->1.0s) v38.40 radio pool160 PT sorteio categoria sem repetir imediato exibicao 2.5s fila+HUD BACK sem pool, v38.41 voz listenUI despachado no dispatch pos-handleMessages (timing) tipos29/30 gate6c+VH fail-closed sem play duplicado, v38.45 voz genero por piloto seleccionado do slot (BACK mudo dados, fail-closed), sem sonda, sem barra escudo, trampolins fronteira instrucao)");
}
