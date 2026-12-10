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

/* ================================================================== */
/* Events (events.cpp)                                                 */
/* ================================================================== */

#include "events_data.inc"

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
    uintptr_t equip_ship = 0;       // ProgressionEventService::equipShip(Ship&, const Collection&, const Collection&)
    uintptr_t player_default = 0;   // network::model::Player::default_instance()
    uintptr_t player_new = 0;       // network::model::Player::New() const
    uintptr_t player_merge = 0;     // network::model::Player::MergeFrom(const Player&)
    uintptr_t clock = 0;            // ae::monotonicClockMs()
};
static EvFns F_ev;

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
static constexpr uintptr_t kEvPlayerProgressionLevel = 0xd0;
static constexpr uintptr_t kEvPlayerLocations = 0x88;
static constexpr const char* kEvKaamoClubId = "1f803a07-3942-4f71-ad20-582c88b59681";
static constexpr int kEvChallengeLocked = 1, kEvChallengeAvailable = 2, kEvChallengeSucceeded = 3;
static constexpr int kEvSeriesLocked = 1, kEvSeriesRunning = 2, kEvSeriesFinished = 3;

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
};
static EvState g_ev_state;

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
    const std::string path = EvStatePath(g_ev_state.player);
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "w");
    if (!f) {
        glog("events: progress could not be saved (%s)", path.c_str());
        return;
    }
    fprintf(f, "season=%d\nstart=%lld\ncompleted_at=%lld\n", g_ev_state.season, static_cast<long long>(g_ev_state.start),
            static_cast<long long>(g_ev_state.completed_at));
    for (const std::string& d : g_ev_state.done) fprintf(f, "done=%s\n", d.c_str());
    for (int s : g_ev_state.ships) fprintf(f, "ship=%d\n", s);
    fclose(f);
}

static void EvLoadState(const std::string& player)
{
    g_ev_state = EvState();
    g_ev_state.player = player;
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
    // kEventsAllOpen = false (bridge_features.h): one challenge per day.
    const int64_t days = std::max<int64_t>(0, (static_cast<int64_t>(time(nullptr)) - g_ev_state.start) / kEvDay);
    return static_cast<int>(std::min<int64_t>(kEvChallengesPerSeason, 1 + days));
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
    const uintptr_t mission = ((CreateFn)F_ev.create)(service, missions, c.xp, c.credits, ml);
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
    EvInt(season, 6, 30);                            // eventTickets: always full (challenges are free)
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
void EventsAfterMissions(uintptr_t service, uintptr_t missions, uintptr_t player)
{
    if (!F_ev.create || !player) return;
    EvEnsureState(player);
    const uintptr_t dm = service - kEvBrokerMissionService - kEvDmBroker;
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
    glog("events: challenge %s won (%d of 12), +%d xp, +%d credits, +%d Mhaan-Tiq", c->name, won, c->xp, c->credits,
         c->mhaantiq);
    if (won == kEvChallengesPerSeason) {
        g_ev_state.completed_at = time(nullptr);
        if (!g_ev_state.ships.count(g_ev_state.season)) {
            const EventTierDef& t = EvTier(s, player);
            const uintptr_t data = *(uintptr_t*)(service + kEvServiceData);
            const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;
            using MessageOfTypeFn = uintptr_t (*)(uintptr_t, int, uint32_t);
            const uintptr_t entity = proto ? ((MessageOfTypeFn)F_ev.message_of_type)(proto, kEventSeasons[g_ev_state.season].ship_type, t.ship) : 0;
            using AddShipFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t);
            const uintptr_t ship = entity ? ((AddShipFn)F_ev.add_ship)(service, entity, ships) : 0;
            if (ship) {
                const uintptr_t pes = service - kEvBrokerMissionService + kEvBrokerEvents;
                using EquipShipFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
                ((EquipShipFn)F_ev.equip_ship)(pes, ship, weapons, devices);
                g_ev_state.ships.insert(g_ev_state.season);
            }
            glog("events: %s finished, ship %s (progression level %d) %s", s.name, t.ship_name,
                 static_cast<int>(*(uint32_t*)(player + kEvPlayerProgressionLevel)), ship ? "added" : "NOT added");
        }
    }
    EvSaveState();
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
    glog("events: %d seasons in order, free challenges, %s", kEvSeasonCount, "one challenge per day");
}

}  // namespace block_b

