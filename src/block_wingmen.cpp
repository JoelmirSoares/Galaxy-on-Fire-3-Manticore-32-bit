/* v38.37-opengl-wingmen-aleatorios: plantel de 10 wingmen
 * aleatorios, Saya/Kyrrk removidas (decisao Joelmir 2026-12-14).
 * Base v38.36 (stance0 agressivas, faccao Player, mapping Arming,
 * perigo 1/2/3, killRatio, falas radio). Comportamento padrao
 * wingman igual; so identidade muda: 10 pilotos fabricados
 * declarados (nomes inventados, ids wm0..wm9), cada um com nave
 * aleatoria do pool277 + loadout Arming da nave (sem armas
 * _Premium Saya/Kyrrk). Dois seleccionados; CHANGE (atualizar)
 * troca o slot por piloto nao seleccionado + nave nova, 100
 * creditos display=debito, saldo insuficiente recusa sem trocar.
 * Persistencia bridge_wingmen_<player>.txt formato v2 (plantel
 * 10 naves + par seleccionado); estado v38.30 saya/kyrrk migra:
 * naves antigas ficam nos pilotos 0/1, restantes 8 geradas,
 * ids saya/kyrrk no save ficam orfaos seguros (campos35/36
 * reescritos wmX/wmY, WDR::get nulo p/ orfao). Retrato/nome HUD:
 * nome do piloto no modelo; retrato resolvido no Flash via
 * wingmanA/B generico (sem retrato proprio provado, declarado).
 * Forcing abertura/spawn tipos 0/1/2/5 fail-closed como v38.21.
 * v38.39: pw1/pw2/sw do pool sao GUIDs das armas (antes nomes:
 * Hash(nome)=CRC32 nao existe no pdb -> clones vazios sem
 * Shooting/Salvo, behaviors vazios, sel=0; wave1_26 sessao16658).
 * Nomes ficam em pw1n/pw2n/swn, so para log. Correccao v38.38
 * dirty+resetLate mantida (inofensiva, diff minimo).
 * v38.47 missoes restritas (decisao Joelmir 2026-12-14,
 * REGRAS-MISSOES.md): as 8 freelance FM01/02/04/05/08/09/10/11
 * tem regra da missao "sem armas secundarias nem wingmen"
 * (Obj3, igual nas 3 dificuldades). Sinal runtime provado:
 * tipo interno 2 (freelance) + MissionData+0x594
 * allowSecondaryWeapon=0. Censo data.pdb (audit116 e
 * data-v38.36 identicos): freelance proto3 66 templates,
 * allowSec=0 em 55 = exactamente os templates nao-Premium
 * das 8 FM restritas; variantes _Premium allowSec ausente
 * (=1) ou 1 e sem Obj3 no briefing, wingmen normais.
 * spawnWingmen esta 0 em 523/523 (premium achatou), nao
 * distingue. Restrita: nao forcar +0x597 (WingmenList salta
 * nativo), g_armed=0, spawn nao forca req+0x34 e repoe 0.
 * Secundaria do jogador: nativo remove slot2
 * (allowSec=0), nao tocamos. Outras missoes inalteradas.
 * v38.50 restritas maioria acerta (decisao Joelmir
 * 2026-12-15, quantidade igual): este bloco liga/desliga
 * wingmen_miss::SetRestritaAtiva -- ligado so tryOpen
 * restrita + confirmado spawn req allowSec=0; desligado
 * ShipNext/Prev, tryOpen nao-restrito, spawn nao-restrito
 * e mission finish. Contrato nunca liga.
 * v38.55 wingmen na Conquista (decisao Joelmir
 * 2026-12-15, "Adicione wingmans na missao conquista"):
 * excepcao SO FM08_Breakout, as outras 7 restritas
 * continuam solo. Identidade provada: MissionData+0x8 =
 * uid do MissionEntitySet (fillMissionSetData 0x100c858
 * grava uid em +0x8 na mesma chamada que copia
 * +0x594/+0x597; ctor zera +0x8). Censo data-v38.36.pdb
 * sets tipo54550314: FM08_Breakout allowSec=0 em 6 sets
 * (uids kConquistaSets); _Premium allowSec ausente ja
 * tinha wingmen. Uid fora da lista = restrita solo
 * fail-closed (sem regressao se semantica falhar, log
 * setUid diagnostica). Conquista com wingmen: estado
 * restrito DESLIGADO (sem defesa4/pausa metade/miss
 * limpo solo), IA equilibrada LIGADA tipo2 (caca,
 * escolta dividida, sem pausa, distribuicao 3 jogador
 * resto wingmen defesa6, erro jogador 1/6), secundaria
 * do jogador continua removida pelo nativo allowSec=0,
 * alvo foge/contador 3 script intactos. Wingmen nao
 * alvejam amigo/comboio: faccao Player=2, stance0 com
 * blacklist intacta (SetWingmenTargetBlacklist do
 * script, bombas comboio so jogador), IA so converte
 * hostil faccao3/4 e FlyTo/bomba nao converte.
 * v38.114 diversidade (decisao Joelmir 2026-12-19, tudo na
 * mesma build): sorteio primeiro a FORMA, chance igual entre
 * as 30 formas visuais (3.3% cada), depois tier igual dentro
 * da forma, Gold fixo 1/8 quando a forma tem Gold, premium/
 * evento fora do sorteio. Plantel10 sem repetir forma, par
 * nunca mesma forma, CHANGE sorteia entre as 21 formas livres
 * (100 creditos igual). Migracao: pilotos/par preservados,
 * so forma repetida (ou premium/evento, mesma forma) sorteia
 * de novo; estado novo v3 em arquivo novo, v2 preservado p/
 * rollback. Loadouts 10->24 recombinando as 16 primarias ja
 * provadas, secundaria continua Rocket 1, teto dano 25%
 * cada intacto (escala mede salva inteira). */
