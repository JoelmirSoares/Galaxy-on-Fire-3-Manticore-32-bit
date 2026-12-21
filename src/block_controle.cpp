/* v38.158-gamepad-so-gameplay (sobre v38.158, rollback
 * v38.158; Joelmir: "O seletor do hangar continua o mesmo"
 * + "Tinha o antigo seletor funcionava melhor, esse que ta
 * no jogo nao funciona"; gameplay congelada, menus apenas).
 * Antigo que funcionava = v38.145 (log wave1_17_rbro:
 * anel=5 dir destacado/ultimo-clicado andando slice a
 * slice): D-pad lado chama original
 * BaseRingView::rotateWheelByController(view,+-1), que
 * resolve mediator view+0x70 e chama
 * GUIRingList::rotateToNextClickableSlice(bool) ->
 * sliceClicked(proxima nao-vazia): maquina de estados
 * original (updatePreselectSlice/updateSnapping) anima
 * naves/armas/dispositivos indo pro lado ate centrar.
 * v38.158 manual rotateRing(angulo e64) nao girava
 * visual: update original sobrescreve angulo a partir do
 * estado/selecionado. Restaurado caminho antigo exacto.
 * A equipa a centrada (ultimo-clicado do giro antigo) e
 * avanca; Y upgrades; Select configuracoes; B volta;
 * HUD fica (sem showroom: sliceClicked de slice diferente
 * nao abre showroom, so clicar ja-centrada abriria e A
 * nao reclica centrada). Regra final menus preservada. */
/* v38.146-controle-icones-y-cursor (sobre v38.145-controle-hangar-seletor;
 * Joelmir: X pequeno voltar=deve ser B, X upgrade=deve ser Y,
 * A confirmar B voltar upgrades Y zero icones X, cursor+seletor
 * hangar com RT clique cursor e A so seletor destacado).
 * Causa X residual provada: attachMenuInputInfo anexa o set
 * IconsTutorialController (labels buttonX/buttonY/buttonA/buttonB,
 * frame1=buttonX) mas gotoAndStop usa getMenuInputFrameName
 * (button_a/button_b/button_y): label nao existe, fica frame1=X
 * para A/B/Y. Correcao: getControllerIconSet->IconsNavigationNX
 * (labels button_a/b/y/L1/L2/R1/R2/minus/plus/digitalUp exactos,
 * unico chamador e attach). Layout: UpgradeButton/openUpgrade e
 * OpenShowroomBtn com icone button_x no data.pdb, PadKeyIcon idem:
 * captura handleItemInCode forca button_y/buttonR2, Icon setIcon
 * button_x->button_a, Button setIcon button_x->button_y.
 * (sobre v38.143-controle-crash-fix,
 * que abre/roda e RT/LT disparam; log wave1_12_1aou: B menuinput7
 * tratado=1, A menuinput6 tratado=0, D-pad 12-15 tratado=0).
 * Joelmir 2026-12-21: menu A selecionar/confirmar, B voltar,
 * analogico L e D-pad mover seletor, Select configuracoes;
 * gameplay movimento correto, RT primaria, LT secundaria,
 * Y usa dispositivo disponivel, RB troca arma.
 *
 * Seletor real (binario): nao ha focus manager de menus; cada
 * Button so responde ao seu unico atalho MenuInput (voltar=7).
 * O desenho original para pad e o cursor PadPointer (GUICursor
 * ja criado em BaseUI::onMovieLoaded), morto nesta build:
 * ctor sem chamadores, activatePadPointer stub vazio. Revivemos
 * o original: loader cria 1x (buffer proprio, nunca liberta),
 * setActive so em menu/pausa, analogico L + D-pad movem o
 * cursor (D-pad adaptacao declarada: original ignora-o, entra
 * como eixo sintetico no mesmo cursor), A clica via
 * simulateMouseClick(6) original (fakeMouseEvent down/up).
 * Eixo Y normal (Joelmir 2026-12-21: cima estava baixo e baixo
 * estava cima no cursor e no jogo): cursor sempre cima=cima
 * baixo=baixo, gameplay normal; inverter Y so depois no menu
 * loader (configuracoes controle), nunca no cursor. B continua Facade (tratado=1 provado),
 * sem clique duplicado. LX/LY deixam de ir como float Facade
 * em menu (scroll analogico de listas perde-se, declarado;
 * LT/RT float e restantes atalhos ficam). Ao entrar em missao:
 * MouseUp se A premido + setActive(false) + velocidade zero.
 * Select em menu abre Opcoes: Facade::openMediator(48) (ID
 * provado, broadcast type1 imediato; type3 da engrenagem
 * enfileira e pode atrasar), so com isInHangarMode (hangar/
 * mapa/start); fora disso passa MenuInput10 original, missao
 * Select sem funcao (nao rouba pausa do Start). Na tela
 * Opcoes o seletor original existe mas navegacao MenuInput
 * esta morta (LY nao registado, LX e slider): D-pad cima/
 * baixo e LY traduzem para selectPrev/Next, A confirma o
 * item selecionado se Facade nao tratar; outras telas cursor.
 *
 * Gameplay: Y pulsa a tecla do proximo dispositivo disponivel
 * (deterministico round-robin 1->2->3 saltando cooldown;
 * disponibilidade lida ao vivo dos DeviceButton capturados em
 * setDeviceInfo, validados por vtable, cooldown byte+0x144;
 * sem captura: ciclo 1-2-3 declarado). A/B/X mantem
 * dispositivo1/2/3 directos. RB troca arma/montagem (pulso X
 * toggle, como antes); LB passa a camera (pulso C, antes Y)
 * para nao duplicar a troca; R3 sem funcao so-log declarado.
 * RT/LT/D-pad provisorio missao/deadzone iguais v38.143.
 * Hooks v38.146: 134 + getControllerIconSet + Icon::setIcon x2 +
 * EquipmentNavigationView/BaseRingView handleItemInCode = hooks139
 * tudo-ou-nada fail-closed. */