/* Re-export the public API at global scope (Block A calls these). */
using block_b::InstallEvents;
using block_b::EventsAfterMissions;
using block_b::EventsMissionFinished;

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

void BlueprintDropsCollections(uintptr_t ships, uintptr_t weapons, uintptr_t devices);

/* void ProgressionEventService::sanitize(Player&, Collection& ships, Collection& weapons, Collection& devices) */
static void BeSanitizeHook(uintptr_t events, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices)
{
    BlueprintDropsCollections(ships, weapons, devices);  // blueprint_drops.cpp (the missions are made next)
    if (player) BeRaiseEvents(events, player, ships, weapons, devices, BeKilledBosses(player), "earlier, save loaded");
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
static constexpr uint32_t kInfTutorialBoss = 4069018438u;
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
    *(uint32_t*)(mission + kInfMissionHasBits) = *(uint32_t*)(mission + kInfMissionHasBits) | kInfMissionHasState;
    *(uint32_t*)(mission + kInfMissionState) = kInfMissionStateStarted;
    if (!InfBossId(mission).empty()) return;
    if (*(uint32_t*)(mission + kInfMissionType) == kInfMissionTypeEventChallenge) return;  // event challenges (events.cpp)
    const uintptr_t dm = service - kInfBrokerMissionService - kInfDmBroker;
    const uintptr_t player = *(uintptr_t*)(dm + kInfDmPlayer);
    if (!player) return;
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

/* False for the boss of the "Boss System" tutorial: his mission never waits for informants (boss_ladder.cpp too). */
bool InformantsRequired(uint32_t boss_uid) { return boss_uid != kInfTutorialBoss; }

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
        if (state != kInfMissionStateAvailable && !(held && state == kInfMissionStateExpired)) continue;
        const uint32_t uid = ((InfHashFn)g_inf_hash)(*(std::string**)(m + kInfMissionBossId));
        if (!InformantsRequired(uid)) {
            if (held) {
                *(uint32_t*)(m + kInfMissionState) = kInfMissionStateAvailable;
                g_inf_held.erase(instance);
                glog("informants: boss %u (tutorial boss) does not wait for informants, its mission is on the map", uid);
            }
            continue;
        }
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
        } else if (dead == total && held) {
            *(uint32_t*)(m + kInfMissionState) = kInfMissionStateAvailable;
            g_inf_held.erase(instance);
            glog("informants: all %u informants of boss %u killed, its mission is on the map", total, uid);
        }
    }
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
    // ldr r0,[r1,#8]; orr r0,r0,#0x100000; str r0,[r1,#8]; movs r0,#2; str r0,[r1,#0x7c]; bx lr
    static const uint16_t kOriginal[] = {0x6888, 0xf440, 0x1080, 0x6088, 0x2002, 0x67c8, 0x4770};
    const int chk = fn ? check_hook(fn, kOriginal, 7, (uintptr_t)&InfStartHook) : 0;
    if (!fn || (fn & 3) || !g_inf_add_grind_boss || chk != 1) {
        glog("informants: MissionService::start not found or unexpected code, not installed");
        return;
    }
    install_hook_stub(fn, (uintptr_t)&InfStartHook, "informants::MissionService::start");
    glog("informants: missions get the next informant");
}

}  // namespace block_b