namespace block_wingmen {

typedef uintptr_t (*ParentFn)(uintptr_t self);
typedef uintptr_t (*GetDirectorFn)(uintptr_t self);
typedef uintptr_t (*GetRequestFn)(uintptr_t director);
typedef void (*C1Fn)(uintptr_t self);
typedef void (*CopyFn)(uintptr_t self, uintptr_t other);
typedef uintptr_t (*NewFn)(uintptr_t self);
typedef void (*StrInitFn)(uintptr_t s, const char *v, size_t n);
typedef void (*RpfAddFn)(uintptr_t rpf, uintptr_t msg);
typedef void (*WdrFn)(uintptr_t registry, uintptr_t wingman);
typedef void (*SelFn)(uintptr_t pdm, uintptr_t wingman);
typedef int (*ParseFn)(uintptr_t self, const void *data, int n);
typedef void (*MergeFn)(uintptr_t self, uintptr_t other);
typedef void (*WdrGetFn)(uint32_t *out, uintptr_t registry, uintptr_t id_str);
typedef void (*ReleaseFn)(uintptr_t ctrl);
typedef uintptr_t (*StrAssignFn)(uintptr_t s, uintptr_t other);

static ParentFn g_parent = 0;
static GetDirectorFn g_director = 0;
static GetRequestFn g_request = 0;
static C1Fn g_wingman_c1 = 0, g_wingman_d2 = 0, g_ship_c1 = 0, g_player_c1 = 0;
static CopyFn g_ship_copy = 0;
static NewFn g_weapon_new = 0;
static StrInitFn g_str_init = 0;
static RpfAddFn g_rpf_add = 0;
static WdrFn g_wdr_update = 0;
static SelFn g_sel1 = 0, g_sel2 = 0;
static ParseFn g_parse = 0;
static MergeFn g_player_merge = 0;
static WdrGetFn g_wdr_get = 0;
static ReleaseFn g_release = 0;
static StrAssignFn g_str_assign = 0;
static uintptr_t g_setplayer_tramp = 0;
static uintptr_t g_ldm_set_player = 0;
static uintptr_t g_write_file = 0;
static uintptr_t g_emit_error = 0;
static uintptr_t g_error_ctor = 0;
static uintptr_t g_error_dtor = 0;
static uintptr_t g_load_wingman = 0;
static uintptr_t g_play_anim1 = 0;
static uintptr_t g_play_anim2 = 0;
static uintptr_t g_ldm_vtable = 0;
static int g_wm_busy = 0;
static int g_wm_costs_ok = 0;
static uintptr_t g_pdm = 0;
static uintptr_t g_tmp_player = 0;
static int g_injected = 0;
static int g_failed = 0;
static int g_in_inject = 0;
static int g_skip_logged = -1;
static int g_armed = 0;
static int g_armed_type = -1;
static uintptr_t g_armed_mission = 0;
static int g_conquista = 0; /* v38.55 FM08 wingmen */
/* v38.55 sets FM08_Breakout allowSec=0 (censo
 * data-v38.36.pdb, 6/523 sets; _Premium fora). */
static const uint32_t kConquistaSets[6] = {
    325650020u, 335217595u, 390684379u,
    433032604u, 3078666571u, 3087107171u,
};
static int WmIsConquistaSet(uint32_t set_uid)
{
    for (int i = 0; i < 6; i++)
        if (set_uid == kConquistaSets[i]) return 1;
    return 0;
}

/* Plantel v38.37: 10 pilotos fabricados declarados. */
struct WmPilot { const char *id; const char *name; int male; };
static const WmPilot kWmPilots[10] = {
    {"wm0", "Rhea Voss", 0}, {"wm1", "Dario Kett", 1},
    {"wm2", "Mira Solen", 0}, {"wm3", "Joren Tal", 1},
    {"wm4", "Sena Irik", 0}, {"wm5", "Oskar Venn", 1},
    {"wm6", "Lina Maro", 0}, {"wm7", "Cato Rill", 1},
    {"wm8", "Nia Ferra", 0}, {"wm9", "Tomas Hald", 1},
};
static const int kWmRosterCount = 10;

#include "wingmen_ships.inc"
/* v38.114 formas visuais do pool277 (censo
 * WINGMEN-DIVERSIDADE-PROPOSTA.md): faixas contiguas por forma. */
static const int kWmShapeRanges[30][2] = {
    {0,8},{8,16},{16,38},{38,48},{48,66},{66,75},{75,83},{83,98},
    {98,119},{119,127},{127,129},{129,137},{137,146},{146,155},
    {155,162},{162,170},{170,178},{178,187},{187,189},{189,197},
    {197,199},{199,206},{206,215},{215,225},{225,234},{234,242},
    {242,250},{250,260},{260,268},{268,277},
};
static const char *kWmShapeNames[30] = {
    "Aegir","ShoterPaah","AtaunoRheep","Argus","Groza","Acheron",
    "GlKaMesh","MarDk","Gorgon","ChuKoth","Retro","Nestaar",
    "Khador","Atlas","ShamashII","Shamash","Albatross","Scorpion",
    "SonaThe","Bloodstar","TiNung","DragonShip","Veteran",
    "SutoeShii","Moornta","Styx","Nereus","ShaanRaGrth","HSoc",
    "NaTakath",
};
static int WmShapeOf(int idx)
{
    for (int f = 0; f < 30; f++)
        if (idx >= kWmShapeRanges[f][0] && idx < kWmShapeRanges[f][1])
            return f;
    return -1;
}
static int WmShipEligible(int idx)
{
    const char *n = kWmShipPool[idx].name;
    return !strstr(n, "_premium") && !strstr(n, "_Event") &&
           !strstr(n, "E2017");
}
static int WmShipGold(int idx)
{
    return WmShipEligible(idx) && strstr(kWmShipPool[idx].name, "Gold") != 0;
}
static int WmShipTier(int idx)
{
    const char *n = kWmShipPool[idx].name;
    for (const char *q = n; (q = strstr(q, "_T")) != 0; q++)
        if (q[2] >= '0' && q[2] <= '9') return q[2] - '0';
    return 0;
}
static std::mt19937 &WmRng()
{
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}
static int WmRandBelow(int n)
{
    return std::uniform_int_distribution<int>(0, n - 1)(WmRng());
}
/* variante dentro da forma: tier igual entre os tiers da
 * forma E Gold 1/8 no total (marginais os dois). Gold so
 * existe em alguns tiers (geralmente T0), por isso a chance
 * condicional de Gold no tier sorteado compensa:
 * P(Gold|tier com Gold) = ntiers/(8*ntiers_gold), teto 1
 * (Groza T0 sempre Gold; Aegir T0 Gold 7/8 das vezes). */
static int WmPickVariant(int shape)
{
    int tiers[8], nt = 0, gold_tiers[8], ngt = 0;
    for (int i = kWmShapeRanges[shape][0]; i < kWmShapeRanges[shape][1]; i++) {
        if (!WmShipEligible(i)) continue;
        const int t = WmShipTier(i);
        int seen = 0;
        for (int j = 0; j < nt; j++) if (tiers[j] == t) seen = 1;
        if (!seen) tiers[nt++] = t;
        if (WmShipGold(i)) {
            seen = 0;
            for (int j = 0; j < ngt; j++) if (gold_tiers[j] == t) seen = 1;
            if (!seen) gold_tiers[ngt++] = t;
        }
    }
    const int tier = tiers[WmRandBelow(nt)];
    int has_gold = 0, has_norm = 0;
    for (int i = kWmShapeRanges[shape][0]; i < kWmShapeRanges[shape][1]; i++) {
        if (!WmShipEligible(i) || WmShipTier(i) != tier) continue;
        if (WmShipGold(i)) has_gold = 1; else has_norm = 1;
    }
    int want_gold = 0;
    if (has_gold && !has_norm) want_gold = 1;
    else if (has_gold && has_norm)
        want_gold = WmRandBelow(8 * ngt) < nt;
    int cand[32], nc = 0;
    for (int i = kWmShapeRanges[shape][0]; i < kWmShapeRanges[shape][1]; i++)
        if (WmShipEligible(i) && WmShipGold(i) == want_gold &&
            WmShipTier(i) == tier)
            cand[nc++] = i;
    return nc ? cand[WmRandBelow(nc)] : -1;
}
static const int kWmChangeCost = 100; /* creditos, Joelmir 2026-12-13 */
static int g_wm_ship_idx[2] = {-1, -1}; /* pool idx dos seleccionados */
static int g_wm_pilot_idx[2] = {0, 1}; /* pilotos seleccionados */
/* v38.45 acessor p/ block_falas (incluido antes): genero/nome
 * do piloto seleccionado do slot; -1/nullptr se invalido. */
int WmPilotMaleForSlot(int slot)
{
    if (slot < 0 || slot > 1) return -1;
    const int idx = g_wm_pilot_idx[slot];
    if (idx < 0 || idx >= kWmRosterCount) return -1;
    return kWmPilots[idx].male ? 1 : 0;
}
const char *WmPilotNameForSlot(int slot)
{
    if (slot < 0 || slot > 1) return nullptr;
    const int idx = g_wm_pilot_idx[slot];
    if (idx < 0 || idx >= kWmRosterCount) return nullptr;
    return kWmPilots[idx].name;
}
static int g_wm_roster_ship[10] = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
static char g_wm_state_player[96] = "";
static int WmPoolFindGuid(const char *guid)
{
    for (int i = 0; i < kWmShipPoolCount; i++)
        if (!strcmp(kWmShipPool[i].guid, guid)) return i;
    return -1;
}
static void WmSyncSelectedShips()
{
    g_wm_ship_idx[0] = g_wm_roster_ship[g_wm_pilot_idx[0]];
    g_wm_ship_idx[1] = g_wm_roster_ship[g_wm_pilot_idx[1]];
}
static int WmRosterValid()
{
    if (g_wm_pilot_idx[0] == g_wm_pilot_idx[1]) return 0;
    for (int i = 0; i < kWmRosterCount; i++) {
        if (g_wm_roster_ship[i] < 0 ||
            g_wm_roster_ship[i] >= kWmShipPoolCount) return 0;
        if (!WmShipEligible(g_wm_roster_ship[i])) return 0;
        for (int j = i + 1; j < kWmRosterCount; j++)
            if (WmShapeOf(g_wm_roster_ship[i]) ==
                WmShapeOf(g_wm_roster_ship[j])) return 0;
    }
    return 1;
}
static int WmPickDistinctShip(const int *used, int nused)
{
    /* v38.114: forma igual entre as livres, depois variante. */
    int free_shapes[30], nf = 0;
    for (int f = 0; f < 30; f++) {
        int clash = 0;
        for (int i = 0; i < nused; i++)
            if (WmShapeOf(used[i]) == f) clash = 1;
        if (!clash) free_shapes[nf++] = f;
    }
    if (!nf) return -1;
    return WmPickVariant(free_shapes[WmRandBelow(nf)]);
}
static void WmGenerateRoster(const int *seed_ships, int nseed)
{
    int used[10], nused = 0;
    for (int i = 0; i < kWmRosterCount; i++) {
        if (i < nseed && seed_ships[i] >= 0) {
            int clash = 0;
            for (int j = 0; j < nused; j++)
                if (WmShapeOf(used[j]) == WmShapeOf(seed_ships[i]))
                    clash = 1;
            if (!clash) {
                /* premium/evento antigo: mesma forma, variante elegivel */
                g_wm_roster_ship[i] = WmShipEligible(seed_ships[i])
                    ? seed_ships[i]
                    : WmPickVariant(WmShapeOf(seed_ships[i]));
                used[nused++] = g_wm_roster_ship[i];
                continue;
            }
        }
        g_wm_roster_ship[i] = WmPickDistinctShip(used, nused);
        used[nused++] = g_wm_roster_ship[i];
    }
}

static int WmStrLen(uintptr_t s)
{
    if (!s) return -1;
    const unsigned char b0 = *(const unsigned char *)s;
    if (!(b0 & 1)) return b0 >> 1;
    const uint32_t n = *(const uint32_t *)(s + 4);
    return n > 4096 ? -2 : (int)n;
}
static void WmStrCopy(uintptr_t s, char *out, size_t outsz)
{
    out[0] = 0;
    const int n = WmStrLen(s);
    if (n <= 0) return;
    const unsigned char b0 = *(const unsigned char *)s;
    const char *data = (b0 & 1) ? *(const char *const *)(s + 8)
                                 : (const char *)(s + 1);
    if (!data) return;
    size_t m = (size_t)n < outsz - 1 ? (size_t)n : outsz - 1;
    for (size_t i = 0; i < m; i++) {
        const unsigned char c = (unsigned char)data[i];
        out[i] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    out[m] = 0;
}
static void WmPlayerId(uintptr_t player, uint32_t off, char *out,
                       size_t outsz, int *len)
{
    const uintptr_t p = player ? *(const uintptr_t *)(player + off) : 0;
    *len = (p && !(p & 3) && p > 0x10000) ? WmStrLen(p) : -1;
    if (*len > 0 && *len <= 64) WmStrCopy(p, out, outsz);
    else out[0] = 0;
}
static int WmStrEq(uintptr_t s, const char *want)
{
    char buf[96];
    if (!s) return 0;
    WmStrCopy(s, buf, sizeof(buf));
    return strcmp(buf, want) == 0;
}
static int WmSelectedIs(uintptr_t pdm, int slot, const char *id)
{
    const uintptr_t w = pdm ? *(const uintptr_t *)(pdm + (slot ? 0x9c : 0x98)) : 0;
    if (!w) return 0;
    return WmStrEq(*(const uintptr_t *)(w + 0x38), id);
}
/* Persistencia das naves trocadas: bridge_wingmen_<player>.txt no
 * userdata (mesmo padrao bridge_events_/bridge_xp15_). */
static std::string WmSaveDir()
{
    struct stat st;
    if (stat("/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files", &st) == 0 &&
        S_ISDIR(st.st_mode))
        return "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files/userdata/";
    return "/storage/emulated/0/GOF3/logs/";
}
static std::string WmStatePath(const char *player_id, int version = 3)
{
    std::string id = (player_id && player_id[0]) ? player_id : "default";
    for (char &ch : id)
        if (!isalnum((unsigned char)ch) && ch != '-') ch = '_';
    /* v38.114: estado novo v3 em arquivo novo; v2 intacto p/
     * rollback ler o plantel antigo como estava. */
    return WmSaveDir() + "bridge_wingmen_" + id +
           (version >= 3 ? "_v3.txt" : ".txt");
}
static void WmPlayerIdStr(uintptr_t pdm, char *out, size_t outsz)
{
    out[0] = 0;
    const uintptr_t player = pdm ? *(const uintptr_t *)(pdm + 0x84) : 0;
    int len = -1;
    if (player) WmPlayerId(player, 0x68, out, outsz, &len);
}
static int WmSaveState(const char *player_id)
{
    const std::string path = WmStatePath(player_id);
    FILE *f = fopen(path.c_str(), "w");
    if (!f) return 1;
    fprintf(f, "v=3\nsel0=%d\nsel1=%d\n",
            g_wm_pilot_idx[0], g_wm_pilot_idx[1]);
    for (int i = 0; i < kWmRosterCount; i++)
        fprintf(f, "pilot%d_guid=%s\npilot%d_ship=%s\n", i,
                kWmShipPool[g_wm_roster_ship[i]].guid, i,
                kWmShipPool[g_wm_roster_ship[i]].name);
    const int bad = fclose(f) != 0;
    return bad;
}
static void WmLoadState(uintptr_t pdm)
{
    char pid[96];
    WmPlayerIdStr(pdm, pid, sizeof(pid));
    if (!strcmp(pid, g_wm_state_player) && WmRosterValid()) return;
    snprintf(g_wm_state_player, sizeof(g_wm_state_player), "%s", pid);
    g_wm_pilot_idx[0] = 0;
    g_wm_pilot_idx[1] = 1;
    for (int i = 0; i < kWmRosterCount; i++) g_wm_roster_ship[i] = -1;
    for (int ver = 3; ver >= 2; ver--) {
        FILE *f = fopen(WmStatePath(pid, ver).c_str(), "r");
        if (!f) continue;
        char line[256], old0[64] = "", old1[64] = "";
        char guids[10][64];
        int version = 0, sel0 = -1, sel1 = -1;
        for (int i = 0; i < kWmRosterCount; i++) guids[i][0] = 0;
        while (fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
                line[--n] = 0;
            if (!strncmp(line, "v=", 2)) version = atoi(line + 2);
            else if (!strncmp(line, "sel0=", 5)) sel0 = atoi(line + 5);
            else if (!strncmp(line, "sel1=", 5)) sel1 = atoi(line + 5);
            else if (!strncmp(line, "saya_guid=", 10))
                snprintf(old0, sizeof(old0), "%s", line + 10);
            else if (!strncmp(line, "kyrrk_guid=", 11))
                snprintf(old1, sizeof(old1), "%s", line + 11);
            else if (!strncmp(line, "pilot", 5) && line[5] >= '0' &&
                     line[5] <= '9' && !strncmp(line + 6, "_guid=", 6))
                snprintf(guids[line[5] - '0'], 64, "%s", line + 12);
        }
        fclose(f);
        if (version == ver && sel0 >= 0 && sel0 < kWmRosterCount &&
            sel1 >= 0 && sel1 < kWmRosterCount && sel0 != sel1) {
            int ships[10], ok = 1;
            for (int i = 0; i < kWmRosterCount; i++) {
                ships[i] = WmPoolFindGuid(guids[i]);
                if (ships[i] < 0) ok = 0;
            }
            if (ok) {
                /* v38.114 migracao: pilotos/par preservados; forma
                 * unica elegivel mantem nave exata; repetida sorteia
                 * forma livre; premium/evento sorteia mesma forma. */
                int used[10], nused = 0, changed = 0;
                for (int i = 0; i < kWmRosterCount; i++) {
                    int clash = 0;
                    for (int j = 0; j < nused; j++)
                        if (WmShapeOf(used[j]) == WmShapeOf(ships[i]))
                            clash = 1;
                    if (!clash && WmShipEligible(ships[i]))
                        g_wm_roster_ship[i] = ships[i];
                    else if (!clash)
                        g_wm_roster_ship[i] =
                            WmPickVariant(WmShapeOf(ships[i]));
                    else
                        g_wm_roster_ship[i] =
                            WmPickDistinctShip(used, nused);
                    if (g_wm_roster_ship[i] != ships[i]) changed++;
                    used[nused++] = g_wm_roster_ship[i];
                }
                if (WmRosterValid()) {
                    g_wm_pilot_idx[0] = sel0;
                    g_wm_pilot_idx[1] = sel1;
                    WmSyncSelectedShips();
                    if (ver == 2 || changed) {
                        const int bad = WmSaveState(pid);
                        glog("wingmen: v38.115 migracao plantel v%d->v3 sel=%s(%s/%s)/%s(%s/%s) naves sorteadas de novo=%d v2 preservado estado=%s",
                             ver, kWmPilots[sel0].name,
                             kWmShipPool[g_wm_ship_idx[0]].name,
                             kWmShapeNames[WmShapeOf(g_wm_ship_idx[0])],
                             kWmPilots[sel1].name,
                             kWmShipPool[g_wm_ship_idx[1]].name,
                             kWmShapeNames[WmShapeOf(g_wm_ship_idx[1])],
                             changed, bad ? "falhou gravar" : "v3 gravado");
                    } else {
                        glog("wingmen: v38.115 plantel10 v3 carregado sel=%s(%s)/%s(%s) formas distintas persistencia relaunch",
                             kWmPilots[sel0].name,
                             kWmShipPool[g_wm_ship_idx[0]].name,
                             kWmPilots[sel1].name,
                             kWmShipPool[g_wm_ship_idx[1]].name);
                    }
                    return;
                }
            }
            glog("wingmen: estado v%d invalido, tenta anterior/regenera (fail-closed)", ver);
        } else if (old0[0] || old1[0]) {
            const int seed[2] = {WmPoolFindGuid(old0), WmPoolFindGuid(old1)};
            WmGenerateRoster(seed, 2);
            WmSyncSelectedShips();
            const int bad = WmSaveState(pid);
            glog("wingmen: migracao saya/kyrrk -> plantel10 v38.115 sel=%s(%s)/%s(%s) estado=%s",
                 kWmPilots[0].name, kWmShipPool[g_wm_ship_idx[0]].name,
                 kWmPilots[1].name, kWmShipPool[g_wm_ship_idx[1]].name,
                 bad ? "falhou gravar" : "v3 gravado");
            return;
        }
    }
    WmGenerateRoster(0, 0);
    WmSyncSelectedShips();
    const int bad = WmSaveState(pid);
    glog("wingmen: v38.115 plantel10 gerado formas30 distintas sel=%s(%s/%s)/%s(%s/%s) estado=%s",
         kWmPilots[0].name, kWmShipPool[g_wm_ship_idx[0]].name,
         kWmShapeNames[WmShapeOf(g_wm_ship_idx[0])],
         kWmPilots[1].name, kWmShipPool[g_wm_ship_idx[1]].name,
         kWmShapeNames[WmShapeOf(g_wm_ship_idx[1])],
         bad ? "falhou gravar (memoria sessao)" : "v3 gravado");
}
static void WmSkipOnce(int code)
{
    if (code == g_skip_logged) return;
    g_skip_logged = code;
    glog("wingmen: skipped (%d) injecao adiada, retry no proximo setPlayer", code);
}

static uintptr_t WmNewString(const char *v)
{
    void *s = malloc(12);
    if (!s) return 0;
    g_str_init((uintptr_t)s, v, strlen(v));
    return (uintptr_t)s;
}
static int WmSetShipStr(uintptr_t ship, uint32_t off, const char *v)
{
    const uintptr_t s = WmNewString(v);
    if (!s) return 1;
    *(uintptr_t *)(ship + off) = s; /* ponteiro antigo vaza 12 B, 1x/sessao */
    return 0;
}
static int WmAddWeapon(uintptr_t wingman, const char *id)
{
    const uintptr_t s = WmNewString(id);
    if (!s) return 1;
    const uintptr_t wp = g_weapon_new(0);
    if (!wp) return 1;
    *(uintptr_t *)(wp + 0x40) = s;
    *(uint32_t *)(wp + 0x08) |= 0x400;
    g_rpf_add(wingman + 0x5c, wp);
    return 0;
}

/* Reescreve campos 35/36 (ids wmX/wmY dos seleccionados) via
 * MergeFrom de fragmento protobuf construido em runtime.
 * setPlayer/CopyFrom apaga-os em cada chamada. */
static int WmRewriteIds(uintptr_t pdm)
{
    const char *id0 = kWmPilots[g_wm_pilot_idx[0]].id;
    const char *id1 = kWmPilots[g_wm_pilot_idx[1]].id;
    unsigned char frag[24];
    int n = 0;
    frag[n++] = 0x9A; frag[n++] = 0x02;
    frag[n++] = (unsigned char)strlen(id0);
    for (const char *c = id0; *c; c++) frag[n++] = (unsigned char)*c;
    frag[n++] = 0xA2; frag[n++] = 0x02;
    frag[n++] = (unsigned char)strlen(id1);
    for (const char *c = id1; *c; c++) frag[n++] = (unsigned char)*c;
    const uintptr_t player = pdm ? *(const uintptr_t *)(pdm + 0x84) : 0;
    if (!player) return 1;
    if (!g_tmp_player) {
        void *tmp = malloc(0x120);
        if (!tmp) return 1;
        g_player_c1((uintptr_t)tmp);
        g_tmp_player = (uintptr_t)tmp;
    }
    if (!g_parse(g_tmp_player, frag, n)) return 1;
    g_player_merge(player, g_tmp_player);
    *(uint32_t *)(player + 0x0c) |= 0xC;
    char got1[48], got2[48];
    int len1 = -1, len2 = -1;
    WmPlayerId(player, 0x104, got1, sizeof(got1), &len1);
    WmPlayerId(player, 0x108, got2, sizeof(got2), &len2);
    return !(len1 == (int)strlen(id0) && len2 == (int)strlen(id1) &&
             !strcmp(got1, id0) && !strcmp(got2, id1));
}

static int WmRegistryUid(uintptr_t registry, uintptr_t wingman,
                         uint32_t *uid, int *valid)
{
    uint32_t pair[4] = {0, 0, 0, 0};
    *uid = 0;
    *valid = -1;
    if (!registry || !wingman || !g_wdr_get) return 0;
    const uintptr_t id_str = *(const uintptr_t *)(wingman + 0x38);
    if (!id_str) return 0;
    g_wdr_get(pair, registry, id_str);
    const uintptr_t wd = pair[0];
    if (!wd) return 0;
    *valid = *(const unsigned char *)(wd + 0x68);
    *uid = *(const uint32_t *)(wd + 0x80);
    if (pair[1] && g_release) g_release(pair[1]);
    return 1;
}

static int WmMakeWingman(int which, uintptr_t pdm, uintptr_t registry,
                         uintptr_t player_ship, int pilot_idx,
                         int pool_idx, int allow_fallback)
{
    const WmShipRow &row = kWmShipPool[pool_idx];
    const WmPilot &pilot = kWmPilots[pilot_idx];
    const char *guid = row.guid;
    /* v38.114 loadouts24: 10 originais v38.46 + 14 recombinacoes
     * das 16 primarias ja provadas (GUIDs do pool), secundaria
     * Rocket 1 igual, nenhuma secundaria nova. Deterministico
     * por piloto+nave; teto dano 25% cada mede salva inteira. */
    struct WmLoadout { const char *pw1; const char *pw2;
                       const char *pw1n; const char *pw2n; };
    static const WmLoadout kWmLoadouts[24] = {
        {"4ba2328c-02ca-47a0-800f-94e46ea22da1","e34b3338-0726-460d-bb55-86498996a3de","PW_MR2_MassDriver_1","PW_CR1_ScatterPlasma_2"},
        {"8f55cfd5-9cf4-4f6f-b42c-efa004a7ae27","aa62b929-9a16-4518-b22f-ac00fb44f87d","PW_CR3_Dismantler_1","PW_MR1_PlasmaBlast_1"},
        {"57118fdf-94ff-4fe1-b436-381c2933ede6","e34b3338-0726-460d-bb55-86498996a3de","PW_MR3_BurstLaser_1","PW_CR1_ScatterPlasma_2"},
        {"732eb161-924e-4a50-83c9-4c78eef2b1d3","ab7539b1-4dd5-446d-a105-77e66dd8f390","PW_CR2_AutoLaser_1","PW_CR2_AutoLaser_2"},
        {"4c38e602-d8d7-4774-83d9-c6b22c1a92c0","e0e9e3ee-3c0a-44df-a730-49d6d1d010c8","PW_CR1_ScatterPlasma_E2017S01","PW_MR2_MassDriver_E2017S01"},
        {"e0e9e3ee-3c0a-44df-a730-49d6d1d010c8","bc72a4d9-85b5-454f-8997-377b2d6bb863","PW_MR2_MassDriver_E2017S01","PW_LR1_BeamLaser_1_event"},
        {"488d96b0-b16c-4009-937a-6ba3452d50f4","833f8f6b-f66c-4d5f-91f8-4416a5b24361","PW_LR2_PlasmaFocus_1","PW_LR2_PlasmaFocus_2"},
        {"1c339e97-ee08-482c-93d9-7aa955f61348","aa62b929-9a16-4518-b22f-ac00fb44f87d","PW_MR3_BurstLaser_2","PW_MR1_PlasmaBlast_1"},
        {"c5b228a8-a318-411b-94cd-0e8f8b7c9ccc","7fa7b395-5297-47a6-9c65-5d0ae0fffa4f","PW_MR2_MassDriver_DL0","PW_LR1_BeamLaser_2"},
        {"a453cc22-80d1-4f7b-b71e-491bd2f973c8","7fa7b395-5297-47a6-9c65-5d0ae0fffa4f","PW_LR1_BeamLaser_1","PW_LR1_BeamLaser_2"},
        {"4ba2328c-02ca-47a0-800f-94e46ea22da1","7fa7b395-5297-47a6-9c65-5d0ae0fffa4f","PW_MR2_MassDriver_1","PW_LR1_BeamLaser_2"},
        {"57118fdf-94ff-4fe1-b436-381c2933ede6","aa62b929-9a16-4518-b22f-ac00fb44f87d","PW_MR3_BurstLaser_1","PW_MR1_PlasmaBlast_1"},
        {"8f55cfd5-9cf4-4f6f-b42c-efa004a7ae27","e34b3338-0726-460d-bb55-86498996a3de","PW_CR3_Dismantler_1","PW_CR1_ScatterPlasma_2"},
        {"732eb161-924e-4a50-83c9-4c78eef2b1d3","aa62b929-9a16-4518-b22f-ac00fb44f87d","PW_CR2_AutoLaser_1","PW_MR1_PlasmaBlast_1"},
        {"488d96b0-b16c-4009-937a-6ba3452d50f4","e34b3338-0726-460d-bb55-86498996a3de","PW_LR2_PlasmaFocus_1","PW_CR1_ScatterPlasma_2"},
        {"c5b228a8-a318-411b-94cd-0e8f8b7c9ccc","833f8f6b-f66c-4d5f-91f8-4416a5b24361","PW_MR2_MassDriver_DL0","PW_LR2_PlasmaFocus_2"},
        {"a453cc22-80d1-4f7b-b71e-491bd2f973c8","e34b3338-0726-460d-bb55-86498996a3de","PW_LR1_BeamLaser_1","PW_CR1_ScatterPlasma_2"},
        {"1c339e97-ee08-482c-93d9-7aa955f61348","7fa7b395-5297-47a6-9c65-5d0ae0fffa4f","PW_MR3_BurstLaser_2","PW_LR1_BeamLaser_2"},
        {"4c38e602-d8d7-4774-83d9-c6b22c1a92c0","bc72a4d9-85b5-454f-8997-377b2d6bb863","PW_CR1_ScatterPlasma_E2017S01","PW_LR1_BeamLaser_1_event"},
        {"e0e9e3ee-3c0a-44df-a730-49d6d1d010c8","aa62b929-9a16-4518-b22f-ac00fb44f87d","PW_MR2_MassDriver_E2017S01","PW_MR1_PlasmaBlast_1"},
        {"ab7539b1-4dd5-446d-a105-77e66dd8f390","4ba2328c-02ca-47a0-800f-94e46ea22da1","PW_CR2_AutoLaser_2","PW_MR2_MassDriver_1"},
        {"8f55cfd5-9cf4-4f6f-b42c-efa004a7ae27","7fa7b395-5297-47a6-9c65-5d0ae0fffa4f","PW_CR3_Dismantler_1","PW_LR1_BeamLaser_2"},
        {"833f8f6b-f66c-4d5f-91f8-4416a5b24361","732eb161-924e-4a50-83c9-4c78eef2b1d3","PW_LR2_PlasmaFocus_2","PW_CR2_AutoLaser_1"},
        {"57118fdf-94ff-4fe1-b436-381c2933ede6","c5b228a8-a318-411b-94cd-0e8f8b7c9ccc","PW_MR3_BurstLaser_1","PW_MR2_MassDriver_DL0"},
    };
    const uint32_t lh = (uint32_t)(pilot_idx + 1) * 2654435761u ^
                        (uint32_t)(pool_idx + 1) * 40503u ^ row.uid;
    const WmLoadout &lrow = kWmLoadouts[lh % 24u];
    /* v38.126 Groza original (Joelmir: wingman Groza Gold
     * projeteis desviados, loadout24=8 MassDriver+Beam da Styx
     * em casco Groza nunca provado): forma Groza (4) usa as
     * armas originais da propria nave do pool (Groza_0/Gold
     * AutoLaser_1/2, Groza_1 BurstLaser_1/ScatterPlasma_2),
     * sem loadout recombinado. Outras 29 formas loadout24
     * intacto; forma/tier/Gold/CHANGE/diversidade intactos. */
    const int groza_original = WmShapeOf(pool_idx) == 4;
    const char *pw1 = groza_original ? row.pw1 : lrow.pw1;
    const char *pw2 = groza_original ? row.pw2 : lrow.pw2;
    const char *pw1n = groza_original ? row.pw1n : lrow.pw1n;
    const char *pw2n = groza_original ? row.pw2n : lrow.pw2n;
    const char *sw = "cebe2431-4327-4d19-9998-cf07db0f9e02";
    void *w = malloc(0x80);
    if (!w) return 1;
    const uintptr_t wm = (uintptr_t)w;
    g_wingman_c1(wm);
    const uintptr_t id_str = WmNewString(pilot.id);
    const uintptr_t name_str = WmNewString(pilot.name);
    if (!id_str || !name_str) { g_wingman_d2(wm); free(w); return 1; }
    *(uintptr_t *)(wm + 0x38) = id_str;
    *(uintptr_t *)(wm + 0x44) = name_str;
    *(uint32_t *)(wm + 0x08) |= 0x2FFC0;
    *(int32_t *)(wm + 0x58) = 2; /* source RANDOM */
    *(int32_t *)(wm + 0x54) = 1; /* progressionLevel */
    *(int64_t *)(wm + 0x70) = 0; /* xp */
    *(unsigned char *)(wm + 0x48) = (unsigned char)pilot.male; /* male */
    void *s2 = malloc(0x98);
    if (!s2) { g_wingman_d2(wm); free(w); return 1; }
    const uintptr_t ship = (uintptr_t)s2;
    g_ship_c1(ship);
    g_ship_copy(ship, player_ship);
    *(uintptr_t *)(wm + 0x50) = ship;
    int bad = WmSetShipStr(ship, 0x8c, guid) ||
              WmSetShipStr(ship, 0x74, pw1) ||
              WmSetShipStr(ship, 0x78, pw2) ||
              WmSetShipStr(ship, 0x88, sw);
    *(uint32_t *)(ship + 0x08) |= 0x30C000;
    bad = bad || WmAddWeapon(wm, pw1) || WmAddWeapon(wm, pw2) ||
          WmAddWeapon(wm, sw);
    if (bad || !(*(uint32_t *)(wm + 0x08) & 0x40)) {
        g_wingman_d2(wm); free(w); return 1;
    }
    g_wdr_update(registry, wm);
    uint32_t uid = 0;
    int valid = -1;
    if (WmRegistryUid(registry, wm, &uid, &valid)) {
        glog("wingmen: %s ship %s forma=%s GUID %s valid68=%d uid=%u armas %s/%s/SW_CR_Rocket_1 loadout24=%u groza-original=%d (v38.126 wingmen-groza)",
             pilot.id, row.name, kWmShapeNames[WmShapeOf(pool_idx)],
             guid, valid, uid, pw1n, pw2n, lh % 24u, groza_original);
        if (uid != row.uid && !allow_fallback) {
            glog("wingmen: ASSERT FAILED %s uid=%u != pool uid=%u, sem troca (fail-closed)",
                 pilot.id, uid, row.uid);
            g_wingman_d2(wm); free(w); return 1;
        }
        if (uid == 0 && allow_fallback) {
            char pship[96];
            const uintptr_t pid = *(const uintptr_t *)(player_ship + 0x8c);
            WmStrCopy(pid, pship, sizeof(pship));
            if (pship[0] && strcmp(pship, guid) != 0 &&
                !WmSetShipStr(ship, 0x8c, pship)) {
                *(uint32_t *)(ship + 0x08) |= 0x200000;
                g_wdr_update(registry, wm);
                if (WmRegistryUid(registry, wm, &uid, &valid))
                    glog("wingmen: %s fallback nave do jogador %s valid68=%d uid=%u",
                         pilot.id, pship, valid, uid);
            }
        }
        if (uid == 0) {
            glog("wingmen: ASSERT FAILED %s uid=0 no registo, sem seleccao (fail-closed)",
                 pilot.id);
            g_wingman_d2(wm); free(w); return 1;
        }
    }
    if (which == 0) g_sel1(pdm, wm);
    else g_sel2(pdm, wm);
    g_wingman_d2(wm);
    free(w);
    return 0;
}

static void WmInject(uintptr_t pdm)
{
    if (!pdm || g_in_inject) return;
    g_pdm = pdm;
    if (g_failed) return;
    if (g_injected) {
        if (WmRewriteIds(pdm))
            glog("wingmen: ASSERT FAILED reescrita campos 35/36 apos setPlayer");
        return;
    }
    if (!g_wingman_c1 || !g_wingman_d2 || !g_ship_c1 || !g_ship_copy ||
        !g_weapon_new || !g_str_init || !g_rpf_add || !g_wdr_update ||
        !g_sel1 || !g_sel2 || !g_player_c1 || !g_parse || !g_player_merge) {
        g_failed = 1;
        glog("wingmen: ASSERT FAILED simbolos de injecao em falta, par fixo OFF (fail-closed)");
        return;
    }
    const uintptr_t registry = *(const uintptr_t *)(pdm + 0xd8);
    const uintptr_t ships = *(const uintptr_t *)(pdm + 0x88);
    const uintptr_t player = *(const uintptr_t *)(pdm + 0x84);
    if (!registry) { WmSkipOnce(2); return; }
    if (!ships) { WmSkipOnce(3); return; }
    const uintptr_t coll = *(const uintptr_t *)(ships + 0x10);
    if (!coll) { WmSkipOnce(4); return; }
    if (!player) { WmSkipOnce(5); return; }
    char selid[96];
    const uintptr_t sel_ptr = *(const uintptr_t *)(player + 0xf0);
    WmStrCopy(sel_ptr, selid, sizeof(selid));
    if (!selid[0]) { WmSkipOnce(6); return; }
    const uintptr_t arr = *(const uintptr_t *)(coll + 0xb0);
    const uint32_t n = *(const uint32_t *)(coll + 0xb4);
    if (!arr || n > 4096) { WmSkipOnce(6); return; }
    uintptr_t player_ship = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uintptr_t s = *(const uintptr_t *)(arr + 4 * i);
        if (s && WmStrEq(*(const uintptr_t *)(s + 0x8c), selid)) {
            player_ship = s;
            break;
        }
    }
    if (!player_ship) { WmSkipOnce(6); return; }
    WmLoadState(pdm);
    if (!WmRosterValid()) {
        g_failed = 1;
        glog("wingmen: ASSERT FAILED plantel10 invalido, wingmen OFF (fail-closed)");
        return;
    }
    g_in_inject = 1;
    const int bad = WmMakeWingman(0, pdm, registry, player_ship,
                                  g_wm_pilot_idx[0], g_wm_ship_idx[0], 1) ||
                    WmMakeWingman(1, pdm, registry, player_ship,
                                  g_wm_pilot_idx[1], g_wm_ship_idx[1], 1);
    g_in_inject = 0;
    if (bad) {
        g_failed = 1;
        g_armed = 0;
        glog("wingmen: ASSERT FAILED fabricar seleccionados, wingmen OFF (fail-closed, sem forcar)");
        return;
    }
    if (WmRewriteIds(pdm) ||
        !WmSelectedIs(pdm, 0, kWmPilots[g_wm_pilot_idx[0]].id) ||
        !WmSelectedIs(pdm, 1, kWmPilots[g_wm_pilot_idx[1]].id)) {
        g_failed = 1;
        g_armed = 0;
        glog("wingmen: ASSERT FAILED seleccao/campos 35/36 apos injecao, wingmen OFF");
        return;
    }
    g_injected = 1;
    g_skip_logged = -1;
    glog("wingmen: v38.115 plantel10 formas distintas installed sel=%s(%s)/%s(%s) campos35/36=%s/%s (pilotos fabricados declarados, CHANGE 100 creditos troca piloto+nave, sem paycheck, Pain aplica-se)",
         kWmPilots[g_wm_pilot_idx[0]].name, kWmShipPool[g_wm_ship_idx[0]].name,
         kWmPilots[g_wm_pilot_idx[1]].name, kWmShipPool[g_wm_ship_idx[1]].name,
         kWmPilots[g_wm_pilot_idx[0]].id, kWmPilots[g_wm_pilot_idx[1]].id);
}

static void WmSetPlayerWrap(uintptr_t pdm, uintptr_t player)
{
    typedef void (*Fn)(uintptr_t, uintptr_t);
    if (g_setplayer_tramp) ((Fn)g_setplayer_tramp)(pdm, player);
    WmInject(pdm);
}

static int WmTypeAllowed(int type)
{
    return type == 0 || type == 1 || type == 2 || type == 5;
}
static const char *WmTypeName(int type)
{
    switch (type) {
    case 0: return "grind/contrato";
    case 1: return "boss/historia";
    case 2: return "freelance";
    case 3: return "tutorial";
    case 5: return "distress";
    case 6: return "evento";
    default: return "desconhecido";
    }
}


static void WmSlotsLog(const char *what, uintptr_t self, int extra);
/* ---- v38.30 CHANGE: troca nave, piloto fixo, 100 creditos ---- */
static void WmEmitError(uintptr_t pdm, const char *message)
{
    if (!pdm || !g_emit_error || !g_error_ctor || !g_error_dtor) return;
    typedef void (*CtorFn)(uintptr_t, const std::string *, int);
    typedef void (*DtorFn)(uintptr_t);
    typedef void (*EmitFn)(uintptr_t, const std::string *, uintptr_t);
    alignas(8) unsigned char errbuf[32];
    const std::string title("Failed"), msg(message);
    ((CtorFn)g_error_ctor)((uintptr_t)errbuf, &msg, 0);
    ((EmitFn)g_emit_error)(pdm, &title, (uintptr_t)errbuf);
    ((DtorFn)g_error_dtor)((uintptr_t)errbuf);
}
static uintptr_t WmFindPlayerShip(uintptr_t pdm)
{
    const uintptr_t ships = pdm ? *(const uintptr_t *)(pdm + 0x88) : 0;
    const uintptr_t player = pdm ? *(const uintptr_t *)(pdm + 0x84) : 0;
    if (!ships || !player) return 0;
    const uintptr_t coll = *(const uintptr_t *)(ships + 0x10);
    if (!coll) return 0;
    char selid[96];
    WmStrCopy(*(const uintptr_t *)(player + 0xf0), selid, sizeof(selid));
    if (!selid[0]) return 0;
    const uintptr_t arr = *(const uintptr_t *)(coll + 0xb0);
    const uint32_t n = *(const uint32_t *)(coll + 0xb4);
    if (!arr || n > 4096) return 0;
    for (uint32_t i = 0; i < n; i++) {
        const uintptr_t sh = *(const uintptr_t *)(arr + 4 * i);
        if (sh && WmStrEq(*(const uintptr_t *)(sh + 0x8c), selid))
            return sh;
    }
    return 0;
}
static int WmSavePlayer(uintptr_t pdm)
{
    /* Padrao device/gacha: broker dm+0x100, fs=[broker],
     * playerPath broker+0xa4, progression::writeFile. */
    if (!g_write_file) return 1;
    const uintptr_t player = *(const uintptr_t *)(pdm + 0x84);
    const uintptr_t broker = pdm + 0x100;
    const uintptr_t fs = *(const uintptr_t *)broker;
    if (!player || !fs) return 1;
    typedef uint32_t (*WriteFn)(uintptr_t, const std::string *, uintptr_t);
    return (((WriteFn)g_write_file)(fs, (const std::string *)(broker + 0xa4),
                                     player) & 0xff) == 0;
}
/* Handler do botao CHANGE/atualizar (replaceRandomWingman, bx lr
 * nativo). is_a=1 slot0, is_a=0 slot1. v38.37: troca o slot por
 * piloto do plantel nao seleccionado + nave aleatoria nova. */
static void WmReplaceProbe(uintptr_t mediator, int is_a)
{
    const int which = is_a ? 0 : 1;
    const char *pilot = kWmPilots[g_wm_pilot_idx[which]].id;
    WmSlotsLog("replaceRandomWingman CHANGE", mediator, is_a);
    if (g_wm_busy) {
        glog("wingmen: v38.37 CHANGE %s ignorado (reentrante, sem debito)", pilot);
        return;
    }
    if (!g_injected || !g_pdm || !WmRosterValid() ||
        !g_ldm_set_player || !g_write_file || !g_load_wingman ||
        !g_wm_costs_ok) {
        glog("wingmen: v38.37 CHANGE %s recusado (nao injectado/simbolos, sem debito, fail-closed)", pilot);
        return;
    }
    const uintptr_t pdm = g_pdm;
    if (g_ldm_vtable && *(const uintptr_t *)pdm != g_ldm_vtable + 8) {
        glog("wingmen: v38.37 CHANGE %s recusado (vtable nao e LocalDataManager, sem debito, fail-closed)", pilot);
        return;
    }
    const uintptr_t player = *(const uintptr_t *)(pdm + 0x84);
    const uintptr_t registry = *(const uintptr_t *)(pdm + 0xd8);
    const uintptr_t player_ship = WmFindPlayerShip(pdm);
    if (!player || !registry || !player_ship ||
        !WmSelectedIs(pdm, 0, kWmPilots[g_wm_pilot_idx[0]].id) ||
        !WmSelectedIs(pdm, 1, kWmPilots[g_wm_pilot_idx[1]].id)) {
        glog("wingmen: v38.37 CHANGE %s recusado (player/registo/nave/seleccao, sem debito, fail-closed)", pilot);
        return;
    }
    const int64_t balance = *(const int64_t *)(player + 0x50);
    if (balance < kWmChangeCost) {
        glog("wingmen: v38.37 CHANGE %s recusado saldo %lld < %d creditos, sem trocar nem debitar",
             pilot, (long long)balance, kWmChangeCost);
        WmEmitError(pdm, "Not enough credits");
        return;
    }
    const int old_pilot = g_wm_pilot_idx[which];
    const int old_ship = g_wm_roster_ship[old_pilot];
    const int other_pilot = g_wm_pilot_idx[which ^ 1];
    /* piloto aleatorio entre os 8 nao seleccionados */
    static std::mt19937 rng{std::random_device{}()};
    int cand[8], ncand = 0;
    for (int i = 0; i < kWmRosterCount; i++)
        if (i != old_pilot && i != other_pilot) cand[ncand++] = i;
    const int new_pilot = cand[std::uniform_int_distribution<int>(
        0, ncand - 1)(rng)];
    /* v38.114: forma livre entre as 21 que os outros 9 nao usam */
    int used[9], nused = 0;
    for (int i = 0; i < kWmRosterCount; i++)
        if (i != new_pilot) used[nused++] = g_wm_roster_ship[i];
    const int new_ship = WmPickDistinctShip(used, nused);
    const int new_pilot_old_ship = g_wm_roster_ship[new_pilot];
    if (new_ship < 0) {
        glog("wingmen: v38.115 CHANGE %s recusado sem forma livre, sem debito", pilot);
        return;
    }
    char pid[96];
    WmPlayerIdStr(pdm, pid, sizeof(pid));
    g_wm_busy = 1;
    /* aplicar tentativamente; qualquer falha reverte tudo */
    g_wm_pilot_idx[which] = new_pilot;
    g_wm_roster_ship[new_pilot] = new_ship;
    WmSyncSelectedShips();
    int stage = 0;
    if (WmMakeWingman(which, pdm, registry, player_ship,
                      new_pilot, new_ship, 0))
        stage = 1;
    else if (WmRewriteIds(pdm))
        stage = 2;
    else if (WmSaveState(pid))
        stage = 3;
    if (!stage) {
        *(int64_t *)(player + 0x50) = balance - kWmChangeCost;
        *(uint32_t *)(player + 0x08) |= 0x200;
        if (WmSavePlayer(pdm)) {
            *(int64_t *)(player + 0x50) = balance;
            stage = 4;
        }
    }
    if (stage) {
        g_wm_pilot_idx[which] = old_pilot;
        g_wm_roster_ship[new_pilot] = new_pilot_old_ship;
        WmSyncSelectedShips();
        WmSaveState(pid);
        WmMakeWingman(which, pdm, registry, player_ship,
                      old_pilot, old_ship, 0);
        WmRewriteIds(pdm);
        g_wm_busy = 0;
        glog("wingmen: v38.37 CHANGE %s falhou etapa %d, reposto %s(%s), sem debito",
             pilot, stage, kWmPilots[old_pilot].name,
             kWmShipPool[old_ship].name);
        if (stage == 4) WmEmitError(pdm, "Save failed");
        return;
    }
    typedef void (*SetPlayerFn)(uintptr_t, uintptr_t);
    ((SetPlayerFn)g_ldm_set_player)(pdm, player);
    typedef void (*LoadFn)(uintptr_t, int, const std::string *, int);
    const std::string id_str(kWmPilots[new_pilot].id);
    ((LoadFn)g_load_wingman)(mediator, is_a, &id_str, 1);
    const uintptr_t view = mediator ? *(const uintptr_t *)(mediator + 0x38) : 0;
    const uintptr_t anim = which ? g_play_anim2 : g_play_anim1;
    if (view && anim) ((void (*)(uintptr_t))anim)(view);
    g_wm_busy = 0;
    glog("wingmen: v38.37 CHANGE slot%d %s(%s) -> %s(%s) forma=%s armas loadout24 v38.115 -%d creditos %lld->%lld, plantel10 estado+save ok",
         which, kWmPilots[old_pilot].name, kWmShipPool[old_ship].name,
         kWmPilots[new_pilot].name, kWmShipPool[new_ship].name,
         kWmShapeNames[WmShapeOf(new_ship)], kWmChangeCost,
         (long long)balance, (long long)(balance - kWmChangeCost));
}
static int WmChangeCosts(uintptr_t self)
{
    (void)self;
    return kWmChangeCost; /* display BuyButton == debito v38.30 */
}

static void WmShipNextProbe(uintptr_t self)
{
    glog("wingmen: ShipSelect handleNextButton this=%p (Next tocado)", (void *)self);
    wingmen_miss::SetRestritaAtiva(0, "ShipNext re-decide");
    ia_eq::SetAtiva(0, -1, "ShipNext re-decide"); /* v38.52 */
    g_armed = 0; /* tryOpenMediator re-decide nesta missao */
    g_conquista = 0; /* v38.55 */
    if (g_pdm) WmInject(g_pdm);
}

static void WmTryOpenProbe(uintptr_t self, int id)
{
    if (id != 62 && id != 34) {
        glog("wingmen: tryOpenMediator id=%d", id);
        return;
    }
    if (id == 62 && g_pdm) WmInject(g_pdm);
    int flag597 = -1, type = -1, allow594 = -1;
    uint32_t set_uid = 0; /* v38.55 MissionData+0x8 */
    char id1[48], id2[48];
    id1[0] = id2[0] = 0;
    uintptr_t parent = 0, mission = 0;
    if (g_parent && self) {
        parent = g_parent(self);
        if (parent) {
            mission = *(const uintptr_t *)(parent + 0x424);
            if (mission) {
                flag597 = *(const unsigned char *)(mission + 0x597);
                allow594 = *(const unsigned char *)(mission + 0x594);
                type = *(const int *)(mission + 0x1c);
                set_uid = *(const uint32_t *)(mission + 0x8);
            }
            WmStrCopy(parent + 0x43c, id1, sizeof(id1));
            WmStrCopy(parent + 0x448, id2, sizeof(id2));
        }
    }
    /* v38.47: freelance restrita FM01/02/04/05/08/09/10/11 =
     * tipo2 + allowSecondaryWeapon(+0x594)=0 (censo 55/66). */
    const int restrita = (mission && type == 2 && allow594 == 0);
    /* v38.55: Conquista FM08 e a unica restrita com
     * wingmen (decisao Joelmir); outras 7 solo. */
    const int conquista = (restrita && WmIsConquistaSet(set_uid));
    const char *verdict = "";
    if (id == 62) {
        if (conquista && g_injected) {
            *(unsigned char *)(mission + 0x597) = 1;
            wingmen_miss::SetRestritaAtiva(0, "tryOpen Conquista FM08 wingmen v38.55");
            g_armed = 1;
            g_conquista = 1;
            g_armed_type = type;
            g_armed_mission = mission;
            verdict = " -> CONQUISTA v38.55 FM08 wingmen (excepcao Joelmir, WingmenList abre +0x597=1, secundaria jogador nativa removida allowSec594=0, IA 3 jogador resto wingmen)";
        } else if (restrita) {
            g_conquista = 0;
            *(unsigned char *)(mission + 0x597) = 0;
            wingmen_miss::SetRestritaAtiva(1, "tryOpen tipo2 allowSec594=0");
            g_armed = 0;
            g_armed_type = type;
            g_armed_mission = mission;
            verdict = " -> RESTRITA v38.47 freelance allowSec594=0 sem wingmen (regra da missao FM01/02/04/05/08/09/10/11, WingmenList salta, +0x597=0)";
        } else if (g_injected && mission && WmTypeAllowed(type)) {
            g_conquista = 0;
            *(unsigned char *)(mission + 0x597) = 1;
            wingmen_miss::SetRestritaAtiva(0, "tryOpen nao-restrita wingmen");
            g_armed = 1;
            g_armed_type = type;
            g_armed_mission = mission;
            verdict = " -> FORCADO MissionData+0x597=1, WingmenList abre (desvio premium declarado)";
        } else {
            g_conquista = 0;
            wingmen_miss::SetRestritaAtiva(0, "tryOpen nao-restrita fail-closed");
            g_armed = 0;
            g_armed_type = type;
            g_armed_mission = mission;
            verdict = g_injected
                ? " -> NAO forcado (tipo tutorial/evento/desconhecido, fail-closed mapa proibicoes incompleto)"
                : " -> NAO forcado (par nao injectado, fail-closed)";
        }
    }
    glog("wingmen: tryOpenMediator id=%d parent=%p missionData=%p MissionData+0x597=%d allowSec594=%d setUid=%u conquista=%d tipo=%d(%s) sel1='%s' sel2='%s' injectado=%d armado=%d%s",
         id, (void *)parent, (void *)mission, flag597, allow594,
         set_uid, conquista, type,
         WmTypeName(type), id1, id2, g_injected, g_armed, verdict);
}

static void WmSlotsLog(const char *what, uintptr_t self, int extra)
{
    char s1[48], s2[48];
    WmStrCopy(self ? self + 0x78 : 0, s1, sizeof(s1));
    WmStrCopy(self ? self + 0x84 : 0, s2, sizeof(s2));
    glog("wingmen: WingmenList %s this=%p extra=%d slot1='%s' slot2='%s' injectado=%d armado=%d tipo=%d(%s)",
         what, (void *)self, extra, s1, s2, g_injected, g_armed,
         g_armed_type, WmTypeName(g_armed_type));
}
static void WmConstructProbe(uintptr_t self) { WmSlotsLog("onScreenConstructed", self, 0); }
static void WmActivateProbe(uintptr_t self, int filter, int flag)
{
    WmSlotsLog("activateList", self, filter);
    glog("wingmen: WingmenList activateList filter=%d flag=%d", filter, flag);
}
static void WmWlNextProbe(uintptr_t self)
{
    WmSlotsLog("handleNextButton", self, 0);
    if (!self || !g_armed || !g_injected) return;
    const char *want1 = kWmPilots[g_wm_pilot_idx[0]].id;
    const char *want2 = kWmPilots[g_wm_pilot_idx[1]].id;
    char s1[48], s2[48];
    WmStrCopy(self + 0x78, s1, sizeof(s1));
    WmStrCopy(self + 0x84, s2, sizeof(s2));
    if (strcmp(s1, want1) != 0 || strcmp(s2, want2) != 0) {
        if (g_str_assign) {
            std::string a(want1), b(want2);
            g_str_assign(self + 0x78, (uintptr_t)&a);
            g_str_assign(self + 0x84, (uintptr_t)&b);
            glog("wingmen: WingmenList slots repostos '%s'/'%s' -> %s/%s (plantel10 seleccionados)",
                 s1, s2, want1, want2);
        } else {
            glog("wingmen: ASSERT FAILED slots '%s'/'%s' sem assign p/ repor seleccionados", s1, s2);
        }
    }
    if (g_pdm) WmInject(g_pdm); /* reescreve 35/36 */
}
static void WmOpenShipProbe(uintptr_t self)
{
    WmSlotsLog("openShipSelect (Prev)", self, 0);
    wingmen_miss::SetRestritaAtiva(0, "Prev openShipSelect");
    ia_eq::SetAtiva(0, -1, "Prev openShipSelect"); /* v38.52 */
    g_armed = 0; /* Prev: Next re-decide, sem armado residual */
    g_conquista = 0; /* v38.55 */
}
static void WmAddRandomProbe(uintptr_t self, int slot)
{
    WmSlotsLog("addRandomWingman", self, slot);
}

static void WmSpawnProbe(uintptr_t self)
{
    uintptr_t req = 0;
    if (g_director && g_request && self) {
        const uintptr_t director = g_director(self);
        if (director) req = g_request(director);
    }
    const int req34 = req ? *(const unsigned char *)(req + 0x34) : -1;
    const int req18 = req ? *(const unsigned char *)(req + 0x18) : -1;
    const int req35 = req ? *(const unsigned char *)(req + 0x35) : -1;
    int after = req34;
    const char *verdict;
    /* v38.55: restrita solo = tipo2+allowSec0 sem ser
     * Conquista armada no tryOpen (setUid FM08). */
    const int restrita_spawn =
        (g_armed_type == 2 && req35 == 0 && !g_conquista);
    if (req && g_conquista && g_armed && g_injected &&
        g_armed_type == 2 && req35 == 0) {
        /* Conquista FM08 com wingmen: estado restrito
         * desligado, IA equilibrada ligada abaixo. */
        wingmen_miss::SetRestritaAtiva(0, "spawn Conquista FM08 wingmen v38.55");
        *(unsigned char *)(req + 0x34) = 1;
        after = 1;
        verdict = "CONQUISTA v38.55 FM08 req+0x34=1 wingmen plantel10 (excepcao Joelmir, secundaria jogador removida nativo req+0x35=0, alvo foge contador script intactos)";
    } else if (req && restrita_spawn) {
        /* v38.47 defesa spawn: freelance restrita, sem wingmen
         * mesmo se req+0x34 viesse nativo 1. v38.50 confirma
         * estado restrito no arranque da missao. */
        wingmen_miss::SetRestritaAtiva(1, "spawn tipo2 req allowSec=0");
        *(unsigned char *)(req + 0x34) = 0;
        after = 0;
        verdict = "RESTRITA v38.47 req+0x35 allowSec=0 sem wingmen, req+0x34=0 (regra da missao)";
    } else if (req && g_armed && g_injected && req34 == 0 && req18 == 1) {
        *(unsigned char *)(req + 0x34) = 1;
        after = 1;
        verdict = "FORCADO req+0x34=1 spawn plantel10 seleccionados (desvio premium declarado)";
    } else if (req && req34 != 0) {
        verdict = "nativo req+0x34!=0, sem forcar";
    } else if (!req) {
        verdict = "sem request, sem forcar (fail-closed)";
    } else if (!g_armed || !g_injected) {
        verdict = "NAO forcado (nao armado/injectado, fail-closed tutorial/evento/desconhecido)";
    } else {
        verdict = "NAO forcado req+0x18!=1 (default, nao seleccionados, fail-closed)";
    }
    glog("wingmen: SpawnWingmen spawn this=%p request=%p req+0x34=%d->%d req+0x18=%d req+0x35allowSec=%d armado=%d tipo=%d(%s) sel=%s(%s)/%s(%s) %s",
         (void *)self, (void *)req, req34, after, req18, req35, g_armed,
         g_armed_type, WmTypeName(g_armed_type),
         kWmPilots[g_wm_pilot_idx[0]].name,
         g_wm_ship_idx[0] >= 0 ? kWmShipPool[g_wm_ship_idx[0]].name : "?",
         kWmPilots[g_wm_pilot_idx[1]].name,
         g_wm_ship_idx[1] >= 0 ? kWmShipPool[g_wm_ship_idx[1]].name : "?",
         verdict);
    if (req && !restrita_spawn)
        wingmen_miss::SetRestritaAtiva(0, "spawn nao-restrito");
    /* v38.52 IA equilibrada: activa so missao com wingmen
     * tipos 0/1/2/5 nao-restrita; restrita/tutorial/evento
     * desligada (excepcoes decididas). v38.55 Conquista
     * FM08 com wingmen: IA ligada (3 jogador resto
     * wingmen), outras restritas solo desligada. */
    if (req && restrita_spawn)
        ia_eq::SetAtiva(0, g_armed_type, "spawn restrita solo");
    else if (req && g_conquista && g_armed)
        ia_eq::SetAtiva(1, g_armed_type, "spawn Conquista wingmen v38.55");
    else if (req && WmTypeAllowed(g_armed_type) &&
             (g_armed || req34 != 0))
        ia_eq::SetAtiva(1, g_armed_type, "spawn wingmen");
    else if (req)
        ia_eq::SetAtiva(0, g_armed_type, "spawn sem wingmen");
    if (req) { g_armed = 0; g_conquista = 0; } /* consumido */
}

static void WmOpenMediatorProbe(uintptr_t self, int id)
{
    (void)self;
    if (id == 62 || id == 34)
        glog("wingmen: Facade openMediator id=%d%s", id,
             id == 62 ? " (WingmenList ABRIU)" : " (StartMission)");
}
static void WmCloseMediatorProbe(uintptr_t self, int id)
{
    (void)self;
    if (id == 62 || id == 34)
        glog("wingmen: Facade closeMediator id=%d", id);
}

static void WmInstallOne(uintptr_t fn, const uint16_t *head, int copied,
                         uintptr_t thunk, const char *what)
{
    uintptr_t stub = 0;
    if (fn && !(fn & 3) && check_hook(fn, head, 4, 0) == 1)
        stub = make_prehook_trampoline(fn, copied, thunk);
    if (!stub || !install_hook_stub(fn, stub, what)) {
        if (!stub) { g_hooks_expected++; hook_failed(what); }
        glog("wingmen: ASSERT FAILED %s hook not installed (fail-closed)", what);
    }
}

void InstallWingmen()
{
    g_parent = (ParentFn)resolve_sym2("_ZNK3GUI13ChildMediator6parentEv");
    g_director = (GetDirectorFn)resolve_sym2("_ZN17IGameDirectorAtom15getGameDirectorEv");
    g_request = (GetRequestFn)resolve_sym2("_ZN12GameDirector17getCurrentRequestEv");
    g_wingman_c1 = (C1Fn)resolve_sym2("_ZN7network5model7WingmanC1Ev");
    g_wingman_d2 = (C1Fn)resolve_sym2("_ZN7network5model7WingmanD2Ev");
    g_ship_c1 = (C1Fn)resolve_sym2("_ZN7network5model4ShipC1Ev");
    g_ship_copy = (CopyFn)resolve_sym2("_ZN7network5model4Ship8CopyFromERKS1_");
    g_weapon_new = (NewFn)resolve_sym2("_ZNK7network5model6Weapon3NewEv");
    g_str_init = (StrInitFn)resolve_sym2(
        "_ZNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEE6__initEPKcj");
    g_rpf_add = (RpfAddFn)resolve_sym2(
        "_ZN8protobuf8internal20RepeatedPtrFieldBase12AddAllocatedINS0_18GenericTypeHandlerINS_7MessageEEEEEvPNT_4TypeE");
    g_wdr_update = (WdrFn)resolve_sym2(
        "_ZN19WingmanDataRegistry15updateAndCreateERKN7network5model7WingmanE");
    g_sel1 = (SelFn)resolve_sym2("_ZN17PlayerDataManager19setSelectedWingman1ERKN7network5model7WingmanE");
    g_sel2 = (SelFn)resolve_sym2("_ZN17PlayerDataManager19setSelectedWingman2ERKN7network5model7WingmanE");
    g_player_c1 = (C1Fn)resolve_sym2("_ZN7network5model6PlayerC1Ev");
    g_parse = (ParseFn)resolve_sym2("_ZN8protobuf11MessageLite14ParseFromArrayEPKvi");
    g_player_merge = (MergeFn)resolve_sym2("_ZN7network5model6Player9MergeFromERKS1_");
    g_wdr_get = (WdrGetFn)resolve_sym2(
        "_ZN19WingmanDataRegistry3getERKNSt6__ndk112basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEE");
    g_release = (ReleaseFn)resolve_sym2("_ZNSt6__ndk114__shared_count16__release_sharedEv");
    g_str_assign = (StrAssignFn)resolve_sym2(
        "_ZNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEaSERKS5_");
    g_ldm_set_player = resolve_sym2("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE");
    g_write_file = resolve_sym2("_ZN11progression9writeFileERN2ae8resource14RootFileSystemERKNSt6__ndk112basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEERKN8protobuf7MessageE");
    g_emit_error = resolve_sym2("_ZN17PlayerDataManager9emitErrorERKNSt6__ndk112basic_stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEERKN7network5ErrorE");
    g_error_ctor = resolve_sym2("_ZN7network5ErrorC1ERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS0_4Type4EnumE");
    g_error_dtor = resolve_sym2("_ZN7network5ErrorD2Ev");
    g_load_wingman = resolve_sym2("_ZN3GUI19WingmenListMediator11loadWingmanEbRKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEb");
    g_play_anim1 = resolve_sym2("_ZN3GUI15WingmenListView28playCreditsAnimationWingman1Ev");
    g_play_anim2 = resolve_sym2("_ZN3GUI15WingmenListView28playCreditsAnimationWingman2Ev");
    g_ldm_vtable = resolve_sym2("_ZTV16LocalDataManager");

    static const uint16_t kShipNextHead[] = {0xe92d, 0x43f0, 0xaf03, 0xf5ad};
    static const uint16_t kTryOpenHead[] = {0xe92d, 0x41f0, 0xaf03, 0x4604};
    static const uint16_t kConstructHead[] = {0xe92d, 0x41f0, 0xaf03, 0xb088};
    static const uint16_t kActivateHead[] = {0xe92d, 0x41f0, 0xaf03, 0xb0b2};
    static const uint16_t kWlNextHead[] = {0xb5f0, 0xaf03, 0xb081, 0x4604};
    static const uint16_t kOpenShipHead[] = {0xe92d, 0x43f0, 0xaf03, 0xf5ad};
    static const uint16_t kAddRandomHead[] = {0xe92d, 0x41f0, 0xaf03, 0xf5ad};
    static const uint16_t kSpawnHead[] = {0xb5f0, 0xaf03, 0xb0a9, 0x4604};
    static const uint16_t kSetPlayerHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb089};
    static const uint16_t kFacadeHead[] = {0xb5f0, 0xaf03, 0xf5ad, 0x7d43};
    static const uint16_t kReplaceHead[] = {0x4770, 0xaf02, 0xb08e, 0x4604};
    static const uint16_t kCostsHead[] = {0xb5b0, 0xaf02, 0xb0d0, 0x4924};

