/* block_b.cpp — Block B: events, boss events, boss ladder, boss death,
 * informants, blueprint drops, contracts.
 *
 * Faithful port of the Kirito bridge source (bridge-source-116/src/):
 *   InstallEvents         <- events.cpp (+ events_data.inc)
 *   InstallBossEvents     <- boss_events.cpp (+ boss_events.inc)
 *   InstallBossLadder     <- boss_ladder.cpp
 *   InstallBossDeath      <- boss_death.cpp
 *   InstallInformants     <- informants.cpp
 *   InstallBlueprintDrops <- blueprint_drops.cpp (+ blueprint_parts.inc)
 *   InstallContracts      <- contracts.cpp
 * Nothing from the old v4 / Wave 38 lines is used here.
 *
 * Prologue verification (pristine libgofm_arm32.so, llvm-objdump, 2026-12-10):
 * every Expect() halfword list below was checked against the file and
 * MATCHES. All copied prologues are push/mov/add/sub only — no PC-relative
 * load/adr and no branch — so the framework's verbatim trampolines are
 * safe for them:
 *   sanitize 0x13abe94        e92d 4ff0 af03 b083   (8 B trampoline)
 *   getAvailableBossMissionData 0xf9ab90 e92d 4ff0 af03 b0ab (8 B trampoline)
 *   isBossUnlocked 0x12278c2  b5d0 af02 460c 2101   (2 mod 4, hook10, full replace)
 *   onScreenConstructed 0x12266c8 e92d 43f0 af03 b0d3 (entry stub)
 *   prepareBossButtonForStoryMode 0x11cd0cc b5b0 af02 b096 4615 (entry stub, skip)
 *   BossLadderMediator::update 0x122702c b5b0 af02 460c 4605 (entry stub)
 *   Oed::process 0x111ccfc    e92d 47f0 af03 b0d6
 *   Oed::connectToEntity 0x111cf40 e92d 41f0 af03 b0d4
 *   Oed::onEntityDestructed 0x111d118 e92d 4ff0 af03 b087
 *   Oed::~Oed 0x111cb28       e92d 41f0 af03 4604
 *   MissionSpawnBoss::process 0x112c580 b5b0 af02 b0d0 4604
 *   KilledGrindBoss 0x10c3828 b5f0 af03 b083 4604
 *   MissionService::start 0x13aa87c 6888 f440 1080 6088 2002 67c8 4770 (full replace)
 *   createExplore 0x13a9c88   e92d 4ff0 af03 b08f   (8 B trampoline)
 *   finish grind-skip patch 0x13aac3e: 7800 bbe0 (cbnz -> nop at +2)
 *   PlayGrindBossDeathCutscene vtable slot +0x10: file bytes are 0 (the
 *   slot is filled by an R_ARM_ABS32 reloc at load: value 0x010ac8e1 =
 *   update's st_value); the runtime check compares the live slot value.
 * NO hook was skipped for prologue reasons. All 7 Installs are ported.
 *
 * Save dir (events state file): the loader's SetDataPaths wrapper defines
 * it, but it is not visible from this file, so BridgeSaveDir() below
 * resolves it at first use: <external files>/userdata/ when that folder
 * exists, else /storage/emulated/0/GOF3/logs/ (the task's fallback).
 *
 * REPORT §4a (informant names): the bridge's ReadString already resolves
 * libc++ long-form strings through the data pointer at [p+8] (size at
 * [p+4]); it is ported verbatim as ReadStdString(), so the v4.2.4
 * "name=?" bug does not apply here.
 *
 * REPORT §4b (reconnect on spawn): ported conservatively in
 * BossDeath::SpawnBossHook. The bridge has no container-UID field
 * offsets to copy, and the exact proto::ScriptItem entityContainer field
 * offset was not derivable from the bridge source in the time available,
 * so the reconnect does NOT guess it: it reconnects a live
 * OnEntityDestructed item only when (a) the item's ScriptItem carries the
 * same has-bit process() itself tests before connecting (byte 9, bit 1),
 * and (b) the item currently watches NO entity — exactly the broken case
 * the v4.2.4 root cause proved (connectToEntity's only caller runs once
 * at item start, before the spawn, so the container is empty then). An
 * item that already watches something is left alone, so nothing is ever
 * connected to an unrelated entity. The exact container-UID match
 * (item's entityContainer == spawn target container) is PENDING: it
 * needs the ScriptItem field offsets, to be confirmed with Joelmir/the
 * parent before widening the reconnect.
 *
 * Cross-block API (called by Block A: rewards/contracts wrappers):
 *   EventsAfterMissions, EventsMissionFinished, BossEventsBeforeFinish,
 *   BossEventsAfterFinish, LookupInformant, BlueprintDropsCollections,
 *   BlueprintDropsAfterMissions, BlueprintDropsBeforeFinish,
 *   BlueprintDropsAfterFinish, InformantsWaiting, InformantsRequired,
 *   InformantsGateBosses.
 * They are defined in namespace block_b and re-exported at global scope
 * below (using-declarations). Block A is #included BEFORE this file, so
 * its port must forward-declare them (or the loader's include order must
 * change); that is Block A's concern, not this file's.
 *
 * Implementation notes (bridge -> native):
 * - Guest::Call/CallBuilder become direct calls through function pointers
 *   from resolve_sym2() (Thumb bit kept; exact AAPCS signatures).
 * - Guest std::string construction becomes real std::string locals
 *   (NDK libc++, same layout as the game's).
 * - Guest::Malloc buffers for 8-byte sret results become local arrays.
 * - By-value std::string params (processEventScriptItems) are declared
 *   by value: clang passes the invisible reference, as the bridge did
 *   by passing the guest string pointer.
 * - All bridge log lines are kept VERBATIM.
 */

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <sys/stat.h>

namespace block_b {

/* ------------------------------------------------------------------ */
/* Shared helpers                                                      */
/* ------------------------------------------------------------------ */

/* libc++ std::string at address s (12 bytes, 32-bit): long form when
 * byte 0 bit 0 is set — [s+8] is the DATA POINTER, [s+4] the size
 * (REPORT §4a); short form keeps the chars at s+1, length byte0>>1. */
static std::string ReadStdString(uintptr_t s)
{
    if (!s) return {};
    const uint8_t b = *(volatile uint8_t*)s;
    if (!(b & 1)) return std::string((const char*)(s + 1), b >> 1);
    return std::string(*(char* const*)(s + 8), *(const uint32_t*)(s + 4));
}

/* Folder of the save (userdata/, trailing slash). The loader's
 * SetDataPaths wrapper redirects the save there; resolve at first use. */
static std::string BridgeSaveDir()
{
    static std::string dir;
    static bool once = false;
    if (!once) {
        once = true;
        struct stat st;
        if (stat("/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files", &st) == 0 &&
            S_ISDIR(st.st_mode))
            dir = "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files/userdata/";
        else
            dir = "/storage/emulated/0/GOF3/logs/";
    }
    return dir;
}

/* v38.24 +15% XP de missao (regra Joelmir 2026-12-13, ajuste
 * declarado NAO-original): XP = round(xp x 1.15), inteiro mais
 * proximo, .5 para cima. So o campo xp do PossibleReward sobe;
 * creditos/MT/pecas/curva/requisitos intactos; zero continua zero;
 * componentes = XP novo / 4 pela reescrita v38.1 (748 -> 187). */
static int XpBoost15(int xp)
{
    if (xp <= 0) return xp;
    return static_cast<int>((static_cast<int64_t>(xp) * 115 + 50) / 100);
}

/* v38.105 XP x4 total (regra Joelmir 2026-12-18, meta ~5 missoes
 * por nivel no As, amigavel mas jogando): substitui o +15% v38.24.
 * XP = original x4 exacto; creditos/MT/pecas/curva intactos; zero
 * continua zero salvo o fim consertado prog39-50 (CtXpAmount e
 * CtRewriteBossReward: XP da prog38, creditos como estavam).
 * Componentes = XP novo / 4 (reescrita v38.1). XpBoost15 fica so
 * para reconhecer missoes antigas no save e converter sem dupla
 * aplicacao: xp==boost15(credits) -> 4*credits. */
static int XpBoost4(int xp)
{
    if (xp <= 0) return xp;
    return static_cast<int>(static_cast<int64_t>(xp) * 4);
}
/* v38.137 XP jogador missao +25% sobre x4 = x5 (Joelmir tudo numa
 * build): so jogador; componentes naves mantem ritmo atual
 * original/4 = pago x5/20 (divisor 20 no finish), armas/dispositivo
 * sem escritor local de XP (rewardXp so jogador, XP-NAVES) intactos,
 * nao instantaneo. XpBoost4 fica para reconhecer save x4 e converter. */
static int XpBoost5(int xp)
{
    if (xp <= 0) return xp;
    return static_cast<int>(static_cast<int64_t>(xp) * 5);
}
/* Converte um XP ja boostado +15% (valor nativo desconhecido,
 * ex. tutorial) para x5 do original aproximado: round(xp*500/115). */
static int XpFromBoost15(int xp)
{
    if (xp <= 0) return xp;
    return static_cast<int>((static_cast<int64_t>(xp) * 500 + 57) / 115);
}

/* ================================================================== */
/* Events (events.cpp)                                                 */
/* ================================================================== */

#include "events_data.inc"
#include "skip_prices.inc"

static constexpr int kEvSeasonCount = static_cast<int>(sizeof(kEventSeasons) / sizeof(kEventSeasons[0]));
static constexpr int kEvChallengesPerSeason = 12;
static constexpr int64_t kEvDay = 24 * 60 * 60;
static constexpr int64_t kEvNextSeasonDelay = 10 * 60;

struct EvFns {
    uintptr_t create = 0;           // MissionService::create
    uintptr_t parse = 0;            // protobuf::MessageLite::ParseFromArray
    uintptr_t mission_default = 0;  // network::model::Mission::default_instance()
    uintptr_t mission_new = 0;      // network::model::Mission::New() const
    uintptr_t mission_merge = 0;    // network::model::Mission::MergeFrom(const Mission&)
    uintptr_t coll_default = 0;     // network::model::Collection::default_instance()
    uintptr_t coll_new = 0;         // network::model::Collection::New() const
    uintptr_t set_seasons = 0;      // PlayerDataManager::setEventSeasons(const Collection&)
    uintptr_t message_of_type = 0;  // proto::messageOfTypeWithUID(Collection*, int, unsigned)
    uintptr_t add_ship = 0;         // ServiceBase::addUniqueShip(const Entity&, Collection&)
    uintptr_t add_weapon_bp = 0;    // v38.11 ServiceBase::addUniqueWeaponBlueprint(Entity, Collection&)
    uintptr_t add_weapon = 0;       // v38.75 ServiceBase::addUniqueWeapon(Entity, Collection&) migracao Fase 2
    uintptr_t find_weapon = 0;      // v38.11 network::model::findWeapon(Collection&, unsigned)
    uintptr_t add_ship_bp = 0;      // v38.12 ServiceBase::addUniqueShipBlueprint(Entity, Collection&)
    uintptr_t find_ship = 0;        // v38.12 network::model::findShip(Collection&, unsigned)
    uintptr_t equip_ship = 0;       // ProgressionEventService::equipShip(Ship&, const Collection&, const Collection&)
    uintptr_t player_default = 0;   // network::model::Player::default_instance()
    uintptr_t player_new = 0;       // network::model::Player::New() const
    uintptr_t player_merge = 0;     // network::model::Player::MergeFrom(const Player&)
    uintptr_t clock = 0;            // ae::monotonicClockMs()
    uintptr_t skip_error_ctor = 0;  // network::Error::Error(const std::string&, Type) (v18 skip)
    uintptr_t skip_error_dtor = 0;  // network::Error::~Error() (v18 skip)
    uintptr_t skip_emit_error = 0;  // PlayerDataManager::emitError(const std::string&, const Error&) (v18 skip)
    uintptr_t set_state = 0;        // PlayerDataManager::setState (v19 test grant)
    uintptr_t set_player = 0;       // LocalDataManager::setPlayer (v19 test grant)
    uintptr_t set_ships = 0;        // PlayerDataManager::setShips (v19 test grant)
    uintptr_t set_weapons = 0;      // PlayerDataManager::setWeapons (v19 test grant)
    uintptr_t set_devices = 0;      // PlayerDataManager::setDevices (v19 test grant)
    uintptr_t write_file = 0;       // progression::writeFile (v19 test grant)
    uintptr_t serialize = 0;        // protobuf::MessageLite::SerializeToString (v35 season-ship presence)
    uintptr_t mediator_receive = 0; // GUI::EventSeriesMediator::receiveMessage (v20 skip UI refresh)
};
static EvFns F_ev;

static constexpr uintptr_t kEvDmPlayer = 0x84;    // LocalDataManager: Player* (same object the gacha uses)
static constexpr uintptr_t kEvDmShips = 0x88;     // LocalDataManager: ships Collection*
static constexpr uintptr_t kEvDmWeapons = 0x8c;   // LocalDataManager: weapons Collection*
static constexpr uintptr_t kEvDmDevices = 0x90;   // LocalDataManager: devices Collection*
static constexpr uintptr_t kEvDmMissions = 0x94;  // LocalDataManager: missions Collection* (setMissions reads [dm+0x94])

static constexpr uintptr_t kEvBrokerMissionService = 0x5c, kEvDmBroker = 0x100, kEvBrokerEvents = 0x50;
static constexpr uintptr_t kEvServiceData = 0x04;
static constexpr uintptr_t kEvCollectionEmbedded = 0x10, kEvEmbeddedMissions = 0x80;
static constexpr uintptr_t kEvMissionHasBits = 0x08;
static constexpr uintptr_t kEvMissionChallengeId = 0x3c, kEvHasChallengeId = 0x800;
static constexpr uintptr_t kEvMissionInstanceId = 0x50, kEvHasInstanceId = 0x4000;
static constexpr uintptr_t kEvMissionType = 0x84;
static constexpr int kEvTypeEventChallenge = 7;
static constexpr uintptr_t kEvRacePirates = 4;
static constexpr uintptr_t kEvResultFinishReason = 0x30, kEvFinishSucceeded = 1;
static constexpr uintptr_t kEvPlayerHasBits = 0x08, kEvPlayerId = 0x68, kEvHasPlayerId = 0x2000;
static constexpr uintptr_t kEvPlayerMhaantiqs = 0x98, kEvMhaantiqsHasBit = 0x100000;
static constexpr uintptr_t kEvPlayerCredits = 0x50, kEvCreditsHasBit = 0x200;
static constexpr uintptr_t kEvDmBrokerPlayerPath = 0xa4, kEvDmBrokerShipsPath = 0xb0,
                           kEvDmBrokerWeaponsPath = 0xbc, kEvDmBrokerDevicesPath = 0xc8;
/* One-time test grant v19: +99999 Mhaan-Tiq +999999 credits, once, via a
 * marker file in the save folder (test-grant-v19.done). Same pattern as
 * the v13 grant (+9999 MT +999999 credits, its own marker file):
 * that marker is NOT touched here and its grant does NOT refire — this
 * is a NEW, separate grant with its own marker. */
static constexpr int64_t kEvTestGrantMt = 99999, kEvTestGrantCredits = 999999;
static const char* kEvTestGrantMarker = "test-grant-v19.done";
/* One-time test grant v23: +999999 Mhaan-Tiq +999999 credits, once, via
 * its own marker file (test-grant-v23.done). The v19/v22 markers are
 * spent on the phone and are never re-armed here. */
static constexpr int64_t kEvTestGrantV23Mt = 999999, kEvTestGrantV23Credits = 999999;
static const char* kEvTestGrantV23Marker = "test-grant-v23.done";
static const char* kEvTestGrantV23Pending = "test-grant-v23.pending";
/* v38.137 grant unico Joelmir testar eventos: +9999 Mhaan-Tiq uma vez,
 * marcador proprio, id estavel (mesmo padrao v23), sem creditos.
 * IRREVERSIVEL no save: rollback APK nao desfaz, so backup userdata. */
static constexpr int64_t kEvGrantV137Mt = 9999;
static const char* kEvGrantV137Marker = "test-grant-v38.137-9999mt.done";
static const char* kEvGrantV137Pending = "test-grant-v38.137-9999mt.pending";
static constexpr uintptr_t kEvPlayerProgressionLevel = 0xd0;
static constexpr uintptr_t kEvPlayerLocations = 0x88;
static constexpr const char* kEvKaamoClubId = "1f803a07-3942-4f71-ad20-582c88b59681";
static constexpr int kEvChallengeLocked = 1, kEvChallengeAvailable = 2, kEvChallengeSucceeded = 3;
static constexpr int kEvSeriesLocked = 1, kEvSeriesRunning = 2, kEvSeriesFinished = 3;

/* Event tickets (v20; clock fixed v38.7). Model proven from the 116
 * data.pdb FreelanceChallenge records (field 8304628) and Wave 34 /
 * game.jet: cap 30 tickets; ticket cost by season position
 * [6,6,12,12,12,18,18,18,24,24,24,30]; 2 MT per ticket (season field
 * 2190902 = 2, the buy-tickets price — the buy popup itself is
 * untouched). RECHARGE INTERVAL: original data TicketGrowSeconds=600
 * (10 min); Joelmir decided 2026-12-13 +1 every 180 s (3 min) —
 * declared adjustment NAO-original, cap/costs/price intact. The bridge published proto field 6 (eventTickets) as
 * always 30 and had no ticket timer; projeto 116 v12-v19 inherited
 * that, so the mediator's cached EventSeasonData (+0x60) never moved
 * and the recharge clock never showed. The loader now keeps the
 * balance itself (persisted in the event state file) and publishes
 * it. The game never debits tickets offline (MissionService::start
 * 0x13aa87d is a trivial setter, no debit; the server did both debit
 * and recharge), so the debit is done here, at start. */
static constexpr int kEvTicketCap = 30;
static constexpr int64_t kEvTicketInterval = 180;  // v38.7 ajuste Joelmir: 3 min (original 600 s)
static constexpr int kEvTicketCosts[12] = {6, 6, 12, 12, 12, 18, 18, 18, 24, 24, 24, 30};
static constexpr int kEvTicketPriceMt = 2;

static uintptr_t g_ev_temp_mission = 0;
static uintptr_t g_ev_seasons = 0;
static uintptr_t g_ev_temp_player = 0;
static bool g_ev_loaded_this_start = false;

struct EvState {
    std::string player;
    int season = 0;
    int64_t start = 0;
    int64_t completed_at = 0;
    std::set<std::string> done;
    std::set<int> ships;
    int tickets = kEvTicketCap;        // v20: free-ticket balance (cap 30)
    int64_t next_ticket_at = 0;        // v20: client seconds of the next free ticket (0 = full/none)
    int64_t next_ticket_wall = 0;      // v38.7: wall-clock deadline of next ticket (reboot-safe)
};
static EvState g_ev_state;
static bool g_ev_ticket_clock_ok = false;  // v38.7: monotonic/wall reconciled this load
static int64_t EvClientNow();

static std::string EvStatePath(const std::string& player)
{
    const std::string dir = BridgeSaveDir();
    if (dir.empty()) return {};
    std::string id = player.empty() ? "default" : player;
    for (char& ch : id)
        if (!isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
    return dir + "bridge_events_" + id + ".txt";
}

static void EvSaveState()
{
    // v38.7: keep the wall-clock deadline in sync once reconciled, so a
    // reboot (monotonic clock reset) cannot desync the recharge. Before
    // reconciliation the loaded wall value is preserved untouched.
    if (g_ev_ticket_clock_ok) {
        if (g_ev_state.tickets < kEvTicketCap && g_ev_state.next_ticket_at) {
            int64_t remaining = g_ev_state.next_ticket_at - EvClientNow();
            if (remaining < 0) remaining = 0;
            if (remaining > kEvTicketInterval) remaining = kEvTicketInterval;
            g_ev_state.next_ticket_wall = time(nullptr) + remaining;
        } else {
            g_ev_state.next_ticket_wall = 0;
        }
    }
    const std::string path = EvStatePath(g_ev_state.player);
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "w");
    if (!f) {
        glog("events: progress could not be saved (%s)", path.c_str());
        return;
    }
    fprintf(f, "season=%d\nstart=%lld\ncompleted_at=%lld\ntickets=%d\nnext_ticket=%lld\nnext_ticket_wall=%lld\n", g_ev_state.season,
            static_cast<long long>(g_ev_state.start), static_cast<long long>(g_ev_state.completed_at),
            g_ev_state.tickets, static_cast<long long>(g_ev_state.next_ticket_at),
            static_cast<long long>(g_ev_state.next_ticket_wall));
    for (const std::string& d : g_ev_state.done) fprintf(f, "done=%s\n", d.c_str());
    for (int s : g_ev_state.ships) fprintf(f, "ship=%d\n", s);
    fclose(f);
}

static void EvLoadState(const std::string& player)
{
    g_ev_state = EvState();
    g_ev_state.player = player;
    g_ev_ticket_clock_ok = false;  // v38.7: reconcile clocks on first recharge
    const std::string path = EvStatePath(player);
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            std::string l = line;
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            const size_t eq = l.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = l.substr(0, eq), v = l.substr(eq + 1);
            if (k == "season") g_ev_state.season = atoi(v.c_str());
            else if (k == "start") g_ev_state.start = atoll(v.c_str());
            else if (k == "completed_at") g_ev_state.completed_at = atoll(v.c_str());
            else if (k == "tickets") g_ev_state.tickets = atoi(v.c_str());  // v20; absent in old files -> default 30
            else if (k == "next_ticket") g_ev_state.next_ticket_at = atoll(v.c_str());  // v20; absent -> 0
            else if (k == "next_ticket_wall") g_ev_state.next_ticket_wall = atoll(v.c_str());  // v38.7; absent -> 0
            else if (k == "done") g_ev_state.done.insert(v);
            else if (k == "ship") g_ev_state.ships.insert(atoi(v.c_str()));
        }
        fclose(f);
    }
    if (g_ev_state.start == 0) {
        g_ev_state.start = time(nullptr);
        EvSaveState();
    }
    glog("events: progress of player %s: season %d (%s), %zu challenge(s) won", player.c_str(), g_ev_state.season + 1,
         g_ev_state.season < kEvSeasonCount ? kEventSeasons[g_ev_state.season].name : "all done", g_ev_state.done.size());
}

static std::string EvPlayerId(uintptr_t player)
{
    if (!player || !(*(volatile uint32_t*)(player + kEvPlayerHasBits) & kEvHasPlayerId)) return {};
    return ReadStdString(*(uintptr_t*)(player + kEvPlayerId));
}

static void EvEnsureState(uintptr_t player)
{
    const std::string id = EvPlayerId(player);
    if (!g_ev_loaded_this_start || id != g_ev_state.player) {
        EvLoadState(id);
        g_ev_loaded_this_start = true;
        if (g_ev_state.completed_at && g_ev_state.season < kEvSeasonCount) {
            g_ev_state.season++;
            g_ev_state.start = time(nullptr);
            g_ev_state.completed_at = 0;
            EvSaveState();
        }
    }
}

static const EventChallengeDef& EvChallenge(const EventSeasonDef& s, int i) { return s.series[i / 6].challenges[i % 6]; }

static int EvWonCount(const EventSeasonDef& s)
{
    int n = 0;
    for (int i = 0; i < kEvChallengesPerSeason; i++) n += g_ev_state.done.count(EvChallenge(s, i).id) ? 1 : 0;
    return n;
}

static int EvUnlocked()
{
    // v21: kEventsAllOpen = true (bridge_features.h): every challenge of
    // the current season is open at once — the daily timer is removed.
    // The bridge's own test switch (events.cpp:204: if
    // BridgeFeatures::kEventsAllOpen return kChallengesPerSeason).
    // Ticket costs, skip prices and win rewards are unchanged; only
    // the TIME gate goes. (Was: one challenge per day, 1 + days since
    // season start — the timer that blocked DIA 2-12.)
    return kEvChallengesPerSeason;
}

static void EvVarint(std::string& o, uint64_t v)
{
    while (v >= 0x80) { o += static_cast<char>(v | 0x80); v >>= 7; }
    o += static_cast<char>(v);
}
static void EvInt(std::string& o, int field, uint64_t v) { EvVarint(o, static_cast<uint32_t>(field) << 3); EvVarint(o, v); }
static void EvBytes(std::string& o, int field, const std::string& b)
{
    EvVarint(o, (static_cast<uint32_t>(field) << 3) | 2);
    EvVarint(o, b.size());
    o += b;
}

static bool EvParse(uintptr_t msg, const std::string& blob)
{
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    return (((ParseFn)F_ev.parse)(msg, blob.data(), static_cast<int>(blob.size())) & 0xff) != 0;
}

static uintptr_t EvNewMessage(uintptr_t default_fn, uintptr_t new_fn)
{
    using DefaultFn = uintptr_t (*)(void);
    using NewFn = uintptr_t (*)(uintptr_t);
    const uintptr_t def = ((DefaultFn)default_fn)();
    return def ? ((NewFn)new_fn)(def) : 0;
}

static std::vector<std::pair<std::string, std::string>> EvChallengeMissions(uintptr_t missions)
{
    std::vector<std::pair<std::string, std::string>> out;
    const uintptr_t embedded = *(uintptr_t*)(missions + kEvCollectionEmbedded);
    if (!embedded) return out;
    const uintptr_t items = *(uintptr_t*)(embedded + kEvEmbeddedMissions), count = *(uintptr_t*)(embedded + kEvEmbeddedMissions + 4);
    for (uintptr_t i = 0; items && i < count && i < 4096; i++) {
        const uintptr_t m = *(uintptr_t*)(items + 4 * i);
        if (!m || *(uint32_t*)(m + kEvMissionType) != kEvTypeEventChallenge) continue;
        const uint32_t bits = *(uint32_t*)(m + kEvMissionHasBits);
        if (!(bits & kEvHasChallengeId)) continue;
        out.emplace_back(ReadStdString(*(uintptr_t*)(m + kEvMissionChallengeId)),
                         bits & kEvHasInstanceId ? ReadStdString(*(uintptr_t*)(m + kEvMissionInstanceId)) : std::string());
    }
    return out;
}

static std::string EvCreateChallengeMission(uintptr_t service, uintptr_t missions, const EventChallengeDef& c)
{
    using CreateFn = uintptr_t (*)(uintptr_t, uintptr_t, int, int, const void*);
    uint32_t ml[4] = { c.location, c.mission, c.set, kEvRacePirates };
    // The challenges name race 6 (proto), which MissionService::create cannot convert
    // ("Invalid mission race 7"); story, exploration and contract missions use pirates.
    const uintptr_t mission = ((CreateFn)F_ev.create)(service, missions, XpBoost5(c.xp), 3 * c.credits, ml);  // v38.105 xp x4, creditos missao x3
    if (!mission) return {};
    std::string patch;
    EvBytes(patch, 12, c.id);                 // eventChallengeId
    EvInt(patch, 24, kEvTypeEventChallenge);  // type
    if (!g_ev_temp_mission) g_ev_temp_mission = EvNewMessage(F_ev.mission_default, F_ev.mission_new);
    if (!g_ev_temp_mission || !EvParse(g_ev_temp_mission, patch)) return {};
    using MergeFn = void (*)(uintptr_t, uintptr_t);
    ((MergeFn)F_ev.mission_merge)(mission, g_ev_temp_mission);
    const uint32_t bits = *(uint32_t*)(mission + kEvMissionHasBits);
    return bits & kEvHasInstanceId ? ReadStdString(*(uintptr_t*)(mission + kEvMissionInstanceId)) : std::string();
}

struct EvClockOut { uint8_t ok = 0; uint8_t pad[3] = {0, 0, 0}; uint32_t ms = 0; };

static int64_t EvClientNow()
{
    EvClockOut out;
    using ClockFn = void (*)(EvClockOut*);
    ((ClockFn)F_ev.clock)(&out);
    return out.ok ? static_cast<int64_t>(out.ms / 1000u) : 0;
}

/* ------------------------------------------------------------------ */
/* Event tickets (v20).                                                 */
/* ------------------------------------------------------------------ */

/* Recharge the free-ticket balance up to the cap: +1 per
 * kEvTicketInterval (180 s, ajuste Joelmir; original 600 s) of client
 * time. now_client is EvClientNow() (monotonic seconds). The balance
 * is persisted in the event state file on every change; a full
 * balance clears the next-ticket time (clock hidden).
 * v38.7 reboot safety: the persisted monotonic deadline is reconciled
 * once per load against the persisted wall-clock deadline — elapsed
 * wall time grants the tickets it earned (capped), remaining time is
 * clamped to one interval; legacy files without a wall deadline get
 * the monotonic clamp (deadline > now+interval -> now+interval). */
static void EvTicketsRecharge(int64_t now_client)
{
    if (g_ev_state.tickets >= kEvTicketCap) {
        if (now_client) g_ev_ticket_clock_ok = true;
        if (g_ev_state.next_ticket_at || g_ev_state.next_ticket_wall) {
            g_ev_state.next_ticket_at = 0;
            EvSaveState();
        }
        return;
    }
    if (g_ev_state.tickets < 0) g_ev_state.tickets = 0;
    if (!now_client) return;
    if (!g_ev_ticket_clock_ok) {
        g_ev_ticket_clock_ok = true;
        if (g_ev_state.next_ticket_wall) {
            int64_t remaining = g_ev_state.next_ticket_wall - time(nullptr);
            if (remaining > kEvTicketInterval) {
                glog("events tickets: wall deadline %lld s ahead, clamped to %lld s (relogio/reboot)",
                     static_cast<long long>(remaining), static_cast<long long>(kEvTicketInterval));
                remaining = kEvTicketInterval;
            }
            if (remaining <= 0) {
                const int64_t elapsed = -remaining;
                const int before = g_ev_state.tickets;
                int granted = static_cast<int>(1 + elapsed / kEvTicketInterval);
                if (g_ev_state.tickets + granted > kEvTicketCap) granted = kEvTicketCap - g_ev_state.tickets;
                g_ev_state.tickets += granted;
                g_ev_state.next_ticket_at =
                    g_ev_state.tickets >= kEvTicketCap
                        ? 0
                        : now_client + (kEvTicketInterval - (elapsed % kEvTicketInterval));
                EvSaveState();
                glog("events tickets: +%d bilhete(s) gratis %d -> %d apos relaunch/reboot (proximo em %lld s)",
                     granted, before, g_ev_state.tickets,
                     static_cast<long long>(g_ev_state.next_ticket_at ? g_ev_state.next_ticket_at - now_client : 0));
                return;
            }
            g_ev_state.next_ticket_at = now_client + remaining;
            EvSaveState();
            glog("events tickets: relogio reconciliado apos relaunch: %d de %d, proximo em %lld s",
                 g_ev_state.tickets, kEvTicketCap, static_cast<long long>(remaining));
            return;
        }
        if (g_ev_state.next_ticket_at > now_client + kEvTicketInterval) {
            glog("events tickets: deadline monotonico %lld alem de agora+%lld, clamp (reboot)",
                 static_cast<long long>(g_ev_state.next_ticket_at),
                 static_cast<long long>(kEvTicketInterval));
            g_ev_state.next_ticket_at = now_client + kEvTicketInterval;
            EvSaveState();
            return;
        }
    }
    if (!g_ev_state.next_ticket_at) {
        g_ev_state.next_ticket_at = now_client + kEvTicketInterval;
        EvSaveState();
        glog("events tickets: %d of %d, next free ticket in %lld s", g_ev_state.tickets, kEvTicketCap,
             static_cast<long long>(kEvTicketInterval));
        return;
    }
    const int before = g_ev_state.tickets;
    int granted = 0;
    while (g_ev_state.tickets < kEvTicketCap && now_client >= g_ev_state.next_ticket_at) {
        g_ev_state.tickets++;
        granted++;
        g_ev_state.next_ticket_at += kEvTicketInterval;
    }
    if (g_ev_state.tickets >= kEvTicketCap) g_ev_state.next_ticket_at = 0;
    if (granted) {
        EvSaveState();
        glog("events tickets: +%d bilhete(s) gratis %d -> %d (proximo em %lld s)", granted, before, g_ev_state.tickets,
             static_cast<long long>(g_ev_state.next_ticket_at ? g_ev_state.next_ticket_at - now_client : 0));
    }
}

/* Ticket cost of a challenge, by its position in the season
 * (data.pdb FreelanceChallenge field 8304628, 48/48):
 * [6,6,12,12,12,18,18,18,24,24,24,30]. -1 if the GUID is not one
 * of the 48 event challenges. */
static int EvTicketCostForChallenge(const std::string& guid)
{
    for (int s = 0; s < kEvSeasonCount; s++)
        for (int i = 0; i < kEvChallengesPerSeason; i++)
            if (guid == EvChallenge(kEventSeasons[s], i).id) return kEvTicketCosts[i];
    return -1;
}

/* Debit the challenge's ticket cost when its mission starts
 * (MissionService::start, called from the informants hook's event
 * branch — the only MissionService::start hook in this tree).
 * Fail-open: the mission already started (the original setter ran
 * first in InfStartHook); a missing/unknown challenge or a short
 * balance never blocks play. The balance is clamped at 0, never
 * negative, and persisted. */
static void EvTicketsDebitOnStart(uintptr_t service, uintptr_t mission)
{
    if (!mission || !F_ev.clock) return;
    if (*(uint32_t*)(mission + kEvMissionType) != kEvTypeEventChallenge) return;
    if (!(*(uint32_t*)(mission + kEvMissionHasBits) & kEvHasChallengeId)) return;
    const std::string id = ReadStdString(*(uintptr_t*)(mission + kEvMissionChallengeId));
    const int cost = EvTicketCostForChallenge(id);
    if (cost < 0) {
        glog("events tickets: start of unknown challenge %s, no ticket debited", id.c_str());
        return;
    }
    const uintptr_t dm = service - kEvBrokerMissionService - kEvDmBroker;
    const uintptr_t player = dm ? *(uintptr_t*)(dm + kEvDmPlayer) : 0;
    if (!player) {
        glog("events tickets: no player at start of %s, no ticket debited", id.c_str());
        return;
    }
    EvEnsureState(player);
    EvTicketsRecharge(EvClientNow());
    const int before = g_ev_state.tickets;
    const int paid = std::min(before, cost);
    g_ev_state.tickets = before - paid;
    if (g_ev_state.tickets < kEvTicketCap && !g_ev_state.next_ticket_at)
        g_ev_state.next_ticket_at = EvClientNow() + kEvTicketInterval;
    EvSaveState();
    if (paid < cost)
        glog("events tickets: WARNING start of %s costs %d tickets but balance was %d, debited %d (balance 0)",
             id.c_str(), cost, before, paid);
    else
        glog("events tickets: start of %s -%d bilhete(s) (%d -> %d)", id.c_str(), paid, before, g_ev_state.tickets);
}

static void EvUnlockKaamoClub(uintptr_t player)
{
    const uintptr_t items = *(uintptr_t*)(player + kEvPlayerLocations), n = *(uintptr_t*)(player + kEvPlayerLocations + 4);
    for (uintptr_t i = 0; items && i < n && i < 4096; i++)
        if (ReadStdString(*(uintptr_t*)(items + 4 * i)) == kEvKaamoClubId) return;
    std::string patch;
    EvBytes(patch, 19, kEvKaamoClubId);  // locations
    if (!g_ev_temp_player) g_ev_temp_player = EvNewMessage(F_ev.player_default, F_ev.player_new);
    if (!g_ev_temp_player || !EvParse(g_ev_temp_player, patch)) {
        glog("events: Kaamo Club could not be unlocked");
        return;
    }
    using MergeFn = void (*)(uintptr_t, uintptr_t);
    ((MergeFn)F_ev.player_merge)(player, g_ev_temp_player);
    glog("events: Kaamo Club unlocked on the galaxy map (the seasons are shown there)");
}

static const EventTierDef& EvTier(const EventSeasonDef& s, uintptr_t player)
{
    const int level = player ? static_cast<int>(*(uint32_t*)(player + kEvPlayerProgressionLevel)) : 0;
    for (const EventTierDef& t : s.tiers)
        if (level >= t.level_from && level <= t.level_to) return t;
    return s.tiers[0];
}

static std::string EvSeasonBytes(const EventSeasonDef& s, uintptr_t player,
                                 const std::vector<std::pair<std::string, std::string>>& links)
{
    const int unlocked = EvUnlocked();
    const int64_t now = time(nullptr), client = EvClientNow();
    auto unlock_at = [&](int index) { return client + std::max<int64_t>(1, g_ev_state.start + index * kEvDay - now); };
    const bool finished = EvWonCount(s) == kEvChallengesPerSeason;
    int parts = 0;
    std::string season;
    for (int sr = 0; sr < 2; sr++) {
        std::string series;
        int won = 0, open = 0;
        for (int i = 0; i < 6; i++) {
            const int index = sr * 6 + i;
            const EventChallengeDef& c = s.series[sr].challenges[i];
            const bool is_won = g_ev_state.done.count(c.id) != 0;
            const bool is_open = is_won || index < unlocked;
            std::string challenge;
            EvBytes(challenge, 3, c.id);
            for (const auto& l : links)
                if (l.first == c.id && !l.second.empty()) EvBytes(challenge, 4, l.second);
            if (!is_open && client) EvInt(challenge, 2, static_cast<uint64_t>(unlock_at(index)));  // availableAt_client
            EvInt(challenge, 5, 0);
            EvInt(challenge, 6, is_won ? kEvChallengeSucceeded : is_open ? kEvChallengeAvailable : kEvChallengeLocked);
            EvBytes(series, 3, challenge);
            won += is_won ? 1 : 0;
            open += is_open ? 1 : 0;
            if (is_won) parts += c.stake;
        }
        if (!open && client) EvInt(series, 2, static_cast<uint64_t>(unlock_at(sr * 6)));  // availableAt_client
        EvBytes(series, 4, s.series[sr].id);
        EvInt(series, 5, won == 6 ? kEvSeriesFinished : open ? kEvSeriesRunning : kEvSeriesLocked);
        EvBytes(season, 5, series);
    }
    std::string reward;
    EvInt(reward, 1, 0);
    EvBytes(reward, 4, EvTier(s, player).ship_id);
    if (client) {
        EvInt(season, 4, static_cast<uint64_t>(client + 365 * kEvDay));  // endsAt_client: no time limit
        EvInt(season, 12, static_cast<uint64_t>(client - 60));           // startsAt_client: running
    }
    EvInt(season, 2, static_cast<uint64_t>(parts));  // collectedShipParts
    EvTicketsRecharge(client);                        // free tickets (+1/180 s ajuste, cap 30)
    EvInt(season, 6, static_cast<uint64_t>(g_ev_state.tickets));  // eventTickets: live balance (was always 30)
    if (g_ev_state.tickets < kEvTicketCap && g_ev_state.next_ticket_at)
        EvInt(season, 8, static_cast<uint64_t>(g_ev_state.next_ticket_at));  // v38.7 regeneratedAtClient: next free ticket (client s); omitted when full
    EvBytes(season, 9, reward);
    EvBytes(season, 10, s.id);
    EvInt(season, 13, finished ? kEvSeriesFinished : kEvSeriesRunning);
    return season;
}

static void EvPublish(uintptr_t dm, const std::string& season)
{
    std::string embedded, collection;
    if (!season.empty()) EvBytes(embedded, 5, season);
    EvBytes(collection, 1, embedded);
    if (!g_ev_seasons) g_ev_seasons = EvNewMessage(F_ev.coll_default, F_ev.coll_new);
    if (!g_ev_seasons || !EvParse(g_ev_seasons, collection)) {
        glog("events: season data could not be built");
        return;
    }
    using SetSeasonsFn = void (*)(uintptr_t, uintptr_t);
    ((SetSeasonsFn)F_ev.set_seasons)(dm, g_ev_seasons);
}

/* After MissionService::createExplore (contracts.cpp). */
/* ------------------------------------------------------------------ */
/* One-time test grant v19 (+99999 MT +999999 credits).                */
/* ------------------------------------------------------------------ */

/* Save (same pattern as the shop and the v13 grant: writeFile x4, then
 * setPlayer/setShips/setWeapons/setDevices, then setState(4)). */
static bool TestGrantSave(uintptr_t dm, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices)
{
    using SetStateFn = void (*)(uintptr_t, int);
    using SetCollectionFn = void (*)(uintptr_t, uintptr_t);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string*, uintptr_t);
    const uintptr_t broker = dm + kEvDmBroker;
    const uintptr_t fs = *(uintptr_t*)(broker);
    const bool saved = (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerPlayerPath), player) & 0xff) &&
                       (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerShipsPath), ships) & 0xff) &&
                       (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerWeaponsPath), weapons) & 0xff) &&
                       (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerDevicesPath), devices) & 0xff);
    ((SetCollectionFn)F_ev.set_player)(dm, player);
    ((SetCollectionFn)F_ev.set_ships)(dm, ships);
    ((SetCollectionFn)F_ev.set_weapons)(dm, weapons);
    ((SetCollectionFn)F_ev.set_devices)(dm, devices);
    ((SetStateFn)F_ev.set_state)(dm, 4);
    return saved;
}

/* ------------------------------------------------------------------ */
/* Season-ship grant with explicit persistence + catch-up (v35).       */
/*                                                                     */
/* Bug (DIAGNOSTICO-VETERAN.md): the skip grant created the season     */
/* ship in memory (addUniqueShip + equipShip) and wrote only the       */
/* loader marker ship=<season>; it never wrote the ships collection    */
/* nor called setShips, so the ship lived in RAM and was lost, while   */
/* the marker blocked any re-delivery. The win path relied on the      */
/* mission finish saving right after. Both paths now save explicitly   */
/* (shop pattern: setState(5), writeFile x4, setPlayer/setShips/       */
/* setWeapons/setDevices, setState(4)) and the marker is written only  */
/* after a successful save; a failed save leaves the marker absent     */
/* and the catch-up below retries.                                     */
/*                                                                     */
/* Presence is verified in the real ships collection, not by marker:   */
/* Collection{1: Embedded{11: ships}}, Ship{8: lockState, 22: shipId}  */
/* (field numbers read from the game lib k*FieldNumber constants;      */
/* addUniqueShip writes lockState 6 at Ship+0x48, has-bit 0x80,        */
/* verified by disassembly; shipId is the tier UID = CRC32(ship GUID), */
/* verified against events_data.inc). Any tier of the season ship      */
/* with lockState 6 counts as present, so a later progression level    */
/* never duplicates a different tier. A blueprint entry (lockState 2)  */
/* does not count: addUniqueShip upgrades that same entry to 6.        */
/* ------------------------------------------------------------------ */
static constexpr uint32_t kEvShipLockOwned = 6;  // written by addUniqueShip (Ship+0x48)

struct EvProtoField {
    uint32_t number = 0;
    uint32_t wire = 0;
    uint64_t value = 0;
    std::string bytes;
};

static std::vector<EvProtoField> EvProtoFields(const std::string& b)
{
    std::vector<EvProtoField> out;
    size_t i = 0;
    auto varint = [&](uint64_t& v) {
        v = 0;
        int shift = 0;
        while (i < b.size() && shift < 64) {
            const uint8_t c = static_cast<uint8_t>(b[i++]);
            v |= static_cast<uint64_t>(c & 0x7f) << shift;
            if (!(c & 0x80)) return true;
            shift += 7;
        }
        return false;
    };
    while (i < b.size()) {
        uint64_t tag = 0;
        if (!varint(tag)) break;
        EvProtoField f;
        f.number = static_cast<uint32_t>(tag >> 3);
        f.wire = static_cast<uint32_t>(tag & 7);
        if (f.wire == 0) {
            if (!varint(f.value)) break;
        } else if (f.wire == 2) {
            uint64_t len = 0;
            if (!varint(len) || i + len > b.size()) break;
            f.bytes = b.substr(i, static_cast<size_t>(len));
            i += static_cast<size_t>(len);
        } else if (f.wire == 1) {
            if (i + 8 > b.size()) break;
            i += 8;
        } else if (f.wire == 5) {
            if (i + 4 > b.size()) break;
            i += 4;
        } else {
            break;
        }
        out.push_back(std::move(f));
    }
    return out;
}

/* True when the player's ships collection already holds this season's
 * ship (any tier) as an owned ship (lockState 6). */
static bool EvSeasonShipPresent(uintptr_t ships, int season)
{
    if (!ships || !F_ev.serialize || season < 0 || season >= kEvSeasonCount) return false;
    using SerializeFn = void (*)(uintptr_t, std::string*);
    std::string bytes;
    ((SerializeFn)F_ev.serialize)(ships, &bytes);
    if (bytes.empty()) return false;
    const EventSeasonDef& s = kEventSeasons[season];
    for (const EvProtoField& top : EvProtoFields(bytes)) {
        if (top.number != 1 || top.wire != 2) continue;
        for (const EvProtoField& item : EvProtoFields(top.bytes)) {
            if (item.number != 11 || item.wire != 2) continue;  // Embedded.ships
            uint64_t lock = 0, ship_id = 0;
            for (const EvProtoField& f : EvProtoFields(item.bytes)) {
                if (f.number == 8 && f.wire == 0) lock = f.value;       // Ship.lockState
                if (f.number == 22 && f.wire == 0) ship_id = f.value;   // Ship.shipId
            }
            if (lock != kEvShipLockOwned) continue;
            for (const EventTierDef& t : s.tiers)
                if (ship_id == t.ship) return true;
        }
    }
    return false;
}

static bool EvSaveCollections(uintptr_t dm, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices)
{
    using SetStateFn = void (*)(uintptr_t, int);
    using SetCollectionFn = void (*)(uintptr_t, uintptr_t);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string*, uintptr_t);
    const uintptr_t broker = dm + kEvDmBroker;
    const uintptr_t fs = *(uintptr_t*)(broker);
    const bool saved = (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerPlayerPath), player) & 0xff) &&
                       (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerShipsPath), ships) & 0xff) &&
                       (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerWeaponsPath), weapons) & 0xff) &&
                       (((WriteFileFn)F_ev.write_file)(fs, (const std::string*)(broker + kEvDmBrokerDevicesPath), devices) & 0xff);
    ((SetCollectionFn)F_ev.set_player)(dm, player);
    ((SetCollectionFn)F_ev.set_ships)(dm, ships);
    ((SetCollectionFn)F_ev.set_weapons)(dm, weapons);
    ((SetCollectionFn)F_ev.set_devices)(dm, devices);
    ((SetStateFn)F_ev.set_state)(dm, 4);
    return saved;
}

/* Grant one season's ship when the season is 12/12. Shared by the win
 * path, the skip path and the catch-up. Returns true when the ship is
 * present in the collection AND persisted (marker written). The marker
 * alone never blocks delivery: presence in the real collection is the
 * only proof, which is what re-delivers a ship lost by the old skip
 * grant even with ship=<season> already in the state file. */
static bool EvGrantSeasonShip(uintptr_t dm, uintptr_t player, int season, const char* context)
{
    if (!dm || !player || season < 0 || season >= kEvSeasonCount) return false;
    const EventSeasonDef& s = kEventSeasons[season];
    if (EvWonCount(s) != kEvChallengesPerSeason) return false;  // open season: never grants
    if (!F_ev.serialize || !F_ev.write_file || !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices || !F_ev.message_of_type || !F_ev.add_ship || !F_ev.equip_ship) {
        glog("events: %s ship grant (%s) refused: save/grant functions not found, not marked delivered", s.name, context);
        return false;
    }
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) {
        glog("events: %s ship grant (%s) refused: collections not loaded, not marked delivered", s.name, context);
        return false;
    }
    const EventTierDef& t = EvTier(s, player);
    if (EvSeasonShipPresent(ships, season)) {
        if (g_ev_state.ships.count(season)) return true;  // present + marked: idempotent, no re-equip
        /* Present in RAM but never marked: an earlier save failed (or the
         * marker was lost). Persist the collections before marking, so a
         * failed save is retried instead of papered over. */
        using SetStateFn = void (*)(uintptr_t, int);
        ((SetStateFn)F_ev.set_state)(dm, 5);
        const bool saved = EvSaveCollections(dm, player, ships, weapons, devices);
        if (!saved) {
            glog("events: %s ship already in collection (%s) but save FAILED, not marked delivered, will retry",
                 s.name, context);
            return false;
        }
        g_ev_state.ships.insert(season);
        EvSaveState();
        glog("events: %s ship already in collection (%s), collections saved, marked delivered", s.name, context);
        return true;
    }
    const uintptr_t service = dm + kEvBrokerMissionService + kEvDmBroker;
    const uintptr_t data = *(uintptr_t*)(service + kEvServiceData);
    const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;
    using MessageOfTypeFn = uintptr_t (*)(uintptr_t, int, uint32_t);
    const uintptr_t entity = proto ? ((MessageOfTypeFn)F_ev.message_of_type)(proto, s.ship_type, t.ship) : 0;
    if (!entity) {
        glog("events: %s ship %s NOT added (%s): entity not found (type %u uid %u), not marked delivered",
             s.name, t.ship_name, context, s.ship_type, t.ship);
        return false;
    }
    using SetStateFn = void (*)(uintptr_t, int);
    ((SetStateFn)F_ev.set_state)(dm, 5);
    using AddShipFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t);
    const uintptr_t ship = ((AddShipFn)F_ev.add_ship)(service, entity, ships);
    if (!ship) {
        ((SetStateFn)F_ev.set_state)(dm, 4);
        glog("events: %s ship %s NOT added (%s): addUniqueShip returned NULL, not marked delivered",
             s.name, t.ship_name, context);
        return false;
    }
    const uintptr_t pes = service - kEvBrokerMissionService + kEvBrokerEvents;
    using EquipShipFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
    ((EquipShipFn)F_ev.equip_ship)(pes, ship, weapons, devices);
    const bool saved = EvSaveCollections(dm, player, ships, weapons, devices);
    if (!saved) {
        glog("events: %s ship %s added in memory (%s) but save FAILED, not marked delivered, will retry",
             s.name, t.ship_name, context);
        return false;
    }
    g_ev_state.ships.insert(season);
    EvSaveState();
    glog("events: %s finished (%s), ship %s (progression level %d) added and saved", s.name, context, t.ship_name,
         static_cast<int>(*(uint32_t*)(player + kEvPlayerProgressionLevel)));
    return true;
}

/* Catch-up grandfather: every season already 12/12 whose ship is not in
 * the real collection gets it (re-)delivered, marker or not. Runs from
 * EventsAfterMissions (mission-list build at load/explore, the same
 * proven call site as the test grants). Idempotent: a present ship is
 * never re-granted or re-equipped; an open season never grants. */
static void EvCatchUpSeasonShips(uintptr_t dm, uintptr_t player)
{
    if (!dm || !player) return;
    for (int season = 0; season < kEvSeasonCount; season++) {
        if (EvWonCount(kEventSeasons[season]) != kEvChallengesPerSeason) continue;
        EvGrantSeasonShip(dm, player, season, "catch-up");
    }
}

/* v38.77 Fase 3 armas (decisoes A-F Joelmir 2026-12-16): catch-up das
 * 11 blueprint restantes com prog=0 -- PROJETO LIBERADO desde o
 * comeco, sem trava de progressao (esforco = escala de pecas
 * 8..22 + ouro so As/Veterano nos drops). Base v38.75 Fase 2:
 * removidas 23 rotas completas chefe/contrato/loja, planos gravados
 * tratados pela migracao EvMigrateWeaponRoutes abaixo. Presenca
 * (qualquer lock) decide: nunca duplica nem rebaixa lock 6; plano
 * presente nunca e tocado aqui. Jogador novo recebe os 11 planos na
 * primeira abertura (declarado); save prog 4 recebe os 6 que faltam.
 * Corre DEPOIS da migracao Fase 2 + excesso F e ANTES da varredura
 * lock/drops; se a migracao ou o F recusarem, o catch-up e saltado
 * nessa abertura (fail-closed, log). */
struct WeaponBpDef { const char* name; uint32_t uid; int prog; int declared; };
static const WeaponBpDef kWeaponBps[] = {
    {"Mine",3267171369u,0,3},
    {"Dismantler_3",3029224472u,0,3},
    {"BurstLaser_3",2612289017u,0,3},
    {"BurstLaser_MK3",3332055006u,0,3},
    {"MachineGun_MK3",2130778134u,0,3},{"AutoCannon_MK1_Fighter",370010972u,0,3},
    {"PlasmaSprayer_MK1_Fighter",3311718013u,0,3},{"Rocket_MK1_Fighter",3451986164u,0,3},
    {"ScatterPlasma_E2017S01",1756054401u,0,3},{"MassDriver_E2017S01",2266333494u,0,3},
    {"BeamLaser_1_event",1195735218u,0,3},
};
/* v38.15 FIX (phone-proven 2026-12-13, wave1 log v38.13): the type
 * argument of proto::messageOfTypeWithUID is the OBJECT TYPE, not the
 * Collection field number. 7166236 is only the data.pdb tag>>3 (the
 * Collection field holding proto.Entity records); messageNameForObjectType
 * has no name for it, collectionFieldForMessageTypeName returns null and
 * the lookup always returned null ("entity nao encontrada", 8/8 absent
 * weapons, grant never fired). The Entity object type is 4416422: every
 * real ObjectRef to an Entity in data.pdb carries type 4416422 (incl.
 * ProgressionReward weaponBlueprints refs to PlasmaFocus_1/Homing_1),
 * the same value the season-ship (bridge) and v38.12 ship-blueprint
 * grants already used. uid stays crc32(_id). */
static constexpr uint32_t kWeaponEntityType = 4416422; /* proto.Entity objectType (ObjectRef type in data.pdb) */

/* v38.18 remocao do plano BurstLaser_LV1 ja gravado (decisao Joelmir
 * 2026-12-13: so a primeira arma sem blueprint, resto blueprint).
 * Mecanismo: cirurgia de bytes na colecao de armas serializada --
 * Collection{1: Embedded{13: weapons}}, Weapon{2: blueprintConfig,
 * 4: lockState, 11: weaponId GUID} (field numbers dos simbolos
 * k*FieldNumber da lib; drops v38.11 ja leem 13/2/4). Remove-se
 * exactamente a entrada field13 cujo weaponId e o GUID da LV1 E
 * lockState==2 (plano; arma possuida lock 6 NUNCA e tocada), todos
 * os outros bytes verbatim (spans crus, sem reconstruir campos).
 * ParseFromArray substitui a mensagem (semantica protobuf: Clear +
 * merge; precedente BpParse nos drops). Verificacao pos-parse antes
 * de gravar: LV1 ausente (findWeapon), BurstLaser_1 presente com o
 * mesmo lock, contagem de armas -1, restantes entradas identicas
 * (multiconjunto de bytes). Falha em qualquer passo: restaura os
 * bytes originais em memoria, nao grava, log fail-closed, retry no
 * proximo load. Pecas ja creditadas sao declaradas no log (nunca
 * apagadas em silencio). Idempotente: ausente = no-op. Corre antes
 * da concessao e dos drops (EventsAfterMissions), por isso drops/
 * docas (so lock 2) deixam de ter a LV1 como destino. */
static constexpr uint32_t kLv1Uid = 890650893u;
static constexpr uint32_t kBurstLaser1Uid = 1598552528u;
static const char* kLv1Guid = "0cd7f455-0c57-452e-813e-c25603ab576c";

struct EvRawField {
    uint32_t number = 0, wire = 0;
    size_t start = 0, end = 0, payload = 0;
    uint64_t value = 0;
    std::string bytes;
};

/* Parse completo com spans crus; false se qualquer campo for invalido
 * ou sobrarem bytes (fail-closed: sem parse total, sem cirurgia). */
static bool EvRawFields(const std::string& b, std::vector<EvRawField>& out)
{
    out.clear();
    size_t i = 0;
    auto varint = [&](uint64_t& v) {
        v = 0;
        int shift = 0;
        while (i < b.size() && shift < 64) {
            const uint8_t c = static_cast<uint8_t>(b[i++]);
            v |= static_cast<uint64_t>(c & 0x7f) << shift;
            if (!(c & 0x80)) return true;
            shift += 7;
        }
        return false;
    };
    while (i < b.size()) {
        EvRawField f;
        f.start = i;
        uint64_t tag = 0;
        if (!varint(tag)) return false;
        f.number = static_cast<uint32_t>(tag >> 3);
        f.wire = static_cast<uint32_t>(tag & 7);
        f.payload = i;
        if (f.wire == 0) {
            if (!varint(f.value)) return false;
        } else if (f.wire == 2) {
            uint64_t len = 0;
            if (!varint(len) || i + len > b.size()) return false;
            f.payload = i;
            f.bytes = b.substr(i, static_cast<size_t>(len));
            i += static_cast<size_t>(len);
        } else if (f.wire == 1) {
            if (i + 8 > b.size()) return false;
            i += 8;
        } else if (f.wire == 5) {
            if (i + 4 > b.size()) return false;
            i += 4;
        } else {
            return false;
        }
        f.end = i;
        out.push_back(std::move(f));
    }
    return i == b.size();
}

static void EvPutVarint(std::string& b, uint64_t v)
{
    while (v >= 0x80) {
        b.push_back(static_cast<char>((v & 0x7f) | 0x80));
        v >>= 7;
    }
    b.push_back(static_cast<char>(v));
}

/* Entradas de arma (bytes crus de cada field13) de uma colecao
 * serializada; false se a estrutura nao for a esperada. */
static bool EvWeaponEntries(const std::string& coll, std::vector<std::string>& entries)
{
    entries.clear();
    std::vector<EvRawField> top;
    if (!EvRawFields(coll, top)) return false;
    for (const EvRawField& t : top) {
        if (t.number != 1 || t.wire != 2) continue;
        std::vector<EvRawField> emb;
        if (!EvRawFields(t.bytes, emb)) return false;
        for (const EvRawField& e : emb)
            if (e.number == 13 && e.wire == 2) entries.push_back(e.bytes);
    }
    return true;
}

static void EvRemoveBurstLaserLv1Blueprint(uintptr_t dm, uintptr_t player)
{
    static bool logged_absent = false;
    if (!dm || !player || !F_ev.find_weapon || !F_ev.serialize || !F_ev.parse ||
        !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices || !F_ev.write_file) return;
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) return;
    using FindFn = uintptr_t (*)(uintptr_t, uint32_t);
    const uintptr_t lv1 = ((FindFn)F_ev.find_weapon)(weapons, kLv1Uid);
    if (!lv1) {
        if (!logged_absent) {
            logged_absent = true;
            glog("blueprint armas: v38.18 BurstLaser_LV1 sem plano na colecao (ausente, nada a remover; concessao retirada, outras 8 evento/starter intactas)");
        }
        return;
    }
    const int lock = *(int*)(lv1 + 0x1c);  /* Weapon.lockState +0x1c (block_bp) */
    if (lock != 2) {
        if (!logged_absent) {
            logged_absent = true;
            glog("blueprint armas: v38.18 BurstLaser_LV1 presente lock %d (nao e plano lock 2) -- NAO removida, posse intacta", lock);
        }
        return;
    }
    const uintptr_t burst1 = ((FindFn)F_ev.find_weapon)(weapons, kBurstLaser1Uid);
    const int burst1_lock = burst1 ? *(int*)(burst1 + 0x1c) : -1;
    using SerializeFn = void (*)(uintptr_t, std::string*);
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    std::string original;
    ((SerializeFn)F_ev.serialize)(weapons, &original);
    std::vector<std::string> before;
    if (original.empty() || !EvWeaponEntries(original, before)) {
        glog("blueprint armas: v38.18 remocao LV1 recusada (colecao nao serializa/parseia, fail-closed)");
        return;
    }
    /* Cirurgia: reconstruir top-level e Embedded com spans crus,
     * saltando so a entrada LV1 lock 2; contar pecas declaradas. */
    std::vector<EvRawField> top;
    if (!EvRawFields(original, top)) return;
    std::string rebuilt;
    int removed = 0;
    long pieces = 0;
    for (const EvRawField& t : top) {
        if (t.number != 1 || t.wire != 2) {
            rebuilt.append(original, t.start, t.end - t.start);
            continue;
        }
        std::vector<EvRawField> emb;
        if (!EvRawFields(t.bytes, emb)) {
            glog("blueprint armas: v38.18 remocao LV1 recusada (Embedded nao parseia, fail-closed)");
            return;
        }
        std::string new_emb;
        for (const EvRawField& e : emb) {
            bool is_lv1 = false;
            if (e.number == 13 && e.wire == 2) {
                std::vector<EvRawField> w;
                if (EvRawFields(e.bytes, w)) {
                    std::string guid;
                    uint64_t wlock = 0;
                    bool has_lock = false;
                    for (const EvRawField& f : w) {
                        if (f.number == 11 && f.wire == 2) guid = f.bytes;
                        if (f.number == 4 && f.wire == 0) { wlock = f.value; has_lock = true; }
                    }
                    if (guid == kLv1Guid)
                        for (const EvRawField& f : w) {
                        if (f.number == 2 && f.wire == 2) {
                            std::vector<EvRawField> cfg;
                            if (EvRawFields(f.bytes, cfg))
                                for (const EvRawField& pc : cfg)
                                    if (pc.number == 6 && pc.wire == 2) {
                                        std::vector<EvRawField> part;
                                        if (EvRawFields(pc.bytes, part))
                                            for (const EvRawField& pf : part)
                                                if (pf.number == 1 && pf.wire == 0)
                                                    pieces += static_cast<long>(pf.value);
                                    }
                        }
                    }
                    is_lv1 = has_lock && wlock == 2 && guid == kLv1Guid;
                }
            }
            if (is_lv1) { removed++; continue; }
            new_emb.append(t.bytes, e.start, e.end - e.start);
        }
        EvPutVarint(rebuilt, (1u << 3) | 2u);
        EvPutVarint(rebuilt, new_emb.size());
        rebuilt += new_emb;
    }
    if (removed != 1) {
        glog("blueprint armas: v38.18 remocao LV1 recusada (%d entradas LV1 lock 2 na cirurgia, esperado 1, fail-closed)", removed);
        return;
    }
    if ((((ParseFn)F_ev.parse)(weapons, rebuilt.data(), static_cast<int>(rebuilt.size())) & 0xff) == 0) {
        ((ParseFn)F_ev.parse)(weapons, original.data(), static_cast<int>(original.size()));
        glog("blueprint armas: v38.18 remocao LV1 parse falhou, colecao original restaurada em memoria");
        return;
    }
    /* Verificacao pos-parse, antes de gravar. */
    std::string after_bytes;
    ((SerializeFn)F_ev.serialize)(weapons, &after_bytes);
    std::vector<std::string> after;
    const uintptr_t lv1_after = ((FindFn)F_ev.find_weapon)(weapons, kLv1Uid);
    const uintptr_t burst1_after = ((FindFn)F_ev.find_weapon)(weapons, kBurstLaser1Uid);
    const int burst1_lock_after = burst1_after ? *(int*)(burst1_after + 0x1c) : -1;
    bool entries_ok = EvWeaponEntries(after_bytes, after) && after.size() + 1 == before.size();
    if (entries_ok) {
        std::vector<std::string> want = before, got = after;
        std::sort(want.begin(), want.end());
        std::sort(got.begin(), got.end());
        /* want sem exactamente uma entrada LV1 == got */
        size_t i = 0, j = 0;
        int skipped = 0;
        entries_ok = true;
        while (i < want.size() && j < got.size()) {
            if (want[i] == got[j]) { i++; j++; }
            else if (skipped == 0) { skipped++; i++; }
            else { entries_ok = false; break; }
        }
        if (entries_ok && !(j == got.size() && i + (skipped ? 0 : 1) == want.size()))
            entries_ok = false;
    }
    if (lv1_after || burst1_lock_after != burst1_lock || !entries_ok) {
        ((ParseFn)F_ev.parse)(weapons, original.data(), static_cast<int>(original.size()));
        glog("blueprint armas: v38.18 remocao LV1 verificacao falhou (lv1=%p burst1 lock %d->%d entradas %zu->%zu ok=%d), original restaurada, sem gravar",
             (void*)lv1_after, burst1_lock, burst1_lock_after, before.size(), after.size(), entries_ok ? 1 : 0);
        return;
    }
    using SetStateFn = void (*)(uintptr_t, int);
    ((SetStateFn)F_ev.set_state)(dm, 5);
    const bool saved = EvSaveCollections(dm, player, ships, weapons, devices);
    if (!saved) {
        ((ParseFn)F_ev.parse)(weapons, original.data(), static_cast<int>(original.size()));
        glog("blueprint armas: v38.18 plano BurstLaser_LV1 removido em memoria mas save FALHOU, original restaurada, retry proximo load");
        return;
    }
    logged_absent = true;
    glog("blueprint armas: v38.18 plano BurstLaser_LV1 (lock 2, %ld peca(s) creditada(s) declarada(s)) REMOVIDO da colecao e gravado; BurstLaser_1 lock %d intacta, %zu->%zu armas, drops/docas sem destino LV1",
         pieces, burst1_lock, before.size(), after.size());
}

/* v38.75 Fase 2 armas (decisoes A/B/C aprovadas Joelmir 2026-12-16):
 * migracao dos planos lock 2 das 23 armas que sairam do catch-up
 * (19 chefe + trio contrato PlasmaFocus_1/Rocket_1/BeamLaser_3 +
 * BurstLaser_1 inicial). As outras 15 sem-blueprint (AutoLaser_2 +
 * 14 loja) ficam fora: nunca estiveram no catch-up e nao tem
 * recompensa weaponBlueprints viva nos dados (censo data-v38.74.pdb,
 * so COMPLETE loja/PL/debug), logo lock 2 nao pode existir por via
 * viva. Condicao cumprida = evento que concede a completa presente
 * em Player.progressionEventIds (PLxx exacto, *_Killed das 10
 * so-projeto apos edicao de dados Fase 2, shop-* das 3 duplicadas
 * compradas; BurstLaser_1 inicial sempre). Promocao/concessao pela
 * addUniqueWeapon nativa (simbolo resolvido no binario real,
 * 0x13ae8f5, 24 bytes: find-or-create unico + has-bit 0x08 +
 * lockState=6 em +0x1c, verificado por desmontagem Thumb e gemea
 * addUniqueShip ja provada). Remocao generaliza a cirurgia v38.18
 * (so lock 2, lock 6 nunca tocado, spans crus, verificacao
 * pos-parse, fail-closed com restauro). Compensacao em creditos =
 * preco de montagem (Blueprint completionPrice, campo 4156349 do
 * pdb = bp_items_358.inc, cruzado 23/23) x pecas encontradas
 * (capadas por peca) / pecas necessarias (campo 2710060), teto
 * preco cheio, arredondamento ao inteiro mais proximo; MT gasto
 * em pecas NAO volta (declarado). Anomalias dos dados declaradas:
 * ScatterPlasma_1 needed 0/0/0 (razao 0 sem pecas, 1 com pecas),
 * BurstLaser_1/BeamLaser_3 preco 0 (compensacao 0). Idempotente
 * sem marcador: compensacao so nasce na transicao do plano;
 * segunda abertura encontra completa/ausente e paga 0. Save
 * falhado restaura colecao+creditos em memoria e tenta no
 * proximo load (janela de escrita parcial entre ficheiros e a
 * mesma do padrao v38.18/EvSaveCollections, declarada). Corre no
 * sanitize ANTES de BeRaiseEvents/drops e outra vez em
 * EventsAfterMissions ANTES do catch-up (segunda chamada e no-op
 * se a primeira gravou). Sem hook novo. */
struct WeaponMigDef {
    const char* name;
    uint32_t uid;
    const char* guid;
    const char* event;     /* evento que concede a completa */
    const char* alt_event; /* shop-* duplicada comprada, ou nullptr */
    int32_t price;         /* completionPrice creditos (pdb) */
    const char* part_guid[3];
    int needed[3];
};
static const WeaponMigDef kWeaponMig[] = {
    {"BurstLaser_1",1598552528u,"57118fdf-94ff-4fe1-b436-381c2933ede6","PL00 - ProgressionEvent - PlayerStart","PlayerStart",0,
     {"d0cc5ceb-c42e-431c-90dd-c2fce85055fe","878a663f-ecd9-449f-b155-952e12213fc1","7b975836-638b-45c5-adb3-ff340b83ccc0"},{2,1,1}},
    {"ScatterPlasma_1",4166587024u,"0a917f16-7e15-43f8-9c59-f93fce0889ff","PL01 - ProgressionEvent - Vh'arusTengs",nullptr,600,
     {"f0640b2d-a3da-411a-abcf-194ff3e61c2e","391af88c-1af1-4d13-a99c-29e503f3c8b1","52b8d5ab-1676-4448-a0e7-e6bb310fb78d"},{0,0,0}},
    {"PlasmaFocus_1",376200671u,"488d96b0-b16c-4009-937a-6ba3452d50f4","PL02 - ProgressionEvent - Contract01_A01",nullptr,1500,
     {"c996fc46-f338-4648-bd06-4e8a84d7b4e7","1355d7c1-b139-4360-9272-4e5c60c8f8e3","b2e88db5-8e5f-4cc1-86d5-ba76aca7d0c5"},{76,31,16}},
    {"Homing_1",3597100206u,"33e86598-dd74-460e-bb3c-1bc78b5cdce0","PL02 - ProgressionEvent - ReidSladek",nullptr,2800,
     {"4e39e2d8-40fa-4c60-af64-205f01ffe72b","c5c8d42b-dbeb-4753-bb6f-9a8728177b59","eb87c53e-e469-4ddb-a82d-0aa6ff6f710a"},{7,3,2}},
    {"MassDriver_1",2182325242u,"4ba2328c-02ca-47a0-800f-94e46ea22da1","PL05 - ProgressionEvent - Sh'Orhn",nullptr,1900,
     {"2794e5d1-a581-41e5-a328-99d311e3e01d","fb89ee59-371c-4d1f-a21f-ef7a3b0d262e","45bbae10-c7f5-4f77-b949-3ffd36fecd34"},{36,14,4}},
    {"Rocket_1",4121328106u,"cebe2431-4327-4d19-9998-cf07db0f9e02","PL06 - ProgressionEvent - Contract03_A01",nullptr,15000,
     {"c5dbeb89-36e5-4746-b6e2-afd36af5e8cf","e96172f1-f471-4c47-b69e-b641d82f5b41","e6454949-e33b-457e-a002-25c16cf95f04"},{35,14,7}},
    {"BeamLaser_3",2675303283u,"c1d90959-5691-4bfc-9838-b638101e356e","PL10 - ProgressionEvent - Contract05_A01","shop-Prog07_ShipWeapon_TheVosskElite",0,
     {"e9e6816b-2b63-4194-b9f9-3038af8f661e","ca4a3674-d124-4d08-a130-788a464e5c04","bbf0fae4-3ae6-4b99-b1a0-872312eeef07"},{1,1,1}},
    {"Cluster_1",3338908094u,"5f44cbb9-4f0b-475f-997c-0598dae246f1","PL12 - ProgressionEvent - Ica'brn",nullptr,9800,
     {"4dbecf28-bdc7-4dcc-b812-5628f99eb755","bbd8509f-75dd-450c-9ee0-a7ee9d5457f1","7623fdc3-0c49-4e97-8ea4-2b25309987e5"},{31,13,7}},
    {"PlasmaBlast_3",2483523700u,"c890854b-e597-4fda-8b56-8dee1419153f","PL14 - ProgressionEvent - TsunKha","shop-Prog11_ShipWeapon_BlastToThePast",3000,
     {"cd5e2d2f-1bc2-4efb-854d-f530e70c1d0e","85abdb01-a043-4ce5-be58-b9a648d6375a","59f3752a-7be5-46c8-bf74-d25868ecf1f2"},{100,29,7}},
    {"Slowdown_1",3063626816u,"f96dfe1a-e2cc-4b3b-b01d-40b7160db3bf","PL15 - ProgressionEvent - T'hebuk",nullptr,18800,
     {"dd518661-3db6-48bf-a8e5-f2e185e3cb3f","b5d79076-f69a-4940-835b-81b8d3f1467e","ce9ec7e8-b8aa-45a1-bfc0-b9784818dde0"},{46,19,10}},
    {"Dismantler_1",1793409469u,"8f55cfd5-9cf4-4f6f-b42c-efa004a7ae27","PL17 - ProgressionEvent - Nheeta",nullptr,3800,
     {"e2c1fab4-de8c-41c0-8574-a0aa3ea0eb6c","135e6696-5ad8-430a-b6ce-0c1b145e5f0f","3c8a38fc-cec4-44e9-a985-14d39460d4d8"},{98,40,20}},
    {"Railgun_3",2605317880u,"acf7c041-2286-4baa-b247-08776b008a22","PL19 - ProgressionEvent - Mudshark","shop-Prog05_ShipWeapon_BigBadBeauties",1500,
     {"05482303-356a-413a-b3e2-06f32f49b8ce","1fa2a8d6-e84e-46fb-a4a0-0c3398235bc6","325c3a62-524b-4dca-805a-80c73abc518c"},{1,1,1}},
    {"HuntDown_1",2043010147u,"17f0922d-9d42-418e-bf95-a8f3ffb367e1","PL20 - ProgressionEvent - JadenThee",nullptr,21200,
     {"2141b52a-6352-40f6-a887-c9d757906f69","7fb74853-397a-41e4-9447-d59ac6d5e73c","ca9898da-2a02-4723-a72f-939654d69700"},{40,16,8}},
    {"AutoLaser_1",1155100012u,"732eb161-924e-4a50-83c9-4c78eef2b1d3","Trim_Under_Boss_01_Killed",nullptr,1200,
     {"90b2e694-a321-440b-a8f7-076d4a662e78","deb6231b-a30b-4e58-9fa4-0460bc4fc74e","a576d8f3-6f3a-4825-9ffb-145c468276e3"},{56,23,12}},
    {"BeamLaser_1",3898951782u,"a453cc22-80d1-4f7b-b71e-491bd2f973c8","Porros_Helper_Boss_02_Killed",nullptr,1900,
     {"7f2236df-f4cc-4fab-bac6-3e8127ef01c9","b9852654-781f-4635-8d2b-1e35cb0cbf79","f7074985-f075-45af-b95c-0499b3c08956"},{57,23,12}},
    {"PlasmaBlast_1",2812760082u,"aa62b929-9a16-4518-b22f-ac00fb44f87d","Porros_Helper_Boss_09_Killed",nullptr,1500,
     {"59a68c9d-2a06-4ca5-afe3-a17632e87b88","276aa814-5db3-4c6b-8e8d-1e0f60c0ebb2","3c164ac0-45b2-463e-bc64-d69160cdc099"},{66,27,14}},
    {"Railgun_1",1379623653u,"3126ca32-93b3-446b-bb2c-b92e75001ac1","Porros_Under_Boss_02_Killed",nullptr,2200,
     {"dda15e75-1c6c-426b-81dc-3dcbce96f1a6","1f286684-859d-4ca0-89ff-e9221317da11","5d849173-1fa3-4b1b-b836-e5e72092b78e"},{87,35,18}},
    {"Turretschreck_1",4166009148u,"7fbd07b3-dfae-41e0-98ed-3b6175f143fc","Trim_Under_Boss_03_Killed",nullptr,10900,
     {"f1cfa380-c103-4c27-a443-379b1a6bfebf","7de954b5-bed5-42d9-b80f-585cd8998e34","a19c876f-46c3-4ef3-ae7e-5fef1b69dd7b"},{57,23,12}},
    {"BurstLaser_2",3022303747u,"1c339e97-ee08-482c-93d9-7aa955f61348","Porros_Helper_Boss_08_Killed",nullptr,1700,
     {"c7fbee5a-607d-4051-8bcd-c82c00a75745","25e514da-d2d2-4394-982f-b183ed688c18","f5252211-97d6-4643-9a60-a780db7547e1"},{95,38,19}},
    {"PlasmaBlast_2",509467879u,"1e06d11f-f882-4698-9ebc-11366de4ccda","Porros_Helper_Boss_06_Killed",nullptr,1600,
     {"02c3aabb-4f84-49c3-93c9-64d759df2b6d","c4e49878-fb92-4931-9bf7-b99885c5d25b","b18e5819-8fd4-4ca1-bdc3-d9b91e13e3c8"},{77,31,16}},
    {"ScatterPlasma_3",1127958796u,"52758e49-4bea-42c4-8906-d570c7fce170","Rigent_Vortex_Under_Boss_01_Killed",nullptr,3000,
     {"590608f2-7f51-4631-a6c5-dcfd23e4dc2e","6561b7c2-fbbc-45f2-9c8d-96bcfd5679c6","18c32680-00f6-4982-9a79-947b8ce84d28"},{45,18,9}},
    {"PlasmaFocus_3",1167041866u,"1f746e0a-f93a-4fc0-82ba-d3c342b608b4","Rigent_Vortex_Helper_Boss_02_Killed",nullptr,2500,
     {"b009093c-d833-4afe-9e46-70b20ffb45bd","ed1774f3-9975-4489-8ccd-9281d8d50ba8","bd1ece7a-5449-486b-980c-5c2e41b7479a"},{45,18,9}},
    {"AutoLaser_3",4091513600u,"0880dc2c-a634-43bb-ae70-5f8db4f8ce4d","Rigent_Vortex_Helper_Boss_01_Killed",nullptr,2000,
     {"b6ef84b3-9eaa-48f5-8941-d32236c33503","d34d539e-480f-4fae-8180-fc0bd7a0972d","1354a086-500a-4fa5-9be6-f30736c21c7f"},{45,18,9}},
};

static bool EvMigPlayerHasEvent(uintptr_t player, const char* name)
{
    if (!player || !name) return false;
    const uintptr_t elems = *(uintptr_t*)(player + 0xc0);  /* progressionEventIds */
    const uintptr_t n = *(uintptr_t*)(player + 0xc0 + 4);
    for (uintptr_t i = 0; elems && i < n && i < 65536; i++) {
        const uintptr_t e = *(uintptr_t*)(elems + 4 * i);
        if (e && ReadStdString(e) == name) return true;
    }
    return false;
}

struct EvMigAction {
    const WeaponMigDef* def = nullptr;
    bool condition = false;
    bool promote = false;      /* addUniqueWeapon (plano lock 2 ou ausente) */
    bool absent_grant = false; /* promote sem entrada previa: +1 entrada */
    int remove_entries = 0;    /* entradas lock 2 removidas por cirurgia */
    long found[3] = {0, 0, 0};
    long found_total = 0;
    long needed_total = 0;
    int64_t compensation = 0;
    int expected_lock = -1; /* 6 completa presente, -1 ausente */
};

static bool EvMigrateWeaponRoutes(uintptr_t dm, uintptr_t player, const char* context)
{
    static bool running = false;
    static bool logged_clean = false;
    static int fail_logs = 0;
    if (running) return false;
    if (!dm || !player || !F_ev.add_weapon || !F_ev.find_weapon ||
        !F_ev.message_of_type || !F_ev.serialize || !F_ev.parse ||
        !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices || !F_ev.write_file) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("migracao armas v38.76: recusada (%s, funcoes nao resolvidas addUniqueWeapon=%p, fail-closed, planos intactos, retry proximo load)",
                 context, (void*)F_ev.add_weapon);
        }
        return false;
    }
    if (*(uintptr_t*)(dm + kEvDmPlayer) != player) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("migracao armas v38.76: recusada (%s, player nao confere com dm+0x84, fail-closed)", context);
        }
        return false;
    }
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) return false;
    running = true;
    using SerializeFn = void (*)(uintptr_t, std::string*);
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    using FindFn = uintptr_t (*)(uintptr_t, uint32_t);
    std::string original;
    ((SerializeFn)F_ev.serialize)(weapons, &original);
    std::vector<std::string> before;
    if (original.empty() || !EvWeaponEntries(original, before)) {
        running = false;
        if (fail_logs < 4) {
            fail_logs++;
            glog("migracao armas v38.76: recusada (%s, colecao nao serializa/parseia, fail-closed)", context);
        }
        return false;
    }
    /* Classificar entradas por GUID; entrada nao parseavel = fail-closed
     * total (nao da para saber se e arma migraavel). */
    struct EntryInfo { std::string guid; long lock = -1; long pieces[3] = {0, 0, 0}; };
    std::vector<EntryInfo> entries(before.size());
    for (size_t i = 0; i < before.size(); i++) {
        std::vector<EvRawField> w;
        if (!EvRawFields(before[i], w)) {
            running = false;
            glog("migracao armas v38.76: recusada (%s, entrada %zu nao parseia, fail-closed)", context, i);
            return false;
        }
        for (const EvRawField& f : w) {
            if (f.number == 11 && f.wire == 2) entries[i].guid = f.bytes;
            if (f.number == 4 && f.wire == 0) entries[i].lock = static_cast<long>(f.value);
        }
    }
    std::vector<EvMigAction> actions;
    std::vector<char> remove_mark(before.size(), 0);
    int skipped_other_lock = 0;
    for (const WeaponMigDef& def : kWeaponMig) {
        std::vector<size_t> mine;
        for (size_t i = 0; i < entries.size(); i++)
            if (entries[i].guid == def.guid) mine.push_back(i);
        const bool condition = def.uid == kBurstLaser1Uid ||
                               EvMigPlayerHasEvent(player, def.event) ||
                               (def.alt_event && EvMigPlayerHasEvent(player, def.alt_event));
        if (mine.empty()) {
            if (condition) {
                EvMigAction a;
                a.def = &def; a.condition = true; a.promote = true; a.absent_grant = true; a.expected_lock = 6;
                actions.push_back(a);
            }
            continue;
        }
        bool has2 = false, has6 = false, other = false;
        for (size_t i : mine) {
            if (entries[i].lock == 2) has2 = true;
            else if (entries[i].lock == 6) has6 = true;
            else other = true;
        }
        if (other) {
            skipped_other_lock++;
            glog("migracao armas v38.76: %s lock nao 2/6 presente, intocada + log (condicao=%d)", def.name, condition ? 1 : 0);
            continue;
        }
        if (has6 && !has2) continue;  /* completa: intocada */
        if (!has2) continue;
        /* Pecas das entradas lock 2 (BlueprintConfig{6:{1:amountFound,
         * 2:blueprintPartId}}), somadas e capadas por peca. */
        EvMigAction a;
        a.def = &def; a.condition = condition;
        bool bad = false;
        for (size_t i : mine) {
            if (entries[i].lock != 2) continue;
            std::vector<EvRawField> w;
            if (!EvRawFields(before[i], w)) { bad = true; break; }
            for (const EvRawField& f : w) {
                if (f.number != 2 || f.wire != 2) continue;
                std::vector<EvRawField> cfg;
                if (!EvRawFields(f.bytes, cfg)) { bad = true; break; }
                for (const EvRawField& pc : cfg) {
                    if (pc.number != 6 || pc.wire != 2) continue;
                    std::vector<EvRawField> part;
                    if (!EvRawFields(pc.bytes, part)) { bad = true; break; }
                    /* v38.76 correcao (log telefone v38.75: BeamLaser_1
                     * recusada): BlueprintPartConfig.amountFound (campo 1)
                     * AUSENTE = 0, formato real provado no binario --
                     * SerializeWithCachedSizesToArray 0x172124b so escreve
                     * o campo 1 com has-bit 0x1; applyCacheData (criacao
                     * do plano) liga so o has-bit 0x2 do blueprintPartId;
                     * rewardBlueprintPart liga 0x1 ao incrementar. Peca
                     * nunca recebida serializa sem campo 1. A v38.75
                     * exigia has_amount e recusava a migracao inteira.
                     * Fail-closed mantido para o desconhecido: campo
                     * estranho/duplicado na peca, part_id ausente ou fora
                     * das 3 pecas da arma, amount > 100000. */
                    uint64_t amount = 0;
                    std::string part_id;
                    bool has_amount = false, has_id = false;
                    for (const EvRawField& pf : part) {
                        if (pf.number == 1 && pf.wire == 0 && !has_amount) { amount = pf.value; has_amount = true; }
                        else if (pf.number == 2 && pf.wire == 2 && !has_id) { part_id = pf.bytes; has_id = true; }
                        else { bad = true; break; }
                    }
                    if (bad) break;
                    int slot = -1;
                    for (int j = 0; j < 3; j++)
                        if (has_id && part_id == def.part_guid[j]) slot = j;
                    if (slot < 0 || amount > 100000) { bad = true; break; }
                    a.found[slot] += static_cast<long>(amount);  /* amount ausente = 0 */
                }
                if (bad) break;
            }
            if (bad) break;
        }
        if (bad) {
            running = false;
            glog("migracao armas v38.76: recusada (%s, pecas de %s nao parseiam, fail-closed, nada tocado)", context, def.name);
            return false;
        }
        long capped = 0;
        for (int j = 0; j < 3; j++) {
            a.found_total += a.found[j];
            a.needed_total += def.needed[j];
            capped += a.found[j] < def.needed[j] ? a.found[j] : def.needed[j];
        }
        if (a.needed_total > 0)
            a.compensation = (static_cast<int64_t>(def.price) * capped + a.needed_total / 2) / a.needed_total;
        else
            a.compensation = a.found_total > 0 ? def.price : 0;  /* ScatterPlasma_1 needed 0 */
        if (a.compensation > def.price) a.compensation = def.price;
        if (a.compensation < 0) a.compensation = 0;
        /* Remover lock 2, excepto manter uma para promocao no lugar
         * quando condicao cumprida e ainda nao ha completa. */
        bool kept_one = false;
        for (size_t i : mine) {
            if (entries[i].lock != 2) continue;
            if (condition && !has6 && !kept_one) { kept_one = true; continue; }
            remove_mark[i] = 1;
            a.remove_entries++;
        }
        a.promote = condition && !has6;
        a.expected_lock = (a.promote || has6) ? 6 : -1;
        actions.push_back(a);
    }
    if (actions.empty()) {
        running = false;
        if (!logged_clean) {
            logged_clean = true;
            glog("migracao armas v38.76: varredura limpa (%s, 23 armas, 0 transicoes, %d outro-lock intocada(s), compensacao 0, idempotente)",
                 context, skipped_other_lock);
        }
        return true;
    }
    const uint64_t credits_before = *(uint64_t*)(player + kEvPlayerCredits);
    const uint32_t hasbits_before = *(uint32_t*)(player + kEvPlayerHasBits);
    auto restore = [&]() {
        ((ParseFn)F_ev.parse)(weapons, original.data(), static_cast<int>(original.size()));
        *(uint64_t*)(player + kEvPlayerCredits) = credits_before;
        *(uint32_t*)(player + kEvPlayerHasBits) = hasbits_before;
        using SetStateFn = void (*)(uintptr_t, int);
        ((SetStateFn)F_ev.set_state)(dm, 4);
        running = false;
    };
    using SetStateFn = void (*)(uintptr_t, int);
    ((SetStateFn)F_ev.set_state)(dm, 5);
    int removed_total = 0;
    for (char m : remove_mark) removed_total += m ? 1 : 0;
    if (removed_total > 0) {
        std::vector<EvRawField> top;
        if (!EvRawFields(original, top)) { restore(); return false; }
        std::string rebuilt;
        size_t entry_idx = 0;
        int removed = 0;
        bool bad = false;
        for (const EvRawField& t : top) {
            if (t.number != 1 || t.wire != 2) {
                rebuilt.append(original, t.start, t.end - t.start);
                continue;
            }
            std::vector<EvRawField> emb;
            if (!EvRawFields(t.bytes, emb)) { bad = true; break; }
            std::string new_emb;
            for (const EvRawField& e : emb) {
                if (e.number == 13 && e.wire == 2) {
                    if (entry_idx < remove_mark.size() && remove_mark[entry_idx]) {
                        removed++;
                        entry_idx++;
                        continue;
                    }
                    entry_idx++;
                }
                new_emb.append(t.bytes, e.start, e.end - e.start);
            }
            EvPutVarint(rebuilt, (1u << 3) | 2u);
            EvPutVarint(rebuilt, new_emb.size());
            rebuilt += new_emb;
        }
        if (bad || removed != removed_total || entry_idx != before.size() ||
            (((ParseFn)F_ev.parse)(weapons, rebuilt.data(), static_cast<int>(rebuilt.size())) & 0xff) == 0) {
            glog("migracao armas v38.76: cirurgia recusada (%s, removidas %d/%d, original restaurada, sem gravar)", context, removed, removed_total);
            restore();
            return false;
        }
        /* Verificacao pos-parse antes de promover/gravar: restantes
         * identicas (multiconjunto), contagem exacta. */
        std::string after_bytes;
        ((SerializeFn)F_ev.serialize)(weapons, &after_bytes);
        std::vector<std::string> after;
        bool ok = EvWeaponEntries(after_bytes, after) &&
                  after.size() + static_cast<size_t>(removed_total) == before.size();
        if (ok) {
            std::vector<std::string> want;
            for (size_t i = 0; i < before.size(); i++)
                if (!remove_mark[i]) want.push_back(before[i]);
            std::sort(want.begin(), want.end());
            std::sort(after.begin(), after.end());
            ok = want == after;
        }
        if (!ok) {
            glog("migracao armas v38.76: verificacao pos-cirurgia falhou (%s), original restaurada, sem gravar", context);
            restore();
            return false;
        }
    }
    int absent_grants = 0;
    int64_t total_compensation = 0;
    for (const EvMigAction& a : actions) {
        total_compensation += a.compensation;
        if (!a.promote) continue;
        if (a.absent_grant) absent_grants++;
        const uintptr_t service = dm + kEvBrokerMissionService + kEvDmBroker;
        const uintptr_t data = *(uintptr_t*)(service + kEvServiceData);
        const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;
        using MessageOfTypeFn = uintptr_t (*)(uintptr_t, int, uint32_t);
        const uintptr_t entity = proto ? ((MessageOfTypeFn)F_ev.message_of_type)(proto, kWeaponEntityType, a.def->uid) : 0;
        if (!entity) {
            glog("migracao armas v38.76: %s entity nao encontrada (uid %u), migracao inteira restaurada, retry proximo load", a.def->name, a.def->uid);
            restore();
            return false;
        }
        using AddFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t);
        const uintptr_t added = ((AddFn)F_ev.add_weapon)(service, entity, weapons);
        const uintptr_t now = ((FindFn)F_ev.find_weapon)(weapons, a.def->uid);
        const int lock = now ? *(int*)(now + 0x1c) : -1;
        if (!added || !now || lock != 6) {
            glog("migracao armas v38.76: %s addUniqueWeapon falhou (added=%p lock=%d), migracao inteira restaurada, retry proximo load",
                 a.def->name, (void*)added, lock);
            restore();
            return false;
        }
    }
    /* Verificacao final de estados + contagem antes de gravar. */
    {
        std::string final_bytes;
        ((SerializeFn)F_ev.serialize)(weapons, &final_bytes);
        std::vector<std::string> final_entries;
        bool ok = EvWeaponEntries(final_bytes, final_entries) &&
                  final_entries.size() == before.size() - static_cast<size_t>(removed_total) +
                                              static_cast<size_t>(absent_grants);
        for (const EvMigAction& a : actions) {
            if (!ok) break;
            const uintptr_t now = ((FindFn)F_ev.find_weapon)(weapons, a.def->uid);
            const int lock = now ? *(int*)(now + 0x1c) : -1;
            if (a.expected_lock == 6) ok = now && lock == 6;
            else ok = !now;
        }
        if (!ok) {
            glog("migracao armas v38.76: verificacao final falhou (%s, entradas %zu->%zu removidas %d concessoes %d), original restaurada, sem gravar",
                 context, before.size(), final_entries.size(), removed_total, absent_grants);
            restore();
            return false;
        }
    }
    if (total_compensation > 0) {
        *(uint64_t*)(player + kEvPlayerCredits) = credits_before + static_cast<uint64_t>(total_compensation);
        *(uint32_t*)(player + kEvPlayerHasBits) = hasbits_before | kEvCreditsHasBit;
    }
    const bool saved = EvSaveCollections(dm, player, ships, weapons, devices);
    if (!saved) {
        glog("migracao armas v38.76: save FALHOU (%s, %zu transicao(oes), compensacao %lld nao paga), original restaurada em memoria, retry proximo load, sem perda",
             context, actions.size(), static_cast<long long>(total_compensation));
        restore();
        return false;
    }
    running = false;
    logged_clean = true;
    for (const EvMigAction& a : actions) {
        glog("migracao armas v38.76: %s %s condicao=%d pecas %ld/%ld preco %d compensacao %lld creditos (MT nao devolve)",
             a.def->name,
             a.absent_grant ? "ausente->completa concedida" :
             a.promote ? "plano lock 2->completa promovida" :
             a.expected_lock == 6 ? "duplicada lock2 removida, completa lock6 intacta" :
                           "plano lock 2 removido sem condicao",
             a.condition ? 1 : 0, a.found_total, a.needed_total, a.def->price,
             static_cast<long long>(a.compensation));
    }
    glog("migracao armas v38.76: %zu transicao(oes) gravada(s) (%s), compensacao total %lld creditos (saldo %lld->%lld), entradas %zu->%zu, segunda abertura paga 0",
         actions.size(), context, static_cast<long long>(total_compensation),
         static_cast<long long>(credits_before),
         static_cast<long long>(credits_before + static_cast<uint64_t>(total_compensation)),
         before.size(), before.size() - static_cast<size_t>(removed_total) + static_cast<size_t>(absent_grants));
    return true;
}

/* v38.77 Fase 3 excesso F (decisao F Joelmir): needed novo menor por
 * tier so pode deixar excesso em Kat. (92->11), XCY (48->10) e
 * BurstLaser_3 (124->17); Mine/Disseminador/Dismantler nunca excedem
 * por vias legitimas. Cap por tier + compensacao em creditos
 * proporcional ao retirado com teto no custo de montagem novo
 * (comp = min(custo, custo x E / needed_velho_total), arredondado;
 * MT gasto em pecas nao volta, declarado). As 5 starter tinham 3
 * slots bronze (needed somado 6) que passam a bronze/prata/ouro:
 * somar found e redistribuir bronze->prata->ouro ate ao needed novo
 * preserva total/esforco (6/6 fraca -> 5/1/0, faltam 1 prata + 1
 * ouro), sem compensacao porque nada se perde.
 * A redistribuicao starter NAO e idempotente (progresso legitimo
 * bronze 3 + prata 1 somaria 4 -> bronze 4 + prata 0, roubava a
 * prata), por isso corre UMA vez com marcador em ficheiro proprio
 * junto ao save (bridge_fase3_excesso_<player>.txt, padrao
 * test-grant; nunca o EvState, que um rollback reescreveria sem o
 * campo), escrito DEPOIS da gravação das colecoes ter sucesso -- e
 * tambem quando a varredura ja esta limpa sem mudancas, senao um
 * starter [4,0,0] sem marcador seria redistribuido depois de ganhar
 * prata legitima. Marcador perdido -> redistribuicao repete (so
 * morde com prata/ouro legitimo e bronze incompleto); save antigo
 * restaurado com marcador presente -> redistribuicao saltada (cap
 * por tier continua a correr). Backup deve incluir a pasta userdata
 * inteira. O cap nao-starter e idempotente sozinho.
 * Ambito: entradas lock 2/3 das 11; lock 6 intocado (ja e dele),
 * outro lock intocado + log, ausente intocado (catch-up concede ja
 * com needed novo e 0 pecas). Cirurgia de bytes generalizando a da
 * migracao Fase 2: spans crus fora das pecas alteradas, amountFound
 * ausente = 0 (licao v38.76), amount novo 0 escreve-se ausente
 * (formato peca nunca recebida), >0 presente. Fail-closed total:
 * entrada nao parseavel, peca com campo estranho/duplicado, partId
 * ausente/desconhecido/duplicado, amount > 100000, config duplicada
 * ou duas entradas lock 2/3 da mesma arma -> recusa tudo, nada
 * tocado, retry proximo load. Corre nos dois sitios da migracao
 * (sanitize + EventsAfterMissions), DEPOIS da migracao Fase 2 e
 * ANTES do catch-up/varredura lock/drops; conjuntos disjuntos (as
 * 11 nao estao em kWeaponMig). Retorna false em recusa: o chamador
 * salta catch-up+varredura nessa abertura. */
static std::string EvFase3MarkerPath(uintptr_t player)
{
    const std::string dir = BridgeSaveDir();
    if (dir.empty()) return {};
    std::string id = EvPlayerId(player);
    if (id.empty()) id = "default";
    for (char& ch : id)
        if (!isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
    return dir + "bridge_fase3_excesso_" + id + ".txt";
}

struct EvFase3Action {
    const Fase3WeaponDef* def = nullptr;
    size_t entry_idx = 0;
    long lock = -1;
    long before[3] = {0, 0, 0};
    long after[3] = {0, 0, 0};
    bool present_slot[3] = {false, false, false};
    int64_t compensation = 0;
    bool changed = false;
};

/* Parse estrito das pecas de uma entrada lock 2/3 das 11.
 * false = desconhecido, fail-closed. */
static bool EvFase3ParseParts(const std::string& entry, const Fase3WeaponDef& def,
                              long found[3], bool present_slot[3])
{
    found[0] = found[1] = found[2] = 0;
    present_slot[0] = present_slot[1] = present_slot[2] = false;
    std::vector<EvRawField> w;
    if (!EvRawFields(entry, w)) return false;
    int n_config = 0;
    for (const EvRawField& f : w) {
        if (f.number != 2) continue;
        if (f.wire != 2) return false;
        n_config++;
        if (n_config > 1) return false;
        std::vector<EvRawField> cfg;
        if (!EvRawFields(f.bytes, cfg)) return false;
        for (const EvRawField& pc : cfg) {
            if (pc.number != 6) continue;
            if (pc.wire != 2) return false;
            std::vector<EvRawField> part;
            if (!EvRawFields(pc.bytes, part)) return false;
            uint64_t amount = 0;
            std::string part_id;
            bool has_amount = false, has_id = false;
            for (const EvRawField& pf : part) {
                if (pf.number == 1 && pf.wire == 0 && !has_amount) { amount = pf.value; has_amount = true; }
                else if (pf.number == 2 && pf.wire == 2 && !has_id) { part_id = pf.bytes; has_id = true; }
                else return false;
            }
            int slot = -1;
            for (int j = 0; j < 3; j++)
                if (has_id && part_id == def.part_guid[j]) slot = j;
            if (slot < 0 || amount > 100000 || present_slot[slot]) return false;
            present_slot[slot] = true;
            found[slot] = static_cast<long>(amount); /* amount ausente = 0 */
        }
    }
    return true;
}

/* Reconstruir uma entrada com amounts novos: spans crus em tudo o
 * resto, so as pecas alteradas sao reescritas (amount 0 = campo 1
 * ausente; slot ausente com amount novo > 0 ganha entrada nova). */
static bool EvFase3RebuildEntry(const std::string& entry, const EvFase3Action& a,
                                std::string& out)
{
    const Fase3WeaponDef& def = *a.def;
    std::vector<EvRawField> w;
    if (!EvRawFields(entry, w)) return false;
    out.clear();
    bool saw_config = false;
    auto put_part = [&](std::string& cfg, int slot) {
        std::string part;
        if (a.after[slot] > 0) {
            EvPutVarint(part, (1u << 3) | 0u);
            EvPutVarint(part, static_cast<uint64_t>(a.after[slot]));
        }
        EvPutVarint(part, (2u << 3) | 2u);
        EvPutVarint(part, std::string(def.part_guid[slot]).size());
        part += def.part_guid[slot];
        EvPutVarint(cfg, (6u << 3) | 2u);
        EvPutVarint(cfg, part.size());
        cfg += part;
    };
    for (const EvRawField& f : w) {
        if (f.number != 2 || f.wire != 2) {
            out.append(entry, f.start, f.end - f.start);
            continue;
        }
        saw_config = true;
        std::vector<EvRawField> cfg;
        if (!EvRawFields(f.bytes, cfg)) return false;
        std::string new_cfg;
        bool seen_slot[3] = {false, false, false};
        for (const EvRawField& pc : cfg) {
            if (pc.number != 6 || pc.wire != 2) {
                new_cfg.append(f.bytes, pc.start, pc.end - pc.start);
                continue;
            }
            std::vector<EvRawField> part;
            if (!EvRawFields(pc.bytes, part)) return false;
            std::string part_id;
            for (const EvRawField& pf : part)
                if (pf.number == 2 && pf.wire == 2) part_id = pf.bytes;
            int slot = -1;
            for (int j = 0; j < 3; j++)
                if (part_id == def.part_guid[j]) slot = j;
            if (slot < 0) return false;
            seen_slot[slot] = true;
            if (a.after[slot] == a.before[slot])
                new_cfg.append(f.bytes, pc.start, pc.end - pc.start);
            else
                put_part(new_cfg, slot);
        }
        for (int j = 0; j < 3; j++)
            if (!seen_slot[j] && a.after[j] > 0) put_part(new_cfg, j);
        EvPutVarint(out, (2u << 3) | 2u);
        EvPutVarint(out, new_cfg.size());
        out += new_cfg;
    }
    if (!saw_config) {
        std::string new_cfg;
        for (int j = 0; j < 3; j++)
            if (a.after[j] > 0) put_part(new_cfg, j);
        if (!new_cfg.empty()) {
            EvPutVarint(out, (2u << 3) | 2u);
            EvPutVarint(out, new_cfg.size());
            out += new_cfg;
        }
    }
    return true;
}

static bool EvFase3Excess(uintptr_t dm, uintptr_t player, const char* context)
{
    static bool running = false;
    static bool logged_clean = false;
    static int fail_logs = 0;
    if (running) return false;
    if (!dm || !player || !F_ev.find_weapon || !F_ev.serialize || !F_ev.parse ||
        !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices || !F_ev.write_file) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("fase3 excesso: recusado (%s, funcoes nao resolvidas, fail-closed, nada tocado, retry proximo load)", context);
        }
        return false;
    }
    if (*(uintptr_t*)(dm + kEvDmPlayer) != player) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("fase3 excesso: recusado (%s, player nao confere com dm+0x84, fail-closed)", context);
        }
        return false;
    }
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) return false;
    const std::string marker_path = EvFase3MarkerPath(player);
    bool marker_present = false;
    if (!marker_path.empty()) {
        FILE* mf = fopen(marker_path.c_str(), "r");
        if (mf) { marker_present = true; fclose(mf); }
    }
    running = true;
    using SerializeFn = void (*)(uintptr_t, std::string*);
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    std::string original;
    ((SerializeFn)F_ev.serialize)(weapons, &original);
    std::vector<std::string> before;
    if (original.empty() || !EvWeaponEntries(original, before)) {
        running = false;
        if (fail_logs < 4) {
            fail_logs++;
            glog("fase3 excesso: recusado (%s, colecao nao serializa/parseia, fail-closed)", context);
        }
        return false;
    }
    struct EntryInfo { std::string guid; long lock = -1; int n_guid = 0; int n_lock = 0; };
    std::vector<EntryInfo> entries(before.size());
    for (size_t i = 0; i < before.size(); i++) {
        std::vector<EvRawField> w;
        if (!EvRawFields(before[i], w)) {
            running = false;
            glog("fase3 excesso: recusado (%s, entrada %zu nao parseia, fail-closed, nada tocado)", context, i);
            return false;
        }
        for (const EvRawField& f : w) {
            if (f.number == 11 && f.wire == 2) { entries[i].guid = f.bytes; entries[i].n_guid++; }
            if (f.number == 4 && f.wire == 0) { entries[i].lock = static_cast<long>(f.value); entries[i].n_lock++; }
        }
    }
    std::vector<EvFase3Action> actions;
    int other_lock = 0, owned = 0, absent = 0;
    for (int di = 0; di < kFase3Count; di++) {
        const Fase3WeaponDef& def = kFase3Weapons[di];
        std::vector<size_t> mine;
        for (size_t i = 0; i < entries.size(); i++)
            if (entries[i].guid == def.guid) mine.push_back(i);
        if (mine.empty()) { absent++; continue; }
        int n_plan = 0;
        for (size_t i : mine) {
            if (entries[i].lock == 2 || entries[i].lock == 3) n_plan++;
            else if (entries[i].lock == 6) owned++;
            else other_lock++;
        }
        if (n_plan == 0) {
            if (!marker_present)
                glog("fase3 excesso: %s presente sem plano lock 2/3 (lock6/outro), intocada (%s)", def.name, context);
            continue;
        }
        if (n_plan > 1) {
            running = false;
            glog("fase3 excesso: recusado (%s, %s com %d entradas lock 2/3 duplicadas, fail-closed, nada tocado)", context, def.name, n_plan);
            return false;
        }
        size_t idx = mine[0];
        for (size_t i : mine)
            if (entries[i].lock == 2 || entries[i].lock == 3) idx = i;
        if (entries[idx].n_guid != 1 || entries[idx].n_lock != 1) {
            running = false;
            glog("fase3 excesso: recusado (%s, %s guid/lock duplicado na entrada, fail-closed, nada tocado)", context, def.name);
            return false;
        }
        EvFase3Action a;
        a.def = &def;
        a.entry_idx = idx;
        a.lock = entries[idx].lock;
        if (!EvFase3ParseParts(before[idx], def, a.before, a.present_slot)) {
            running = false;
            glog("fase3 excesso: recusado (%s, pecas de %s nao parseiam, fail-closed, nada tocado)", context, def.name);
            return false;
        }
        long excess = 0;
        if (def.starter && !marker_present) {
            long total = a.before[0] + a.before[1] + a.before[2];
            long left = total;
            for (int j = 0; j < 3; j++) {
                a.after[j] = left < def.needed_new[j] ? left : def.needed_new[j];
                left -= a.after[j];
            }
            excess = left; /* >0 so se total acima do needed novo total */
        } else {
            for (int j = 0; j < 3; j++) {
                a.after[j] = a.before[j] < def.needed_new[j] ? a.before[j] : def.needed_new[j];
                excess += a.before[j] - a.after[j];
            }
        }
        if (excess > 0) {
            const long needed_old_total = (long)def.needed_old[0] + def.needed_old[1] + def.needed_old[2];
            if (needed_old_total > 0)
                a.compensation = (static_cast<int64_t>(def.cost_new) * excess + needed_old_total / 2) / needed_old_total;
            if (a.compensation > def.cost_new) a.compensation = def.cost_new;
            if (a.compensation < 0) a.compensation = 0;
        }
        a.changed = a.after[0] != a.before[0] || a.after[1] != a.before[1] ||
                    a.after[2] != a.before[2] || a.compensation > 0;
        actions.push_back(a);
    }
    int64_t total_compensation = 0;
    int n_changed = 0;
    for (const EvFase3Action& a : actions) {
        total_compensation += a.compensation;
        if (a.changed) n_changed++;
    }
    auto write_marker = [&]() {
        if (marker_present) return;
        FILE* mf = marker_path.empty() ? nullptr : fopen(marker_path.c_str(), "w");
        if (!mf) {
            glog("fase3 excesso: AVISO marcador nao gravado (%s), redistribuicao starter pode repetir no proximo load", marker_path.c_str());
            return;
        }
        fprintf(mf, "fase3_excesso=1\ncontext=%s\ntransicoes=%d\ncompensacao=%lld\n",
                context, n_changed, static_cast<long long>(total_compensation));
        fclose(mf);
        marker_present = true;
        glog("fase3 excesso: marcador gravado %s (redistribuicao starter uma so vez)", marker_path.c_str());
    };
    if (n_changed == 0) {
        /* Varredura limpa: marcador grava-se na mesma (ver cabecalho). */
        write_marker();
        running = false;
        if (!logged_clean) {
            logged_clean = true;
            glog("fase3 excesso: varredura limpa (%s, 11 armas, %zu plano(s) lock 2/3, %d lock6, %d outro-lock, %d ausente(s), 0 transicoes, compensacao 0, marcador %s, idempotente)",
                 context, actions.size(), owned, other_lock, absent,
                 marker_present ? "presente" : "AUSENTE");
        }
        return true;
    }
    const uint64_t credits_before = *(uint64_t*)(player + kEvPlayerCredits);
    const uint32_t hasbits_before = *(uint32_t*)(player + kEvPlayerHasBits);
    auto restore = [&]() {
        ((ParseFn)F_ev.parse)(weapons, original.data(), static_cast<int>(original.size()));
        *(uint64_t*)(player + kEvPlayerCredits) = credits_before;
        *(uint32_t*)(player + kEvPlayerHasBits) = hasbits_before;
        using SetStateFn = void (*)(uintptr_t, int);
        ((SetStateFn)F_ev.set_state)(dm, 4);
        running = false;
    };
    /* Cirurgia: reconstruir top/Embedded com spans crus, substituindo
     * so as entradas alteradas das 11. */
    std::vector<std::string> rebuilt_entries = before;
    for (const EvFase3Action& a : actions) {
        if (!a.changed) continue;
        if (!EvFase3RebuildEntry(before[a.entry_idx], a, rebuilt_entries[a.entry_idx])) {
            running = false;
            glog("fase3 excesso: recusado (%s, reconstrucao de %s falhou, fail-closed, nada tocado)", context, a.def->name);
            return false;
        }
    }
    std::vector<EvRawField> top;
    if (!EvRawFields(original, top)) { running = false; return false; }
    std::string rebuilt;
    size_t entry_idx = 0;
    bool bad = false;
    for (const EvRawField& t : top) {
        if (t.number != 1 || t.wire != 2) {
            rebuilt.append(original, t.start, t.end - t.start);
            continue;
        }
        std::vector<EvRawField> emb;
        if (!EvRawFields(t.bytes, emb)) { bad = true; break; }
        std::string new_emb;
        for (const EvRawField& e : emb) {
            if (e.number == 13 && e.wire == 2) {
                if (entry_idx >= rebuilt_entries.size()) { bad = true; break; }
                const std::string& entry = rebuilt_entries[entry_idx++];
                EvPutVarint(new_emb, (13u << 3) | 2u);
                EvPutVarint(new_emb, entry.size());
                new_emb += entry;
            } else {
                new_emb.append(t.bytes, e.start, e.end - e.start);
            }
        }
        if (bad) break;
        EvPutVarint(rebuilt, (1u << 3) | 2u);
        EvPutVarint(rebuilt, new_emb.size());
        rebuilt += new_emb;
    }
    using SetStateFn = void (*)(uintptr_t, int);
    ((SetStateFn)F_ev.set_state)(dm, 5);
    if (bad || entry_idx != before.size() ||
        (((ParseFn)F_ev.parse)(weapons, rebuilt.data(), static_cast<int>(rebuilt.size())) & 0xff) == 0) {
        glog("fase3 excesso: cirurgia recusada (%s, original restaurada, sem gravar)", context);
        restore();
        return false;
    }
    /* Verificacao pos-parse antes de gravar: contagem igual, entradas
     * nao alteradas identicas (multiconjunto), amounts/lock das
     * alteradas exactos. */
    {
        std::string after_bytes;
        ((SerializeFn)F_ev.serialize)(weapons, &after_bytes);
        std::vector<std::string> after_entries;
        bool ok = EvWeaponEntries(after_bytes, after_entries) &&
                  after_entries.size() == before.size();
        if (ok) {
            std::vector<char> is_changed(before.size(), 0);
            for (const EvFase3Action& a : actions)
                if (a.changed) is_changed[a.entry_idx] = 1;
            std::vector<std::string> want, got;
            for (size_t i = 0; i < before.size(); i++)
                if (!is_changed[i]) want.push_back(before[i]);
            /* got: entradas apos que nao sao uma das alteradas (por
             * guid+lock das alteradas); contagem tem de fechar. */
            std::vector<char> after_used(after_entries.size(), 0);
            for (const EvFase3Action& a : actions) {
                if (!ok || !a.changed) continue;
                bool found = false;
                for (size_t i = 0; i < after_entries.size() && !found; i++) {
                    if (after_used[i]) continue;
                    std::vector<EvRawField> w;
                    if (!EvRawFields(after_entries[i], w)) continue;
                    std::string guid;
                    long lock = -1;
                    for (const EvRawField& f : w) {
                        if (f.number == 11 && f.wire == 2) guid = f.bytes;
                        if (f.number == 4 && f.wire == 0) lock = static_cast<long>(f.value);
                    }
                    if (guid != a.def->guid || lock != a.lock) continue;
                    long found_amounts[3];
                    bool present_slot[3];
                    if (!EvFase3ParseParts(after_entries[i], *a.def, found_amounts, present_slot)) continue;
                    if (found_amounts[0] == a.after[0] && found_amounts[1] == a.after[1] &&
                        found_amounts[2] == a.after[2]) {
                        after_used[i] = 1;
                        found = true;
                    }
                }
                ok = found;
            }
            if (ok) {
                for (size_t i = 0; i < after_entries.size(); i++)
                    if (!after_used[i]) got.push_back(after_entries[i]);
                std::sort(want.begin(), want.end());
                std::sort(got.begin(), got.end());
                ok = want == got;
            }
        }
        if (!ok) {
            glog("fase3 excesso: verificacao pos-cirurgia falhou (%s), original restaurada, sem gravar", context);
            restore();
            return false;
        }
    }
    if (total_compensation > 0) {
        *(uint64_t*)(player + kEvPlayerCredits) = credits_before + static_cast<uint64_t>(total_compensation);
        *(uint32_t*)(player + kEvPlayerHasBits) = hasbits_before | kEvCreditsHasBit;
    }
    const bool saved = EvSaveCollections(dm, player, ships, weapons, devices);
    if (!saved) {
        glog("fase3 excesso: save FALHOU (%s, %d transicao(oes), compensacao %lld nao paga, marcador nao gravado), original restaurada em memoria, retry proximo load, sem perda",
             context, n_changed, static_cast<long long>(total_compensation));
        restore();
        return false;
    }
    running = false;
    logged_clean = true;
    for (const EvFase3Action& a : actions) {
        if (!a.changed && marker_present) continue;
        glog("fase3 excesso: %s lock %ld pecas %ld/%ld/%ld -> %ld/%ld/%ld (needed novo %d/%d/%d, %s, compensacao %lld creditos, MT nao devolve)",
             a.def->name, a.lock, a.before[0], a.before[1], a.before[2],
             a.after[0], a.after[1], a.after[2],
             a.def->needed_new[0], a.def->needed_new[1], a.def->needed_new[2],
             a.def->starter && !marker_present ? "redistribuicao starter bronze->prata->ouro" : "cap por tier",
             static_cast<long long>(a.compensation));
    }
    glog("fase3 excesso: %d transicao(oes) gravada(s) (%s), compensacao total %lld creditos (saldo %lld->%lld), entradas %zu, segunda abertura paga 0",
         n_changed, context, static_cast<long long>(total_compensation),
         static_cast<long long>(credits_before),
         static_cast<long long>(credits_before + static_cast<uint64_t>(total_compensation)),
         before.size());
    write_marker();
    return true;
}

static void EvGrantWeaponBlueprints(uintptr_t dm, uintptr_t player)
{
    if (!dm || !player || !F_ev.add_weapon_bp || !F_ev.find_weapon ||
        !F_ev.message_of_type || !F_ev.serialize || !F_ev.write_file ||
        !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices) return;
    const int prog = static_cast<int>(*(uint32_t*)(player + kEvPlayerProgressionLevel));
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) return;
    using FindFn = uintptr_t (*)(uintptr_t, uint32_t);
    int granted = 0;
    for (const WeaponBpDef& w : kWeaponBps) {
        if (prog < w.prog) continue;
        if (((FindFn)F_ev.find_weapon)(weapons, w.uid)) continue; /* presente: idempotente */
        const uintptr_t service = dm + kEvBrokerMissionService + kEvDmBroker;
        const uintptr_t data = *(uintptr_t*)(service + kEvServiceData);
        const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;
        using MessageOfTypeFn = uintptr_t (*)(uintptr_t, int, uint32_t);
        const uintptr_t entity = proto ? ((MessageOfTypeFn)F_ev.message_of_type)(proto, kWeaponEntityType, w.uid) : 0;
        if (!entity) { glog("blueprint armas: %s entity nao encontrada (type %u uid %u), sem concessao", w.name, kWeaponEntityType, w.uid); continue; }
        using SetStateFn = void (*)(uintptr_t, int);
        ((SetStateFn)F_ev.set_state)(dm, 5);
        using AddFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t);
        const uintptr_t added = ((AddFn)F_ev.add_weapon_bp)(service, entity, weapons);
        const uintptr_t now = ((FindFn)F_ev.find_weapon)(weapons, w.uid);
        const int lock = now ? *(int*)(now + 0x1c) : -1;
        if (!added || !now) {
            ((SetStateFn)F_ev.set_state)(dm, 4);
            glog("blueprint armas: %s addUniqueWeaponBlueprint falhou prog %d, sem concessao", w.name, prog);
            continue;
        }
        const bool saved = EvSaveCollections(dm, player, ships, weapons, devices);
        if (!saved) { glog("blueprint armas: %s plano lock %d em memoria mas save FALHOU prog %d, retry proximo load", w.name, lock, prog); continue; }
        granted++;
        glog("blueprint armas: plano %s concedido lock %d 0 pecas prog %d>=%d (projeto liberado Fase 3 v38.77, sem trava de progressao) save ok", w.name, lock, prog, w.prog);
    }
    if (granted) glog("blueprint armas: %d plano(s) concedido(s) prog %d, visiveis hangar/drop contrato/docas", granted, prog);
}

/* v38.12 blueprint naves: concessao hibrida aprovada pelo Joelmir
 * (PLANO-BLUEPRINT-NAVES.md opcao B). Boss provado: Moornta<-Tengs
 * (confirmado dados bridge), Shamash<-Sh'Gaal (confirmado externo);
 * catch-up por ESTADO (evento Killed em Player.progressionEventIds
 * +0xc0, nomes provados no log de informantes), nunca pelo evento de
 * morte: save que ja matou recebe ao abrir/mapa, plano presente e
 * no-op (Moornta do Joelmir: pecas preservadas). Trava de progressao
 * DECLARADA NAO-original nas 8 sem boss provado (mapeamento era
 * servidor), criterio classe/pecas/custo: Scout cedo, Fighter meio,
 * Gunship/Betty tarde. So entidades _0_T0; outras familias seguem
 * concessao inteira loja/season/pacote/caixa, placeholder 999 nao
 * vira farm. Presenca (qualquer lock, findShip) decide: nunca
 * duplica nem rebaixa lock 6. K'ssshar Ka: peca unica x27 era stash
 * de exploracao, fora da tabela de drops; conversao declarada
 * NAO-original via entrada sintetica em blueprint_parts.inc (bronze)
 * para drop de contrato + destino nas docas, plano nao morto. */
struct ShipBpDef { const char* name; uint32_t uid; int prog; const char* boss_event; int declared; };
static const ShipBpDef kShipBps[] = {
    {"Moornta",1821734081u,-1,"Trim_Helper_Boss_04_Killed",0},
    {"Shamash",1128542338u,-1,"Trim_Big_Boss_Killed",0},
    {"Na'takath",1017835612u,5,nullptr,1},
    {"Argus",1131285285u,7,nullptr,1},
    {"Styx",1572464065u,10,nullptr,1},
    {"AtaunoRheep",736043442u,13,nullptr,1},
    {"Shaan'ra-grth",3305884787u,16,nullptr,1},
    {"Nestaar",4291794213u,19,nullptr,1},
    {"K'sssharKa",3020631563u,22,nullptr,1},
    /* v38.87: BettyII fora (pronta na loja 150 MT, sem trava PL25;
     * migracao EvMigrateBettyPronta trata plano gravado). */
};
static constexpr uint32_t kShipEntityType = 4416422; /* events_data.inc ship_type, census v38.12 */
static constexpr uintptr_t kEvPlayerEventIds = 0xc0;  /* Player.progressionEventIds */
static bool EvBossKilled(uintptr_t player, const char* event_name)
{
    const uintptr_t elems = *(uintptr_t*)(player + kEvPlayerEventIds);
    const uintptr_t n = *(uintptr_t*)(player + kEvPlayerEventIds + 4);
    for (uintptr_t i = 0; elems && i < n && i < 4096; i++) {
        const uintptr_t e = *(uintptr_t*)(elems + 4 * i);
        if (e && ReadStdString(e) == event_name) return true;
    }
    return false;
}
static void EvGrantShipBlueprints(uintptr_t dm, uintptr_t player)
{
    if (!dm || !player || !F_ev.add_ship_bp || !F_ev.find_ship ||
        !F_ev.message_of_type || !F_ev.serialize || !F_ev.write_file ||
        !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices) return;
    const int prog = static_cast<int>(*(uint32_t*)(player + kEvPlayerProgressionLevel));
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) return;
    using FindFn = uintptr_t (*)(uintptr_t, uint32_t);
    int granted = 0;
    for (const ShipBpDef& w : kShipBps) {
        const bool due = w.boss_event ? EvBossKilled(player, w.boss_event) : prog >= w.prog;
        if (!due) continue;
        if (((FindFn)F_ev.find_ship)(ships, w.uid)) continue; /* presente: no-op, pecas preservadas */
        const uintptr_t service = dm + kEvBrokerMissionService + kEvDmBroker;
        const uintptr_t data = *(uintptr_t*)(service + kEvServiceData);
        const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;
        using MessageOfTypeFn = uintptr_t (*)(uintptr_t, int, uint32_t);
        const uintptr_t entity = proto ? ((MessageOfTypeFn)F_ev.message_of_type)(proto, kShipEntityType, w.uid) : 0;
        if (!entity) { glog("blueprint naves: %s entity nao encontrada (type %u uid %u), sem concessao", w.name, kShipEntityType, w.uid); continue; }
        using SetStateFn = void (*)(uintptr_t, int);
        ((SetStateFn)F_ev.set_state)(dm, 5);
        using AddFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t);
        const uintptr_t added = ((AddFn)F_ev.add_ship_bp)(service, entity, ships);
        const uintptr_t now = ((FindFn)F_ev.find_ship)(ships, w.uid);
        const int lock = now ? *(int*)(now + 0x48) : -1;  /* Ship.lockState +0x48 (v35) */
        if (!added || !now) {
            ((SetStateFn)F_ev.set_state)(dm, 4);
            glog("blueprint naves: %s addUniqueShipBlueprint falhou prog %d, sem concessao", w.name, prog);
            continue;
        }
        const bool saved = EvSaveCollections(dm, player, ships, weapons, devices);
        if (!saved) { glog("blueprint naves: %s plano lock %d em memoria mas save FALHOU prog %d, retry proximo load", w.name, lock, prog); continue; }
        granted++;
        glog("blueprint naves: plano %s concedido lock %d 0 pecas prog %d (%s) save ok", w.name, lock, prog,
             w.boss_event ? "boss provado catch-up estado" : "trava declarada NAO-original");
    }
    if (granted) glog("blueprint naves: %d plano(s) concedido(s) prog %d, visiveis hangar/drop contrato/docas", granted, prog);
}

/* v38.87 Betty II pronta na loja 150 MT (decisoes Joelmir
 * 2026-12-16: pronta ja, 150 MT, sem trava PL25, compensacao
 * proporcional, build sozinha sobre v38.86). Migracao no primeiro
 * arranque, antes de catch-up/contratos/docas/loja (sanitize +
 * EventsAfterMissions, segunda chamada no-op), fail-closed
 * tudo-ou-nada, idempotente por ESTADO gravado (sem marcador em
 * ficheiro que possa dessincronizar de um save restaurado: a
 * compensacao so nasce na transicao do plano, segunda abertura
 * paga 0; padrao migracao armas v38.76):
 *  - sem plano/sem nave: nada, oferta visivel (save do Joelmir);
 *  - plano lock 2/3 sem pecas: plano removido, 0 creditos;
 *  - plano com k de 170 pecas (100/50/20, capadas por slot):
 *    plano removido, round(32900 x k/170) creditos, teto 32900;
 *    amountFound ausente = 0 so com partId conhecido (licao
 *    v38.76); MT gasto em pecas/docas NAO devolve (declarado);
 *  - ja montada qualquer tier (lock 6): nave/tier/niveis/
 *    equipamento intactos, sem pagar 150; evento da loja
 *    shop-Ship_Shop_BettyII marcado em Player.progressionEventIds
 *    (campo 28, cirurgia de bytes do Player, sem add() nativo que
 *    re-concederia a T0) para a oferta sumir/recusar sem debito;
 *    plano sobressalente ao lado compensa as pecas e sai;
 *  - inconsistente (lock estranho, peca desconhecida/duplicada,
 *    amount > 100000, entrada nao parseavel): recusa tudo, nada
 *    tocado, oferta escondida (BettyMigrationBlocked) ate resolver,
 *    tenta no proximo arranque.
 * Cirurgia de bytes padrao v38.18/v38.76/v38.81: Collection{1:
 * Embedded{11: Ship{5: blueprintConfig, 8: lockState, 22: shipId
 * GUID}}}, BlueprintConfig{6:{1: amountFound, 2: blueprintPartId}}.
 * Verificacao pos-parse antes de gravar (restantes entradas
 * multiconjunto identico, estados Betty exactos, evento exacto);
 * save falhado restaura colecao+player+creditos em memoria.
 * Rollback v38.86 depois de migrar/comprar so com backup (a v38.86
 * recriaria o plano PL25 e nao conhece a oferta/evento); antes do
 * primeiro arranque, rollback seguro. Sem hook novo (134). */
static const char* kBettyShopEvent = "shop-Ship_Shop_BettyII";
static const char* kBettyTierGuids[] = {
    "02c33078-1926-47d2-9485-5b202d07c971",  /* Retro_0_T0 */
    "328358bd-b006-502e-ba18-ae9aaae3c1a3",  /* T1 */
    "0652a1bd-9922-5d77-b4a2-0061c497ceff",  /* T2 */
    "8d5ab2e0-81e6-5665-9be8-d9c1f4aa9c28",  /* T3 */
    "320b49ca-a0f5-54a2-9bef-913c3b314179",  /* T4 */
    "344469ec-a519-510c-9801-a2d8cbab4e20",  /* T5 */
    "56bfff75-90fd-59de-9deb-1eade088c48a",  /* T6 */
};
static const char* kBettyPartGuids[3] = {
    "5b265f6d-6097-46fc-9288-75188d033212",  /* bronze 100 */
    "ea6c74f0-7c8f-4efa-bc34-cc0137999a85",  /* prata 50 */
    "705aa46d-aefb-488e-bb7a-5a9b0f3f338f",  /* ouro 20 */
};
static const int kBettyPartNeeded[3] = {100, 50, 20};
static bool g_betty_migration_blocked = true;  /* fail-closed ate provar */
bool BettyMigrationBlocked() { return g_betty_migration_blocked; }

static bool BettyIsTierGuid(const std::string& guid)
{
    for (const char* g : kBettyTierGuids)
        if (guid == g) return true;
    return false;
}

/* Entradas Ship (bytes crus Embedded campo 11); false = estrutura
 * inesperada (fail-closed: nao da para saber se ha Betty). */
static bool BettyShipEntries(const std::string& coll,
                             std::vector<std::string>& entries)
{
    entries.clear();
    std::vector<EvRawField> top;
    if (!EvRawFields(coll, top)) return false;
    for (const EvRawField& t : top) {
        if (t.number != 1 || t.wire != 2) continue;
        std::vector<EvRawField> emb;
        if (!EvRawFields(t.bytes, emb)) return false;
        for (const EvRawField& e : emb)
            if (e.number == 11 && e.wire == 2) entries.push_back(e.bytes);
    }
    return true;
}

static bool EvMigrateBettyPronta(uintptr_t dm, uintptr_t player,
                                 const char* context)
{
    static bool running = false;
    static bool logged_clean = false;
    static int fail_logs = 0;
    if (running) return false;
    if (!dm || !player || !F_ev.serialize || !F_ev.parse ||
        !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices || !F_ev.write_file ||
        *(uintptr_t*)(dm + kEvDmPlayer) != player) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("betty v38.87: migracao recusada (%s, dm/player/funcoes nao conferem, fail-closed, oferta escondida, retry proximo load)",
                 context);
        }
        return false;
    }
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) return false;
    running = true;
    using SerializeFn = void (*)(uintptr_t, std::string*);
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    using SetStateFn = void (*)(uintptr_t, int);
    std::string original, player_original;
    ((SerializeFn)F_ev.serialize)(ships, &original);
    ((SerializeFn)F_ev.serialize)(player, &player_original);
    std::vector<std::string> before;
    if (original.empty() || player_original.empty() ||
        !BettyShipEntries(original, before)) {
        running = false;
        if (fail_logs < 4) {
            fail_logs++;
            glog("betty v38.87: migracao recusada (%s, colecao/player nao serializa/parseia, fail-closed, nada tocado)",
                 context);
        }
        return false;
    }
    /* Classificar entradas Betty por GUID+lock; pecas dos planos. */
    std::vector<char> remove_mark(before.size(), 0);
    long found[3] = {0, 0, 0};
    int plan_entries = 0, owned_entries = 0;
    bool bad = false;
    const char* bad_why = "";
    for (size_t i = 0; i < before.size() && !bad; i++) {
        std::vector<EvRawField> ship;
        if (!EvRawFields(before[i], ship)) { bad = true; bad_why = "entrada nao parseia"; break; }
        std::string guid;
        int guid_count = 0;
        long lock = -1;
        int lock_count = 0;
        for (const EvRawField& f : ship) {
            if (f.number == 22 && f.wire == 2) { guid = f.bytes; guid_count++; }
            if (f.number == 8 && f.wire == 0) { lock = static_cast<long>(f.value); lock_count++; }
        }
        if (!BettyIsTierGuid(guid)) continue;
        if (guid_count != 1 || lock_count != 1) { bad = true; bad_why = "guid/lock duplicado ou ausente"; break; }
        if (lock == 6) { owned_entries++; continue; }
        if (lock != 2 && lock != 3) { bad = true; bad_why = "lock estranho"; break; }
        plan_entries++;
        remove_mark[i] = 1;
        bool seen_slot[3] = {false, false, false};
        int config_count = 0;
        for (const EvRawField& f : ship) {
            if (f.number != 5 || f.wire != 2) continue;
            config_count++;
            std::vector<EvRawField> cfg;
            if (!EvRawFields(f.bytes, cfg)) { bad = true; bad_why = "config nao parseia"; break; }
            for (const EvRawField& pc : cfg) {
                if (pc.number != 6 || pc.wire != 2) continue;
                std::vector<EvRawField> part;
                if (!EvRawFields(pc.bytes, part)) { bad = true; bad_why = "peca nao parseia"; break; }
                uint64_t amount = 0;
                std::string part_id;
                bool has_amount = false, has_id = false;
                for (const EvRawField& pf : part) {
                    if (pf.number == 1 && pf.wire == 0 && !has_amount) { amount = pf.value; has_amount = true; }
                    else if (pf.number == 2 && pf.wire == 2 && !has_id) { part_id = pf.bytes; has_id = true; }
                    else { bad = true; bad_why = "campo estranho/duplicado na peca"; break; }
                }
                if (bad) break;
                int slot = -1;
                for (int j = 0; j < 3; j++)
                    if (has_id && part_id == kBettyPartGuids[j]) slot = j;
                if (slot < 0 || amount > 100000) { bad = true; bad_why = "partId desconhecido ou amount absurdo"; break; }
                if (seen_slot[slot]) { bad = true; bad_why = "slot de peca duplicado"; break; }
                seen_slot[slot] = true;
                found[slot] += static_cast<long>(amount);  /* ausente = 0 */
            }
            if (bad) break;
        }
        if (config_count > 1) { bad = true; bad_why = "config duplicada"; }
    }
    if (bad) {
        running = false;
        g_betty_migration_blocked = true;
        if (fail_logs < 4) {
            fail_logs++;
            glog("betty v38.87: migracao recusada (%s, %s, fail-closed, nada tocado, oferta escondida, retry proximo load)",
                 context, bad_why);
        }
        return false;
    }
    long capped = 0, found_total = 0;
    for (int j = 0; j < 3; j++) {
        found_total += found[j];
        capped += found[j] < kBettyPartNeeded[j] ? found[j] : kBettyPartNeeded[j];
    }
    const int64_t compensation =
        plan_entries ? (32900LL * capped + 85) / 170 : 0;
    const bool has_event = EvMigPlayerHasEvent(player, kBettyShopEvent);
    const bool mark_event = owned_entries > 0 && !has_event;
    if (plan_entries == 0 && !mark_event) {
        running = false;
        g_betty_migration_blocked = false;
        if (!logged_clean) {
            logged_clean = true;
            glog("betty v38.87: varredura limpa (%s, %zu naves, plano %d montada %d evento-loja %s, compensacao 0, oferta Ship_Shop_BettyII 150 MT %s, idempotente)",
                 context, before.size(), plan_entries, owned_entries,
                 has_event ? "presente" : "ausente",
                 owned_entries ? "escondida (ja possuida)" : "visivel");
        }
        return true;
    }
    const uint64_t credits_before = *(uint64_t*)(player + kEvPlayerCredits);
    const uint32_t hasbits_before = *(uint32_t*)(player + kEvPlayerHasBits);
    auto restore = [&]() {
        ((ParseFn)F_ev.parse)(ships, original.data(),
                              static_cast<int>(original.size()));
        ((ParseFn)F_ev.parse)(player, player_original.data(),
                              static_cast<int>(player_original.size()));
        *(uint64_t*)(player + kEvPlayerCredits) = credits_before;
        *(uint32_t*)(player + kEvPlayerHasBits) = hasbits_before;
        ((SetStateFn)F_ev.set_state)(dm, 4);
        g_betty_migration_blocked = true;
        running = false;
    };
    ((SetStateFn)F_ev.set_state)(dm, 5);
    if (plan_entries > 0) {
        std::vector<EvRawField> top;
        if (!EvRawFields(original, top)) { restore(); return false; }
        std::string rebuilt;
        size_t entry_idx = 0;
        int removed = 0;
        bool rebuild_bad = false;
        for (const EvRawField& t : top) {
            if (t.number != 1 || t.wire != 2) {
                rebuilt.append(original, t.start, t.end - t.start);
                continue;
            }
            std::vector<EvRawField> emb;
            if (!EvRawFields(t.bytes, emb)) { rebuild_bad = true; break; }
            std::string new_emb;
            for (const EvRawField& e : emb) {
                if (e.number == 11 && e.wire == 2) {
                    if (entry_idx < remove_mark.size() && remove_mark[entry_idx]) {
                        removed++;
                        entry_idx++;
                        continue;
                    }
                    entry_idx++;
                }
                new_emb.append(t.bytes, e.start, e.end - e.start);
            }
            EvPutVarint(rebuilt, (1u << 3) | 2u);
            EvPutVarint(rebuilt, new_emb.size());
            rebuilt += new_emb;
        }
        if (rebuild_bad || removed != plan_entries ||
            entry_idx != before.size() ||
            (((ParseFn)F_ev.parse)(ships, rebuilt.data(),
                                   static_cast<int>(rebuilt.size())) & 0xff) == 0) {
            glog("betty v38.87: cirurgia recusada (%s, removidos %d/%d, original restaurada, sem gravar)",
                 context, removed, plan_entries);
            restore();
            return false;
        }
        std::string after_bytes;
        ((SerializeFn)F_ev.serialize)(ships, &after_bytes);
        std::vector<std::string> after;
        bool ok = BettyShipEntries(after_bytes, after) &&
                  after.size() + static_cast<size_t>(plan_entries) == before.size();
        if (ok) {
            std::vector<std::string> want;
            for (size_t i2 = 0; i2 < before.size(); i2++)
                if (!remove_mark[i2]) want.push_back(before[i2]);
            std::sort(want.begin(), want.end());
            std::sort(after.begin(), after.end());
            ok = want == after;
        }
        if (!ok) {
            glog("betty v38.87: verificacao pos-cirurgia falhou (%s), original restaurada, sem gravar",
                 context);
            restore();
            return false;
        }
    }
    if (mark_event) {
        std::string new_player = player_original;
        EvPutVarint(new_player, (28u << 3) | 2u);  /* progressionEventIds */
        EvPutVarint(new_player, strlen(kBettyShopEvent));
        new_player += kBettyShopEvent;
        if ((((ParseFn)F_ev.parse)(player, new_player.data(),
                                   static_cast<int>(new_player.size())) & 0xff) == 0 ||
            !EvMigPlayerHasEvent(player, kBettyShopEvent)) {
            glog("betty v38.87: marcar evento-loja falhou (%s), original restaurada, sem gravar",
                 context);
            restore();
            return false;
        }
    }
    if (compensation > 0) {
        *(uint64_t*)(player + kEvPlayerCredits) =
            credits_before + static_cast<uint64_t>(compensation);
        *(uint32_t*)(player + kEvPlayerHasBits) = hasbits_before | kEvCreditsHasBit;
    }
    if (!EvSaveCollections(dm, player, ships, weapons, devices)) {
        glog("betty v38.87: save FALHOU (%s, plano %d pecas %ld/170 compensacao %lld nao paga), original restaurada em memoria, retry proximo load, sem perda",
             context, plan_entries, capped,
             static_cast<long long>(compensation));
        restore();
        return false;
    }
    running = false;
    logged_clean = true;
    g_betty_migration_blocked = false;
    glog("betty v38.87: migracao gravada (%s, plano removido %d pecas %ld/%ld capadas %ld/170 compensacao %lld creditos saldo %lld->%lld MT nao devolve, montada %d intacta evento-loja %s, entradas %zu->%zu, segunda abertura paga 0)",
         context, plan_entries, found_total, 170L, capped,
         static_cast<long long>(compensation),
         static_cast<long long>(credits_before),
         static_cast<long long>(credits_before +
                                static_cast<uint64_t>(compensation)),
         owned_entries,
         mark_event ? "marcado" : has_event ? "ja presente" : "ausente (oferta visivel)",
         before.size(), before.size() - static_cast<size_t>(plan_entries));
    return true;
}


/* v38.112 premium mortas fora (decisao Joelmir 2026-12-19): Argus/
 * Scorpion(K'ssshar Ka)/Shaan'ra-grth premium sao planos duplicados
 * sem fonte de pecas offline (stash premium); dados v38.112 retiram a
 * concessao PL02/PL13/PL18 e esta migracao remove a entrada ja
 * gravada no save (Argus premium 0/15 no save do Joelmir). Normal e
 * Gold intactos; nave premium possuida lock 6 NUNCA e tocada.
 * Cirurgia de bytes padrao Betty v38.87: Collection{1:Embedded{11:
 * Ship{5:blueprintConfig,8:lockState,22:shipId GUID}}}, so lock 2/3,
 * restantes entradas multiconjunto identico, verificacao pos-parse
 * antes de gravar, save falhado restaura em memoria, idempotente
 * (ausente = varredura limpa), sem compensacao (pecas declaradas no
 * log; sem fonte, esperado 0). Corre sanitize + EventsAfterMissions
 * antes de catch-up/contratos/docas; sem hook novo (123). Rollback
 * v38.111 depois de migrar so com backup (premium nao volta sem PL,
 * entrada removida nao e recriada). */
struct PremiumPlanDef { const char* name; const char* guid; const char* normal_guid; };
static const PremiumPlanDef kPremiumPlans[] = {
    {"Argus premium", "ea838c83-022d-4f2e-88e5-b63118977ab5",
     "f2971666-b946-489b-99a0-a321e4568e21"},
    {"Scorpion premium", "ec520304-aa11-4f4a-bb85-a2a912bc6395",
     "e3fda50a-8145-4f11-a8e4-3d17ef6ed99e"},
    {"Shaan'ra-grth premium", "31295753-0296-464b-bf90-0f558dfa6d06",
     "3c3645ae-98e3-41f8-b068-75d5be47cdf6"},
};
static bool EvRemovePremiumShipPlans(uintptr_t dm, uintptr_t player,
                                     const char* context)
{
    static bool running = false;
    static bool logged_clean = false;
    static int fail_logs = 0;
    if (running) return false;
    if (!dm || !player || !F_ev.serialize || !F_ev.parse ||
        !F_ev.set_state || !F_ev.set_player || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices || !F_ev.write_file ||
        *(uintptr_t*)(dm + kEvDmPlayer) != player) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("premium v38.112: migracao recusada (%s, dm/player/funcoes nao conferem, fail-closed, retry proximo load)",
                 context);
        }
        return false;
    }
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips);
    const uintptr_t weapons = *(uintptr_t*)(dm + kEvDmWeapons);
    const uintptr_t devices = *(uintptr_t*)(dm + kEvDmDevices);
    if (!ships || !weapons || !devices) return false;
    running = true;
    using SerializeFn = void (*)(uintptr_t, std::string*);
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    using SetStateFn = void (*)(uintptr_t, int);
    std::string original;
    ((SerializeFn)F_ev.serialize)(ships, &original);
    std::vector<std::string> before;
    if (original.empty() || !BettyShipEntries(original, before)) {
        running = false;
        if (fail_logs < 4) {
            fail_logs++;
            glog("premium v38.112: migracao recusada (%s, colecao nao serializa/parseia, fail-closed, nada tocado)",
                 context);
        }
        return false;
    }
    std::vector<char> remove_mark(before.size(), 0);
    int plan_entries = 0, owned_entries = 0, normal_entries = 0;
    long pieces = 0;
    bool bad = false;
    const char* bad_why = "";
    for (size_t i = 0; i < before.size() && !bad; i++) {
        std::vector<EvRawField> ship;
        if (!EvRawFields(before[i], ship)) { bad = true; bad_why = "entrada nao parseia"; break; }
        std::string guid;
        int guid_count = 0;
        long lock = -1;
        int lock_count = 0;
        for (const EvRawField& f : ship) {
            if (f.number == 22 && f.wire == 2) { guid = f.bytes; guid_count++; }
            if (f.number == 8 && f.wire == 0) { lock = static_cast<long>(f.value); lock_count++; }
        }
        const PremiumPlanDef* def = nullptr;
        for (const PremiumPlanDef& d : kPremiumPlans) {
            if (guid == d.guid) def = &d;
            if (guid == d.normal_guid) normal_entries++;
        }
        if (!def) continue;
        if (guid_count != 1 || lock_count != 1) { bad = true; bad_why = "guid/lock duplicado ou ausente"; break; }
        if (lock == 6) { owned_entries++; continue; }
        if (lock != 2 && lock != 3) { bad = true; bad_why = "lock estranho"; break; }
        plan_entries++;
        remove_mark[i] = 1;
        for (const EvRawField& f : ship) {
            if (f.number != 5 || f.wire != 2) continue;
            std::vector<EvRawField> cfg;
            if (!EvRawFields(f.bytes, cfg)) { bad = true; bad_why = "config nao parseia"; break; }
            for (const EvRawField& pc : cfg) {
                if (pc.number != 6 || pc.wire != 2) continue;
                std::vector<EvRawField> part;
                if (!EvRawFields(pc.bytes, part)) { bad = true; bad_why = "peca nao parseia"; break; }
                for (const EvRawField& pf : part)
                    if (pf.number == 1 && pf.wire == 0)
                        pieces += static_cast<long>(pf.value);
            }
            if (bad) break;
        }
    }
    if (bad) {
        running = false;
        if (fail_logs < 4) {
            fail_logs++;
            glog("premium v38.112: migracao recusada (%s, %s, fail-closed, nada tocado, retry proximo load)",
                 context, bad_why);
        }
        return false;
    }
    if (plan_entries == 0) {
        running = false;
        if (!logged_clean) {
            logged_clean = true;
            glog("premium v38.112: varredura limpa (%s, %zu naves, plano premium 0 possuida premium %d normal %d, concessao PL02/PL13/PL18 retirada nos dados, idempotente)",
                 context, before.size(), owned_entries, normal_entries);
        }
        return true;
    }
    auto restore = [&]() {
        ((ParseFn)F_ev.parse)(ships, original.data(),
                              static_cast<int>(original.size()));
        ((SetStateFn)F_ev.set_state)(dm, 4);
        running = false;
    };
    ((SetStateFn)F_ev.set_state)(dm, 5);
    std::vector<EvRawField> top;
    if (!EvRawFields(original, top)) { restore(); return false; }
    std::string rebuilt;
    size_t entry_idx = 0;
    int removed = 0;
    bool rebuild_bad = false;
    for (const EvRawField& t : top) {
        if (t.number != 1 || t.wire != 2) {
            rebuilt.append(original, t.start, t.end - t.start);
            continue;
        }
        std::vector<EvRawField> emb;
        if (!EvRawFields(t.bytes, emb)) { rebuild_bad = true; break; }
        std::string new_emb;
        for (const EvRawField& e : emb) {
            if (e.number == 11 && e.wire == 2) {
                if (entry_idx < remove_mark.size() && remove_mark[entry_idx]) {
                    removed++;
                    entry_idx++;
                    continue;
                }
                entry_idx++;
            }
            new_emb.append(t.bytes, e.start, e.end - e.start);
        }
        EvPutVarint(rebuilt, (1u << 3) | 2u);
        EvPutVarint(rebuilt, new_emb.size());
        rebuilt += new_emb;
    }
    if (rebuild_bad || removed != plan_entries ||
        entry_idx != before.size() ||
        (((ParseFn)F_ev.parse)(ships, rebuilt.data(),
                               static_cast<int>(rebuilt.size())) & 0xff) == 0) {
        glog("premium v38.112: cirurgia recusada (%s, removidos %d/%d, original restaurada, sem gravar)",
             context, removed, plan_entries);
        restore();
        return false;
    }
    std::string after_bytes;
    ((SerializeFn)F_ev.serialize)(ships, &after_bytes);
    std::vector<std::string> after;
    bool ok = BettyShipEntries(after_bytes, after) &&
              after.size() + static_cast<size_t>(plan_entries) == before.size();
    if (ok) {
        std::vector<std::string> want;
        for (size_t i2 = 0; i2 < before.size(); i2++)
            if (!remove_mark[i2]) want.push_back(before[i2]);
        std::sort(want.begin(), want.end());
        std::sort(after.begin(), after.end());
        ok = want == after;
    }
    if (!ok) {
        glog("premium v38.112: verificacao pos-cirurgia falhou (%s), original restaurada, sem gravar",
             context);
        restore();
        return false;
    }
    if (!EvSaveCollections(dm, player, ships, weapons, devices)) {
        glog("premium v38.112: save FALHOU (%s, plano %d pecas %ld declaradas, original restaurada em memoria, retry proximo load, sem perda)",
             context, plan_entries, pieces);
        restore();
        return false;
    }
    running = false;
    logged_clean = true;
    glog("premium v38.112: migracao gravada (%s, plano premium removido %d pecas %ld declaradas sem compensacao, possuida premium %d intacta normal %d intacta Gold intacto, entradas %zu->%zu, segunda abertura remove 0)",
         context, plan_entries, pieces, owned_entries, normal_entries,
         before.size(), before.size() - static_cast<size_t>(plan_entries));
    return true;
}

/* One-time test grant: +99999 Mhaan-Tiq and +999999 credits, ADDED to
 * the current balance (not set to that value), once, via the marker
 * file test-grant-v19.done in the save folder. Checked at startup
 * (EventsAfterMissions, when the player is loaded — the same call site
 * the v13 grant used, proven to fire at startup on the phone). If the
 * marker exists, or the player is not loaded yet, nothing happens and
 * no marker is created, so a later call still grants. Clearing the app
 * data removes the marker and re-arms it. The v13 marker file is
 * never read or written here, so the v13 grant cannot refire. */
static void TestGrantV19(uintptr_t dm)
{
    if (!dm || !F_ev.write_file || !F_ev.set_player || !F_ev.set_state || !F_ev.set_ships ||
        !F_ev.set_weapons || !F_ev.set_devices)
        return;
    const std::string dir = BridgeSaveDir();
    if (dir.empty()) return;
    const std::string marker = dir + kEvTestGrantMarker;
    struct stat st;
    if (stat(marker.c_str(), &st) == 0) return;  // already granted
    const uintptr_t player = *(uintptr_t*)(dm + kEvDmPlayer);
    if (!player) return;
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips), weapons = *(uintptr_t*)(dm + kEvDmWeapons),
                    devices = *(uintptr_t*)(dm + kEvDmDevices);
    using SetStateFn = void (*)(uintptr_t, int);
    ((SetStateFn)F_ev.set_state)(dm, 5);
    *(uint64_t*)(player + kEvPlayerMhaantiqs) =
        *(uint64_t*)(player + kEvPlayerMhaantiqs) + static_cast<uint64_t>(kEvTestGrantMt);
    *(uint32_t*)(player + kEvPlayerHasBits) = *(uint32_t*)(player + kEvPlayerHasBits) | kEvMhaantiqsHasBit;
    *(uint64_t*)(player + kEvPlayerCredits) =
        *(uint64_t*)(player + kEvPlayerCredits) + static_cast<uint64_t>(kEvTestGrantCredits);
    *(uint32_t*)(player + kEvPlayerHasBits) = *(uint32_t*)(player + kEvPlayerHasBits) | kEvCreditsHasBit;
    const bool saved = TestGrantSave(dm, player, ships, weapons, devices);
    FILE* f = fopen(marker.c_str(), "w");
    if (f) {
        fprintf(f, "v19 test grant: +%lld MT +%lld credits (once)\n", static_cast<long long>(kEvTestGrantMt),
                static_cast<long long>(kEvTestGrantCredits));
        fclose(f);
    }
    glog("test grant v19: one-time test grant +%lld Mhaan-Tiq +%lld credits (balance now %lld MT, %lld credits), save %s",
         static_cast<long long>(kEvTestGrantMt), static_cast<long long>(kEvTestGrantCredits),
         static_cast<long long>(*(uint64_t*)(player + kEvPlayerMhaantiqs)),
         static_cast<long long>(*(uint64_t*)(player + kEvPlayerCredits)), saved ? "ok" : "FAILED");
}

/* One-time test grant v23: +999999 Mhaan-Tiq and +999999 credits, ADDED
 * to the current balance, once, via the marker file test-grant-v23.done
 * in the save folder. Same proven currency path as the v19 grant
 * (player fields + has-bits, writeFile x4, setPlayer top-bar refresh).
 *
 * v22 phone proof showed the old trigger (first EventsAfterMissions at
 * boot) can grant to a DISPOSABLE boot player that the new-game flow
 * then replaces with the real player: the marker was consumed and the
 * 999999 were lost (pre-existing flaw, also in the v19 logic). v23
 * therefore never grants on the first player observation of a process.
 * It grants only when the player ID is proven stable by one of:
 *   (a) the ID changed from the first-seen boot ID (the real player
 *       created by the new-game flow replaced the boot player);
 *   (b) the same ID was seen in two independent contexts (events
 *       mission-list build, tutorial start/finish, mission finish);
 *   (c) the same ID is the first observation of a later launch and
 *       matches the pending file written on an earlier launch (a
 *       persisted save player; a disposable boot ID is regenerated).
 * Fail-safe: the marker file is created and held open BEFORE any
 * balance is touched — if the marker cannot be written, nothing is
 * granted, so the grant can never fire twice. The pending file only
 * records a candidate ID; it never grants by itself. */
static std::string g_grant_v23_first_id;
static std::string g_grant_v23_candidate_id;
static int g_grant_v23_contexts = 0;
static bool g_grant_v23_done = false;

static int TestGrantV23ContextBit(const char* context)
{
    if (!strcmp(context, "events")) return 1;
    if (!strcmp(context, "tutorial-start")) return 2;
    if (!strcmp(context, "tutorial-finish")) return 4;
    if (!strcmp(context, "mission-finish")) return 8;
    return 16;
}

static std::string TestGrantV23ReadPending(const std::string& dir)
{
    FILE* f = fopen((dir + kEvTestGrantV23Pending).c_str(), "r");
    if (!f) return {};
    char buf[128] = {};
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    std::string id(buf, n);
    while (!id.empty() && (id.back() == '\n' || id.back() == '\r' || id.back() == ' '))
        id.pop_back();
    return id;
}

static void TestGrantV23WritePending(const std::string& dir, const std::string& id)
{
    FILE* f = fopen((dir + kEvTestGrantV23Pending).c_str(), "w");
    if (f) {
        fprintf(f, "%s\n", id.c_str());
        fclose(f);
    }
}

static void TestGrantV23Apply(uintptr_t dm, uintptr_t player, const std::string& id,
                              const char* context, const std::string& dir)
{
    const std::string marker = dir + kEvTestGrantV23Marker;
    FILE* f = fopen(marker.c_str(), "w");
    if (!f) {
        glog("test grant v23: marker %s not writable, grant NOT applied", marker.c_str());
        return;
    }
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips), weapons = *(uintptr_t*)(dm + kEvDmWeapons),
                    devices = *(uintptr_t*)(dm + kEvDmDevices);
    const uint64_t mt_before = *(uint64_t*)(player + kEvPlayerMhaantiqs);
    const uint64_t credits_before = *(uint64_t*)(player + kEvPlayerCredits);
    using SetStateFn = void (*)(uintptr_t, int);
    ((SetStateFn)F_ev.set_state)(dm, 5);
    *(uint64_t*)(player + kEvPlayerMhaantiqs) = mt_before + static_cast<uint64_t>(kEvTestGrantV23Mt);
    *(uint32_t*)(player + kEvPlayerHasBits) = *(uint32_t*)(player + kEvPlayerHasBits) | kEvMhaantiqsHasBit;
    *(uint64_t*)(player + kEvPlayerCredits) = credits_before + static_cast<uint64_t>(kEvTestGrantV23Credits);
    *(uint32_t*)(player + kEvPlayerHasBits) = *(uint32_t*)(player + kEvPlayerHasBits) | kEvCreditsHasBit;
    const bool saved = TestGrantSave(dm, player, ships, weapons, devices);
    fprintf(f, "v23 test grant: +%lld MT +%lld credits (once) player %s context %s\n",
            static_cast<long long>(kEvTestGrantV23Mt),
            static_cast<long long>(kEvTestGrantV23Credits), id.c_str(), context);
    fclose(f);
    remove((dir + kEvTestGrantV23Pending).c_str());
    g_grant_v23_done = true;
    glog("test grant v23: one-time test grant +%lld Mhaan-Tiq +%lld credits to player %s (%s, balance %lld -> %lld MT, %lld -> %lld credits), save %s",
         static_cast<long long>(kEvTestGrantV23Mt), static_cast<long long>(kEvTestGrantV23Credits),
         id.c_str(), context,
         static_cast<long long>(mt_before),
         static_cast<long long>(*(uint64_t*)(player + kEvPlayerMhaantiqs)),
         static_cast<long long>(credits_before),
         static_cast<long long>(*(uint64_t*)(player + kEvPlayerCredits)), saved ? "ok" : "FAILED");
}

void TestGrantV23Observe(uintptr_t dm, const char* context)
{
    if (g_grant_v23_done || !dm || !F_ev.write_file || !F_ev.set_player || !F_ev.set_state ||
        !F_ev.set_ships || !F_ev.set_weapons || !F_ev.set_devices)
        return;
    const std::string dir = BridgeSaveDir();
    if (dir.empty()) return;
    struct stat st;
    if (stat((dir + kEvTestGrantV23Marker).c_str(), &st) == 0) {
        g_grant_v23_done = true;
        return;  // already granted
    }
    const uintptr_t player = *(uintptr_t*)(dm + kEvDmPlayer);
    if (!player) return;
    const std::string id = EvPlayerId(player);
    if (id.empty()) return;
    const int bit = TestGrantV23ContextBit(context);
    if (g_grant_v23_first_id.empty()) {
        g_grant_v23_first_id = id;
        g_grant_v23_candidate_id = id;
        g_grant_v23_contexts = bit;
        if (TestGrantV23ReadPending(dir) == id) {
            glog("test grant v23: player %s stable across launches (%s), granting", id.c_str(), context);
            TestGrantV23Apply(dm, player, id, context, dir);
        } else {
            TestGrantV23WritePending(dir, id);
            glog("test grant v23: deferring, first player observation %s (%s) may be the disposable boot player",
                 id.c_str(), context);
        }
        return;
    }
    if (id != g_grant_v23_candidate_id) {
        const bool replaced_boot = (g_grant_v23_candidate_id == g_grant_v23_first_id);
        g_grant_v23_candidate_id = id;
        g_grant_v23_contexts = bit;
        if (replaced_boot) {
            glog("test grant v23: player id changed %s -> %s (%s), real player stable, granting",
                 g_grant_v23_first_id.c_str(), id.c_str(), context);
            TestGrantV23Apply(dm, player, id, context, dir);
        } else {
            TestGrantV23WritePending(dir, id);
            glog("test grant v23: deferring, player id changed again to %s (%s)", id.c_str(), context);
        }
        return;
    }
    const int before = g_grant_v23_contexts;
    g_grant_v23_contexts |= bit;
    if (before != g_grant_v23_contexts && g_grant_v23_contexts & (g_grant_v23_contexts - 1)) {
        glog("test grant v23: player %s seen in independent contexts (%s), granting", id.c_str(), context);
        TestGrantV23Apply(dm, player, id, context, dir);
    }
}

/* v38.137 grant unico +9999 MT: marcador criado e segurado ANTES de
 * tocar saldo; sem marcador gravavel nada concede (nunca duas vezes).
 * So id estavel: pendente entre aberturas, troca de id, ou 2 contextos. */
static std::string g_grant_v137_first_id, g_grant_v137_candidate_id;
static int g_grant_v137_contexts = 0;
static bool g_grant_v137_done = false;
static void GrantV137Apply(uintptr_t dm, uintptr_t player, const std::string& id,
                           const char* context, const std::string& dir)
{
    const std::string marker = dir + kEvGrantV137Marker;
    FILE* f = fopen(marker.c_str(), "w");
    if (!f) {
        glog("grant v38.137: marcador %s nao gravavel, grant NAO aplicado fail-closed", marker.c_str());
        return;
    }
    const uintptr_t ships = *(uintptr_t*)(dm + kEvDmShips), weapons = *(uintptr_t*)(dm + kEvDmWeapons),
                    devices = *(uintptr_t*)(dm + kEvDmDevices);
    const uint64_t mt_before = *(uint64_t*)(player + kEvPlayerMhaantiqs);
    using SetStateFn = void (*)(uintptr_t, int);
    ((SetStateFn)F_ev.set_state)(dm, 5);
    *(uint64_t*)(player + kEvPlayerMhaantiqs) = mt_before + static_cast<uint64_t>(kEvGrantV137Mt);
    *(uint32_t*)(player + kEvPlayerHasBits) = *(uint32_t*)(player + kEvPlayerHasBits) | kEvMhaantiqsHasBit;
    const bool saved = TestGrantSave(dm, player, ships, weapons, devices);
    fprintf(f, "v38.137 grant unico: +9999 MT (once) player %s context %s\n", id.c_str(), context);
    fclose(f);
    remove((dir + kEvGrantV137Pending).c_str());
    g_grant_v137_done = true;
    glog("grant v38.137: unico +9999 Mhaan-Tiq testar eventos player %s (%s, saldo %lld -> %lld MT), save %s, idempotente nao repete reabertura, IRREVERSIVEL rollback nao desfaz so backup",
         id.c_str(), context, static_cast<long long>(mt_before),
         static_cast<long long>(*(uint64_t*)(player + kEvPlayerMhaantiqs)), saved ? "ok" : "FAILED");
}
void GrantV137Observe(uintptr_t dm, const char* context)
{
    if (g_grant_v137_done || !dm || !F_ev.write_file || !F_ev.set_player || !F_ev.set_state ||
        !F_ev.set_ships || !F_ev.set_weapons || !F_ev.set_devices)
        return;
    const std::string dir = BridgeSaveDir();
    if (dir.empty()) return;
    struct stat st;
    if (stat((dir + kEvGrantV137Marker).c_str(), &st) == 0) {
        g_grant_v137_done = true;
        return;
    }
    const uintptr_t player = *(uintptr_t*)(dm + kEvDmPlayer);
    if (!player) return;
    const std::string id = EvPlayerId(player);
    if (id.empty()) return;
    const int bit = TestGrantV23ContextBit(context);
    auto read_pending = [&]() {
        FILE* f = fopen((dir + kEvGrantV137Pending).c_str(), "r");
        if (!f) return std::string();
        char buf[128] = {}; const size_t n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f);
        std::string v(buf, n);
        while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
        return v;
    };
    auto write_pending = [&]() {
        FILE* f = fopen((dir + kEvGrantV137Pending).c_str(), "w");
        if (f) { fprintf(f, "%s\n", id.c_str()); fclose(f); }
    };
    if (g_grant_v137_first_id.empty()) {
        g_grant_v137_first_id = id; g_grant_v137_candidate_id = id; g_grant_v137_contexts = bit;
        if (read_pending() == id) GrantV137Apply(dm, player, id, context, dir);
        else { write_pending(); glog("grant v38.137: adiado primeira observacao %s (%s) id pode ser descartavel", id.c_str(), context); }
        return;
    }
    if (id != g_grant_v137_candidate_id) {
        const bool replaced = (g_grant_v137_candidate_id == g_grant_v137_first_id);
        g_grant_v137_candidate_id = id; g_grant_v137_contexts = bit;
        if (replaced) GrantV137Apply(dm, player, id, context, dir);
        else write_pending();
        return;
    }
    const int before = g_grant_v137_contexts;
    g_grant_v137_contexts |= bit;
    if (before != g_grant_v137_contexts && g_grant_v137_contexts & (g_grant_v137_contexts - 1))
        GrantV137Apply(dm, player, id, context, dir);
}

void EventsAfterMissions(uintptr_t service, uintptr_t missions, uintptr_t player)
{
    if (!F_ev.create || !player) return;
    EvEnsureState(player);
    const uintptr_t dm = service - kEvBrokerMissionService - kEvDmBroker;
    EvMigrateBettyPronta(dm, player, "events-after-missions");  // v38.87 antes de catch-up/contratos/docas/loja
    EvRemovePremiumShipPlans(dm, player, "events-after-missions");  // v38.112 premium mortas fora do save
    TestGrantV19(dm);  // v19: one-time test grant (+99999 MT +999999 credits, once)
    TestGrantV23Observe(dm, "events");  // v23: grant only to a stable player id
    GrantV137Observe(dm, "events");  // v38.137 grant unico +9999 MT id estavel
    EvCatchUpSeasonShips(dm, player);  // v35: re-deliver season ships lost without persistence
    /* v38.77 Fase 3 cadeia: migracao Fase 2 -> excesso F -> catch-up
     * prog=0 -> varredura lock 2<->3, tudo antes de contratos/drops.
     * Se a migracao recusar (fail-closed), salta F+catch-up+varredura
     * nesta abertura; se o F recusar, salta catch-up+varredura. LV1
     * (v38.18) corre como sempre, fora da cadeia. */
    const bool fase2_ok = EvMigrateWeaponRoutes(dm, player, "events-after-missions");
    bool fase3_ok = false;
    if (fase2_ok) fase3_ok = EvFase3Excess(dm, player, "events-after-missions");
    else glog("fase3: migracao Fase 2 recusada (events-after-missions), excesso F + catch-up prog=0 + varredura lock saltados nesta abertura, retry proximo load");
    EvRemoveBurstLaserLv1Blueprint(dm, player);  // v38.18: plano LV1 duplicado fora (decisao Joelmir)
    if (fase2_ok && fase3_ok) {
        EvGrantWeaponBlueprints(dm, player);  // v38.77: catch-up 11 blueprint prog=0 projeto liberado
        block_bp::BpSweepFase3Locks(dm, "events-after-missions", 1, 1, nullptr, 0);
    } else if (fase2_ok) {
        glog("fase3: excesso F recusado (events-after-missions), catch-up prog=0 + varredura lock saltados nesta abertura, retry proximo load");
    }
    EvGrantShipBlueprints(dm, player);  // v38.12: planos naves hibrido boss provado + trava
    if (g_ev_state.season < kEvSeasonCount) EvUnlockKaamoClub(player);
    if (g_ev_state.season < kEvSeasonCount && g_ev_state.completed_at &&
        static_cast<int64_t>(time(nullptr)) - g_ev_state.completed_at >= kEvNextSeasonDelay) {
        g_ev_state.season++;
        g_ev_state.start = time(nullptr);
        g_ev_state.completed_at = 0;
        EvSaveState();
        glog("events: season %d opens", g_ev_state.season + 1);
    }
    if (g_ev_state.season >= kEvSeasonCount) {
        EvPublish(dm, {});
        return;
    }
    const EventSeasonDef& s = kEventSeasons[g_ev_state.season];
    auto links = EvChallengeMissions(missions);
    const int unlocked = EvUnlocked();
    std::string made;
    for (int i = 0; i < kEvChallengesPerSeason; i++) {
        const EventChallengeDef& c = EvChallenge(s, i);
        if (i >= unlocked || g_ev_state.done.count(c.id)) continue;
        bool have = false;
        for (const auto& l : links) have = have || l.first == c.id;
        if (have) continue;
        const std::string instance = EvCreateChallengeMission(service, missions, c);
        links.emplace_back(c.id, instance);
        made += std::string(made.empty() ? "" : ", ") + c.name + (instance.empty() ? " (FAILED)" : "");
    }
    EvPublish(dm, EvSeasonBytes(s, player, links));
    glog("events: %s, %d of 12 unlocked, %d won%s%s", s.name, unlocked, EvWonCount(s), made.empty() ? "" : ", new missions: ",
         made.c_str());
}

/* After MissionService::finish (rewards.cpp, Block A). */
void EventsMissionFinished(uintptr_t service, uintptr_t mission, uintptr_t player, uintptr_t ships, uintptr_t weapons,
                           uintptr_t devices, uintptr_t result)
{
    if (!mission || !player) return;
    TestGrantV23Observe(service - kEvBrokerMissionService - kEvDmBroker, "mission-finish");
    GrantV137Observe(service - kEvBrokerMissionService - kEvDmBroker, "mission-finish");
    if (*(uint32_t*)(mission + kEvMissionType) != kEvTypeEventChallenge) return;
    if (!(*(uint32_t*)(mission + kEvMissionHasBits) & kEvHasChallengeId)) return;
    EvEnsureState(player);
    const std::string id = ReadStdString(*(uintptr_t*)(mission + kEvMissionChallengeId));
    const uint32_t reason = *(uint32_t*)(result + kEvResultFinishReason);
    if (reason != kEvFinishSucceeded) {
        glog("events: challenge %s not won (finish reason %u), it can be played again", id.c_str(), reason);
        return;
    }
    if (g_ev_state.season >= kEvSeasonCount) return;
    const EventSeasonDef& s = kEventSeasons[g_ev_state.season];
    const EventChallengeDef* c = nullptr;
    for (int i = 0; i < kEvChallengesPerSeason; i++)
        if (id == EvChallenge(s, i).id) c = &EvChallenge(s, i);
    if (!c || g_ev_state.done.count(id)) return;
    g_ev_state.done.insert(id);
    if (c->mhaantiq > 0) {
        *(uint64_t*)(player + kEvPlayerMhaantiqs) =
            *(uint64_t*)(player + kEvPlayerMhaantiqs) + static_cast<uint64_t>(c->mhaantiq);
        *(uint32_t*)(player + kEvPlayerHasBits) = *(uint32_t*)(player + kEvPlayerHasBits) | kEvMhaantiqsHasBit;
    }
    const int won = EvWonCount(s);
    glog("events: challenge %s won (%d of 12), +%d xp (v38.105 x4 de %d), +%d credits (x3), +%d Mhaan-Tiq", c->name, won, XpBoost5(c->xp), c->xp, 3 * c->credits,
         c->mhaantiq);
    if (won == kEvChallengesPerSeason) {
        g_ev_state.completed_at = time(nullptr);
        /* v35: unified grant with explicit save (the finish may already
         * have saved before this hook; saving again is the shop pattern
         * and makes the marker mean persisted, not just in memory). */
        EvGrantSeasonShip(service - kEvBrokerMissionService - kEvDmBroker, player, g_ev_state.season, "win");
    }
    EvSaveState();
}


/* v38.18 ordem das armas no hangar (pedido Joelmir 2026-12-13:
 * "organiza a ordem das armas no hangar, pq ta uma bagunca").
 * CAUSA provada por disassembly: WeaponProxy::getPlayerWeaponsByType
 * (0x12bcb6c) pega PlayerDataManager::getPlayerWeaponData (colecao
 * do save, lock convertido != 0), filtra WeaponData+0xd8 (tipo) e
 * lock, e ordena com std::__sort + WeaponData::compareByPorwerRating
 * (0x10023ce): getPowerRating DESCENDENTE, desempate uid (+0x10)
 * descendente. Bagunca: familias misturadas por power, anomalias _2
 * (~1800-2190) a saltar para a frente, starters/evento sem power
 * (0) a afundar no fim por uid, _3 achatadas atras de _1 fortes.
 * CORRECAO sem tocar save/colecao/posse/pecas/equipado: substituir
 * SO o comparador por ordem DECLARADA familia/tier (primarias e
 * depois secundarias; evento/starter junto da familia; LV1 incluida
 * no rank por completude se um save a tiver possuida lock 6 -- o
 * plano lock 2 e removido acima). Uid desconhecido: depois das 52,
 * uid descendente (ordem estrita total). Hook 10 bytes fail-closed
 * (2 mod 4, prologo verificado); se nao instalar, ordem original
 * por power fica e o log diz. */
struct WeaponOrderDef { uint32_t uid; const char* name; };
static const WeaponOrderDef kWeaponOrder[] = {
    {1598552528u, "BurstLaser_1"},
    {890650893u, "BurstLaser_LV1"},
    {3022303747u, "BurstLaser_2"},
    {2612289017u, "BurstLaser_3"},
    {3332055006u, "BurstLaser_MK3"},
    {4166587024u, "ScatterPlasma_1"},
    {546673449u, "ScatterPlasma_2"},
    {1127958796u, "ScatterPlasma_3"},
    {1756054401u, "ScatterPlasma_E2017S01"},
    {1155100012u, "AutoLaser_1"},
    {1293224138u, "AutoLaser_2"},
    {4091513600u, "AutoLaser_3"},
    {2130778134u, "MachineGun_MK3"},
    {1793409469u, "Dismantler_1"},
    {2084105673u, "Dismantler_2_DuplicateActive"},
    {3788701394u, "Dismantler_2_OriginalOff"},
    {3029224472u, "Dismantler_3"},
    {3898951782u, "BeamLaser_1"},
    {1195735218u, "BeamLaser_1_event"},
    {1656376689u, "BeamLaser_2"},
    {2675303283u, "BeamLaser_3"},
    {376200671u, "PlasmaFocus_1"},
    {492011722u, "PlasmaFocus_2"},
    {1167041866u, "PlasmaFocus_3"},
    {1379623653u, "Railgun_1"},
    {926325272u, "Railgun_2_OriginalActive"},
    {4021312087u, "Railgun_2_DuplicateOff"},
    {2605317880u, "Railgun_3"},
    {2812760082u, "PlasmaBlast_1"},
    {509467879u, "PlasmaBlast_2"},
    {2483523700u, "PlasmaBlast_3"},
    {3311718013u, "PlasmaSprayer_MK1_Fighter"},
    {2182325242u, "MassDriver_1"},
    {370010972u, "AutoCannon_MK1_Fighter"},
    {2266333494u, "MassDriver_E2017S01"},
    {2599792533u, "MassDriver_2"},
    {2502082315u, "MassDriver_3"},
    {3597100206u, "Homing_1"},
    {3615421924u, "Homing_2"},
    {4121328106u, "Rocket_1"},
    {3451986164u, "Rocket_MK1_Fighter"},
    {1706605825u, "Rocket_2"},
    {1412168243u, "Rocket_redTail_1"},
    {2043010147u, "HuntDown_1"},
    {2730207329u, "HuntDown_2"},
    {4166009148u, "Turretschreck_1"},
    {32602148u, "Turretschreck_2"},
    {3338908094u, "Cluster_1"},
    {1350539249u, "Cluster_2"},
    {3063626816u, "Slowdown_1"},
    {2869205835u, "Slowdown_2"},
    {3267171369u, "Mine"},
};
static int WeaponOrderRank(uint32_t uid)
{
    for (int i = 0; i < static_cast<int>(sizeof(kWeaponOrder) / sizeof(kWeaponOrder[0])); i++)
        if (kWeaponOrder[i].uid == uid) return i;
    return 1000;
}
static uint32_t WeaponOrderCompare(uintptr_t a, uintptr_t b)
{
    if (!a || !b) return a ? 1 : 0;
    const uint32_t ua = *(uint32_t*)(a + 0x10);  /* WeaponData uid (getPlayerWeaponData compara +0x10 ao uid) */
    const uint32_t ub = *(uint32_t*)(b + 0x10);
    const int ra = WeaponOrderRank(ua), rb = WeaponOrderRank(ub);
    if (ra != rb) return ra < rb ? 1 : 0;
    return ua > ub ? 1 : 0;
}
static uint32_t WeaponOrderCompareMediator(uintptr_t self, uint32_t ua, uint32_t ub);
void InstallWeaponOrder()
{
    const uintptr_t cmp = resolve_sym2("_ZN10WeaponData21compareByPorwerRatingEPKS_S1_") & ~1u;
    static const uint16_t kCmpHead[] = {0xb5f0, 0xaf03, 0xb081, 0x460d};
    if (!cmp || (cmp & 3) != 2 || check_hook_10(cmp, kCmpHead, 4, (uintptr_t)&WeaponOrderCompare) != 1) {
        glog("ordem armas: v38.18 comparador nao como esperado, ordem original por power mantida (fail-closed)");
        return;
    }
    install_hook_stub_10(cmp, (uintptr_t)&WeaponOrderCompare, "weapon::compareByPorwerRating");
    glog("ordem armas: v38.18 hangar por familia/tier DECLARADA (52 armas, primarias depois secundarias, evento/starter junto da familia; comparador power substituido, save/posse/pecas/equipado intactos)");
    /* v38.19: o anel re-ordena por power quando ha ofertas da loja
     * na categoria (addItemDataSet sort=ofertas!=0 -> mediator
     * compareByPowerRating); sem este hook a ordem v38.18 era
     * desfeita no anel. Fail-closed: se nao instalar, fica o
     * comportamento v38.18 e o log diz. */
    const uintptr_t med = resolve_sym2("_ZN3GUI20WeaponSelectMediator20compareByPowerRatingEjj") & ~1u;
    static const uint16_t kWeaponMedHead[] = {0xb5f0, 0xaf03, 0xb081, 0x4615};
    if (!med || (med & 3) != 0 || check_hook(med, kWeaponMedHead, 4, (uintptr_t)&WeaponOrderCompareMediator) != 1) {
        glog("ordem armas: v38.19 comparador do anel nao como esperado, re-sort por power do anel mantido (fail-closed)");
        return;
    }
    install_hook_stub(med, (uintptr_t)&WeaponOrderCompareMediator, "weaponselect::compareByPowerRating");
    glog("ordem armas: v38.19 anel por familia/tier DECLARADA (re-sort power do mediator substituido, ordem v38.18 fica de pe com ofertas da loja)");
}


/* v38.19 ordem das naves no hangar por raca (pedido Joelmir
 * 2026-12-13: "Organiza por raca"). CAUSA provada por disassembly,
 * dois sorts por power: (1) GUI::ShipProxy::getPlayerShips
 * (0x12b91d8) pega PlayerDataManager::getPlayerShipData, filtra
 * ShipData+0x3c (lock/estado 5) e ordena std::__sort com
 * ShipData::compareByPorwerRating (0x0ff73f4, GOT resolvido na
 * relocacao): getPowerRating DESCENDENTE, desempate uid (+0x10)
 * descendente -- igual ao das armas v38.18. (2) O anel re-ordena:
 * ShipSelectRingView::prepareRingItemDataForCategory converte na
 * ordem de entrada + ofertas da loja e chama addItemDataSet com
 * sort=(ofertas!=0); BaseRingView::addItemDataSet (0x12e6020) faz
 * std::sort(RingItemData) com compareByPowerRating virtual ->
 * ShipSelectMediator::compareByPowerRating(uid,uid) (0x1268df8):
 * power descendente, desempate uid descendente. Sem hookar os
 * dois, a ordem por raca era desfeita quando havia ofertas.
 * O mesmo defeito existia nas armas v38.18 (WeaponSelectRingView
 * idem): v38.19 hooka tambem WeaponSelectMediator::
 * compareByPowerRating (0x1273c58) com o rank v38.18, para a
 * ordem familia/tier ficar de pe com ofertas na categoria.
 * RACA provada nos dados reais (data-v38.17.pdb): componente
 * Identity (ref type 9650070) campo 9536365, herdado via template
 * f5181810 quando ausente na entidade: 3=Terran, 4=Vossk,
 * 6=Nivelian (calibracao: NPC Terran/Vossk/Nivelian/Pirate =
 * 3/4/6/7 e caminho Shape /assets/ships/<raca>/ concordam;
 * 290/290 entidades jogaveis resolvem, nenhuma sem raca).
 * Classe ShipType campo 531157: Scout=0 Fighter=2 Gunship=3,
 * concorda com o nome 290/290 (Groza _1/_2 sem ShipType proprio,
 * classe pelo nome/template Fighter). Ordem DECLARADA: Terran,
 * Vossk, Nivelian, especiais (Sutoe-Shii Scout, Retro/Betty II
 * Fighter, Dragon/Khador/Veteran Gunship -- Identity deles e
 * Nivelian/Terran/Nivelian/Terran/Terran, puxados para o fim por
 * decisao do pedido); dentro da raca Scout->Fighter->Gunship,
 * familia alfabetica, variantes junto da base (base T0..T7,
 * Gold, _1 Gr'gath/Grey Shadow, _2/II, premium/evento/Saya/
 * Kyyrrk junto do tier). Rank fixo por uid: upgrade/MK nao muda
 * o lugar. Sem tocar save/colecao/posse/equipado/pecas/niveis/MK.
 * Uid desconhecido: depois das 290, uid descendente (ordem
 * estrita total). Hooks 8 bytes fail-closed (0 mod 4, prologo
 * verificado); os dois de nave instalam juntos ou nenhum, se nao
 * instalar fica a ordem original por power e o log diz. */
struct ShipOrderDef { uint32_t uid; const char* name; };
static const ShipOrderDef kShipOrder[] = {
    {3932689983u, "Ship_Scout_06_id105_Nereus_0_T0"},
    {3067819354u, "Ship_Scout_06_id105_Nereus_0_T1"},
    {4182382991u, "Ship_Scout_06_id105_Nereus_0_T2"},
    {128566854u, "Ship_Scout_06_id105_Nereus_0_T3"},
    {1778390046u, "Ship_Scout_06_id105_Nereus_0_T4"},
    {774536802u, "Ship_Scout_06_id105_Nereus_0_T5"},
    {3489048933u, "Ship_Scout_06_id105_Nereus_0_T6"},
    {1777150189u, "Ship_Scout_06_id105_Nereus_0_Gold_T0"},
    {1572464065u, "Ship_Scout_05_id006_Styx_0_T0"},
    {593624903u, "Ship_Scout_05_id006_Styx_0_T1"},
    {3925457483u, "Ship_Scout_05_id006_Styx_0_T2"},
    {2150597614u, "Ship_Scout_05_id006_Styx_0_T3"},
    {1515352811u, "Ship_Scout_05_id006_Styx_0_T4"},
    {340871500u, "Ship_Scout_05_id006_Styx_0_T5"},
    {1534880813u, "Ship_Scout_05_id006_Styx_0_T6"},
    {117718422u, "Ship_Scout_05_id006_Styx_0_Gold_T0"},
    {2145074932u, "Ship_Fighter_09_id004_Acheron_0_T0"},
    {4068560524u, "Ship_Fighter_09_id004_Acheron_0_T1"},
    {999928940u, "Ship_Fighter_09_id004_Acheron_0_T2"},
    {2693486064u, "Ship_Fighter_09_id004_Acheron_0_T3"},
    {253714099u, "Ship_Fighter_09_id004_Acheron_0_T4"},
    {4257664969u, "Ship_Fighter_09_id004_Acheron_0_T5"},
    {1909343076u, "Ship_Fighter_09_id004_Acheron_0_T6"},
    {1189362407u, "Ship_Fighter_09_id004_Acheron_0_Gold_T0"},
    {2820005806u, "Ship_Fighter_10_id004_Acheron_1_T0"},
    {1131285285u, "Ship_Fighter_05_id001_Argus_0_T0"},
    {2991760462u, "Ship_Fighter_05_id001_Argus_0_T0_premium"},
    {816867141u, "Ship_Fighter_05_id001_Argus_0_T1"},
    {715330597u, "Ship_Fighter_05_id001_Argus_0_T2"},
    {1554450021u, "Ship_Fighter_05_id001_Argus_0_T3"},
    {3749472084u, "Ship_Fighter_05_id001_Argus_0_T4"},
    {2017085726u, "Ship_Fighter_05_id001_Argus_0_T5"},
    {3558002760u, "Ship_Fighter_05_id001_Argus_0_T6"},
    {1010649482u, "Ship_Fighter_05_id001_Argus_0_Gold_T0"},
    {1537992395u, "Ship_Fighter_06_id001_Argus_1_T0"},
    {3265447407u, "Ship_Fighter_14_id008_Gorgon_0_T0"},
    {2795724610u, "Ship_Fighter_14_id008_Gorgon_0_T1"},
    {583355408u, "Ship_Fighter_14_id008_Gorgon_0_T2"},
    {2597015764u, "Ship_Fighter_14_id008_Gorgon_0_T3"},
    {3500687010u, "Ship_Fighter_14_id008_Gorgon_0_T4"},
    {2112421883u, "Ship_Fighter_14_id008_Gorgon_0_T5"},
    {4179981232u, "Ship_Fighter_14_id008_Gorgon_0_T6"},
    {11440731u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T0"},
    {1950105294u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T0_Event"},
    {3440462479u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T1"},
    {3514516881u, "Ship_Fighter_14_id008_Gorgon_0_T1_Gold"},
    {2493255674u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T2"},
    {428155442u, "Ship_Fighter_14_id008_Gorgon_0_T2_Gold"},
    {1893470589u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T3"},
    {3843738372u, "Ship_Fighter_14_id008_Gorgon_0_T3_Gold"},
    {3684301749u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T4"},
    {3466484193u, "Ship_Fighter_14_id008_Gorgon_0_T4_Gold"},
    {955525189u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T5"},
    {3318348080u, "Ship_Fighter_14_id008_Gorgon_0_T5_Gold"},
    {2122470755u, "Ship_Fighter_14_id008_Gorgon_0_Gold_T6"},
    {556764468u, "Ship_Fighter_14_id008_Gorgon_0_T6_Gold"},
    {1690579509u, "Ship_Fighter_14_id008_Gorgon_?_T0"},
    {2967654789u, "Ship_Fighter_07_id000_Groza_0_T0"},
    {491151222u, "Ship_Fighter_07_id000_Groza_0_T0_Huawei"},
    {73542397u, "Ship_Fighter_07_id000_Groza_0_T1"},
    {3805168121u, "Ship_Fighter_07_id000_Groza_0_T1_Huawei"},
    {375405017u, "Ship_Fighter_07_id000_Groza_0_T2"},
    {1347237596u, "Ship_Fighter_07_id000_Groza_0_T2"},
    {244409688u, "Ship_Fighter_07_id000_Groza_0_T2_Huawei"},
    {3607286120u, "Ship_Fighter_07_id000_Groza_0_T3"},
    {30673765u, "Ship_Fighter_07_id000_Groza_0_T3_Huawei"},
    {1733494161u, "Ship_Fighter_07_id000_Groza_0_T4"},
    {766704694u, "Ship_Fighter_07_id000_Groza_0_T4_Huawei"},
    {2451290435u, "Ship_Fighter_07_id000_Groza_0_T5"},
    {1853444048u, "Ship_Fighter_07_id000_Groza_0_T5_Huawei"},
    {2500012751u, "Ship_Fighter_07_id000_Groza_0_T6"},
    {1868820115u, "Ship_Fighter_07_id000_Groza_0_T6_Huawei"},
    {1126114150u, "Ship_Fighter_07_id000_Groza_0_T7"},
    {2081964563u, "Ship_Fighter_07_id000_Groza_0_Gold_T0"},
    {1503116912u, "Ship_Fighter_08_id000_Groza_1_T0"},
    {1340461446u, "Ship_Fighter_08_id000_Groza_1_T1"},
    {3762098085u, "Ship_Fighter_08_id000_Groza_1_T2"},
    {2393911818u, "Ship_Fighter_08_id000_Groza_1_T3"},
    {1497697860u, "Ship_Fighter_08_id000_Groza_1_T4"},
    {2277435900u, "Ship_Fighter_08_id000_Groza_1_T5"},
    {3363777388u, "Ship_Fighter_08_id000_Groza_1_T6"},
    {3042025425u, "Ship_Fighter_07_id000_Groza_2_T0"},
    {2838723665u, "Ship_Gunship_07_id009_Albatross_0_T0"},
    {3479196063u, "Ship_Gunship_07_id009_Albatross_0_T1"},
    {3575102160u, "Ship_Gunship_07_id009_Albatross_0_T2"},
    {2578431837u, "Ship_Gunship_07_id009_Albatross_0_T3"},
    {1054594875u, "Ship_Gunship_07_id009_Albatross_0_T4"},
    {3400030103u, "Ship_Gunship_07_id009_Albatross_0_T5"},
    {532834139u, "Ship_Gunship_07_id009_Albatross_0_T6"},
    {2892096933u, "Ship_Gunship_07_id009_Albatross_0_Gold_T0"},
    {3043239779u, "Ship_Gunship_03_id003_Atlas_0_T0"},
    {1368393779u, "Ship_Gunship_03_id003_Atlas_0_T1"},
    {3604938888u, "Ship_Gunship_03_id003_Atlas_0_T2"},
    {4143937598u, "Ship_Gunship_03_id003_Atlas_0_T3"},
    {1500793447u, "Ship_Gunship_03_id003_Atlas_0_T4"},
    {3759680286u, "Ship_Gunship_03_id003_Atlas_0_T5"},
    {3225512775u, "Ship_Gunship_03_id003_Atlas_0_T6"},
    {833311244u, "Ship_Gunship_03_id003_Atlas_0_Gold_T0"},
    {3282797389u, "Ship_Gunship_04_id003_Atlas_1_T0"},
    {2750381976u, "Ship_Gunship_10_id031_Bloodstar_0_T0"},
    {4011160245u, "Ship_Gunship_10_id031_Bloodstar_0_T1"},
    {28666953u, "Ship_Gunship_10_id031_Bloodstar_0_T2"},
    {2483438435u, "Ship_Gunship_10_id031_Bloodstar_0_T3"},
    {1677136730u, "Ship_Gunship_10_id031_Bloodstar_0_T4"},
    {2391733675u, "Ship_Gunship_10_id031_Bloodstar_0_T5"},
    {3313073505u, "Ship_Gunship_10_id031_Bloodstar_0_T6"},
    {138045042u, "Ship_Gunship_10_id031_Bloodstar_0_Gold_T0"},
    {3952696146u, "Ship_Gunship_11_id022_TiNung_0_T0"},
    {3979269579u, "Ship_Gunship_11_id022_TiNung_0_Gold_T0"},
    {972699796u, "Ship_Scout_09_id100_H'Soc_0_T0"},
    {515499169u, "Ship_Scout_09_id100_H'Soc_0_T1"},
    {1526682241u, "Ship_Scout_09_id100_H'Soc_0_T2"},
    {1603449572u, "Ship_Scout_09_id100_H'Soc_0_T3"},
    {3206573599u, "Ship_Scout_09_id100_H'Soc_0_T4"},
    {3193072641u, "Ship_Scout_09_id100_H'Soc_0_T5"},
    {353959494u, "Ship_Scout_09_id100_H'Soc_0_T6"},
    {3228178148u, "Ship_Scout_09_id100_H'Soc_0_Gold_T0"},
    {1017835612u, "Ship_Scout_10_id102_Na'Takath_0_T0"},
    {1319934729u, "Ship_Scout_10_id102_Na'Takath_0_T0_Kyyrrk"},
    {2572642340u, "Ship_Scout_10_id102_Na'Takath_0_T0_Kyyrrk"},
    {2241262268u, "Ship_Scout_10_id102_Na'Takath_0_T1"},
    {3608644912u, "Ship_Scout_10_id102_Na'Takath_0_T2"},
    {2533368566u, "Ship_Scout_10_id102_Na'Takath_0_T3"},
    {2640629531u, "Ship_Scout_10_id102_Na'Takath_0_T4"},
    {3797399365u, "Ship_Scout_10_id102_Na'Takath_0_T5"},
    {442737456u, "Ship_Scout_10_id102_Na'Takath_0_T6"},
    {1050644434u, "Ship_Scout_10_id102_Na'Takath_0_Gold_T0"},
    {1773725562u, "Ship_Scout_11_id102_Na'Takath_1_T0"},
    {3305884787u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T0"},
    {671798792u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T0_premium"},
    {2173893758u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T1"},
    {1797850871u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T2"},
    {4020305599u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T3"},
    {920190669u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T4"},
    {174412673u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T5"},
    {2475824969u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_T6"},
    {1220027408u, "Ship_Scout_07_id103_Shaan'Ra-Grth_0_Gold_T0"},
    {3720554086u, "Ship_Scout_08_id103_Shaan'Ra-Grth_1_T0"},
    {516436726u, "Ship_Fighter_15_id110_Chu'Koth_0_T0"},
    {1137707833u, "Ship_Fighter_15_id110_Chu'Koth_0_T1"},
    {3934345057u, "Ship_Fighter_15_id110_Chu'Koth_0_T2"},
    {2568100796u, "Ship_Fighter_15_id110_Chu'Koth_0_T3"},
    {881499416u, "Ship_Fighter_15_id110_Chu'Koth_0_T4"},
    {1323718794u, "Ship_Fighter_15_id110_Chu'Koth_0_T5"},
    {1326960180u, "Ship_Fighter_15_id110_Chu'Koth_0_T6"},
    {695741292u, "Ship_Fighter_15_id110_Chu'Koth_0_Gold_T0"},
    {1366209922u, "Ship_Fighter_11_id101_Gl'KaMesh_0_T0"},
    {1231441333u, "Ship_Fighter_11_id101_Gl'KaMesh_0_T1"},
    {962248472u, "Ship_Fighter_11_id101_Gl'KaMesh_0_T2"},
    {2309809401u, "Ship_Fighter_11_id101_Gl'KaMesh_0_T3"},
    {3273374988u, "Ship_Fighter_11_id101_Gl'KaMesh_0_T4"},
    {1883296247u, "Ship_Fighter_11_id101_Gl'KaMesh_0_T5"},
    {1356050616u, "Ship_Fighter_11_id101_Gl'KaMesh_0_T6"},
    {221019591u, "Ship_Fighter_11_id101_Gl'KaMesh_0_Gold_T0"},
    {3546205960u, "Ship_Fighter_12_id108_Mar'Dk_0_T0"},
    {3225926223u, "Ship_Fighter_12_id108_Mar'Dk_0_T1"},
    {3952569803u, "Ship_Fighter_12_id108_Mar'Dk_0_T2"},
    {831768075u, "Ship_Fighter_12_id108_Mar'Dk_0_T3"},
    {2947349024u, "Ship_Fighter_12_id108_Mar'Dk_0_T4"},
    {3098530756u, "Ship_Fighter_12_id108_Mar'Dk_0_T5"},
    {1102694968u, "Ship_Fighter_12_id108_Mar'Dk_0_T6"},
    {2941321956u, "Ship_Fighter_12_id108_Mar'Dk_0_Gold_T0"},
    {3705344224u, "Ship_Fighter_12_id108_Mar'Dk_0_Gold_T1"},
    {3197167947u, "Ship_Fighter_12_id108_Mar'Dk_0_Gold_T2"},
    {3165271408u, "Ship_Fighter_12_id108_Mar'Dk_0_Gold_T3"},
    {2220405091u, "Ship_Fighter_12_id108_Mar'Dk_0_Gold_T4"},
    {2851316875u, "Ship_Fighter_12_id108_Mar'Dk_0_Gold_T5"},
    {1279693586u, "Ship_Fighter_12_id108_Mar'Dk_0_Gold_T6"},
    {158392514u, "Ship_Fighter_13_id108_Mar'Dk_1_T0"},
    {3020631563u, "Ship_Gunship_08_id109_Scorpion_0_T0"},
    {3498624659u, "Ship_Gunship_08_id109_Scorpion_0_T0_premium"},
    {2592032744u, "Ship_Gunship_08_id109_Scorpion_0_T1"},
    {1633643432u, "Ship_Gunship_08_id109_Scorpion_0_T2"},
    {2524946866u, "Ship_Gunship_08_id109_Scorpion_0_T3"},
    {1911558714u, "Ship_Gunship_08_id109_Scorpion_0_T4"},
    {896707342u, "Ship_Gunship_08_id109_Scorpion_0_T5"},
    {2582118602u, "Ship_Gunship_08_id109_Scorpion_0_T6"},
    {2368683661u, "Ship_Gunship_08_id109_Scorpion_0_Gold_T0"},
    {1128542338u, "Ship_Gunship_06_id107_Shamash_0_T0"},
    {3102230556u, "Ship_Gunship_06_id107_Shamash_0_T1"},
    {3754307323u, "Ship_Gunship_06_id107_Shamash_0_T2"},
    {679187771u, "Ship_Gunship_06_id107_Shamash_0_T3"},
    {4058761230u, "Ship_Gunship_06_id107_Shamash_0_T4"},
    {1723478582u, "Ship_Gunship_06_id107_Shamash_0_T5"},
    {3248776795u, "Ship_Gunship_06_id107_Shamash_0_T6"},
    {353778122u, "Ship_Gunship_06_id107_Shamash_0_Gold_T0"},
    {3458065402u, "Ship_Gunship_05_id122_Shamash_II_T0"},
    {3969043882u, "Ship_Gunship_05_id122_Shamash_II_T1"},
    {3458254268u, "Ship_Gunship_05_id122_Shamash_II_T2"},
    {2009240231u, "Ship_Gunship_05_id122_Shamash_II_T3"},
    {2694691870u, "Ship_Gunship_05_id122_Shamash_II_T4"},
    {1881778462u, "Ship_Gunship_05_id122_Shamash_II_T5"},
    {3084975958u, "Ship_Gunship_05_id122_Shamash_II_T6"},
    {798752596u, "Ship_Gunship_05_id122_Shamash_II_template"},
    {1821734081u, "Ship_Scout_03_id206_Moornta_0_T0"},
    {1794147265u, "Ship_Scout_03_id206_Moornta_0_T1"},
    {2946067835u, "Ship_Scout_03_id206_Moornta_0_T2"},
    {1112784099u, "Ship_Scout_03_id206_Moornta_0_T3"},
    {2522176043u, "Ship_Scout_03_id206_Moornta_0_T4"},
    {4000309119u, "Ship_Scout_03_id206_Moornta_0_T5"},
    {2016317860u, "Ship_Scout_03_id206_Moornta_0_T6"},
    {4045020312u, "Ship_Scout_03_id206_Moornta_0_Gold_T0"},
    {1346468398u, "Ship_Scout_04_id206_Moornta_1_T0"},
    {3607944591u, "Ship_Fighter_01_id210_Aegir_0_T0"},
    {2234637372u, "Ship_Fighter_01_id210_Aegir_0_T1"},
    {919619747u, "Ship_Fighter_01_id210_Aegir_0_T2"},
    {2875901416u, "Ship_Fighter_01_id210_Aegir_0_T3"},
    {1484809508u, "Ship_Fighter_01_id210_Aegir_0_T4"},
    {541854508u, "Ship_Fighter_01_id210_Aegir_0_T5"},
    {5869087u, "Ship_Fighter_01_id210_Aegir_0_T6"},
    {1193874705u, "Ship_Fighter_01_id210_Aegir_0_Gold_T0"},
    {1729107388u, "Ship_Fighter_01_Aegir_Invincible"},
    {736043442u, "Ship_Fighter_03_id201_AtaunoRheep_0_T0"},
    {4245703086u, "Ship_Fighter_03_id201_AtaunoRheep_0_T1"},
    {2145670489u, "Ship_Fighter_03_id201_AtaunoRheep_0_T2"},
    {3708111885u, "Ship_Fighter_03_id201_AtaunoRheep_0_T3"},
    {817143521u, "Ship_Fighter_03_id201_AtaunoRheep_0_T4"},
    {869447507u, "Ship_Fighter_03_id201_AtaunoRheep_0_T5"},
    {1404941100u, "Ship_Fighter_03_id201_AtaunoRheep_0_T6"},
    {2632946698u, "Ship_Fighter_03_id201_AtaunoRheep_0_Gold_T0"},
    {596844924u, "Ship_Fighter_03_id201_AtaunoRheep_0_Gold_T1"},
    {503950968u, "Ship_Fighter_03_id201_AtaunoRheep_0_Gold_T2"},
    {409940638u, "Ship_Fighter_03_id201_AtaunoRheep_0_Gold_T3"},
    {3067670944u, "Ship_Fighter_03_id201_AtaunoRheep_0_Gold_T4"},
    {2817475300u, "Ship_Fighter_03_id201_AtaunoRheep_0_Gold_T5"},
    {361185933u, "Ship_Fighter_03_id201_AtaunoRheep_0_Gold_T6"},
    {2769253695u, "Ship_Fighter_04_id201_AtaunoRheep_1_T0"},
    {1613074451u, "Ship_Fighter_04_id201_AtaunoRheep_1_T1"},
    {1081877412u, "Ship_Fighter_04_id201_AtaunoRheep_1_T2"},
    {720287323u, "Ship_Fighter_04_id201_AtaunoRheep_1_T3"},
    {2355235974u, "Ship_Fighter_04_id201_AtaunoRheep_1_T4"},
    {2281107755u, "Ship_Fighter_04_id201_AtaunoRheep_1_T5"},
    {2839226548u, "Ship_Fighter_04_id201_AtaunoRheep_1_T6"},
    {1262559649u, "Ship_Fighter_04_id201_AtaunoRheep_2_T0"},
    {1374548415u, "Ship_Fighter_02_id205_ShoterPaah_0_T0"},
    {1608011477u, "Ship_Fighter_02_id205_ShoterPaah_0_T1"},
    {3765891196u, "Ship_Fighter_02_id205_ShoterPaah_0_T2"},
    {3888724622u, "Ship_Fighter_02_id205_ShoterPaah_0_T3"},
    {2663479615u, "Ship_Fighter_02_id205_ShoterPaah_0_T4"},
    {2401948391u, "Ship_Fighter_02_id205_ShoterPaah_0_T5"},
    {1546097003u, "Ship_Fighter_02_id205_ShoterPaah_0_T6"},
    {2335462464u, "Ship_Fighter_02_id205_ShoterPaah_0_Gold_T0"},
    {4291794213u, "Ship_Gunship_01_id207_Nestaar_0_T0"},
    {3091746781u, "Ship_Gunship_01_id207_Nestaar_0_T1"},
    {3102811722u, "Ship_Gunship_01_id207_Nestaar_0_T2"},
    {3430828027u, "Ship_Gunship_01_id207_Nestaar_0_T3"},
    {4119349372u, "Ship_Gunship_01_id207_Nestaar_0_T4"},
    {4195466278u, "Ship_Gunship_01_id207_Nestaar_0_T5"},
    {1343325333u, "Ship_Gunship_01_id207_Nestaar_0_T6"},
    {2418153458u, "Ship_Gunship_01_id207_Nestaar_0_Gold_T0"},
    {1440994842u, "Ship_Gunship_09_id209_Sona-The_0_T0"},
    {1993612063u, "Ship_Gunship_09_id209_Sona-The_0_Gold_T0"},
    {2921263692u, "Ship_Scout_01_id208_Sutoe-Shii_0_T0"},
    {2661575774u, "Ship_Scout_01_id208_Sutoe-Shii_0_T0_Event"},
    {1609276351u, "Ship_Scout_01_id208_Sutoe-Shii_0_T0_Saya"},
    {3019752239u, "Ship_Scout_01_id208_Sutoe-Shii_0_T0_Saya"},
    {919920832u, "Ship_Scout_01_id208_Sutoe-Shii_0_T1"},
    {546515659u, "Ship_Scout_01_id208_Sutoe-Shii_0_T2"},
    {3750009592u, "Ship_Scout_01_id208_Sutoe-Shii_0_T3"},
    {555375143u, "Ship_Scout_01_id208_Sutoe-Shii_0_T4"},
    {2338422436u, "Ship_Scout_01_id208_Sutoe-Shii_0_T5"},
    {2269284362u, "Ship_Scout_01_id208_Sutoe-Shii_0_T6"},
    {3494849440u, "Ship_Scout_01_id208_Sutoe-Shii_0_Gold_T0"},
    {1047965153u, "Ship_Scout_02_id208_Sutoe-Shii_1_T0"},
    {1062813594u, "Ship_Fighter_16_Retro_0_T0"},
    {987850239u, "Ship_Fighter_16_Retro_000_Gold"},
    {2974131807u, "Ship_Gunship_12_id020_DragonShip_0_T0"},
    {2451459024u, "Ship_Gunship_12_id020_DragonShip_0_T1"},
    {2144106016u, "Ship_Gunship_12_id020_DragonShip_0_T2"},
    {178368619u, "Ship_Gunship_12_id020_DragonShip_0_T3"},
    {1511774978u, "Ship_Gunship_12_id020_DragonShip_0_T4"},
    {3442948028u, "Ship_Gunship_12_id020_DragonShip_0_T5"},
    {1606645611u, "Ship_Gunship_12_id020_DragonShip_0_T6"},
    {4187399247u, "Ship_Gunship_02_id222_Khador_0_T0"},
    {1293047962u, "Ship_Gunship_02_id222_Khador_0_T1"},
    {693519722u, "Ship_Gunship_02_id222_Khador_0_T2"},
    {1747691047u, "Ship_Gunship_02_id222_Khador_0_T3"},
    {216227140u, "Ship_Gunship_02_id222_Khador_0_T4"},
    {746627135u, "Ship_Gunship_02_id222_Khador_0_T5"},
    {2155514032u, "Ship_Gunship_02_id222_Khador_0_T6"},
    {3856105429u, "Ship_Gunship_02_id222_Khador_0_Gold_T0"},
    {3147400444u, "Ship_Gunship_02_id222_Khador_E2017S03"},
    {484240280u, "Ship_Gunship_13_id002_Veteran_0_T0"},
    {3529625917u, "Ship_Gunship_13_id002_Veteran_0_T1"},
    {2085617617u, "Ship_Gunship_13_id002_Veteran_0_T2"},
    {2634247373u, "Ship_Gunship_13_id002_Veteran_0_T3"},
    {276319845u, "Ship_Gunship_13_id002_Veteran_0_T4"},
    {2026049742u, "Ship_Gunship_13_id002_Veteran_0_T5"},
    {1214334821u, "Ship_Gunship_13_id002_Veteran_0_T6"},
    {2602300906u, "Ship_Gunship_13_id002_Veteran_0_T7"},
    {3125208615u, "Ship_Gunship_13_id002_Veteran_E2017S01"},
};
static int ShipOrderRank(uint32_t uid)
{
    for (int i = 0; i < static_cast<int>(sizeof(kShipOrder) / sizeof(kShipOrder[0])); i++)
        if (kShipOrder[i].uid == uid) return i;
    return 1000;
}
static uint32_t ShipOrderCompareUid(uint32_t ua, uint32_t ub)
{
    const int ra = ShipOrderRank(ua), rb = ShipOrderRank(ub);
    if (ra != rb) return ra < rb ? 1 : 0;
    return ua > ub ? 1 : 0;
}
static uint32_t ShipOrderCompare(uintptr_t a, uintptr_t b)
{
    if (!a || !b) return a ? 1 : 0;
    return ShipOrderCompareUid(*(uint32_t*)(a + 0x10), *(uint32_t*)(b + 0x10));
}
static uint32_t ShipOrderCompareMediator(uintptr_t self, uint32_t ua, uint32_t ub)
{
    (void)self;
    return ShipOrderCompareUid(ua, ub);
}
static uint32_t WeaponOrderCompareMediator(uintptr_t self, uint32_t ua, uint32_t ub)
{
    (void)self;
    const int ra = WeaponOrderRank(ua), rb = WeaponOrderRank(ub);
    if (ra != rb) return ra < rb ? 1 : 0;
    return ua > ub ? 1 : 0;
}
void InstallShipOrder()
{
    const uintptr_t cmp = resolve_sym2("_ZN8ShipData21compareByPorwerRatingEPKS_S1_") & ~1u;
    const uintptr_t med = resolve_sym2("_ZN3GUI18ShipSelectMediator20compareByPowerRatingEjj") & ~1u;
    static const uint16_t kShipCmpHead[] = {0xb5f0, 0xaf03, 0xb081, 0x460c};
    static const uint16_t kShipMedHead[] = {0xb5f0, 0xaf03, 0xb081, 0x4615};
    if (!cmp || (cmp & 3) != 0 || check_hook(cmp, kShipCmpHead, 4, (uintptr_t)&ShipOrderCompare) != 1 ||
        !med || (med & 3) != 0 || check_hook(med, kShipMedHead, 4, (uintptr_t)&ShipOrderCompareMediator) != 1) {
        glog("ordem naves: v38.19 comparadores nao como esperado, ordem original por power mantida (fail-closed)");
        return;
    }
    install_hook_stub(cmp, (uintptr_t)&ShipOrderCompare, "ship::compareByPorwerRating");
    install_hook_stub(med, (uintptr_t)&ShipOrderCompareMediator, "shipselect::compareByPowerRating");
    glog("ordem naves: v38.19 hangar por raca DECLARADA (Terran/Vossk/Nivelian/especiais, Scout/Fighter/Gunship, familia alfabetica, variantes junto da base, 291 entidades; comparadores power substituidos nos dois sorts, save/posse/equipado/pecas/niveis/MK intactos)");
}

void InstallEvents()
{
    F_ev.parse = resolve_sym2("_ZN8protobuf11MessageLite14ParseFromArrayEPKvi");
    F_ev.mission_default = resolve_sym2("_ZN7network5model7Mission16default_instanceEv");
    F_ev.mission_new = resolve_sym2("_ZNK7network5model7Mission3NewEv");
    F_ev.mission_merge = resolve_sym2("_ZN7network5model7Mission9MergeFromERKS1_");
    F_ev.coll_default = resolve_sym2("_ZN7network5model10Collection16default_instanceEv");
    F_ev.coll_new = resolve_sym2("_ZNK7network5model10Collection3NewEv");
    F_ev.set_seasons = resolve_sym2("_ZN17PlayerDataManager15setEventSeasonsERKN7network5model10CollectionE");
    F_ev.message_of_type = resolve_sym2("_ZN5proto20messageOfTypeWithUIDEPNS_10CollectionEij");
    F_ev.add_ship = resolve_sym2("_ZN11progression11ServiceBase13addUniqueShipERKN5proto6EntityERN7network5model10CollectionE");
    F_ev.add_weapon_bp = resolve_sym2("_ZN11progression11ServiceBase24addUniqueWeaponBlueprintERKN5proto6EntityERN7network5model10CollectionE");
    F_ev.add_weapon = resolve_sym2("_ZN11progression11ServiceBase15addUniqueWeaponERKN5proto6EntityERN7network5model10CollectionE");
    if (!F_ev.add_weapon)
        glog("migracao armas v38.76: addUniqueWeapon NAO resolvido, migracao Fase 2 recusada (fail-closed, planos intactos)");
    else
        glog("migracao armas v38.76: Fase 2 instalada correcao amountFound ausente=0 (23 armas sem-blueprint, condicao=evento da completa, compensacao creditos preco x pecas/necessarias, MT nao devolve, idempotente, antes catch-up/drops, sem hook novo)");
    F_ev.find_weapon = resolve_sym2("_ZN7network5model10findWeaponERNS0_10CollectionEj");
    F_ev.add_ship_bp = resolve_sym2("_ZN11progression11ServiceBase22addUniqueShipBlueprintERKN5proto6EntityERN7network5model10CollectionE");
    F_ev.find_ship = resolve_sym2("_ZN7network5model8findShipERNS0_10CollectionEj");
    if (!F_ev.add_ship_bp || !F_ev.find_ship)
        glog("blueprint naves: addUniqueShipBlueprint/findShip NAO resolvidos, concessao recusada (fail-closed)");
    else
        glog("blueprint naves: v38.12 hibrido instalado (Moornta/Shamash boss provado catch-up estado + trava declarada NAO-original 7 naves; Betty pronta loja 150 MT v38.87 fora da tabela; K'ssshar conversao declarada; sem ensure-all/placeholder farm)");
    glog("betty v38.87: pronta na loja Ship_Shop_BettyII 150 MT sem trava PL25, migracao plano->compensacao 32900xpecas/170 creditos MT nao devolve, montada marca evento-loja sem pagar, contratos/docas sem pecas Betty, Dharvok sem plano, oferta escondida se migracao recusar, sem hook novo");
    glog("blueprint armas: v38.77 Fase 3 catch-up 11 blueprint prog=0 projeto liberado (sem trava; escala pecas 8,8,8,9,10,10,11,11,13,17,22; foco automatico mais fraca incompleta; 23 rotas completas Fase 2 fora do catch-up)");
    glog("blueprint armas evento: v38.18 BurstLaser_LV1 sem blueprint por decisao do Joelmir, plano gravado removido so lock 2; travas PL das 11 removidas na Fase 3 v38.77");
    glog("blueprint armas: v38.15 fix lookup entity objectType 4416422 (field number Collection nao e objectType; concessao v38.11/v38.13 nunca disparou no telefone)");
    glog("armas evento: v38.17 nomes/categorias 9 armas (GuiAttribute completo nos dados; 4 localizacao existente, 5 declarados padrao quadros tipo+MK; sem tocar concessoes/pecas/power)");
    F_ev.equip_ship = resolve_sym2("_ZN11progression23ProgressionEventService9equipShipERN7network5model4ShipERKNS2_10CollectionES7_");
    F_ev.player_default = resolve_sym2("_ZN7network5model6Player16default_instanceEv");
    F_ev.player_new = resolve_sym2("_ZNK7network5model6Player3NewEv");
    F_ev.player_merge = resolve_sym2("_ZN7network5model6Player9MergeFromERKS1_");
    F_ev.clock = resolve_sym2("_ZN2ae16monotonicClockMsEv");
    const uintptr_t create = resolve_sym2("_ZN11progression14MissionService6createERN7network5model10CollectionEiiRKNS0_15MissionLocationE");
    if (!F_ev.parse || !F_ev.mission_default || !F_ev.mission_new || !F_ev.mission_merge || !F_ev.coll_default ||
        !F_ev.coll_new || !F_ev.set_seasons || !F_ev.message_of_type || !F_ev.add_ship || !F_ev.equip_ship ||
        !F_ev.player_default || !F_ev.player_new || !F_ev.player_merge || !F_ev.clock || !create) {
        glog("events: game functions not found, no events");
        return;
    }
    F_ev.create = create;
    /* v19 test grant: same save functions the shop uses (proven symbols). */
    F_ev.set_state = resolve_sym2("_ZN17PlayerDataManager8setStateEN22PlayerDataManagerState4EnumE");
    F_ev.set_player = resolve_sym2("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE");
    F_ev.set_ships = resolve_sym2("_ZN17PlayerDataManager8setShipsERKN7network5model10CollectionE");
    F_ev.set_weapons = resolve_sym2("_ZN17PlayerDataManager10setWeaponsERKN7network5model10CollectionE");
    F_ev.set_devices = resolve_sym2("_ZN17PlayerDataManager10setDevicesERKN7network5model10CollectionE");
    F_ev.write_file = resolve_sym2("_ZN11progression9writeFileERN2ae8resource14RootFileSystemERKNSt6__ndk112basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEERKN8protobuf7MessageE");
    F_ev.serialize = resolve_sym2("_ZNK8protobuf11MessageLite17SerializeToStringEPNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE");
    if (!F_ev.serialize)
        glog("events: SerializeToString not found, season-ship grant/catch-up refused (presence unverifiable)");
    if (!F_ev.set_state || !F_ev.set_player || !F_ev.set_ships || !F_ev.set_weapons || !F_ev.set_devices ||
        !F_ev.write_file) {
        glog("test grant v19: save functions not found, grant not installed");
        glog("test grant v23: save functions not found, grant not installed");
    } else {
        glog("test grant v19: installed (one-time +99999 MT +999999 credits, marker test-grant-v19.done)");
        glog("test grant v23: installed (one-time +999999 MT +999999 credits, marker test-grant-v23.done, stable player id only)");
        glog("grant v38.137: instalado unico +9999 MT testar eventos marcador test-grant-v38.137-9999mt.done id estavel idempotente IRREVERSIVEL backup primeiro");
    }
    glog("events: %d seasons in order, free challenges, %s", kEvSeasonCount, "all 12 challenges open (no daily timer)");
}

/* ================================================================== */
/* Event skip (v18) — LocalDataManager::skipEventChallenge(jj).        */
/*                                                                     */
/* The "Pular" button on an event challenge called the server path:   */
/* EventSeriesView::handleSkip -> EventSeriesMediator::skipChallenge   */
/* (sets mediator flag [+0x5c]=1) -> ServerDataProxy::skipEventChallenge */
/* (data-manager vtable +0x70) -> LocalDataManager::skipEventChallenge,*/
/* which in the 116 build is a "Not implemented" stub (byte-pattern   */
/* identical boilerplate to the gacha openGachaChest stub; prologue    */
/* b5b0 af02, 0 mod 4, so the same 8-byte full-replace hook applies).  */
/* The bridge has no skip handling. This hook replaces the stub.      */
/*                                                                     */
/* Derivation (dedicated v18 work, verified with several signals):    */
/* 1. PRICES — all 48 extracted from the 116 data.pdb                  */
/*    FreelanceChallenge records (field 4313340 =                     */
/*    kSkipMhaantiqPrice; the v14 report misread the mangled-name     */
/*    length as the field number 29). UID = CRC32(challenge GUID),    */
/*    verified against each record's field 3 for all 48; stake        */
/*    matches events_data.inc 48/48. Prices repeat by season          */
/*    position: C01/C02=15, C03-C05=60, C06-C08=135, C09-C11=180,     */
/*    C12=225 MT (see skip_prices.inc).                               */
/* 2. REWARD SEMANTICS — skip marks the challenge done and deducts    */
/*    the price, but grants NO win rewards (xp/credits/MT). Proven:   */
/*    SkipEventChallengeTask::executeInner (0x1393e0d) only builds the */
/*    result message (challengeId string) — no currency/xp writes;    */
/*    EventSeriesView::updateSeriesDetailsAfterSkip (0x130b411) only   */
/*    refreshes UI state (flag [+0x2c5]=1, recompute states,          */
/*    animations) — no reward granting; ServerDataManager::           */
/*    skipEventChallenge (0xfae3e5) only looks the challenge up and   */
/*    registers the task — no deduction or grant in the client (the   */
/*    server did the deduction). Win rewards are tied to actually     */
/*    playing and winning the mission (EventsMissionFinished).         */
/* 3. SkipChallenge RESULT — field 1 = nested "links" message, field  */
/*    2 = "challengeId" string (SerializeWithCachedSizes 0x17593a0;   */
/*    kLinks=1, kChallengeId=2 from .rodata). The local hook does not */
/*    need to build this message: it applies the result directly.     */
/*                                                                     */
/* The server looks the challenge up by the SECOND arg (UID). The     */
/* hook matches EITHER arg against the 48 known UIDs (robust to arg   */
/* order). Fail-safe: unknown challenge, missing player, or           */
/* insufficient MT -> NO deduction, "Failed" error shown (same        */
/* emitError path the stub and the gacha use). Already-done -> no     */
/* second charge. Season completion (12/12) grants the season ship,   */
/* as on a win. The UI refreshes via EvPublish (setEventSeasons),     */
/* the loader's proven event-data path; the mediator's type-11        */
/* in-place animation does not fire (no task completion), but the     */
/* data is correct and the screen shows the challenge done.           */
/* ================================================================== */

static void EvSkipEmitError(uintptr_t dm, const char* title, const char* message)
{
    if (!F_ev.skip_error_ctor || !F_ev.skip_error_dtor || !F_ev.skip_emit_error) return;
    using ErrorCtorFn = void (*)(uintptr_t, const std::string*, int);
    using ErrorDtorFn = void (*)(uintptr_t);
    using EmitErrorFn = void (*)(uintptr_t, const std::string*, uintptr_t);
    alignas(8) uint8_t errbuf[32];
    const std::string t(title), m(message);
    ((ErrorCtorFn)F_ev.skip_error_ctor)((uintptr_t)errbuf, &m, 0);
    ((EmitErrorFn)F_ev.skip_emit_error)(dm, &t, (uintptr_t)errbuf);
    ((ErrorDtorFn)F_ev.skip_error_dtor)((uintptr_t)errbuf);
}

/* Season-ship grant on completion by skip (v35: unified grant with
 * explicit persistence; the old version created the ship in memory,
 * wrote only the marker, and lost the ship — DIAGNOSTICO-VETERAN.md). */
static void EvSkipGrantSeasonShip(uintptr_t dm, uintptr_t player)
{
    if (!dm || !player || g_ev_state.season >= kEvSeasonCount) return;
    EvGrantSeasonShip(dm, player, g_ev_state.season, "skip");
}

/* Full replacement of LocalDataManager::skipEventChallenge(jj). */
/* r0 = this (LocalDataManager*), r1/r2 = the two uint32 args (the    */
/* server looks the challenge up by the 2nd arg = challenge UID).     */
/* v20: on a successful skip, g_ev_skip_applied is set so the         */
/* mediator post-hook (InstallEventSkipRefresh) can refresh the UI.   */
static bool g_ev_skip_applied = false;
static std::string g_ev_skip_guid;
static int g_ev_skip_index = -1;
static int64_t g_ev_skip_at = 0;  // client seconds when the skip applied (stale-flag guard)
static void EvSkipHook(uintptr_t dm, uint32_t a, uint32_t b)
{
    const EvSkipPrice* rec = nullptr;
    for (const EvSkipPrice& r : kEvSkipPrices)
        if (r.uid == b) { rec = &r; break; }
    if (!rec)
        for (const EvSkipPrice& r : kEvSkipPrices)
            if (r.uid == a) { rec = &r; break; }
    if (!rec) {
        glog("events: skip: unknown challenge (args %u, %u), no MT deducted", a, b);
        EvSkipEmitError(dm, "Failed", "Not implemented");
        return;
    }
    const uintptr_t player = dm ? *(uintptr_t*)(dm + kEvDmPlayer) : 0;
    if (!player) {
        glog("events: skip: no player, %s not skipped", rec->name);
        EvSkipEmitError(dm, "Failed", "Not implemented");
        return;
    }
    EvEnsureState(player);
    if (g_ev_state.done.count(rec->guid)) {
        glog("events: skip: %s already done, no MT deducted", rec->name);
        return;
    }
    const int64_t balance = static_cast<int64_t>(*(uint64_t*)(player + kEvPlayerMhaantiqs));
    if (balance < rec->price) {
        glog("events: skip: %s (%d MT) refused: balance %lld MT", rec->name, rec->price,
             static_cast<long long>(balance));
        EvSkipEmitError(dm, "Failed", "Not enough Mhaan-Tiq");
        return;
    }
    *(uint64_t*)(player + kEvPlayerMhaantiqs) = static_cast<uint64_t>(balance - rec->price);
    *(uint32_t*)(player + kEvPlayerHasBits) = *(uint32_t*)(player + kEvPlayerHasBits) | kEvMhaantiqsHasBit;
    g_ev_state.done.insert(rec->guid);
    EvSaveState();
    /* v20: the skip applied — tell the mediator post-hook to refresh
     * the UI (view vector patch + type-11 dispatch). The index is the
     * challenge's position in the current season (-1 if it is from
     * another season — the post-hook then falls back to the GUID). */
    g_ev_skip_applied = true;
    g_ev_skip_guid = rec->guid;
    g_ev_skip_index = -1;
    g_ev_skip_at = EvClientNow();
    if (g_ev_state.season < kEvSeasonCount) {
        const EventSeasonDef& s0 = kEventSeasons[g_ev_state.season];
        for (int i = 0; i < kEvChallengesPerSeason; i++)
            if (rec->guid == EvChallenge(s0, i).id) g_ev_skip_index = i;
    }
    if (g_ev_state.season < kEvSeasonCount) {
        const EventSeasonDef& s = kEventSeasons[g_ev_state.season];
        bool in_current = false;
        for (int i = 0; i < kEvChallengesPerSeason; i++)
            if (rec->guid == EvChallenge(s, i).id) in_current = true;
        if (in_current && EvWonCount(s) == kEvChallengesPerSeason) {
            g_ev_state.completed_at = time(nullptr);
            EvSaveState();
            EvSkipGrantSeasonShip(dm, player);
        }
        const uintptr_t missions = dm ? *(uintptr_t*)(dm + kEvDmMissions) : 0;
        const auto links = missions ? EvChallengeMissions(missions)
                                    : std::vector<std::pair<std::string, std::string>>();
        EvPublish(dm, EvSeasonBytes(s, player, links));
    } else {
        EvPublish(dm, {});
    }
    const int won = g_ev_state.season < kEvSeasonCount ? EvWonCount(kEventSeasons[g_ev_state.season]) : 0;
    glog("events: challenge %s skipped (-%d MT, balance %lld MT, no win rewards), %d of 12 done",
         rec->name, rec->price, static_cast<long long>(balance - rec->price), won);
}

void InstallEventSkip()
{
    auto E = [&](const char* n) {
        const uintptr_t a = resolve_sym2(n);
        if (!a) glog("events: skip: missing %s", n);
        return a;
    };
    F_ev.skip_error_ctor = E("_ZN7network5ErrorC1ERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS0_"
                            "4Type4EnumE");
    F_ev.skip_error_dtor = E("_ZN7network5ErrorD2Ev");
    F_ev.skip_emit_error = E("_ZN17PlayerDataManager9emitErrorERKNSt6__ndk112basic_stringIcNS0_11char_traitsIcEENS0_"
                            "9allocatorIcEEEERKN7network5ErrorE");
    if (!F_ev.skip_error_ctor || !F_ev.skip_error_dtor || !F_ev.skip_emit_error || !F_ev.set_seasons) {
        glog("events: skip: game functions not found, not installed");
        return;
    }
    // Full-replace hook (8 B). skipEventChallenge is 0 mod 4; its prologue
    // is b5b0 af02 (push {r4,r5,r7,lr}; add r7,sp,#8) — identical to the
    // gacha openGachaChest stub prologue.
    static const uint16_t kSkipHead[] = {0xb5b0, 0xaf02};
    const uintptr_t skip = resolve_sym2("_ZN16LocalDataManager18skipEventChallengeEjj") & ~1u;
    if (!skip || (skip & 3) != 0 || check_hook(skip, kSkipHead, 2, 0) != 1) {
        glog("events: skip: skipEventChallenge prologue not as expected (0x%08lx), not installed",
             (unsigned long)skip);
        return;
    }
    if (!install_hook_stub(skip, (uintptr_t)&EvSkipHook, "events::skipEventChallenge")) {
        glog("events: skip: hook not installed");
        return;
    }
    glog("events: skip installed (48 prices: 15/60/135/180/225 MT, no win rewards on skip)");
}

/* ================================================================== */
/* Event-skip UI refresh + ticket display (v20).                        */
/*                                                                     */
/* PROBLEM 1 (phone-proven v19, log wave1_7_uiam.log line 11425 +     */
/* 34x "already done"): the skip APPLIED in data (-15 MT, 1 of 12)    */
/* but the event screen never changed — DIA 1 stayed highlighted,     */
/* the PULAR button stayed — because PlayerDataManager::               */
/* setEventSeasons (0xf9d19d) is a plain store: it updates the data   */
/* manager's proto but never notifies the mediator/view. The view     */
/* keeps its own challenge vector (view+0x258 -> series -> vector at  */
/* +0x28, 0x60-byte elements, state at element+0x1c) built at setup,  */
/* and the mediator's type-11 result path reads that STALE vector.    */
/*                                                                     */
/* FIX: trampoline-hook EventSeriesMediator::skipChallenge (0x1238d71, */
/* prologue push.w {r4-r8,lr}; add r7,sp,#0xc; mov r5,r1 — 8 B,      */
/* position-independent, 0 mod 4). The original runs first: it sets   */
/* mediator flag [+0x5c]=1 and calls the proxy chain, which runs our  */
/* EvSkipHook synchronously (data change + g_ev_skip_applied). The     */
/* post-hook then, ONLY when a skip actually applied in this call:    */
/*   (a) patches the view's challenge vector — the skipped element's   */
/*       state -> 3 (SKIPPED, local; updateSeriesDetailsAfterSkip      */
/*       counts states {2,3,4} as done), matched by GUID string, with */
/*       an index fallback (challenge index % 6 in the current series, */
/*       state sanity-checked);                                        */
/*   (b) dispatches the game's own type-11 result through              */
/*       EventSeriesMediator::receiveMessage (0x12389f5): a 0xA0-byte  */
/*       zeroed GuiUpdateMessage, [msg+0]=11, [msg+8]=1. The handler   */
/*       (0x1238ab6) sees flag==1 and byte!=0, calls the view update  */
/*       with [mediator+0x4c], resets the flag, and sends the          */
/*       0xdfec14 notification — exactly the server's SkipChallenge    */
/*       result flow. Refused / already-done / unknown skips set no    */
/*       flag, so nothing is dispatched and no MT is ever deducted     */
/*       twice. EvPublish stays (data correctness on screen reopen).   */
/*                                                                     */
/* PROBLEM 2 (tickets): the ticket timer NEVER ran in projeto 116 —   */
/* the "ticket timer" log lines are old Wave 38 loader runs, and the  */
/* v19 tree has no ticket code. The bridge published proto field 6 as  */
/* always 30; the mediator's cached EventSeasonData (+0x60) is only   */
/* written by EventDataRegistry::updateSeason, which never runs       */
/* offline (setEventSeasons is a plain store). FIX: the loader keeps  */
/* the balance (EvTicketsRecharge, +1/600 s, cap 30) and pushes it    */
/* into the season data the UI reads: proto field 6 in EvSeasonBytes  */
/* (fresh builds via updateSeason) AND, per frame, into the cached    */
/* object via a trampoline post-hook on                                */
/* EventSeriesView::handleChallengeStates (0x1306d79, prologue         */
/* push.w {r4-r8,sb,lr}; add r7,sp,#0xc; sub sp,#0x24 — 8 B,          */
/* position-independent, 0 mod 4). That function runs every frame     */
/* while the series screen is shown and itself reads the balance      */
/* from [view+0x250]+0x60 (vs the cost at [element+0x44]), so the     */
/* patch lands where the UI looks. v38.7 CLOCK FIX (disassembly,   */
/* TICKETS-RELOGIO-EVENTO.md): the v20 guess +0x14 was WRONG --    */
/* +0x14 is the season STATE (enum 0/1/2), so the old patch       */
/* corrupted the state whenever balance < cap and the clock never */
/* moved. timeTillNextTicket() (0xf91725) reads optional<int64>   */
/* at +0xb8 (flag) / +0xc0 (value, client seconds of the next     */
/* free ticket), fed by proto field 8 regeneratedAtClient in      */
/* updateSeason. The post-hook now writes +0xc0/+0xb8 (flag 0     */
/* when full, clock hidden as original) and NEVER touches +0x14;  */
/* EvSeasonBytes also publishes field 8 so fresh builds via       */
/* updateSeason carry the clock.                                  */
/* ================================================================== */

/* Offsets in GUI::EventSeriesMediator / GUI::EventSeriesView /
 * EventSeasonData / EventChallengeData (disassembly, 2026-12-10):    */
static constexpr uintptr_t kEvMedView = 0x4c;       // mediator: EventSeriesView*
static constexpr uintptr_t kEvMedFlag = 0x5c;       // mediator: skip flag (1 = skip in flight)
static constexpr uintptr_t kEvMedSeason = 0x54;     // mediator: shared_ptr<EventSeasonData> (ptr at +0x54, refcount at +0x58)
static constexpr uintptr_t kEvViewSeason = 0x250;   // view: EventSeasonData* (balance at +0x60)
static constexpr uintptr_t kEvViewSeries = 0x258;   // view: EventSeriesData* (challenges vector at +0x28/+0x2c)
static constexpr uintptr_t kEvSeasonTickets = 0x60; // EventSeasonData: eventTickets (int)
static constexpr uintptr_t kEvSeasonState = 0x14;       // EventSeasonData: season state enum 0/1/2 (NEVER write: v20 bug)
static constexpr uintptr_t kEvSeasonNextTicketFlag = 0xb8;  // EventSeasonData: optional flag of next-ticket time
static constexpr uintptr_t kEvSeasonNextTicket = 0xc0;      // EventSeasonData: next-ticket time, client seconds (int64)
static constexpr uintptr_t kEvChallengeState = 0x1c;    // EventChallengeData: local state (3 = SKIPPED)
static constexpr uintptr_t kEvChallengeIdStr = 0x20;    // EventChallengeData: std::string challenge id
static constexpr uintptr_t kEvChallengeSize = 0x60;     // EventChallengeData: element size
/* v38.9 tickets UI visivel (adaptacao NAO-original, TICKETS-UI-VISIVEL.md;
 * disassembly handleChallengeStates 0x1306d78 / updateNavigationButtons
 * 0x1307968 / handleItemInCode 0x1302b90): badgeNext (+0x124) title
 * captionTitel_mc + costs captionCosts_mc (align 0; original: so custo,
 * ou HTML custo/saldo quando saldo<custo); badgeTimer (+0x128) title
 * FREE TICKET IN set at creation, costs caption = formatTimeSpan(
 * timeTillNextTicket) align 1, shown by the original ONLY when
 * saldo<custo. Current challenge element at view+0x25c (state +0x1c,
 * ticket cost +0x44). */
static constexpr uintptr_t kEvViewBadgeNext = 0x124;   // view: badgeNext (START/BUY + custo)
static constexpr uintptr_t kEvViewBadgeTimer = 0x128;  // view: badgeTimer (FREE TICKET IN + relogio)
static constexpr uintptr_t kEvViewChallenge = 0x25c;   // view: EventChallengeData* current
static constexpr uintptr_t kEvChallengeCost = 0x44;    // EventChallengeData: ticket cost
static uintptr_t g_ev_set_caption = 0;  // GUI::BaseMenuItem::setCaption (0x11c7c8d)
static uintptr_t g_ev_item_show = 0;    // GUI::BaseItem::show (0x11c4f4d)
static uintptr_t g_ev_item_hide = 0;    // GUI::BaseItem::hide (0x11c4f35)

static uintptr_t g_ev_skip_mediator_tramp = 0;  // trampoline: EventSeriesMediator::skipChallenge
static uintptr_t g_ev_states_tramp = 0;         // trampoline: EventSeriesView::handleChallengeStates

/* Write the live ticket balance (+ clock) into one EventSeasonData
 * object. Fail-open: a null object or a null season pointer is
 * logged and skipped; nothing else is touched. */
static void EvPatchSeasonDataObject(uintptr_t season, const char* where)
{
    if (!season) return;
    const int64_t now_client = EvClientNow();
    EvTicketsRecharge(now_client);
    const int32_t before_t = *(int32_t*)(season + kEvSeasonTickets);
    const uint8_t before_f = *(uint8_t*)(season + kEvSeasonNextTicketFlag);
    const int64_t before_n = *(int64_t*)(season + kEvSeasonNextTicket);
    const int32_t state = *(int32_t*)(season + kEvSeasonState);  // read-only: v38.7 never writes +0x14
    *(int32_t*)(season + kEvSeasonTickets) = g_ev_state.tickets;
    const bool clock_on = g_ev_state.tickets < kEvTicketCap && g_ev_state.next_ticket_at != 0;
    if (clock_on) {
        *(int64_t*)(season + kEvSeasonNextTicket) = g_ev_state.next_ticket_at;
        *(uint8_t*)(season + kEvSeasonNextTicketFlag) = 1;
    } else {
        *(uint8_t*)(season + kEvSeasonNextTicketFlag) = 0;  // full: clock hidden, as original
    }
    const int64_t remaining = clock_on && now_client ? g_ev_state.next_ticket_at - now_client : 0;
    static int logged = 0;
    if (logged < 3 || before_t != g_ev_state.tickets || before_f != (clock_on ? 1 : 0) ||
        (clock_on && before_n != g_ev_state.next_ticket_at)) {
        logged++;
        glog("events tickets: %s season data 0x%08lx: tickets %d -> %d de %d, next-ticket +0xc0 %lld -> %lld "
             "flag+0xb8 %u -> %u, proximo em %lld s, estado+0x14=%d (intocado)",
             where, (unsigned long)season, before_t, g_ev_state.tickets, kEvTicketCap,
             static_cast<long long>(before_n),
             static_cast<long long>(clock_on ? g_ev_state.next_ticket_at : before_n), before_f,
             clock_on ? 1u : 0u, static_cast<long long>(remaining > 0 ? remaining : 0), state);
    }
}

/* Dispatch the game's own type-11 (SkipChallenge result) message to
 * the mediator. The mediator's skip flag must be 1 (set by the
 * original skipChallenge); otherwise the handler does nothing. */
static void EvDispatchSkipResult(uintptr_t mediator)
{
    if (!mediator || !F_ev.mediator_receive) return;
    const int flag = *(int32_t*)(mediator + kEvMedFlag);
    if (flag != 1 && flag != 3) {
        glog("events: skip ui: mediator flag is %d, not dispatching type-11", flag);
        return;
    }
    alignas(8) uint8_t msgbuf[0xA0];
    memset(msgbuf, 0, sizeof(msgbuf));
    *(int32_t*)(msgbuf + 0) = 11;  // MESSAGE_TYPE
    *(uint8_t*)(msgbuf + 8) = 1;   // result byte (success)
    using RecvFn = void (*)(uintptr_t, const void*);
    ((RecvFn)F_ev.mediator_receive)(mediator, msgbuf);
    glog("events: skip ui: type-11 result dispatched to the mediator (flag was %d, now %d)", flag,
         *(int32_t*)(mediator + kEvMedFlag));
}

/* Post-hook: EventSeriesMediator::skipChallenge(jj). Original first,
 * then the UI refresh — only when EvSkipHook applied a skip in this
 * call (g_ev_skip_applied, fresh within 2 client seconds). */
static void EvMediatorSkipPost(uintptr_t mediator, uint32_t a, uint32_t b)
{
    using SkipFn = void (*)(uintptr_t, uint32_t, uint32_t);
    ((SkipFn)g_ev_skip_mediator_tramp)(mediator, a, b);
    const bool applied = g_ev_skip_applied;
    const std::string guid = g_ev_skip_guid;
    const int index = g_ev_skip_index;
    const int64_t at = g_ev_skip_at;
    g_ev_skip_applied = false;  // always cleared: a stale flag must never refresh a later, refused skip
    if (!applied) return;
    if (F_ev.clock) {
        EvClockOut out;
        using ClockFn = void (*)(EvClockOut*);
        ((ClockFn)F_ev.clock)(&out);
        const int64_t now = out.ok ? static_cast<int64_t>(out.ms / 1000u) : 0;
        if (now && at && now - at > 2) {
            glog("events: skip ui: stale skip flag (%lld s old), not refreshing", static_cast<long long>(now - at));
            return;
        }
    }
    if (!mediator) return;
    /* (a) patch the view's challenge vector. */
    const uintptr_t view = *(uintptr_t*)(mediator + kEvMedView);
    if (!view) {
        glog("events: skip ui: mediator has no view, cannot refresh");
        return;
    }
    const uintptr_t series = *(uintptr_t*)(view + kEvViewSeries);
    bool patched = false;
    if (series) {
        const uintptr_t begin = *(uintptr_t*)(series + 0x28), end = *(uintptr_t*)(series + 0x2c);
        if (begin && end > begin && (end - begin) % kEvChallengeSize == 0 && (end - begin) / kEvChallengeSize <= 12) {
            for (uintptr_t p = begin; p < end; p += kEvChallengeSize) {
                const std::string eid = ReadStdString(p + kEvChallengeIdStr);
                const int st = *(int32_t*)(p + kEvChallengeState);
                glog("events: skip ui: element %s state %d", eid.c_str(), st);
                if (!guid.empty() && eid == guid) {
                    *(int32_t*)(p + kEvChallengeState) = 3;  // SKIPPED (local)
                    patched = true;
                    glog("events: skip ui: element %s state %d -> 3 (SKIPPED)", eid.c_str(), st);
                }
            }
            if (!patched && index >= 0) {
                const uintptr_t p = begin + static_cast<uintptr_t>(index % 6) * kEvChallengeSize;
                const int st = *(int32_t*)(p + kEvChallengeState);
                const std::string eid = ReadStdString(p + kEvChallengeIdStr);
                if (st == 0 || st == 1 || st == 2) {  // not already done — do not touch a finished element
                    *(int32_t*)(p + kEvChallengeState) = 3;
                    patched = true;
                    glog("events: skip ui: element %s (index %d) state %d -> 3 by index fallback", eid.c_str(), index, st);
                }
            }
        } else {
            glog("events: skip ui: series vector looks wrong (begin 0x%08lx end 0x%08lx), not patching",
                 (unsigned long)begin, (unsigned long)end);
        }
    }
    /* (b) refresh the cached season data's ticket display, then (c) dispatch type-11. */
    EvPatchSeasonDataObject(*(uintptr_t*)(mediator + kEvMedSeason), "skip ui: mediator");
    EvDispatchSkipResult(mediator);
    glog("events: skip ui: refresh %s for %s", patched ? "patched + dispatched" : "dispatched (vector not patched)",
         guid.c_str());
}

/* Post-hook: EventSeriesView::handleChallengeStates(float). Original
 * first (per-frame challenge-button update), then push the live
 * ticket balance + next-ticket time into the season data this view
 * holds, so the balance and the recharge clock show the loader's
 * values. Runs every frame while the series screen is shown; the
 * writes are idempotent and the recharge only saves on change. */
/* v38.9: tickets UI visivel — caption "custo . saldo/30" no badgeNext e
 * relogio (badgeTimer) visivel sempre que saldo<30, escondido cheio.
 * Adaptacao de UI NAO-original decidida pelo Joelmir (original: caption
 * so custo / custo-saldo, badge so saldo<custo). Corre DEPOIS do original
 * no mesmo frame, so com desafio disponivel (estado 1); locked/feito
 * ficam originais e o badgeTimer que nos mostrámos volta a esconder.
 * Cache por (view, desafio, custo, saldo, segundo restante): troca de
 * desafio invalida e reescreve; reescrita forcada a cada 30 frames para
 * recuperar de um updateNavigationButtons externo. Fail-open: funcao ou
 * objeto em falta = UI original intacta, log unico. */
static void EvTicketsUiVisible(uintptr_t view)
{
    static bool fail_logged = false;
    static uintptr_t cache_view = 0, cache_challenge = 0;
    static int cache_cost = -1, cache_balance = -1, cache_remaining = -1;
    static int frames_since_write = 1000;
    static bool timer_shown_by_us = false;
    if (!g_ev_set_caption || !g_ev_item_show || !g_ev_item_hide) {
        if (!fail_logged) {
            fail_logged = true;
            glog("events tickets ui: setCaption/show/hide nao resolvidos, UI original intacta (fail-open)");
        }
        return;
    }
    const uintptr_t season = *(uintptr_t*)(view + kEvViewSeason);
    const uintptr_t challenge = *(uintptr_t*)(view + kEvViewChallenge);
    const uintptr_t badge_next = *(uintptr_t*)(view + kEvViewBadgeNext);
    const uintptr_t badge_timer = *(uintptr_t*)(view + kEvViewBadgeTimer);
    if (!season || !challenge || !badge_next || !badge_timer) {
        if (!fail_logged) {
            fail_logged = true;
            glog("events tickets ui: objetos em falta (season 0x%08lx challenge 0x%08lx badgeNext 0x%08lx badgeTimer 0x%08lx), UI original intacta (fail-open)",
                 (unsigned long)season, (unsigned long)challenge,
                 (unsigned long)badge_next, (unsigned long)badge_timer);
        }
        return;
    }
    using ShowHideFn = void (*)(uintptr_t);
    const int state = *(int32_t*)(challenge + kEvChallengeState);
    if (state != 1) {  // locked/feito: original; nao ressuscitar badge
        if (timer_shown_by_us) {
            ((ShowHideFn)g_ev_item_hide)(badge_timer);
            timer_shown_by_us = false;
            cache_view = 0;  // forca reescrita ao voltar a disponivel
        }
        return;
    }
    const int cost = *(int32_t*)(challenge + kEvChallengeCost);
    if (cost <= 0 || cost > 99) {
        if (!fail_logged) {
            fail_logged = true;
            glog("events tickets ui: custo %d fora do esperado, UI original intacta (fail-open)", cost);
        }
        return;
    }
    int balance = g_ev_state.tickets;
    if (balance < 0) balance = 0;
    if (balance > kEvTicketCap) balance = kEvTicketCap;
    int64_t remaining = 0;
    if (balance < kEvTicketCap) {
        remaining = g_ev_state.next_ticket_at ? g_ev_state.next_ticket_at - EvClientNow()
                                               : kEvTicketInterval;
        if (remaining < 0) remaining = 0;
        if (remaining > kEvTicketInterval) remaining = kEvTicketInterval;
    }
    /* Visibilidade forcada por frame (o original esconde o badgeTimer
     * fora de saldo<custo): saldo<30 mostra, cheio esconde. */
    if (balance < kEvTicketCap) {
        ((ShowHideFn)g_ev_item_show)(badge_timer);
        timer_shown_by_us = true;
    } else if (timer_shown_by_us) {
        ((ShowHideFn)g_ev_item_hide)(badge_timer);
        timer_shown_by_us = false;
    }
    frames_since_write++;
    const bool changed = cache_view != view || cache_challenge != challenge ||
                         cache_cost != cost || cache_balance != balance ||
                         cache_remaining != static_cast<int>(remaining);
    if (!changed && frames_since_write < 30) return;
    using SetCaptionFn = void (*)(uintptr_t, const std::string&, uint32_t,
                                  const std::string&, bool);
    const std::string anchor("captionCosts_mc");
    char buf[64];
    snprintf(buf, sizeof(buf), "%d \xc2\xb7 %d/%d", cost, balance, kEvTicketCap);
    ((SetCaptionFn)g_ev_set_caption)(badge_next, std::string(buf), 0, anchor, false);
    /* Relogio: saldo<custo o original ja escreve formatTimeSpan por
     * frame; custo<=saldo<30 escrevemos nos m:ss (max 3:00). */
    if (balance >= cost && balance < kEvTicketCap) {
        snprintf(buf, sizeof(buf), "%lld:%02lld",
                 static_cast<long long>(remaining / 60),
                 static_cast<long long>(remaining % 60));
        ((SetCaptionFn)g_ev_set_caption)(badge_timer, std::string(buf), 1, anchor, false);
    }
    if (cache_view != view || cache_challenge != challenge ||
        cache_cost != cost || cache_balance != balance) {
        glog("events tickets ui: caption custo %d saldo %d/%d relogio %s %lld:%02lld (v38.9 adaptacao NAO-original)",
             cost, balance, kEvTicketCap,
             balance < kEvTicketCap ? "visivel" : "escondido (cheio)",
             static_cast<long long>(remaining / 60),
             static_cast<long long>(remaining % 60));
    }
    cache_view = view;
    cache_challenge = challenge;
    cache_cost = cost;
    cache_balance = balance;
    cache_remaining = static_cast<int>(remaining);
    frames_since_write = 0;
}

static void EvChallengeStatesPost(uintptr_t view, float dt)
{
    using StatesFn = void (*)(uintptr_t, float);
    ((StatesFn)g_ev_states_tramp)(view, dt);
    if (!view) return;
    EvPatchSeasonDataObject(*(uintptr_t*)(view + kEvViewSeason), "frame");
    EvTicketsUiVisible(view);  // v38.9: depois do original, mesmo frame
}

void InstallEventSkipRefresh()
{
    F_ev.mediator_receive =
        resolve_sym2("_ZN3GUI19EventSeriesMediator14receiveMessageERK16GuiUpdateMessage");
    const uintptr_t skip_ch = resolve_sym2("_ZN3GUI19EventSeriesMediator13skipChallengeEjj") & ~1u;
    const uintptr_t states = resolve_sym2("_ZN3GUI15EventSeriesView21handleChallengeStatesEf") & ~1u;
    if (!F_ev.mediator_receive || !skip_ch || !states) {
        glog("events: skip ui: game functions not found, refresh not installed");
        return;
    }
    /* skipChallenge 0x1238d71: push.w {r4-r8,lr}; add r7,sp,#0xc; mov r5,r1 (8 B, PI, 0 mod 4). */
    static const uint16_t kSkipChHead[] = {0xe92d, 0x41f0, 0xaf03, 0x460d};
    /* handleChallengeStates 0x1306d79: push.w {r4-r8,sb,lr}; add r7,sp,#0xc; sub sp,#0x24 (8 B, PI, 0 mod 4). */
    static const uint16_t kStatesHead[] = {0xe92d, 0x43f0, 0xaf03, 0xb089};
    if ((skip_ch & 3) || (states & 3) || check_hook(skip_ch, kSkipChHead, 4, (uintptr_t)&EvMediatorSkipPost) != 1 ||
        check_hook(states, kStatesHead, 4, (uintptr_t)&EvChallengeStatesPost) != 1) {
        glog("events: skip ui: unexpected prologue (skipChallenge 0x%08lx, handleChallengeStates 0x%08lx), not installed",
             (unsigned long)skip_ch, (unsigned long)states);
        return;
    }
    g_ev_skip_mediator_tramp = make_trampoline(skip_ch, 8);
    g_ev_states_tramp = make_trampoline(states, 8);
    if (!g_ev_skip_mediator_tramp || !g_ev_states_tramp) {
        g_ev_skip_mediator_tramp = 0;
        g_ev_states_tramp = 0;
        glog("events: skip ui: trampoline failed, not installed");
        return;
    }
    if (!install_hook_stub(skip_ch, (uintptr_t)&EvMediatorSkipPost, "events::mediatorSkipChallenge") ||
        !install_hook_stub(states, (uintptr_t)&EvChallengeStatesPost, "events::handleChallengeStates")) {
        glog("events: skip ui: hook not installed");
        return;
    }
    /* v38.9: funcoes da UI visivel; fail-open se faltarem (UI original). */
    g_ev_set_caption = resolve_sym2("_ZN3GUI12BaseMenuItem10setCaptionERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS_9Alignment4TextES9_b");
    g_ev_item_show = resolve_sym2("_ZN3GUI8BaseItem4showEv");
    g_ev_item_hide = resolve_sym2("_ZN3GUI8BaseItem4hideEv");
    if (!g_ev_set_caption || !g_ev_item_show || !g_ev_item_hide)
        glog("events tickets ui: setCaption/show/hide nao resolvidos, UI original intacta (fail-open)");
    glog("events: skip ui refresh installed (type-11 dispatch + view vector patch; tickets +1/180 s ajuste Joelmir (original 600 s), cap 30; relogio +0xc0/+0xb8, estado +0x14 intocado)");
    glog("events tickets ui: v38.9 caption custo-saldo/30 + relogio visivel saldo<30 (adaptacao NAO-original)");
}

}  // namespace block_b

/* Re-export the public API at global scope (Block A calls these). */
using block_b::InstallEvents;
using block_b::EventsAfterMissions;
using block_b::InstallWeaponOrder;
using block_b::InstallShipOrder;
using block_b::EventsMissionFinished;
using block_b::TestGrantV23Observe;
using block_b::GrantV137Observe;
using block_b::InstallEventSkip;
using block_b::InstallEventSkipRefresh;

namespace block_b {

/* ================================================================== */
/* Boss events (boss_events.cpp)                                       */
/* ================================================================== */

#include "boss_events.inc"

static constexpr uintptr_t kBeBrokerEvents = 0x50;
static constexpr uintptr_t kBeBrokerMissionService = 0x5c;
static constexpr uintptr_t kBePlayerKilledBosses = 0x6c;
static constexpr uintptr_t kBeKilledBossId = 0x14;
static constexpr uintptr_t kBePlayerEventIds = 0xc0;
static constexpr uint32_t kBeFinishGrindSkip = 0x13aac3e;

static uintptr_t g_be_hash = 0;       // Hash(const std::string&)
static uintptr_t g_be_event_add = 0;  // ProgressionEventService::add(...)
static std::vector<uint32_t> g_be_before;
static uintptr_t g_be_sanitize_tramp = 0;  // trampoline: PES::sanitize

/* NOTE (v8): the KilledBoss.bossId field at +0x14 already holds a
 * std::string* (bridge: `Guest::Call1(g_hash, id)` passes it directly).
 * Do NOT dereference it again: `*(std::string**)(id)` loads the first
 * word OF the string object (long form: capacity|1 = 0x31 for a 36-char
 * GUID) and passes that as the pointer — Hash then faults at [0x31].
 * The same applies to every `id`/`loc_id`/`s` below that was already
 * loaded from a field; only `mission + kInfMissionBossId` / `m + ...`
 * (a field ADDRESS) needs the one dereference to fetch the pointer. */
static std::vector<uint32_t> BeKilledBosses(uintptr_t player)
{
    using HashFn = uint32_t (*)(const std::string*);
    std::vector<uint32_t> killed;
    const uintptr_t kb = *(uintptr_t*)(player + kBePlayerKilledBosses), kn = *(uintptr_t*)(player + kBePlayerKilledBosses + 4);
    for (uintptr_t i = 0; kb && i < kn && i < 1024; i++) {
        const uintptr_t k = *(uintptr_t*)(kb + 4 * i);
        const uintptr_t id = k ? *(uintptr_t*)(k + kBeKilledBossId) : 0;
        if (id) killed.push_back(((HashFn)g_be_hash)((const std::string*)id));
    }
    return killed;
}

static bool BePlayerHasEvent(uintptr_t player, const char* id)
{
    const uintptr_t elems = *(uintptr_t*)(player + kBePlayerEventIds), n = *(uintptr_t*)(player + kBePlayerEventIds + 4);
    for (uintptr_t i = 0; elems && i < n && i < 65536; i++)
        if (ReadStdString(*(uintptr_t*)(elems + 4 * i)) == id) return true;
    return false;
}

/* Raises the events of the given killed bosses that the player does not have yet. */
static void BeRaiseEvents(uintptr_t events, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices,
                          const std::vector<uint32_t>& bosses, const char* why)
{
    using EventAddFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, const std::string&);
    std::unordered_set<std::string> raised;
    for (const uint32_t boss : bosses) {
        for (const BossKillEvent& e : kBossKillEvents) {
            if (e.boss != boss || raised.count(e.event_name) || BePlayerHasEvent(player, e.event_name)) continue;
            raised.insert(e.event_name);
            const std::string id(e.event_name);  // add() and Player.eventIds go by the event's name
            ((EventAddFn)g_be_event_add)(events, player, ships, weapons, devices, id);
            glog("boss events: %s killed (%s), event %s %s", e.boss_name, why, e.event_name,
                 BePlayerHasEvent(player, e.event_name) ? "raised" : "NOT raised");
        }
    }
}

/* v38.81 Groza HONOR nave separada na loja (decisoes Joelmir
 * 2026-12-16): a skin branco/azul sai da Groza base e fica so na
 * HONOR comprada por 50 MT (oferta avulsa padrao Shoter Paah nos
 * dados; recompensa da loja concede nave completa + skin). A
 * concessao gratis v38.6 ACABOU: nenhum evento novo e concedido
 * aqui. O evento HuaweiHonor8Skin ja gravado fica no save
 * (historico/logo) e o sanitize nativo reaplica a skin so as
 * entidades cuja Customization lista o skinpack -- nos dados
 * v38.81 so a HONOR T0-T6 (a Groza base ficou so com a R.E.D.).
 * Falta podar o decal ja gravado na entrada da Groza base
 * (Ship.possibleDecalIds campo 14 = GUID do skinpack): cirurgia
 * de bytes serializados padrao v38.18/v38.76, spans crus, so
 * entradas Groza_0 normal/Gold, so o GUID Huawei, resto verbatim.
 * Ordem fail-closed: oferta/nave ja prontas nos dados desta build
 * (gate de refs), depois decal; qualquer falha restaura os bytes
 * originais, nao grava e tenta no proximo load. Idempotente:
 * ausente = varredura limpa. Corre no sanitize ANTES do sanitize
 * nativo (applyProgression nao volta a por o decal na base) e
 * grava colecoes (padrao loja) so quando removeu algo. Stats,
 * tiers, niveis e progresso da Groza base intactos. Rollback
 * v38.80 antes de comprar a HONOR: base volta a listar a skin e o
 * evento guardado reaplica o decal; depois de comprar, so backup
 * (a T0 HONOR nao existe nos dados v38.80). Sem hook novo. */
static const char* kHonorSkinpackGuid = "a6a6a729-e2fa-4077-9d2c-8b9b971e462f";
static const char* kGrozaBaseGuids[] = {
    "5e089508-f0a5-4b28-8b72-159c946a697d",  /* Groza_0_T0 */
    "794d4d50-790d-47a5-98a1-5d94b40d0c10",  /* Groza_0_T1 */
    "fa696bc4-0a5d-486c-922a-19b7295c8a1f",  /* Groza_0_T2 principal */
    "fd10b93a-8afb-4c9b-b04e-e1e4f0d0918a",  /* Groza_0_T2 duplicada */
    "3fedc66c-6d28-4b3d-8c28-92d3e6c1c2e9",  /* Groza_0_T3 */
    "8ccc0058-2e60-4afe-97f9-749dec735d13",  /* Groza_0_T4 */
    "db0fd21f-8bb6-4af8-b0ba-0a6364cb2258",  /* Groza_0_T5 */
    "df911b92-4ae5-41d6-8262-ce150db4dc63",  /* Groza_0_T6 */
    "505509bc-8a03-4824-945c-c8909fb575ee",  /* Groza_0_T7 */
    "b9bab27d-9137-4fe9-b9fb-f539eb687d97",  /* Groza_0_Gold_T0 */
};

static bool HonorIsBaseGroza(const std::string& guid)
{
    for (const char* g : kGrozaBaseGuids)
        if (guid == g) return true;
    return false;
}

/* Entradas Ship (bytes crus de cada Embedded campo 11) + contagem de
 * decals Huawei em entradas Groza base; false = estrutura inesperada. */
static bool HonorShipEntries(const std::string& coll,
                             std::vector<std::string>* entries,
                             int* base_decals)
{
    entries->clear();
    *base_decals = 0;
    std::vector<EvRawField> top;
    if (!EvRawFields(coll, top)) return false;
    for (const EvRawField& t : top) {
        if (t.number != 1 || t.wire != 2) continue;
        std::vector<EvRawField> emb;
        if (!EvRawFields(t.bytes, emb)) return false;
        for (const EvRawField& e : emb) {
            if (e.number != 11 || e.wire != 2) continue;
            entries->push_back(e.bytes);
            std::vector<EvRawField> ship;
            if (!EvRawFields(e.bytes, ship)) return false;
            std::string guid;
            int decals = 0;
            for (const EvRawField& f : ship) {
                if (f.number == 22 && f.wire == 2) guid = f.bytes;
                if (f.number == 14 && f.wire == 2 && f.bytes == kHonorSkinpackGuid)
                    decals++;
            }
            if (HonorIsBaseGroza(guid)) *base_decals += decals;
        }
    }
    return true;
}

static void HonorRemoveBaseDecal(uintptr_t events, uintptr_t player,
                                 uintptr_t ships, uintptr_t weapons,
                                 uintptr_t devices)
{
    static bool logged_clean = false;
    static int fail_logs = 0;
    if (!player || !ships || !weapons || !devices) return;
    const uintptr_t dm = events - 0x150;
    if (*(uintptr_t*)(dm + kEvDmPlayer) != player ||
        *(uintptr_t*)(dm + kEvDmShips) != ships ||
        *(uintptr_t*)(dm + kEvDmWeapons) != weapons ||
        *(uintptr_t*)(dm + kEvDmDevices) != devices ||
        !F_ev.serialize || !F_ev.parse || !F_ev.set_state ||
        !F_ev.set_player || !F_ev.set_ships || !F_ev.set_weapons ||
        !F_ev.set_devices || !F_ev.write_file) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("honor v38.81: migracao decal recusada (dm/colecoes/funcoes nao conferem, fail-closed, skin fica na base, retry proximo load)");
        }
        return;
    }
    using SerializeFn = void (*)(uintptr_t, std::string*);
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    using SetStateFn = void (*)(uintptr_t, int);
    std::string original;
    ((SerializeFn)F_ev.serialize)(ships, &original);
    std::vector<std::string> before;
    int base_decals = 0;
    if (original.empty() || !HonorShipEntries(original, &before, &base_decals)) {
        if (fail_logs < 4) {
            fail_logs++;
            glog("honor v38.81: migracao decal recusada (colecao nao serializa/parseia, fail-closed, nada tocado)");
        }
        return;
    }
    if (base_decals == 0) {
        if (!logged_clean) {
            logged_clean = true;
            glog("honor v38.81: varredura limpa (decal Huawei fora da Groza base, %zu naves, evento %s, loja Ship_Shop_GrozaHonor 50 MT; sem concessao gratis)",
                 before.size(),
                 BePlayerHasEvent(player, "HuaweiHonor8Skin") ? "guardado" : "ausente");
        }
        return;
    }
    /* Reconstruir so as entradas Groza base sem o campo 14 Huawei;
     * todos os outros bytes verbatim (spans crus). */
    std::vector<EvRawField> top;
    if (!EvRawFields(original, top)) return;
    std::string rebuilt;
    std::vector<std::string> want;
    int removed = 0;
    bool bad = false;
    for (const EvRawField& t : top) {
        if (t.number != 1 || t.wire != 2) {
            rebuilt.append(original, t.start, t.end - t.start);
            continue;
        }
        std::vector<EvRawField> emb;
        if (!EvRawFields(t.bytes, emb)) { bad = true; break; }
        std::string new_emb;
        for (const EvRawField& e : emb) {
            if (e.number != 11 || e.wire != 2) {
                new_emb.append(t.bytes, e.start, e.end - e.start);
                continue;
            }
            std::vector<EvRawField> ship;
            if (!EvRawFields(e.bytes, ship)) { bad = true; break; }
            std::string guid;
            for (const EvRawField& f : ship)
                if (f.number == 22 && f.wire == 2) guid = f.bytes;
            std::string entry;
            for (const EvRawField& f : ship) {
                if (HonorIsBaseGroza(guid) && f.number == 14 && f.wire == 2 &&
                    f.bytes == kHonorSkinpackGuid) {
                    removed++;
                    continue;
                }
                entry.append(e.bytes, f.start, f.end - f.start);
            }
            want.push_back(entry);
            EvPutVarint(new_emb, (11u << 3) | 2u);
            EvPutVarint(new_emb, entry.size());
            new_emb += entry;
        }
        if (bad) break;
        EvPutVarint(rebuilt, (1u << 3) | 2u);
        EvPutVarint(rebuilt, new_emb.size());
        rebuilt += new_emb;
    }
    auto restore = [&]() {
        ((ParseFn)F_ev.parse)(ships, original.data(),
                              static_cast<int>(original.size()));
        ((SetStateFn)F_ev.set_state)(dm, 4);
    };
    if (bad || removed != base_decals || want.size() != before.size()) {
        glog("honor v38.81: migracao decal recusada (reconstrucao removidos %d/%d, nada gravado, retry proximo load)",
             removed, base_decals);
        return;
    }
    ((SetStateFn)F_ev.set_state)(dm, 5);
    if ((((ParseFn)F_ev.parse)(ships, rebuilt.data(),
                               static_cast<int>(rebuilt.size())) & 0xff) == 0) {
        glog("honor v38.81: migracao decal recusada (parse falhou, original restaurada, sem gravar)");
        restore();
        return;
    }
    std::string after_bytes;
    ((SerializeFn)F_ev.serialize)(ships, &after_bytes);
    std::vector<std::string> after;
    int after_decals = -1;
    bool ok = HonorShipEntries(after_bytes, &after, &after_decals) &&
              after_decals == 0 && after.size() == before.size();
    if (ok) {
        std::sort(want.begin(), want.end());
        std::sort(after.begin(), after.end());
        ok = want == after;
    }
    if (!ok) {
        glog("honor v38.81: verificacao pos-cirurgia falhou (decals base %d, entradas %zu->%zu), original restaurada, sem gravar",
             after_decals, before.size(), after.size());
        restore();
        return;
    }
    if (!EvSaveCollections(dm, player, ships, weapons, devices)) {
        glog("honor v38.81: save FALHOU apos remover %d decal(s) da Groza base, original restaurada em memoria, retry proximo load",
             removed);
        restore();
        return;
    }
    logged_clean = true;
    glog("honor v38.81: %d decal(s) Huawei removido(s) da Groza base e gravado(s) (cor normal, stats/tiers/progresso intactos, evento guardado; skin branco/azul so na HONOR da loja 50 MT)",
         removed);
}

void BlueprintDropsCollections(uintptr_t ships, uintptr_t weapons, uintptr_t devices);

/* void ProgressionEventService::sanitize(Player&, Collection& ships, Collection& weapons, Collection& devices) */
static void BeSanitizeHook(uintptr_t events, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices)
{
    /* v38.75 Fase 2: migracao ANTES de BeRaiseEvents (recompensa nativa
     * nao consome o plano sem compensacao) e dos drops. events =
     * dm+0x150 (broker dm+0x100 + kEvBrokerEvents 0x50); a migracao
     * verifica player==dm+0x84 e recusa fail-closed se nao conferir,
     * com retry em EventsAfterMissions. Sem hook novo. */
    if (player && ships && weapons && devices) {
        const uintptr_t dm = events - 0x150;
        if (*(uintptr_t*)(dm + 0x88) == ships && *(uintptr_t*)(dm + 0x8c) == weapons &&
            *(uintptr_t*)(dm + 0x90) == devices) {
            EvMigrateBettyPronta(dm, player, "sanitize");  // v38.87 antes de BeRaiseEvents/drops/loja
            EvRemovePremiumShipPlans(dm, player, "sanitize");  // v38.112 premium mortas fora do save
            /* v38.77 Fase 3 cadeia no sanitize: migracao -> F ->
             * varredura lock (catch-up so em EventsAfterMissions,
             * sitio provado no telefone). Recusa salta o resto. */
            if (EvMigrateWeaponRoutes(dm, player, "sanitize")) {
                if (EvFase3Excess(dm, player, "sanitize"))
                    block_bp::BpSweepFase3Locks(dm, "sanitize", 1, 1, nullptr, 0);
                else
                    glog("fase3: excesso F recusado (sanitize), varredura lock saltada nesta abertura, retry EventsAfterMissions/proximo load");
            } else {
                glog("fase3: migracao Fase 2 recusada (sanitize), excesso F + varredura lock saltados nesta abertura, retry EventsAfterMissions/proximo load");
            }
        } else {
            static bool logged_dm_mismatch = false;
            if (!logged_dm_mismatch) {
                logged_dm_mismatch = true;
                glog("migracao armas v38.76: sanitize dm nao confere com colecoes, adiada para EventsAfterMissions (fail-closed)");
            }
        }
    }
    BlueprintDropsCollections(ships, weapons, devices);  // blueprint_drops.cpp (the missions are made next)
    if (player) BeRaiseEvents(events, player, ships, weapons, devices, BeKilledBosses(player), "earlier, save loaded");
    HonorRemoveBaseDecal(events, player, ships, weapons, devices);  // v38.81: decal fora da base, sem concessao gratis
    using SanitizeFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
    ((SanitizeFn)g_be_sanitize_tramp)(events, player, ships, weapons, devices);
}

/* Around MissionService::finish (rewards.cpp, Block A). */
void BossEventsBeforeFinish(uintptr_t player)
{
    g_be_before.clear();
    if (g_be_event_add && player) g_be_before = BeKilledBosses(player);
}

void BossEventsAfterFinish(uintptr_t service, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices)
{
    if (!g_be_event_add || !player) return;
    std::vector<uint32_t> added;
    const std::unordered_set<uint32_t> old(g_be_before.begin(), g_be_before.end());
    for (const uint32_t uid : BeKilledBosses(player))
        if (!old.count(uid)) added.push_back(uid);
    g_be_before.clear();
    if (!added.empty())
        BeRaiseEvents(service - kBeBrokerMissionService + kBeBrokerEvents, player, ships, weapons, devices, added, "mission won");
}

/* Id (GUID) of an informant from its uid; nullptr if it is not one (informants.cpp). */
const char* LookupInformant(uint32_t uid, const char** name)
{
    for (const InformantId& i : kInformantIds) {
        if (i.uid != uid) continue;
        if (name) *name = i.name;
        return i.id;
    }
    return nullptr;
}

void InstallBossEvents()
{
    g_be_hash = resolve_sym2("_Z4HashRKNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE");
    const uintptr_t event_add = resolve_sym2(
        "_ZN11progression23ProgressionEventService3addERN7network5model6PlayerERNS2_10CollectionES6_S6_RKNSt6__"
        "ndk112basic_stringIcNS7_11char_traitsIcEENS7_9allocatorIcEEEE");
    const uintptr_t sanitize = resolve_sym2(
        "_ZN11progression23ProgressionEventService8sanitizeERN7network5model6PlayerERNS2_10CollectionES6_S6_") & ~1u;
    if (!g_be_hash || !event_add) {
        glog("boss events: game functions not found, boss kills raise no events");
        return;
    }
    // Informant kills are recorded (see bridge header): cbnz r0 -> nop.
    const uintptr_t skip = gofm(kBeFinishGrindSkip);
    const uint16_t h0 = *(volatile uint16_t*)skip, h1 = *(volatile uint16_t*)(skip + 2);
    if (h0 == 0x7800 && h1 == 0xbbe0) {
        uint16_t nop = 0xbf00;
        patch_write(skip + 2, &nop, 2);
        glog("boss events: killed informants are recorded");
    } else if (!(h0 == 0x7800 && h1 == 0xbf00)) {
        glog("boss events: unexpected code in MissionService::finish, killed informants are not recorded");
    }
    // push.w {r4-r11,lr}; add r7,sp,#12; sub sp,#12
    static const uint16_t kHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb083};
    if (sanitize && check_hook(sanitize, kHead, 4, 0) == 1) {
        g_be_sanitize_tramp = make_trampoline(sanitize, 8);
        if (!g_be_sanitize_tramp || !install_hook_stub(sanitize, (uintptr_t)&BeSanitizeHook, "boss_events::sanitize")) {
            g_be_sanitize_tramp = 0;
            glog("boss events: ProgressionEventService::sanitize code not as expected, old saves do not catch up");
        }
    } else {
        glog("boss events: ProgressionEventService::sanitize code not as expected, old saves do not catch up");
    }
    g_be_event_add = event_add;  // also enables BossEventsBeforeFinish / BossEventsAfterFinish (rewards.cpp)
    glog("boss events: boss kills raise their progression events (%zu bosses)",
         sizeof(kBossKillEvents) / sizeof(kBossKillEvents[0]));
}

}  // namespace block_b

using block_b::InstallBossEvents;
using block_b::BossEventsBeforeFinish;
using block_b::BossEventsAfterFinish;
using block_b::LookupInformant;

namespace block_b {

/* ================================================================== */
/* v36 contracts restoration: common table/helpers                     */
/* Original: player-chosen Easy/Medium/Hard in Mission Info, tier    */
/* bands A-D by ContractProgLevel vs targetProgressionLevel, orphan  */
/* ProgressionDependentAttributes rewards, informant percentage      */
/* int(informantMult[band] * appearanceChance[difficulty]).          */
/* Server lacunas (marked NAO-original in BUILD/log): contract       */
/* budget formula, slot chance order, reward multiplier application */
/* round(base*mult), informant roll at Start, bounty cap, 8h reset   */
/* not implemented (contracts regenerate each map round as before).  */
/* ================================================================== */

#include "contract_table.inc"

static int g_ct_prog = -1;          // player progression level, last seen
static int g_ct_chosen = 1;         // Mission Info difficulty 0/1/2, default Medium
/* v38.4 moderate power-by-difficulty (Joelmir decision, NAO-original
 * adjustment, EQUILIBRIO-POWER-DIFICULDADE.md option C): expected
 * defense+attack x0.85 Easy / x1.00 Medium / x1.25 Hard, popup and
 * Pain coherent, only missions with player-chosen difficulty
 * (contract/freelance/distress). Boss/event/story keep Medium
 * expected, required stays (0,0) -- warning only, no new gate.
 * Original expected did not depend on difficulty (danger 0.66/1/2.25,
 * reward and informant already scale). Context is set by Mission
 * Info (internal types 2/5, the recommended-showing types) and by
 * MissionService::start (proto types 1/3/6), cleared by boss info
 * and at mission finish. */
static bool g_power_ctx_active = false;
static int g_power_factor_milli = 1000;
static int PowerFactorMilli(int difficulty)
{
    return difficulty == 0 ? 850 : difficulty == 2 ? 1250 : 1000;
}
static int PowerScaleExpected(int value)
{
    if (!g_power_ctx_active || value <= 0) return value;
    return static_cast<int>((static_cast<int64_t>(value) * g_power_factor_milli) / 1000);
}
extern "C" void p116_power_ctx_clear()
{
    g_power_ctx_active = false;
    g_power_factor_milli = 1000;
}
/* v38.104 Pain invertido (Joelmir 2026-12-18): power baixo NAO
 * nerfa jogador/wingmen/armas (applyShip/applyWeapon Pain
 * substituidos por retorno sem original); em troca inimigos
 * ganham vida/escudo/regen/dano +defice proporcional teto
 * +25% via block_danger. Bonus so arma se os dois hooks-folha
 * de zero instalaram (fail-closed, nunca dupla punicao). */
static float g_pain_bonus = 0.0f;
static int g_pain_ship_zero = 0;
static int g_pain_weapon_zero = 0;
static int g_pain_capture_player = 0;
extern "C" float p116_pain_bonus()
{
    return (g_pain_ship_zero && g_pain_weapon_zero) ? g_pain_bonus : 0.0f;
}
extern "C" void p116_pain_bonus_clear()
{
    g_pain_bonus = 0.0f;
    g_pain_capture_player = 0;
}
/* v38.104 dobrado so contrato: tipo proto da missao actual
 * capturado no InfStartHook (1 contrato, 2 chefe/historia,
 * 3 freelance, 4 tutorial, 5 explore, 6 distress, 7 evento).
 * Desconhecido -1 = quantidade original fail-closed. */
static int g_current_proto_type = -1;
extern "C" int p116_current_proto_type() { return g_current_proto_type; }
extern "C" void p116_current_proto_type_clear() { g_current_proto_type = -1; }
static int g_ct_bounty_initial = 0; // kill bounty initial of running contract
static int g_ct_bounty_cap = 0;
static uintptr_t g_ct_serialize = 0;
static uintptr_t g_ct_parse = 0;
static std::mt19937 g_ct_roll_rng{std::random_device{}()};
extern "C" int p116_ct_prog() { return g_ct_prog; } /* v38.42 escala wingmen */
extern "C" int p116_ct_bounty_active() { return g_ct_bounty_initial > 0 ? 1 : 0; }
extern "C" void p116_ct_bounty_reset() { g_ct_bounty_initial = 0; g_ct_bounty_cap = 0; }
/* Native finish pays selected MT/XP but not creditsReward; the finish
 * wrapper pays contract credits through this exact-match lookup. */
extern "C" int p116_ct_selected_credits(uintptr_t mission);

static const CtProgRow& CtRow(int prog)
{
    if (prog < 0) prog = 0;
    if (prog > 50) prog = 50;
    return kCtProgTable[prog];
}

/* Band 0=A,1=B,2=C,3=D by exact target level; -1 when target is not a
 * contract band level for this progression (story/boss missions). */
static int CtBandForTarget(int prog, int target)
{
    const CtProgRow& r = CtRow(prog);
    for (int b = 0; b < 4; b++)
        if (r.band_level[b] == target) return b;
    return -1;
}

static int CtInformantPercent(int prog, int target, int difficulty)
{
    const CtProgRow& r = CtRow(prog);
    const int band = CtBandForTarget(prog, target);
    if (band < 0 || difficulty < 0 || difficulty > 2) return -1;
    return (r.informant_milli[band] * r.appearance[difficulty]) / 1000;
}

/* NAO-original application of RewardMultiplier: round(base * mult). */
static int CtRewardAmount(int prog, int band, int type, int difficulty)
{
    const CtProgRow& r = CtRow(prog);
    int base = 0;
    if (type == 3) base = r.freelance_xp;
    else if (type == 6) base = r.distress_xp;
    else base = r.xp[difficulty < 0 ? 0 : difficulty > 2 ? 2 : difficulty];
    if (band < 0 || band > 3) return base;
    return static_cast<int>((static_cast<int64_t>(base) * r.reward_milli[band] + 500) / 1000);
}

/* v38.105 fim consertado + economia (Joelmir 2026-12-18): base
 * comum (antes dos multiplicadores). Contrato (1) e freelance (3)
 * na prog39-50 pagam como a prog38 (linha inteira, banda incluida)
 * em XP E creditos E bounty, porque a tabela orfa zera de 39 em
 * diante. XP pago = x4 da base, creditos pagos = x3 da base,
 * bounty inicial/teto = x3. Distress (6) ja paga em toda a
 * progressao: base normal. MT: contrato Facil3/As5/Veterano10,
 * freelance5, distress1, chefe10 (CtRewriteBossReward). */
static int CtXpAmount(int prog, int band, int type, int difficulty)
{
    if ((type == 1 || type == 3) && prog > 38)
        return CtRewardAmount(38, band, type, difficulty);
    return CtRewardAmount(prog, band, type, difficulty);
}

static int CtMtAmount(int type, int difficulty)
{
    if (type == 1) return difficulty <= 0 ? 3 : difficulty == 1 ? 5 : 10;
    if (type == 3) return 5;
    if (type == 6) return 1;
    if (type == 2) return 10;
    return 0;
}
static int CtBountyInitial(int prog, int type, int difficulty)
{
    const CtProgRow& r = CtRow(prog > 38 ? 38 : prog);  // fim paga38
    if (type == 3) return 3 * r.bounty[3];
    if (type == 6) return 0;
    return 3 * r.bounty[difficulty < 0 ? 0 : difficulty > 2 ? 2 : difficulty];
}

/* Raw protobuf field splitter preserving every field byte-for-byte. */
struct CtRawField {
    uint32_t number = 0, wire = 0;
    uint64_t value = 0;
    std::string raw;    // whole field including key
    std::string bytes;  // wire-2 payload
};

static bool CtVarint(const std::string& b, size_t& p, uint64_t& v)
{
    v = 0;
    for (int shift = 0; p < b.size() && shift < 64; shift += 7) {
        const uint8_t c = static_cast<uint8_t>(b[p++]);
        v |= static_cast<uint64_t>(c & 0x7f) << shift;
        if (!(c & 0x80)) return true;
    }
    return false;
}

static std::vector<CtRawField> CtRawFields(const std::string& b)
{
    std::vector<CtRawField> out;
    size_t p = 0;
    while (p < b.size()) {
        const size_t start = p;
        uint64_t key;
        if (!CtVarint(b, p, key)) break;
        CtRawField f;
        f.number = static_cast<uint32_t>(key >> 3);
        f.wire = static_cast<uint32_t>(key & 7);
        if (f.wire == 0) {
            if (!CtVarint(b, p, f.value)) break;
        } else if (f.wire == 2) {
            uint64_t n;
            if (!CtVarint(b, p, n) || p + n > b.size()) break;
            f.bytes = b.substr(p, static_cast<size_t>(n));
            p += static_cast<size_t>(n);
        } else if (f.wire == 5) {
            if (p + 4 > b.size()) break;
            p += 4;
        } else if (f.wire == 1) {
            if (p + 8 > b.size()) break;
            p += 8;
        } else {
            break;
        }
        f.raw = b.substr(start, p - start);
        out.push_back(std::move(f));
    }
    return out;
}

static void CtPutVarint(std::string& b, uint64_t v)
{
    while (v >= 0x80) {
        b.push_back(static_cast<char>((v & 0x7f) | 0x80));
        v >>= 7;
    }
    b.push_back(static_cast<char>(v));
}

static void CtPutFieldVarint(std::string& b, uint32_t number, uint64_t v)
{
    CtPutVarint(b, (static_cast<uint64_t>(number) << 3) | 0);
    CtPutVarint(b, v);
}

static void CtPutFieldBytes(std::string& b, uint32_t number, const std::string& v)
{
    CtPutVarint(b, (static_cast<uint64_t>(number) << 3) | 2);
    CtPutVarint(b, v.size());
    b += v;
}

static std::string CtSerialize(uintptr_t message)
{
    if (!g_ct_serialize || !message) return {};
    using SerializeFn = void (*)(uintptr_t, std::string*);
    std::string out;
    ((SerializeFn)g_ct_serialize)(message, &out);
    return out;
}

static bool CtParse(uintptr_t message, const std::string& bytes)
{
    if (!g_ct_parse || !message) return false;
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    return (((ParseFn)g_ct_parse)(message, bytes.data(), static_cast<int>(bytes.size())) & 0xff) != 0;
}

/* v38.92 CE01 Keith/CE02 Polysource ACTIVADOS (Joelmir 2026-12-16
 * aprovou 1/ronda alternando; sonda v38.91 phone-proven log
 * wave1_22_y7w4.log resolve=1 tipo8279815 criados=4). Desenho
 * declarado: agenda original era servidor (SidemissionAppearance
 * semantica desconhecida), por isso 1 slot por ronda de geracao
 * alternando CE01/CE02, marcador bridge_ce_<player>.txt (primeira
 * vez CE01), so avanca apos marcacao+rewrite ok. Evento extra
 * DENTRO de contrato CM normal (nunca standalone dev v38.26):
 * campo8 contractEventId (string, descriptor network.model.Mission
 * provado no binario: campo8 string, campo9 contractEventReward
 * repetido Reward) = uuid do set CE (campo1 do registo pdb;
 * CRC32(uuid)=uid CE01 1631355498/CE02 336879041, provado);
 * updateMission converte campo8 Hash->uid e campo9->recompensas,
 * fillContractEventData tipo8279815 titulo/icones nativos,
 * introducao/recompensas nativas. Campo9 = 1 Reward copia da
 * recompensa Medium do contrato (amount banda, xp x4 v38.105): valor
 * original servidor desconhecido, aproximacao declarada.
 * Pool: so templates CM que referenciam o CE (f127698 tipo8279815,
 * censo data-v38.87.pdb: 104 templates, CE01 103, CE02 90; tabela
 * abaixo gerada do censo). CE ja no mapa (campo8 CE01/CE02 em
 * qualquer missao) nao duplica nem avanca alternancia; relaunch
 * le campo8 do save. Fail-closed: sem CM elegivel/marcacao falhar
 * = contrato normal sem evento, sem crash, sem debitar, alternancia
 * nao avanca e tenta proxima ronda. Informante no mesmo contrato:
 * EXCLUIDO declarado (interacao CE+informante nao provada):
 * canSpawnGrindBoss=0 no marcado e InfStartHook salta informante
 * se campo8 CE; dificuldade/pecas/bounty do contrato normais.
 * CE03 fora de ambito, nunca marcado. */
static const char* const kCeUuid[2] = {
    "60e87f5c-0958-4e9f-9cfb-8677e186deae",  // CE01_Help_Out_Keith uid1631355498
    "cc9a2ff7-ec87-4e1b-9cb5-710c7cec3de0",  // CE02_Polysource_Mining uid336879041
};
struct CeTemplateRef { uint32_t template_uid; uint32_t mask; };  // mask 1=CE01 2=CE02
static const CeTemplateRef kCeTemplates[] = {
    {50748742u, 3},  // CM08_Weapon Transport
    {135549544u, 3},  // CM07_Enforcer
    {139348690u, 3},  // CM07_Enforcer
    {140940309u, 3},  // CM08_Weapon Transport
    {163802895u, 3},  // CM03_Convoy
    {233364749u, 3},  // CM03_Convoy
    {276898182u, 3},  // CM01_Default
    {308345679u, 3},  // CM03_Convoy
    {415665520u, 3},  // CM01_Default
    {478740731u, 3},  // CM08_Weapon Transport
    {481982548u, 3},  // CM05_Emergency_Start
    {518979188u, 1},  // CM01_Default
    {523704177u, 3},  // CM02_Evacuation
    {558968392u, 3},  // CM03_Convoy
    {602811663u, 3},  // CM02_Evacuation
    {649770080u, 3},  // CM02_Evacuation
    {659478728u, 3},  // CM01_Default
    {707853288u, 3},  // CM05_Emergency_Start
    {775430196u, 3},  // CM01_Default
    {808389998u, 3},  // CM02_Evacuation
    {809856230u, 3},  // CM02_Evacuation
    {888025205u, 3},  // CM07_Enforcer
    {897622475u, 3},  // CM07_Enforcer
    {910146097u, 1},  // CM01_Default
    {918213735u, 3},  // CM01_Default
    {971723742u, 3},  // CM04_Protector
    {995673456u, 3},  // CM04_Protector
    {1039546377u, 3},  // CM01_Default
    {1189203209u, 3},  // CM02_Evacuation
    {1201553129u, 3},  // CM01_Default
    {1236759221u, 3},  // CM05_Emergency_Start
    {1305813413u, 3},  // CM02_Evacuation
    {1357677153u, 1},  // CM04_Protector
    {1360140973u, 3},  // CM01_Default
    {1369934873u, 3},  // CM03_Convoy
    {1395097551u, 3},  // CM04_Protector
    {1412381406u, 3},  // CM08_Weapon Transport
    {1457050130u, 3},  // CM04_Protector
    {1521949178u, 3},  // CM07_Enforcer
    {1522379333u, 2},  // CM05_Emergency_Start
    {1533223114u, 3},  // CM08_Weapon Transport
    {1538203614u, 3},  // CM02_Evacuation
    {1546332052u, 3},  // CM02_Evacuation
    {1592456593u, 3},  // CM07_Enforcer
    {1638521027u, 1},  // CM03_Convoy
    {1656757617u, 1},  // CM08_Weapon Transport
    {1694019170u, 3},  // CM03_Convoy
    {1724052540u, 3},  // CM08_Weapon Transport
    {1789828688u, 3},  // CM07_Enforcer
    {1976912000u, 1},  // CM07_Enforcer
    {1981610400u, 3},  // CM04_Protector
    {1981642424u, 3},  // CM02_Evacuation
    {2005613888u, 3},  // CM05_Emergency_Start
    {2063703014u, 3},  // CM08_Weapon Transport
    {2113977329u, 3},  // CM03_Convoy
    {2181866297u, 3},  // CM01_Default
    {2182230231u, 3},  // CM05_Emergency_Start
    {2219744780u, 1},  // CM02_Evacuation
    {2250733443u, 3},  // CM02_Evacuation
    {2372482251u, 1},  // CM05_Emergency_Start
    {2377510491u, 3},  // CM05_Emergency Start
    {2377616279u, 3},  // CM03_Convoy
    {2401625063u, 1},  // CM02_Evacuation
    {2436019823u, 3},  // CM01_Default
    {2443874204u, 3},  // CM05_Emergency_Start
    {2458043194u, 3},  // CM03_Convoy
    {2487435111u, 3},  // CM04_Protector
    {2544843706u, 3},  // CM01_Default
    {2578205469u, 3},  // CM02_Evacuation
    {2629850498u, 3},  // CM03_Convoy
    {2699966353u, 3},  // CM08_Weapon Transport
    {2761795620u, 3},  // CM04_Protector
    {2772870083u, 3},  // CM01_Default
    {2801918353u, 3},  // CM02_Evacuation
    {2888162928u, 1},  // CM05_Emergency_Start
    {3230693729u, 3},  // CM01_Default
    {3248010732u, 1},  // CM01_Default
    {3259224869u, 3},  // CM01_Default
    {3274714687u, 3},  // CM03_Convoy
    {3370946454u, 1},  // CM02_Evacuation
    {3426725693u, 3},  // CM08_Weapon_Transport
    {3448691583u, 3},  // CM01_Default
    {3505660695u, 3},  // CM03_Convoy
    {3525198120u, 3},  // CM07_Enforcer
    {3531619585u, 3},  // CM03_Convoy
    {3616072315u, 3},  // CM04_Protector
    {3684309055u, 3},  // CM07_Enforcer
    {3753862661u, 3},  // CM01_Default
    {3754630566u, 1},  // CM08_Weapon Transport
    {3772565241u, 3},  // CM04_Protector
    {3775826272u, 3},  // CM01_Default
    {3787994496u, 3},  // CM08_Weapon Transport
    {3816906183u, 3},  // CM02_Evacuation
    {3824079922u, 3},  // CM02_Evacuation
    {3855676525u, 3},  // CM02_Evacuation
    {3893582934u, 3},  // CM08_Weapon Transport
    {3920771380u, 3},  // CM01_Default
    {3921300853u, 3},  // CM07_Enforcer
    {3922194937u, 3},  // CM02_Evacuation
    {3929120373u, 3},  // CM03_Convoy
    {3978620193u, 1},  // CM03_Convoy
    {4118649585u, 3},  // CM05_Emergency_Start
    {4153647256u, 3},  // CM02_Evacuation
    {4293952258u, 3},  // CM04_Protector
};
static int CeTemplateMask(uint32_t template_uid)
{
    for (const CeTemplateRef& r : kCeTemplates)
        if (r.template_uid == template_uid) return static_cast<int>(r.mask);
    return 0;
}
/* 0 sem CE, 1 CE01, 2 CE02: campo8 da missao (serialize, sem offset). */
static int CeMissionEvent(uintptr_t mission)
{
    if (!mission) return 0;
    for (const CtRawField& f : CtRawFields(CtSerialize(mission)))
        if (f.number == 8 && f.wire == 2) {
            if (f.bytes == kCeUuid[0]) return 1;
            if (f.bytes == kCeUuid[1]) return 2;
            return 0;  // campo8 desconhecido/CE03: nao e nosso, nao tocar
        }
    return 0;
}
static std::string CeMarkerPath(uintptr_t player)
{
    const std::string dir = BridgeSaveDir();
    if (dir.empty()) return {};
    std::string id = EvPlayerId(player);
    if (id.empty()) id = "default";
    for (char& ch : id)
        if (!isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
    return dir + "bridge_ce_" + id + ".txt";
}
/* Proximo CE da alternancia: 1 CE01 (default/primeira vez), 2 CE02. */
static int CeNextEvent(uintptr_t player)
{
    const std::string path = CeMarkerPath(player);
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (!f) return 1;
    char line[64] = {0};
    const bool got = fgets(line, sizeof(line), f) != nullptr;
    fclose(f);
    return got && strstr(line, "next=2") ? 2 : 1;
}
static bool CeAdvanceEvent(uintptr_t player, int marked)
{
    const std::string path = CeMarkerPath(player);
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "w");
    if (!f) return false;
    fprintf(f, "next=%d\nlast=%d\n", marked == 1 ? 2 : 1, marked);
    fclose(f);
    return true;
}

/* Mission fields: 3 availableBountyCredits, 11 difficulty (1/2/3),
 * 19 possibleRewardTypes, 22 targetProgressionLevel, 24 type.
 * PossibleReward: 1 difficulty, 2 reward. Reward: 4 credits, 8 xp.
 * Rewrite a contract mission with the three difficulty rewards.
 * Returns false (mission untouched) when anything is unexpected. */
static bool CtRewriteContract(uintptr_t mission, int prog, int band, int type, int target,
                              int ce_event = 0)  /* v38.92: 0 nenhum, 1 CE01, 2 CE02 */
{
    const std::string orig = CtSerialize(mission);
    if (orig.empty()) return false;
    if (ce_event < 0 || ce_event > 2 || (ce_event && type != 1)) return false;
    const int existing_ce = CeMissionEvent(mission);
    std::string kept;
    std::string medium_reward;
    for (const CtRawField& f : CtRawFields(orig)) {
        /* Normalize reused Mission objects: keep only instanceId(15),
         * location(16), state(21), type(24); drop stale boss/event/
         * wingman/boost/expiry fields from a previous mission.
         * v38.92: campos 8/9 (contractEventId/Reward) preservados
         * byte a byte quando ja sao CE01/CE02 nossos e nao estamos a
         * marcar de novo; marcacao nova substitui 8/9 (sem duplicar
         * campo8); campo8 desconhecido/CE03 e largado como stale. */
        if (f.number == 8 || f.number == 9) {
            if (!ce_event && existing_ce) kept += f.raw;
            continue;
        }
        if (!(f.number == 15 || f.number == 16 || f.number == 19 ||
              f.number == 21 || f.number == 24))
            continue;
        if (f.number == 19 && f.wire == 2) {
            uint64_t d = 0;
            std::string reward;
            for (const CtRawField& g : CtRawFields(f.bytes)) {
                if (g.number == 1 && g.wire == 0) d = g.value;
                if (g.number == 2 && g.wire == 2) reward = g.bytes;
            }
            if (d == 2 && medium_reward.empty()) medium_reward = reward;
            continue;  // rebuilt below
        }
        kept += f.raw;
    }
    if (medium_reward.empty()) return false;
    std::string out = kept;
    const int bounty_cap = 3 * CtXpAmount(prog, band, type, 1);  // bounty teto x3, fim38
    CtPutFieldVarint(out, 3, static_cast<uint64_t>(bounty_cap > 0 ? bounty_cap : 0));
    /* v38.92: contrato marcado CE sem informante (exclusao declarada). */
    CtPutFieldVarint(out, 7, type == 1 && !ce_event && !existing_ce ? 1 : 0);  // canSpawnGrindBoss: informant % UI (0 no marcado CE)
    CtPutFieldVarint(out, 11, 2);  // default Medium until Start applies choice
    std::string ce_reward;
    for (int d = 0; d < 3; d++) {
        std::string reward;
        for (const CtRawField& g : CtRawFields(medium_reward)) {
            if (g.number == 4 || g.number == 5 || g.number == 8) continue;
            reward += g.raw;
        }
        const int xp_amount = CtXpAmount(prog, band, type, d);
        const int mt = CtMtAmount(type, d);
        CtPutFieldVarint(reward, 4, static_cast<uint64_t>(xp_amount > 0 ? 3 * xp_amount : 0));
        CtPutFieldVarint(reward, 5, static_cast<uint64_t>(mt));
        /* v38.105 economia: creditos = x3 da base, xp = x4 da base
         * (fim consertado prog39+ via CtXpAmount), MT CtMtAmount. */
        CtPutFieldVarint(reward, 8, static_cast<uint64_t>(xp_amount > 0 ? XpBoost5(xp_amount) : 0));
        if (d == 1) ce_reward = reward;  // v38.92 campo9 copia Medium
        std::string pr;
        CtPutFieldVarint(pr, 1, static_cast<uint64_t>(d + 1));
        CtPutFieldBytes(pr, 2, reward);
        CtPutFieldBytes(out, 19, pr);
    }
    CtPutFieldVarint(out, 22, static_cast<uint64_t>(target > 0 ? target : 0));
    if (ce_event) {
        /* v38.92 marcacao CE: campo8 uuid + campo9 recompensa Medium.
         * kept ja excluiu 8/9 antigos: exactamente um campo8. */
        if (ce_reward.empty()) return false;
        CtPutFieldBytes(out, 8, kCeUuid[ce_event - 1]);
        CtPutFieldBytes(out, 9, ce_reward);
    }
    if (!CtParse(mission, out)) {
        CtParse(mission, orig);
        return false;
    }
    return true;
}

/* At Start: apply the Mission Info choice to a contract mission.
 * Returns target level when this is a v36 contract, else -1. */
static int CtApplyChosenDifficulty(uintptr_t mission, int prog)
{
    const std::string orig = CtSerialize(mission);
    if (orig.empty()) return -1;
    int type = -1, target = -1, rewards = 0;
    bool progression_event = false;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 24 && f.wire == 0) type = static_cast<int>(f.value);
        if (f.number == 22 && f.wire == 0) target = static_cast<int>(f.value);
        if (f.number == 19 && f.wire == 2) rewards++;
        if (f.number == 20) progression_event = true;
    }
    if (progression_event || rewards != 3 || target < 0) return -1;
    if (!(type == 1 || type == 3 || type == 6)) return -1;
    if (CtBandForTarget(prog, target) < 0) return -1;
    const int chosen = g_ct_chosen < 0 ? 0 : g_ct_chosen > 2 ? 2 : g_ct_chosen;
    std::string out;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 11) continue;
        out += f.raw;
    }
    CtPutFieldVarint(out, 11, static_cast<uint64_t>(chosen + 1));
    if (!CtParse(mission, out)) {
        CtParse(mission, orig);
        return -1;
    }
    g_ct_bounty_initial = CtBountyInitial(prog, type, chosen);
    g_ct_bounty_cap = 3 * CtXpAmount(prog, CtBandForTarget(prog, target), type, 1);
    glog("contracts: start type %d target %d band %c difficulty %d "
         "(danger factor %s) bounty initial %d cap %d",
         type, target, "ABCD"[CtBandForTarget(prog, target)], chosen,
         chosen == 0 ? "0.66" : chosen == 2 ? "2.25" : "1",
         g_ct_bounty_initial, g_ct_bounty_cap);
    return target;
}


/* v38.4 boss/story XP (Joelmir approved): type 2 missions kept the
 * premium-zeroed PossibleReward (Tengs won with Player.xp +0, log
 * wave1_21); the original reward came from the server -- declared
 * lacuna. Approximation NAO-original: Medium of the boss progression
 * from the same orphan table as contracts, no band multiplier
 * (prog 0: credits 650, XP 650 -> 748 com o +15% v38.24,
 * components 748/4=187 via the v38.1 quarter rewrite,
 * weapons/device native full 748). Rewritten in the explore sweep
 * (briefing coerente) and at Start, only when the native reward
 * XP is 0 or it is our own earlier rewrite (650/650 -> 748/650;
 * 748/650 already done, silent); a native non-zero reward is left
 * to the generic v38.24 sweep, retry after abort is idempotent;
 * MT/blueprint-part reward fields and every other mission field
 * (progressionEvent, bossId, informant, gate) are preserved.
 * Tutorial (4), event (7) and contract/freelance/distress (1/3/6)
 * never reach here. Prog 39+ Medium is 0 in the orphan table:
 * left as-is and logged, no invented endgame value. */
static bool CtRewriteBossReward(uintptr_t mission, int player_prog)
{
    const std::string orig = CtSerialize(mission);
    if (orig.empty()) return false;
    int type = -1, target = -1, difficulty = -1;
    int existing_xp = 0, existing_credits = 0;
    struct Pr { uint64_t d; std::string payload; std::string reward; };
    std::vector<Pr> rewards;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 24 && f.wire == 0) type = static_cast<int>(f.value);
        if (f.number == 22 && f.wire == 0) target = static_cast<int>(f.value);
        if (f.number == 11 && f.wire == 0) difficulty = static_cast<int>(f.value);
        if (f.number == 19 && f.wire == 2) {
            Pr pr{0, f.bytes, {}};
            for (const CtRawField& g : CtRawFields(f.bytes)) {
                if (g.number == 1 && g.wire == 0) pr.d = g.value;
                if (g.number == 2 && g.wire == 2) pr.reward = g.bytes;
            }
            for (const CtRawField& g : CtRawFields(pr.reward)) {
                if (g.number == 8 && g.wire == 0 && static_cast<int>(g.value) > existing_xp)
                    existing_xp = static_cast<int>(g.value);
                if (g.number == 4 && g.wire == 0 && static_cast<int>(g.value) > existing_credits)
                    existing_credits = static_cast<int>(g.value);
            }
            rewards.push_back(std::move(pr));
        }
    }
    if (type != 2) return false;
    const bool from_target = target >= 0 && target <= 50;
    const int prog = from_target ? target : player_prog;
    /* v38.105 fim consertado + economia: chefe prog39-50 paga como
     * a prog38 (Medium 3190 -> xp 12760, creditos 9570, MT10).
     * amount = base antiga sem fim (reconhecimento), xp_amount =
     * base com fim; pago creditos x3, xp x4, MT10. */
    const int amount = CtRow(prog).xp[1];  // Medium, no band multiplier
    const int xp_amount = CtRow(prog > 38 ? 38 : prog).xp[1];
    if (xp_amount <= 0) return false;
    /* Ja a nossa reescrita economia (xp=4*base, credits=3*base)
     * -> feito, silencioso (sweep corre em cada explore). */
    if (!rewards.empty() && existing_xp == XpBoost5(xp_amount) &&
        existing_credits == 3 * xp_amount)
        return true;  // ja x5 v38.137; x4 antigo cai na reescrita abaixo
    /* Recompensa nativa nao-zero que nao e a nossa antiga
     * (650/650 pre-v38.24, 748/650 v38.24, 2600/650 xp-x4):
     * generic sweep. */
    if (existing_xp > 0 &&
        !(existing_credits == amount &&
          (existing_xp == amount || existing_xp == XpBoost15(amount) ||
           existing_xp == XpBoost5(xp_amount))) &&
        !(existing_credits == 3 * xp_amount && existing_xp == XpBoost5(xp_amount)))
        return false;
    int chosen = -1;
    for (const Pr& pr : rewards)
        if (static_cast<int>(pr.d) == difficulty && difficulty >= 1 && difficulty <= 3) chosen = difficulty;
    if (chosen < 0)
        for (const Pr& pr : rewards)
            if (pr.d == 2) chosen = 2;
    if (chosen < 0)
        for (const Pr& pr : rewards)
            if (pr.d >= 1 && pr.d <= 3) { chosen = static_cast<int>(pr.d); break; }
    if (chosen < 0) chosen = 2;
    std::string out;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 11 || f.number == 19) continue;
        out += f.raw;
    }
    CtPutFieldVarint(out, 11, static_cast<uint64_t>(chosen));
    if (rewards.empty()) {
        std::string reward;
        CtPutFieldVarint(reward, 4, static_cast<uint64_t>(3 * xp_amount));
        CtPutFieldVarint(reward, 5, 10);  // MT chefe10
        CtPutFieldVarint(reward, 8, static_cast<uint64_t>(XpBoost5(xp_amount)));
        std::string pr;
        CtPutFieldVarint(pr, 1, 2);
        CtPutFieldBytes(pr, 2, reward);
        CtPutFieldBytes(out, 19, pr);
    }
    for (const Pr& old : rewards) {
        std::string reward;
        for (const CtRawField& g : CtRawFields(old.reward)) {
            if (g.number == 4 || g.number == 5 || g.number == 8) continue;
            reward += g.raw;  // blueprint parts (1/7), rest preserved
        }
        CtPutFieldVarint(reward, 4, static_cast<uint64_t>(3 * xp_amount));
        CtPutFieldVarint(reward, 5, 10);  // MT chefe10
        CtPutFieldVarint(reward, 8, static_cast<uint64_t>(XpBoost5(xp_amount)));
        std::string pr;
        for (const CtRawField& g : CtRawFields(old.payload)) {
            if (g.number == 1 || g.number == 2) continue;
            pr += g.raw;
        }
        CtPutFieldVarint(pr, 1, (old.d >= 1 && old.d <= 3) ? old.d : 2);
        CtPutFieldBytes(pr, 2, reward);
        CtPutFieldBytes(out, 19, pr);
    }
    if (!CtParse(mission, out)) {
        CtParse(mission, orig);
        glog("boss xp: start type 2 prog %d reescrita falhou, missao intacta", prog);
        return false;
    }
    glog("boss xp: v38.137 type 2 prog %d (%s) Medium tabela orfa xp=%d (x5 de %d%s) credits=%d (x3) MT=10 "
         "componentes=%d armas/dispositivo=%d (antes xp %d credits %d) "
         "aproximacao NAO-original: recompensa boss era servidor, premium zerado; sem multiplicador banda",
         prog, from_target ? "targetProgressionLevel" : "jogador",
         XpBoost5(xp_amount), xp_amount, prog > 38 ? " fim consertado prog38" : "",
         3 * xp_amount, XpBoost5(xp_amount) / 20,
         XpBoost5(xp_amount), existing_xp, existing_credits);
    return true;
}

/* v38.113 recompensa historia zerada (decisao Joelmir 2026-12-19,
 * opcao 1): passo de progressao tipo 1/3/6 (progressionEvent campo20
 * ou targetProgressionLevel<0) nasceu com PossibleReward premium
 * 0/0 e nenhum caminho o reescrevia (contrato gerado exige target de
 * banda sem premium, chefe so tipo2, sweep x4 nao toca 0/0 em prog
 * normal): PL04 Contract02_A01 FM04_Sprint_Premium venceu pagando
 * XP+0 creditos+0 (log wave1_24_3dnl). Padrao fail-closed do chefe:
 * so tipo1/3/6, estado<3 (concluida/expirada nunca repaga), marca de
 * historia (progressionEvent ou target<0) e TODAS as recompensas
 * xp==0 e credits==0 (ou nenhuma); qualquer recompensa nao-zero que
 * nao seja ja a nossa formula exacta fica intacta. Base tabela orfa
 * sem banda: tipo1 Medium xp[1], tipo3 freelance_xp, tipo6
 * distress_xp; prog = target 0..50 senao jogador, fim prog>38 paga
 * como prog38. Pago xp x4, creditos x3, MT CtMtAmount (contrato
 * 3/5/10 por dificuldade da recompensa, freelance5, distress1):
 * freelance prog8 base800 -> XP3200 creditos2400 MT5. Todos os
 * outros campos preservados byte a byte (progressionEvent, bossId,
 * plano associado, pecas de blueprint nos campos 1/7 da recompensa);
 * sem pecas novas (v38.90 intacta), sem informante (v38.88 intacta:
 * CtApplyChosenDifficulty continua a recusar target-1), sem bounty
 * novo. Corre no sweep do mapa e no Start via XpBoostMission;
 * idempotente (formula exacta = feito, silencioso); parse falhar
 * restaura original. Aproximacao declarada NAO-original: valor do
 * passo era servidor/premium sem XP, como chefe tipo2 v38.105.
 * Sem hook novo (123). Rollback v38.112 nao desfaz recompensa paga. */
static int CtStoryBase(int type, int prog)
{
    const CtProgRow& r = CtRow(prog > 38 ? 38 : prog);
    if (type == 1) return r.xp[1];
    if (type == 3) return r.freelance_xp;
    if (type == 6) return r.distress_xp;
    return 0;
}

static bool CtRewriteStoryReward(uintptr_t mission, int player_prog)
{
    const std::string orig = CtSerialize(mission);
    if (orig.empty()) return false;
    int type = -1, target = -1, difficulty = -1, state = 0;
    bool progression_event = false, has_target = false;
    struct Pr { uint64_t d; std::string payload; std::string reward;
                int xp; int credits; };
    std::vector<Pr> rewards;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 24 && f.wire == 0) type = static_cast<int>(f.value);
        if (f.number == 22 && f.wire == 0) { target = static_cast<int>(f.value); has_target = true; }
        if (f.number == 11 && f.wire == 0) difficulty = static_cast<int>(f.value);
        if (f.number == 21 && f.wire == 0) state = static_cast<int>(f.value);
        if (f.number == 20) progression_event = true;
        if (f.number == 19 && f.wire == 2) {
            Pr pr{0, f.bytes, {}, 0, 0};
            for (const CtRawField& g : CtRawFields(f.bytes)) {
                if (g.number == 1 && g.wire == 0) pr.d = g.value;
                if (g.number == 2 && g.wire == 2) pr.reward = g.bytes;
            }
            for (const CtRawField& g : CtRawFields(pr.reward)) {
                if (g.number == 8 && g.wire == 0) pr.xp = static_cast<int>(g.value);
                if (g.number == 4 && g.wire == 0) pr.credits = static_cast<int>(g.value);
            }
            rewards.push_back(std::move(pr));
        }
    }
    if (!(type == 1 || type == 3 || type == 6)) return false;
    if (state >= 3) return false;  // concluida/expirada: nunca repagar
    if (!progression_event && !(has_target && target < 0)) return false;  // gerada normal/sem marca
    const bool from_target = target >= 0 && target <= 50;
    const int prog = from_target ? target : player_prog;
    if (prog < 0 || prog > 50) return false;
    const int base = CtStoryBase(type, prog);
    if (base <= 0) return false;
    bool all_zero = true, all_ours = !rewards.empty();
    for (const Pr& pr : rewards) {
        if (pr.xp != 0 || pr.credits != 0) all_zero = false;
        if (!(pr.xp == XpBoost5(base) && pr.credits == 3 * base))
            all_ours = false;
    }
    if (all_ours) return true;  // ja x5: idempotente, silencioso
    bool all_old4 = !rewards.empty();
    for (const Pr& pr : rewards)
        if (!(pr.xp == XpBoost4(base) && pr.credits == 3 * base)) all_old4 = false;
    if (!all_zero && !all_old4) return false;  // nativa nao-zero/desconhecida: intacta; x4 antigo reescreve x5
    int chosen = (difficulty >= 1 && difficulty <= 3) ? difficulty : 2;
    std::string out;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 11 || f.number == 19) continue;
        out += f.raw;  // progressionEvent/bossId/plano/resto preservados
    }
    CtPutFieldVarint(out, 11, static_cast<uint64_t>(chosen));
    if (rewards.empty()) {
        std::string reward;
        CtPutFieldVarint(reward, 4, static_cast<uint64_t>(3 * base));
        CtPutFieldVarint(reward, 5, static_cast<uint64_t>(CtMtAmount(type, chosen - 1)));
        CtPutFieldVarint(reward, 8, static_cast<uint64_t>(XpBoost5(base)));
        std::string pr;
        CtPutFieldVarint(pr, 1, static_cast<uint64_t>(chosen));
        CtPutFieldBytes(pr, 2, reward);
        CtPutFieldBytes(out, 19, pr);
    }
    for (const Pr& old : rewards) {
        const int d = (old.d >= 1 && old.d <= 3) ? static_cast<int>(old.d) : chosen;
        std::string reward;
        for (const CtRawField& g : CtRawFields(old.reward)) {
            if (g.number == 4 || g.number == 5 || g.number == 8) continue;
            reward += g.raw;  // pecas blueprint (1/7) e resto preservados
        }
        CtPutFieldVarint(reward, 4, static_cast<uint64_t>(3 * base));
        CtPutFieldVarint(reward, 5, static_cast<uint64_t>(CtMtAmount(type, d - 1)));
        CtPutFieldVarint(reward, 8, static_cast<uint64_t>(XpBoost5(base)));
        std::string pr;
        for (const CtRawField& g : CtRawFields(old.payload)) {
            if (g.number == 1 || g.number == 2) continue;
            pr += g.raw;
        }
        CtPutFieldVarint(pr, 1, static_cast<uint64_t>(d));
        CtPutFieldBytes(pr, 2, reward);
        CtPutFieldBytes(out, 19, pr);
    }
    if (!CtParse(mission, out)) {
        CtParse(mission, orig);
        glog("historia xp: v38.113 tipo %d prog %d reescrita falhou, missao intacta", type, prog);
        return false;
    }
    glog("historia xp: v38.137 tipo %d prog %d (%s) base %d xp=%d (x5) credits=%d (x3) MT=%d "
         "componentes=%d (antes 0/0 premium zerado) aproximacao NAO-original: passo era "
         "servidor/premium sem XP; progressao/plano preservados, sem pecas/informante",
         type, prog, from_target ? "targetProgressionLevel" : "jogador",
         base, XpBoost5(base), 3 * base, CtMtAmount(type, chosen - 1),
         XpBoost5(base) / 20);
    return true;
}

extern "C" int p116_ct_selected_credits(uintptr_t mission)
{
    const std::string orig = CtSerialize(mission);
    if (orig.empty()) return -1;
    int type = -1, difficulty = -1, target = -1, rewards = 0;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 24 && f.wire == 0) type = static_cast<int>(f.value);
        if (f.number == 11 && f.wire == 0) difficulty = static_cast<int>(f.value);
        if (f.number == 22 && f.wire == 0) target = static_cast<int>(f.value);
        if (f.number == 19 && f.wire == 2) rewards++;
    }
    const bool contract = (type == 1 || type == 3 || type == 6) && rewards == 3;
    const bool boss = type == 2 && rewards >= 1;
    /* v38.113: historia tipo1/3/6 reescrita (progressionEvent ou
     * target<0, rewards>=1) paga creditos uma vez pelo wrapper como
     * o chefe; reconhecimento exacto da formula abaixo. */
    bool story = false;
    {
        bool progression_event = false, has_target = false;
        for (const CtRawField& f : CtRawFields(orig)) {
            if (f.number == 20) progression_event = true;
            if (f.number == 22 && f.wire == 0) has_target = true;
        }
        story = (type == 1 || type == 3 || type == 6) && rewards >= 1 &&
                (progression_event || (has_target && target < 0));
    }
    if ((!contract && !boss && !story) || difficulty < 1)
        return -1;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number != 19 || f.wire != 2) continue;
        uint64_t d = 0;
        std::string reward;
        for (const CtRawField& g : CtRawFields(f.bytes)) {
            if (g.number == 1 && g.wire == 0) d = g.value;
            if (g.number == 2 && g.wire == 2) reward = g.bytes;
        }
        if (static_cast<int>(d) != difficulty) continue;
        int credits = 0, xp = 0;
        for (const CtRawField& g : CtRawFields(reward)) {
            if (g.number == 4 && g.wire == 0) credits = static_cast<int>(g.value);
            if (g.number == 8 && g.wire == 0) xp = static_cast<int>(g.value);
        }
        if (boss) {
            /* Only our rewrite is paid here, exactly once by the
             * finish wrapper (native finish pays XP/MT, not credits).
             * Antiga: credits == Medium, xp Medium/boost15/4*Medium.
             * Economia v38.105: credits == 3*base38, xp == 4*base38.
             * A native/zero boss reward returns -1, nothing invented. */
            bool ours = credits > 0 && (xp == credits || xp == XpBoost15(credits) ||
                                        xp == XpBoost4(credits));
            if (ours && target >= 0 && target <= 50)
                ours = credits == CtRow(target).xp[1];
            else if (ours) {
                ours = false;
                for (int p = 0; p <= 38 && !ours; p++) ours = credits == CtRow(p).xp[1];
            }
            if (!ours && credits > 0 && xp > 0 && (3 * xp == 5 * credits || 3 * xp == 4 * credits)) {
                const int base = credits / 3;
                if (credits == 3 * base && (xp == 5 * base || xp == 4 * base)) {
                    if (target >= 0 && target <= 50)
                        ours = base == CtRow(target > 38 ? 38 : target).xp[1];
                    else
                        for (int p = 0; p <= 38 && !ours; p++) ours = base == CtRow(p).xp[1];
                }
            }
            return ours ? credits : -1;
        }
        if (story && !contract) {
            /* So a nossa formula historia (creditos=3*base, xp=4*base
             * da tabela orfa tipo/prog) e paga aqui; nativa/zero = -1,
             * nada inventado. Contrato gerado (rewards==3 sem marca
             * historia) continua no caminho normal abaixo. */
            bool ours = credits > 0 && xp > 0 && (3 * xp == 5 * credits || 3 * xp == 4 * credits) &&
                        credits % 3 == 0;
            if (ours) {
                const int base = credits / 3;
                if (target >= 0 && target <= 50)
                    ours = base == CtStoryBase(type, target);
                else {
                    ours = false;
                    for (int p = 0; p <= 50 && !ours; p++)
                        ours = base == CtStoryBase(type, p);
                }
            }
            return ours ? credits : -1;
        }
        return credits;
    }
    return -1;
}


/* ================================================================== */
/* v38.105 XP x4 sweep (regra Joelmir 2026-12-18, NAO-original)      */
/* ================================================================== */
/* One idempotent pass over a mission's PossibleReward xp fields
 * (Reward field 8; credits field 4 untouched), run in the explore
 * sweep (briefing/Mission Info shows the new value) and again at
 * Start. Converte missoes antigas no save sem dupla aplicacao:
 *   xp == credits (>0)       -> xp = 4*credits (original)
 *   xp == boost15(credits)   -> xp = 4*credits (v38.24 +15%)
 *   xp == 4*credits          -> ja x4, intacta
 *   tipo7 credits=0: base 20/30/50/100/250/500, nascida +15%
 *     23/35/58/115/288/575 ou dupla antiga 26/40/67/132/331/661
 *     -> x4 da base (80/120/200/400/1000/2000); ja x4 intacta;
 *     desconhecido intacto (conjuntos disjuntos)
 *   tipo1/3 prog39+ xp=0 credits=0 -> fim consertado: xp =
 *     4*CtXpAmount(prog38, banda do target, dificuldade);
 *     banda desconhecida = fail-closed, zero fica zero
 *   outro xp>0 (nativo xp!=credits, ex. tutorial): x4 uma vez,
 *     guardado por marcador bridge_xp4_ gravado ANTES da
 *     reescrita; se o marcador antigo bridge_xp15_ ja tinha a
 *     missao (boost +15% aplicado), converte XpFromBoost15.
 * Campo9 CE (contractEventReward) converte pelo mesmo padrao
 * credits. Tipos 1/2/3/4/6/7; finished/expired (state>=3)
 * saltados; resto byte a byte; parse falhar restaura original. */
static std::set<std::string> g_xp15_marked;
static std::set<std::string> g_xp4_marked;
static std::set<std::string> g_xp5_marked; /* v38.137 conversao x4->x5 uma vez */
static std::string g_xp15_player;
static bool g_xp15_loaded = false;

static std::string XpMarkerPath(const std::string& player, const char* prefix)
{
    const std::string dir = BridgeSaveDir();
    if (dir.empty() || player.empty()) return {};
    std::string id = player;
    for (char& ch : id)
        if (!isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
    return dir + prefix + id + ".txt";
}

static void XpLoadMarkerFile(const std::string& player, const char* prefix,
                             std::set<std::string>& out)
{
    out.clear();
    const std::string path = XpMarkerPath(player, prefix);
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        std::string id(line);
        while (!id.empty() && (id.back() == '\n' || id.back() == '\r')) id.pop_back();
        if (!id.empty() && out.size() < 8192) out.insert(id);
    }
    fclose(f);
}

static void Xp15LoadMarkers(const std::string& player)
{
    if (g_xp15_loaded && g_xp15_player == player) return;
    g_xp15_loaded = true;
    g_xp15_player = player;
    XpLoadMarkerFile(player, "bridge_xp15_", g_xp15_marked);
    XpLoadMarkerFile(player, "bridge_xp4_", g_xp4_marked);
    XpLoadMarkerFile(player, "bridge_xp5_", g_xp5_marked);
}

static bool Xp4Mark(const std::string& player, const std::string& instance)
{
    if (instance.empty() || instance.size() > 200) return false;
    Xp15LoadMarkers(player);
    if (g_xp5_marked.count(instance)) return true;
    const std::string path = XpMarkerPath(player, "bridge_xp5_");
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "a");
    if (!f) return false;
    fprintf(f, "%s\n", instance.c_str());
    fflush(f);
    fclose(f);
    g_xp5_marked.insert(instance);
    return true;
}

/* Returns true when the mission reward xp was rewritten. */
static bool XpBoostMission(uintptr_t mission, int player_prog,
                           const std::string& player_id)
{
    const std::string orig = CtSerialize(mission);
    if (orig.empty()) return false;
    int type = -1, state = 0, target = -1;
    std::string instance;
    struct Pr { std::string payload; std::string reward; int credits; int xp; int difficulty; };
    std::vector<Pr> rewards;
    std::vector<Pr> ce_rewards;  // campo9 Reward directo
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 24 && f.wire == 0) type = static_cast<int>(f.value);
        if (f.number == 21 && f.wire == 0) state = static_cast<int>(f.value);
        if (f.number == 22 && f.wire == 0) target = static_cast<int>(f.value);
        if (f.number == 15 && f.wire == 2) instance = f.bytes;
        if (f.number == 19 && f.wire == 2) {
            Pr pr{f.bytes, {}, 0, 0, 0};
            for (const CtRawField& g : CtRawFields(f.bytes)) {
                if (g.number == 1 && g.wire == 0) pr.difficulty = static_cast<int>(g.value);
                if (g.number == 2 && g.wire == 2) pr.reward = g.bytes;
            }
            for (const CtRawField& g : CtRawFields(pr.reward)) {
                if (g.number == 4 && g.wire == 0) pr.credits = static_cast<int>(g.value);
                if (g.number == 8 && g.wire == 0) pr.xp = static_cast<int>(g.value);
            }
            rewards.push_back(std::move(pr));
        }
        if (f.number == 9 && f.wire == 2) {
            Pr pr{{}, f.bytes, 0, 0, 0};
            for (const CtRawField& g : CtRawFields(f.bytes)) {
                if (g.number == 4 && g.wire == 0) pr.credits = static_cast<int>(g.value);
                if (g.number == 8 && g.wire == 0) pr.xp = static_cast<int>(g.value);
            }
            ce_rewards.push_back(std::move(pr));
        }
    }
    if (!(type == 1 || type == 2 || type == 3 || type == 4 ||
          type == 6 || type == 7))
        return false;
    if (state >= 3) return false;  // finished/expired: never re-pay
    if (type == 2 && CtRewriteBossReward(mission, player_prog))
        return false;  // table cases done there (x4, fim consertado)
    if ((type == 1 || type == 3 || type == 6) &&
        CtRewriteStoryReward(mission, player_prog))
        return false;  // v38.113 historia 0/0 reescrita (sweep+Start)
    if (rewards.empty() && ce_rewards.empty()) return false;
    Xp15LoadMarkers(player_id);
    if (!instance.empty() && g_xp5_marked.count(instance))
        return false;  // ja convertido x5 (marcador gravado antes)
    const bool was4marked = !instance.empty() && g_xp4_marked.count(instance);
    const bool was15 = !instance.empty() && g_xp15_marked.count(instance);
    auto ev_base_of = [](int xp) -> int {
        switch (xp) {
            case 20: case 23: case 26: return 20;
            case 30: case 35: case 40: return 30;
            case 50: case 58: case 67: return 50;
            case 100: case 115: case 132: return 100;
            case 250: case 288: case 331: return 250;
            case 500: case 575: case 661: return 500;
            default: return 0;
        }
    };
    const int band = (type == 1 || type == 3) && player_prog > 38
                         ? CtBandForTarget(player_prog, target) : -1;
    bool changed = false, need_marker = false;
    std::vector<int> new_xp, new_credits, new_mt;
    std::vector<int> new_ce_xp, new_ce_credits, new_ce_mt;
    auto born_econ = [](int credits, int xp) {
        return credits > 0 && xp > 0 && credits % 3 == 0 && xp == 5 * (credits / 3);
    };
    auto born_econ4 = [](int credits, int xp) {
        return credits > 0 && xp > 0 && credits % 3 == 0 && xp == 4 * (credits / 3);
    };
    for (const Pr& pr : rewards) {
        int nx = pr.xp, nc = pr.credits, nm = -1;
        if (was4marked && pr.xp > 0) {
            nx = static_cast<int>((static_cast<int64_t>(pr.xp) * 5 + 2) / 4); need_marker = true;
        } else if (born_econ(pr.credits, pr.xp)) {
            /* ja economia v38.137: creditos3base xp5base, intacta */
        } else if (born_econ4(pr.credits, pr.xp)) {
            nx = XpBoost5(pr.credits / 3); /* x4 antigo -> x5, creditos iguais */
        } else if (type == 7) {
            const int base = pr.credits > 0 ? ev_base_of(pr.credits)
                                            : ev_base_of(pr.xp);
            if (base > 0 && (pr.credits == 0 || pr.credits == base)) {
                nx = XpBoost5(base); nc = 3 * base; need_marker = true;
            }
        } else if (pr.credits > 0 && pr.xp > 0 &&
                   (pr.xp == pr.credits || pr.xp == XpBoost15(pr.credits) ||
                    pr.xp == XpBoost4(pr.credits))) {
            nx = XpBoost5(pr.credits); nc = 3 * pr.credits;
            if (type == 1 || type == 3 || type == 6)
                nm = CtMtAmount(type, pr.difficulty - 1);
            else if (type == 2) nm = 10;
        } else if ((type == 1 || type == 3) && player_prog > 38 &&
                   pr.xp == 0 && pr.credits == 0 && band >= 0 &&
                   pr.difficulty >= 1 && pr.difficulty <= 3) {
            const int base = CtXpAmount(player_prog, band, type, pr.difficulty - 1);
            nx = XpBoost5(base); nc = 3 * base;
            nm = CtMtAmount(type, pr.difficulty - 1);
        } else if (pr.xp > 0) {
            bool born4 = false;
            if ((type == 1 || type == 3) && pr.credits == 0)
                for (int b = 0; b < 4 && !born4; b++)
                    for (int d = 0; d < 3 && !born4; d++)
                        born4 = pr.xp == XpBoost4(CtXpAmount(39, b, type, d)) ||
                                pr.xp == XpBoost5(CtXpAmount(39, b, type, d));
            if (born4) {
                /* xp-x4 sem creditos (nunca entregue): completa economia */
                nc = 3 * (pr.xp / (pr.xp % 5 == 0 ? 5 : 4)); nx = XpBoost5(pr.xp / (pr.xp % 5 == 0 ? 5 : 4));
                nm = CtMtAmount(type, pr.difficulty - 1);
            } else {
                nx = was15 ? XpFromBoost15(pr.xp) : XpBoost5(pr.xp);
                if (pr.credits > 0) nc = 3 * pr.credits;
                if (type == 2) nm = 10;
                need_marker = true;
            }
        }
        new_xp.push_back(nx); new_credits.push_back(nc); new_mt.push_back(nm);
        changed = changed || nx != pr.xp || nc != pr.credits || nm >= 0;
    }
    for (const Pr& pr : ce_rewards) {
        int nx = pr.xp, nc = pr.credits, nm = -1;
        if (was4marked && pr.xp > 0) { nx = static_cast<int>((static_cast<int64_t>(pr.xp) * 5 + 2) / 4); need_marker = true; }
        else
        if (born_econ4(pr.credits, pr.xp)) {
            nx = XpBoost5(pr.credits / 3); nm = 5;
        } else if (!born_econ(pr.credits, pr.xp) && pr.credits > 0 && pr.xp > 0 &&
            (pr.xp == pr.credits || pr.xp == XpBoost15(pr.credits) ||
             pr.xp == XpBoost4(pr.credits))) {
            nx = XpBoost5(pr.credits); nc = 3 * pr.credits; nm = 5;
        }
        new_ce_xp.push_back(nx); new_ce_credits.push_back(nc); new_ce_mt.push_back(nm);
        changed = changed || nx != pr.xp || nc != pr.credits || nm >= 0;
    }
    if (!changed) return false;
    if (need_marker && !Xp4Mark(player_id, instance)) {
        glog("xp: v38.105 tipo %d sem marcador gravavel, sem x4/x3 (fail-closed, sem dupla aplicacao)", type);
        return false;
    }
    std::string out;
    size_t ri = 0, ci = 0;
    for (const CtRawField& f : CtRawFields(orig)) {
        if (f.number == 19 && f.wire == 2) {
            const Pr& pr = rewards[ri];
            std::string reward;
            for (const CtRawField& g : CtRawFields(pr.reward)) {
                if (g.number == 4 || g.number == 8) continue;
                if (g.number == 5 && new_mt[ri] >= 0) continue;
                reward += g.raw;  // MT antigo/parts/rest preserved
            }
            CtPutFieldVarint(reward, 4, static_cast<uint64_t>(new_credits[ri] > 0 ? new_credits[ri] : 0));
            if (new_mt[ri] >= 0)
                CtPutFieldVarint(reward, 5, static_cast<uint64_t>(new_mt[ri]));
            CtPutFieldVarint(reward, 8, static_cast<uint64_t>(new_xp[ri] > 0 ? new_xp[ri] : 0));
            std::string payload;
            for (const CtRawField& g : CtRawFields(pr.payload)) {
                if (g.number == 2) continue;
                payload += g.raw;
            }
            CtPutFieldBytes(payload, 2, reward);
            CtPutFieldBytes(out, 19, payload);
            ri++;
            continue;
        }
        if (f.number == 9 && f.wire == 2 && ci < ce_rewards.size()) {
            const Pr& pr = ce_rewards[ci];
            std::string reward;
            for (const CtRawField& g : CtRawFields(pr.reward)) {
                if (g.number == 4 || g.number == 8) continue;
                if (g.number == 5 && new_ce_mt[ci] >= 0) continue;
                reward += g.raw;
            }
            CtPutFieldVarint(reward, 4, static_cast<uint64_t>(new_ce_credits[ci] > 0 ? new_ce_credits[ci] : 0));
            if (new_ce_mt[ci] >= 0)
                CtPutFieldVarint(reward, 5, static_cast<uint64_t>(new_ce_mt[ci]));
            CtPutFieldVarint(reward, 8, static_cast<uint64_t>(new_ce_xp[ci] > 0 ? new_ce_xp[ci] : 0));
            CtPutFieldBytes(out, 9, reward);
            ci++;
            continue;
        }
        out += f.raw;
    }
    if (!CtParse(mission, out)) {
        CtParse(mission, orig);
        glog("xp: v38.105 tipo %d reescrita falhou, missao intacta", type);
        return false;
    }
    for (size_t i = 0; i < rewards.size(); i++)
        if (new_xp[i] != rewards[i].xp || new_credits[i] != rewards[i].credits)
            glog("xp: v38.105 economia tipo %d xp %d->%d credits %d->%d MT %d componentes %d ajuste NAO-original Joelmir%s",
                 type, rewards[i].xp, new_xp[i], rewards[i].credits,
                 new_credits[i], new_mt[i], new_xp[i] / 20,
                 rewards[i].xp == 0 ? " (fim consertado prog39+ paga como prog38)" : "");
    for (size_t i = 0; i < ce_rewards.size(); i++)
        if (new_ce_xp[i] != ce_rewards[i].xp || new_ce_credits[i] != ce_rewards[i].credits)
            glog("xp: v38.105 economia CE campo9 xp %d->%d credits %d->%d MT %d",
                 ce_rewards[i].xp, new_ce_xp[i], ce_rewards[i].credits,
                 new_ce_credits[i], new_ce_mt[i]);
    return true;
}

/* Explore sweep: every mission on the map, before the briefing. */
static void XpBoostSweep(uintptr_t missions, int player_prog,
                         const std::string& player_id)
{
    if (!missions || !g_ct_serialize || !g_ct_parse) return;
    const uintptr_t embedded = *(uintptr_t*)(missions + 0x10);
    if (!embedded) return;
    const uintptr_t items = *(uintptr_t*)(embedded + 0x80),
                    count = *(uintptr_t*)(embedded + 0x80 + 4);
    int changed = 0, total = 0;
    for (uintptr_t i = 0; items && i < count && i < 4096; i++) {
        const uintptr_t m = *(uintptr_t*)(items + 4 * i);
        if (!m) continue;
        total++;
        if (XpBoostMission(m, player_prog, player_id)) changed++;
    }
    if (changed)
        glog("xp: v38.105 sweep explore %d/%d missao(oes) com xp x4 (briefing coerente, sem dupla aplicacao)",
             changed, total);
}

/* ================================================================== */
/* Informants (informants.cpp)                                         */
/* ================================================================== */

static constexpr uintptr_t kInfBrokerMissionService = 0x5c;
static constexpr uintptr_t kInfDmBroker = 0x100;
static constexpr uintptr_t kInfDmPlayer = 0x84;
static constexpr uintptr_t kInfMissionHasBits = 0x08;
static constexpr uintptr_t kInfMissionHasBossId = 0x20;
static constexpr uintptr_t kInfMissionBossId = 0x1c;
static constexpr uintptr_t kInfMissionHasState = 0x100000;
static constexpr uintptr_t kInfMissionState = 0x7c;
static constexpr uintptr_t kInfMissionStateStarted = 2;
static constexpr uintptr_t kInfMissionType = 0x84;
static constexpr uintptr_t kInfMissionHasProgressionEvent = 0x80000;
static constexpr uintptr_t kInfMissionEvent = 0x78;
static constexpr uintptr_t kInfPlayerEventIds = 0xc0;
static constexpr int kInfMissionTypeEventChallenge = 7;

static uintptr_t g_inf_add_grind_boss = 0;
static uintptr_t g_inf_hash = 0;
static uintptr_t g_inf_boss_data = 0;
static uintptr_t g_inf_progression_rewards = 0;
static uintptr_t g_inf_message_for_ref = 0;
static uintptr_t g_inf_required_events = 0;
static uintptr_t g_inf_string_assign = 0;
static constexpr uintptr_t kInfMissionLocation = 0x54;
static constexpr uintptr_t kInfLocationId = 0x10;
static constexpr uintptr_t kInfPlayerLocations = 0x88;
static constexpr uint32_t kTengsBossUid = 4069018438u;  // Ship_A01_HB04_Vh'arusTengs (v24: under the informant rule)
static constexpr uintptr_t kInfServiceStaticData = 0x04;
static constexpr uintptr_t kInfRewardGrindBosses = 0xfc;
static constexpr uintptr_t kInfGrindBossId = 0x10;
static std::unordered_set<uint32_t> g_inf_waiting_informants;
static std::vector<uint32_t> g_inf_waiting_order;
static constexpr uintptr_t kInfMissionInstanceId = 0x50;
static constexpr uintptr_t kInfMissionStateAvailable = 1, kInfMissionStateExpired = 4, kInfMissionTypeBoss = 2;
static constexpr uintptr_t kInfCollectionEmbedded = 0x10, kInfEmbeddedMissions = 0x80;
static constexpr uintptr_t kInfPlayerKilledBosses = 0x6c;
static constexpr uintptr_t kInfKilledBossId = 0x14;
static constexpr uintptr_t kInfBossDataUid = 0x0c, kInfBossDataInformants = 0x20;
static std::set<std::string> g_inf_held;
static std::unordered_set<uint32_t> g_inf_logged_held;

using InfHashFn = uint32_t (*)(const std::string*);

static std::string InfBossId(uintptr_t mission)
{
    if (!(*(uint32_t*)(mission + kInfMissionHasBits) & kInfMissionHasBossId)) return {};
    return ReadStdString(*(uintptr_t*)(mission + kInfMissionBossId));
}

static std::unordered_set<uint32_t> InfKilledBosses(uintptr_t player)
{
    std::unordered_set<uint32_t> killed;
    const uintptr_t kb = *(uintptr_t*)(player + kInfPlayerKilledBosses), kn = *(uintptr_t*)(player + kInfPlayerKilledBosses + 4);
    for (uintptr_t i = 0; kb && i < kn && i < 1024; i++) {
        const uintptr_t k = *(uintptr_t*)(kb + 4 * i);
        const uintptr_t id = k ? *(uintptr_t*)(k + kInfKilledBossId) : 0;
        if (id) killed.insert(((InfHashFn)g_inf_hash)((const std::string*)id));
    }
    return killed;
}

/* Id (std::string*) of the first informant, in the order addGindBoss uses,
 * that belongs to a boss whose mission waits; 0 when there is none. */
static uintptr_t InfWaitingInformant(uintptr_t service, uintptr_t player)
{
    if (g_inf_waiting_informants.empty() || !g_inf_progression_rewards || !g_inf_message_for_ref || !g_inf_required_events) return 0;
    const uintptr_t data = *(uintptr_t*)(service + kInfServiceStaticData);
    if (!data) return 0;
    uint32_t scratch[2] = {0, 0};
    using ProgressionRewardsFn = void (*)(uint32_t*, uintptr_t);
    ((ProgressionRewardsFn)g_inf_progression_rewards)(scratch, data);
    const uintptr_t refs = scratch[0], rewards = scratch[1];
    const uintptr_t bosses = *(uintptr_t*)(data);  // the static data's collection
    if (!refs || !rewards || !bosses) return 0;
    const std::unordered_set<uint32_t> killed = InfKilledBosses(player);
    const uintptr_t items = *(uintptr_t*)(refs), n = *(uintptr_t*)(refs + 4);
    using MessageForRefFn = uintptr_t (*)(uintptr_t, uintptr_t);
    using RequiredEventsFn = uint32_t (*)(uintptr_t, uintptr_t, uintptr_t);
    for (uintptr_t i = 0; items && i < n && i < 4096; i++) {
        const uintptr_t reward = ((MessageForRefFn)g_inf_message_for_ref)(rewards, *(uintptr_t*)(items + 4 * i));
        if (!reward || (((RequiredEventsFn)g_inf_required_events)(service, player, reward) & 0xff) != 1) continue;
        const uintptr_t gb = *(uintptr_t*)(reward + kInfRewardGrindBosses), gn = *(uintptr_t*)(reward + kInfRewardGrindBosses + 4);
        for (uintptr_t j = 0; gb && j < gn && j < 64; j++) {
            const uintptr_t msg = ((MessageForRefFn)g_inf_message_for_ref)(bosses, *(uintptr_t*)(gb + 4 * j));
            const uintptr_t id = msg ? *(uintptr_t*)(msg + kInfGrindBossId) : 0;
            if (!id) continue;
            const uint32_t uid = ((InfHashFn)g_inf_hash)((const std::string*)id);
            if (!killed.count(uid) && g_inf_waiting_informants.count(uid)) return id;
        }
    }
    return 0;
}

/* std::string* with the id of the first informant (not killed) of the first
 * boss that waits, whether or not a progression reward unlocked it yet. */
static uintptr_t InfFirstWaitingInformant(uintptr_t player)
{
    static std::unordered_map<uint32_t, std::string> strings;  // uid -> std::string (kept)
    const std::unordered_set<uint32_t> killed = InfKilledBosses(player);
    for (const uint32_t uid : g_inf_waiting_order) {
        if (killed.count(uid)) continue;
        const char* id = LookupInformant(uid, nullptr);
        if (!id) continue;
        std::string& s = strings[uid];
        if (s.empty()) s = id;
        return (uintptr_t)&s;
    }
    return 0;
}

/* void MissionService::start(network::model::Mission&) */
static void InfStartHook(uintptr_t service, uintptr_t mission)
{
    p116_pain_bonus_clear();  // v38.104 bonus Pain nao vaza entre missoes
    g_current_proto_type = (int)*(uint32_t*)(mission + kInfMissionType);
    *(uint32_t*)(mission + kInfMissionHasBits) = *(uint32_t*)(mission + kInfMissionHasBits) | kInfMissionHasState;
    *(uint32_t*)(mission + kInfMissionState) = kInfMissionStateStarted;
    {
        const uint32_t proto_type = *(uint32_t*)(mission + kInfMissionType);
        g_power_ctx_active = proto_type == 1 || proto_type == 3 || proto_type == 6;
        g_power_factor_milli = g_power_ctx_active ? PowerFactorMilli(g_ct_chosen) : 1000;
        if (g_power_ctx_active)
            glog("power: dificuldade escolhida %d expected x%d/1000 (E850 M1000 H1250 moderado NAO-original) popup+Pain coerentes, required 0/0 sem gate novo",
                 g_ct_chosen, g_power_factor_milli);
    }
    if (*(uint32_t*)(mission + kInfMissionType) == kInfMissionTypeBoss) {
        /* v38.4: boss/story reward before the bossId early return below
         * (a boss mission always carries its bossId, so the contract
         * path never reached it and the premium-zero reward paid +0). */
        const uintptr_t dm0 = service - kInfBrokerMissionService - kInfDmBroker;
        const uintptr_t player0 = *(uintptr_t*)(dm0 + kInfDmPlayer);
        const int prog0 = player0 ? static_cast<int>(*(uint32_t*)(player0 + 0xd0)) : g_ct_prog;
        if (prog0 >= 0 && prog0 <= 50) g_ct_prog = prog0;
        CtRewriteBossReward(mission, g_ct_prog < 0 ? prog0 : g_ct_prog);
    }
    {
        /* v38.24: +15% xp at Start for every mission type (tutorial
         * with informant and event included, before their early
         * returns); explore sweep already did map missions, the
         * pattern/marker makes this a no-op then, never double. */
        const uintptr_t dm1 = service - kInfBrokerMissionService - kInfDmBroker;
        const uintptr_t player1 = *(uintptr_t*)(dm1 + kInfDmPlayer);
        const int prog1 = player1 ? static_cast<int>(*(uint32_t*)(player1 + 0xd0)) : g_ct_prog;
        XpBoostMission(mission, prog1 < 0 ? 0 : prog1,
                       player1 ? EvPlayerId(player1) : std::string());
    }
    if (!InfBossId(mission).empty()) {
        // v32: proof log kept from v31 (bounded: once per mission start): the original
        // TUTO_011 tutorial mission arrives with its informant already
        // assigned natively (addGindBoss in createTutorial), so this hook
        // must not reassign it. Name it so the phone log proves who it is.
        const std::string pre = InfBossId(mission);
        const char* pre_name = nullptr;
        if (g_inf_hash)
            LookupInformant(((InfHashFn)g_inf_hash)(*(std::string**)(mission + kInfMissionBossId)), &pre_name);
        glog("informants: mission type %u already has informant %s (%s) assigned natively, kept",
             *(uint32_t*)(mission + kInfMissionType), pre.c_str(),
             pre_name ? pre_name : "?");
        return;
    }
    if (*(uint32_t*)(mission + kInfMissionType) == kInfMissionTypeEventChallenge) {  // event challenges (events.cpp)
        EvTicketsDebitOnStart(service, mission);  // v20: debit the challenge's ticket cost (fail-open, never blocks)
        return;
    }
    const uintptr_t dm = service - kInfBrokerMissionService - kInfDmBroker;
    const uintptr_t player = *(uintptr_t*)(dm + kInfDmPlayer);
    if (!player) return;
    /* v36: contract difficulty choice + informant chance. The roll was
     * server-side originally; local roll at Start is NAO-original.
     * No pity. Tutorial/event/boss paths never reach here as contracts. */
    const int prog = static_cast<int>(*(uint32_t*)(player + 0xd0));
    if (prog >= 0 && prog <= 50) g_ct_prog = prog;
    const int ct_target = CtApplyChosenDifficulty(mission, g_ct_prog < 0 ? prog : g_ct_prog);
    /* v38.88 (decisao Joelmir): so contrato normal reconhecido da
     * informante. Tipo 1 com target na banda, 3 recompensas e sem
     * progressionEvent (CtApplyChosenDifficulty) e o unico caminho
     * com percentagem mostrada na UI (canSpawnGrindBoss). Freelance
     * (3), distress (6), antiga/fora de banda, explore e restantes
     * tipos nunca chamam addGindBoss: sem informante garantido nem
     * sorteio escondido. Tutorial/chefe/evento ja retornaram acima;
     * bossId ja gravado no save mantem-se (atribuicao anterior). */
    const uint32_t proto_type = *(uint32_t*)(mission + kInfMissionType);
    /* v38.92: contrato marcado CE sem informante (exclusao declarada,
     * interacao CE+informante nao provada); resto normal. */
    if (const int ce_ev = CeMissionEvent(mission)) {
        glog("informants: v38.94 contrato CE0%d sem informante (exclusao declarada), dificuldade/pecas normais", ce_ev);
        return;
    }
    if (proto_type != 1 || ct_target < 0) {
        glog("informants: v38.88 sem informante fora de contrato normal type %u target %d (so contrato normal da informante)",
             proto_type, ct_target);
        return;
    }
    if (!InformantsWaiting()) {
        glog("informants: v38.88 contrato normal sem informante a espera, nenhum atribuido");
        return;
    }
    {
        const int percent = CtInformantPercent(g_ct_prog, ct_target, g_ct_chosen);
        const int roll = std::uniform_int_distribution<int>(0, 99)(g_ct_roll_rng);
        glog("contracts: informant chance %d%% roll %d (local roll NAO-original, era servidor)",
             percent, roll);
        if (percent < 0 || (percent < 100 && roll >= percent)) {
            glog("contracts: informant does not appear in this contract");
            return;
        }
    }
    uintptr_t waiting = InfWaitingInformant(service, player);
    const char* how = " (of a boss that waits for it)";
    if (!waiting && (waiting = InfFirstWaitingInformant(player))) how = " (of the next boss that waits, not unlocked by a reward)";
    using AddGrindBossFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    ((AddGrindBossFn)g_inf_add_grind_boss)(service, player, mission);
    std::string boss = InfBossId(mission);
    bool for_waiting = false;
    if (waiting && !boss.empty() && g_inf_string_assign) {  // addGindBoss set the fields; only the id changes
        using StringAssignFn = void (*)(uintptr_t, uintptr_t);
        ((StringAssignFn)g_inf_string_assign)(*(uintptr_t*)(mission + kInfMissionBossId), waiting);
        boss = InfBossId(mission);
        for_waiting = true;
    }
    const char* name = nullptr;
    if (!boss.empty()) LookupInformant(((InfHashFn)g_inf_hash)(*(std::string**)(mission + kInfMissionBossId)), &name);
    if (boss.empty())
        glog("informants: no informant left for this mission");
    else
        glog("informants: mission gets informant %s (%s)%s", boss.c_str(), name ? name : "?", for_waiting ? how : "");
}

/* A boss waits for informants not killed yet (contracts.cpp then picks grind contracts, which spawn them). */
bool InformantsWaiting() { return !g_inf_waiting_order.empty(); }

/* v24: every boss waits for all its informants, Vh'arusTengs included.
 * Until v23 he was exempt as the "Boss System" tutorial boss (1 of 2
 * informants unlocked him); Joelmir put him under the same information
 * rule as every other Helper. Grandfather clauses in the gate and the
 * ladder keep saves that already killed him unaffected. */
bool InformantsRequired(uint32_t /*boss_uid*/) { return true; }

/* After MissionService::createExplore (contracts.cpp): boss missions wait for their informants. */
void InformantsGateBosses(uintptr_t service, uintptr_t missions, uintptr_t player)
{
    if (!g_inf_hash || !g_inf_boss_data || !missions || !player) return;
    const uintptr_t dm = service - kInfBrokerMissionService - kInfDmBroker;
    const std::unordered_set<uint32_t> killed = InfKilledBosses(player);
    g_inf_waiting_informants.clear();
    g_inf_waiting_order.clear();
    const uintptr_t embedded = *(uintptr_t*)(missions + kInfCollectionEmbedded);
    if (!embedded) return;
    static bool listed = false;  // once per game start: the player's missions, for map / tutorial reports
    if (!listed) {
        listed = true;
        const uintptr_t items = *(uintptr_t*)(embedded + kInfEmbeddedMissions), count = *(uintptr_t*)(embedded + kInfEmbeddedMissions + 4);
        std::string line;
        for (uintptr_t i = 0; items && i < count && i < 256; i++) {
            const uintptr_t m = *(uintptr_t*)(items + 4 * i);
            if (!m) continue;
            const uintptr_t loc = *(uintptr_t*)(m + kInfMissionLocation);
            const uintptr_t loc_id = loc ? *(uintptr_t*)(loc + kInfLocationId) : 0;
            char t[96];
            snprintf(t, sizeof(t), " %u/%u@%u", *(uint32_t*)(m + kInfMissionType), *(uint32_t*)(m + kInfMissionState),
                     loc_id ? ((InfHashFn)g_inf_hash)((const std::string*)loc_id) : 0);
            line += t;
            const uint32_t has = *(uint32_t*)(m + kInfMissionHasBits);
            if (has & kInfMissionHasBossId) {
                const char* name = nullptr;
                const uint32_t uid = ((InfHashFn)g_inf_hash)(*(std::string**)(m + kInfMissionBossId));
                LookupInformant(uid, &name);
                line += std::string(" boss=") + (name ? name : std::to_string(uid));
            }
            if (has & kInfMissionHasProgressionEvent) line += " story=\"" + ReadStdString(*(uintptr_t*)(m + kInfMissionEvent)) + "\"";
        }
        const uintptr_t locs = *(uintptr_t*)(player + kInfPlayerLocations), nl = *(uintptr_t*)(player + kInfPlayerLocations + 4);
        std::string unlocked;
        for (uintptr_t i = 0; locs && i < nl && i < 128; i++) {
            const uintptr_t s = *(uintptr_t*)(locs + 4 * i);
            char t[16];
            snprintf(t, sizeof(t), " %u", s ? ((InfHashFn)g_inf_hash)((const std::string*)s) : 0);
            unlocked += t;
        }
        glog("informants: missions (type/state@location):%s", line.c_str());
        glog("informants: unlocked locations:%s", unlocked.c_str());
        const uintptr_t ev = *(uintptr_t*)(player + kInfPlayerEventIds), en = *(uintptr_t*)(player + kInfPlayerEventIds + 4);
        std::string events;
        for (uintptr_t i = 0; ev && i < en && i < 4096; i++) {
            const std::string e = ReadStdString(*(uintptr_t*)(ev + 4 * i));
            if (e.compare(0, 2, "PL") == 0 || e.find("Killed") != std::string::npos) events += " \"" + e + "\"";
        }
        glog("informants: story / kill events (%u events in all):%s", (unsigned)en, events.c_str());
    }
    const uintptr_t items = *(uintptr_t*)(embedded + kInfEmbeddedMissions), count = *(uintptr_t*)(embedded + kInfEmbeddedMissions + 4);
    using GetBossDataFn = uintptr_t (*)(uintptr_t, uint32_t);
    for (uintptr_t i = 0; items && i < count && i < 4096; i++) {
        const uintptr_t m = *(uintptr_t*)(items + 4 * i);
        if (!m || *(uint32_t*)(m + kInfMissionType) != kInfMissionTypeBoss) continue;
        if (!(*(uint32_t*)(m + kInfMissionHasBits) & kInfMissionHasBossId)) continue;
        const uint32_t state = *(uint32_t*)(m + kInfMissionState);
        const std::string instance = ReadStdString(*(uintptr_t*)(m + kInfMissionInstanceId));
        const bool held = g_inf_held.count(instance) != 0;
        /* v38.61: an Expired boss mission is evaluated even when this
         * process did not hide it. The gate hides by writing Expired
         * into the save, but g_inf_held is memory-only, so after a
         * relaunch a held mission was orphaned: skipped here forever,
         * never restored when its informants died, locked at 2/2 with
         * no log line (Ulrus investigation, latent defect). Expired
         * boss missions already count as playable in the ladder, so
         * restoring one whose informants are all dead matches the
         * design; one still waiting re-enters the waiting list. */
        if (state != kInfMissionStateAvailable && state != kInfMissionStateExpired) continue;
        const uint32_t uid = ((InfHashFn)g_inf_hash)(*(std::string**)(m + kInfMissionBossId));
        if (uid == kTengsBossUid && killed.count(uid)) {
            // v24 grandfather: a save that already killed Tengs (or passed
            // PL01) never re-locks and his remaining informant is not hunted.
            if (held || state == kInfMissionStateExpired) {
                *(uint32_t*)(m + kInfMissionState) = kInfMissionStateAvailable;
                g_inf_held.erase(instance);
            }
            static bool grandfather_logged = false;
            if (!grandfather_logged) {
                grandfather_logged = true;
                glog("informants: Vh'arusTengs already killed in this save, informant gate grandfathered (no re-lock)");
            }
            continue;
        }
        if (!InformantsRequired(uid)) continue;
        const uintptr_t boss = ((GetBossDataFn)g_inf_boss_data)(dm, uid);
        if (!boss) continue;
        const uintptr_t begin = *(uintptr_t*)(boss + kInfBossDataInformants), end = *(uintptr_t*)(boss + kInfBossDataInformants + 4);
        uint32_t total = 0, dead = 0;
        std::vector<uint32_t> alive;
        for (uintptr_t p = begin; p && p < end && total < 64; p += 4, total++) {
            const uintptr_t inf = *(uintptr_t*)(p);
            if (!inf) continue;
            if (killed.count(*(uint32_t*)(inf + kInfBossDataUid)))
                dead++;
            else
                alive.push_back(*(uint32_t*)(inf + kInfBossDataUid));
        }
        if (uid == kTengsBossUid) {
            static int tengs_gate_logged = -1;
            const int gate_state = static_cast<int>(dead * 16 + total);
            if (gate_state != tengs_gate_logged) {
                tengs_gate_logged = gate_state;
                glog("informants: Vh'arusTengs gate %u/%u informants killed, mission %s", dead, total,
                     dead < total ? "held off the map (locked)" : "on the map (unlocked)");
            }
        }
        if (dead < total) {
            g_inf_waiting_informants.insert(alive.begin(), alive.end());
            g_inf_waiting_order.insert(g_inf_waiting_order.end(), alive.begin(), alive.end());
        }
        if (dead < total && state == kInfMissionStateAvailable) {
            *(uint32_t*)(m + kInfMissionState) = kInfMissionStateExpired;
            g_inf_held.insert(instance);
            if (g_inf_logged_held.insert(uid).second)
                glog("informants: boss %u waits for its informants (%u of %u killed), its mission is not on the map yet",
                     uid, dead, total);
        } else if (dead < total && state == kInfMissionStateExpired && !held) {
            /* v38.61: held by a previous process; adopt it so the
             * waiting informants are hunted and the restore below
             * fires when they die. */
            g_inf_held.insert(instance);
            if (g_inf_logged_held.insert(uid).second)
                glog("informants: v38.61 boss %u mission was held expired from a previous session (%u of %u informants killed), adopted",
                     uid, dead, total);
        } else if (dead == total && (held || state == kInfMissionStateExpired)) {
            *(uint32_t*)(m + kInfMissionState) = kInfMissionStateAvailable;
            g_inf_held.erase(instance);
            glog("informants: all %u informants of boss %u killed, its mission is on the map%s", total, uid,
                 held ? "" : " (v38.61 restored orphan expired mission)");
        }
    }
}

/* v34-opengl-dialogo: grandfather of the TUTO_011 step itself.
 * Same signal as the v24 informant-gate grandfather above: Tengs is
 * in this save's killed-bosses set. A save that already killed Tengs
 * lives after the point where the original guided flow completed
 * TUTO_011, so block_c finishes the step natively instead of
 * restarting it (and its hub dialogues) on every hangar entry.
 * Saves before that point (new, pre-Tengs, 1/2 hunting informants,
 * 2/2 with Tengs alive) never satisfy this and are untouched. */
bool TengsKilledInSave(uintptr_t dm)
{
    if (!dm || !g_inf_hash) return false;
    const uintptr_t player = *(uintptr_t*)(dm + kInfDmPlayer);
    return player && InfKilledBosses(player).count(kTengsBossUid) != 0;
}

static uintptr_t g_tut_delete_tutorials = 0;
static uintptr_t g_tut_set_missions = 0;

/* All native pieces the grandfather needs, resolved. Fail-closed:
 * block_c only grandfathers when this is true, otherwise the step
 * starts normally (dialogue repeats, nothing breaks). */
bool TutorialGrandfatherReady()
{
    return g_tut_delete_tutorials && g_tut_set_missions && F_ev.write_file;
}

/* Delete the leftover type-4 tutorial mission(s) the repeated starts
 * created, persist the missions collection and refresh it, exactly
 * the pieces ServiceBroker::startTutorial uses (deleteTutorials on
 * the broker's MissionService, writeFile with the broker's missions
 * path string at +0xd4, PlayerDataManager::setMissions). The native
 * finishTutorial alone does not delete the tutorial mission. */
bool TutorialGrandfatherDeleteMissions(uintptr_t dm)
{
    if (!dm || !TutorialGrandfatherReady()) return false;
    const uintptr_t broker = dm + kInfDmBroker;
    const uintptr_t missions = *(uintptr_t*)(dm + kEvDmMissions);
    if (!missions) return false;
    using DeleteTutorialsFn = void (*)(uintptr_t, uintptr_t);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string*, uintptr_t);
    using SetCollectionFn = void (*)(uintptr_t, uintptr_t);
    ((DeleteTutorialsFn)g_tut_delete_tutorials)(broker + kInfBrokerMissionService, missions);
    const uintptr_t fs = *(uintptr_t*)(broker);
    const bool saved = (((WriteFileFn)F_ev.write_file)(
                            fs, (const std::string*)(broker + 0xd4), missions) & 0xff) != 0;
    ((SetCollectionFn)g_tut_set_missions)(dm, missions);
    glog("tutorial: grandfather deleted leftover tutorial mission(s), missions save %s",
         saved ? "ok" : "FAILED");
    return saved;
}

void InstallInformants()
{
    const uintptr_t fn = resolve_sym2("_ZN11progression14MissionService5startERN7network5model7MissionE") & ~1u;
    g_inf_add_grind_boss = resolve_sym2("_ZN11progression14MissionService11addGindBossERKN7network5model6PlayerERNS2_7MissionE");
    g_inf_hash = resolve_sym2("_Z4HashRKNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE");
    g_inf_boss_data = resolve_sym2("_ZNK17PlayerDataManager11getBossDataEj");
    g_inf_progression_rewards = resolve_sym2("_ZNK14StaticGameData18progressionRewardsEv");
    g_inf_message_for_ref = resolve_sym2("_ZN5proto13messageForRefEPNS_10CollectionERKNS_9ObjectRefE");
    g_inf_required_events = resolve_sym2(
        "_ZN11progression11ServiceBase23playerHasRequiredEventsERKN7network5model6PlayerERKN5proto17ProgressionRewardE");
    g_inf_string_assign = resolve_sym2("_ZNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEaSERKS5_");
    g_tut_delete_tutorials = resolve_sym2("_ZN11progression14MissionService15deleteTutorialsERN7network5model10CollectionE");
    g_tut_set_missions = resolve_sym2("_ZN17PlayerDataManager11setMissionsERKN7network5model10CollectionE");
    // ldr r0,[r1,#8]; orr r0,r0,#0x100000; str r0,[r1,#8]; movs r0,#2; str r0,[r1,#0x7c]; bx lr
    static const uint16_t kOriginal[] = {0x6888, 0xf440, 0x1080, 0x6088, 0x2002, 0x67c8, 0x4770};
    const int chk = fn ? check_hook(fn, kOriginal, 7, (uintptr_t)&InfStartHook) : 0;
    if (!fn || (fn & 3) || !g_inf_add_grind_boss || chk != 1) {
        glog("informants: MissionService::start not found or unexpected code, not installed");
        return;
    }
    install_hook_stub(fn, (uintptr_t)&InfStartHook, "informants::MissionService::start");
    glog("informants: v38.88 so contrato normal reconhecido da informante apos sorteio (freelance/distress/outros sem informante)");
}

}  // namespace block_b

using block_b::InstallInformants;
using block_b::InformantsWaiting;
using block_b::InformantsRequired;
using block_b::InformantsGateBosses;
using block_b::TengsKilledInSave;
using block_b::TutorialGrandfatherReady;
using block_b::TutorialGrandfatherDeleteMissions;

namespace block_b {

/* ================================================================== */
/* Boss ladder (boss_ladder.cpp)                                       */
/* ================================================================== */

static constexpr uintptr_t kLadPdmMissions = 0x94;
static constexpr uintptr_t kLadCollectionEmbedded = 0x10;
static constexpr uintptr_t kLadEmbeddedMissions = 0x80;
static constexpr uintptr_t kLadMissionState = 0x7c;
static constexpr uintptr_t kLadMissionType = 0x84;
static constexpr uintptr_t kLadStateAvailable = 1, kLadStateStarted = 2;
static constexpr uintptr_t kLadTypeBoss = 2;
static constexpr uintptr_t kLadBossUid = 0x0c;
static constexpr uintptr_t kLadBossInformants = 0x20;
static constexpr uintptr_t kLadProxyMission = 1;
static constexpr uintptr_t kLadMediatorSetup = 0xac;
static constexpr uintptr_t kLadSetupRoot = 0x0c, kLadSetupDifficulty = 0x14;
static constexpr uintptr_t kLadMediatorView = 0x38;
static constexpr uintptr_t kLadViewLadder = 0x114;

static uintptr_t g_lad_available_tramp = 0;  // trampoline: PlayerDataManager::getAvailableBossMissionData
static uintptr_t g_lad_get_proxy = 0, g_lad_mission_for_boss = 0, g_lad_mission_state = 0, g_lad_killed_informants = 0;
static uintptr_t g_lad_release_shared = 0;
static std::unordered_map<uint32_t, uint32_t> g_lad_logged;
static uintptr_t g_lad_is_dead = 0, g_lad_remove_lock = 0;
static std::unordered_set<uint32_t> g_lad_open_bosses;
static uintptr_t g_lad_pending_mediator = 0;

/* PlayerDataManager::getAvailableBossMissionData(unsigned int bossUid) const
 * -> std::shared_ptr<MissionData> (sret: result pointer in r0; returned,
 * as the bridge does with c.ret(result)). */
static uintptr_t LadAvailableHook(uintptr_t result, uintptr_t pdm, uint32_t boss)
{
    std::vector<uintptr_t> changed;
    const uintptr_t collection = *(uintptr_t*)(pdm + kLadPdmMissions);
    const uintptr_t embedded = collection ? *(uintptr_t*)(collection + kLadCollectionEmbedded) : 0;
    if (embedded) {
        const uintptr_t items = *(uintptr_t*)(embedded + kLadEmbeddedMissions);
        const uintptr_t count = *(uintptr_t*)(embedded + kLadEmbeddedMissions + 4);
        for (uintptr_t i = 0; items && i < count; i++) {
            const uintptr_t m = *(uintptr_t*)(items + 4 * i);
            if (m && *(uint32_t*)(m + kLadMissionType) == kLadTypeBoss && *(uint32_t*)(m + kLadMissionState) == kLadStateStarted) {
                *(uint32_t*)(m + kLadMissionState) = kLadStateAvailable;
                changed.push_back(m);
            }
        }
    }
    using AvailFn = void (*)(uintptr_t, uintptr_t, uint32_t);
    ((AvailFn)g_lad_available_tramp)(result, pdm, boss);
    for (uintptr_t m : changed) *(uint32_t*)(m + kLadMissionState) = kLadStateStarted;
    return result;
}

/* MissionData state of the boss mission (0 available, 1 started, 2 finished, 3 expired, 4 preview), -1 none. */
static int32_t LadBossMissionState(uintptr_t mediator, uintptr_t boss)
{
    using GetProxyFn = uintptr_t (*)(uintptr_t, uint32_t);
    using MissionForBossFn = void (*)(uint32_t*, uintptr_t, uintptr_t);
    using MissionStateFn = int32_t (*)(uintptr_t);
    using ReleaseSharedFn = void (*)(uintptr_t);
    const uintptr_t proxy = ((GetProxyFn)g_lad_get_proxy)(mediator, kLadProxyMission);
    int32_t state = -1;
    if (proxy) {
        uint32_t sp[2] = {0, 0};  // std::shared_ptr<MissionData> result
        ((MissionForBossFn)g_lad_mission_for_boss)(sp, proxy, boss);
        const uintptr_t mission = sp[0], control = sp[1];
        if (mission) state = ((MissionStateFn)g_lad_mission_state)(mission);
        if (control && g_lad_release_shared) ((ReleaseSharedFn)g_lad_release_shared)(control);
    }
    return state;
}

static bool LadIsPlayable(int32_t state) { return state == 0 || state == 1 || state == 3; }

static const char* LadStateName(int32_t state)
{
    return state == 0 ? "available" : state == 1 ? "started" : state == 2 ? "finished" : state == 3 ? "expired"
         : state < 0  ? "none" : "preview";
}

static void LadLogDecision(uintptr_t boss, int32_t state, bool unlocked, const char* where)
{
    using KilledInformantsFn = uint32_t (*)(uintptr_t, uint32_t);
    const uint32_t uid = *(uint32_t*)(boss + kLadBossUid);
    const uint32_t informants = (*(uintptr_t*)(boss + kLadBossInformants + 4) - *(uintptr_t*)(boss + kLadBossInformants)) / 4;
    const uint32_t killed = g_lad_killed_informants ? ((KilledInformantsFn)g_lad_killed_informants)(boss, 0) : 0;
    const uint32_t key = (unlocked ? 1u : 0u) | (static_cast<uint32_t>(state + 1) << 1) | (killed << 8);
    auto it = g_lad_logged.find(uid);
    if (it != g_lad_logged.end() && it->second == key) return;
    g_lad_logged[uid] = key;
    glog("boss ladder: boss %u %s %s (boss mission: %s, informants killed %u of %u)", uid,
         unlocked ? "unlocked" : "locked", where, LadStateName(state), killed, informants);
}

static bool LadInformantsDone(uintptr_t boss, uint32_t difficulty)
{
    // v24 grandfather: Tengs already dead in this save never re-locks.
    if (*(uint32_t*)(boss + kLadBossUid) == kTengsBossUid && g_lad_is_dead) {
        using IsDeadFn = uint32_t (*)(uintptr_t, uint32_t);
        if (((IsDeadFn)g_lad_is_dead)(boss, difficulty) != 0) return true;
    }
    if (!InformantsRequired(*(uint32_t*)(boss + kLadBossUid))) return true;
    const uintptr_t informants = (*(uintptr_t*)(boss + kLadBossInformants + 4) - *(uintptr_t*)(boss + kLadBossInformants)) / 4;
    if (!informants || !g_lad_killed_informants) return true;
    using KilledInformantsFn = uint32_t (*)(uintptr_t, uint32_t);
    return ((KilledInformantsFn)g_lad_killed_informants)(boss, difficulty) >= informants;
}

static uint32_t LadMediatorDifficulty(uintptr_t mediator)
{
    const uintptr_t setup = *(uintptr_t*)(mediator + kLadMediatorSetup);
    return setup ? *(uint32_t*)(setup + kLadSetupDifficulty) : 0;
}

/* bool GUI::BossLadderMediator::isBossUnlocked(const BossData&) */
static uint32_t LadIsBossUnlockedHook(uintptr_t mediator, uintptr_t boss)
{
    const int32_t state = LadBossMissionState(mediator, boss);
    const bool unlocked = LadIsPlayable(state) && LadInformantsDone(boss, LadMediatorDifficulty(mediator));
    LadLogDecision(boss, state, unlocked, "(difficulty view)");
    return unlocked ? 1 : 0;
}

static void LadCollectOpen(uintptr_t mediator, uintptr_t boss, uint32_t difficulty, int depth,
                           std::unordered_set<uintptr_t>& seen)
{
    using IsDeadFn = uint32_t (*)(uintptr_t, uint32_t);
    if (!boss || depth > 8 || !seen.insert(boss).second) return;
    const bool dead = g_lad_is_dead && ((IsDeadFn)g_lad_is_dead)(boss, difficulty) != 0;
    if (!dead) {
        const int32_t state = LadBossMissionState(mediator, boss);
        const bool open = LadIsPlayable(state) && LadInformantsDone(boss, difficulty);
        if (open) g_lad_open_bosses.insert(*(uint32_t*)(boss + kLadBossUid));
        LadLogDecision(boss, state, open, "on the map");
    }
    const uintptr_t begin = *(uintptr_t*)(boss + kLadBossInformants), end = *(uintptr_t*)(boss + kLadBossInformants + 4);
    for (uintptr_t p = begin; p && p < end && p - begin < 64 * 4; p += 4)
        LadCollectOpen(mediator, *(uintptr_t*)(p), difficulty, depth + 1, seen);
}

/* Entry of GUI::BossLadderMediator::onScreenConstructed(): find the bosses that can be played. */
static void LadScreenConstructedProbe(uintptr_t mediator)
{
    g_lad_open_bosses.clear();
    g_lad_pending_mediator = 0;
    const uintptr_t setup = *(uintptr_t*)(mediator + kLadMediatorSetup);
    if (!setup) return;
    std::unordered_set<uintptr_t> seen;
    LadCollectOpen(mediator, *(uintptr_t*)(setup + kLadSetupRoot), *(uint32_t*)(setup + kLadSetupDifficulty), 0, seen);
    if (!g_lad_open_bosses.empty()) g_lad_pending_mediator = mediator;
}

/* Entry of GUI::BossLadder::prepareBossButtonForStoryMode(unsigned int uid, bool): returns 1 to skip it. */
static uint32_t LadStoryLockFilter(uintptr_t /*self*/, uint32_t uid)
{
    return g_lad_open_bosses.count(uid) ? 1 : 0;
}

/* Entry of GUI::BossLadderMediator::update(float): once per built screen, remove the locks. */
static void LadUpdateProbe(uintptr_t mediator, float /*dt*/)
{
    if (!g_lad_pending_mediator || mediator != g_lad_pending_mediator) return;
    g_lad_pending_mediator = 0;
    const uintptr_t view = *(uintptr_t*)(mediator + kLadMediatorView);
    const uintptr_t ladder = view ? *(uintptr_t*)(view + kLadViewLadder) : 0;
    if (!ladder || !g_lad_remove_lock) return;
    using RemoveLockFn = void (*)(uintptr_t, uint32_t, uint32_t);
    for (uint32_t uid : g_lad_open_bosses) ((RemoveLockFn)g_lad_remove_lock)(ladder, uid, 0);
    glog("boss ladder: lock removed from %zu playable boss(es) on the map", g_lad_open_bosses.size());
}

void InstallBossLadder()
{
    g_lad_get_proxy = resolve_sym2("_ZN3GUI13ChildMediator9getIProxyENS_8PROXY_IDE");
    g_lad_mission_for_boss = resolve_sym2("_ZNK3GUI12MissionProxy17getMissionForBossERK8BossData");
    g_lad_mission_state = resolve_sym2("_ZNK11MissionData8getStateEv");
    g_lad_killed_informants = resolve_sym2("_ZNK8BossData27getNumberOfKilledInformantsE14BossDifficulty");
    g_lad_release_shared = resolve_sym2("_ZNSt6__ndk119__shared_weak_count16__release_sharedEv");

    // getAvailableBossMissionData: 4-byte aligned, position-independent first 8 bytes -> trampoline.
    const uintptr_t avail = resolve_sym2("_ZNK17PlayerDataManager27getAvailableBossMissionDataEj") & ~1u;
    // isBossUnlocked: 2 mod 4, replaced completely (10 bytes): ldr.w pc,[pc,#4]; nop; .word thunk
    const uintptr_t unlocked = resolve_sym2("_ZN3GUI18BossLadderMediator14isBossUnlockedERK8BossData") & ~1u;
    static const uint16_t kAvailHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb0ab};
    static const uint16_t kUnlockedHead[] = {0xb5d0, 0xaf02, 0x460c, 0x2101};
    const bool ok = avail && !(avail & 3) && check_hook(avail, kAvailHead, 4, 0) == 1 && unlocked &&
                    (unlocked & 3) == 2 && check_hook_10(unlocked, kUnlockedHead, 4, (uintptr_t)&LadIsBossUnlockedHook) == 1 &&
                    g_lad_get_proxy && g_lad_mission_for_boss && g_lad_mission_state;
    if (!ok) {
        glog("boss ladder: unexpected code, not installed");
        return;
    }
    g_lad_available_tramp = make_trampoline(avail, 8);
    if (!g_lad_available_tramp || !install_hook_stub(avail, (uintptr_t)&LadAvailableHook, "ladder::getAvailableBossMissionData")) {
        glog("boss ladder: unexpected code, not installed");
        return;
    }
    install_hook_stub_10(unlocked, (uintptr_t)&LadIsBossUnlockedHook, "ladder::isBossUnlocked");
    glog("boss ladder: started and expired boss missions count as unlocked");

    g_lad_is_dead = resolve_sym2("_ZNK8BossData6isDeadE14BossDifficulty");
    g_lad_remove_lock = resolve_sym2("_ZN3GUI10BossLadder10removeLockEjb");
    const uintptr_t constructed = resolve_sym2("_ZN3GUI18BossLadderMediator19onScreenConstructedEv") & ~1u;
    const uintptr_t story = resolve_sym2("_ZN3GUI10BossLadder29prepareBossButtonForStoryModeEjb") & ~1u;
    const uintptr_t update = resolve_sym2("_ZN3GUI18BossLadderMediator6updateEf") & ~1u;
    static const uint16_t kConstructedHead[] = {0xe92d, 0x43f0, 0xaf03, 0xb0d3};
    static const uint16_t kStoryHead[] = {0xb5b0, 0xaf02, 0xb096, 0x4615};
    static const uint16_t kUpdateHead[] = {0xb5b0, 0xaf02, 0x460c, 0x4605};
    // Check all three before patching any of them.
    if (!g_lad_is_dead || !g_lad_remove_lock || !constructed || (constructed & 3) || !story || (story & 3) || !update ||
        (update & 3) || check_hook(constructed, kConstructedHead, 4, 0) != 1 ||
        check_hook(story, kStoryHead, 4, 0) != 1 || check_hook(update, kUpdateHead, 4, 0) != 1) {
        glog("boss ladder: map lock code not as expected, map locks unchanged");
        return;
    }
    uintptr_t tr = make_prehook_trampoline(constructed, 8, (uintptr_t)&LadScreenConstructedProbe);
    if (tr) install_hook_stub(constructed, tr, "ladder::onScreenConstructed");
    tr = make_prehook_trampoline_skip(story, (uintptr_t)&LadStoryLockFilter, 1);
    if (tr) install_hook_stub(story, tr, "ladder::prepareBossButtonForStoryMode");
    tr = make_prehook_trampoline(update, 8, (uintptr_t)&LadUpdateProbe);
    if (tr) install_hook_stub(update, tr, "ladder::update");
    glog("boss ladder: playable bosses are drawn without a lock on the map");
}

}  // namespace block_b

using block_b::InstallBossLadder;

namespace block_b {

/* ================================================================== */
/* Boss death (boss_death.cpp)                                         */
/* ================================================================== */

static constexpr uintptr_t kBdOedProcessor = 0x04;
static constexpr uintptr_t kBdOedItem = 0x28;
static constexpr uintptr_t kBdOedCount = 0x2c;
static constexpr uintptr_t kBdOedHandles = 0x30;
static constexpr uintptr_t kBdSpawnBossEntity = 0x38;
static constexpr uintptr_t kBdWorldHandles = 0x90;

static uintptr_t g_bd_oed_process = 0, g_bd_oed_connect = 0, g_bd_oed_fire = 0, g_bd_oed_dtor = 0;
static uintptr_t g_bd_spawn_boss = 0, g_bd_killed_grind_boss = 0, g_bd_death_update = 0;
static uintptr_t g_bd_entity_world = 0, g_bd_get_handle = 0, g_bd_item_world = 0, g_bd_process_event_script = 0;
static uintptr_t g_bd_atom_director = 0, g_bd_director_logic = 0, g_bd_logic_cutscene = 0;
static uintptr_t g_bd_cutscene_executing = 0, g_bd_cutscene_queue_empty = 0;

static std::vector<uintptr_t> g_bd_items;       // live OnEntityDestructed objects
static std::vector<uintptr_t> g_bd_fired;       // items already run for the current informant (by the game or here)
static std::vector<uintptr_t> g_bd_spawn_items; // live OnEntityDestructed objects, seen by process() (§4b)
static std::vector<uint32_t> g_bd_boss_handles;
static uintptr_t g_bd_boss_world = 0;
static bool g_bd_death_pending = false;
static int g_bd_process_logs = 0;
/* v38.108 breadcrumbs crash-safe D'rak (crash v38.107 apos OED process
 * watches3): pares enter/exit nos hooks EXISTENTES (sem hook novo,
 * hooks123 fica), so argumentos escalares + sequencia propria, sem
 * deref novo nem chamada ao jogo para montar a linha. glog escreve
 * ja no fd, linha sobrevive ao crash. Teto 1000 linhas/sessao para
 * fire/connect comuns nao inundarem; sequencia continua a contar. */
static unsigned g_bd_crumb_seq = 0;
static unsigned g_bd_crumb_lines = 0;
static unsigned g_bd_crumb_suprimidos = 0;
static unsigned BdCrumbNext() { return __sync_fetch_and_add(&g_bd_crumb_seq, 1) + 1; }
/* v38.123 logs quentes (D'rak resolvido v38.111, guard provado):
 * breadcrumbs amostrados primeiras 60 linhas, depois 1/100,
 * suprimidos contados e resumidos no fecho da janela/cutscene.
 * Linhas essenciais boss death/guard/crash ficam fora deste teto.
 * Sincrono, nunca assincrono. */
static bool BdCrumbPassa() {
    const unsigned n = __sync_fetch_and_add(&g_bd_crumb_lines, 1) + 1;
    if (n <= 60 || n % 100 == 0) return true;
    __sync_fetch_and_add(&g_bd_crumb_suprimidos, 1);
    return false;
}
/* v38.109 hook processEventScriptItems (crash D'rak destruir
 * bombardeiros v38.108: breadcrumbs emparelhados, passo seguinte sem
 * hook). Enter/exit so escalares (self/msg/int/tamanho da string
 * by-value, sem deref do conteudo), sequencia partilhada com os
 * bd-crumb, teto proprio 2000 linhas. Guarda de reentrancia: BdFire
 * chama esta funcao diretamente (endereco ja patchado) e marca
 * g_bd_script_ours para a linha dizer origem=bd-fire, nao confundir
 * com chamada do jogo; depth conta aninhamento. */
static uintptr_t g_bd_process_event_script_orig = 0;
static unsigned g_bd_script_depth = 0;
static unsigned g_bd_script_ours = 0;
static unsigned g_bd_script_lines = 0;
static unsigned g_bd_script_suprimidos = 0;
/* v38.123: ScriptItems era 570/704 bd-crumb no log v38.121;
 * primeiras 24 linhas, depois 1/100, suprimidos contados. */
static bool BdScriptPassa() {
    const unsigned n = __sync_fetch_and_add(&g_bd_script_lines, 1) + 1;
    if (n <= 24 || n % 100 == 0) return true;
    __sync_fetch_and_add(&g_bd_script_suprimidos, 1);
    return false;
}
static void BdLogsResumo(const char* why) {
    glog("logs: v38.123 resumo %s bd-crumb total=%u suprimidos=%u script total=%u suprimidos=%u diag total=%u suprimidos=%u tetos60+1/100 script24+1/100 diag40+1/250 essenciais boss-death/guard/crash mantidas sincrono",
         why, g_bd_crumb_lines, g_bd_crumb_suprimidos,
         g_bd_script_lines, g_bd_script_suprimidos,
         g_diag_lines, g_diag_suprimidos);
}
/* v38.110: fecha a janela se este item a armou (fire/dtor). */
static void BdDiagFecha(uintptr_t item, const char* why, unsigned crumb)
{
    if (g_diag_window && g_diag_item == item) {
        g_diag_window = 0;
        __sync_synchronize();
        if (DiagPassa())
            glog("bd-crumb v38.123 #%u diag-janela FECHADA item=%08x why=%s ia_enter=%u ia_exit=%u",
                 crumb, (unsigned)item, why, g_diag_ia_enter, g_diag_ia_exit);
        BdLogsResumo("diag-janela-fechada");
    }
}

/* Wraps fn (Thumb, 4-byte aligned, first 8 bytes position independent and equal to prologue). */
static uintptr_t BdWrap(const char* symbol, const uint16_t* prologue, const char* name, uintptr_t hook)
{
    const uintptr_t fn = resolve_sym2(symbol) & ~1u;
    if (!fn || (fn & 3) || check_hook(fn, prologue, 4, hook) != 1) {
        glog("boss death: %s not wrapped (unexpected code)", name);
        return 0;
    }
    const uintptr_t tramp = make_trampoline(fn, 8);
    if (!tramp || !install_hook_stub(fn, hook, name)) return 0;
    return tramp;
}

static uint32_t BdHandleOf(uintptr_t entity)
{
    if (!entity || !g_bd_entity_world || !g_bd_get_handle) return 0;
    using EntityWorldFn = uintptr_t (*)(uintptr_t);
    using GetHandleFn = uint32_t (*)(uintptr_t, uintptr_t);
    return ((GetHandleFn)g_bd_get_handle)(((EntityWorldFn)g_bd_entity_world)(entity) + kBdWorldHandles, entity);
}

static bool BdWatches(uintptr_t item, uint32_t handle)
{
    if (!handle) return false;
    for (uintptr_t p = *(uintptr_t*)(item + kBdOedHandles), e = *(uintptr_t*)(item + kBdOedHandles + 4); p < e; p += 4)
        if (*(uint32_t*)(p) == handle) return true;
    return false;
}

static bool BdIsBoss(uint32_t handle)
{
    return handle && std::find(g_bd_boss_handles.begin(), g_bd_boss_handles.end(), handle) != g_bd_boss_handles.end();
}

static uint32_t BdWatchedBoss(uintptr_t item)
{
    for (uint32_t h : g_bd_boss_handles)
        if (BdWatches(item, h)) return h;
    return 0;
}

static unsigned BdWatchedCount(uintptr_t item)
{
    return (*(uintptr_t*)(item + kBdOedHandles + 4) - *(uintptr_t*)(item + kBdOedHandles)) / 4;
}

static uintptr_t BdEntityOf(uintptr_t item, uint32_t handle)
{
    if (!g_bd_item_world || !handle) return 0;
    using ItemWorldFn = uintptr_t (*)(uintptr_t);
    const uintptr_t world = ((ItemWorldFn)g_bd_item_world)(item);
    if (!world) return 0;
    const uintptr_t begin = *(uintptr_t*)(world + kBdWorldHandles), end = *(uintptr_t*)(world + kBdWorldHandles + 4);
    const uint32_t index = handle & 0x3ffff;
    if (index >= (end - begin) / 8) return 0;
    if (*(uint32_t*)(begin + index * 8 + 4) != (handle >> 18)) return 0;
    return *(uintptr_t*)(begin + index * 8);
}

static void BdFire(uintptr_t item, uint32_t boss)
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u BdFire enter item=%08x boss=%08x", crumb, (unsigned)item, boss);
    const uintptr_t entity = BdEntityOf(item, boss);
    if (entity) {
        glog("boss death: running the mission script that waits for the informant");
        using OedFireFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
        ((OedFireFn)g_bd_oed_fire)(item, entity, 0);
        if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u BdFire exit entity=%08x", crumb, (unsigned)entity);
        return;
    }
    // The informant is already gone: run the event scripts directly (the game would also create a
    // marker at the destruction position, which these scripts do not use).
    glog("boss death: running the mission script that waits for the informant (informant already removed)");
    using ProcessEventScriptFn = void (*)(uintptr_t, uintptr_t, int, std::string);
    const std::string name("eventScript");  // the field name the game passes
    __sync_fetch_and_add(&g_bd_script_ours, 1);  // v38.109: origem=bd-fire no hook
    ((ProcessEventScriptFn)g_bd_process_event_script)(*(uintptr_t*)(item + kBdOedProcessor),
                                                      *(uintptr_t*)(item + kBdOedItem), 0, name);
    __sync_fetch_and_sub(&g_bd_script_ours, 1);
    *(uint32_t*)(item + kBdOedCount) = *(uint32_t*)(item + kBdOedCount) - 1;  // as the game does
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u BdFire exit sem-entity", crumb);
}

static void BdDeathCutsceneFinished()
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u cutscene-finished enter items=%zu", crumb, g_bd_items.size());
    unsigned waiting = 0, fired = 0;
    for (uintptr_t item : std::vector<uintptr_t>(g_bd_items)) {
        if (std::find(g_bd_items.begin(), g_bd_items.end(), item) == g_bd_items.end()) continue;  // gone meanwhile
        const uint32_t boss = BdWatchedBoss(item);
        if (!boss) continue;
        waiting++;
        if (*(uint32_t*)(item + kBdOedCount) == 0) continue;  // no runs left
        if (std::find(g_bd_fired.begin(), g_bd_fired.end(), item) != g_bd_fired.end()) continue;  // already ran
        if (!*(uintptr_t*)(item + kBdOedItem) || !g_bd_oed_fire || !g_bd_process_event_script) continue;
        g_bd_fired.push_back(item);
        BdFire(item, boss);
        fired++;
    }
    glog("boss death: death cutscene finished, %u mission script(s) watch the informant, %u had not run",
         waiting, fired);
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u cutscene-finished exit waiting=%u fired=%u", crumb, waiting, fired);
    BdLogsResumo("cutscene-finished");
}

/* void Mission::OnEntityDestructed::process(const proto::ScriptItem&) */
static void BdOedProcessHook(uintptr_t item, uintptr_t script_item)
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-process enter item=%08x script=%08x", crumb, (unsigned)item, (unsigned)script_item);
    using OedProcessFn = void (*)(uintptr_t, uintptr_t);
    ((OedProcessFn)g_bd_oed_process)(item, script_item);
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-process exit item=%08x", crumb, (unsigned)item);
    if (std::find(g_bd_spawn_items.begin(), g_bd_spawn_items.end(), item) == g_bd_spawn_items.end())
        g_bd_spawn_items.push_back(item);
    /* v38.110: vigia>=3 arma a janela diagnostico spawn/IA (crash
     * v38.109 logo depois de armar vigia de 3). Contadores IA zeram
     * a cada armar; desarma no fire/dtor deste item. */
    {
        const unsigned watches = BdWatchedCount(item);
        if (watches >= 3) {
            g_diag_item = item;
            g_diag_ia_enter = 0;
            g_diag_ia_exit = 0;
            __sync_synchronize();
            g_diag_window = 1;
            if (DiagPassa())
                glog("bd-crumb v38.123 #%u diag-janela ABERTA item=%08x watches=%u spawn/IA amostrado diag40+1/250",
                     crumb, (unsigned)item, watches);
        }
    }
    if (g_bd_process_logs < 12) {
        g_bd_process_logs++;
        glog("boss death: OnEntityDestructed %08x started, watches %u entities%s", (unsigned)item, BdWatchedCount(item),
             BdWatchedBoss(item) ? " (the informant)" : "");
    }
}

/* void Mission::OnEntityDestructed::connectToEntity(const GenHandle&) */
static void BdOedConnectHook(uintptr_t item, const uint32_t* handle_ptr)
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-connect enter item=%08x handle_ptr=%08x", crumb, (unsigned)item, (unsigned)(uintptr_t)handle_ptr);
    const uint32_t handle = *handle_ptr;
    using OedConnectFn = void (*)(uintptr_t, const uint32_t*);
    ((OedConnectFn)g_bd_oed_connect)(item, handle_ptr);
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-connect exit item=%08x handle=%08x", crumb, (unsigned)item, handle);
    if (std::find(g_bd_items.begin(), g_bd_items.end(), item) == g_bd_items.end()) g_bd_items.push_back(item);
    if (BdIsBoss(handle)) glog("boss death: OnEntityDestructed %08x watches the informant", (unsigned)item);
}

/* void Mission::OnEntityDestructed::onEntityDestructed(ae::ecs::Entity&, ae::ecs::Entity* killer) */
static void BdOedFireHook(uintptr_t item, uintptr_t entity, uintptr_t killer)
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-fire enter item=%08x entity=%08x killer=%08x", crumb, (unsigned)item, (unsigned)entity, (unsigned)killer);
    const uint32_t killed = BdHandleOf(entity);
    if (BdIsBoss(killed) && BdWatches(item, killed)) {
        const bool done = std::find(g_bd_fired.begin(), g_bd_fired.end(), item) != g_bd_fired.end();
        glog("boss death: the game reports the informant destroyed%s", done ? " (already handled)" : "");
        if (done) { if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-fire exit ja-tratado", crumb); return; }  // unlimited: nao repetir
        g_bd_fired.push_back(item);
    }
    using OedFireFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    ((OedFireFn)g_bd_oed_fire)(item, entity, killer);
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-fire exit item=%08x killed=%08x", crumb, (unsigned)item, killed);
    BdDiagFecha(item, "OED-fire", crumb); /* v38.110 */
}

/* Mission::OnEntityDestructed::~OnEntityDestructed() */
static uintptr_t BdOedDtorHook(uintptr_t item)
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-dtor enter item=%08x", crumb, (unsigned)item);
    g_bd_items.erase(std::remove(g_bd_items.begin(), g_bd_items.end(), item), g_bd_items.end());
    g_bd_fired.erase(std::remove(g_bd_fired.begin(), g_bd_fired.end(), item), g_bd_fired.end());
    g_bd_spawn_items.erase(std::remove(g_bd_spawn_items.begin(), g_bd_spawn_items.end(), item), g_bd_spawn_items.end());
    using OedDtorFn = uintptr_t (*)(uintptr_t);
    BdDiagFecha(item, "OED-dtor", crumb); /* v38.110: antes do dtor libertar */
    const uintptr_t r = ((OedDtorFn)g_bd_oed_dtor)(item);
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u OED-dtor exit item=%08x", crumb, (unsigned)item);
    return r;
}

/* void Mission::MissionSpawnBoss::process(const proto::ScriptItem&) */
static void BdSpawnBossHook(uintptr_t self, uintptr_t script_item)
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u SpawnBoss enter self=%08x script=%08x", crumb, (unsigned)self, (unsigned)script_item);
    using SpawnBossFn = void (*)(uintptr_t, uintptr_t);
    *(uint32_t*)(self + kBdSpawnBossEntity) = 0;
    ((SpawnBossFn)g_bd_spawn_boss)(self, script_item);
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u SpawnBoss exit-original self=%08x", crumb, (unsigned)self);
    const uintptr_t entity = *(uintptr_t*)(self + kBdSpawnBossEntity);
    if (!entity) {
        glog("boss death: mission script spawned no boss");
        if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u SpawnBoss exit sem-boss", crumb);
        return;
    }
    const uint32_t handle = BdHandleOf(entity);
    const uintptr_t world = g_bd_entity_world ? ((uintptr_t (*)(uintptr_t))g_bd_entity_world)(entity) : 0;
    if (world != g_bd_boss_world) {
        g_bd_boss_world = world;
        g_bd_boss_handles.clear();
        g_bd_fired.clear();
    }
    if (g_bd_boss_handles.size() >= 8) g_bd_boss_handles.erase(g_bd_boss_handles.begin());
    if (!BdIsBoss(handle)) g_bd_boss_handles.push_back(handle);
    glog("boss death: mission script spawned the boss (entity %08x, %zu boss(es) in this mission)", handle,
         g_bd_boss_handles.size());
    PortalSomQueueScript("spawn-boss"); /* v38.128 portais-som */
    // REPORT §4b (conservative form; see the file header): connectToEntity's
    // only caller runs once at item start, before the spawn, so an item
    // whose container is still empty then never gets connected. Reconnect
    // the live items that watch nothing yet and whose ScriptItem carries
    // the has-bit process() itself tests before connecting (byte 9,
    // bit 1), through the original connectToEntity. Items already
    // watching something are left alone.
    if (g_bd_oed_connect && handle) {
        using OedConnectFn = void (*)(uintptr_t, const uint32_t*);
        for (uintptr_t item : std::vector<uintptr_t>(g_bd_spawn_items)) {
            if (BdWatches(item, handle) || BdWatchedCount(item) != 0) continue;
            const uintptr_t si = *(uintptr_t*)(item + kBdOedItem);
            if (!si || !(*(volatile uint8_t*)(si + 9) & 2)) continue;
            ((OedConnectFn)g_bd_oed_connect)(item, &handle);
            if (std::find(g_bd_items.begin(), g_bd_items.end(), item) == g_bd_items.end()) g_bd_items.push_back(item);
            glog("boss death: reconnected OnEntityDestructed %08x to the spawned boss (spawn reconnect)", (unsigned)item);
        }
    }
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u SpawnBoss exit handle=%08x", crumb, handle);
}

/* std::deque<std::shared_ptr<IGameDirectorAtom>> GameDirectorSequences::KilledGrindBoss(const WeakEntity&) */
static uintptr_t BdKilledGrindBossHook(uintptr_t result, uintptr_t weak)
{
    const unsigned crumb = BdCrumbNext();
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u KilledGrindBoss enter result=%08x weak=%08x", crumb, (unsigned)result, (unsigned)weak);
    glog("boss death: informant killed, death cutscene starts");
    g_bd_death_pending = true;
    using KilledGrindBossFn = uintptr_t (*)(uintptr_t, uintptr_t);
    const uintptr_t r = ((KilledGrindBossFn)g_bd_killed_grind_boss)(result, weak);
    if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u KilledGrindBoss exit", crumb);
    return r;
}

/* void GameDirectorAtoms::PlayGrindBossDeathCutscene::update(float) */
static int g_bd_death_last_state = -1;
static void BdDeathUpdateHook(uintptr_t atom, float dt)
{
    // The atom may be deleted when its update finishes it, so the cutscene controller is looked up first.
    uintptr_t cutscenes = 0;
    if (g_bd_death_pending) {
        using AtomDirectorFn = uintptr_t (*)(uintptr_t);
        using DirectorLogicFn = uintptr_t (*)(uintptr_t);
        using LogicCutsceneFn = uintptr_t (*)(uintptr_t);
        const uintptr_t director = ((AtomDirectorFn)g_bd_atom_director)(atom);
        if (director) cutscenes = ((LogicCutsceneFn)g_bd_logic_cutscene)(((DirectorLogicFn)g_bd_director_logic)(director));
    }
    using DeathUpdateFn = void (*)(uintptr_t, float);
    ((DeathUpdateFn)g_bd_death_update)(atom, dt);
    if (!g_bd_death_pending || !cutscenes) return;
    using BoolFn = uint32_t (*)(uintptr_t);
    const int executing = (((BoolFn)g_bd_cutscene_executing)(cutscenes) & 0xff) ? 1 : 0;
    const int queue_empty = (((BoolFn)g_bd_cutscene_queue_empty)(cutscenes) & 0xff) ? 1 : 0;
    const int state = executing * 2 + queue_empty;
    if (state != g_bd_death_last_state) {
        g_bd_death_last_state = state;
        const unsigned crumb = BdCrumbNext();
        if (BdCrumbPassa()) glog("bd-crumb v38.123 #%u cutscene-update atom=%08x executing=%d queue_empty=%d", crumb, (unsigned)atom, executing, queue_empty);
    }
    if (executing) return;
    if (!queue_empty) return;
    g_bd_death_pending = false;
    g_bd_death_last_state = -1;
    BdDeathCutsceneFinished();
}

/* void IScriptProcessor::processEventScriptItems(const protobuf::Message&,
 * int, std::string) — assinatura exacta do simbolo; string by-value
 * (referencia invisivel AAPCS), so o tamanho e registado e a posse
 * passa ao original com std::move, sem copia nem deref do conteudo. */
static void BdProcessEventScriptHook(uintptr_t self, uintptr_t message, int n, std::string name)
{
    const unsigned crumb = BdCrumbNext();
    const unsigned depth = __sync_fetch_and_add(&g_bd_script_depth, 1);
    const unsigned ours = g_bd_script_ours;
    const size_t name_size = name.size();
    /* v38.110 nome sanitizado: string by-value posse do hook, so
     * size<=32 e [A-Za-z0-9_] entra no log; senao tamanho+hash.
     * Sem chamar codigo do jogo nem deref de msg. */
    char name_buf[40];
    unsigned name_hash = 2166136261u;
    bool name_ok = name_size <= 32;
    for (size_t i = 0; i < name_size; i++) {
        const unsigned char c = (unsigned char)name[i];
        name_hash = (name_hash ^ c) * 16777619u;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_'))
            name_ok = false;
    }
    if (name_ok) {
        memcpy(name_buf, name.c_str(), name_size);
        name_buf[name_size] = 0;
    } else {
        snprintf(name_buf, sizeof(name_buf), "hash%08x", name_hash);
    }
    if (BdScriptPassa())
        glog("bd-crumb v38.123 #%u ScriptItems enter self=%08x msg=%08x n=%d name=%s name_size=%zu depth=%u origem=%s",
             crumb, (unsigned)self, (unsigned)message, n, name_buf, name_size, depth, ours ? "bd-fire" : "jogo");
    using ProcessEventScriptFn = void (*)(uintptr_t, uintptr_t, int, std::string);
    ((ProcessEventScriptFn)g_bd_process_event_script_orig)(self, message, n, std::move(name));
    __sync_fetch_and_sub(&g_bd_script_depth, 1);
    if (BdScriptPassa())
        glog("bd-crumb v38.123 #%u ScriptItems exit depth=%u origem=%s", crumb, depth, ours ? "bd-fire" : "jogo");
}

void InstallBossDeath()
{
    g_bd_entity_world = resolve_sym2("_ZNK2ae3ecs6Entity5worldEv");
    g_bd_get_handle = resolve_sym2("_ZN2ae14HandleProviderINS_3ecs6EntityELj18ELj14EE9getHandleEPS2_");
    g_bd_item_world = resolve_sym2("_ZN17MissionScriptItem5worldEv");
    g_bd_process_event_script = resolve_sym2(
        "_ZN16IScriptProcessor23processEventScriptItemsERKN8protobuf7MessageEiNSt6__ndk112basic_stringIcNS4_11char_"
        "traitsIcEENS4_9allocatorIcEEEE");
    g_bd_atom_director = resolve_sym2("_ZN17IGameDirectorAtom15getGameDirectorEv");
    g_bd_director_logic = resolve_sym2("_ZN12GameDirector15getGameLogicRefEv");
    g_bd_logic_cutscene = resolve_sym2("_ZNK9GameLogic16getControllerRefI18CutsceneControllerEERT_v");
    g_bd_cutscene_executing = resolve_sym2("_ZNK18CutsceneController11isExecutingEv");
    g_bd_cutscene_queue_empty = resolve_sym2("_ZNK18CutsceneController20isCutsceneQueueEmptyEv");
    if (!g_bd_entity_world || !g_bd_get_handle || !g_bd_item_world || !g_bd_process_event_script || !g_bd_atom_director ||
        !g_bd_director_logic || !g_bd_logic_cutscene || !g_bd_cutscene_executing || !g_bd_cutscene_queue_empty) {
        glog("boss death: game functions not found, not installed");
        return;
    }

    static const uint16_t kProcessHead[] = {0xe92d, 0x47f0, 0xaf03, 0xb0d6};
    static const uint16_t kConnectHead[] = {0xe92d, 0x41f0, 0xaf03, 0xb0d4};
    static const uint16_t kFireHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb087};
    static const uint16_t kDtorHead[] = {0xe92d, 0x41f0, 0xaf03, 0x4604};
    static const uint16_t kSpawnHead[] = {0xb5b0, 0xaf02, 0xb0d0, 0x4604};
    static const uint16_t kKilledHead[] = {0xb5f0, 0xaf03, 0xb083, 0x4604};
    g_bd_oed_process = BdWrap("_ZN7Mission18OnEntityDestructed7processERKN5proto10ScriptItemE",
                              kProcessHead, "boss::OnEntityDestructed::process", (uintptr_t)&BdOedProcessHook);
    g_bd_oed_connect = BdWrap("_ZN7Mission18OnEntityDestructed15connectToEntityERKN2ae9GenHandleILj18ELj14EEE",
                              kConnectHead, "boss::OnEntityDestructed::connectToEntity", (uintptr_t)&BdOedConnectHook);
    g_bd_oed_fire = BdWrap("_ZN7Mission18OnEntityDestructed18onEntityDestructedERN2ae3ecs6EntityEPS3_",
                           kFireHead, "boss::OnEntityDestructed::onEntityDestructed", (uintptr_t)&BdOedFireHook);
    g_bd_oed_dtor = BdWrap("_ZN7Mission18OnEntityDestructedD2Ev",
                           kDtorHead, "boss::OnEntityDestructed::dtor", (uintptr_t)&BdOedDtorHook);
    g_bd_spawn_boss = BdWrap("_ZN7Mission16MissionSpawnBoss7processERKN5proto10ScriptItemE",
                             kSpawnHead, "boss::MissionSpawnBoss::process", (uintptr_t)&BdSpawnBossHook);
    g_bd_killed_grind_boss = BdWrap("_ZN21GameDirectorSequences15KilledGrindBossERKN3ECS10WeakEntityE",
                                    kKilledHead, "boss::KilledGrindBoss", (uintptr_t)&BdKilledGrindBossHook);
    // v38.109: prologo pristine 0x10d5628 e92d 4ff0 af03 b095
    // (push/add/sub, sem PC-relativo/branch), alvo 0 mod 4 hook8.
    // Fail-closed contado: se BdWrap recusar antes do stub (prologo/
    // trampolim), o esperado sobe na mesma e hooks fica 121/122 com
    // falha nomeada, nunca 121/121 silencioso.
    static const uint16_t kScriptHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb095};
    {
        const int hooks_before = g_hooks_expected;
        g_bd_process_event_script_orig = BdWrap(
            "_ZN16IScriptProcessor23processEventScriptItemsERKN8protobuf7MessageEiNSt6__ndk112basic_stringIcNS4_11char_"
            "traitsIcEENS4_9allocatorIcEEEE",
            kScriptHead, "boss::IScriptProcessor::processEventScriptItems",
            (uintptr_t)&BdProcessEventScriptHook);
        if (!g_bd_process_event_script_orig && g_hooks_expected == hooks_before) {
            g_hooks_expected++;
            hook_failed("boss::IScriptProcessor::processEventScriptItems");
        }
    }
    // update() starts with a PC-relative call, so its vtable slot is replaced instead of its code.
    {
        const uintptr_t update = resolve_sym2("_ZN17GameDirectorAtoms26PlayGrindBossDeathCutscene6updateEf");
        const uintptr_t vtable = resolve_sym2("_ZTVN17GameDirectorAtoms26PlayGrindBossDeathCutsceneE");
        const uintptr_t slot = vtable + 0x10;  // {offset, typeinfo, ~D1, ~D0, update, ...}
        if (update && vtable && *(volatile uint32_t*)slot == (uint32_t)update) {
            g_bd_death_update = update;
            const uint32_t hook = (uint32_t)((uintptr_t)&BdDeathUpdateHook | 1u);
            patch_write(slot, &hook, 4);
        } else {
            glog("boss death: PlayGrindBossDeathCutscene::update not wrapped (unexpected vtable)");
        }
    }
    if (!g_bd_oed_process || !g_bd_oed_connect || !g_bd_oed_fire || !g_bd_oed_dtor || !g_bd_spawn_boss || !g_bd_killed_grind_boss ||
        !g_bd_process_event_script_orig || !g_bd_death_update) {
        glog("boss death: not all functions wrapped, safety net may not work");
        return;
    }
    glog("boss death: informant deaths reach the mission scripts");
    glog("bd-crumb v38.123 breadcrumbs Drak amostrados v38.123 bd60+1/100 script24+1/100 diag40+1/250 contadores suprimidos resumo fecho essenciais boss-death/guard mantidas hooks123");
}

}  // namespace block_b

using block_b::InstallBossDeath;

namespace block_b {

/* ================================================================== */
/* Blueprint drops (blueprint_drops.cpp)                               */
/* ================================================================== */

#include "blueprint_parts.inc"

/* Bridge flags (bridge_features.h) used by this block. */
static constexpr bool kBExtraContracts = true;
static constexpr int kBContractsOnMap = 5;
static constexpr int kBContractXpPercent = 25;
static constexpr bool kBEvents = true;
static constexpr bool kBBlueprintDrops = true;

static constexpr uintptr_t kBpCollectionEmbedded = 0x10;
static constexpr uintptr_t kBpEmbeddedMissions = 0x80;
static constexpr uintptr_t kBpMissionRewards = 0x68;
static constexpr uintptr_t kBpMissionState = 0x7c;
static constexpr uintptr_t kBpMissionType = 0x84;
static constexpr uintptr_t kBpPossibleReward = 0x10;
static constexpr uintptr_t kBpPossibleDifficulty = 0x14;
static constexpr uintptr_t kBpResultFinishReason = 0x30;
static constexpr uintptr_t kBpStateAvailable = 1;
static constexpr uintptr_t kBpTypeBoss = 2, kBpTypeFreelance = 3, kBpTypeTutorial = 4;
static constexpr uintptr_t kBpFinishSucceeded = 1, kBpFinishQuick = 11;
static constexpr uintptr_t kBpLockBlueprintOwned = 2;

static uintptr_t g_bp_serialize = 0;    // MessageLite::SerializeToString(std::string*) const
static uintptr_t g_bp_parse = 0;         // MessageLite::ParseFromArray(const void*, int)
static uintptr_t g_bp_reward_part = 0;   // MissionService::rewardBlueprintPart(Collection&, Collection&, Collection&, unsigned)
static uintptr_t g_bp_ships = 0, g_bp_weapons = 0, g_bp_devices = 0;
static std::unordered_map<uint32_t, const BlueprintPartDrop*> g_bp_table;
static std::vector<std::pair<uint32_t, int>> g_bp_pending;
static std::mt19937 g_bp_rng{std::random_device{}()};

static uint32_t BpCrc32(const std::string& s)  // the game's Hash(const std::string&)
{
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char ch : s) c = table[(c ^ ch) & 0xff] ^ (c >> 8);
    return ~c;
}

struct BpField {
    uint32_t number = 0, wire = 0;
    uint64_t value = 0;
    std::string bytes;
};

static bool BpVarint(const std::string& b, size_t& p, uint64_t& v)
{
    v = 0;
    for (int shift = 0; p < b.size() && shift < 64; shift += 7) {
        const uint8_t c = static_cast<uint8_t>(b[p++]);
        v |= static_cast<uint64_t>(c & 0x7f) << shift;
        if (!(c & 0x80)) return true;
    }
    return false;
}

static std::vector<BpField> BpFields(const std::string& b)
{
    std::vector<BpField> out;
    size_t p = 0;
    while (p < b.size()) {
        uint64_t key;
        if (!BpVarint(b, p, key)) break;
        BpField f;
        f.number = static_cast<uint32_t>(key >> 3);
        f.wire = static_cast<uint32_t>(key & 7);
        if (f.wire == 0) {
            if (!BpVarint(b, p, f.value)) break;
        } else if (f.wire == 2) {
            uint64_t n;
            if (!BpVarint(b, p, n) || p + n > b.size()) break;
            f.bytes = b.substr(p, static_cast<size_t>(n));
            p += static_cast<size_t>(n);
        } else if (f.wire == 5) {
            if (p + 4 > b.size()) break;
            p += 4;
        } else if (f.wire == 1) {
            if (p + 8 > b.size()) break;
            p += 8;
        } else {
            break;
        }
        out.push_back(std::move(f));
    }
    return out;
}

static void BpPutVarint(std::string& b, uint64_t v)
{
    while (v >= 0x80) {
        b.push_back(static_cast<char>((v & 0x7f) | 0x80));
        v >>= 7;
    }
    b.push_back(static_cast<char>(v));
}

static void BpPutBytes(std::string& b, uint32_t number, const std::string& v)
{
    BpPutVarint(b, (number << 3) | 2);
    BpPutVarint(b, v.size());
    b += v;
}

static std::string BpSerialize(uintptr_t message)
{
    using SerializeFn = void (*)(uintptr_t, std::string*);
    std::string out;
    ((SerializeFn)g_bp_serialize)(message, &out);
    return out;
}

static bool BpParse(uintptr_t message, const std::string& bytes)
{
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    return (((ParseFn)g_bp_parse)(message, bytes.data(), static_cast<int>(bytes.size())) & 0xff) != 0;
}

struct BpPart {
    const BlueprintPartDrop* drop = nullptr;
    std::string id;  // BlueprintPartConfig.blueprintPartId (the part's _id)
    int found = 0;
};
struct BpBlueprint {
    std::vector<BpPart> parts;
};

/* Collection{1: Embedded{4: devices, 11: ships, 13: weapons}}; Ship{5: blueprintConfig, 8: lockState},
 * Weapon / Device{2: blueprintConfig, 4 / 5: lockState}; BlueprintConfig{6: {1: amountFound, 2: blueprintPartId}} */
static void BpCollectBlueprints(uintptr_t collection, uint32_t item_field, uint32_t config_field, uint32_t lock_field,
                                std::vector<BpBlueprint>& out)
{
    if (!collection) return;
    for (const BpField& top : BpFields(BpSerialize(collection))) {
        if (top.number != 1 || top.wire != 2) continue;
        for (const BpField& item : BpFields(top.bytes)) {
            if (item.number != item_field || item.wire != 2) continue;
            uint64_t lock = 0;
            std::string config;
            for (const BpField& f : BpFields(item.bytes)) {
                if (f.number == lock_field && f.wire == 0) lock = f.value;
                if (f.number == config_field && f.wire == 2) config = f.bytes;
            }
            if (lock != kBpLockBlueprintOwned) continue;
            BpBlueprint bp;
            bool missing = false;
            for (const BpField& pc : BpFields(config)) {
                if (pc.number != 6 || pc.wire != 2) continue;
                BpPart part;
                for (const BpField& f : BpFields(pc.bytes)) {
                    if (f.number == 1 && f.wire == 0) part.found = static_cast<int>(f.value);
                    if (f.number == 2 && f.wire == 2) part.id = f.bytes;
                }
                const auto it = g_bp_table.find(BpCrc32(part.id));
                if (it == g_bp_table.end()) continue;
                part.drop = it->second;
                missing = missing || part.found < part.drop->needed;
                bp.parts.push_back(std::move(part));
            }
            if (missing) out.push_back(std::move(bp));
        }
    }
}

static int BpRoll(float lo, float hi)
{
    if (hi < lo) std::swap(lo, hi);
    if (hi <= 0.f) return 0;
    return static_cast<int>(std::lround(std::uniform_real_distribution<float>(lo, hi)(g_bp_rng)));
}

static const char* const kBpTypeName[] = {"?", "bronze", "silver", "gold"};

/* Reward{1: blueprintParts {1: amount, 2: blueprintPartId}, 7: willDropBlueprintParts} */
static std::vector<std::pair<std::string, int>> BpRewardParts(const std::string& reward)
{
    std::vector<std::pair<std::string, int>> out;
    for (const BpField& f : BpFields(reward)) {
        if (f.number != 1 || f.wire != 2) continue;
        std::pair<std::string, int> p{{}, 0};
        for (const BpField& g : BpFields(f.bytes)) {
            if (g.number == 1 && g.wire == 0) p.second = static_cast<int>(g.value);
            if (g.number == 2 && g.wire == 2) p.first = g.bytes;
        }
        if (!p.first.empty() && p.second > 0) out.push_back(std::move(p));
    }
    return out;
}

/* boss_events.cpp (ProgressionEventService::sanitize, before the missions are made at load) and
 * rewards.cpp (MissionService::finish): the data manager's ship / weapon / device collections. */
void BlueprintDropsCollections(uintptr_t ships, uintptr_t weapons, uintptr_t devices)
{
    g_bp_ships = ships;
    g_bp_weapons = weapons;
    g_bp_devices = devices;
}

/* v38.77 Fase 3 drops das 11 (decisoes C/D Joelmir, foco automatico
 * opcao A FASE3-FOCO-UI.md): foco = arma mais fraca incompleta
 * lock 2 presente no pool, ordem fraca->forte da tabela
 * kFase3Weapons (escala 8,8,8,9,10,10,11,11,13,17,22, desempate
 * fixo declarado); completa uma, passa a proxima. Sem UI nova, sem
 * estado guardado: a regra deriva do save.
 *
 * NAVES/DISPOSITIVOS EM PARALELO SEM REGRESSAO (ponto critico): o
 * sorteio uniforme actual por missao entre TODOS os lock 2
 * incompletos do pool (N = naves+armas+dispositivos) corre EXACTO
 * como hoje, com o mesmo consumo de RNG para a escolha. So quando a
 * escolha uniforme cai numa das 11 e que o destino e substituido
 * pelo foco (e o rolo passa a lambda). Logo cada nave/dispositivo/
 * outra arma mantem probabilidade exactamente 1/N por missao e o
 * mecanismo de rolo actual byte a byte; a quota colectiva das 11
 * (k/N, k = entradas das 11 no pool) tambem nao muda -- concentra-se
 * na mais fraca em vez de se repartir. Exemplo save prog 4 (6 armas
 * das 11 + Moornta, N=7): Moornta continua 1/7 ~= 14% das missoes
 * como hoje, foco recebe 6/7 ~= 86% (lambda efectivo Facil
 * 0,8x6/7 ~= 0,69 pecas/vitoria; fraca 8 pecas ~= 11,7 vitorias
 * Facil contra 10,0 com foco absoluto, que roubaria a Moornta para
 * 0% = regressao). A medida que as armas completam, k e N descem e
 * a quota do foco sobe sozinha.
 *
 * Rolo lambda quando uma das 11 e a escolhida (foco via substituicao
 * ou ela propria): quantidade 0/1/2 pecas por recompensa, media
 * lambda Facil 0,8 (P 0,3/0,6/0,1) / As 1,0 (0,2/0,6/0,2) /
 * Veterano 1,2 (0,1/0,6/0,3), dificuldade da recompensa (1/2/3 =
 * Facil/As/Veterano; boss/evento/freelance idem, freelance deixa de
 * ignorar a dificuldade so neste caminho). Cap no que falta nos
 * tiers permitidos. Tier por peca com pesos needed novo
 * bronze/prata/ouro; tier sorteado ja cheio redireciona para tier
 * em falta da mesma arma proporcional ao que falta. OURO SO
 * As/Veterano: em Facil o peso do ouro sai e renormaliza entre
 * bronze/prata (lambda preservado); se em Facil so faltar ouro, a
 * recompensa nasce sem pecas mas SELADA (campo 7 presente a 0) e o
 * log diz porque. Recompensa das 11 escreve SEMPRE o campo 7 (1 com
 * pecas, 0 a zero) para fechar o farm de reroll ao reabrir o mapa
 * (o teste "ja tem pecas" olha a presenca do campo). Ranges antigos
 * das 11 em blueprint_parts.inc nao sao usados neste caminho (os
 * dados passam-nos a 0 como fail-safe noutra frente). */
static int BpFase3IndexOfPartUid(uint32_t uid, int* slot)
{
    for (int i = 0; i < kFase3Count; i++)
        for (int j = 0; j < 3; j++)
            if (kFase3Weapons[i].part_uid[j] == uid) {
                if (slot) *slot = j;
                return i;
            }
    return -1;
}

/* Indice Fase 3 da entrada do pool, -1 se nao for uma das 11 (ou se
 * as pecas misturarem duas armas das 11, o que nao deve acontecer:
 * nesse caso nao e tratada como Fase 3, mecanismo actual). */
static int BpFase3IndexOfEntry(const BpBlueprint& bp)
{
    int found = -1;
    for (const BpPart& part : bp.parts) {
        int idx = BpFase3IndexOfPartUid(part.drop->uid, nullptr);
        if (idx < 0) continue;
        if (found >= 0 && found != idx) return -1;
        found = idx;
    }
    return found;
}

static void BpFase3EntryState(const BpBlueprint& bp, const Fase3WeaponDef& def,
                              int found[3], bool present[3], std::string ids[3])
{
    for (int j = 0; j < 3; j++) { found[j] = 0; present[j] = false; ids[j].clear(); }
    for (const BpPart& part : bp.parts) {
        int slot = -1;
        int idx = BpFase3IndexOfPartUid(part.drop->uid, &slot);
        if (idx < 0 || kFase3Weapons[idx].uid != def.uid || slot < 0) continue;
        found[slot] = part.found;
        present[slot] = true;
        ids[slot] = part.id;
    }
}

static bool BpFase3EntryIncomplete(const BpBlueprint& bp, const Fase3WeaponDef& def)
{
    int found[3];
    bool present[3];
    std::string ids[3];
    BpFase3EntryState(bp, def, found, present, ids);
    for (int j = 0; j < 3; j++)
        if (present[j] && found[j] < def.needed_new[j]) return true;
    return false;
}


/* v38.90 (decisao Joelmir 2026-12-16 "Vai em frente"): pecas de
 * blueprint SO em contrato normal reconhecido -- a mesma definicao
 * da v38.88 para o informante: tipo proto 1, target na banda da
 * progressao actual, 3 recompensas, sem progressionEvent (campos
 * Mission 24/22/19/20, igual a CtApplyChosenDifficulty). Devolve
 * 1 reconhecido, 0 nao (freelance/distress/chefe/explore/evento/
 * tutorial/historia/antiga/fora de banda), -1 indeciso (tipo 1 com
 * forma de contrato mas progressao ainda desconhecida: nao tocar
 * em nada nessa ronda, fail-closed sem apagar pecas legitimas). */
static int BpMissionContractState(uintptr_t mission, uint32_t* type_out)
{
    int type = -1, target = -1, rewards = 0;
    bool progression_event = false;
    for (const BpField& f : BpFields(BpSerialize(mission))) {
        if (f.number == 24 && f.wire == 0) type = static_cast<int>(f.value);
        if (f.number == 22 && f.wire == 0) target = static_cast<int>(f.value);
        if (f.number == 19 && f.wire == 2) rewards++;
        if (f.number == 20) progression_event = true;
    }
    if (type_out) *type_out = type < 0 ? 999u : static_cast<uint32_t>(type);
    if (type != 1 || progression_event || rewards != 3 || target < 0) return 0;
    if (g_ct_prog < 0 || g_ct_prog > 50) return -1;
    return CtBandForTarget(g_ct_prog, target) >= 0 ? 1 : 0;
}

/* v38.90: recompensa fora de contrato normal fica sem pecas e
 * selada a zero (campo 7 = 0): apaga blueprintParts (campo 1, ex.:
 * pecas injetadas antes da v38.90 numa freelance ainda no mapa) e
 * qualquer campo 7 antigo, preservando todos os outros campos
 * byte a byte (creditos/XP/MT/bounty e recompensas proprias de
 * chefe/temporada/historia intactos). Idempotente: ja selada a
 * zero sem campo 1 nao e reescrita. Devolve 1 alterada, 0 ja
 * selada, -1 falha (original restaurado). */
static int BpStripRewardParts(uintptr_t reward, const std::string& bytes, int* removed)
{
    int parts = 0, seals = 0;
    bool seal_zero = false;
    for (const CtRawField& f : CtRawFields(bytes)) {
        if (f.number == 1) parts++;
        if (f.number == 7 && f.wire == 0) { seals++; seal_zero = f.value == 0; }
    }
    if (removed) *removed = parts;
    if (parts == 0 && seals == 1 && seal_zero) return 0;
    std::string out;
    for (const CtRawField& f : CtRawFields(bytes))
        if (f.number != 1 && f.number != 7) out += f.raw;
    CtPutFieldVarint(out, 7, 0);  // willDropBlueprintParts = 0, selado
    if (!BpParse(reward, out)) {
        BpParse(reward, bytes);
        return -1;
    }
    return 1;
}

/* contracts.cpp, after MissionService::createExplore and the bridge's own missions. */
void BlueprintDropsAfterMissions(uintptr_t missions)
{
    if (!g_bp_serialize || !g_bp_ships || !missions) return;
    const uintptr_t embedded = *(uintptr_t*)(missions + kBpCollectionEmbedded);
    if (!embedded) return;
    const uintptr_t items = *(uintptr_t*)(embedded + kBpEmbeddedMissions), count = *(uintptr_t*)(embedded + kBpEmbeddedMissions + 4);

    std::vector<BpBlueprint> blueprints;
    bool collected = false;
    int focus_pool_idx = -1;   /* entrada do foco no pool */
    int focus_def_idx = -1;    /* indice em kFase3Weapons */
    int fase3_in_pool = 0;     /* k: entradas das 11 no pool */
    int missions_given = 0;
    int rewards_sealed_zero = 0;
    int missions_stripped = 0;   /* v38.90 fora de contrato normal */
    int rewards_stripped = 0;
    int parts_removed = 0;
    bool pool_empty = false;
    std::string made;
    for (uintptr_t i = 0; items && i < count && i < 512; i++) {
        const uintptr_t m = *(uintptr_t*)(items + 4 * i);
        if (!m || *(uint32_t*)(m + kBpMissionState) != kBpStateAvailable) continue;
        const uint32_t type = *(uint32_t*)(m + kBpMissionType);
        const uintptr_t prs = *(uintptr_t*)(m + kBpMissionRewards), prn = *(uintptr_t*)(m + kBpMissionRewards + 4);
        /* v38.90: so contrato normal reconhecido rola pecas. Fora
         * dele (freelance/distress/chefe/explore/evento/tutorial/
         * historia/antiga/fora de banda) as recompensas ficam sem
         * pecas e seladas a zero, sem ouro escondido; recompensas
         * proprias intactas. Indeciso (progressao desconhecida):
         * nao tocar nesta ronda. */
        uint32_t proto_type = type;
        const int contract_state = BpMissionContractState(m, &proto_type);
        if (contract_state < 0) {
            static bool logged_undecided = false;
            if (!logged_undecided) {
                logged_undecided = true;
                glog("blueprint drops: v38.90 progressao desconhecida, contrato tipo 1 por decidir fica intacto nesta ronda (fail-closed)");
            }
            continue;
        }
        if (contract_state == 0) {
            int changed = 0;
            for (uintptr_t r = 0; prs && r < prn && r < 8; r++) {
                const uintptr_t pr = *(uintptr_t*)(prs + 4 * r);
                const uintptr_t reward = pr ? *(uintptr_t*)(pr + kBpPossibleReward) : 0;
                if (!reward) continue;
                int removed = 0;
                const int stripped = BpStripRewardParts(reward, BpSerialize(reward), &removed);
                if (stripped > 0) {
                    changed++;
                    rewards_stripped++;
                    parts_removed += removed;
                } else if (stripped < 0) {
                    glog("blueprint drops: v38.90 reward fora de contrato type %u nao pode ser selada, original mantido", proto_type);
                }
            }
            if (changed) {
                missions_stripped++;
                if (made.size() < 600)
                    made += (made.empty() ? "" : ", ") + std::string("type ") + std::to_string(proto_type) +
                            ": v38.90 sem pecas fora de contrato normal, selado zero";
            }
            continue;
        }
        int chosen = -1;
        bool mission_has_pieces = false;
        std::string what;
        for (uintptr_t r = 0; prs && r < prn && r < 8; r++) {
            const uintptr_t pr = *(uintptr_t*)(prs + 4 * r);
            const uintptr_t reward = pr ? *(uintptr_t*)(pr + kBpPossibleReward) : 0;
            if (!reward) continue;
            std::string bytes = BpSerialize(reward);
            bool done = false;
            for (const BpField& f : BpFields(bytes)) done = done || f.number == 1 || f.number == 7;
            if (done) continue;  // has its parts already (campo 7 selado conta)
            if (pool_empty) break;  // v38.90 sem pool: contrato sem pecas, restantes seladas na mesma
            if (!collected) {
                collected = true;
                BpCollectBlueprints(g_bp_ships, 11, 5, 8, blueprints);
                BpCollectBlueprints(g_bp_weapons, 13, 2, 4, blueprints);
                BpCollectBlueprints(g_bp_devices, 4, 2, 5, blueprints);
                if (blueprints.empty()) { pool_empty = true; break; }  // nothing left to build (v38.90: nao salta o selo das restantes)
                /* Foco automatico: mais fraca incompleta das 11 no
                 * pool (ordem da tabela). Log so quando muda. */
                for (size_t b = 0; b < blueprints.size(); b++)
                    if (BpFase3IndexOfEntry(blueprints[b]) >= 0) fase3_in_pool++;
                for (int d = 0; d < kFase3Count && focus_pool_idx < 0; d++)
                    for (size_t b = 0; b < blueprints.size(); b++)
                        if (BpFase3IndexOfEntry(blueprints[b]) == d &&
                            BpFase3EntryIncomplete(blueprints[b], kFase3Weapons[d])) {
                            focus_pool_idx = static_cast<int>(b);
                            focus_def_idx = d;
                            break;
                        }
                static uint32_t logged_focus_uid = 0xffffffffu;
                static int logged_pool = -1, logged_k = -1, logged_found = -1;
                const uint32_t focus_uid = focus_def_idx >= 0 ? kFase3Weapons[focus_def_idx].uid : 0;
                int focus_found = -1;
                if (focus_def_idx >= 0) {
                    int fnd[3]; bool pres[3]; std::string ids[3];
                    BpFase3EntryState(blueprints[focus_pool_idx], kFase3Weapons[focus_def_idx], fnd, pres, ids);
                    focus_found = fnd[0] + fnd[1] + fnd[2];
                }
                if (focus_uid != logged_focus_uid || (int)blueprints.size() != logged_pool ||
                    fase3_in_pool != logged_k || focus_found != logged_found) {
                    logged_focus_uid = focus_uid;
                    logged_pool = (int)blueprints.size();
                    logged_k = fase3_in_pool;
                    logged_found = focus_found;
                    if (focus_def_idx >= 0) {
                        const Fase3WeaponDef& fd = kFase3Weapons[focus_def_idx];
                        int fnd[3]; bool pres[3]; std::string ids[3];
                        BpFase3EntryState(blueprints[focus_pool_idx], fd, fnd, pres, ids);
                        glog("fase3 foco: %s (escala %d, mais fraca incompleta das 11 no pool, pecas %d/%d %d/%d %d/%d) pool N=%zu k=%d das 11: foco recebe k/N das missoes, cada nave/dispositivo/outra arma mantem 1/N e rolo actual (sem regressao)",
                             fd.name, fd.scale, fnd[0], fd.needed_new[0], fnd[1], fd.needed_new[1],
                             fnd[2], fd.needed_new[2], blueprints.size(), fase3_in_pool);
                    } else {
                        glog("fase3 foco: nenhum (11 completas/ausentes/fora do pool, k=%d N=%zu), sorteio actual intacto",
                             fase3_in_pool, blueprints.size());
                    }
                }
            }
            if (chosen < 0) chosen = std::uniform_int_distribution<int>(0, static_cast<int>(blueprints.size()) - 1)(g_bp_rng);
            const uint32_t difficulty = *(uint32_t*)(pr + kBpPossibleDifficulty);
            const int chosen_fase3 = BpFase3IndexOfEntry(blueprints[chosen]);
            if (chosen_fase3 < 0) {
                /* Nao e uma das 11 (nave/dispositivo/outra arma):
                 * intervalos por dificuldade do contrato, taxas
                 * intactas. v38.90: intervalos de chefe/freelance
                 * mortos (so contrato normal chega aqui) e ouro so
                 * As/Veterano tambem fora das 11 (em Facil o rolo
                 * de ouro e descartado, RNG consumido igual). */
                const int range = difficulty == 1 ? 0 : difficulty == 3 ? 4 : 2;
                std::string add;
                std::string reward_what;
                for (const BpPart& part : blueprints[chosen].parts) {
                    int amount = std::min(BpRoll(part.drop->range[range], part.drop->range[range + 1]), part.drop->needed - part.found);
                    if (difficulty == 1 && part.drop->type == 3) amount = 0;  // v38.90 ouro so As/Veterano
                    if (amount <= 0) continue;
                    std::string entry;
                    BpPutVarint(entry, (1 << 3) | 0);
                    BpPutVarint(entry, static_cast<uint64_t>(amount));
                    BpPutBytes(entry, 2, part.id);
                    BpPutBytes(add, 1, entry);
                    reward_what += (reward_what.empty() ? "" : "+") + std::to_string(amount) + " " + kBpTypeName[part.drop->type & 3];
                }
                if (add.empty()) {
                    /* v38.90 selo zero tambem fora das 11: rolo zero
                     * selado (campo 7 = 0), sem reroll ao reabrir o
                     * mapa (auditoria CONTRATOS-LISTA). Taxas do
                     * contrato intactas, so o selo e novo. */
                    BpPutVarint(add, (7 << 3) | 0);
                    BpPutVarint(add, 0);
                    if (!BpParse(reward, bytes + add)) {
                        glog("blueprint drops: reward of a mission could not be rebuilt (selo zero fora das 11)");
                        BpParse(reward, bytes);
                        return;
                    }
                    rewards_sealed_zero++;
                    what += (what.empty() ? "" : "; ") + std::string("0 pecas selado (fora das 11, rolo zero)");
                    continue;
                }
                BpPutVarint(add, (7 << 3) | 0);  // willDropBlueprintParts
                BpPutVarint(add, 1);
                if (!BpParse(reward, bytes + add)) {
                    glog("blueprint drops: reward of a mission could not be rebuilt");
                    BpParse(reward, bytes);
                    return;
                }
                mission_has_pieces = true;
                what += (what.empty() ? "" : "; ") + reward_what;
                continue;
            }
            /* Escolha uniforme caiu numa das 11: destino = foco
             * (mais fraca incompleta); sem foco incompleto, a
             * propria escolhida com cap 0 selado. Rolo lambda. */
            const int target_pool_idx = focus_pool_idx >= 0 ? focus_pool_idx : chosen;
            const int target_def_idx = focus_def_idx >= 0 ? focus_def_idx : chosen_fase3;
            const Fase3WeaponDef& def = kFase3Weapons[target_def_idx];
            int found[3];
            bool present[3];
            std::string ids[3];
            BpFase3EntryState(blueprints[target_pool_idx], def, found, present, ids);
            const bool facil = difficulty == 1;
            const bool veterano = difficulty == 3;
            const char* dif_name = facil ? "Facil" : veterano ? "Veterano" : "As";
            int remaining[3];
            int allowed_missing = 0;
            for (int j = 0; j < 3; j++) {
                remaining[j] = present[j] ? def.needed_new[j] - found[j] : 0;
                if (remaining[j] < 0) remaining[j] = 0;
                if (!(j == 2 && facil)) allowed_missing += remaining[j];
            }
            const double u = std::uniform_real_distribution<double>(0.0, 1.0)(g_bp_rng);
            int qty = facil ? (u < 0.3 ? 0 : u < 0.9 ? 1 : 2)
                    : veterano ? (u < 0.1 ? 0 : u < 0.7 ? 1 : 2)
                               : (u < 0.2 ? 0 : u < 0.8 ? 1 : 2);
            if (qty > allowed_missing) qty = allowed_missing;
            int alloc[3] = {0, 0, 0};
            for (int q = 0; q < qty; q++) {
                /* Tier pelos pesos needed novo (ouro fora em Facil);
                 * tier cheio redireciona proporcional ao que falta. */
                int total_w = 0;
                for (int j = 0; j < 3; j++)
                    if (present[j] && !(j == 2 && facil)) total_w += def.needed_new[j];
                int tier = -1;
                if (total_w > 0) {
                    int roll = std::uniform_int_distribution<int>(0, total_w - 1)(g_bp_rng);
                    for (int j = 0; j < 3; j++) {
                        if (!present[j] || (j == 2 && facil)) continue;
                        if (roll < def.needed_new[j]) { tier = j; break; }
                        roll -= def.needed_new[j];
                    }
                }
                if (tier < 0 || remaining[tier] <= 0) {
                    int total_rem = 0;
                    for (int j = 0; j < 3; j++)
                        if (!(j == 2 && facil)) total_rem += remaining[j];
                    if (total_rem <= 0) break;
                    int roll = std::uniform_int_distribution<int>(0, total_rem - 1)(g_bp_rng);
                    tier = -1;
                    for (int j = 0; j < 3; j++) {
                        if (j == 2 && facil) continue;
                        if (roll < remaining[j]) { tier = j; break; }
                        roll -= remaining[j];
                    }
                    if (tier < 0) break;
                }
                alloc[tier]++;
                remaining[tier]--;
            }
            const int pieces = alloc[0] + alloc[1] + alloc[2];
            std::string add;
            for (int j = 0; j < 3; j++) {
                if (alloc[j] <= 0) continue;
                std::string entry;
                BpPutVarint(entry, (1 << 3) | 0);
                BpPutVarint(entry, static_cast<uint64_t>(alloc[j]));
                BpPutBytes(entry, 2, ids[j]);
                BpPutBytes(add, 1, entry);
            }
            /* Selo campo 7 sempre, mesmo a zero: sem reroll ao
             * reabrir o mapa. */
            BpPutVarint(add, (7 << 3) | 0);
            BpPutVarint(add, pieces > 0 ? 1 : 0);
            if (!BpParse(reward, bytes + add)) {
                glog("blueprint drops: reward of a mission could not be rebuilt (fase3 %s)", def.name);
                BpParse(reward, bytes);
                return;
            }
            std::string reward_what = std::string("fase3 ") + def.name + " dif" +
                std::to_string(difficulty) + " " + dif_name + " lambda" +
                (facil ? "0.8" : veterano ? "1.2" : "1.0");
            if (pieces > 0) {
                mission_has_pieces = true;
                for (int j = 0; j < 3; j++)
                    if (alloc[j] > 0)
                        reward_what += " +" + std::to_string(alloc[j]) + " " + kBpTypeName[j + 1];
            } else {
                rewards_sealed_zero++;
                const bool only_gold = facil && remaining[2] > 0 &&
                                       remaining[0] == 0 && remaining[1] == 0;
                reward_what += only_gold ? " 0 pecas selado (so falta ouro, Facil nao credita ouro)"
                              : allowed_missing == 0 ? " 0 pecas selado (completo no needed novo)"
                                                     : " 0 pecas selado (rolo lambda zero)";
            }
            what += (what.empty() ? "" : "; ") + reward_what;
        }
        if (!what.empty() && made.size() < 600)
            made += (made.empty() ? "" : ", ") + std::string("type ") + std::to_string(type) + ": " + what;
        if (mission_has_pieces) missions_given++;
    }
    if (missions_given || rewards_sealed_zero || missions_stripped)
        glog("blueprint drops: %d mission(s) carry blueprint parts, %d recompensa(s) selada(s) a zero, v38.90 %d missao(oes) fora de contrato normal sem pecas (%d recompensa(s) selada(s), %d entrada(s) de peca removida(s)) (%zu blueprints still missing parts): %s",
             missions_given, rewards_sealed_zero, missions_stripped, rewards_stripped, parts_removed, blueprints.size(), made.c_str());
}

/* rewards.cpp, MissionService::finish(Mission&, ...) before the original: the parts of the played
 * difficulty (Mission{11: difficulty, 19: PossibleReward{1: difficulty, 2: Reward}}). */
void BlueprintDropsBeforeFinish(uintptr_t mission)
{
    g_bp_pending.clear();
    if (!g_bp_serialize || !mission) return;
    /* v38.90: credito so em contrato normal reconhecido. Missao
     * antiga fora de contrato com pecas ja injetadas antes da
     * v38.90 (ou indecisa) nao credita nenhuma; recompensas
     * proprias (creditos/XP/bounty/arma e plano de chefe/
     * temporada/tickets/progressao) correm noutros caminhos,
     * intactos. */
    uint32_t proto_type = 999;
    const int contract_state = BpMissionContractState(mission, &proto_type);
    if (contract_state != 1) {
        glog("blueprint drops: v38.90 missao type %u fora de contrato normal reconhecido%s, pecas blueprint nao creditadas (recompensas proprias intactas)",
             proto_type, contract_state < 0 ? " (progressao desconhecida, fail-closed)" : "");
        return;
    }
    uint64_t difficulty = 0;
    std::vector<std::pair<uint64_t, std::string>> rewards;
    for (const BpField& f : BpFields(BpSerialize(mission))) {
        if (f.number == 11 && f.wire == 0) difficulty = f.value;
        if (f.number != 19 || f.wire != 2) continue;
        uint64_t d = 0;
        std::string reward;
        for (const BpField& g : BpFields(f.bytes)) {
            if (g.number == 1 && g.wire == 0) d = g.value;
            if (g.number == 2 && g.wire == 2) reward = g.bytes;
        }
        rewards.emplace_back(d, reward);
    }
    const std::string* pick = nullptr;
    for (const auto& r : rewards)
        if (r.first == difficulty && !BpRewardParts(r.second).empty()) pick = &r.second;
    for (const auto& r : rewards)
        if (!pick && !BpRewardParts(r.second).empty()) pick = &r.second;
    if (!pick) return;
    for (const auto& [id, amount] : BpRewardParts(*pick)) {
        const uint32_t uid = BpCrc32(id);
        /* v38.90 ouro so As/Veterano tambem no credito: ouro numa
         * recompensa Facil antiga nao e creditado. */
        if (difficulty == 1) {
            int slot = -1;
            const auto it = g_bp_table.find(uid);
            const bool gold = BpFase3IndexOfPartUid(uid, &slot) >= 0 ? slot == 2
                              : (it != g_bp_table.end() && it->second->type == 3);
            if (gold) {
                glog("blueprint drops: v38.90 ouro em Facil nao creditado (ouro so As/Veterano)");
                continue;
            }
        }
        g_bp_pending.emplace_back(uid, amount);
    }
}

/* rewards.cpp, after MissionService::finish: a won mission adds its parts. */
void BlueprintDropsAfterFinish(uintptr_t service, uintptr_t ships, uintptr_t weapons, uintptr_t devices, uintptr_t result)
{
    BlueprintDropsCollections(ships, weapons, devices);
    if (g_bp_pending.empty()) return;
    const uint32_t reason = *(uint32_t*)(result + kBpResultFinishReason);
    if (reason != kBpFinishSucceeded && reason != kBpFinishQuick) {
        glog("blueprint drops: mission not won (reason %u), no blueprint parts", reason);
        g_bp_pending.clear();
        return;
    }
    using RewardPartFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t);
    std::string what;
    for (const auto& [uid, amount] : g_bp_pending) {
        for (int k = 0; k < amount && k < 1000; k++)
            ((RewardPartFn)g_bp_reward_part)(service, ships, weapons, devices, uid);
        const auto it = g_bp_table.find(uid);
        int fase3_slot = -1;
        const int fase3_idx = BpFase3IndexOfPartUid(uid, &fase3_slot);
        what += (what.empty() ? "" : "+") + std::to_string(amount) + " " +
                (fase3_idx >= 0 ? kBpTypeName[fase3_slot + 1]
                                : (it != g_bp_table.end() ? kBpTypeName[it->second->type & 3] : "?")) +
                (fase3_idx >= 0 ? std::string(" ") + kFase3Weapons[fase3_idx].name : "");
    }
    glog("blueprint drops: mission won, blueprint parts added: %s", what.c_str());
    g_bp_pending.clear();
    /* v38.77 Fase 3 varredura pos-drop: completar a ultima peca numa
     * vitoria promove lock 2->3 ja em memoria; NAO grava aqui -- o
     * broker grava a seguir dentro de RwMissionFinish, o mesmo
     * caminho que persiste as pecas creditadas. dm deriva do service
     * (service-0x15c) validando as colecoes; se nao conferir,
     * fail-closed e a promocao acontece no proximo load. */
    {
        const uintptr_t dm = service - kEvBrokerMissionService - kEvDmBroker;
        if (dm && *(uintptr_t*)(dm + kEvDmShips) == ships &&
            *(uintptr_t*)(dm + kEvDmWeapons) == weapons &&
            *(uintptr_t*)(dm + kEvDmDevices) == devices)
            block_bp::BpSweepFase3Locks(dm, "pos-drop", 0, 0, nullptr, 0);
        else
            glog("fase3 varredura lock: pos-drop dm nao confere com colecoes, promocao adiada para proximo load (fail-closed)");
    }
}

/* ================================================================== */
/* Blueprint icons (v10)                                               */
/* ================================================================== */
/* GUI::EquipmentNavigationView::setBlueprintIcons(BlueprintPartDisplay)
 * is NOT virtual (no vtable slot — that is why the old loader's vtable
 * search failed and why projeto 116 has no icons hook). It is a plain
 * member function at 0x12fc3c0 (Thumb, 0 mod 4) that sets the hangar
 * blueprint button icons: it reads the buttons vector at this+0x130
 * (returns early, assert line 1035, when it is empty), iterates the
 * BlueprintPartDisplay vector (begin at [arg], end at [arg+4], 0x20
 * bytes per element), shows each button and sets its icon (member
 * "iconAnchorBPpart_mc") and colour from the part data. The game calls
 * it from EquipmentNavigationMediator::setBlueprintViewData (via
 * handleEquipmentUpdate, on mediator open and on equipment-update
 * messages), so the hook wraps it: the original runs through a
 * trampoline (the first 8 bytes — push.w {r4-r11,lr}; add r7,sp,#12;
 * sub sp,#4 — are position-independent, verified by disassembly of
 * the game lib) and the invocation is logged (parts/buttons counts)
 * so the phone test shows whether it fires and with what data.
 * If the icons still show LOREM after this, the log decides the next
 * step: 0 parts means the display data is empty offline, parts > 0
 * with LOREM still showing means the caption is set elsewhere.
 *
 * v11 — clear the "LOREM" caption (user: "just remove the text, the
 * values already show"). The caption is the Scaleform movie default
 * text ("LOREM", 78x in game.jet) — NO native function writes it, so
 * the v10 hook only proved the icons fire with data (3 parts, 3
 * buttons) while LOREM persisted. The fix extends the v10 hook: after
 * the original runs, call GUI::BaseMenuItem::setCaption with an EMPTY
 * string on each blueprint button. setCaption is a vtable method on
 * GUI::Button (vtable _ZTVN3GUI6ButtonE +0x38, slot 12 = code offset
 * +0x30; the R_ARM_ABS32 reloc at _ZTV+0x38 points at it), verified
 * by disassembly: (this, caption string, Text alignment enum,
 * anchor string, bool) — r0=this, r1=&caption, r2=align, r3=&anchor,
 * stack=bool. The canonical call pattern is
 * GUI::OptionsView::setCaptionAndResize (0x12d4b1b), which calls it
 * virtually with bool=false. The alignment enum is passed through
 * numeric_cast<int, Alignment::Text> (0x11c7e01, trivial for any
 * non-negative value), so 0 is safe; for an empty caption the
 * alignment is visually irrelevant. The anchor for blueprint parts
 * is "captionAnchorBPparts_mc". Called directly by address via
 * resolve_sym2 (the vtable entry IS this function, confirmed by the
 * reloc) — no vtable indirection needed. The quantity display is
 * NOT touched: the values already show since v9 (user-confirmed).
 * The proper caption (part name) is deliberately NOT set — removal
 * only, as the user asked.
 *
 * v12 — setCaptionOnAnchor + setCaptionVisible (user approved
 * 2026-12-10 14:44). The v11 phone test proved setCaption("") is NOT
 * enough: the v11 log (wave1_5_l4j2.log line 6936) shows
 * "caption cleared (3 button(s))" yet the screenshot still shows
 * LOREM overlapping the values. Root cause, verified by disassembly
 * of setCaption (0x11c7c8d): it does NOT write text natively — it
 * builds 4 GFx::Values (text, alignment, anchor, bool) and invokes
 * the ActionScript method "setCaptionAndResize" on the button clip
 * (vtable +0x1c). The AS side ignores an empty caption, so the movie
 * default "LOREM" stays.
 * GUI::BaseMenuItem::setCaptionOnAnchor (0x11c8781, vtable +0xf0,
 * code offset; _ZTV+0xf8) is the DIRECT native path, no AS
 * mediation: getNestedMember(anchor) on the button clip, then
 * getNestedMember/AttachMovie(nested) on the anchor, then
 * getNestedMember("field_txt") and vtable +0x98 SetText(text)
 * (fallback: "caption_mc" -> "field_txt" -> SetText). Parameter
 * order verified by disassembly (the 1st string is used ONLY as a
 * member NAME in getNestedMember, the 2nd ONLY as a member NAME in
 * getNestedMember + AttachMovie, the 3rd ONLY as TEXT in the +0x98
 * SetText calls; the intermediate literals resolve to "enabled",
 * "mouseEnabled", "mouseChildren" on the anchor and "field_txt",
 * "selectable" on the nested member). So the call is
 * setCaptionOnAnchor(button, "captionAnchorBPparts_mc",
 * "captionBPparts", "") — the 2nd argument is the library symbol to
 * attach, NOT visible text, so the anchor name can never leak on
 * screen. SWF proof (menb.gfx extracted from game.jet): sprite 4683
 * is the button; "captionAnchorBPparts_mc" is charid 1375, an EMPTY
 * sprite (ShowFrame only) — the caption text lives in the exported
 * library symbol "captionBPparts" (charid 4894), which contains
 * exactly one child: EditText "field_txt" (charid 4893). The anchor
 * is empty in the SWF, so at runtime the caption clip is attached
 * into it (by AS at construction, or by this call's AttachMovie
 * fallback) — either way the +0x98 SetText("") clears its field.
 * No virtual call sites for vtable +0xf0 exist anywhere in .text
 * (full streaming scan: 0 sites; setCaptionOnAnchor and
 * setCaptionVisible are never called by the game), so there is no
 * in-game caller to copy — the argument values come from the SWF
 * structure above. Safeguard: GUI::BaseMenuItem::setCaptionVisible
 * (0x11c7e59, _ZTV+0xe4) invokes AS "setCaptionVisible"(bool,
 * anchor); called with (false, "captionAnchorBPparts_mc") AFTER the
 * anchor call it hides the caption anchor regardless of its text.
 * Hiding the anchor only hides the caption text — the quantities
 * live in the button's own "field_txt" (2nd vector), the icons in
 * "iconAnchorBPpart_mc", so neither is touched. v11's setCaption("")
 * call is KEPT (proven safe). */
static uintptr_t g_bp_icons_tramp = 0;  // trampoline: EquipmentNavigationView::setBlueprintIcons
static uintptr_t g_bp_set_caption = 0;  // GUI::BaseMenuItem::setCaption (v11, direct call)
static uintptr_t g_bp_set_caption_on_anchor = 0;  // GUI::BaseMenuItem::setCaptionOnAnchor (v12)
static uintptr_t g_bp_set_caption_visible = 0;  // GUI::BaseMenuItem::setCaptionVisible (v12 safeguard)
static uint32_t g_bp_icons_logged_parts = 0xffffffffu, g_bp_icons_logged_buttons = 0xffffffffu;
static uint32_t g_bp_caption_cleared_buttons = 0xffffffffu;  // v11 log throttle
static uint32_t g_bp_caption_anchor_buttons = 0xffffffffu;  // v12 log throttle
static uint32_t g_bp_caption_hidden_buttons = 0xffffffffu;  // v12 log throttle
static uint32_t g_bp_quantities_reread_buttons = 0xffffffffu;  // v38.96 item2 log throttle

/* void GUI::EquipmentNavigationView::setBlueprintIcons(BlueprintPartDisplay) */
static void BpIconsHook(uintptr_t view, uintptr_t display)
{
    const uintptr_t pbegin = display ? *(uintptr_t*)display : 0;
    const uintptr_t pend = display ? *(uintptr_t*)(display + 4) : 0;
    const uintptr_t parts = (pend > pbegin && pend - pbegin < 0x20 * 64) ? (pend - pbegin) / 0x20 : 0;
    const uintptr_t bbegin = view ? *(uintptr_t*)(view + 0x130) : 0;
    const uintptr_t bend = view ? *(uintptr_t*)(view + 0x130 + 4) : 0;
    const uintptr_t buttons = (bend > bbegin && bend - bbegin < 4 * 64) ? (bend - bbegin) / 4 : 0;
    if (parts != g_bp_icons_logged_parts || buttons != g_bp_icons_logged_buttons) {
        g_bp_icons_logged_parts = (uint32_t)parts;
        g_bp_icons_logged_buttons = (uint32_t)buttons;
        glog("blueprint icons: setBlueprintIcons called (%lu part(s), %lu button(s))",
             (unsigned long)parts, (unsigned long)buttons);
    }
    using SetIconsFn = void (*)(uintptr_t, uintptr_t);
    ((SetIconsFn)g_bp_icons_tramp)(view, display);
    /* v11: clear the "LOREM" caption on each blueprint button. The
     * caption is the movie default text (game.jet) — the game never
     * writes it, so it is cleared here. The values (quantities) are
     * NOT touched. */
    if (g_bp_set_caption && buttons > 0) {
        const std::string empty;
        const std::string anchor("captionAnchorBPparts_mc");
        using SetCaptionFn = void (*)(uintptr_t, const std::string&, uint32_t, const std::string&, bool);
        for (uintptr_t p = bbegin; p < bend; p += 4) {
            const uintptr_t button = *(uintptr_t*)p;
            if (!button) continue;
            ((SetCaptionFn)g_bp_set_caption)(button, empty, 0, anchor, false);
        }
        if (buttons != g_bp_caption_cleared_buttons) {
            g_bp_caption_cleared_buttons = (uint32_t)buttons;
            glog("blueprint icons: caption cleared (%lu button(s))", (unsigned long)buttons);
        }
    }
    /* v12: clear the "LOREM" caption DIRECTLY in the movie, bypassing
     * the ActionScript setCaptionAndResize that ignored v11's empty
     * string. setCaptionOnAnchor(button, anchor, nested, text):
     * 1st = anchor NAME ("captionAnchorBPparts_mc"), 2nd = nested
     * library-symbol NAME ("captionBPparts" — the clip whose
     * "field_txt" holds the visible text), 3rd = TEXT (""). The
     * anchor is empty in the SWF, so the clip is either already
     * attached there (found by getNestedMember) or attached by this
     * call's AttachMovie fallback — either way its field_txt gets
     * SetText(""). The values (quantities) are NOT touched. */
    if (g_bp_set_caption_on_anchor && buttons > 0) {
        const std::string empty;
        const std::string anchor("captionAnchorBPparts_mc");
        const std::string nested("captionBPparts");
        using SetCaptionOnAnchorFn = void (*)(uintptr_t, const std::string&, const std::string&, const std::string&);
        for (uintptr_t p = bbegin; p < bend; p += 4) {
            const uintptr_t button = *(uintptr_t*)p;
            if (!button) continue;
            ((SetCaptionOnAnchorFn)g_bp_set_caption_on_anchor)(button, anchor, nested, empty);
        }
        if (buttons != g_bp_caption_anchor_buttons) {
            g_bp_caption_anchor_buttons = (uint32_t)buttons;
            glog("blueprint icons: caption cleared via anchor (%lu button(s))", (unsigned long)buttons);
        }
    }
    /* v12 safeguard: hide the caption anchor outright, so the LOREM
     * text cannot show even if the anchor call above did not take
     * (e.g. the clip was not attached yet). Only the caption text
     * lives in that anchor — quantities and icons are elsewhere. */
    if (g_bp_set_caption_visible && buttons > 0) {
        const std::string anchor("captionAnchorBPparts_mc");
        using SetCaptionVisibleFn = void (*)(uintptr_t, bool, const std::string&);
        for (uintptr_t p = bbegin; p < bend; p += 4) {
            const uintptr_t button = *(uintptr_t*)p;
            if (!button) continue;
            ((SetCaptionVisibleFn)g_bp_set_caption_visible)(button, false, anchor);
        }
        if (buttons != g_bp_caption_hidden_buttons) {
            g_bp_caption_hidden_buttons = (uint32_t)buttons;
            glog("blueprint icons: caption hidden via anchor (%lu button(s))", (unsigned long)buttons);
        }
    }
    /* v38.96 item2 (quantidades somem apos missao): na volta de
     * missao o clipe "captionBPparts" ja nao esta na ancora, e o
     * setCaptionOnAnchor acima cai no reserva do proprio botao
     * ("caption_mc"."field_txt"), gravando "" por cima da
     * quantidade de todos os planos ate reiniciar. Correcao
     * portada a mao da ponte (testada la, nao no 32 bits): correr
     * o original mais uma vez no fim; ele regrava icones/cores/
     * quantidades e nao toca na ancora da legenda (LOREM e so o
     * texto padrao do filme, ja limpo/escondido acima).
     * Argumento sobrevive, provado no binario pristino
     * (setBlueprintIcons 0x12fc3c0, 1368 B): display (r1) e
     * guardado em [sp,#0x10] e so LIDO ([r1]/[r1+4] e elementos
     * via r6=[sp,#0x10]); nenhum store via r6 (display) nem via
     * r8 (view) em toda a funcao; frees sao de strings locais.
     * Logo a 2a chamada e idempotente: mesmos valores escritos,
     * sem append a vetores nem contadores. Sem save/pecas/
     * recompensas: e so a tela reler as quantidades. */
    if (buttons > 0 && g_bp_icons_tramp) {
        ((SetIconsFn)g_bp_icons_tramp)(view, display);
        if (buttons != g_bp_quantities_reread_buttons) {
            g_bp_quantities_reread_buttons = (uint32_t)buttons;
            glog("blueprint icons: quantidades relidas v38.96 (%lu button(s), sem LOREM)",
                 (unsigned long)buttons);
        }
    }
}

static void InstallBlueprintIcons()
{
    /* v11: GUI::BaseMenuItem::setCaption — clears the "LOREM" caption.
     * Resolved by name (direct call; the Button vtable slot +0x30 IS
     * this function, confirmed by the R_ARM_ABS32 reloc at _ZTV+0x38).
     * The icons hook still installs if this is missing (fail-open:
     * icons keep working, only the caption clearing is skipped). */
    g_bp_set_caption = resolve_sym2("_ZN3GUI12BaseMenuItem10setCaptionERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS_9Alignment4TextES9_b");
    if (!g_bp_set_caption)
        glog("blueprint icons: setCaption not found, LOREM caption stays");
    /* v12: GUI::BaseMenuItem::setCaptionOnAnchor — direct native
     * caption clear, bypassing the ActionScript setCaptionAndResize
     * that ignored v11's empty string. (this, anchor, nested, text);
     * fail-open: the icons hook still installs if this is missing. */
    g_bp_set_caption_on_anchor = resolve_sym2("_ZN3GUI12BaseMenuItem18setCaptionOnAnchorERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEES9_S9_");
    if (!g_bp_set_caption_on_anchor)
        glog("blueprint icons: setCaptionOnAnchor not found, anchor caption stays");
    /* v12 safeguard: GUI::BaseMenuItem::setCaptionVisible — hides the
     * caption anchor outright (AS "setCaptionVisible"(bool, anchor));
     * fail-open as well. */
    g_bp_set_caption_visible = resolve_sym2("_ZN3GUI12BaseMenuItem17setCaptionVisibleEbRKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE");
    if (!g_bp_set_caption_visible)
        glog("blueprint icons: setCaptionVisible not found, anchor hide skipped");
    const uintptr_t fn = resolve_sym2("_ZN3GUI23EquipmentNavigationView17setBlueprintIconsE20BlueprintPartDisplay") & ~1u;
    if (!fn) {
        glog("blueprint icons: setBlueprintIcons not found, hangar blueprint icons stay as the game sets them");
        return;
    }
    /* push.w {r4-r11,lr}; add r7,sp,#12; sub sp,#4 (position independent) */
    static const uint16_t kHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
    if (check_hook(fn, kHead, 4, 0) != 1) {
        glog("blueprint icons: setBlueprintIcons code not as expected, icons hook not installed");
        return;
    }
    g_bp_icons_tramp = make_trampoline(fn, 8);
    if (!g_bp_icons_tramp || !install_hook_stub(fn, (uintptr_t)&BpIconsHook, "blueprints::setBlueprintIcons")) {
        g_bp_icons_tramp = 0;
        glog("blueprint icons: hook install failed, hangar blueprint icons stay as the game sets them");
        return;
    }
    glog("blueprint icons: setBlueprintIcons hooked (direct, 0x%08lx)", (unsigned long)fn);
}

void InstallBlueprintDrops()
{
    InstallBlueprintIcons();  /* v10: independent of the drops symbols */
    if (!kBBlueprintDrops) return;
    g_bp_serialize = resolve_sym2("_ZNK8protobuf11MessageLite17SerializeToStringEPNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE");
    g_bp_parse = resolve_sym2("_ZN8protobuf11MessageLite14ParseFromArrayEPKvi");
    g_bp_reward_part = resolve_sym2("_ZN11progression14MissionService19rewardBlueprintPartERN7network5model10CollectionES4_S4_j");
    if (!g_bp_serialize || !g_bp_parse || !g_bp_reward_part) {
        glog("blueprint drops: symbols not found, missions drop no blueprint parts");
        g_bp_serialize = 0;
        return;
    }
    for (const BlueprintPartDrop& d : kBlueprintPartDrops) g_bp_table[d.uid] = &d;
    glog("blueprint drops: missions drop the parts of unfinished blueprints (%zu part kinds); v38.90 pecas so em contrato normal reconhecido (freelance/distress/chefe/explore/evento/tutorial/historia sem pecas nem ouro, selados zero), foco automatico mais fraca das 11 so quando o uniforme cairia numa das 11, lambda Facil0.8/As1.0/Veterano1.2, ouro so As/Veterano, selo zero campo7 tambem fora das 11", g_bp_table.size());
}

/* ================================================================== */
/* Contracts (contracts.cpp)                                           */
/* ================================================================== */

static constexpr uintptr_t kCtCollectionEmbedded = 0x10;
static constexpr uintptr_t kCtEmbeddedMissions = 0x80;
static constexpr uintptr_t kCtMissionHasBits = 0x08;
static constexpr uintptr_t kCtMissionHasProgressionEvent = 0x80000;
static constexpr uintptr_t kCtMissionLocation = 0x54;
static constexpr uintptr_t kCtMissionType = 0x84;
static constexpr uintptr_t kCtMissionRewards = 0x68;
static constexpr uintptr_t kCtPossibleReward = 0x10;
static constexpr uintptr_t kCtRewardXp = 0x50;
static constexpr uintptr_t kCtLocationId = 0x10;
static constexpr uintptr_t kCtRefUid = 0x10;
static constexpr uintptr_t kCtDataId = 0x10;
static constexpr uintptr_t kCtDataName = 0x24;
static constexpr uintptr_t kCtProgressionRewards = 0x38;
static constexpr uintptr_t kCtRewardLocations = 0xcc;
static constexpr uintptr_t kCtRewardExplorable = 0xdc;
static constexpr uintptr_t kCtPlayerLocations = 0x88;
static constexpr uintptr_t kCtLocationSets = 0xd0;
static constexpr uintptr_t kCtSetHasBits = 0x08;
static constexpr uintptr_t kCtSetHasTemplate = 0x10;
static constexpr uintptr_t kCtSetTemplate = 0x28;
static constexpr uintptr_t kCtTemplateType = 0x88;
static constexpr uintptr_t kCtServiceData = 0x04;
static constexpr uintptr_t kCtRacePirates = 4;

static uintptr_t g_ct_explore_tramp = 0;  // trampoline: MissionService::createExplore(Collection&, const Player&)
static uintptr_t g_ct_create = 0;
static uintptr_t g_ct_progression = 0;
static uintptr_t g_ct_message_for_ref = 0;
static uintptr_t g_ct_has_events = 0;
static uintptr_t g_ct_player_levels = 0;
static constexpr uintptr_t kCtPlayerXp = 0x110;
static constexpr uintptr_t kCtLevelRequiredXp = 0x4c;
static std::mt19937 g_ct_rng(static_cast<uint32_t>(time(nullptr)));
static std::unordered_set<std::string> g_ct_last;  // locations that had a contract after the last round

static std::string CtLower(std::string s)
{
    for (char& ch : s) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    return s;
}

/* CM01_Default, FM04_Sprint, DC02_Clean Up ...; not the premium (story) or test sets. */
static bool CtIsContractName(const std::string& name)
{
    if (name.size() < 4) return false;
    const bool prefix = (name.compare(0, 2, "CM") == 0 || name.compare(0, 2, "FM") == 0 || name.compare(0, 2, "DC") == 0) &&
                        isdigit(static_cast<unsigned char>(name[2])) && isdigit(static_cast<unsigned char>(name[3]));
    const std::string low = CtLower(name);
    return prefix && low.find("premium") == std::string::npos && low.find("test") == std::string::npos;
}

/* XP for a contract without a story mission: kContractXpPercent % of the XP between the player's current
 * level and the next. (Defined in the bridge; ContractXp does not call it — kept verbatim.) */
static int CtLevelXp(uintptr_t data, uintptr_t player)
{
    if (!g_ct_player_levels || !player) return 1;
    uint32_t out[2] = {0, 0};
    using PlayerLevelsFn = void (*)(uint32_t*, uintptr_t);
    ((PlayerLevelsFn)g_ct_player_levels)(out, data);
    const uintptr_t field = out[0], coll = out[1];
    const int64_t xp = static_cast<int32_t>(*(uint32_t*)(player + kCtPlayerXp));
    int64_t current = 0, next = -1;
    const uintptr_t items = field ? *(uintptr_t*)(field) : 0, count = field ? *(uintptr_t*)(field + 4) : 0;
    using MessageForRefFn = uintptr_t (*)(uintptr_t, uintptr_t);
    for (uintptr_t i = 0; items && coll && i < count && i < 512; i++) {
        const uintptr_t level = ((MessageForRefFn)g_ct_message_for_ref)(coll, *(uintptr_t*)(items + 4 * i));
        if (!level) continue;
        const int64_t required = static_cast<int32_t>(*(uint32_t*)(level + kCtLevelRequiredXp));
        if (required <= xp) current = std::max(current, required);
        else if (next < 0 || required < next) next = required;
    }
    if (next < 0) return 1;  // highest level
    return static_cast<int>(std::max<int64_t>(1, (next - current) * kBContractXpPercent / 100));
}

/* XP of the story mission(s) on the map (missions with a progression event): the highest reward xp. */
static int CtStoryXp(uintptr_t missions)
{
    int best = 0;
    const uintptr_t embedded = *(uintptr_t*)(missions + kCtCollectionEmbedded);
    if (!embedded) return 0;
    const uintptr_t items = *(uintptr_t*)(embedded + kCtEmbeddedMissions), count = *(uintptr_t*)(embedded + kCtEmbeddedMissions + 4);
    for (uintptr_t i = 0; items && i < count && i < 1024; i++) {
        const uintptr_t m = *(uintptr_t*)(items + 4 * i);
        if (!m || !(*(uint32_t*)(m + kCtMissionHasBits) & kCtMissionHasProgressionEvent)) continue;
        const uintptr_t rewards = *(uintptr_t*)(m + kCtMissionRewards), n = *(uintptr_t*)(m + kCtMissionRewards + 4);
        for (uintptr_t r = 0; rewards && r < n && r < 16; r++) {
            const uintptr_t pr = *(uintptr_t*)(rewards + 4 * r);
            const uintptr_t reward = pr ? *(uintptr_t*)(pr + kCtPossibleReward) : 0;
            if (reward) best = std::max(best, static_cast<int>(*(uint32_t*)(reward + kCtRewardXp)));
        }
    }
    return best;
}

static constexpr int kCtMinStoryXp = 150;

static int CtContractXp(uintptr_t data, uintptr_t player, uintptr_t missions, int* story_out)
{
    if (kBContractXpPercent <= 0) return 0;
    const int story = CtStoryXp(missions);
    *story_out = story;
    // Story steps give 150 to 7600 XP; a story mission with less (0 while the next step is a boss that
    // still waits for its informants) counts as the smallest step.
    (void)data;
    (void)player;
    return std::max(1, std::max(story, kCtMinStoryXp) * kBContractXpPercent / 100);
}

struct CtCandidate {
    uint32_t set_uid, mission_uid;
    std::string name;
    uint32_t type;  // 1 grind, 3 freelance, 6 distress call
};

/* v32 createExplore deadlock assert (read-only): a boss held for its
 * informants + a tutorial active + no available contract (proto
 * type 1) or tutorial (proto type 4) mission to play is the v24-v29
 * deadlock; log it by name at generation time. Never writes state. */
static void CtAssertNoDeadlock(uintptr_t missions)
{
    if (g_inf_held.empty() || !g_p116_tutorial_active || !missions)
        return;
    unsigned path = 0;
    if (const uintptr_t embedded = *(uintptr_t*)(missions + kCtCollectionEmbedded)) {
        const uintptr_t items = *(uintptr_t*)(embedded + kCtEmbeddedMissions),
                        count = *(uintptr_t*)(embedded + kCtEmbeddedMissions + 4);
        for (uintptr_t i = 0; items && i < count && i < 4096; i++) {
            const uintptr_t m = *(uintptr_t*)(items + 4 * i);
            if (!m) continue;
            const uint32_t type = *(uint32_t*)(m + kCtMissionType);
            const uint32_t state = *(uint32_t*)(m + 0x7c);
            if (state == 1 && (type == 1 || type == 4)) path++;
        }
    }
    if (path)
        glog("contracts: assert ok: %zu boss mission(s) held, tutorial "
             "%u active, %u contract/tutorial mission(s) available",
             g_inf_held.size(), g_p116_tutorial_active, path);
    else
        glog("contracts: ASSERT FAILED deadlock: %zu boss mission(s) "
             "held, tutorial %u active, no contract/tutorial mission "
             "available",
             g_inf_held.size(), g_p116_tutorial_active);
}


/* v38.92: CE activado dentro de contrato CM normal (ver bloco CE
 * junto a CtRewriteContract). Historico: v38.26 standalone dev
 * crashou, v38.27 desligou, sonda v38.91 phone-proven resolve=1. */

/* void MissionService::createExplore(network::model::Collection&, const network::model::Player&) */
static void CtCreateExploreHook(uintptr_t service, uintptr_t missions, uintptr_t player)
{
    using ExploreFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    ((ExploreFn)g_ct_explore_tramp)(service, missions, player);
    InformantsGateBosses(service, missions, player);  // informants.cpp: boss missions wait for their informants
    EventsAfterMissions(service, missions, player);  // events.cpp: challenge missions + season state
    {
        /* v38.24: +15% xp sweep before any briefing (in-save
         * contract/event/boss/tutorial missions included; contracts
         * created below and event missions above are born boosted,
         * pattern/marker prevents double-apply). */
        const int prog_xp = static_cast<int>(*(uint32_t*)(player + 0xd0));
        if (prog_xp >= 0 && prog_xp <= 50) g_ct_prog = prog_xp;
        XpBoostSweep(missions, prog_xp < 0 ? 0 : prog_xp, EvPlayerId(player));
    }
    if (!kBExtraContracts || kBContractsOnMap <= 0) {
        BlueprintDropsAfterMissions(missions);  // blueprint_drops.cpp: blueprint parts in the rewards
        CtAssertNoDeadlock(missions);  // v32 read-only assert
        return;
    }

    const uintptr_t data = *(uintptr_t*)(service + kCtServiceData);
    const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;  // StaticGameData: proto::Collection*
    using ProgressionFn = uintptr_t (*)(uintptr_t);
    const uintptr_t progression = data ? ((ProgressionFn)g_ct_progression)(data) : 0;
    if (!proto || !progression) {
        BlueprintDropsAfterMissions(missions);
        CtAssertNoDeadlock(missions);  // v32 read-only assert
        return;
    }

    // Locations that already have a contract (not counting story missions).
    std::unordered_set<std::string> taken;
    if (const uintptr_t embedded = *(uintptr_t*)(missions + kCtCollectionEmbedded)) {
        const uintptr_t items = *(uintptr_t*)(embedded + kCtEmbeddedMissions), count = *(uintptr_t*)(embedded + kCtEmbeddedMissions + 4);
        for (uintptr_t i = 0; items && i < count; i++) {
            const uintptr_t m = *(uintptr_t*)(items + 4 * i);
            const uint32_t type = m ? *(uint32_t*)(m + kCtMissionType) : 0;
            if (!(type == 1 || type == 3 || type == 6)) continue;
            if (*(uint32_t*)(m + kCtMissionHasBits) & kCtMissionHasProgressionEvent) continue;
            if (const uintptr_t loc = *(uintptr_t*)(m + kCtMissionLocation)) taken.insert(ReadStdString(*(uintptr_t*)(loc + kCtLocationId)));
        }
    }

    struct CtPlace {
        uint32_t uid;
        std::string id, name;
        std::vector<CtCandidate> sets;
        bool ce_unlocked = false;  // v38.94: exploravel ganha (ver abaixo)
    };
    std::vector<CtPlace> places;  // unlocked locations with contract sets
    const uintptr_t rewards = *(uintptr_t*)(progression + kCtProgressionRewards);
    const uintptr_t reward_count = *(uintptr_t*)(progression + kCtProgressionRewards + 4);
    std::unordered_set<uint32_t> seen;
    // Only locations the player has unlocked (Player.locations, drawn without a lock on the map). A reward's
    // explorableLocations (Vh'Arus Tengs: the Anchorage Station hotspots) get the game's exploration missions
    // but stay locked until a story reward unlocks them; contracts there showed up in a locked system.
    /* v38.94 CE so em area desbloqueada (log wave1_26_3p86.log: CE01
     * Keith marcado em Trim_000_B_H2 - TheIcicles prog4, Joelmir nao
     * desbloqueou essa area e nao conseguiu jogar). Player.locations
     * NAO basta: contem os 3 hotspots TheIcicles e Geminus A_H2
     * (isLocationUnlocked do binario le so Player.locations+0x88).
     * O que falta nesses sistemas e a exploracao ganha: o hotspot
     * estar em explorableLocations (campo proto 5149938, offset
     * +0xdc provado no MergePartialFromCodedStream; locations
     * 9334089 = +0xcc) de um ProgressionReward cujos requiredEvents
     * o jogador ja tem (playerHasRequiredEvents, o mesmo teste que
     * gera os lugares). Prova cruzada prog4: exploraveis ganhos =
     * Lazuline x3, Anchorage x3, Phoenix B_H3, ForrestWonder H2,
     * Najaden A_H3 -- exactamente os 9 locais com missao explore
     * (tipo5) no log; TheIcicles so exploravel em
     * Trim_Helper_Boss_07_Killed, Geminus A_H2 so em PL03 Ulrus /
     * Helper02, nenhum ganho. Criterio CE (fail-closed): lugar em
     * Player.locations E hotspot exploravel ganho. Hotspot ambiguo
     * (ForrestWonder H1/H3: sistema exploravel em H2, hotspot nao)
     * nao marca. Contratos normais nesses lugares intactos. */
    std::unordered_set<std::string> unlocked;
    std::unordered_set<std::string> explorable;  // v38.94 ids exploraveis ganhos
    {
        const uintptr_t ul = *(uintptr_t*)(player + kCtPlayerLocations), un = *(uintptr_t*)(player + kCtPlayerLocations + 4);
        for (uintptr_t i = 0; ul && i < un && i < 1024; i++) unlocked.insert(ReadStdString(*(uintptr_t*)(ul + 4 * i)));
    }
    using MessageForRefFn = uintptr_t (*)(uintptr_t, uintptr_t);
    using HasEventsFn = uint32_t (*)(uintptr_t, uintptr_t, uintptr_t);
    for (uintptr_t r = 0; rewards && r < reward_count && r < 4096; r++) {
        const uintptr_t reward = ((MessageForRefFn)g_ct_message_for_ref)(proto, *(uintptr_t*)(rewards + 4 * r));
        if (!reward || ((HasEventsFn)g_ct_has_events)(service, player, reward) != 1) continue;
        {   /* v38.94: exploraveis ganhos deste reward (sem o dedup
             * seen dos lugares: um hotspot pode vir primeiro por
             * locations noutro reward e so depois exploravel). */
            const uintptr_t elocs = *(uintptr_t*)(reward + kCtRewardExplorable),
                            ecount = *(uintptr_t*)(reward + kCtRewardExplorable + 4);
            for (uintptr_t l = 0; elocs && l < ecount && l < 256; l++) {
                const uintptr_t loc_ref = *(uintptr_t*)(elocs + 4 * l);
                const uintptr_t location = loc_ref ? ((MessageForRefFn)g_ct_message_for_ref)(proto, loc_ref) : 0;
                if (location) explorable.insert(ReadStdString(*(uintptr_t*)(location + kCtDataId)));
            }
        }
        for (const uintptr_t field : {kCtRewardLocations, kCtRewardExplorable}) {
        const uintptr_t locs = *(uintptr_t*)(reward + field), loc_count = *(uintptr_t*)(reward + field + 4);
        for (uintptr_t l = 0; locs && l < loc_count && l < 256; l++) {
            const uintptr_t loc_ref = *(uintptr_t*)(locs + 4 * l);
            const uintptr_t loc_uid = loc_ref ? *(uint32_t*)(loc_ref + kCtRefUid) : 0;
            if (!loc_uid || !seen.insert(loc_uid).second) continue;
            const uintptr_t location = ((MessageForRefFn)g_ct_message_for_ref)(proto, loc_ref);
            if (!location) continue;
            CtPlace place{loc_uid, ReadStdString(*(uintptr_t*)(location + kCtDataId)), ReadStdString(*(uintptr_t*)(location + kCtDataName)), {}};
            if (place.name.compare(0, 2, "z ") == 0 || !unlocked.count(place.id)) continue;
            const uintptr_t refs = *(uintptr_t*)(location + kCtLocationSets), set_count = *(uintptr_t*)(location + kCtLocationSets + 4);
            for (uintptr_t s = 0; refs && s < set_count && s < 256; s++) {
                const uintptr_t set_ref = *(uintptr_t*)(refs + 4 * s);
                const uintptr_t set = set_ref ? ((MessageForRefFn)g_ct_message_for_ref)(proto, set_ref) : 0;
                if (!set || !(*(uint32_t*)(set + kCtSetHasBits) & kCtSetHasTemplate)) continue;
                const uintptr_t tmpl_ref = *(uintptr_t*)(set + kCtSetTemplate);
                const std::string name = ReadStdString(*(uintptr_t*)(set + kCtDataName));
                if (!tmpl_ref || !CtIsContractName(name)) continue;
                const uintptr_t tmpl = ((MessageForRefFn)g_ct_message_for_ref)(proto, tmpl_ref);
                const uint32_t type = tmpl ? *(uint32_t*)(tmpl + kCtTemplateType) : 0;
                if (type == 1 || type == 3 || type == 6)
                    place.sets.push_back({*(uint32_t*)(set_ref + kCtRefUid), *(uint32_t*)(tmpl_ref + kCtRefUid), name, type});
            }
            if (!place.sets.empty()) places.push_back(std::move(place));
        }
        }
    }

    for (CtPlace& p : places) p.ce_unlocked = explorable.count(p.id) != 0;  // v38.94

    /* v36 original contracts: up to maxContracts (5, later 3) on the
     * map, tier bands A-D by ContractProgLevel vs target level, budget
     * costs A32/B15/C10/D0 against ContractBudgetGrowCap. NAO-original
     * lacunas: budget formula and slot chance order were server-side;
     * slots use B,A,C,D,B within budget. 8h reset not implemented. */
    const int prog = static_cast<int>(*(uint32_t*)(player + 0xd0));
    if (prog >= 0 && prog <= 50) g_ct_prog = prog;
    const CtProgRow& row = CtRow(g_ct_prog < 0 ? prog : g_ct_prog);
    g_ct_chosen = 1;  // default Medium until Mission Info says otherwise
    int have = 0;
    for (const CtPlace& p : places) have += taken.count(p.id) ? 1 : 0;
    const int room = std::max(1, static_cast<int>(places.size()) - 1);
    const int target = std::min(row.max_contracts, room);
    std::vector<const CtPlace*> fresh, finished;
    for (const CtPlace& p : places) {
        if (taken.count(p.id)) continue;
        (g_ct_last.count(p.id) ? finished : fresh).push_back(&p);
    }
    std::shuffle(fresh.begin(), fresh.end(), g_ct_rng);
    std::shuffle(finished.begin(), finished.end(), g_ct_rng);
    fresh.insert(fresh.end(), finished.begin(), finished.end());

    static constexpr int kCtSlotBand[5] = {1, 0, 2, 3, 1};  // B,A,C,D,B NAO-original order
    std::string made;
    int created = 0;
    int budget_spent = 0;
    std::unordered_set<std::string> now = taken;
    uint32_t ml[4];  // progression::MissionService::MissionLocation
    const bool informant = InformantsWaiting();
    /* v38.92 CE 1/ronda alternando: CE ja no mapa (campo8 do save,
     * relaunch incluido) ocupa o slot, nao duplica nem avanca. */
    int ce_on_map = 0;
    std::string ce_on_map_loc;
    if (const uintptr_t embedded = *(uintptr_t*)(missions + kCtCollectionEmbedded)) {
        const uintptr_t items = *(uintptr_t*)(embedded + kCtEmbeddedMissions),
                        count = *(uintptr_t*)(embedded + kCtEmbeddedMissions + 4);
        for (uintptr_t i = 0; items && i < count && i < 4096 && !ce_on_map; i++) {
            const uintptr_t m = *(uintptr_t*)(items + 4 * i);
            ce_on_map = CeMissionEvent(m);
            if (ce_on_map && m) {
                if (const uintptr_t loc = *(uintptr_t*)(m + kCtMissionLocation))
                    ce_on_map_loc = ReadStdString(*(uintptr_t*)(loc + kCtLocationId));
            }
        }
    }
    int ce_want = ce_on_map ? 0 : CeNextEvent(player);
    int ce_marked = 0;
    int ce_locked_skipped = 0;  // v38.94 elegiveis so em area bloqueada
    std::string ce_locked_first;
    if (ce_on_map) {
        /* v38.94 contrato CE antigo (ex.: Keith TheIcicles da v38.93):
         * mantido como esta -- nao duplica, nao desmarca (reescrever
         * campo8 sem prova seria risco no save), alternancia ja
         * avancou quando foi marcado e nao se perde; sai do mapa
         * quando o contrato expirar/regenerar e a proxima marcacao
         * so acontece em area desbloqueada. */
        const bool old_unlocked = !ce_on_map_loc.empty() && explorable.count(ce_on_map_loc);
        glog("contracts: v38.94 CE0%d ja no mapa (campo8) em area %s, sem duplicar nem avancar alternancia%s",
             ce_on_map, old_unlocked ? "desbloqueada" : "bloqueada/antiga",
             old_unlocked ? "" : " (mantido ate expirar/regenerar, proxima marcacao so em area desbloqueada)");
    }
    if (ce_want) {
        /* v38.94: lugares desbloqueados com CM elegivel primeiro na
         * ronda, para o evento nao ficar dependente do sorteio dos
         * lugares (fail-closed continua se nenhum estiver livre). */
        std::stable_partition(fresh.begin(), fresh.end(), [ce_want](const CtPlace* p) {
            if (!p->ce_unlocked) return false;
            for (const CtCandidate& s : p->sets)
                if (s.type == 1 && s.name.compare(0, 2, "CM") == 0 &&
                    (CeTemplateMask(s.set_uid) & (ce_want == 1 ? 1 : 2)))
                    return true;
            return false;
        });
    }
    using CreateFn = uintptr_t (*)(uintptr_t, uintptr_t, int, int, const void*);
    for (const CtPlace* p : fresh) {
        if (have + created >= target) break;
        std::vector<const CtCandidate*> pool;
        /* v38.92: slot CE pendente prefere CM cujo template referencia
         * o CE (pool do censo); sem elegivel neste local, pool normal
         * e a marcacao tenta o proximo contrato da ronda.
         * v38.93 CORRECAO (log wave1_23_b3qb.log: 3 rondas sem
         * elegivel com CM08/CM02/CM03 gerados): a tabela kCeTemplates
         * guarda uids de TEMPLATE (tag6818789, f127698), mas o
         * candidato chama set_uid ao uid do template (ref da
         * localizacao f6897062 tipo8233502) e mission_uid ao uid do
         * MissionSet (ref f8435440 do template, ml[1] do create).
         * A v38.92 comparava mission_uid (MissionSet, 0 na tabela,
         * provado no pdb) e rejeitava todos os CM. Elegibilidade
         * compara set_uid (template). Nomes trocados historicos do
         * candidato nao mudam: ml[1]/ml[2] intactos. */
        /* v38.94: pool CE so em lugar desbloqueado (ce_unlocked);
         * elegivel em area bloqueada conta para o log fail-closed. */
        if (ce_want && !ce_marked && p->ce_unlocked) {
            for (const CtCandidate& s : p->sets)
                if (s.type == 1 && s.name.compare(0, 2, "CM") == 0 &&
                    (CeTemplateMask(s.set_uid) & (ce_want == 1 ? 1 : 2)))
                    pool.push_back(&s);
        } else if (ce_want && !ce_marked && !p->ce_unlocked)
            for (const CtCandidate& s : p->sets)
                if (s.type == 1 && s.name.compare(0, 2, "CM") == 0 &&
                    (CeTemplateMask(s.set_uid) & (ce_want == 1 ? 1 : 2))) {
                    ce_locked_skipped++;
                    if (ce_locked_first.empty()) ce_locked_first = p->name;
                    break;
                }
        if (pool.empty())
            for (const CtCandidate& s : p->sets)
                if (informant && s.name.compare(0, 2, "CM") == 0) pool.push_back(&s);
        if (pool.empty())
            for (const CtCandidate& s : p->sets) pool.push_back(&s);
        CtCandidate chosen = *pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(g_ct_rng)];
        int band = kCtSlotBand[(have + created) % 5];
        if (budget_spent + row.band_cost[band] > row.budget_cap) band = 3;  // D costs 0
        budget_spent += row.band_cost[band];
        const int target_level = row.band_level[band];
        const int amount = 3 * CtXpAmount(g_ct_prog, band, chosen.type, 1);  // creditos Medium x3 fim38
        const int xp_amount = CtXpAmount(g_ct_prog, band, chosen.type, 1);
        ml[0] = p->uid;
        ml[1] = chosen.mission_uid;
        ml[2] = chosen.set_uid;
        ml[3] = kCtRacePirates;
        const uintptr_t mission = ((CreateFn)g_ct_create)(service, missions, XpBoost5(xp_amount), 0, ml);  // xp v38.105 x4, credits na reescrita
        const int ce_this = (ce_want && !ce_marked && p->ce_unlocked && chosen.type == 1 &&
                             chosen.name.compare(0, 2, "CM") == 0 &&
                             (CeTemplateMask(chosen.set_uid) & (ce_want == 1 ? 1 : 2)))
                                ? ce_want : 0;  // v38.94 area desbloqueada obrigatoria
        bool rewritten = mission && CtRewriteContract(mission, g_ct_prog, band, chosen.type, target_level, ce_this);
        if (rewritten && ce_this && CeMissionEvent(mission) != ce_this) {
            /* Fail-closed: marcacao nao confirmada no campo8, tenta
             * reescrever sem CE; contrato normal fica, sem debitar. */
            glog("contracts: v38.94 CE0%d marcacao nao confirmada em %s, fail-closed sem evento", ce_this, chosen.name.c_str());
            rewritten = CtRewriteContract(mission, g_ct_prog, band, chosen.type, target_level, 0);
        } else if (rewritten && ce_this) {
            ce_marked = ce_this;
            const bool advanced = CeAdvanceEvent(player, ce_this);
            glog("contracts: v38.94 CE0%d %s marcado em contrato normal %s template %u at %s band %c area desbloqueada (exploravel ganha, campo8 uuid, campo9 recompensa Medium %d credits xp %d, sem informante neste contrato, alternancia %s proxima ronda CE0%d)",
                 ce_this, ce_this == 1 ? "Keith" : "Polysource", chosen.name.c_str(), chosen.set_uid, p->name.c_str(),
                 "ABCD"[band], amount, XpBoost5(xp_amount),
                 advanced ? "gravada" : "NAO gravada (marcador falhou, mapa campo8 impede duplicar)",
                 ce_this == 1 ? 2 : 1);
        }
        if (!rewritten)
            glog("contracts: ASSERT FAILED rewrite %s band %c target %d", chosen.name.c_str(),
                 "ABCD"[band], target_level);
        created++;
        now.insert(p->id);
        if (made.size() < 1500)
            made += (made.empty() ? "" : ", ") + chosen.name + " at " + p->name + " band " +
                    std::string(1, "ABCD"[band]) + " target " + std::to_string(target_level) +
                    " reward credits " + std::to_string(amount) +
                    " xp " + std::to_string(XpBoost5(xp_amount));
    }
    if (ce_want && !ce_marked)
        glog("contracts: v38.94 CE0%d sem contrato CM elegivel em area desbloqueada nesta ronda (%d lugar(es) elegivel(is) em area bloqueada ignorado(s)%s%s), fail-closed contrato normal sem evento, alternancia nao avanca",
             ce_want, ce_locked_skipped,
             ce_locked_first.empty() ? "" : ", primeiro ", ce_locked_first.c_str());
    g_ct_last = now;
    CtAssertNoDeadlock(missions);  // v32 read-only assert, after generation
    if (created)
        glog("contracts: %d new contract(s), %d on the map (prog %d, max %d, budget %d/%d "
             "NAO-original slot order), %zu locations with contracts: %s",
             created, have + created, g_ct_prog, row.max_contracts, budget_spent,
             row.budget_cap, places.size(), made.c_str());
    BlueprintDropsAfterMissions(missions);  // blueprint_drops.cpp: blueprint parts in the rewards
}


/* v36 Mission Info difficulty choice: updateLoot(view, difficulty)
 * runs on toggleEasy/Medium/Hard and on setMissionData. Capture the
 * choice; the original still renders buttons/loot natively. */
static uintptr_t g_ct_update_loot_tramp = 0;
static uintptr_t g_ct_set_mission_tramp = 0;
static uintptr_t g_mi_view = 0, g_mi_data = 0, g_mi_ctrl = 0;
static bool g_mi_refreshing = false;
static void CtUpdateLootHook(uintptr_t view, int difficulty)
{
    if (difficulty >= 0 && difficulty <= 2) {
        if (difficulty != g_ct_chosen)
            glog("contracts: Mission Info difficulty %d chosen", difficulty);
        g_ct_chosen = difficulty;
        if (g_power_ctx_active) g_power_factor_milli = PowerFactorMilli(difficulty);
    }
    using Fn = void (*)(uintptr_t, int);
    ((Fn)g_ct_update_loot_tramp)(view, difficulty);
    /* v38.4: recommended must follow the toggle like loot/informant:
     * re-run setMissionData (trampoline, guarded) so the combined bar
     * re-reads getRecommendedPowerRatingForMission at the new factor. */
    if (!g_mi_refreshing && g_power_ctx_active && g_ct_set_mission_tramp &&
        view == g_mi_view && g_mi_data && difficulty >= 0 && difficulty <= 2) {
        g_mi_refreshing = true;
        using SetFn = void (*)(uintptr_t, uintptr_t, uintptr_t, int);
        ((SetFn)g_ct_set_mission_tramp)(view, g_mi_data, g_mi_ctrl, difficulty);
        g_mi_refreshing = false;
        glog("power: Mission Info recommended atualizado dificuldade %d expected x%d/1000 (moderado NAO-original)",
             difficulty, g_power_factor_milli);
    }
}

/* v36 informant percentage UI: native function reads the premium
 * flattened attributes; for contract band targets return the orphan
 * original matrix value. Non-contract targets keep native behaviour. */
static void CtSetMissionDataHook(uintptr_t view, uintptr_t data_ptr, uintptr_t data_ctrl, int difficulty)
{
    if (difficulty >= 0 && difficulty <= 2) g_ct_chosen = difficulty;
    g_mi_view = view; g_mi_data = data_ptr; g_mi_ctrl = data_ctrl;
    /* Internal MissionData type +0x1c: 2/5 are the recommended-showing
     * difficulty-chosen types (doShowRecommendedPowerRating); boss is
     * a separate view and clears the context below. */
    const int internal_type = data_ptr ? static_cast<int>(*(uint32_t*)(data_ptr + 0x1c)) : -1;
    g_power_ctx_active = internal_type == 2 || internal_type == 5;
    g_power_factor_milli = g_power_ctx_active ? PowerFactorMilli(g_ct_chosen) : 1000;
    using Fn = void (*)(uintptr_t, uintptr_t, uintptr_t, int);
    ((Fn)g_ct_set_mission_tramp)(view, data_ptr, data_ctrl, difficulty);
}

/* v38.4: recommended (Mission Info + low-power popup read this pair;
 * combined bar, split=0) scaled by the chosen difficulty only while
 * a difficulty-chosen mission context is active. Required is a
 * separate function and stays (0,0) for non-boss: no new gate. */
static uintptr_t g_power_recommended_tramp = 0;
static void CtRecommendedHook(int* out, uintptr_t proxy, uintptr_t mission_id)
{
    using Fn = void (*)(int*, uintptr_t, uintptr_t);
    ((Fn)g_power_recommended_tramp)(out, proxy, mission_id);
    if (!out || !g_power_ctx_active || g_power_factor_milli == 1000) return;
    const int def0 = out[0], atk0 = out[1];
    out[0] = PowerScaleExpected(def0);
    out[1] = PowerScaleExpected(atk0);
    static int last_def = -1, last_atk = -1, last_factor = -1;
    if (out[0] != last_def || out[1] != last_atk || g_power_factor_milli != last_factor) {
        last_def = out[0]; last_atk = out[1]; last_factor = g_power_factor_milli;
        glog("power: recommended defesa %d->%d ataque %d->%d dificuldade %d x%d/1000 (moderado NAO-original, barra combinada)",
             def0, out[0], atk0, out[1], g_ct_chosen, g_power_factor_milli);
    }
}

static uintptr_t g_power_boss_info_tramp = 0;
static void CtBossInfoHook(uintptr_t view, uintptr_t data_ptr, uintptr_t data_ctrl, uintptr_t boss_data)
{
    p116_power_ctx_clear();  // boss: Medium expected, no difficulty scaling
    using Fn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
    ((Fn)g_power_boss_info_tramp)(view, data_ptr, data_ctrl, boss_data);
}

static uintptr_t g_ct_percent_tramp = 0;
static int CtPercentHook(uintptr_t proxy, int target, int difficulty)
{
    if (g_ct_prog >= 0) {
        const int percent = CtInformantPercent(g_ct_prog, target, difficulty);
        if (percent >= 0) return percent;
    }
    using Fn = int (*)(uintptr_t, int, int);
    return ((Fn)g_ct_percent_tramp)(proxy, target, difficulty);
}

/* v36 kill bounty: native setupKillBounty(ext, available, prog) reads
 * premium bounty values; override generator initial with the orphan
 * table value captured at contract Start (generator fields +0x3c
 * initial, +0x40 cap, +0x44 decrement step, +0x48 xscale=1.0,
 * +0x4c yscale, +0x50 counter, +0x54 accumulated).
 * v38.98 correcao (Joelmir aprovou 2026-12-17, sonda v38.97 log
 * wave1_33: available1615 prog6 ativo1 inicial4 teto1615
 * decremento5 yscale3230, 8 drops bruto0): formula nativa provada
 * no binario (generateNext 0x11449b8, calculateYScale 0x114dad4,
 * setupKillBounty 0x1143c24) e
 *   yscale = 2*available/inicial_nativo
 *   valor(k) = floor_passo(round(inicial*(1-k/yscale)))
 *              limitado a floor_passo(teto-acumulado), >=0
 * com passo=bountyCreditsDecrementStep (ConfigMissions, 5 nos
 * dados). Dois defeitos nossos: (1) o override trocava o inicial
 * 1(premium zerado, clamp)->4 sem recalcular yscale (3230 em vez
 * de 807.5); (2) passo5 arredonda inicial<5 para 0 sempre
 * (Facil/Medio cedo da tabela orfa 2-4), logo bounty recolhido 0.
 * Correcao sem economia nova: inicial da tabela orfa e teto
 * prometido (available/cap existentes) intactos; passo final 1
 * (adaptacao declarada: sem ela o teto e inalcancavel com os
 * iniciais originais) e yscale recalculado pela formula nativa
 * com o inicial final, yscale=2*teto/inicial, para a soma da
 * curva atingir o teto sem o passar (clamp do gerador+wrapper).
 * Fail-closed: inicial<=0 ou teto<=0 nao escreve passo/yscale. */
static uintptr_t g_ct_setup_bounty_tramp = 0;
extern "C" void p116_bounty_probe_setup(uintptr_t ext, int available, int prog,
                                        int ativo, int inicial_nativo,
                                        int teto_nativo, int decremento,
                                        uint32_t yscale_bits,
                                        int inicial_final, int teto_final,
                                        int decremento_final,
                                        uint32_t yscale_final_bits,
                                        int total_ext);
static void CtSetupBountyHook(uintptr_t ext, int available, int prog)
{
    using Fn = void (*)(uintptr_t, int, int);
    ((Fn)g_ct_setup_bounty_tramp)(ext, available, prog);
    /* Leitura fail-closed dos campos que o setup nativo acabou de
     * gravar; -999 se ext invalido. */
    const bool bp_ok = ext && !(ext & 3u);
    const int bp_ini_nat = bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x3c)) : -999;
    const int bp_cap_nat = bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x40)) : -999;
    const int bp_dec = bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x44)) : -999;
    const uint32_t bp_yscale = bp_ok ? *(uint32_t*)(ext + 0x4c) : 0;
    if (g_ct_bounty_initial > 0 && bp_ok) {
        *(uint32_t*)(ext + 0x3c) = static_cast<uint32_t>(g_ct_bounty_initial);
        if (g_ct_bounty_cap > 0) *(uint32_t*)(ext + 0x40) = static_cast<uint32_t>(g_ct_bounty_cap);
        const int teto_final = g_ct_bounty_cap > 0 ? g_ct_bounty_cap : available;
        if (teto_final > 0) {
            *(uint32_t*)(ext + 0x44) = 1u;  // passo final 1 (v38.98)
            const float yscale_final =
                2.0f * static_cast<float>(teto_final) /
                static_cast<float>(g_ct_bounty_initial);
            uint32_t yscale_bits = 0;
            memcpy(&yscale_bits, &yscale_final, 4);
            *(uint32_t*)(ext + 0x4c) = yscale_bits;
        }
        glog("contracts: kill bounty initial %d cap %d (available %d prog %d) "
             "v38.98 passo1 yscale=2*teto/inicial",
             g_ct_bounty_initial, g_ct_bounty_cap, available, prog);
    }
    p116_bounty_probe_setup(
        ext, available, prog, g_ct_bounty_initial > 0 ? 1 : 0, bp_ini_nat,
        bp_cap_nat, bp_dec, bp_yscale,
        bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x3c)) : -999,
        bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x40)) : -999,
        bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x44)) : -999,
        bp_ok ? *(uint32_t*)(ext + 0x4c) : 0,
        bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x58)) : -999);
}

void InstallContracts()
{
    const bool contracts = kBExtraContracts && kBContractsOnMap > 0;
    if (!contracts && !kBEvents) return;  // the wrapper also serves the events (events.cpp)
    const uintptr_t explore = resolve_sym2("_ZN11progression14MissionService13createExploreERN7network5model10CollectionERKNS2_6PlayerE") & ~1u;
    g_ct_create = resolve_sym2("_ZN11progression14MissionService6createERN7network5model10CollectionEiiRKNS0_15MissionLocationE");
    g_ct_progression = resolve_sym2("_ZNK14StaticGameData11progressionEv");
    g_ct_message_for_ref = resolve_sym2("_ZN5proto13messageForRefEPNS_10CollectionERKNS_9ObjectRefE");
    g_ct_player_levels = resolve_sym2("_ZNK14StaticGameData12playerLevelsEv");
    g_ct_has_events = resolve_sym2(
        "_ZN11progression11ServiceBase23playerHasRequiredEventsERKN7network5model6PlayerERKN5proto17ProgressionRewardE");
    // push.w {r4-r11,lr}; add r7,sp,#12; sub sp,#0x3c  (position independent, moved to the trampoline)
    static const uint16_t kHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb08f};
    const bool ok = explore && !(explore & 3) && g_ct_create && g_ct_progression && g_ct_message_for_ref && g_ct_has_events &&
                    check_hook(explore, kHead, 4, 0) == 1;
    if (!ok) {
        glog("contracts: MissionService code not as expected, no extra contracts");
        return;
    }
    g_ct_explore_tramp = make_trampoline(explore, 8);
    if (!g_ct_explore_tramp || !install_hook_stub(explore, (uintptr_t)&CtCreateExploreHook, "contracts::MissionService::createExplore")) {
        glog("contracts: MissionService code not as expected, no extra contracts");
        return;
    }
    g_ct_serialize = resolve_sym2("_ZNK8protobuf11MessageLite17SerializeToStringEPNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE");
    g_ct_parse = resolve_sym2("_ZN8protobuf11MessageLite14ParseFromArrayEPKvi");
    if (!g_ct_serialize || !g_ct_parse)
        glog("contracts: ASSERT FAILED protobuf symbols missing, contracts stay single-reward");
    {
        const uintptr_t fn = resolve_sym2("_ZN3GUI15MissionInfoView10updateLootEN17MissionDifficulty4EnumE") & ~1u;
        static const uint16_t kHeadLoot[] = {0xe92d, 0x41f0, 0xaf03, 0xb084};
        if (fn && !(fn & 3) && check_hook(fn, kHeadLoot, 4, 0) == 1 &&
            (g_ct_update_loot_tramp = make_trampoline(fn, 8)) &&
            install_hook_stub(fn, (uintptr_t)&CtUpdateLootHook, "contracts::MissionInfoView::updateLoot"))
            glog("contracts: Mission Info Easy/Medium/Hard choice captured");
        else
            glog("contracts: ASSERT FAILED updateLoot hook not installed");
    }
    {
        const uintptr_t fn = resolve_sym2("_ZN3GUI15MissionInfoView14setMissionDataENSt6__ndk110shared_ptrIK11MissionDataEEN17MissionDifficulty4EnumE") & ~1u;
        static const uint16_t kHeadSet[] = {0xe92d, 0x4ff0, 0xaf03, 0xb0b7};
        if (fn && !(fn & 3) && check_hook(fn, kHeadSet, 4, 0) == 1 &&
            (g_ct_set_mission_tramp = make_trampoline(fn, 8)) &&
            install_hook_stub(fn, (uintptr_t)&CtSetMissionDataHook, "contracts::MissionInfoView::setMissionData"))
            glog("contracts: Mission Info initial difficulty captured");
        else
            glog("contracts: ASSERT FAILED setMissionData hook not installed");
    }
    {
        const uintptr_t fn = resolve_sym2("_ZNK3GUI12MissionProxy35getRecommendedPowerRatingForMissionERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE") & ~1u;
        static const uint16_t kHeadRec[] = {0xb5f0, 0xaf03, 0xb083, 0x4604};
        if (fn && !(fn & 3) && check_hook(fn, kHeadRec, 4, 0) == 1 &&
            (g_power_recommended_tramp = make_trampoline(fn, 8)) &&
            install_hook_stub(fn, (uintptr_t)&CtRecommendedHook, "power::getRecommendedPowerRatingForMission"))
            glog("power: recommended por dificuldade E850 M1000 H1250 moderado NAO-original instalado");
        else
            glog("power: ASSERT FAILED getRecommendedPowerRatingForMission hook not installed");
    }
    {
        const uintptr_t fn = resolve_sym2("_ZN3GUI19BossMissionInfoView14setMissionDataENSt6__ndk110shared_ptrIK11MissionDataEEPK8BossData") & ~1u;
        static const uint16_t kHeadBossInfo[] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
        if (fn && !(fn & 3) && check_hook(fn, kHeadBossInfo, 4, 0) == 1 &&
            (g_power_boss_info_tramp = make_trampoline(fn, 8)) &&
            install_hook_stub(fn, (uintptr_t)&CtBossInfoHook, "power::BossMissionInfoView::setMissionData"))
            glog("power: boss info limpa escala dificuldade (boss Medium sem gate novo)");
        else
            glog("power: ASSERT FAILED BossMissionInfoView::setMissionData hook not installed");
    }
    {
        const uintptr_t fn = resolve_sym2("_ZNK3GUI12MissionProxy27getBossAppearancePercentageEiN17MissionDifficulty4EnumE") & ~1u;
        static const uint16_t kHeadPct[] = {0xb5f0, 0xaf03, 0xb081, 0x4614};
        if (fn && !(fn & 3) && check_hook(fn, kHeadPct, 4, 0) == 1 &&
            (g_ct_percent_tramp = make_trampoline(fn, 8)) &&
            install_hook_stub(fn, (uintptr_t)&CtPercentHook, "contracts::getBossAppearancePercentage"))
            glog("contracts: informant percentage uses original matrix");
        else
            glog("contracts: ASSERT FAILED percentage hook not installed");
    }
    {
        const uintptr_t fn = resolve_sym2("_ZN15RewardExtension15setupKillBountyEii") & ~1u;
        static const uint16_t kHeadBounty[] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
        if (fn && !(fn & 3) && check_hook(fn, kHeadBounty, 4, 0) == 1 &&
            (g_ct_setup_bounty_tramp = make_trampoline(fn, 8)) &&
            install_hook_stub(fn, (uintptr_t)&CtSetupBountyHook, "contracts::setupKillBounty"))
            glog("contracts: kill bounty table installed");
        else
            glog("contracts: ASSERT FAILED setupKillBounty hook not installed");
    }
    if (contracts) glog("contracts: up to 5 contracts on the map, bands A-D, Easy/Medium/Hard");
    if (contracts) glog("contracts: v38.94 CE01 Keith/CE02 Polysource ACTIVADOS 1/ronda alternando dentro de contrato CM normal (campo8 uuid, campo9 recompensa Medium, SO em area desbloqueada exploravel ganha + Player.locations, pool templates referenciam CE por uid do template, sem informante no marcado, CE03 fora, fail-closed sem duplicar nem marcar em area bloqueada)");
}

/* ------------------------------------------------------------------ */
/* v37-opengl-power: power rating / Pain log hooks (log only).         */
/* Behaviour is native + data (hidePowerRating=0, expected restored   */
/* in data-v37.pdb): rating UI, low-power popup/gate and Pain run in  */
/* the game binary; these two pre-hooks only log rating/expected/     */
/* reduction and never alter arguments, return or mechanics.          */
/*                                                                    */
/* Targets (disassembly-proven, libgofx.so):                          */
/*  StatsMapper::applyShipPowerRatingPain 0xfffe04 (0 mod 4, hook8)   */
/*    (Entity&, int rating, int expected, int normalizer,             */
/*     float painHull, float painShield, float maxHull, float maxShield) */
/*    prologue b5b0 af02 ed2d 8b0c = push{r4,r5,r7,lr}; add r7,sp,#8; */
/*    vpush{d8-d13} (position independent, sp restored by trampoline) */
/*  StatsMapper::applyWeaponPowerRatingPain internal 0x1001490        */
/*    (Entity&, uint weaponUid, int rating, float expectedHalf,       */
/*     int normalizer, float pain, float max)                         */
/*    prologue e92d 4ff0 af03 b081 = push.w{r4-r11,lr}; add r7,sp,#12; */
/*    sub sp,#4 (position independent)                                */
/*                                                                    */
/* Stack-argument safety: make_prehook_trampoline pushes {r0-r3} then */
/* {r4,lr} (24 bytes) before blx thunk, so at thunk entry the stack   */
/* slots are [saved r4, saved lr, saved r0..r3, original stack args]. */
/* The probe signatures declare those six saved slots as dummy int    */
/* parameters, which puts the original float/int stack arguments at   */
/* exactly the AAPCS softfp slots the compiler reads. r0-r3 arrive    */
/* unchanged; the trampoline restores r0-r3/r4/lr before replaying    */
/* the original prologue, so the native function sees identical       */
/* registers and stack. Verified in the compiled loader disassembly   */
/* (stack reads at the dummy-shifted offsets) before delivery.        */
/* ------------------------------------------------------------------ */

static float PowerPainReduction(float deficit, int normalizer, float pain, float pain_max)
{
    if (deficit <= 0.0f || normalizer < 1) return 0.0f;
    const float x = deficit / (float)normalizer;
    const float r = 1.0f - powf(1.0f - pain, x);
    return r < pain_max ? r : pain_max;
}

/* v38.104 substituicao total dos dois pontos-folha do Pain
 * (prova PLT: applyPlayer/applyWingman/applyDebug funilam em
 * applyShip 1x + applyWeapon(Attack) -> interno 2x). Retornar
 * sem chamar o original = corte zero em defesa (casco/escudo/
 * regen) e armas, jogador e wingmen, progressao/chefe/evento/
 * debug. Assinaturas nativas exactas AAPCS softfp. */
static void PowerShipPainZero(uintptr_t /*entity*/, int rating, int expected,
                              int normalizer,
                              float pain_hull, float pain_shield,
                              float max_hull, float max_shield)
{
    const float deficit = (float)(expected - rating);
    if (g_pain_capture_player) {
        g_pain_capture_player = 0;
        float b = 0.0f;
        if (expected > 0 && rating >= 0 && deficit > 0.0f) {
            b = deficit / (float)expected;
            if (b > 0.25f) b = 0.25f;
        }
        g_pain_bonus = b;
        glog("pain: v38.104 captura jogador rating %d expected %d defice %.1f bonus inimigos +%.2f%% teto25 (jogador sem nerf, vida cheia)",
             rating, expected, (double)deficit, (double)(b * 100.0f));
    }
    glog("pain: v38.104 ship corte ZERO rating %d expected %d normalizer %d painHull %.3f painShield %.3f maxHull %.3f maxShield %.3f reducao nativa seria %.3f/%.3f (nao aplicada)",
         rating, expected, normalizer, (double)pain_hull, (double)pain_shield,
         (double)max_hull, (double)max_shield,
         (double)PowerPainReduction(deficit, normalizer, pain_hull, max_hull),
         (double)PowerPainReduction(deficit, normalizer, pain_shield, max_shield));
}

static void PowerWeaponPainZero(uintptr_t /*entity*/, uint32_t weapon_uid,
                                int rating, float expected_half,
                                int normalizer, float pain, float pain_max)
{
    glog("pain: v38.104 weapon corte ZERO uid %u rating %d expectedHalf %.1f normalizer %d pain %.3f max %.3f reducao nativa seria %.3f (nao aplicada)",
         weapon_uid, rating, (double)expected_half, normalizer,
         (double)pain, (double)pain_max,
         (double)PowerPainReduction(expected_half - (float)rating,
                                     normalizer, pain, pain_max));
}

/* Captura: applyPlayerPowerRatingPain(Entity&, PowerRatingPain&,
 * DataController&) levanta flag; o applyShip seguinte e o do
 * jogador e captura rating/expected reais. Wingmen chamam
 * applyShip sem flag: corte zero, sem captura. */
static uintptr_t g_power_apply_player_tramp = 0;
static void PowerApplyPlayerHook(uintptr_t entity, uintptr_t pain,
                                 uintptr_t dc)
{
    using Fn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    g_pain_capture_player = 1;
    ((Fn)g_power_apply_player_tramp)(entity, pain, dc);
    g_pain_capture_player = 0;
}

/* v38.4: progression Pain expected scaled by chosen difficulty.
 * buildProgressionPowerRatingPain(sret PowerRatingPain{expectedDefense,
 * expectedAttack,...}, DataController&, targetProg); boss/event have
 * their own builders, untouched. Context gate above keeps story/
 * tutorial/boss/event at Medium. */
static uintptr_t g_power_build_prog_tramp = 0;
static void PowerBuildProgressionHook(int* out, uintptr_t dc, int target_prog)
{
    using Fn = void (*)(int*, uintptr_t, int);
    ((Fn)g_power_build_prog_tramp)(out, dc, target_prog);
    if (!out || !g_power_ctx_active || g_power_factor_milli == 1000) return;
    const int def0 = out[0], atk0 = out[1];
    out[0] = PowerScaleExpected(def0);
    out[1] = PowerScaleExpected(atk0);
    static int last_prog = -1, last_factor = -1;
    if (target_prog != last_prog || g_power_factor_milli != last_factor) {
        last_prog = target_prog; last_factor = g_power_factor_milli;
        glog("power: Pain progressao target %d expected defesa %d->%d ataque %d->%d dificuldade %d x%d/1000 (moderado NAO-original)",
             target_prog, def0, out[0], atk0, out[1], g_ct_chosen, g_power_factor_milli);
    }
}

void InstallPowerPainLog()
{
    glog("power: hidePowerRating=0 hidePowerRatingPremium=0 enableRecommended=1 split=0 newDesign=1; rating/popup/Pain nativos ativos");
    glog("power: v38.4 PowerRatingSplit=0 barra combinada hangar/loja/missoes (base estavel v38.1, split revertido); valores/Pain inalterados exceto Groza600->850 v38.22; split original lacuna on/off");
    glog("historia xp: v38.113 tipo1/3/6 progressionEvent/target-1 recompensa 0/0 reescrita sweep+Start (freelance prog8 base800 xp3200 credits2400 MT5; contrato Medium, distress tabela; progressao/plano preservados, sem pecas/informante, aproximacao NAO-original)");
    glog("boss xp: v38.105 tipo 2 boss/historia Medium tabela orfa explore+Start (prog0 xp=2600 x4 credits=1950 x3 MT10 componentes=162; prog39+ xp=12760 credits=9570 fim consertado) aproximacao NAO-original recompensa era servidor premium zerado");
    glog("xp: v38.105 x4 total em TODOS os XP de missao (contrato/freelance/distress/boss/evento/tutorial) substitui +15%% v38.24, meta ~5 missoes/nivel As ajuste NAO-original Joelmir; pecas/curva/requisitos intactos, zero continua zero salvo fim consertado prog39-50 contrato/freelance/boss paga como prog38, creditos missao/bounty x3 MT contrato3/5/10 chefe10 freelance5 distress1 economia v38.105, componentes ritmo original XPoriginal/4 sem x4 (Tengs 650->2600 comp 162, contrato B prog0 xp 1920/3120/9600 comp 120/195/600)");
    glog("power: v37.1 zero fix dados: 51 ShipUpgrade PowerLevelPremium=PowerLevel fiel; 10 visiveis sem fonte valor nave irma _0/Gold aproximacao NAO-original aprovada Joelmir; 7 nao-jogador intactos");
    glog("xp: v38.1 curva PlayerLevel RequiredXp=RequiredXpChn 50 registos niveis 2-51 (L2=3001 L51=2270572) proveniencia Chn NAO-original lacuna; recompensas level-up 0; nivel recalcula do XP total sem migracao, numero no hangar cai");
    glog("xp: v38.105 componentes XP original/4 por componente sem multiplicar x4 (pago/16; As prog0 3120->195) correcao Joelmir nao sobem instantaneo; jogador/armas/dispositivo x4 inteiro");
    glog("power: v38.1 Groza base=premium=600 visivel hangar (factory le PowerLevel base proto+0x2c, premium morto; v37.1 escreveu campo errado) + 9 irmas base=premium NAO-original");
    glog("power: v38.22 Groza 600->850 base=premium ajuste NAO-original aprovado Joelmir (Groza_0_T0 + duplicada Groza_0_T2 uid375405017; Gold 600->978 v38.23, Huawei 850, Groza_1 1050, T1/T2-principal/T3-T7 2500; expected prog0 850 sem popup/Pain inicial Medium; incrementos upgrade intactos; 7 NPC/teste sem power intactos)");
    glog("power: v38.23 Gold power = base x1.15 arredondamento inteiro mais proximo ajuste NAO-original regra Joelmir (53 Gold; Groza Gold 600->978 base850, TiNung Gold 2790->3208 base2790, Argus Gold 910->4878 base4242; baixam DECLARADAS Atauno Gold T0 6721->5575 e MarDk Gold T0 19025->2059; bases intactas, incrementos upgrade intactos)");
    glog("power: expected progressao fonte Chn/orfao concordante NAO-original lacuna; boss Normal expected aproximacao NAO-original tabela progressao DangerLevel required 0/0 mantido; premium boss twins nao editados (binario salta premium); lista progressao 6/7 trocada nos dados, prog7 efetivo 1160/210");
    glog("power: v38.4 equilibrio moderado dificuldade E850 M1000 H1250 expected defesa+ataque popup+Pain, so dificuldade escolhida; boss/evento/historia Medium required 0/0 sem gate novo; ajuste NAO-original decisao Joelmir");
    {
        const uintptr_t fn = resolve_sym2("_ZN11StatsMapper31buildProgressionPowerRatingPainER14DataControlleri") & ~1u;
        static const uint16_t kHeadBuild[] = {0xb5d0, 0xaf02, 0xefc0, 0x0050};
        if (fn && !(fn & 3) && check_hook(fn, kHeadBuild, 4, 0) == 1 &&
            (g_power_build_prog_tramp = make_trampoline(fn, 8)) &&
            install_hook_stub(fn, (uintptr_t)&PowerBuildProgressionHook, "power::buildProgressionPowerRatingPain"))
            glog("power: Pain progressao por dificuldade instalado (boss/evento builders intactos)");
        else
            glog("power: ASSERT FAILED buildProgressionPowerRatingPain hook not installed");
    }
    {
        const uintptr_t ship = resolve_sym2("_ZN11StatsMapper24applyShipPowerRatingPainERN2ae3ecs6EntityEiiiffff") & ~1u;
        static const uint16_t kHeadShipPain[] = {0xb5b0, 0xaf02, 0xed2d, 0x8b0c};
        const int ship_ok = ship && !(ship & 3) && check_hook(ship, kHeadShipPain, 4, 0) == 1;
        if (ship_ok && install_hook_stub(ship, (uintptr_t)&PowerShipPainZero, "power::applyShipPowerRatingPain")) {
            g_pain_ship_zero = 1;
            glog("pain: v38.104 applyShipPowerRatingPain substituido corte ZERO defesa jogador+wingmen");
        } else {
            if (!ship_ok) { g_hooks_expected++; hook_failed("power::applyShipPowerRatingPain"); }
            glog("pain: ASSERT FAILED applyShipPowerRatingPain zero nao instalado, bonus desarmado fail-closed");
        }
    }
    {
        const uintptr_t weapon = resolve_sym2("_ZN11StatsMapper26applyWeaponPowerRatingPainERN2ae3ecs6EntityEjififf") & ~1u;
        static const uint16_t kHeadWeaponPain[] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
        const int weapon_ok = weapon && !(weapon & 3) && check_hook(weapon, kHeadWeaponPain, 4, 0) == 1;
        if (weapon_ok && install_hook_stub(weapon, (uintptr_t)&PowerWeaponPainZero, "power::applyWeaponPowerRatingPain")) {
            g_pain_weapon_zero = 1;
            glog("pain: v38.104 applyWeaponPowerRatingPain substituido corte ZERO armas jogador+wingmen");
        } else {
            if (!weapon_ok) { g_hooks_expected++; hook_failed("power::applyWeaponPowerRatingPain"); }
            glog("pain: ASSERT FAILED applyWeaponPowerRatingPain zero nao instalado, bonus desarmado fail-closed");
        }
    }
    {
        const uintptr_t player = resolve_sym2("_ZN11StatsMapper26applyPlayerPowerRatingPainERN2ae3ecs6EntityERKNS_15PowerRatingPainER14DataController") & ~1u;
        static const uint16_t kHeadPlayerPain[] = {0xe92d, 0x47f0, 0xaf03, 0xb086};
        const int player_ok = player && !(player & 3) && check_hook(player, kHeadPlayerPain, 4, 0) == 1;
        if (player_ok && (g_power_apply_player_tramp = make_trampoline(player, 8)) &&
            install_hook_stub(player, (uintptr_t)&PowerApplyPlayerHook, "power::applyPlayerPowerRatingPain"))
            glog("pain: v38.104 captura defice jogador instalada (bonus proporcional teto25, hooks123)");
        else {
            if (!player_ok) { g_hooks_expected++; hook_failed("power::applyPlayerPowerRatingPain"); }
            glog("pain: ASSERT FAILED captura applyPlayer nao instalada, Pain zero sem bonus (direccao segura)");
        }
    }
    glog("pain: v38.104 Pain invertido ship_zero=%d weapon_zero=%d bonus armado=%d (sem nerf; inimigos +defice teto25 via danger)",
         g_pain_ship_zero, g_pain_weapon_zero,
         (g_pain_ship_zero && g_pain_weapon_zero) ? 1 : 0);
}

}  // namespace block_b

using block_b::InstallBlueprintDrops;
using block_b::InstallContracts;
using block_b::InstallPowerPainLog;
using block_b::BlueprintDropsCollections;
using block_b::BlueprintDropsAfterMissions;
using block_b::BlueprintDropsBeforeFinish;
using block_b::BlueprintDropsAfterFinish;