using block_b::InstallInformants;
using block_b::InformantsWaiting;
using block_b::InformantsRequired;
using block_b::InformantsGateBosses;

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
    const uintptr_t entity = BdEntityOf(item, boss);
    if (entity) {
        glog("boss death: running the mission script that waits for the informant");
        using OedFireFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
        ((OedFireFn)g_bd_oed_fire)(item, entity, 0);
        return;
    }
    // The informant is already gone: run the event scripts directly (the game would also create a
    // marker at the destruction position, which these scripts do not use).
    glog("boss death: running the mission script that waits for the informant (informant already removed)");
    using ProcessEventScriptFn = void (*)(uintptr_t, uintptr_t, int, std::string);
    const std::string name("eventScript");  // the field name the game passes
    ((ProcessEventScriptFn)g_bd_process_event_script)(*(uintptr_t*)(item + kBdOedProcessor),
                                                      *(uintptr_t*)(item + kBdOedItem), 0, name);
    *(uint32_t*)(item + kBdOedCount) = *(uint32_t*)(item + kBdOedCount) - 1;  // as the game does
}

static void BdDeathCutsceneFinished()
{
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
}

/* void Mission::OnEntityDestructed::process(const proto::ScriptItem&) */
static void BdOedProcessHook(uintptr_t item, uintptr_t script_item)
{
    using OedProcessFn = void (*)(uintptr_t, uintptr_t);
    ((OedProcessFn)g_bd_oed_process)(item, script_item);
    if (std::find(g_bd_spawn_items.begin(), g_bd_spawn_items.end(), item) == g_bd_spawn_items.end())
        g_bd_spawn_items.push_back(item);
    if (g_bd_process_logs < 60) {
        g_bd_process_logs++;
        glog("boss death: OnEntityDestructed %08x started, watches %u entities%s", (unsigned)item, BdWatchedCount(item),
             BdWatchedBoss(item) ? " (the informant)" : "");
    }
}

/* void Mission::OnEntityDestructed::connectToEntity(const GenHandle&) */
static void BdOedConnectHook(uintptr_t item, const uint32_t* handle_ptr)
{
    const uint32_t handle = *handle_ptr;
    using OedConnectFn = void (*)(uintptr_t, const uint32_t*);
    ((OedConnectFn)g_bd_oed_connect)(item, handle_ptr);
    if (std::find(g_bd_items.begin(), g_bd_items.end(), item) == g_bd_items.end()) g_bd_items.push_back(item);
    if (BdIsBoss(handle)) glog("boss death: OnEntityDestructed %08x watches the informant", (unsigned)item);
}

/* void Mission::OnEntityDestructed::onEntityDestructed(ae::ecs::Entity&, ae::ecs::Entity* killer) */
static void BdOedFireHook(uintptr_t item, uintptr_t entity, uintptr_t killer)
{
    const uint32_t killed = BdHandleOf(entity);
    if (BdIsBoss(killed) && BdWatches(item, killed)) {
        const bool done = std::find(g_bd_fired.begin(), g_bd_fired.end(), item) != g_bd_fired.end();
        glog("boss death: the game reports the informant destroyed%s", done ? " (already handled)" : "");
        if (done) return;  // the item is unlimited (-1): running it again would repeat the scripts
        g_bd_fired.push_back(item);
    }
    using OedFireFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    ((OedFireFn)g_bd_oed_fire)(item, entity, killer);
}

/* Mission::OnEntityDestructed::~OnEntityDestructed() */
static uintptr_t BdOedDtorHook(uintptr_t item)
{
    g_bd_items.erase(std::remove(g_bd_items.begin(), g_bd_items.end(), item), g_bd_items.end());
    g_bd_fired.erase(std::remove(g_bd_fired.begin(), g_bd_fired.end(), item), g_bd_fired.end());
    g_bd_spawn_items.erase(std::remove(g_bd_spawn_items.begin(), g_bd_spawn_items.end(), item), g_bd_spawn_items.end());
    using OedDtorFn = uintptr_t (*)(uintptr_t);
    return ((OedDtorFn)g_bd_oed_dtor)(item);
}