    const uintptr_t wm_ship_next = resolve_sym2("_ZN3GUI18ShipSelectMediator16handleNextButtonEv") & ~1u;
    WmInstallOne(wm_ship_next, kShipNextHead, 10, (uintptr_t)&WmShipNextProbe,
                 "wingmen::ShipSelect.handleNextButton");
    const uintptr_t wm_try_open = resolve_sym2("_ZN3GUI18ShipSelectMediator15tryOpenMediatorENS_11MEDIATOR_IDE") & ~1u;
    WmInstallOne(wm_try_open, kTryOpenHead, 8, (uintptr_t)&WmTryOpenProbe,
                 "wingmen::ShipSelect.tryOpenMediator");
    const uintptr_t wm_construct = resolve_sym2("_ZN3GUI19WingmenListMediator19onScreenConstructedEv") & ~1u;
    WmInstallOne(wm_construct, kConstructHead, 8, (uintptr_t)&WmConstructProbe,
                 "wingmen::WingmenList.onScreenConstructed");
    const uintptr_t wm_activate = resolve_sym2("_ZN3GUI19WingmenListMediator12activateListENS_16FriendListFilter4EnumEb") & ~1u;
    WmInstallOne(wm_activate, kActivateHead, 8, (uintptr_t)&WmActivateProbe,
                 "wingmen::WingmenList.activateList");
    const uintptr_t wm_wl_next = resolve_sym2("_ZN3GUI19WingmenListMediator16handleNextButtonEv") & ~1u;
    WmInstallOne(wm_wl_next, kWlNextHead, 8, (uintptr_t)&WmWlNextProbe,
                 "wingmen::WingmenList.handleNextButton");
    const uintptr_t wm_open_ship = resolve_sym2("_ZN3GUI19WingmenListMediator14openShipSelectEv") & ~1u;
    WmInstallOne(wm_open_ship, kOpenShipHead, 10, (uintptr_t)&WmOpenShipProbe,
                 "wingmen::WingmenList.openShipSelect");
    const uintptr_t wm_add_random = resolve_sym2("_ZN3GUI19WingmenListMediator16addRandomWingmanEb") & ~1u;
    WmInstallOne(wm_add_random, kAddRandomHead, 10, (uintptr_t)&WmAddRandomProbe,
                 "wingmen::WingmenList.addRandomWingman");
    const uintptr_t wm_spawn = resolve_sym2("_ZN17GameDirectorAtoms12SpawnWingmen5spawnEv") & ~1u;
    WmInstallOne(wm_spawn, kSpawnHead, 8, (uintptr_t)&WmSpawnProbe,
                 "wingmen::SpawnWingmen.spawn");
    /* Wrap PDM::setPlayer (sem tocar block_a2 LDM::setPlayer). */
    const uintptr_t wm_set_player = resolve_sym2("_ZN17PlayerDataManager9setPlayerERKN7network5model6PlayerE") & ~1u;
    if (wm_set_player && !(wm_set_player & 3) &&
        check_hook(wm_set_player, kSetPlayerHead, 4, 0) == 1)
        g_setplayer_tramp = make_trampoline(wm_set_player, 8);
    if (!g_setplayer_tramp ||
        !install_hook_stub(wm_set_player, (uintptr_t)&WmSetPlayerWrap,
                           "wingmen::PDM.setPlayer")) {
        if (!g_setplayer_tramp) { g_hooks_expected++; hook_failed("wingmen::PDM.setPlayer"); }
        glog("wingmen: ASSERT FAILED PDM.setPlayer wrap not installed (fail-closed, sem injecao)");
        g_failed = 1;
    }
    const uintptr_t wm_open_med = resolve_sym2("_ZN3GUI6Facade12openMediatorENS_11MEDIATOR_IDE") & ~1u;
    WmInstallOne(wm_open_med, kFacadeHead, 8, (uintptr_t)&WmOpenMediatorProbe,
                 "wingmen::Facade.openMediator");
    const uintptr_t wm_close_med = resolve_sym2("_ZN3GUI6Facade13closeMediatorENS_11MEDIATOR_IDE") & ~1u;
    WmInstallOne(wm_close_med, kFacadeHead, 8, (uintptr_t)&WmCloseMediatorProbe,
                 "wingmen::Facade.closeMediator");
    /* v38.30 CHANGE: prehook no handler (bx lr nativo retorna
     * depois do nosso codigo) + custo display/debito 100. */
    const uintptr_t wm_replace = resolve_sym2("_ZN3GUI19WingmenListMediator20replaceRandomWingmanEb") & ~1u;
    WmInstallOne(wm_replace, kReplaceHead, 8, (uintptr_t)&WmReplaceProbe,
                 "wingmen::WingmenList.replaceRandomWingman");
    const uintptr_t wm_costs = resolve_sym2("_ZN3GUI19WingmenListMediator21getChangeWingmenCostsEv") & ~1u;
    static uintptr_t wm_costs_tramp = 0;
    if (wm_costs && !(wm_costs & 3) &&
        check_hook(wm_costs, kCostsHead, 4, 0) == 1)
        wm_costs_tramp = make_trampoline(wm_costs, 8);
    if (!wm_costs_tramp ||
        !install_hook_stub(wm_costs, (uintptr_t)&WmChangeCosts,
                           "wingmen::WingmenList.getChangeWingmenCosts")) {
        if (!wm_costs_tramp) { g_hooks_expected++; hook_failed("wingmen::WingmenList.getChangeWingmenCosts"); }
        glog("wingmen: ASSERT FAILED getChangeWingmenCosts wrap not installed (display pode mostrar custo nativo, CHANGE recusa sem simbolos)");
    } else {
        g_wm_costs_ok = 1;
    }
    glog("wingmen: v38.115 diversidade instalado (13 hooks; v38.126 groza-original forma Groza armas originais AutoLaser Groza0/Gold BurstScatter Groza1 sem loadout recombinado, outras 29 formas loadout24; forma igual 30, tier igual, Gold1/8, premium/evento fora, plantel10 sem repetir forma, CHANGE 100 creditos entre 21 formas livres, loadouts24 Rocket1, estado v3 com v2 preservado, teto dano25% cada, fail-closed)");
    glog("wingmen: v38.47 missoes restritas instalado (freelance tipo2+allowSec594=0 FM01/02/04/05/08/09/10/11 sem wingmen: WingmenList salta, spawn req+0x34=0, secundaria nativa remove slot2; outras missoes wingmen normais, sem hook novo)");
    glog("wingmen: v38.55 Conquista FM08 wingmen instalado (excepcao Joelmir so FM08_Breakout 6 sets allowSec0 setUid MissionData+0x8: WingmenList abre, spawn req+0x34=1, estado restrito desligado, IA ligada 3 jogador resto wingmen defesa6 erro1/6, secundaria jogador removida nativo, alvo foge contador intactos, outras 7 restritas solo, sem hook novo)");
}

}  // namespace block_wingmen

using block_wingmen::InstallWingmen;