namespace controle142 {

struct PadInfo { uint32_t w[6]; }; /* 24B: vptr,id,tipo,?, ?,mascara */
typedef void (*KeyFn)(uintptr_t, const PadInfo*, uint32_t, uint32_t);
typedef void (*AxisFn)(uintptr_t, const PadInfo*, uint32_t, float);
typedef void (*HudFn)(uintptr_t, float);

static uintptr_t g_key_tramp = 0, g_axis_tramp = 0, g_hud_tramp = 0;
typedef uintptr_t (*FacadeInstanceFn)();
typedef int (*HandleMenuFn)(uintptr_t, const uint32_t*, uint32_t);
typedef int (*HandleFloatFn)(uintptr_t, const uint32_t*, float, uint64_t);
static FacadeInstanceFn g_facade_instance = 0;
static HandleMenuFn g_handle_menu = 0;
static HandleFloatFn g_handle_float = 0;
static unsigned long long g_n_menu_direct = 0, g_n_menu_handled = 0;
/* PadPointer original revivido + captura DeviceButton (v38.145) */
typedef uintptr_t (*FacadeGameFn)(uintptr_t);
typedef void (*PadCtorFn)(uintptr_t, uintptr_t);
typedef void (*PadAxisFn)(uintptr_t, const PadInfo*, uint32_t, float);
typedef void (*PadBoolFn)(uintptr_t, bool);
typedef void (*PadUpdateFn)(uintptr_t, float);
typedef void (*PadClickFn)(uintptr_t, const uint32_t*, bool);
typedef void (*OpenMediatorFn)(uintptr_t, uint32_t);
typedef int (*IsHangarFn)(uintptr_t);
typedef void (*SelectItemFn)(uintptr_t, bool);
typedef int (*ClickActionFn)(uintptr_t);
typedef void (*FacadeUpdateFn)(uintptr_t, float);
typedef void (*SetDeviceInfoFn)(uintptr_t, uintptr_t);
static FacadeGameFn g_facade_game = 0;
static PadCtorFn g_pad_ctor = 0;
static PadAxisFn g_pad_axis = 0;
static PadBoolFn g_pad_set_active = 0;
static PadUpdateFn g_pad_update = 0;
static PadClickFn g_pad_click = 0;
static OpenMediatorFn g_open_mediator = 0;
static IsHangarFn g_is_hangar = 0;
static ClickActionFn g_button_click = 0, g_toggle_click = 0;
static uintptr_t g_facade_update_tramp = 0, g_set_device_info_tramp = 0;
static uintptr_t g_device_button_vptr = 0;
static uint32_t g_pad_storage[16] = {}; /* 64B proprios, nunca libertar */
static bool g_pad_created = false, g_pad_active = false, g_a_click_down = false;
static bool g_cursor_click_down = false; /* A fora hangar ou RT hangar */
static bool g_hangar_selector_mode = false; /* L/D-pad seletor, R cursor */
static unsigned long long g_n_cursor_click = 0, g_n_select_options = 0;
static uintptr_t g_device_btn[8] = {};
static int g_device_btn_n = 0, g_y_last_key = 0;
/* v38.145 seletor hangar + icones + privacidade/termos fora */
typedef void (*RingRotateFn)(uintptr_t, float);
typedef void (*RingClickFn)(uintptr_t, uint32_t);
typedef int (*RingIdFn)(uintptr_t);
typedef void (*NavBarFn)(uintptr_t, float);
typedef void (*SelectActionFn)(uintptr_t);
typedef void (*UpgradeSelFn)(uintptr_t, float);
typedef void (*AttachInfoFn)(uintptr_t, const uint32_t*, const char*, bool);
typedef void (*SetIconFn)(uintptr_t, const void*);
typedef void (*SetIconAnchorFn)(uintptr_t, const void*, const void*);
typedef void (*OptionsItemFn)(uintptr_t, const void*, uintptr_t);
typedef void (*SetVisibleFn)(uintptr_t, bool);
static RingRotateFn g_ring_rotate = 0; /* seletor antigo v145: gira e centra */
static RingClickFn g_ring_click = 0; /* nao usado Y v153: abre showroom */
typedef void (*RingTouchHiFn)(uintptr_t, uint32_t);
typedef void (*RingSliceClickedFn)(uintptr_t, uint32_t);
typedef uint32_t (*RingItemIdFn)(uintptr_t, uint32_t);
typedef int (*SliceEmptyFn)(uintptr_t);
typedef void (*NavSetActiveFn)(uintptr_t, const int*);
static RingTouchHiFn g_ring_touch_hi = 0;
static RingSliceClickedFn g_ring_slice_clicked = 0;
static RingItemIdFn g_ring_item_id = 0;
static SliceEmptyFn g_slice_empty = 0;
static NavSetActiveFn g_nav_set_active = 0;
static SelectActionFn g_ring_back_nx = 0, g_skip_cutscene = 0;
static uintptr_t g_hi_ring_view = 0; static uint32_t g_hi_ring_id = 0;
static int g_hi_slice = -1;
static uintptr_t g_nav_hi_view = 0; static int g_nav_hi_index = -1;
struct ShowroomCap { uintptr_t view, open_btn, close_btn, mediator; bool failed; };
static ShowroomCap g_showroom_caps[4] = {};
static uintptr_t g_toggle_showroom_fns[3] = {};
typedef void (*ToggleShowroomFn)(uintptr_t, const uint16_t*);
typedef void (*ShowroomUiFn)(uintptr_t, bool, bool, bool);
typedef void (*ShowroomStateFn)(uintptr_t, bool);
static ShowroomUiFn g_show_showroom_ui = 0;
static ShowroomStateFn g_on_showroom_state = 0;
static uintptr_t g_confirm_btn = 0, g_back_btn = 0;
static uintptr_t g_confirm_failed = 0, g_back_failed = 0;
static uintptr_t g_hud_mediator = 0; static bool g_skip_visible = false;
static bool g_b_down_sent = false;
static bool g_a_skip_down = false, g_a_showroom_down = false, g_b_showroom_down = false;
static RingIdFn g_ring_highlighted = 0, g_ring_last_clicked = 0;
static NavBarFn g_nav_bar = 0;
static SelectActionFn g_select_action = 0;
static SelectActionFn g_next_ship = 0, g_next_weapon = 0, g_next_device = 0;
static UpgradeSelFn g_ship_comp_select = 0, g_ship_comp_scroll = 0;
static AttachInfoFn g_attach_tramp = 0;
static SetIconFn g_set_icon_tramp = 0;
static SetIconAnchorFn g_set_icon_anchor_tramp = 0;
static OptionsItemFn g_options_item_tramp = 0;
static SetIconFn g_icon_set_icon_tramp = 0;
static SetIconAnchorFn g_icon_set_icon_anchor_tramp = 0;
static OptionsItemFn g_equip_item_tramp = 0, g_ring_item_tramp = 0;
static uintptr_t g_upgrade_btn = 0, g_upgrade_view = 0;
static uintptr_t g_upgrade_buy_btn = 0, g_upgrade_buy_view = 0;
static OptionsItemFn g_ship_up_item_tramp = 0, g_weapon_up_item_tramp = 0;
static UpgradeSelFn g_weapon_comp_scroll = 0;
static uintptr_t g_showroom_btn = 0, g_showroom_view = 0;
static uintptr_t g_portal_btn = 0; /* prompt digitalUp original */
static unsigned long long g_n_select_upgrade = 0, g_n_rt_cursor = 0;
static SetVisibleFn g_item_set_visible = 0, g_item_set_selectable = 0;
static unsigned long long g_n_hangar_nav = 0, g_n_icon_fix = 0,
    g_n_icon_hide = 0, g_n_privacy_hide = 0;
static int g_lx_nav_state = 0, g_ly_bar_state = 0;
static uint64_t g_repeat_next_us = 0;
static int g_repeat_dir = 0; /* 1 esq 2 dir 3 cima 4 baixo (anel/barra/comp) */
/* v38.152: sem seletor generico; so hangar tem seletor */
typedef int (*ItemIntFn)(uintptr_t);
static ItemIntFn g_item_is_visible = 0; /* prompt portal */
static PadBoolFn g_pad_set_visible = 0;
/* Options MEDIATOR_ID=48 provado */
static uintptr_t g_mapper = 0;
static PadInfo g_pad_info;
static bool g_pad_info_ok = false;
static uint64_t g_hud_fresh_us = 0;
static bool g_hud_paused = false;
static bool g_ctx_mission = false;
static uint64_t g_last_pad_us = 0, g_last_agg_us = 0;
static unsigned long long g_n_key = 0, g_n_axis = 0, g_n_dedup = 0,
    g_n_synth = 0, g_n_release = 0, g_n_menu = 0;

/* teclas sinteticas seguradas (pulsos X/C nao entram) */
enum { K_A, K_D, K_W, K_S, K_F, K_R, K_Q, K_E, K_SPACE, K_V,
       K_1, K_2, K_3, K_COUNT };
static const uint32_t kSynth[K_COUNT] =
    {'A', 'D', 'W', 'S', 'F', 'R', 'Q', 'E', ' ', 'V', '1', '2', '3'};
static uint32_t g_held = 0;
static bool g_btn_state[64] = {};
static float g_axis[6] = {};
static bool g_stick_active[2] = {};
static int g_stick_mask[2] = {-1, -1};
static bool g_trig_btn[2] = {}, g_trig_axis[2] = {}, g_trig_out[2] = {};
static bool g_trig_dpad[2] = {}; /* provisorio independente: soltar D-pad nao solta RT/LT */
static uint64_t g_trig_axis_on_us[2] = {}; /* debounce eixo dual Android 1/0 alternado */

static uint64_t NowUs()
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

static void EmitAscii(uint32_t ascii, bool down)
{
    if (!g_key_tramp || !g_mapper || !g_pad_info_ok) return;
    PadInfo info = g_pad_info;
    info.w[2] = 1; /* tipo1 teclado, copia do deviceInfo do pad */
    g_n_synth++;
    ((KeyFn)g_key_tramp)(g_mapper, &info, ascii, down ? 1u : 0u);
}

static void SetHeld(int idx, bool down)
{
    const bool cur = (g_held & (1u << idx)) != 0;
    if (cur == down) return;
    if (down) g_held |= (1u << idx); else g_held &= ~(1u << idx);
    EmitAscii(kSynth[idx], down);
}

static void Pulse(uint32_t ascii) /* toggle: X montagem, C camera */
{
    EmitAscii(ascii, true);
    EmitAscii(ascii, false);
}

static void ReleaseAll(const char* why)
{
    if (!g_held && !g_trig_out[0] && !g_trig_out[1]) {
        g_stick_active[0] = g_stick_active[1] = false;
        g_stick_mask[0] = g_stick_mask[1] = -1;
        return;
    }
    g_n_release++;
    glog("controle: v38.160 liberta teclas sinteticas held=0x%x motivo=%s",
         g_held, why);
    for (int i = 0; i < K_COUNT; i++)
        if (g_held & (1u << i)) EmitAscii(kSynth[i], false);
    g_held = 0;
    g_trig_out[0] = g_trig_out[1] = false;
    g_trig_dpad[0] = g_trig_dpad[1] = false;
    g_stick_active[0] = g_stick_active[1] = false;
    g_stick_mask[0] = g_stick_mask[1] = -1;
}

static void PadSetActive(bool active);
static bool ContextMission(uint64_t now)
{
    const bool mission = g_hud_fresh_us != 0 && !g_hud_paused &&
        now >= g_hud_fresh_us && now - g_hud_fresh_us <= 1000000ull;
    if (mission != g_ctx_mission) {
        g_ctx_mission = mission;
        glog("controle: v38.160 contexto=%s hud-fresco=%d pausa=%d",
             mission ? "missao" : "menu",
             g_hud_fresh_us ? 1 : 0, g_hud_paused ? 1 : 0);
        if (!mission) ReleaseAll("contexto-menu-ou-pausa");
        if (g_pad_created) PadSetActive(false); /* v158 cursor menu removido */
    }
    return mission;
}

/* v38.159 mapeamento: 5 acoes remapeaveis no menu loader
 * (g_pad_map loader_p116: primaria, secundaria, dispositivo,
 * troca-arma, camera; padrao RT/LT/Y/RB/LB perfeito v38.158).
 * Botao fisico 50..59 despacha UMA acao, sem duplicar: se
 * A/B/X forem remapeados, o dispositivo directo 1/2/3 desse
 * botao desliga. LT/RT botao+eixo sao a mesma fonte fisica.
 * D-pad baixo provisorio so acompanha secundaria se ela
 * continuar no LT. Start/Select/D-pad cima intactos. */
static void UseAvailableDevice();
static bool PhysicalDown(int id)
{
    if (id == 56) return g_trig_out[0];
    if (id == 57) return g_trig_out[1];
    return id >= 50 && id <= 59 && g_btn_state[id];
}
static void UpdateFire(int action) /* 0 primaria espaco, 1 secundaria V */
{
    bool out = PhysicalDown(g_pad_map[action]);
    if (action == 1 && g_pad_map[1] == 56 && g_trig_dpad[0]) out = true;
    SetHeld(action ? K_V : K_SPACE, out);
    glog("controle: v38.160 acao-%s botao=%s %s mapeamento-loader sem-duplicar",
         action ? "secundaria" : "primaria",
         PadBtnName(g_pad_map[action]), out ? "down" : "up");
}
static void DispatchPhysical(int id, bool down)
{
    if (id == g_pad_map[0]) { UpdateFire(0); return; }
    if (id == g_pad_map[1]) { UpdateFire(1); return; }
    if (id == g_pad_map[2]) {
        if (down) UseAvailableDevice();
        glog("controle: v38.160 acao-dispositivo botao=%s down=%d mapeamento-loader",
             PadBtnName(id), down ? 1 : 0);
        return;
    }
    if (id == g_pad_map[3]) {
        if (down) Pulse('X');
        glog("controle: v38.160 acao-troca-arma botao=%s down=%d pulso-X mapeamento-loader",
             PadBtnName(id), down ? 1 : 0);
        return;
    }
    if (id == g_pad_map[4]) {
        if (down) Pulse('C');
        glog("controle: v38.160 acao-camera botao=%s down=%d pulso-C mapeamento-loader",
             PadBtnName(id), down ? 1 : 0);
        return;
    }
    if (id >= 50 && id <= 52) { /* A/B/X livres: dispositivo directo */
        SetHeld(K_1 + (id - 50), down);
        glog("controle: v38.160 %s-dispositivo%d down=%d livre-sem-remapear",
             PadBtnName(id), id - 49, down ? 1 : 0);
        return;
    }
    glog("controle: v38.160 %s missao down=%d sem-funcao so-log",
         PadBtnName(id), down ? 1 : 0);
}
static void ApplyTrigger(int t) /* fonte fisica LT/RT: botao ou eixo */
{
    const bool out = g_trig_btn[t] || g_trig_axis[t];
    if (out == g_trig_out[t]) return;
    g_trig_out[t] = out;
    glog("controle: v38.160 gatilho-%s %s (botao=%d eixo=%d independente sem-cruzar)",
         t ? "RT" : "LT", out ? "down" : "up",
         g_trig_btn[t] ? 1 : 0, g_trig_axis[t] ? 1 : 0);
    DispatchPhysical(56 + t, out);
}
/* Eixo de gatilho: log v38.147 prova eixo4=RT e eixo5=LT (RT premido
 * disparou eixo4, LT premido eixo5 alternando 1/0 pelo eixo dual
 * Android BRAKE/LTRIGGER). Mapeamento antigo eixo4=LT/eixo5=RT
 * combinava os disparos. Debounce: eixo so solta apos 150ms sem
 * valor alto, avaliado no tick; botao nunca depende do eixo. */
static void TriggerAxisEvent(int t, float value, uint64_t now)
{
    const bool on = g_trig_axis[t] ? value > 0.35f : value > 0.5f;
    if (on) {
        g_trig_axis_on_us[t] = now;
        if (!g_trig_axis[t]) { g_trig_axis[t] = true; ApplyTrigger(t); }
    }
}
static void TriggerAxisTick(uint64_t now)
{
    for (int t = 0; t < 2; t++) {
        if (g_trig_axis[t] && now >= g_trig_axis_on_us[t] &&
            now - g_trig_axis_on_us[t] > 150000ull) {
            g_trig_axis[t] = false;
            ApplyTrigger(t);
        }
    }
}

static float ClampAxis(float v)
{
    if (v != v) return 0.0f; /* NaN fail-closed */
    if (v < -1.0f) return -1.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}


static uintptr_t PadPtr() { return (uintptr_t)g_pad_storage; }
static bool EnsurePadPointer()
{
    if (g_pad_created) return true;
    if (!g_pad_ctor || !g_facade_instance || !g_facade_game) return false;
    const uintptr_t facade = g_facade_instance();
    if (!facade) return false;
    const uintptr_t game = g_facade_game(facade);
    if (!game) return false;
    g_pad_ctor(PadPtr(), game);
    g_pad_created = true;
    glog("controle: v38.160 cursor-original PadPointer criado 1x pos=%.0f,%.0f GUICursor-menu",
         (double)*(float*)(PadPtr() + 4), (double)*(float*)(PadPtr() + 8));
    return true;
}
static void PadSetActive(bool active)
{
    if (!g_pad_created || g_pad_active == active) return;
    if (!active && g_cursor_click_down && g_pad_click) {
        const uint32_t mi = 6;
        g_pad_click(PadPtr(), &mi, false); /* MouseUp: nada preso */
        g_cursor_click_down = false; g_a_click_down = false;
        glog("controle: v38.160 cursor clique-up forcado ao sair do menu nada-preso");
    }
    if (!active && g_pad_axis && g_pad_info_ok) {
        g_pad_axis(PadPtr(), &g_pad_info, 0, 0.0f);
        g_pad_axis(PadPtr(), &g_pad_info, 1, 0.0f);
    }
    g_pad_active = active;
    if (g_pad_set_active) g_pad_set_active(PadPtr(), active);
    glog("controle: v38.160 cursor-original ativo=%d contexto=%s",
         active ? 1 : 0, active ? "menu" : "inativo");
}
static float DeadAxis(float v)
{
    v = ClampAxis(v);
    if (v < 0.12f && v > -0.12f) return 0.0f; /* deadzone menu 0.12 */
    return v;
}
static void CursorFeedAxes() /* fora hangar: cursor L+R+D-pad */
{
    if (!g_pad_created || !g_pad_active || !g_pad_axis || !g_pad_info_ok)
        return;
    float x = DeadAxis(g_axis[2]) + DeadAxis(g_axis[0]);
    float y = DeadAxis(g_axis[3]) + DeadAxis(g_axis[1]);
    if (g_btn_state[46]) x -= 0.75f; /* D-pad esquerda */
    if (g_btn_state[47]) x += 0.75f; /* D-pad direita */
    if (g_btn_state[48]) y -= 0.75f; /* D-pad cima */
    if (g_btn_state[49]) y += 0.75f; /* D-pad baixo */
    g_pad_axis(PadPtr(), &g_pad_info, 0, ClampAxis(x));
    /* eixo-Y-normal cursor cima=cima baixo=baixo (Joelmir) */
    g_pad_axis(PadPtr(), &g_pad_info, 1, ClampAxis(y));
}
static bool CursorClick(bool down, const char* origem)
{
    if (!EnsurePadPointer()) return false;
    PadSetActive(true);
    if (!g_pad_click) return false;
    if (g_cursor_click_down == down) return true; /* sem duplicar */
    const uint32_t mi = 6; /* clique original sob cursor */
    g_pad_click(PadPtr(), &mi, down);
    g_cursor_click_down = down; g_a_click_down = down;
    if (down) g_n_cursor_click++;
    glog("controle: v38.160 menu-cursor %s-%s clique-original pos=%.0f,%.0f item-sob-cursor A-seleciona-cursor-fora-hangar",
         origem, down ? "down" : "up",
         (double)*(float*)(PadPtr() + 4), (double)*(float*)(PadPtr() + 8));
    return true;
}
static bool CursorClickA(bool down) { return CursorClick(down, "A"); }
static bool InHangarMode()
{
    if (!g_is_hangar || !g_facade_instance) return false;
    const uintptr_t facade = g_facade_instance();
    return facade && g_is_hangar(facade);
}
static bool SelectOpensOptions()
{
    /* Select abre configuracoes (regra final), hangar incluido;
     * so chamado fora de missao. */
    if (!g_open_mediator || !g_facade_instance) return false;
    const uintptr_t facade = g_facade_instance();
    if (!facade) return false;
    g_open_mediator(facade, 48);
    g_n_select_options++;
    glog("controle: v38.160 Select abre-Configuracoes openMediator48 hangar-menu-mapa-nao-missao");
    return true;
}
/* ---- v38.145: contexto hangar por mediator ID (padrao Options) ---- */
struct HangarCtx {
    int mode; /* 0 cursor, 1 anel+barra, 2 componente nave */
    uintptr_t ring_view, ring_child, nav_view, nav_child, comp_view;
    uint32_t ring_id;
};
static bool FindChild(uint32_t want_id, uintptr_t* child_out,
                      uintptr_t* view_out)
{
    if (!g_facade_instance) return false;
    const uintptr_t facade = g_facade_instance();
    if (!facade) return false;
    const uintptr_t handler = *(uintptr_t*)(facade + 0x10);
    if (!handler) return false;
    const uintptr_t pbegin = *(uintptr_t*)(handler + 0x08);
    const uintptr_t pend = *(uintptr_t*)(handler + 0x0c);
    if (!pbegin || pend < pbegin || pend - pbegin > 64) return false;
    for (uintptr_t pp = pbegin; pp < pend; pp += 4) {
        const uintptr_t parent = *(uintptr_t*)pp;
        if (!parent) continue;
        const uintptr_t cbegin = *(uintptr_t*)(parent + 0x44);
        const uintptr_t cend = *(uintptr_t*)(parent + 0x48);
        if (!cbegin || cend < cbegin || cend - cbegin > 256) continue;
        for (uintptr_t cp = cbegin; cp < cend; cp += 4) {
            const uintptr_t child = *(uintptr_t*)cp;
            if (!child || *(uint32_t*)(child + 0x24) != want_id) continue;
            if (!*(const uint8_t*)(child + 0x34)) continue;
            const uintptr_t view = *(uintptr_t*)(child + 0x30);
            if (!view) continue;
            *child_out = child; *view_out = view;
            return true;
        }
    }
    return false;
}
static HangarCtx HangarContext()
{
    HangarCtx c = {};
    if (!g_ring_rotate || !g_ring_touch_hi || !g_ring_slice_clicked ||
        !g_ring_item_id || !g_slice_empty || !g_ring_highlighted)
        return c; /* seletor desligado inteiro: cursor v38.144 */
    uintptr_t child = 0, view = 0;
    /* cursor: loja68 wingmen62 blueprint49 gacha85/86.
     * Melhoria arma27/dispositivo28: seletor hangar (Joelmir). */
    static const uint32_t kCursorIds[] = {68, 62, 49, 85, 86};
    for (unsigned i = 0; i < sizeof(kCursorIds) / sizeof(kCursorIds[0]); i++)
        if (FindChild(kCursorIds[i], &child, &view)) return c;
    if (FindChild(27, &child, &view) || FindChild(28, &child, &view)) {
        c.mode = 2; c.comp_view = view; c.ring_id = 27;
        return c;
    }
    if (FindChild(23, &child, &view) && g_ship_comp_select) {
        const int idx = *(int*)(view + 0x138);
        if (idx >= 0 && idx <= 3) {
            c.mode = 2; c.comp_view = view;
            return c;
        }
        return c;
    }
    static const uint32_t kRingIds[] = {5, 9, 29}; /* nave arma dispositivo */
    for (unsigned i = 0; i < 3; i++) {
        if (!FindChild(kRingIds[i], &child, &view)) continue;
        /* validacao estrutural fail-closed */
        if (*(uintptr_t*)(view + 0x70) != child) return c;
        if (!*(uintptr_t*)(view + 0x110)) return c;
        if (*(uintptr_t*)(child + 0x84) != view) return c;
        c.ring_view = view; c.ring_child = child; c.ring_id = kRingIds[i];
        break;
    }
    if (!c.ring_view) return c;
    if (g_nav_set_active && FindChild(59, &child, &view)) {
        const int idx = *(int*)(view + 0x284);
        if (*(uintptr_t*)(child + 0x38) == view && idx >= 0 && idx <= 6) {
            c.nav_view = view; c.nav_child = child;
        }
    }
    c.mode = 1;
    return c;
}
static int HangarHighlightedSlice(const HangarCtx& c)
{
    const uintptr_t ring = *(uintptr_t*)(c.ring_view + 0x110);
    if (!ring) return -1;
    if (g_hi_ring_view != c.ring_view || g_hi_ring_id != c.ring_id ||
        g_hi_slice < 0 || g_hi_slice > 9) {
        g_hi_ring_view = c.ring_view; g_hi_ring_id = c.ring_id;
        g_hi_slice = g_ring_highlighted(ring);
        if (g_hi_slice < 0 || g_hi_slice > 9) g_hi_slice = 0;
    }
    return g_hi_slice;
}
static void HangarRotate(const HangarCtx& c, int dir) /* seletor antigo v145 */
{
    if (!c.ring_view || !dir || !g_ring_rotate) return;
    const uintptr_t ring = *(uintptr_t*)(c.ring_view + 0x110);
    const int before = (ring && g_ring_highlighted) ?
        g_ring_highlighted(ring) : -99;
    const int last_before = (ring && g_ring_last_clicked) ?
        g_ring_last_clicked(ring) : -99;
    /* caminho antigo exacto v38.145, provado log wave1_17:
     * rotateWheelByController -> rotateToNextClickableSlice
     * -> sliceClicked(proxima nao-vazia); animacao original
     * gira naves/armas/dispositivos pro lado ate centrar */
    g_ring_rotate(c.ring_view, dir > 0 ? 1.0f : -1.0f);
    const int after = (ring && g_ring_highlighted) ?
        g_ring_highlighted(ring) : -99;
    const int last = (ring && g_ring_last_clicked) ?
        g_ring_last_clicked(ring) : -99;
    if (last >= 0 && last <= 9) {
        g_hi_ring_view = c.ring_view; g_hi_ring_id = c.ring_id;
        g_hi_slice = last; /* centrada/selecionada pelo giro */
    }
    g_n_hangar_nav++;
    glog("controle: v38.160 hangar-seletor-antigo anel=%u dir=%s naves-indo-pro-lado destacado %d->%d centrada %d->%d rotateWheelByController-original HUD-fica A-equipa-centrada-avanca",
         c.ring_id, dir > 0 ? "direita" : "esquerda", before, after,
         last_before, last);
}
static void HangarBar(const HangarCtx& c, int dir) /* +1 cima -1 baixo: visual SO */
{
    if (!c.nav_view || !dir) return;
    if (g_nav_hi_view != c.nav_view || g_nav_hi_index < 0 || g_nav_hi_index > 6) {
        g_nav_hi_view = c.nav_view;
        g_nav_hi_index = *(int*)(c.nav_view + 0x284);
        if (g_nav_hi_index < 0 || g_nav_hi_index > 6) g_nav_hi_index = 0;
    }
    const int before = g_nav_hi_index;
    /* original: cima(+float) indice-1, baixo(-float) indice+1, clamp 0..6 */
    g_nav_hi_index += dir > 0 ? -1 : 1;
    if (g_nav_hi_index < 0) g_nav_hi_index = 0;
    if (g_nav_hi_index > 6) g_nav_hi_index = 6;
    if (g_nav_set_active) g_nav_set_active(c.nav_view, &g_nav_hi_index);
    g_n_hangar_nav++;
    glog("controle: v38.160 hangar-seletor-dpad barra-categorias dir=%s indice %d->%d so-destaque-visual sem-auto-clique HUD-fica",
         dir > 0 ? "cima" : "baixo", before, g_nav_hi_index);
}
static void HangarComp(const HangarCtx& c, int dir, bool scroll)
{
    if (!c.comp_view || !dir) return;
    const int before = c.ring_id == 27 ? -1 : *(int*)(c.comp_view + 0x138);
    if (c.ring_id == 27) { /* melhoria arma/dispositivo: scroll original */
        if (g_weapon_comp_scroll) g_weapon_comp_scroll(c.comp_view, dir > 0 ? 1.0f : -1.0f);
    } else if (scroll) { if (g_ship_comp_scroll) g_ship_comp_scroll(c.comp_view, dir > 0 ? 1.0f : -1.0f); }
    else if (g_ship_comp_select) g_ship_comp_select(c.comp_view, dir > 0 ? 1.0f : -1.0f);
    g_n_hangar_nav++;
    glog("controle: v38.160 hangar-seletor componente-nave dir=%d scroll=%d indice %d->%d",
         dir, scroll ? 1 : 0, before, c.ring_id == 27 ? -1 : *(int*)(c.comp_view + 0x138));
}
static bool HangarConfirmA(const HangarCtx& c, bool down)
{
    if (c.mode == 1) {
        if (!down) return true;
        if (c.nav_view && g_nav_hi_view == c.nav_view && g_nav_hi_index == 6 &&
            g_select_action) {
            glog("controle: v38.160 hangar-seletor A barra-indice6 selectAction inicia-missao-original");
            g_select_action(c.nav_child);
            return true;
        }
        const uintptr_t ring = *(uintptr_t*)(c.ring_view + 0x110);
        const int last = (ring && g_ring_last_clicked) ?
            g_ring_last_clicked(ring) : -99;
        const int id = (last >= 0 && last <= 9) ? last :
            HangarHighlightedSlice(c); /* centrada pelo giro antigo */
        /* A confirma selecionado (regra final): equipa o
         * destacado via sliceClicked original (sem showroom,
         * HUD fica) e ja avanca closeAndGotoNextScreen. */
        SelectActionFn next = c.ring_id == 5 ? g_next_ship :
            c.ring_id == 9 ? g_next_weapon :
            c.ring_id == 29 ? g_next_device : 0;
        const int equipou = (id >= 0 && id != last && ring) ? 1 : 0;
        glog("controle: v38.160 hangar A-equipa-avanca anel=%u destacado=%d selecionado=%d equipou=%d next-original=%d sliceClicked-original sem-showroom HUD-fica",
             c.ring_id, id, last, equipou, next ? 1 : 0);
        if (equipou) g_ring_slice_clicked(ring, (uint32_t)id);
        if (next && c.ring_child) next(c.ring_child);
        else { const uint32_t mi = 6; const uintptr_t f =
            g_facade_instance ? g_facade_instance() : 0;
            if (f && g_handle_menu) { g_handle_menu(f, &mi, 1);
                g_handle_menu(f, &mi, 0); } }
        return true;
    }
    if (c.mode == 2) {
        if (!down) return true;
        /* A confirma tudo (Joelmir): atalho original primeiro;
         * sem tratar, clique no botao compra melhoria capturado
         * nesta view, so com A explicito. */
        const uint32_t mi = 6; int handled = 0;
        const uintptr_t facade = g_facade_instance ? g_facade_instance() : 0;
        if (facade && g_handle_menu) handled = g_handle_menu(facade, &mi, 1);
        g_n_menu_direct++; if (handled) g_n_menu_handled++;
        int ok = 0;
        if (!handled && g_upgrade_buy_btn &&
            g_upgrade_buy_view == c.comp_view && g_button_click)
            ok = g_button_click(g_upgrade_buy_btn);
        if (!handled && !ok) CursorClickA(true), CursorClickA(false);
        glog("controle: v38.160 hangar-melhoria A-confirma-compra caminho=%s so-A-explicito B-volta",
             handled ? "atalho-original" : ok ? "botao-compra-capturado" : "cursor");
        return true;
    }
    return false;
}
static bool HangarYUpgrades(const HangarCtx& c, bool down)
{
    if (!down) return true;
    if (c.mode != 1) {
        glog("controle: v38.160 hangar Y-upgrades modo=%d ja-nos-upgrades B-so-volta", c.mode);
        return true;
    }
    const uintptr_t ring = *(uintptr_t*)(c.ring_view + 0x110);
    const int last = (ring && g_ring_last_clicked) ? g_ring_last_clicked(ring) : -99;
    const int hi = (last >= 0 && last <= 9) ? last :
        HangarHighlightedSlice(c); /* centrada pelo giro antigo */
    g_n_select_upgrade++;
    if (hi >= 0 && hi != last && ring) {
        glog("controle: v38.160 hangar Y-upgrades seleciona-destacado anel=%u slice=%d ultimo-clicado=%d sliceClicked-original sem-showroom antes-abrir",
             c.ring_id, hi, last);
        g_ring_slice_clicked(ring, (uint32_t)hi);
    }
    if (g_upgrade_btn && g_button_click) {
        const int ok = g_button_click(g_upgrade_btn);
        glog("controle: v38.160 hangar Y-upgrades abre-armatureButton_NEW anel=%u destacado=%d abriu=%s sem-gastar-moeda B-volta",
             c.ring_id, hi, ok ? "sim" : "nao-fallback-Y");
        if (ok) return true;
    }
    const uint32_t mi = 8; int handled = 0; /* 8=Y original */
    const uintptr_t facade = g_facade_instance ? g_facade_instance() : 0;
    if (facade && g_handle_menu) {
        handled = g_handle_menu(facade, &mi, 1);
        g_handle_menu(facade, &mi, 0);
    }
    g_n_menu_direct++; if (handled) g_n_menu_handled++;
    glog("controle: v38.160 hangar Y-upgrades fallback-menuinput8-Y-original abriu=%s sem-gastar",
         handled ? "sim" : "cursor");
    if (!handled) CursorClickA(true), CursorClickA(false);
    return true;
}
static void HangarRepeatTick(uint64_t now)
{
    if (!g_repeat_dir || now < g_repeat_next_us) return;
    const HangarCtx c = HangarContext();
    if (!c.mode) { g_repeat_dir = 0; return; }
    if (c.mode == 1) {
        if (g_repeat_dir == 1) HangarRotate(c, -1);
        else if (g_repeat_dir == 2) HangarRotate(c, 1);
        else if (g_repeat_dir == 3) HangarBar(c, 1);
        else if (g_repeat_dir == 4) HangarBar(c, -1);
    } else {
        if (g_repeat_dir == 1) HangarComp(c, -1, false);
        else if (g_repeat_dir == 2) HangarComp(c, 1, false);
        else if (g_repeat_dir == 3) HangarComp(c, 1, true);
        else if (g_repeat_dir == 4) HangarComp(c, -1, true);
    }
    g_repeat_next_us = now + 180000ull;
}
/* ---- icones: string libc++ (SSO ou longa) leitura segura ---- */
static const char* CppStrData(const void* s, unsigned* len_out)
{
    const uint8_t* b = (const uint8_t*)s;
    if (!b) { *len_out = 0; return ""; }
    if (b[0] & 1) { /* longa: cap(4) size(4) ptr(4) */
        *len_out = *(const uint32_t*)(b + 4);
        const char* p = *(char* const*)(b + 8);
        return p ? p : "";
    }
    *len_out = b[0] >> 1;
    return (const char*)(b + 1);
}
static bool CppStrEq(const void* s, const char* want)
{
    unsigned len = 0;
    const char* d = CppStrData(s, &len);
    unsigned wl = 0; while (want[wl]) wl++;
    if (len != wl) return false;
    for (unsigned i = 0; i < len; i++) if (d[i] != want[i]) return false;
    return true;
}
struct SsoStr { uint8_t b[12]; };
/* string libc++ 32-bit: SSO <=10 aqui; longa (button_minus=12)
 * cap=(32<<1)|1 size ptr literal estatico, setIcon copia. */
static SsoStr MakeSso(const char* s)
{
    SsoStr r = {};
    unsigned n = 0; while (s[n] && n < 10) n++;
    r.b[0] = (uint8_t)(n << 1);
    for (unsigned i = 0; i < n; i++) r.b[1 + i] = (uint8_t)s[i];
    return r;
}
static SsoStr MakeFrameStr(const char* s)
{
    unsigned n = 0; while (s[n]) n++;
    if (n <= 10) return MakeSso(s);
    SsoStr r = {};
    *(uint32_t*)(r.b + 0) = (32u << 1) | 1u;
    *(uint32_t*)(r.b + 4) = n;
    *(const char**)(r.b + 8) = s;
    return r;
}

static void AttachInfoWrap(uintptr_t self, const uint32_t* mi,
                           const char* anchor, bool flag)
{
    if (!g_attach_tramp) return;
    const uint32_t v = mi ? *mi : 0;
    /* X (9) nao tem funcao de menu no mapeamento do Joelmir:
     * prompt X generico escondido; restantes passam originais
     * (A6 confirmar, B7 voltar, minus10 Select, plus11 Start,
     * R1/R2/L1/L2/Y nos seus sitios). Log prova o sistema. */
    if (v == 9 || (!g_ctx_mission && (v == 6 || v == 7 || v == 8 || v == 10))) {
        /* v38.158 gamepad so gameplay: sem prompts A/B/Y/Select menu */
        g_n_icon_hide++;
        glog("controle: v38.160 icone menu escondido menuinput=%u anchor=%s gamepad-so-gameplay menus-toque",
             v, anchor ? anchor : "(null)");
        return;
    }
    static const char* kFrame[17] = {"?","?","buttonR1","buttonR2",
        "buttonL1","buttonL2","button_a","button_b","button_y","button_x",
        "button_minus","button_plus","digitalUp","digitalDown",
        "digitalLeft","digitalRight","button_home"};
    if (v == 6) g_confirm_btn = self;
    if (v == 7) g_back_btn = self;
    if (v == 12) { /* digitalUp: entrar no portal (Joelmir) */
        g_portal_btn = self;
        glog("controle: v38.160 portal-prompt digitalUp capturado item=0x%lx anchor=%s Dpad-cima-entra-portal",
             (unsigned long)self, anchor ? anchor : "(null)");
    }
    glog("controle: v38.160 icone menuinput=%u frame=%s set=IconsNavigationNX anchor=%s A-confirmar-B-voltar-Y-upgrades-Select-configuracoes",
         v, v < 17 ? kFrame[v] : "?", anchor ? anchor : "(null)");
    g_attach_tramp(self, mi, anchor, flag);
}
static bool IsButtonFrame(const void* icon)
{
    unsigned len = 0; const char* d = CppStrData(icon, &len);
    return len > 6 && d[0]=='b' && d[1]=='u' && d[2]=='t' &&
           d[3]=='t' && d[4]=='o' && d[5]=='n';
}
static void LogButtonFrame(const char* sistema, const void* icon)
{
    if (!IsButtonFrame(icon)) return;
    unsigned len = 0; const char* d = CppStrData(icon, &len);
    glog("controle: v38.160 icone-censo %s frame=%.*s",
         sistema, (int)(len > 24 ? 24 : len), d);
}
static const char* ControllerIconSetWrap()
{
    static bool logged = false;
    if (!logged) { logged = true;
        glog("controle: v38.160 icone-set IconsTutorialController->IconsNavigationNX labels-button_a-b-y-exactos zero-X-frame1"); }
    return "IconsNavigationNX";
}
static void SetIconWrap(uintptr_t self, const void* icon)
{
    if (!g_set_icon_tramp) return;
    LogButtonFrame("Button::setIcon", icon);
    if (CppStrEq(icon, "button_x")) {
        /* layout NX upgrade: Joelmir upgrades=Y, nunca X */
        SsoStr y = MakeFrameStr("button_y");
        g_n_icon_fix++;
        glog("controle: v38.160 icone layout button_x->button_y upgrades-Y");
        g_set_icon_tramp(self, &y);
        return;
    }
    g_set_icon_tramp(self, icon);
}
static void IconSetIconWrap(uintptr_t self, const void* icon)
{
    if (!g_icon_set_icon_tramp) return;
    LogButtonFrame("Icon::setIcon", icon);
    if (CppStrEq(icon, "button_x")) {
        /* PadKeyIcon MissionInfo: confirmar=A, nunca X */
        SsoStr a = MakeSso("button_a");
        g_n_icon_fix++;
        glog("controle: v38.160 icone Icon button_x->button_a confirmar-A");
        g_icon_set_icon_tramp(self, &a);
        return;
    }
    g_icon_set_icon_tramp(self, icon);
}
static void IconSetIconAnchorWrap(uintptr_t self, const void* icon,
                                  const void* anchor)
{
    if (!g_icon_set_icon_anchor_tramp) return;
    LogButtonFrame("Icon::setIconAnchor", icon);
    if (CppStrEq(icon, "button_x")) {
        SsoStr a = MakeSso("button_a");
        g_n_icon_fix++;
        glog("controle: v38.160 icone Icon-anchor button_x->button_a confirmar-A");
        g_icon_set_icon_anchor_tramp(self, &a, anchor);
        return;
    }
    g_icon_set_icon_anchor_tramp(self, icon, anchor);
}
static void SetIconAnchorWrap(uintptr_t self, const void* icon,
                              const void* anchor)
{
    if (!g_set_icon_anchor_tramp) return;
    LogButtonFrame("Button::setIconOnAnchor", icon);
    if (CppStrEq(icon, "button_x")) {
        SsoStr y = MakeFrameStr("button_y");
        unsigned alen = 0; const char* ad = CppStrData(anchor, &alen);
        g_n_icon_fix++;
        glog("controle: v38.160 icone layout button_x->button_y anchor=%.*s upgrades-Y",
             (int)(alen > 40 ? 40 : alen), ad);
        g_set_icon_anchor_tramp(self, &y, anchor);
        return;
    }
    g_set_icon_anchor_tramp(self, icon, anchor);
}
/* ---- Opcoes sem Privacidade/Termos ---- */
static bool IsPrivacyTermsName(const void* name)
{
    static const char* kNames[] = {
        "policyBtn", "termsOfUseButton", "PolicyButton",
        "PrivacyPolicyButton", "TermsOfUseButton",
        "PolicyCaption", "TermsOfServiceCaption",
        "privacyBtn", "termsBtn"
    };
    for (unsigned i = 0; i < sizeof(kNames) / sizeof(kNames[0]); i++)
        if (CppStrEq(name, kNames[i])) return true;
    return false;
}
static void OptionsItemWrap(uintptr_t self, const void* name,
                            uintptr_t item)
{
    if (g_options_item_tramp) g_options_item_tramp(self, name, item);
    unsigned len = 0; const char* d = CppStrData(name, &len);
    glog("controle: v38.160 opcoes item=%.*s", (int)(len > 48 ? 48 : len), d);
    if (item && IsPrivacyTermsName(name)) {
        if (g_item_set_selectable) g_item_set_selectable(item, false);
        if (g_item_set_visible) g_item_set_visible(item, false);
        g_n_privacy_hide++;
        glog("controle: v38.160 opcoes privacidade-termos removido item=%.*s cursor-intacto",
             (int)(len > 48 ? 48 : len), d);
    }
}

static void ForceButtonIcon(uintptr_t item, const char* frame,
                            const char* porque)
{
    if (!item || !g_set_icon_tramp) return;
    SsoStr f = MakeFrameStr(frame);
    g_set_icon_tramp(item, &f);
    g_n_icon_fix++;
    glog("controle: v38.160 icone-forcado item=0x%lx frame=%s %s zero-X",
         (unsigned long)item, frame, porque);
}
static void EquipItemWrap(uintptr_t self, const void* name, uintptr_t item)
{
    if (g_equip_item_tramp) g_equip_item_tramp(self, name, item);
    unsigned len = 0; const char* d = CppStrData(name, &len);
    glog("controle: v38.160 equip-item=%.*s", (int)(len > 48 ? 48 : len), d);
    if (item && CppStrEq(name, "armatureButton_NEW")) {
        /* botao real seta upgrades nave/arma; upgradeBtnNX e layout
         * NX nunca instanciado no Android (log v38.147 sem-captura) */
        g_upgrade_btn = item; g_upgrade_view = self;
        ForceButtonIcon(item, "button_y", "armatureButton_NEW-upgrades-Y");
        glog("controle: v38.160 equip-item=armatureButton_NEW capturado Y-upgrades hangar");
    }
}
static bool NameHas(const void* name, const char* w)
{
    unsigned len = 0; const char* d = CppStrData(name, &len);
    unsigned wl = 0; while (w[wl]) wl++;
    if (!d || wl > len) return false;
    for (unsigned i = 0; i + wl <= len; i++) {
        unsigned j = 0;
        while (j < wl && d[i + j] == w[j]) j++;
        if (j == wl) return true;
    }
    return false;
}
static void CaptureUpgradeBuy(uintptr_t self, const void* name,
                              uintptr_t item, const char* tela)
{
    unsigned len = 0; const char* d = CppStrData(name, &len);
    glog("controle: v38.160 melhoria-%s item=%.*s", tela,
         (int)(len > 48 ? 48 : len), d);
    if (!item) return;
    if (NameHas(name, "buy") || NameHas(name, "Buy") ||
        NameHas(name, "upgradeBtn") || NameHas(name, "UpgradeBtn") ||
        NameHas(name, "confirm") || NameHas(name, "Confirm")) {
        g_upgrade_buy_btn = item; g_upgrade_buy_view = self;
        glog("controle: v38.160 melhoria-%s botao-compra capturado item=%.*s A-confirma-compra",
             tela, (int)(len > 48 ? 48 : len), d);
    }
}
static void ShipUpItemWrap(uintptr_t self, const void* name, uintptr_t item)
{
    if (g_ship_up_item_tramp) g_ship_up_item_tramp(self, name, item);
    CaptureUpgradeBuy(self, name, item, "nave");
}
static void WeaponUpItemWrap(uintptr_t self, const void* name, uintptr_t item)
{
    if (g_weapon_up_item_tramp) g_weapon_up_item_tramp(self, name, item);
    CaptureUpgradeBuy(self, name, item, "arma");
}
static ShowroomCap* ShowroomCapFor(uintptr_t view, bool create)
{
    ShowroomCap* free_slot = 0;
    for (int i = 0; i < 4; i++) {
        if (g_showroom_caps[i].view == view) return &g_showroom_caps[i];
        if (!g_showroom_caps[i].view && !free_slot) free_slot = &g_showroom_caps[i];
    }
    if (!create) return 0;
    ShowroomCap* cap = free_slot ? free_slot : &g_showroom_caps[0];
    *cap = ShowroomCap(); cap->view = view;
    return cap;
}
static void RingItemWrap(uintptr_t self, const void* name, uintptr_t item)
{
    if (g_ring_item_tramp) g_ring_item_tramp(self, name, item);
    if (!item) return;
    if (CppStrEq(name, "openShowroomBtn")) {
        g_showroom_btn = item; g_showroom_view = self;
        ShowroomCap* cap = ShowroomCapFor(self, true);
        cap->open_btn = item; cap->mediator = *(uintptr_t*)(self + 0x70);
        cap->failed = false;
        ForceButtonIcon(item, "button_a", "openShowroomBtn-cursor-A");
    } else if (CppStrEq(name, "closeShowroomBtn")) {
        ShowroomCap* cap = ShowroomCapFor(self, true);
        cap->close_btn = item; cap->mediator = *(uintptr_t*)(self + 0x70);
        cap->failed = false;
        ForceButtonIcon(item, "button_b", "closeShowroomBtn-voltar-B");
        glog("controle: v38.160 showroom closeShowroomBtn capturado-por-view estado-mediator=%d A-B-so-com-showroom-aberto-estado10",
             cap->mediator ? *(int*)(cap->mediator + 0xc) : -99);
    }
}
static void CaptureDeviceButton(uintptr_t self)
{
    for (int i = 0; i < g_device_btn_n; i++)
        if (g_device_btn[i] == self) return;
    if (g_device_btn_n >= 8) return;
    g_device_btn[g_device_btn_n++] = self;
    glog("controle: v38.160 dispositivo-capturado n=%d slot=%d cooldown=%d byte104=%d",
         g_device_btn_n, *(int*)(self + 0x13c),
         *(const uint8_t*)(self + 0x144), *(const uint8_t*)(self + 0x104));
}
static void UseAvailableDevice() /* Y: proximo disponivel round-robin */
{
    int keys[3] = {0, 0, 0}; bool avail[3] = {}; int captured = 0;
    bool base0 = false;
    for (int i = 0; i < g_device_btn_n; i++) {
        const uintptr_t b = g_device_btn[i];
        if (!b || *(uintptr_t*)b != g_device_button_vptr) continue;
        if (*(int*)(b + 0x13c) == 0) base0 = true;
    }
    for (int i = 0; i < g_device_btn_n; i++) {
        const uintptr_t b = g_device_btn[i];
        if (!b || *(uintptr_t*)b != g_device_button_vptr) continue;
        const int slot = *(int*)(b + 0x13c);
        const int key = base0 ? slot + 1 : slot;
        if (key < 1 || key > 3) continue;
        captured++;
        keys[key - 1] = key;
        avail[key - 1] = *(const uint8_t*)(b + 0x144) == 0;
        glog("controle: v38.160 Y-disponivel? slot=%d tecla=%d cooldown=%d byte104=%d",
             slot, key, *(const uint8_t*)(b + 0x144),
             *(const uint8_t*)(b + 0x104));
    }
    if (!captured) { /* sem captura: ciclo declarado 1-2-3 */
        const int key = g_y_last_key % 3 + 1;
        g_y_last_key = key;
        Pulse((uint32_t)('0' + key));
        glog("controle: v38.160 Y-dispositivo tecla=%d ciclo-sem-captura-declarado", key);
        return;
    }
    for (int step = 1; step <= 3; step++) {
        const int key = (g_y_last_key + step - 1) % 3 + 1;
        if (keys[key - 1] && avail[key - 1]) {
            g_y_last_key = key;
            Pulse((uint32_t)('0' + key));
            glog("controle: v38.160 Y-dispositivo-disponivel tecla=%d round-robin-salta-cooldown", key);
            return;
        }
    }
    glog("controle: v38.160 Y-dispositivo nenhum-disponivel todos-cooldown nada-disparado");
}

static void ApplyStick(int s) /* 0=esquerdo dirige, 1=direito boost/roll */
{
    /* v38.159 sensibilidade barra loader: 50 = atual (fator1),
     * 0 = 0.5 (empurrar mais), 100 = 1.5 (reage mais cedo).
     * Inverter Y SO direcao da nave (analogico esquerdo);
     * turbo/freio do direito nunca invertem. */
    const float sens = 0.5f + (float)g_pad_sens / 100.0f;
    const float x = ClampAxis(g_axis[s * 2] * sens);
    float y = ClampAxis(g_axis[s * 2 + 1] * sens);
    if (s == 0 && g_pad_invert_y) y = -y;
    const float mag2 = x * x + y * y;
    if (!g_stick_active[s] && mag2 >= 0.15f * 0.15f)
        g_stick_active[s] = true;               /* deadzone radial 0.15 */
    else if (g_stick_active[s] && mag2 < 0.10f * 0.10f)
        g_stick_active[s] = false;              /* histerese sai <0.10 */
    int mask = 0;
    if (g_stick_active[s]) {
        if (s == 0) { /* 8 vias: componente > mag*sin(22.5) */
            const float mag = __builtin_sqrtf(mag2);
            const float thr = mag * 0.382683f;
            if (x < -thr) mask |= 1;            /* A esquerda */
            if (x > thr) mask |= 2;             /* D direita */
            if (y > thr) mask |= 4;             /* W cima eixo-Y-normal */
            if (y < -thr) mask |= 8;            /* S baixo eixo-Y-normal */
        } else { /* eixo dominante: boost/freio OU barrel roll */
            const float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
            if (ay >= ax) mask |= (y < 0 ? 1 : 2);   /* F boost / R freio RESTAURADO pre-v38.146: Y-normal e so cursor+direcao nave, nunca turbo/freio (v38.146/147 trocaram junto sem pedido) */
            else mask |= (x < 0 ? 4 : 8);            /* Q / E roll */
        }
    }
    if (s == 0) {
        SetHeld(K_A, mask & 1); SetHeld(K_D, mask & 2);
        SetHeld(K_W, mask & 4); SetHeld(K_S, mask & 8);
    } else {
        SetHeld(K_F, mask & 1); SetHeld(K_R, mask & 2);
        SetHeld(K_Q, mask & 4); SetHeld(K_E, mask & 8);
    }
    if (mask != g_stick_mask[s]) {
        g_stick_mask[s] = mask;
        glog("controle: v38.160 analogico-%s mascara=%d x=%.2f y=%.2f deadzone0.15-histerese sensibilidade=%d inverter-y-gameplay=%d",
             s ? "direito" : "esquerdo", mask, x, y, g_pad_sens,
             g_pad_invert_y);
    }
}

static void ReapplyHeld() /* retomar da pausa ainda premido */
{
    ApplyStick(0);
    ApplyStick(1);
    for (int t = 0; t < 2; t++)
        g_trig_out[t] = g_trig_btn[t] || g_trig_axis[t];
    UpdateFire(0);
    UpdateFire(1);
    for (int id = 50; id <= 52; id++) {
        bool mapped = false;
        for (int a = 0; a < 5; a++) if (g_pad_map[a] == id) mapped = true;
        if (!mapped) SetHeld(K_1 + (id - 50), g_btn_state[id]);
    }
}

static void Capture(uintptr_t mapper, const PadInfo* info, uint64_t now)
{
    g_mapper = mapper;
    g_pad_info = *info;
    g_pad_info_ok = true;
    g_last_pad_us = now;
}


static const uint32_t kMenuInputBtn[17] =
    {11, 10, 14, 15, 12, 13, 6, 7, 9, 8, 4, 2, 5, 3, 0, 0, 16};
static bool MenuDirectKey(uint32_t key, uint32_t down)
{
    if (!g_facade_instance || !g_handle_menu) return false;
    if (key < 44 || key > 60) return false;
    const uint32_t mi = kMenuInputBtn[key - 44];
    if (!mi) return false;
    const uintptr_t facade = g_facade_instance();
    if (!facade) return false;
    const int handled = g_handle_menu(facade, &mi, down);
    g_n_menu_direct++;
    if (handled) g_n_menu_handled++;
    glog("controle: v38.160 menu-direto botao=%u menuinput=%u down=%u caminho=%s facade-handleMenuInputEvent sem-duplicar",
         key, mi, down, handled ? "facade-tratou" : "facade-sem-alvo-fallback");
    return true;
}
static bool MenuDirectAxis(uint32_t axis, float value)
{
    static const uint32_t kFloatAxis[6] = {17, 18, 0, 0, 5, 3};
    if (!g_facade_instance || !g_handle_float || axis > 5) return false;
    const uint32_t mi = kFloatAxis[axis];
    if (!mi) return false; /* RX/RY nao-float no original */
    const uintptr_t facade = g_facade_instance();
    if (!facade) return false;
    /* original onAxis: handleFloatMenuInputEvent(mi, valor,
     * ae::getCurrentTime() u64 na pilha) — NowUs equivalente */
    const int handled = g_handle_float(facade, &mi, value, NowUs());
    g_n_menu_direct++;
    if (handled) g_n_menu_handled++;
    return true;
}
static bool SkipCutsceneA(bool down)
{
    if (!down) {
        if (g_a_skip_down) { g_a_skip_down = false; return true; }
        return false;
    }
    if (!g_skip_visible || !g_hud_mediator || !g_skip_cutscene) return false;
    g_a_skip_down = true;
    glog("controle: v38.160 A-pula-cutscene skip-original HUDBaseMediator-skipCutscene botao-skip-visivel sem-pular-sem-A");
    g_skip_cutscene(g_hud_mediator);
    return true;
}
static bool ShowroomMediatorValid(uintptr_t mediator, uintptr_t* toggle_out)
{
    if (!mediator) return false;
    const uintptr_t vptr = *(uintptr_t*)mediator;
    if (!vptr) return false;
    const uintptr_t slot = *(uintptr_t*)(vptr + 0x6c) & ~1u;
    for (int i = 0; i < 3; i++)
        if (slot && slot == g_toggle_showroom_fns[i]) {
            if (toggle_out) *toggle_out = slot | 1u;
            return true;
        }
    return false;
}
/* Showroom ABERTO de verdade: mediator validado + estado10.
 * Botao capturado visivel NAO prova nada (causa v38.154). */
static ShowroomCap* ShowroomOpenCap(const HangarCtx& hc)
{
    for (int i = 0; i < 4; i++) {
        ShowroomCap& cap = g_showroom_caps[i];
        if (!cap.view || cap.failed) continue;
        const uintptr_t mediator = *(uintptr_t*)(cap.view + 0x70);
        if (!mediator || mediator != cap.mediator) {
            if (mediator && ShowroomMediatorValid(mediator, 0))
                cap.mediator = mediator; else continue;
        }
        if (!ShowroomMediatorValid(mediator, 0)) continue;
        if (*(uintptr_t*)(mediator + 0x84) != cap.view) continue;
        if (cap.close_btn && *(uintptr_t*)(cap.view + 0x168) != cap.close_btn)
            continue;
        if (cap.open_btn && *(uintptr_t*)(cap.view + 0x16c) != cap.open_btn)
            continue;
        if (*(int*)(mediator + 0xc) == 10) return &cap;
    }
    if (hc.mode == 1 && hc.ring_child && hc.ring_view &&
        ShowroomMediatorValid(hc.ring_child, 0) &&
        *(int*)(hc.ring_child + 0xc) == 10) {
        ShowroomCap* cap = ShowroomCapFor(hc.ring_view, true);
        if (!cap->failed) {
            cap->mediator = hc.ring_child;
            cap->close_btn = *(uintptr_t*)(hc.ring_view + 0x168);
            cap->open_btn = *(uintptr_t*)(hc.ring_view + 0x16c);
            return cap;
        }
    }
    return 0;
}
static bool ShowroomAB(const HangarCtx& hc, bool is_a, bool down)
{
    bool& latch = is_a ? g_a_showroom_down : g_b_showroom_down;
    if (!down) {
        if (latch) { latch = false; return true; }
        return false;
    }
    ShowroomCap* cap = ShowroomOpenCap(hc);
    if (!cap) return false; /* fechado: A/B livres p/ todo menu */
    latch = true;
    uintptr_t toggle = 0;
    ShowroomMediatorValid(cap->mediator, &toggle);
    const int before = *(int*)(cap->mediator + 0xc);
    const uint16_t optional_false = 1; /* engaged=1 valor=0 */
    if (toggle) ((ToggleShowroomFn)toggle)(cap->mediator, &optional_false);
    int after = *(int*)(cap->mediator + 0xc);
    const char* caminho = "toggleShowroom-original-false";
    if (after == 10) { /* fallback seguro: HUD volta, sem prender */
        if (g_on_showroom_state) g_on_showroom_state(cap->view, false);
        if (g_show_showroom_ui) g_show_showroom_ui(cap->view, false, false, false);
        cap->failed = true;
        after = *(int*)(cap->mediator + 0xc);
        caminho = "fallback-restaura-HUD-captura-marcada-sem-repetir";
    }
    glog("controle: v38.160 showroom %s-%s fecha estado %d->%d caminho=%s HUD-volta A-confirma B-volta nunca-prende",
         is_a ? "A" : "B", is_a ? "confirma" : "volta", before, after, caminho);
    return true;
}
static void BackUniversal(const HangarCtx& hc, bool down)
{
    if (ShowroomAB(hc, false, down)) return;
    if (!down) {
        if (g_b_down_sent) {
            g_b_down_sent = false;
            MenuDirectKey(51, 0);
        } else {
            glog("controle: v38.160 B-volta up sem-down-enviado engolido sem-duplicar");
        }
        return;
    }
    const uint32_t mi = 7; int handled = 0;
    const uintptr_t facade = g_facade_instance ? g_facade_instance() : 0;
    if (facade && g_handle_menu) handled = g_handle_menu(facade, &mi, 1);
    g_n_menu_direct++; if (handled) g_n_menu_handled++;
    g_b_down_sent = true;
    const char* caminho = handled ? "facade-menuinput7" : "sem-alvo-raiz";
    if (!handled && hc.mode == 1 && hc.ring_child && g_ring_back_nx) {
        g_ring_back_nx(hc.ring_child); caminho = "ring-backNX-original";
    } else if (!handled && g_back_btn && g_back_btn != g_back_failed &&
               g_button_click && g_item_is_visible &&
               g_item_is_visible(g_back_btn)) {
        if (g_button_click(g_back_btn)) caminho = "botao-voltar-capturado";
        else { g_back_failed = g_back_btn; g_back_btn = 0;
               caminho = "capturado-falhou-marcado-sem-repetir"; }
    }
    glog("controle: v38.160 B-volta-sempre caminho=%s contexto-nao-prende popup-hangar-menu-mapa-docas-loja-upgrades-pausa",
         caminho);
}
static void OnKey(uintptr_t mapper, const PadInfo* info,
                  uint32_t key, uint32_t down)
{
    if (!info || info->w[2] != 2 || !g_key_tramp) {
        if (g_key_tramp) ((KeyFn)g_key_tramp)(mapper, info, key, down);
        return;
    }
    const uint64_t now = NowUs();
    Capture(mapper, info, now);
    g_n_key++;
    const bool mission = ContextMission(now);
    if (key < 64) { /* dedup estado: flood 46-49 down=0 e repeticoes */
        if (g_btn_state[key] == (down != 0)) { g_n_dedup++; return; }
        g_btn_state[key] = down != 0;
    }
    if (!mission) { /* v38.158 Joelmir: gamepad SO gameplay;
        menus toque normal, sem A/B/Y/Select/seletor/cursor */
        g_n_menu++;
        return; /* engole pad no menu, nenhuma acao */
    }
    switch (key) {
    case 44: /* Start: liberta sinteticas, pausa pelo original */
        ReleaseAll("start-pausa");
        glog("controle: v38.160 Start missao down=%u original-tipo2 pausa-nao-provada", down);
        ((KeyFn)g_key_tramp)(mapper, info, key, down);
        return;
    case 45:
        glog("controle: v38.160 Select missao down=%u sem-funcao so-log", down);
        return;
    case 46: case 47:
        glog("controle: v38.160 D-pad missao botao=%u down=%u sem-funcao dedup-flood", key, down);
        return;
    case 48: { /* D-pad cima = entrar no portal (icone digitalUp) */
        int ok = 0, handled = 0;
        if (down && g_portal_btn && g_button_click &&
            (!g_item_is_visible || g_item_is_visible(g_portal_btn)))
            ok = g_button_click(g_portal_btn);
        if (down && !ok) {
            const uint32_t mi = 12;
            const uintptr_t facade = g_facade_instance ?
                g_facade_instance() : 0;
            if (facade && g_handle_menu) {
                handled = g_handle_menu(facade, &mi, 1);
                g_handle_menu(facade, &mi, 0);
            }
        }
        glog("controle: v38.160 Dpad-cima-portal down=%u clique-original=%d menuinput12-tratado=%d nao-turbo nao-primaria",
             down, ok, handled);
        return; }
    case 49: /* provisorio: D-pad baixo = secundaria so se no LT */
        g_trig_dpad[0] = down != 0;
        if (g_pad_map[1] == 56) UpdateFire(1);
        glog("controle: v38.160 Dpad-baixo-secundaria-provisoria down=%u secundaria-no-LT=%d",
             down, g_pad_map[1] == 56 ? 1 : 0);
        return;
    case 50: case 51: case 52: case 53: case 54: case 55:
    case 58: case 59: /* 5 acoes remapeaveis + A/B/X livres */
        DispatchPhysical((int)key, down != 0);
        return;
    case 56: g_trig_btn[0] = down != 0; ApplyTrigger(0); return;
    case 57: g_trig_btn[1] = down != 0; ApplyTrigger(1); return;
    default:
        glog("controle: v38.160 botao-desconhecido missao botao=%u down=%u engolido fail-closed", key, down);
        return;
    }
}

static void OnAxis(uintptr_t mapper, const PadInfo* info,
                   uint32_t axis, float value)
{
    if (!info || info->w[2] != 2 || axis > 5 || !g_axis_tramp) {
        if (g_axis_tramp) ((AxisFn)g_axis_tramp)(mapper, info, axis, value);
        return;
    }
    const uint64_t now = NowUs();
    Capture(mapper, info, now);
    g_n_axis++;
    g_axis[axis] = value;
    if (!ContextMission(now)) { /* v38.158 menus: eixo pad sem acao */
        g_n_menu++;
        return;
    }
    if (axis <= 3) {
        ApplyStick((int)axis / 2);
    } else { /* gatilho eixo: eixo4=RT primaria, eixo5=LT secundaria (log v38.147) */
        const int t = axis == 4 ? 1 : 0;
        TriggerAxisEvent(t, value, now);
    }
    /* missao: original tipo2 engolido, so a traducao tipo1 conta */
}

static void HudUpdate(uintptr_t self, float dt)
{
    if (g_hud_tramp) ((HudFn)g_hud_tramp)(self, dt);
    const uint64_t now = NowUs();
    const uintptr_t view = *(uintptr_t*)(self + 0x38);
    g_hud_mediator = self;
    {
        const uintptr_t skip_item = view ? *(uintptr_t*)(view + 0x114) : 0;
        const bool vis = skip_item && g_item_is_visible &&
            g_item_is_visible(skip_item);
        if (vis != g_skip_visible)
            glog("controle: v38.160 cutscene botao-skip-visivel=%d A-pula-original B-nao-pula", vis ? 1 : 0);
        g_skip_visible = vis;
    }
    const bool paused = *(const uint8_t*)(self + 0x3c) != 0;
    const bool was_paused = g_hud_paused;
    g_hud_paused = paused;
    if (view && !paused) g_hud_fresh_us = now;
    const bool mission = ContextMission(now);
    if (mission) TriggerAxisTick(now);
    if (was_paused && !paused && mission) ReapplyHeld();
    if (g_pad_info_ok && now - g_last_agg_us >= 10000000ull) {
        g_last_agg_us = now;
        glog("controle: v38.160 resumo10s contexto=%s botoes=%llu eixos=%llu dedup=%llu sinteticas=%llu libertacoes=%llu menu-direto=%llu/%llu cursor-cliques=%llu rt-cursor=%llu y-upgrades=%llu select-opcoes=%llu hangar-nav=%llu icone-fix=%llu icone-hide=%llu privacidade-hide=%llu held=0x%x",
             mission ? "missao" : "menu", g_n_key, g_n_axis, g_n_dedup,
             g_n_synth, g_n_release, g_n_menu_handled, g_n_menu_direct, g_n_cursor_click, g_n_rt_cursor, g_n_select_upgrade, g_n_select_options, g_n_hangar_nav, g_n_icon_fix, g_n_icon_hide, g_n_privacy_hide, g_held);
    }
}

static void FacadeUpdate(uintptr_t self, float dt)
{
    if (g_facade_update_tramp)
        ((FacadeUpdateFn)g_facade_update_tramp)(self, dt);
    (void)dt; /* v38.158: sem cursor/seletor/repeat em menus */
    if (!g_pad_info_ok) return;
    const uint64_t now = NowUs();
    if (ContextMission(now)) return;
    if (g_pad_created) PadSetActive(false);
    if (now - g_last_agg_us >= 10000000ull) {
        g_last_agg_us = now;
        glog("controle: v38.160 resumo10s contexto=menu gamepad-so-gameplay menus-toque botoes=%llu eixos=%llu sem-acao-menu",
             g_n_key, g_n_axis);
    }
}
static void SetDeviceInfoWrap(uintptr_t self, uintptr_t info)
{
    if (g_set_device_info_tramp)
        ((SetDeviceInfoFn)g_set_device_info_tramp)(self, info);
    CaptureDeviceButton(self);
}

} /* namespace controle142 */