/* void Mission::MissionSpawnBoss::process(const proto::ScriptItem&) */
static void BdSpawnBossHook(uintptr_t self, uintptr_t script_item)
{
    using SpawnBossFn = void (*)(uintptr_t, uintptr_t);
    *(uint32_t*)(self + kBdSpawnBossEntity) = 0;
    ((SpawnBossFn)g_bd_spawn_boss)(self, script_item);
    const uintptr_t entity = *(uintptr_t*)(self + kBdSpawnBossEntity);
    if (!entity) {
        glog("boss death: mission script spawned no boss");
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
}

/* std::deque<std::shared_ptr<IGameDirectorAtom>> GameDirectorSequences::KilledGrindBoss(const WeakEntity&) */
static uintptr_t BdKilledGrindBossHook(uintptr_t result, uintptr_t weak)
{
    glog("boss death: informant killed, death cutscene starts");
    g_bd_death_pending = true;
    using KilledGrindBossFn = uintptr_t (*)(uintptr_t, uintptr_t);
    return ((KilledGrindBossFn)g_bd_killed_grind_boss)(result, weak);
}

/* void GameDirectorAtoms::PlayGrindBossDeathCutscene::update(float) */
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
    if (((BoolFn)g_bd_cutscene_executing)(cutscenes) & 0xff) return;
    if (!(((BoolFn)g_bd_cutscene_queue_empty)(cutscenes) & 0xff)) return;
    g_bd_death_pending = false;
    BdDeathCutsceneFinished();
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
        !g_bd_death_update) {
        glog("boss death: not all functions wrapped, safety net may not work");
        return;
    }
    glog("boss death: informant deaths reach the mission scripts");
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
static constexpr int kBContractsOnMap = 3;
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

/* contracts.cpp, after MissionService::createExplore and the bridge's own missions. */
void BlueprintDropsAfterMissions(uintptr_t missions)
{
    if (!g_bp_serialize || !g_bp_ships || !missions) return;
    const uintptr_t embedded = *(uintptr_t*)(missions + kBpCollectionEmbedded);
    if (!embedded) return;
    const uintptr_t items = *(uintptr_t*)(embedded + kBpEmbeddedMissions), count = *(uintptr_t*)(embedded + kBpEmbeddedMissions + 4);

    std::vector<BpBlueprint> blueprints;
    bool collected = false;
    int missions_given = 0;
    std::string made;
    for (uintptr_t i = 0; items && i < count && i < 512; i++) {
        const uintptr_t m = *(uintptr_t*)(items + 4 * i);
        if (!m || *(uint32_t*)(m + kBpMissionState) != kBpStateAvailable) continue;
        const uint32_t type = *(uint32_t*)(m + kBpMissionType);
        if (type == kBpTypeTutorial) continue;
        const uintptr_t prs = *(uintptr_t*)(m + kBpMissionRewards), prn = *(uintptr_t*)(m + kBpMissionRewards + 4);
        int chosen = -1;
        std::string what;
        for (uintptr_t r = 0; prs && r < prn && r < 8; r++) {
            const uintptr_t pr = *(uintptr_t*)(prs + 4 * r);
            const uintptr_t reward = pr ? *(uintptr_t*)(pr + kBpPossibleReward) : 0;
            if (!reward) continue;
            std::string bytes = BpSerialize(reward);
            bool done = false;
            for (const BpField& f : BpFields(bytes)) done = done || f.number == 1 || f.number == 7;
            if (done) continue;  // has its parts already
            if (!collected) {
                collected = true;
                BpCollectBlueprints(g_bp_ships, 11, 5, 8, blueprints);
                BpCollectBlueprints(g_bp_weapons, 13, 2, 4, blueprints);
                BpCollectBlueprints(g_bp_devices, 4, 2, 5, blueprints);
                if (blueprints.empty()) return;  // nothing left to build
            }
            if (chosen < 0) chosen = std::uniform_int_distribution<int>(0, static_cast<int>(blueprints.size()) - 1)(g_bp_rng);
            const uint32_t difficulty = *(uint32_t*)(pr + kBpPossibleDifficulty);
            const int range = type == kBpTypeBoss ? 6 : type == kBpTypeFreelance ? 8 : difficulty == 1 ? 0 : difficulty == 3 ? 4 : 2;
            std::string add;
            what.clear();
            for (const BpPart& part : blueprints[chosen].parts) {
                const int amount = std::min(BpRoll(part.drop->range[range], part.drop->range[range + 1]), part.drop->needed - part.found);
                if (amount <= 0) continue;
                std::string entry;
                BpPutVarint(entry, (1 << 3) | 0);
                BpPutVarint(entry, static_cast<uint64_t>(amount));
                BpPutBytes(entry, 2, part.id);
                BpPutBytes(add, 1, entry);
                what += (what.empty() ? "" : "+") + std::to_string(amount) + " " + kBpTypeName[part.drop->type & 3];
            }
            if (add.empty()) continue;
            BpPutVarint(add, (7 << 3) | 0);  // willDropBlueprintParts
            BpPutVarint(add, 1);
            if (!BpParse(reward, bytes + add)) {
                glog("blueprint drops: reward of a mission could not be rebuilt");
                BpParse(reward, bytes);
                return;
            }
        }
        if (!what.empty()) {
            missions_given++;
            if (made.size() < 600) made += (made.empty() ? "" : ", ") + std::string("type ") + std::to_string(type) + ": " + what;
        }
    }
    if (missions_given)
        glog("blueprint drops: %d mission(s) carry blueprint parts (%zu blueprints still missing parts): %s",
             missions_given, blueprints.size(), made.c_str());
}

/* rewards.cpp, MissionService::finish(Mission&, ...) before the original: the parts of the played
 * difficulty (Mission{11: difficulty, 19: PossibleReward{1: difficulty, 2: Reward}}). */
void BlueprintDropsBeforeFinish(uintptr_t mission)
{
    g_bp_pending.clear();
    if (!g_bp_serialize || !mission) return;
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
    for (const auto& [id, amount] : BpRewardParts(*pick)) g_bp_pending.emplace_back(BpCrc32(id), amount);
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
        what += (what.empty() ? "" : "+") + std::to_string(amount) + " " + (it != g_bp_table.end() ? kBpTypeName[it->second->type & 3] : "?");
    }
    glog("blueprint drops: mission won, blueprint parts added: %s", what.c_str());
    g_bp_pending.clear();
}

void InstallBlueprintDrops()
{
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
    glog("blueprint drops: missions drop the parts of unfinished blueprints (%zu part kinds)", g_bp_table.size());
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

/* void MissionService::createExplore(network::model::Collection&, const network::model::Player&) */
static void CtCreateExploreHook(uintptr_t service, uintptr_t missions, uintptr_t player)
{
    using ExploreFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    ((ExploreFn)g_ct_explore_tramp)(service, missions, player);
    InformantsGateBosses(service, missions, player);  // informants.cpp: boss missions wait for their informants
    EventsAfterMissions(service, missions, player);  // events.cpp: challenge missions + season state
    if (!kBExtraContracts || kBContractsOnMap <= 0) {
        BlueprintDropsAfterMissions(missions);  // blueprint_drops.cpp: blueprint parts in the rewards
        return;
    }

    const uintptr_t data = *(uintptr_t*)(service + kCtServiceData);
    const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;  // StaticGameData: proto::Collection*
    using ProgressionFn = uintptr_t (*)(uintptr_t);
    const uintptr_t progression = data ? ((ProgressionFn)g_ct_progression)(data) : 0;
    if (!proto || !progression) {
        BlueprintDropsAfterMissions(missions);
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
    };
    std::vector<CtPlace> places;  // unlocked locations with contract sets
    const uintptr_t rewards = *(uintptr_t*)(progression + kCtProgressionRewards);
    const uintptr_t reward_count = *(uintptr_t*)(progression + kCtProgressionRewards + 4);
    std::unordered_set<uint32_t> seen;
    // Only locations the player has unlocked (Player.locations, drawn without a lock on the map). A reward's
    // explorableLocations (Vh'Arus Tengs: the Anchorage Station hotspots) get the game's exploration missions
    // but stay locked until a story reward unlocks them; contracts there showed up in a locked system.
    std::unordered_set<std::string> unlocked;
    {
        const uintptr_t ul = *(uintptr_t*)(player + kCtPlayerLocations), un = *(uintptr_t*)(player + kCtPlayerLocations + 4);
        for (uintptr_t i = 0; ul && i < un && i < 1024; i++) unlocked.insert(ReadStdString(*(uintptr_t*)(ul + 4 * i)));
    }
    using MessageForRefFn = uintptr_t (*)(uintptr_t, uintptr_t);
    using HasEventsFn = uint32_t (*)(uintptr_t, uintptr_t, uintptr_t);
    for (uintptr_t r = 0; rewards && r < reward_count && r < 4096; r++) {
        const uintptr_t reward = ((MessageForRefFn)g_ct_message_for_ref)(proto, *(uintptr_t*)(rewards + 4 * r));
        if (!reward || ((HasEventsFn)g_ct_has_events)(service, player, reward) != 1) continue;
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

    // How many contracts: kContractsOnMap, but always one location left free for the next one.
    int have = 0;
    for (const CtPlace& p : places) have += taken.count(p.id) ? 1 : 0;
    const int room = std::max(1, static_cast<int>(places.size()) - 1);
    const int target = std::min(kBContractsOnMap, room);
    // Free locations; the ones whose contract was just finished (had one last round, none now) go last.
    std::vector<const CtPlace*> fresh, finished;
    for (const CtPlace& p : places) {
        if (taken.count(p.id)) continue;
        (g_ct_last.count(p.id) ? finished : fresh).push_back(&p);
    }
    std::shuffle(fresh.begin(), fresh.end(), g_ct_rng);
    std::shuffle(finished.begin(), finished.end(), g_ct_rng);
    fresh.insert(fresh.end(), finished.begin(), finished.end());

    std::string made;
    int xp = -1, story = 0;  // computed when the first contract is made
    int created = 0;
    std::unordered_set<std::string> now = taken;
    uint32_t ml[4];  // progression::MissionService::MissionLocation
    const bool informant = InformantsWaiting();
    using CreateFn = uintptr_t (*)(uintptr_t, uintptr_t, int, int, const void*);
    for (const CtPlace* p : fresh) {
        if (have + created >= target) break;
        std::vector<const CtCandidate*> pool;
        for (const CtCandidate& s : p->sets)
            if (informant && s.name.compare(0, 2, "CM") == 0) pool.push_back(&s);  // spawns the informant
        if (pool.empty())
            for (const CtCandidate& s : p->sets) pool.push_back(&s);
        const CtCandidate chosen = *pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(g_ct_rng)];
        ml[0] = p->uid;
        ml[1] = chosen.mission_uid;
        ml[2] = chosen.set_uid;
        ml[3] = kCtRacePirates;
        if (xp < 0) xp = CtContractXp(data, player, missions, &story);
        ((CreateFn)g_ct_create)(service, missions, xp, 0, ml);  // xp, credits
        created++;
        now.insert(p->id);
        if (made.size() < 1500) made += (made.empty() ? "" : ", ") + chosen.name + " at " + p->name;
    }
    g_ct_last = now;
    if (created)
        glog("contracts: %d new contract(s), %d on the map (%zu locations with contracts, %zu just finished), "
             "%d xp each (story mission %d xp): %s",
             created, have + created, places.size(), finished.size(), xp, story, made.c_str());
    BlueprintDropsAfterMissions(missions);  // blueprint_drops.cpp: blueprint parts in the rewards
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
    if (contracts) glog("contracts: up to %d contracts on the map, like the server did", kBContractsOnMap);
}

}  // namespace block_b

using block_b::InstallBlueprintDrops;
using block_b::InstallContracts;
using block_b::BlueprintDropsCollections;
using block_b::BlueprintDropsAfterMissions;
using block_b::BlueprintDropsBeforeFinish;
using block_b::BlueprintDropsAfterFinish;