static void InstallControleMapeamento()
{
    using namespace controle142;
    const uintptr_t fn_key = resolve_sym2("_ZN11InputMapper15onKeyInputEventERK15InputDeviceInfojb") & ~1u;
    const uintptr_t fn_axis = resolve_sym2("_ZN11InputMapper16onAxisInputEventERK15InputDeviceInfojf") & ~1u;
    const uintptr_t fn_hud = resolve_sym2("_ZN3GUI15HUDBaseMediator6updateEf") & ~1u;
    const uintptr_t fn_facade = resolve_sym2("_ZN3GUI6Facade8instanceEv") & ~1u;
    const uintptr_t fn_handle = resolve_sym2("_ZN3GUI6Facade20handleMenuInputEventERK9MenuInputb") & ~1u;
    const uintptr_t fn_float = resolve_sym2("_ZN3GUI6Facade25handleFloatMenuInputEventERK9MenuInputfy") & ~1u;
    const uintptr_t fn_pad_conn = resolve_sym2("_ZN15InputController14isPadConnectedEv") & ~1u;
    const uintptr_t fn_pad_en = resolve_sym2("_ZN15InputController12isPadEnabledEv") & ~1u;
    const uintptr_t fn_facade_game = resolve_sym2("_ZN3GUI6Facade4gameEv") & ~1u;
    const uintptr_t fn_pad_ctor = resolve_sym2("_ZN10PadPointerC2ER9GameLogic") & ~1u;
    const uintptr_t fn_pad_axis = resolve_sym2("_ZN10PadPointer6onAxisERK15InputDeviceInfojf") & ~1u;
    const uintptr_t fn_pad_active = resolve_sym2("_ZN10PadPointer9setActiveEb") & ~1u;
    const uintptr_t fn_pad_update = resolve_sym2("_ZN10PadPointer6updateEf") & ~1u;
    const uintptr_t fn_pad_click = resolve_sym2("_ZN10PadPointer18simulateMouseClickERK9MenuInputb") & ~1u;
    const uintptr_t fn_open_med = resolve_sym2("_ZN3GUI6Facade12openMediatorENS_11MEDIATOR_IDE") & ~1u;
    const uintptr_t fn_is_hangar = resolve_sym2("_ZNK3GUI6Facade14isInHangarModeEv") & ~1u;
    const uintptr_t fn_btn_click = resolve_sym2("_ZN3GUI6Button17handleClickActionEv") & ~1u;
    const uintptr_t fn_tgl_click = resolve_sym2("_ZN3GUI12ButtonToggle17handleClickActionEv") & ~1u;
    const uintptr_t fn_facade_upd = resolve_sym2("_ZN3GUI6Facade6updateEf") & ~1u;
    const uintptr_t fn_set_dev = resolve_sym2("_ZN3GUI12DeviceButton13setDeviceInfoERNS_10DeviceInfoE") & ~1u;
    const uintptr_t vt_device = resolve_sym2("_ZTVN3GUI12DeviceButtonE");
    const uintptr_t fn_ring_high = resolve_sym2("_ZN3GUI11GUIRingList21getHighlightedSliceIdEv") & ~1u;
    const uintptr_t fn_ring_last = resolve_sym2("_ZN3GUI11GUIRingList21getLastClickedSliceIdEv") & ~1u;
    const uintptr_t fn_select_action = resolve_sym2("_ZN3GUI27EquipmentNavigationMediator12selectActionEv") & ~1u;
    const uintptr_t fn_next_ship = resolve_sym2("_ZN3GUI18ShipSelectMediator22closeAndGotoNextScreenEv") & ~1u;
    const uintptr_t fn_next_weapon = resolve_sym2("_ZN3GUI20WeaponSelectMediator22closeAndGotoNextScreenEv") & ~1u;
    const uintptr_t fn_next_device = resolve_sym2("_ZN3GUI20DeviceSelectMediator22closeAndGotoNextScreenEv") & ~1u;
    const uintptr_t fn_comp_select = resolve_sym2("_ZN3GUI15ShipUpgradeView21handleSelectComponentEf") & ~1u;
    const uintptr_t fn_comp_scroll = resolve_sym2("_ZN3GUI15ShipUpgradeView18scrollByControllerEf") & ~1u;
    const uintptr_t fn_attach = resolve_sym2("_ZN3GUI12BaseMenuItem19attachMenuInputInfoERK9MenuInputPKcb") & ~1u;
    const uintptr_t fn_set_icon = resolve_sym2("_ZN3GUI6Button7setIconERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE") & ~1u;
    const uintptr_t fn_set_icon_anchor = resolve_sym2("_ZN3GUI6Button15setIconOnAnchorERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEES9_") & ~1u;
    const uintptr_t fn_options_item = resolve_sym2("_ZN3GUI11OptionsView16handleItemInCodeERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS_12BaseMenuItemE") & ~1u;
    const uintptr_t fn_icon_set = resolve_sym2("_ZN11PlatformGUI20getControllerIconSetEv") & ~1u;
    const uintptr_t fn_icon_set_icon = resolve_sym2("_ZN3GUI4Icon7setIconERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE") & ~1u;
    const uintptr_t fn_icon_set_icon_anchor = resolve_sym2("_ZN3GUI4Icon7setIconERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEES9_") & ~1u;
    const uintptr_t fn_equip_item = resolve_sym2("_ZN3GUI23EquipmentNavigationView16handleItemInCodeERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS_12BaseMenuItemE") & ~1u;
    const uintptr_t fn_ring_item = resolve_sym2("_ZN3GUI12BaseRingView16handleItemInCodeERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS_12BaseMenuItemE") & ~1u;
    const uintptr_t fn_ship_up_item = resolve_sym2("_ZN3GUI15ShipUpgradeView16handleItemInCodeERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS_12BaseMenuItemE") & ~1u;
    const uintptr_t fn_weapon_up_item = resolve_sym2("_ZN3GUI17WeaponUpgradeView16handleItemInCodeERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS_12BaseMenuItemE") & ~1u;
    const uintptr_t fn_weapon_scroll = resolve_sym2("_ZN3GUI17WeaponUpgradeView18scrollByControllerEf") & ~1u;
    const uintptr_t fn_item_visible = resolve_sym2("_ZN3GUI12BaseMenuItem10setVisibleEb") & ~1u;
    const uintptr_t fn_item_selectable = resolve_sym2("_ZN3GUI8BaseItem13setSelectableEb") & ~1u;
    const uintptr_t fn_item_is_visible = resolve_sym2("_ZN3GUI8BaseItem9isVisibleEv") & ~1u;
    const uintptr_t fn_pad_visible = resolve_sym2("_ZN10PadPointer17setPointerVisibleEb") & ~1u;
    const uintptr_t fn_touch_hi = resolve_sym2("_ZN3GUI12BaseRingView23setItemTouchHighlightedEj") & ~1u;
    const uintptr_t fn_slice_clicked = resolve_sym2("_ZN3GUI11GUIRingList12sliceClickedEj") & ~1u;
    const uintptr_t fn_item_id = resolve_sym2("_ZN3GUI11GUIRingList9getItemIdEj") & ~1u;
    const uintptr_t fn_slice_empty = resolve_sym2("_ZN3GUI9RingSlice5emptyEv") & ~1u;
    const uintptr_t fn_nav_set_active = resolve_sym2("_ZN3GUI23EquipmentNavigationView17setActiveButtonNXERKNS_12NXNavigation4EnumE") & ~1u;
    const uintptr_t fn_ring_back = resolve_sym2("_ZN3GUI12RingMediator15handleBackBtnNXEv") & ~1u;
    const uintptr_t fn_skip = resolve_sym2("_ZN3GUI15HUDBaseMediator12skipCutsceneEv") & ~1u;
    const uintptr_t fn_toggle_ring = resolve_sym2("_ZN3GUI12RingMediator14toggleShowroomEN5boost8optionalIbEE") & ~1u;
    const uintptr_t fn_toggle_device = resolve_sym2("_ZN3GUI20DeviceSelectMediator14toggleShowroomEN5boost8optionalIbEE") & ~1u;
    const uintptr_t fn_toggle_weapon = resolve_sym2("_ZN3GUI20WeaponSelectMediator14toggleShowroomEN5boost8optionalIbEE") & ~1u;
    const uintptr_t fn_showroom_ui = resolve_sym2("_ZN3GUI12BaseRingView14showShowroomUiEbbb") & ~1u;
    const uintptr_t fn_showroom_state = resolve_sym2("_ZN3GUI12BaseRingView21onShowroomStateChangeEb") & ~1u;
    const uintptr_t fn_ring_rotate = resolve_sym2("_ZN3GUI12BaseRingView23rotateWheelByControllerEf") & ~1u;
    static const uint16_t kAttachHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb09f};
    static const uint16_t kSetIconHead[] = {0xe92d, 0x41f0, 0xaf03, 0xb08e};
    static const uint16_t kSetIconAnchorHead[] = {0xe92d, 0x43f0, 0xaf03, 0xb095};
    static const uint16_t kOptionsItemHead[] = {0xe92d, 0x47f0, 0xaf03, 0xed2d, 0x8b08, 0xb0a0};
    static const uint16_t kIconSetHead[] = {0x4801, 0x4478, 0x4770, 0xbf00};
    static const uint16_t kIconSetIconHead[] = {0xe92d, 0x47f0, 0xaf03, 0xb096};
    static const uint16_t kIconSetIconAnchorHead[] = {0xe92d, 0x43f0, 0xaf03, 0xb09d};
    static const uint16_t kEquipItemHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb0ad};
    static const uint16_t kRingItemHead[] = {0xe92d, 0x43f0, 0xaf03, 0xb091};
    static const uint16_t kShipUpItemHead[] = {0xe92d, 0x41f0, 0xaf03, 0xb08e};
    static const uint16_t kWeaponUpItemHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb091};
    const bool icon_hooks_ok = fn_attach && !(fn_attach & 3) &&
        check_hook(fn_attach, kAttachHead, 4, (uintptr_t)&AttachInfoWrap) == 1 &&
        fn_set_icon && !(fn_set_icon & 3) &&
        check_hook(fn_set_icon, kSetIconHead, 4, (uintptr_t)&SetIconWrap) == 1 &&
        fn_set_icon_anchor && !(fn_set_icon_anchor & 3) &&
        check_hook(fn_set_icon_anchor, kSetIconAnchorHead, 4, (uintptr_t)&SetIconAnchorWrap) == 1 &&
        fn_options_item && !(fn_options_item & 3) &&
        check_hook(fn_options_item, kOptionsItemHead, 6, (uintptr_t)&OptionsItemWrap) == 1 &&
        fn_icon_set && !(fn_icon_set & 3) &&
        check_hook(fn_icon_set, kIconSetHead, 4, (uintptr_t)&ControllerIconSetWrap) == 1 &&
        fn_icon_set_icon && !(fn_icon_set_icon & 3) &&
        check_hook(fn_icon_set_icon, kIconSetIconHead, 4, (uintptr_t)&IconSetIconWrap) == 1 &&
        fn_icon_set_icon_anchor && !(fn_icon_set_icon_anchor & 3) &&
        check_hook(fn_icon_set_icon_anchor, kIconSetIconAnchorHead, 4, (uintptr_t)&IconSetIconAnchorWrap) == 1 &&
        fn_equip_item && !(fn_equip_item & 3) &&
        check_hook(fn_equip_item, kEquipItemHead, 4, (uintptr_t)&EquipItemWrap) == 1 &&
        fn_ring_item && !(fn_ring_item & 3) &&
        check_hook(fn_ring_item, kRingItemHead, 4, (uintptr_t)&RingItemWrap) == 1 &&
        fn_ship_up_item && !(fn_ship_up_item & 3) &&
        check_hook(fn_ship_up_item, kShipUpItemHead, 4, (uintptr_t)&ShipUpItemWrap) == 1 &&
        fn_weapon_up_item && !(fn_weapon_up_item & 3) &&
        check_hook(fn_weapon_up_item, kWeaponUpItemHead, 4, (uintptr_t)&WeaponUpItemWrap) == 1 &&
        fn_item_visible && fn_item_selectable &&
        fn_item_is_visible;
    /* prologos conferidos no binario exacto (sem PC-relativo):
     * onKey push.w{r4-r8,lr}/add r7/mov r6,r0; onAxis vmov s0,r3/
     * vcmpe.f32 s0,#0; hudUpdate push{r4-r7,lr}/add/sub/mov/mov */
    static const uint16_t kKeyHead[] = {0xe92d, 0x41f0, 0xaf03, 0x4606};
    static const uint16_t kAxisHead[] = {0xee00, 0x3a10, 0xeeb5, 0x0ac0};
    static const uint16_t kHudHead[] = {0xb5f0, 0xaf03, 0xb081, 0x4605, 0x460c};
    /* Facade::update push{r4,r5,r7,lr}/add/mov/mov (8B, sem PC-rel);
     * DeviceButton::setDeviceInfo push/add/mov/add.w (10B, sem PC-rel;
     * setCooldownRunning rejeitado: cbz PC-relativo no prologo) */
    static const uint16_t kFacadeUpdHead[] = {0xb5b0, 0xaf02, 0x4605, 0x460c};
    static const uint16_t kSetDevHead[] = {0xb5b0, 0xaf02, 0x4605, 0xf505, 0x708c};
    const bool pad_flags_ok = fn_pad_conn && fn_pad_en &&
        *(volatile uint16_t*)fn_pad_conn == 0x2000 &&
        *(volatile uint16_t*)(fn_pad_conn + 2) == 0x4770 &&
        *(volatile uint16_t*)fn_pad_en == 0x2000 &&
        *(volatile uint16_t*)(fn_pad_en + 2) == 0x4770;
    const bool ok = icon_hooks_ok && pad_flags_ok && fn_facade && fn_handle && fn_float &&
        fn_facade_game && fn_pad_ctor && fn_pad_axis && fn_pad_active &&
        fn_pad_update && fn_pad_click && fn_open_med && fn_is_hangar && fn_btn_click && fn_tgl_click && vt_device &&
        fn_facade_upd && !(fn_facade_upd & 3) &&
        check_hook(fn_facade_upd, kFacadeUpdHead, 4, (uintptr_t)&FacadeUpdate) == 1 &&
        fn_set_dev && (fn_set_dev & 3) == 2 &&
        check_hook_10(fn_set_dev, kSetDevHead, 5, (uintptr_t)&SetDeviceInfoWrap) == 1 &&
        fn_key && !(fn_key & 3) &&
        check_hook(fn_key, kKeyHead, 4, (uintptr_t)&OnKey) == 1 &&
        fn_axis && !(fn_axis & 3) &&
        check_hook(fn_axis, kAxisHead, 4, (uintptr_t)&OnAxis) == 1 &&
        fn_hud && (fn_hud & 3) == 2 &&
        check_hook_10(fn_hud, kHudHead, 5, (uintptr_t)&HudUpdate) == 1;
    if (!ok) { /* tudo-ou-nada: sem contexto HUD nao traduz */
        g_hooks_expected += 18;
        hook_failed("controle::onKeyInputEvent/onAxisInputEvent/HUDBaseMediator-update/pad-flags/facade");
        glog("controle: v38.160 menus-gatilhos DESLIGADO fail-closed prologo/simbolo/pad-flags inesperado jogo-igual-v38.141-sem-mapeamento hooks123");
        return;
    }
    g_key_tramp = make_trampoline(fn_key, 8);
    g_axis_tramp = make_trampoline(fn_axis, 8);
    g_hud_tramp = make_trampoline(fn_hud, 10);
    g_facade_update_tramp = make_trampoline(fn_facade_upd, 8);
    g_set_device_info_tramp = make_trampoline(fn_set_dev, 10);
    g_attach_tramp = (AttachInfoFn)make_trampoline(fn_attach, 8);
    g_set_icon_tramp = (SetIconFn)make_trampoline(fn_set_icon, 8);
    g_set_icon_anchor_tramp = (SetIconAnchorFn)make_trampoline(fn_set_icon_anchor, 8);
    g_options_item_tramp = (OptionsItemFn)make_trampoline(fn_options_item, 12);
    g_icon_set_icon_tramp = (SetIconFn)make_trampoline(fn_icon_set_icon, 8);
    g_icon_set_icon_anchor_tramp = (SetIconAnchorFn)make_trampoline(fn_icon_set_icon_anchor, 8);
    g_equip_item_tramp = (OptionsItemFn)make_trampoline(fn_equip_item, 8);
    g_ring_item_tramp = (OptionsItemFn)make_trampoline(fn_ring_item, 8);
    g_ship_up_item_tramp = (OptionsItemFn)make_trampoline(fn_ship_up_item, 8);
    g_weapon_up_item_tramp = (OptionsItemFn)make_trampoline(fn_weapon_up_item, 8);
    if (!g_key_tramp || !g_axis_tramp || !g_hud_tramp ||
        !g_facade_update_tramp || !g_set_device_info_tramp ||
        !g_attach_tramp || !g_set_icon_tramp ||
        !g_set_icon_anchor_tramp || !g_options_item_tramp ||
        !g_icon_set_icon_tramp || !g_icon_set_icon_anchor_tramp ||
        !g_equip_item_tramp || !g_ring_item_tramp ||
        !g_ship_up_item_tramp || !g_weapon_up_item_tramp) {
        g_hooks_expected += 18;
        hook_failed("controle::trampolins");
        g_key_tramp = g_axis_tramp = g_hud_tramp = 0;
        g_facade_update_tramp = g_set_device_info_tramp = 0;
        g_attach_tramp = 0; g_set_icon_tramp = 0;
        g_set_icon_anchor_tramp = 0; g_options_item_tramp = 0;
        g_icon_set_icon_tramp = 0; g_icon_set_icon_anchor_tramp = 0;
        g_equip_item_tramp = 0; g_ring_item_tramp = 0;
        g_ship_up_item_tramp = 0; g_weapon_up_item_tramp = 0;
        glog("controle: v38.160 menus-gatilhos DESLIGADO fail-closed trampolim falhou jogo-igual-v38.141-sem-mapeamento hooks123");
        return;
    }
    install_hook_stub(fn_key, (uintptr_t)&OnKey, "controle::InputMapper::onKeyInputEvent");
    install_hook_stub(fn_axis, (uintptr_t)&OnAxis, "controle::InputMapper::onAxisInputEvent");
    install_hook_stub_10(fn_hud, (uintptr_t)&HudUpdate, "controle::GUI::HUDBaseMediator::update");
    install_hook_stub(fn_facade_upd, (uintptr_t)&FacadeUpdate, "controle::GUI::Facade::update-cursor");
    install_hook_stub_10(fn_set_dev, (uintptr_t)&SetDeviceInfoWrap, "controle::GUI::DeviceButton::setDeviceInfo");
    install_hook_stub(fn_attach, (uintptr_t)&AttachInfoWrap, "controle::GUI::BaseMenuItem::attachMenuInputInfo-icones");
    install_hook_stub(fn_set_icon, (uintptr_t)&SetIconWrap, "controle::GUI::Button::setIcon-icones");
    install_hook_stub(fn_set_icon_anchor, (uintptr_t)&SetIconAnchorWrap, "controle::GUI::Button::setIconOnAnchor-icones");
    install_hook_stub(fn_icon_set, (uintptr_t)&ControllerIconSetWrap, "controle::PlatformGUI::getControllerIconSet-iconesNX");
    install_hook_stub(fn_icon_set_icon, (uintptr_t)&IconSetIconWrap, "controle::GUI::Icon::setIcon-icones");
    install_hook_stub(fn_icon_set_icon_anchor, (uintptr_t)&IconSetIconAnchorWrap, "controle::GUI::Icon::setIconAnchor-icones");
    install_hook_stub(fn_equip_item, (uintptr_t)&EquipItemWrap, "controle::GUI::EquipmentNavigationView::handleItemInCode-upgradeY");
    install_hook_stub(fn_ring_item, (uintptr_t)&RingItemWrap, "controle::GUI::BaseRingView::handleItemInCode-showroomRT");
    install_hook_stub(fn_ship_up_item, (uintptr_t)&ShipUpItemWrap, "controle::GUI::ShipUpgradeView::handleItemInCode-compra-A");
    install_hook_stub(fn_weapon_up_item, (uintptr_t)&WeaponUpItemWrap, "controle::GUI::WeaponUpgradeView::handleItemInCode-compra-A");
    {   /* hook12: prologo push.w/add/vpush/sub completo, sem partir vpush */
        uint16_t patch[6] = {0xF8DF, 0xF004, 0xBF00, 0xBF00, 0, 0};
        *(uint32_t*)(patch + 4) = (uint32_t)((uintptr_t)&OptionsItemWrap | 1u);
        patch_write(fn_options_item, patch, 12);
        g_hooks_expected++; g_hooks_installed++;
        glog("controle: v38.160 OptionsView::handleItemInCode hook12 instalado privacidade-termos-fora");
    }
    g_facade_instance = (FacadeInstanceFn)(fn_facade | 1u);
    g_handle_menu = (HandleMenuFn)(fn_handle | 1u);
    g_handle_float = (HandleFloatFn)(fn_float | 1u);
    g_facade_game = (FacadeGameFn)(fn_facade_game | 1u);
    g_pad_ctor = (PadCtorFn)(fn_pad_ctor | 1u);
    g_pad_axis = (PadAxisFn)(fn_pad_axis | 1u);
    g_pad_set_active = (PadBoolFn)(fn_pad_active | 1u);
    g_pad_update = (PadUpdateFn)(fn_pad_update | 1u);
    g_pad_click = (PadClickFn)(fn_pad_click | 1u);
    g_open_mediator = (OpenMediatorFn)(fn_open_med | 1u);
    g_is_hangar = (IsHangarFn)(fn_is_hangar | 1u);
    g_button_click = (ClickActionFn)(fn_btn_click | 1u);
    g_toggle_click = (ClickActionFn)(fn_tgl_click | 1u);
    g_device_button_vptr = vt_device + 8;
    if (fn_touch_hi && fn_slice_clicked && fn_item_id && fn_slice_empty && fn_ring_high) {
        g_ring_touch_hi = (RingTouchHiFn)(fn_touch_hi | 1u);
        g_ring_slice_clicked = (RingSliceClickedFn)(fn_slice_clicked | 1u);
        g_ring_item_id = (RingItemIdFn)(fn_item_id | 1u);
        g_slice_empty = (SliceEmptyFn)(fn_slice_empty | 1u);
        g_nav_set_active = fn_nav_set_active ? (NavSetActiveFn)(fn_nav_set_active | 1u) : 0;
        g_ring_back_nx = fn_ring_back ? (SelectActionFn)(fn_ring_back | 1u) : 0;
        g_skip_cutscene = fn_skip ? (SelectActionFn)(fn_skip | 1u) : 0;
        g_ring_highlighted = (RingIdFn)(fn_ring_high | 1u);
        g_ring_last_clicked = fn_ring_last ? (RingIdFn)(fn_ring_last | 1u) : 0;
        g_select_action = fn_select_action ? (SelectActionFn)(fn_select_action | 1u) : 0;
        g_next_ship = fn_next_ship ? (SelectActionFn)(fn_next_ship | 1u) : 0;
        g_next_weapon = fn_next_weapon ? (SelectActionFn)(fn_next_weapon | 1u) : 0;
        g_next_device = fn_next_device ? (SelectActionFn)(fn_next_device | 1u) : 0;
        g_ship_comp_select = fn_comp_select ? (UpgradeSelFn)(fn_comp_select | 1u) : 0;
        g_ship_comp_scroll = fn_comp_scroll ? (UpgradeSelFn)(fn_comp_scroll | 1u) : 0;
        g_weapon_comp_scroll = fn_weapon_scroll ? (UpgradeSelFn)(fn_weapon_scroll | 1u) : 0;
        g_ring_rotate = fn_ring_rotate ? (RingRotateFn)(fn_ring_rotate | 1u) : 0;
    }
    g_toggle_showroom_fns[0] = fn_toggle_ring;
    g_toggle_showroom_fns[1] = fn_toggle_device;
    g_toggle_showroom_fns[2] = fn_toggle_weapon;
    g_show_showroom_ui = fn_showroom_ui ? (ShowroomUiFn)(fn_showroom_ui | 1u) : 0;
    g_on_showroom_state = fn_showroom_state ? (ShowroomStateFn)(fn_showroom_state | 1u) : 0;
    g_item_set_visible = (SetVisibleFn)(fn_item_visible | 1u);
    g_item_set_selectable = (SetVisibleFn)(fn_item_selectable | 1u);
    g_item_is_visible = (ItemIntFn)(fn_item_is_visible | 1u);
    g_pad_set_visible = fn_pad_visible ?
        (PadBoolFn)(fn_pad_visible | 1u) : 0;
    {   /* isPadConnected/isPadEnabled: movs r0,#0 -> movs r0,#1 */
        const uint16_t one = 0x2001;
        patch_write(fn_pad_conn, &one, 2);
        patch_write(fn_pad_en, &one, 2);
        g_hooks_expected += 2; g_hooks_installed += 2;
        glog("controle: v38.160 pad-flags isPadConnected/isPadEnabled return-true patch2bytes fail-closed icones-e-volta-B");
    }
    glog("controle: v38.160 gamepad-so-gameplay instalado hooks142 menus-toque sem-acao-controle-menu hangar-loader-mapa-docas-loja-pausa-cutscene sem-A-B-Y-Select-seletor-cursor gameplay-congelada RT-so-primaria LT-so-secundaria turbo-freio Dpad-cima-portal Y-dispositivo RB-arma LB-camera Start-pausa zero-X fail-closed onKey=0x%lx onAxis=0x%lx hudUpdate=0x%lx",
         (unsigned long)(fn_key - g_gofm_base),
         (unsigned long)(fn_axis - g_gofm_base),
         (unsigned long)(fn_hud - g_gofm_base));
    glog("controle: v38.160 mapeamento-loader ativo primaria=%s secundaria=%s dispositivo=%s troca-arma=%s camera=%s inverter-y-gameplay=%d sensibilidade=%d so-5-acoes menus-jogo-sem-controle",
         PadBtnName(g_pad_map[0]), PadBtnName(g_pad_map[1]),
         PadBtnName(g_pad_map[2]), PadBtnName(g_pad_map[3]),
         PadBtnName(g_pad_map[4]), g_pad_invert_y, g_pad_sens);
}
