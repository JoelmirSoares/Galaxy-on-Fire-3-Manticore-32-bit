/* block_gacha.cpp — v38.10 docas (base v38.9, DOCAS-ESTADO.md).
 *
 * Re-port of the v15 Plan B local gacha motor (docks chests Mining
 * 25 / Terran 100 / Nivelian 300 MT -> LocalDataManager::
 * openGachaChest stub "Not implemented"), with the conversion
 * approved by Joelmir (2026-12-13) declared NAO-original:
 * a generic chest part (138 BPP by category/tier, tag 59464042)
 * credits ONE concrete part chosen uniformly at random among the
 * player's OWNED INCOMPLETE blueprints (lockState 2) of the same
 * category (ship/weapon/device) and tier (bronze/silver/gold),
 * never above the needed amount (cap), placeholder needed>=999
 * excluded. The original conversion was server-side (lacuna); the
 * server answer already carried concrete IDs, which is also what
 * the reward UI is notified with here.
 *
 * No destination for a drawn part -> the WHOLE open is refused
 * before any grant and MT is NOT charged (fail-safe redesigned;
 * v15 charged and lost the part in 39/39 phone opens). Insufficient
 * balance refuses without debit. Debit exactly once, only after
 * every reward was granted; save failure rolls back debit, credits,
 * revives, part amounts and booster field, and no UI notify is sent.
 * Featured ships / boosters / credits / revives from the pool as in
 * v15. Pool: 678 records, ORIGINAL weights (v17 x3 NOT used).
 *
 * v38.25 taxas/precos Joelmir 2026-12-13, desenho declarado
 * NAO-original: precos Mining 25 / Terran 50 / Nivelian 100 MT
 * (loader + ConfigGacha nos dados, UI=cobrado) e rolls
 * INDEPENDENTES por categoria por abertura, todas as caixas:
 * nave featured 20%, blueprint (pecas do registo sorteado) 25%,
 * creditos (+revives do registo) 50%, booster 50% (esperado 1.45
 * categorias/abertura, nenhuma 15%). Dentro de cada categoria o
 * registo sai pelos pesos ORIGINAIS relativos do pool da caixa,
 * gating de nivel como v38.10. Blueprint sem destino: categoria
 * nao concede e nao e cobrada a parte; abertura sem NENHUMA
 * categoria concedida NAO debita (erro, sem debito). Debito uma
 * vez so se algo foi concedido. Duplicada sem compensacao.
 * NO test grant, NO ensure-all: blueprints are never created here.
 *
 * v38.78 Fase 4 (decisoes A-E Joelmir 2026-12-16, declarado
 * NAO-original): peca de ARMA segue o foco automatico da Fase 3
 * (mais fraca incompleta das 11 com bronze/prata em falta), descida
 * de tier prata->bronze dentro do foco, bronze nunca sobe e
 * transborda para a proxima que precise de bronze; SEM ouro nas
 * docas (ouro de arma vira prata, ouro continua so As/Veterano em
 * contrato; preview transfere a massa ouro-arma para prata-arma);
 * concessao peca a peca (registo inteiro nunca recusado por uma
 * peca sem destino); peca de arma sem destino compensa creditos
 * bronze150/prata300/ouro600 pelo tier SORTEADO, teto 1/abertura;
 * nave/dispositivo destino/probabilidade exactamente como antes
 * (sem destino salta so essa peca, sem compensacao). Armas lock 2
 * fora das 11 deixam de receber pecas de doca (declarado).
 *
 * Crash rule (v14 phone SIGSEGV): the native part-reward
 * path is NEVER called for chest parts. Concrete part amounts are written
 * through block_bp's proven live-layout helpers (BpReadItem /
 * BpSetPartAmount, v38.5) and verified by re-reading.
 *
 * Hook: openGachaChest 0xf92420, 0 mod 4, prologue b5b0 af02 b08e
 * 4604 verified before hooking; install accounting
 * fail-closed (expected++ + hook_failed on any refusal), so the
 * hooks summary can never pass with the docks silently absent.
 * Warehouse visibility is data: FeatureToggles gacha 0->1
 * (build_data_v38_10.py, exactly 1 record).
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace block_gacha {

#include "gacha_rewards.inc"

/* ------------------------------------------------------------------ */
/* Game functions                                                      */
/* ------------------------------------------------------------------ */

struct GachaFns {
    uintptr_t op_new = 0;            // operator new(unsigned)
    uintptr_t set_state = 0;         // PlayerDataManager::setState
    uintptr_t set_player = 0;        // LocalDataManager::setPlayer
    uintptr_t set_ships = 0, set_weapons = 0, set_devices = 0;
    uintptr_t write_file = 0;        // progression::writeFile
    uintptr_t message_of_type = 0;   // proto::messageOfTypeWithUID(Collection*, int, unsigned)
    uintptr_t add_ship = 0;          // ServiceBase::addUniqueShip(const Entity&, Collection&)
    uintptr_t monotonic_time = 0;    // progression::getMonotonicTime()
    uintptr_t boosters_ctor = 0;     // network::model::Boosters::Boosters()
    uintptr_t error_ctor = 0;        // network::Error::Error(const std::string&, Type)
    uintptr_t error_dtor = 0;        // network::Error::~Error()
    uintptr_t emit_error = 0;        // PlayerDataManager::emitError(const std::string&, const network::Error&)
};
static GachaFns F_gc;

/* v38.16 FIX (approved by Joelmir 2026-12-13, same family as the
 * v38.15 weapon-blueprint fix): the type argument of
 * proto::messageOfTypeWithUID is the OBJECT TYPE, not a data.pdb
 * tag/field number. The featured-ship lookup used 57329890, which is
 * exactly the full protobuf tag of Collection field 7166236
 * (7166236<<3|2, the field holding the 16,365 proto.Entity records);
 * disassembly: messageOfTypeWithUID -> messageNameForObjectType(type)
 * (map<int,string> find) -> collectionFieldForMessageTypeName ->
 * null for 57329890 -> entity always null -> featured ship never
 * granted, whole open rolled back without debit (fail-safe). Census
 * of the real data.pdb: the 6 featured ships of the pool are
 * proto.Entity records (field 7166236, uid=crc32(_id)) and every
 * ObjectRef pointing at them carries type 4416422; 57329890 never
 * appears as an ObjectRef type anywhere. 4416422 is the proto.Entity
 * objectType, same value as block_b kWeaponEntityType/kShipEntityType
 * and events_data.inc ship_type. */
static constexpr uint32_t kGcShipEntityType = 4416422; /* proto.Entity objectType (ObjectRef type in data.pdb) */

/* LocalDataManager / ServiceBroker / Player layout (shop-proven). */
static constexpr uintptr_t kGcDmPlayer = 0x84, kGcDmShips = 0x88, kGcDmWeapons = 0x8c, kGcDmDevices = 0x90,
                           kGcDmBroker = 0x100;
static constexpr uintptr_t kGcBrokerMissionService = 0x5c, kGcBrokerPlayerPath = 0xa4,
                           kGcBrokerShipsPath = 0xb0, kGcBrokerWeaponsPath = 0xbc, kGcBrokerDevicesPath = 0xc8;
static constexpr uintptr_t kGcServiceData = 0x04;
static constexpr uintptr_t kGcPlayerHasBits = 0x08, kGcPlayerCredits = 0x50, kGcPlayerMhaantiqs = 0x98,
                           kGcPlayerRevives = 0xd8, kGcPlayerBoosters = 0x24, kGcPlayerLevel = 0xd0;
static constexpr uint32_t kGcCreditsHasBit = 0x200, kGcMhaantiqsHasBit = 0x100000, kGcRevivesHasBit = 0x40000000,
                          kGcBoostersHasBit = 0x4;
static constexpr uintptr_t kGcDmListeners = 0x74, kGcDmListenersEnd = 0x78;
static constexpr uintptr_t kGcListenerGachaOpend = 0x64;

static constexpr int kGcChestPrice[3] = {25, 50, 100};  /* v38.25 precos Joelmir (dados ConfigGacha iguais) */
static constexpr const char* kGcChestName[3] = {"Mining", "Terran", "Nivelian"};
static const char* kGcKindName[3] = {"ship", "weapon", "device"};

static std::mt19937 g_gc_rng{std::random_device{}()};

/* v38.114 equilibrio completo docas (decisao Joelmir 2026-12-19,
 * declarado NAO-original): rolls INDEPENDENTES por categoria,
 * Mining/Terran/Nivelian: nave 8/12/18 (sem duplicada, igual entre
 * nao possuidas elegiveis por nivel, Gold incluida; todas
 * possuidas = compensacao creditos 1000/2000/4000), pecas
 * 40/35/30 (Mining 1 peca bronze70/prata25/ouro5; Terran 1-2
 * pecas 50/50 bronze55/prata40/ouro5; Nivelian 1-4 pecas
 * 25/35/25/15 bronze45/prata40/ouro15; kind uniforme
 * nave/arma/dispositivo, ouro de arma continua fora -> prata
 * Fase 4), creditos 40/50/60 (valores do pool reescalados ao
 * preco atual 25/50/100: Mining intacto, Terran metade, Nivelian
 * terco, arredondado), buff SO pecas BPP x1.5 1h 20/30/40 (sem
 * buff XP/creditos/timers; buff antigo ativo no save nao e
 * apagado, expira), revive proprio 10/20/30 de 1 por vez (sai do
 * registo de creditos). Sem nenhuma categoria concedida nao
 * debita (v38.25). Percentagens da tela = estes rolls. */
static constexpr int kGcShipPct[3] = {8, 12, 18};
static constexpr int kGcPartsPct[3] = {40, 35, 30};
static constexpr int kGcCreditsPct[3] = {40, 50, 60};
static constexpr int kGcBuffPct[3] = {20, 30, 40};
static constexpr int kGcRevivePct[3] = {10, 20, 30};
static constexpr int kGcShipCompCredits[3] = {1000, 2000, 4000};
static constexpr uint32_t kGcBppBoosterUid = 3064451628u;
static int GcRollPartTier(int type)
{
    static constexpr int kBronze[3] = {70, 55, 45};
    static constexpr int kSilver[3] = {25, 40, 40};
    const int roll = std::uniform_int_distribution<int>(0, 99)(g_gc_rng);
    if (roll < kBronze[type]) return 1;
    if (roll < kBronze[type] + kSilver[type]) return 2;
    return 3;
}
static int GcRollPartCount(int type)
{
    if (type == 0) return 1;
    const int roll = std::uniform_int_distribution<int>(0, 99)(g_gc_rng);
    if (type == 1) return roll < 50 ? 1 : 2;
    return roll < 25 ? 1 : roll < 60 ? 2 : roll < 85 ? 3 : 4;
}
static uint32_t GcGenericUid(int kind, int tier)
{
    for (const GachaRewardRec& r : kGachaRewards)
        for (int i = 0; i < r.nparts && i < 4; i++)
            if (r.parts[i].kind == kind && r.parts[i].tier == tier)
                return r.parts[i].uid;
    return 0;
}


/* ------------------------------------------------------------------ */
/* Conversion destinations (declared NAO-original, see header).       */
/* Concrete part tier from block_b's mission-drop table (669 entries */
/* v38.87 sem as 3 pecas Betty: docas nao dao pecas da Betty),      */
/* type 1 bronze/2 silver/3 gold); parts absent there (placeholder   */
/* 999 and non-drop variants) are never destinations.                 */
/* ------------------------------------------------------------------ */

static int GcConcreteTier(uint32_t uid)
{
    for (const block_b::BlueprintPartDrop& d : block_b::kBlueprintPartDrops)
        if (d.uid == uid) return d.type;
    return 0;
}

struct GcDest {
    const block_bp::BpItem* item;
    int slot;
    int amount;   /* current amountFound */
    int needed;
};

/* All eligible destinations for one generic part right now. */
static std::vector<GcDest> GcDestinations(uintptr_t dm, int kind, int tier)
{
    std::vector<GcDest> out;
    for (int i = 0; i < block_bp::kBpCount; i++) {
        const block_bp::BpItem* it = &block_bp::kBpItems[i];
        if (it->kind != kind) continue;
        int amounts[3], lock = -1;
        if (!block_bp::BpReadItem(dm, it, amounts, &lock)) continue;
        if (lock != 2) continue;  /* owned incomplete blueprint only */
        for (int j = 0; j < it->nparts && j < 3; j++) {
            if (it->parts[j].needed <= 0 || it->parts[j].needed >= 999) continue;
            if (amounts[j] < 0 || amounts[j] >= it->parts[j].needed) continue;
            if (GcConcreteTier(it->parts[j].uid) != tier) continue;
            out.push_back(GcDest{it, j, amounts[j], it->parts[j].needed});
        }
    }
    return out;
}

/* v38.78 Fase 4: estado das 11 (ordem da tabela = ordem do foco),
 * lido do save a cada peca (sequencial: completar dentro do mesmo
 * registo move o foco). Slot ausente amount=-1 = nao-destino
 * (BpSetPartAmount nem escreve slot ausente). */
struct GcFase3State {
    const Fase3WeaponDef* def;
    const block_bp::BpItem* item;
    int lock;
    int amounts[3];
    bool present;
};
static int GcFase3Scan(uintptr_t dm, GcFase3State out[11])
{
    int n = 0;
    for (int i = 0; i < kFase3Count && n < 11; i++) {
        const Fase3WeaponDef* def = &kFase3Weapons[i];
        GcFase3State st;
        st.def = def; st.item = nullptr; st.lock = -1; st.present = false;
        st.amounts[0] = st.amounts[1] = st.amounts[2] = -1;
        const int idx = block_bp::BpItemById(def->uid);
        if (idx >= 0) {
            st.item = &block_bp::kBpItems[idx];
            /* censo em runtime: item tem de ser a arma da tabela */
            if (st.item->kind == 1 && st.item->uid == def->uid && st.item->nparts == 3) {
                int amounts[3] = {-1, -1, -1};
                if (block_bp::BpReadItem(dm, st.item, amounts, &st.lock)) {
                    st.present = true;
                    for (int j = 0; j < 3; j++) st.amounts[j] = amounts[j];
                }
            } else {
                st.item = nullptr;
            }
        }
        out[n++] = st;
    }
    return n;
}
static bool GcFase3Missing(const GcFase3State& st, int slot)
{
    return st.present && st.lock == 2 && st.amounts[slot] >= 0 &&
           st.amounts[slot] < st.def->needed_new[slot];
}
/* Foco de doca: mais fraca com bronze OU prata em falta (quem so
 * falta ouro nao e foco: ouro so As/Veterano). -1 = nenhuma. */
static int GcDockFocusIdx(const GcFase3State st[11], int n)
{
    for (int i = 0; i < n; i++)
        if (GcFase3Missing(st[i], 0) || GcFase3Missing(st[i], 1)) return i;
    return -1;
}
/* Destino de uma peca de arma sorteada. tier_efetivo=min(sorteado,2)
 * (sem ouro nas docas). Bronze: primeira que precise de bronze
 * (transbordo). Prata: foco, slot prata se em falta senao bronze
 * (descida). Devolve false sem destino (compensacao decide fora). */
static bool GcWeaponDest(uintptr_t dm, int tier_sorteado, GcDest& dest,
                         int& tier_efetivo, int& foco_idx)
{
    tier_efetivo = tier_sorteado > 2 ? 2 : tier_sorteado;
    GcFase3State st[11];
    const int n = GcFase3Scan(dm, st);
    foco_idx = GcDockFocusIdx(st, n);
    if (tier_efetivo <= 1) {
        for (int i = 0; i < n; i++) {
            if (!GcFase3Missing(st[i], 0)) continue;
            dest = GcDest{st[i].item, 0, st[i].amounts[0], st[i].def->needed_new[0]};
            tier_efetivo = 1;
            return true;
        }
        return false;
    }
    if (foco_idx < 0) return false;
    const GcFase3State& f = st[foco_idx];
    const int slot = GcFase3Missing(f, 1) ? 1 : 0;
    dest = GcDest{f.item, slot, f.amounts[slot], f.def->needed_new[slot]};
    tier_efetivo = slot + 1;
    return true;
}
/* kind/tier de um uid generico do pool (138 uids consistentes);
 * false = desconhecido (preview mantem comportamento antigo). */
static bool GcGenericKindTier(uint32_t uid, int& kind, int& tier)
{
    for (const GachaRewardRec& r : kGachaRewards)
        for (int i = 0; i < r.nparts && i < 4; i++)
            if (r.parts[i].uid == uid) { kind = r.parts[i].kind; tier = r.parts[i].tier; return true; }
    return false;
}

/* ------------------------------------------------------------------ */
/* Save (shop pattern, null-guarded, all four writes attempted).      */
/* ------------------------------------------------------------------ */

static bool GachaSave(uintptr_t dm, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices)
{
    using SetStateFn = void (*)(uintptr_t, int);
    using SetCollectionFn = void (*)(uintptr_t, uintptr_t);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string*, uintptr_t);
    const uintptr_t broker = dm + kGcDmBroker;
    const uintptr_t fs = *(uintptr_t*)(broker);
    bool saved = fs != 0;
    if (fs) {
        saved = (((WriteFileFn)F_gc.write_file)(fs, (const std::string*)(broker + kGcBrokerPlayerPath), player) & 0xff) && saved;
        saved = (((WriteFileFn)F_gc.write_file)(fs, (const std::string*)(broker + kGcBrokerShipsPath), ships) & 0xff) && saved;
        saved = (((WriteFileFn)F_gc.write_file)(fs, (const std::string*)(broker + kGcBrokerWeaponsPath), weapons) & 0xff) && saved;
        saved = (((WriteFileFn)F_gc.write_file)(fs, (const std::string*)(broker + kGcBrokerDevicesPath), devices) & 0xff) && saved;
    }
    if (player) ((SetCollectionFn)F_gc.set_player)(dm, player);
    if (ships) ((SetCollectionFn)F_gc.set_ships)(dm, ships);
    if (weapons) ((SetCollectionFn)F_gc.set_weapons)(dm, weapons);
    if (devices) ((SetCollectionFn)F_gc.set_devices)(dm, devices);
    ((SetStateFn)F_gc.set_state)(dm, 4);
    return saved;
}

/* ------------------------------------------------------------------ */
/* Error popup (the stub's own path: "Failed" / message).              */
/* ------------------------------------------------------------------ */

static void GachaEmitError(uintptr_t dm, const char* title, const char* message)
{
    if (!F_gc.error_ctor || !F_gc.error_dtor || !F_gc.emit_error) return;
    using ErrorCtorFn = void (*)(uintptr_t, const std::string*, int);
    using ErrorDtorFn = void (*)(uintptr_t);
    using EmitErrorFn = void (*)(uintptr_t, const std::string*, uintptr_t);
    alignas(8) uint8_t errbuf[32];
    const std::string t(title), m(message);
    ((ErrorCtorFn)F_gc.error_ctor)((uintptr_t)errbuf, &m, 0);
    ((EmitErrorFn)F_gc.emit_error)(dm, &t, (uintptr_t)errbuf);
    ((ErrorDtorFn)F_gc.error_dtor)((uintptr_t)errbuf);
}

/* ------------------------------------------------------------------ */
/* Booster grant. Category 1=Credits, 2=XP, 3=Timers, 4=BPP.           */
/* Snapshot returned for rollback on save failure.                     */
/* ------------------------------------------------------------------ */

struct GcBoosterSnap {
    bool granted = false;
    bool created = false;
    uintptr_t field_off = 0;
    uint64_t old_value = 0;
    uint32_t old_hasbits = 0;
    uint32_t old_player_hasbits = 0;
};

static GcBoosterSnap GachaGrantBooster(uintptr_t player, int cat, uint32_t dur)
{
    GcBoosterSnap snap;
    if (!player || !F_gc.monotonic_time || !F_gc.boosters_ctor || !F_gc.op_new) return snap;
    uint32_t has_bit = 0;
    switch (cat) {
        case 1: snap.field_off = 0x28; has_bit = 0x8; break;   // Credits
        case 2: snap.field_off = 0x48; has_bit = 0x80; break;  // XP
        case 3: snap.field_off = 0x38; has_bit = 0x20; break;  // Timers
        case 4: snap.field_off = 0x18; has_bit = 0x2; break;   // BPP
        default: return snap;
    }
    snap.old_player_hasbits = *(uint32_t*)(player + kGcPlayerHasBits);
    uintptr_t boosters = *(uintptr_t*)(player + kGcPlayerBoosters);
    if (!boosters) {
        using OpNewFn = uintptr_t (*)(unsigned);
        using BoostersCtorFn = void (*)(uintptr_t);
        boosters = ((OpNewFn)F_gc.op_new)(0x60);
        if (!boosters) return snap;
        ((BoostersCtorFn)F_gc.boosters_ctor)(boosters);
        *(uintptr_t*)(player + kGcPlayerBoosters) = boosters;
        *(uint32_t*)(player + kGcPlayerHasBits) = *(uint32_t*)(player + kGcPlayerHasBits) | kGcBoostersHasBit;
        snap.created = true;
    }
    snap.old_value = *(uint64_t*)(boosters + snap.field_off);
    snap.old_hasbits = *(uint32_t*)(boosters + 0x08);
    using MonoFn = int64_t (*)();
    const int64_t now = ((MonoFn)F_gc.monotonic_time)();
    const int64_t cur = static_cast<int64_t>(snap.old_value);
    const int64_t until = (cur > now ? cur : now) + static_cast<int64_t>(dur);
    *(uint64_t*)(boosters + snap.field_off) = static_cast<uint64_t>(until);
    *(uint32_t*)(boosters + 0x08) = *(uint32_t*)(boosters + 0x08) | has_bit;
    snap.granted = true;
    return snap;
}

static void GachaRollbackBooster(uintptr_t player, const GcBoosterSnap& snap)
{
    if (!snap.granted || !player) return;
    uintptr_t boosters = *(uintptr_t*)(player + kGcPlayerBoosters);
    if (boosters && !snap.created) {
        *(uint64_t*)(boosters + snap.field_off) = snap.old_value;
        *(uint32_t*)(boosters + 0x08) = snap.old_hasbits;
    }
    if (snap.created) *(uintptr_t*)(player + kGcPlayerBoosters) = 0;
    *(uint32_t*)(player + kGcPlayerHasBits) = snap.old_player_hasbits;
}

/* ------------------------------------------------------------------ */
/* GachaRewardData (100 bytes) + UI notification.                      */
/* ------------------------------------------------------------------ */

struct GcVecU32 {
    uint32_t* begin = nullptr;
    uint32_t* end = nullptr;
    uint32_t* cap = nullptr;
};
struct GcVecPair {
    std::pair<uint32_t, int32_t>* begin = nullptr;
    std::pair<uint32_t, int32_t>* end = nullptr;
    std::pair<uint32_t, int32_t>* cap = nullptr;
};
struct GcRewardData {
    uint32_t loot_uid = 0;
    int32_t credits = 0, mhaantiqs = 0, revives = 0;
    GcVecU32 ships, weapons, devices, boosters, consumables;
    GcVecPair parts;
    GcVecU32 purchasable;
};
static_assert(sizeof(GcRewardData) == 100, "GachaRewardData must be 100 bytes");
static_assert(offsetof(GcRewardData, ships) == 0x10, "ships vec offset");
static_assert(offsetof(GcRewardData, parts) == 0x4c, "parts vec offset");
static_assert(offsetof(GcRewardData, purchasable) == 0x58, "purchasable vec offset");

static void GachaNotify(uintptr_t dm, const GcRewardData& data)
{
    using GachaOpendFn = void (*)(uintptr_t, uintptr_t);
    const uintptr_t lbegin = *(uintptr_t*)(dm + kGcDmListeners), lend = *(uintptr_t*)(dm + kGcDmListenersEnd);
    int notified = 0;
    for (uintptr_t it = lbegin; it < lend; it += 4) {
        const uintptr_t listener = *(uintptr_t*)it;
        if (!listener) continue;
        const uintptr_t vtbl = *(uintptr_t*)listener;
        if (!vtbl) continue;
        const uintptr_t fn = *(uintptr_t*)(vtbl + kGcListenerGachaOpend);
        if (!fn) continue;
        ((GachaOpendFn)fn)(listener, (uintptr_t)&data);
        ++notified;
    }
    glog("gacha: notified %d listener(s) (GuiUpdateMessage 171)", notified);
}

/* ------------------------------------------------------------------ */
/* The chest hook. Full replacement of LocalDataManager::openGachaChest. */
/* r0 = this (LocalDataManager*), r1 = GachaType (0/1/2). Returns void. */
/* ------------------------------------------------------------------ */

struct GcGrantedPart {
    const block_bp::BpItem* item;
    int slot;
    int old_amount;
    int old_hasbit; /* v38.77: rollback repoe valor+has-bit amountFound */
    uint32_t concrete_uid;
    int tier;
};

static void GachaOpenChest(uintptr_t dm, int type)
{
    using SetStateFn = void (*)(uintptr_t, int);
    using MessageOfTypeFn = uintptr_t (*)(uintptr_t, int, uint32_t);
    using AddShipFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t);

    if (type < 0 || type > 2) {
        glog("gacha: unknown chest type %d", type);
        return;
    }
    const int price = kGcChestPrice[type];
    const uintptr_t player = dm ? *(uintptr_t*)(dm + kGcDmPlayer) : 0;
    if (!player) {
        glog("gacha: no player, chest not opened");
        return;
    }
    const int64_t balance = static_cast<int64_t>(*(uint64_t*)(player + kGcPlayerMhaantiqs));
    if (balance < price) {
        glog("gacha: %s chest (%d MT) refused: balance %lld MT (sem debito)", kGcChestName[type], price,
             static_cast<long long>(balance));
        GachaEmitError(dm, "Failed", "Not enough Mhaan-Tiq");
        return;
    }

    /* v38.114 equilibrio completo (tabelas kGc*Pct acima): rolls
     * independentes nave/pecas/creditos/buff-pecas/revive. So os
     * creditos ainda saem de registo do pool (pesos originais
     * relativos, gating nivel v38.10) reescalado ao preco atual;
     * nave igual entre nao possuidas, pecas por kind/raridade,
     * buff so BPP, revive proprio 1. */
    const int level = static_cast<int>(*(uint32_t*)(player + kGcPlayerLevel));
    auto pick_category = [&](int category) -> const GachaRewardRec* {
        auto eligible = [&](const GachaRewardRec& r, bool filtered) {
            if (r.type != type + 1 || r.weight <= 0) return false;
            if (category == 2 && r.credits <= 0) return false;
            if (filtered && !((r.levelMin == 0 || level >= r.levelMin) &&
                              (r.levelMax == 9999 || level <= r.levelMax)))
                return false;
            return true;
        };
        for (int filtered = 1; filtered >= 0; filtered--) {
            double total = 0;
            for (const GachaRewardRec& r : kGachaRewards)
                if (eligible(r, filtered != 0)) total += r.weight;
            if (total <= 0) continue;
            double roll = std::uniform_real_distribution<double>(0.0, total)(g_gc_rng);
            const GachaRewardRec* last = nullptr;
            for (const GachaRewardRec& r : kGachaRewards) {
                if (!eligible(r, filtered != 0)) continue;
                last = &r;
                roll -= r.weight;
                if (roll <= 0) return &r;
            }
            return last;
        }
        return nullptr;
    };
    auto roll_pct = [&](int pct) {
        return std::uniform_int_distribution<int>(0, 9999)(g_gc_rng) < pct * 100;
    };
    const bool hit_ship = roll_pct(kGcShipPct[type]);
    const bool hit_parts = roll_pct(kGcPartsPct[type]);
    const bool hit_credits = roll_pct(kGcCreditsPct[type]);
    const bool hit_booster = roll_pct(kGcBuffPct[type]);
    const bool hit_revive = roll_pct(kGcRevivePct[type]);
    const GachaRewardRec* rec_credits = hit_credits ? pick_category(2) : nullptr;
    /* Nave v38.114: pool featured da caixa (distintas, gating nivel
     * original), igual entre NAO possuidas (lock!=6); todas
     * possuidas elegiveis = compensacao creditos declarada. */
    struct GcShipChoice { uint32_t ship_uid; uint32_t rec_uid; bool owned; };
    std::vector<GcShipChoice> ship_pool;
    if (hit_ship) {
        for (const GachaRewardRec& r : kGachaRewards) {
            if (r.type != type + 1 || r.weight <= 0 || !r.shipUid) continue;
            if (!((r.levelMin == 0 || level >= r.levelMin) &&
                  (r.levelMax == 9999 || level <= r.levelMax))) continue;
            bool seen = false;
            for (const GcShipChoice& c : ship_pool)
                if (c.ship_uid == r.shipUid) seen = true;
            if (seen) continue;
            bool owned = false;
            const int idx = block_bp::BpItemById(r.shipUid);
            if (idx >= 0) {
                int amounts[3], lock = -1;
                if (block_bp::BpReadItem(dm, &block_bp::kBpItems[idx], amounts, &lock))
                    owned = lock == 6;
            }
            ship_pool.push_back(GcShipChoice{r.shipUid, r.uid, owned});
        }
    }
    std::vector<GcShipChoice> ship_free;
    for (const GcShipChoice& c : ship_pool)
        if (!c.owned) ship_free.push_back(c);
    const bool ship_all_owned = hit_ship && !ship_pool.empty() && ship_free.empty();
    const GcShipChoice* ship_choice = nullptr;
    if (hit_ship && !ship_free.empty()) {
        std::uniform_int_distribution<size_t> dist(0, ship_free.size() - 1);
        ship_choice = &ship_free[dist(g_gc_rng)];
    }
    /* Pecas v38.114: quantidade/raridade por caixa, kind uniforme. */
    struct GcRolledPart { uint32_t uid; int kind; int tier; };
    std::vector<GcRolledPart> rolled_parts;
    if (hit_parts) {
        const int n = GcRollPartCount(type);
        for (int i = 0; i < n; i++) {
            const int kind = std::uniform_int_distribution<int>(0, 2)(g_gc_rng);
            const int tier = GcRollPartTier(type);
            rolled_parts.push_back(GcRolledPart{GcGenericUid(kind, tier), kind, tier});
        }
    }

    /* v38.78 Fase 4: sem preflight tudo-ou-nada; concessao peca a
     * peca, sem destino salta/compensa so essa peca. Log do foco. */
    if (hit_parts) {
        GcFase3State st[11];
        const int nst = GcFase3Scan(dm, st);
        const int fi = GcDockFocusIdx(st, nst);
        if (fi >= 0)
            glog("gacha: v38.78 Fase 4 foco docas %s (escala %d, pecas %d/%d %d/%d %d/%d, ouro so As/Veterano)",
                 st[fi].def->name, st[fi].def->scale,
                 st[fi].amounts[0], st[fi].def->needed_new[0],
                 st[fi].amounts[1], st[fi].def->needed_new[1],
                 st[fi].amounts[2], st[fi].def->needed_new[2]);
        else
            glog("gacha: v38.78 Fase 4 foco docas nenhum (11 completas/montadas ou so ouro em falta); peca de arma compensa creditos");
    }

    ((SetStateFn)F_gc.set_state)(dm, 5);
    const uintptr_t broker = dm + kGcDmBroker;
    /* v38.79 correcao crash docas: MissionService e subobjeto INLINE
     * do broker (broker+0x5c), nao ponteiro guardado nesse offset.
     * A v38.77/v38.78 desreferenciava *(broker+0x5c) e tratava a
     * primeira palavra do subobjeto como endereco do service: data/
     * proto saiam lixo e messageOfTypeWithUID crashava quando o roll
     * nave featured (20%) acertava (2a caixa Mining, debito nem
     * chegava a acontecer). Igual aos 4 call sites provados de
     * block_b: service = dm + kEvDmBroker + kEvBrokerMissionService. */
    const uintptr_t service = broker + kGcBrokerMissionService;
    const uintptr_t ships = *(uintptr_t*)(dm + kGcDmShips), weapons = *(uintptr_t*)(dm + kGcDmWeapons),
                    devices = *(uintptr_t*)(dm + kGcDmDevices);

    /* Snapshots for rollback. */
    const uint64_t old_credits = *(uint64_t*)(player + kGcPlayerCredits);
    const uint64_t old_revives = *(uint64_t*)(player + kGcPlayerRevives);
    const uint32_t old_hasbits = *(uint32_t*)(player + kGcPlayerHasBits);
    std::vector<GcGrantedPart> granted_parts;
    std::string parts_log;
    bool parts_ok = true;

    int comp_credits = 0;      /* v38.78 compensacao sem destino */
    int comp_tier = 0;         /* tier sorteado compensado (teto 1) */
    int parts_skipped = 0;     /* nave/dispositivo sem destino */
    if (hit_parts) {
        for (size_t i = 0; i < rolled_parts.size() && parts_ok; i++) {
            const GcRolledPart p = rolled_parts[i];
            if (!p.uid) continue;
            GcDest d;
            int tier_efetivo = p.tier;
            if (p.kind == 1) {
                int foco_idx = -1;
                if (!GcWeaponDest(dm, p.tier, d, tier_efetivo, foco_idx)) {
                    /* sem destino: candidata a compensacao pelo tier
                     * SORTEADO, teto 1/abertura, a de maior tier */
                    const int valor = p.tier >= 3 ? 600 : (p.tier == 2 ? 300 : 150);
                    if (p.tier > comp_tier) { comp_tier = p.tier; comp_credits = valor; }
                    char t[192];
                    snprintf(t, sizeof(t), "%s%u weapon tier%d sem destino (compensacao candidata %d creditos)",
                             parts_log.empty() ? "" : ", ", p.uid, p.tier, valor);
                    parts_log += t;
                    continue;
                }
            } else {
                std::vector<GcDest> dests = GcDestinations(dm, p.kind, p.tier);
                if (dests.empty()) {
                    parts_skipped++;
                    char t[160];
                    snprintf(t, sizeof(t), "%s%u %s tier%d sem destino (saltada, sem compensacao)",
                             parts_log.empty() ? "" : ", ", p.uid,
                             kGcKindName[p.kind <= 2 ? p.kind : 0], p.tier);
                    parts_log += t;
                    continue;
                }
                std::uniform_int_distribution<size_t> dist(0, dests.size() - 1);
                d = dests[dist(g_gc_rng)];
            }
            int old_hasbit = 0;
            if (!block_bp::BpSetPartAmount(dm, d.item, d.item->parts[d.slot].guid, d.amount + 1, &old_hasbit)) {
                parts_ok = false;
                break;
            }
            granted_parts.push_back(GcGrantedPart{d.item, d.slot, d.amount, old_hasbit, d.item->parts[d.slot].uid, tier_efetivo});
            int amounts[3], lock = -1;
            const bool present = block_bp::BpReadItem(dm, d.item, amounts, &lock) != 0;
            if (!present || amounts[d.slot] != d.amount + 1 ||
                block_bp::BpPartHasBit(dm, d.item, d.item->parts[d.slot].guid) != 1) { parts_ok = false; break; }
            char t[224];
            snprintf(t, sizeof(t), "%s%u %s tier%d->%d -> %s peca %u %d->%d/%d",
                     parts_log.empty() ? "" : ", ", p.uid, kGcKindName[p.kind <= 2 ? p.kind : 0],
                     p.tier, tier_efetivo,
                     d.item->name, d.item->parts[d.slot].uid, d.amount, d.amount + 1, d.needed);
            parts_log += t;
        }
    }

    /* v38.77 Fase 3: varredura lock 2<->3 das 11 dentro da transacao
     * das docas (depois das pecas, antes do debito/save unico);
     * completar a ultima peca numa caixa promove a lock 3 no mesmo
     * save, rollback repoe locks valor+bit. */
    Fase3LockChange fase3_lock_changes[11];
    int n_fase3_lock_changes = 0;
    if (parts_ok) {
        n_fase3_lock_changes = block_bp::BpSweepFase3Locks(dm, "docas", 0, 0, fase3_lock_changes, 11);
        if (n_fase3_lock_changes < 0) n_fase3_lock_changes = 0;
    }

    auto rollback = [&](const char* reason) {
        block_bp::BpRollbackFase3Locks(dm, fase3_lock_changes, n_fase3_lock_changes);
        for (const GcGrantedPart& g : granted_parts)
            block_bp::BpRestorePartAmount(dm, g.item, g.item->parts[g.slot].guid, g.old_amount, g.old_hasbit);
        *(uint64_t*)(player + kGcPlayerCredits) = old_credits;
        *(uint64_t*)(player + kGcPlayerRevives) = old_revives;
        *(uint64_t*)(player + kGcPlayerMhaantiqs) = static_cast<uint64_t>(balance);
        *(uint32_t*)(player + kGcPlayerHasBits) = old_hasbits;
        ((SetStateFn)F_gc.set_state)(dm, 4);
        glog("gacha: %s chest ROLLBACK (%s) — MT nao debitado, saldo %lld",
             kGcChestName[type], reason, static_cast<long long>(balance));
    };

    if (!parts_ok) {
        rollback("concessao de peca falhou apos preflight");
        GachaEmitError(dm, "Failed", "Reward could not be granted");
        return;
    }

    int credits_granted = 0, revives_granted = 0;
    /* v38.114 valores creditos reescalados ao preco atual:
     * Mining intacto, Terran metade (100->50 MT), Nivelian terco
     * (300->100 MT), arredondado. Compensacao nave todas possuidas
     * e compensacao peca sem destino somam aqui. */
    const int rec_credits_raw = (rec_credits && rec_credits->credits > 0) ? rec_credits->credits : 0;
    const int rec_credits_val = type == 0 ? rec_credits_raw
                                : type == 1 ? (rec_credits_raw + 1) / 2
                                            : (rec_credits_raw + 1) / 3;
    const int ship_comp_credits = ship_all_owned ? kGcShipCompCredits[type] : 0;
    if (rec_credits_val > 0 || comp_credits > 0 || ship_comp_credits > 0) {
        credits_granted = rec_credits_val + comp_credits + ship_comp_credits;
        *(uint64_t*)(player + kGcPlayerCredits) = old_credits + static_cast<uint64_t>(credits_granted);
        *(uint32_t*)(player + kGcPlayerHasBits) = *(uint32_t*)(player + kGcPlayerHasBits) | kGcCreditsHasBit;
    }
    if (hit_revive) {
        *(uint64_t*)(player + kGcPlayerRevives) = old_revives + 1;
        *(uint32_t*)(player + kGcPlayerHasBits) = *(uint32_t*)(player + kGcPlayerHasBits) | kGcRevivesHasBit;
        revives_granted = 1;
    }
    bool ship_granted = false, ship_duplicate = false;
    uint32_t ship_uid = 0;
    int ship_old_lock = -2;
    int ship_old_lock_hasbit = 0;
    const block_bp::BpItem* ship_item = nullptr;
    if (ship_choice && F_gc.message_of_type && F_gc.add_ship &&
        *(uintptr_t*)(service + 0x08) != broker + 0x04) {
        /* v38.79 guarda de layout fail-closed: se o subobjeto inline
         * nao tiver a forma esperada, salta SO a nave featured (log
         * uid/tipo); pecas/creditos/booster seguem e, se nada
         * conceder, o caminho anything=false nao debita. */
        glog("gacha: v38.79 nave featured uid %u tipo %u saltada fail-closed (layout service inesperado service+0x08=0x%08x esperado broker+0x04=0x%08x); outras categorias seguem, sem debito se nada conceder",
             ship_choice->ship_uid, kGcShipEntityType,
             (unsigned)*(uintptr_t*)(service + 0x08), (unsigned)(broker + 0x04));
    } else if (ship_choice && F_gc.message_of_type && F_gc.add_ship && service) {
        const int idx = block_bp::BpItemById(ship_choice->ship_uid);
        if (idx >= 0) {
            ship_item = &block_bp::kBpItems[idx];
            int amounts[3], lock = -1;
            if (block_bp::BpReadItem(dm, ship_item, amounts, &lock)) {
                ship_old_lock = lock;
                int hb = block_bp::BpLockHasBit(dm, ship_item);
                ship_old_lock_hasbit = hb > 0 ? 1 : 0;
            }
            ship_duplicate = (ship_old_lock == 6);
        }
        const uintptr_t data = *(uintptr_t*)(service + kGcServiceData);
        const uintptr_t proto = data ? *(uintptr_t*)(data) : 0;
        const uintptr_t entity = proto ? ((MessageOfTypeFn)F_gc.message_of_type)(proto, kGcShipEntityType, ship_choice->ship_uid) : 0;
        if (!entity)
            glog("gacha: v38.79 nave featured uid %u tipo %u entity null (proto=0x%08x messageOfTypeWithUID sem registo); nave saltada, outras categorias seguem, sem debito se nada conceder",
                 ship_choice->ship_uid, kGcShipEntityType, (unsigned)proto);
        const uintptr_t ship = entity ? ((AddShipFn)F_gc.add_ship)(service, entity, ships) : 0;
        ship_granted = ship != 0;
        ship_uid = ship_choice->ship_uid;
    }
    /* v38.114 buff SO pecas BPP x1.5 1h; sem XP/creditos/timers. */
    GcBoosterSnap booster = hit_booster ? GachaGrantBooster(player, 4, 3600)
                                        : GcBoosterSnap{};

    const bool anything = !granted_parts.empty() || credits_granted > 0 || revives_granted > 0 ||
                          ship_granted || booster.granted;
    if (!anything) {
        /* v38.25: abertura sem nenhuma categoria concedida (rolls
         * falharam, blueprint sem destino, ou featured/booster nao
         * concedido) NAO debita. */
        GachaRollbackBooster(player, booster);
        rollback("nenhuma categoria concedida");
        GachaEmitError(dm, "Failed", "No reward this time");
        return;
    }

    /* Debit exactly once (only when something was granted), then
     * save; save failure rolls back everything. */
    *(uint64_t*)(player + kGcPlayerMhaantiqs) = static_cast<uint64_t>(balance - price);
    *(uint32_t*)(player + kGcPlayerHasBits) = *(uint32_t*)(player + kGcPlayerHasBits) | kGcMhaantiqsHasBit;
    const bool saved = GachaSave(dm, player, ships, weapons, devices);
    if (!saved) {
        GachaRollbackBooster(player, booster);
        if (ship_granted && ship_item && ship_old_lock != 6)
            block_bp::BpRestoreLock(dm, ship_item, ship_old_lock >= 0 ? ship_old_lock : 0, ship_old_lock_hasbit);
        rollback("save falhou");
        GachaEmitError(dm, "Failed", "Reward could not be granted");
        return;
    }

    /* Notify UI with CONCRETE part IDs (server answer shape), only
     * rewards actually granted. loot_uid = first granted category
     * record (ship, parts, credits, booster). */
    GcRewardData data;
    /* v38.78: cadeia explicita null-safe; compensacao sem registo de
     * creditos usa o uid do registo de pecas. */
    uint32_t revive_rec_uid = 0;
    for (const GachaRewardRec& r : kGachaRewards)
        if (r.type == type + 1 && r.revives > 0) { revive_rec_uid = r.uid; break; }
    data.loot_uid = ship_granted ? ship_choice->rec_uid
                    : ship_comp_credits > 0 && !ship_pool.empty() ? ship_pool[0].rec_uid
                    : !rolled_parts.empty() && (!granted_parts.empty() || comp_credits > 0)
                          ? rolled_parts[0].uid
                    : rec_credits_val > 0 ? rec_credits->uid
                    : booster.granted ? kGcBppBoosterUid
                    : revives_granted > 0 ? revive_rec_uid : 0;
    data.credits = credits_granted;
    data.mhaantiqs = 0;
    data.revives = revives_granted;
    std::vector<uint32_t> ship_vec, booster_vec;
    std::vector<std::pair<uint32_t, int32_t>> part_vec;
    if (ship_granted) ship_vec.push_back(ship_uid);
    if (booster.granted) booster_vec.push_back(kGcBppBoosterUid);
    for (const GcGrantedPart& g : granted_parts)
        part_vec.emplace_back(g.concrete_uid, g.tier);
    auto fill_u32 = [](GcVecU32& v, std::vector<uint32_t>& src) {
        if (src.empty()) return;
        v.begin = src.data();
        v.end = src.data() + src.size();
        v.cap = v.end;
    };
    fill_u32(data.ships, ship_vec);
    fill_u32(data.boosters, booster_vec);
    if (!part_vec.empty()) {
        data.parts.begin = part_vec.data();
        data.parts.end = part_vec.data() + part_vec.size();
        data.parts.cap = data.parts.end;
    }
    GachaNotify(dm, data);

    glog("gacha: v38.115 open type=%d (%s) price=%d balance %lld -> %lld rolls nave%d=%d pecas%d=%d creditos%d=%d buff-pecas%d=%d revive%d=%d "
         "credits=%d (registo=%d reescalado, compensacao-peca=%d tier%d, compensacao-nave=%d) revives=%d parts_rolled=%d parts_granted=%d skipped=%d [%s] ship=%s%s booster-pecas=%s save=ok "
         "(equilibrio completo declarado NAO-original, precos 25/50/100, sem buff XP/creditos)",
         type, kGcChestName[type], price, static_cast<long long>(balance),
         static_cast<long long>(balance - price),
         kGcShipPct[type], hit_ship ? 1 : 0, kGcPartsPct[type], hit_parts ? 1 : 0,
         kGcCreditsPct[type], hit_credits ? 1 : 0, kGcBuffPct[type], hit_booster ? 1 : 0,
         kGcRevivePct[type], hit_revive ? 1 : 0,
         credits_granted, rec_credits_val, comp_credits, comp_tier, ship_comp_credits,
         revives_granted, (int)rolled_parts.size(),
         (int)granted_parts.size(), parts_skipped, parts_log.c_str(),
         ship_granted ? "granted" : (ship_all_owned ? "todas possuidas" : (hit_ship ? "NOT granted" : "none")),
         ship_duplicate ? " (duplicada inesperada)" : "",
         booster.granted ? "granted" : (hit_booster ? "NOT granted" : "none"));
}

/* v38.28 UI % docas (Joelmir 2026-12-13): a tela de recompensas
 * mostrava as % ORIGINAIS (nave 0,1%, booster 0,3%, creditos 92,6%)
 * porque GUI::ServerDataProxy::getGachaRewardPreviews (0x12b6274)
 * calcula chance = peso_acumulado/total*100 do pool original
 * (P(registo contem X), soma >100). Os rolls reais v38.25 sao
 * independentes nave20/blueprint25/creditos50/booster50. Este hook
 * chama o original (trampolim) e reescreve so o campo chance (+12)
 * de cada GachaRewardPreview (16B: +0 tipo, +4 uid, +8 peso acum.,
 * +12 chance%): featured tipo11 reparte 10/20/30 por doca, blueprint tipo12
 * reparte 25, booster tipo9 reparte 50 (reparticao proporcional ao
 * peso acumulado +8, odds relativas originais), creditos tipo0 = 50.
 * Revives tipo1 (moedas de vida): concedidos so junto do registo de
 * creditos -> 50 * P(revives|registo creditos) do pool da caixa.
 * Tipos sem roll (2 MT, 3/6 nave direta, 4/5/7/8 arma/device,
 * 10 consumivel): 0,0% declarado, nunca concedidos pelos rolls.
 * Nao toca rolls/precos/save. */
static uintptr_t g_gc_preview_tramp = 0;
struct GcPreview { uint32_t type; uint32_t uid; int32_t weight; float chance; };
static_assert(sizeof(GcPreview) == 16, "GachaRewardPreview 16B");
static void GachaPreviewsHook(uintptr_t out, uintptr_t self, int type)
{
    using Fn = void (*)(uintptr_t, uintptr_t, int);
    ((Fn)g_gc_preview_tramp)(out, self, type);
    if (!out || type < 0 || type > 2) return;
    GcPreview* begin = *(GcPreview**)out;
    GcPreview* end = *(GcPreview**)(out + 4);
    if (!begin || !end || end < begin || end - begin > 4096) return;
    /* v38.114 tela = sorteio real; v38.115 correcao Joelmir: buff
     * XP/creditos/timers REMOVIDOS da tela (nao 0%), planos com
     * percentagem real nunca 0 (desconhecido = media dos conhecidos
     * ou quota igual dos 40/35/30), plano ouro-arma e tipos sem
     * roll removidos da tela. Vector compactado, end ajustado. */
    static constexpr double kBronze[3] = {0.70, 0.55, 0.45};
    static constexpr double kSilver[3] = {0.25, 0.40, 0.40};
    static constexpr double kGold[3] = {0.05, 0.05, 0.15};
    int n_ship = 0, n_parts = 0, n_booster = 0, n_unknown_parts = 0;
    int group_count[3][4] = {};
    for (GcPreview* p = begin; p < end; ++p) {
        if (p->type == 11) n_ship++;
        else if (p->type == 9) n_booster++;
        else if (p->type == 12) {
            n_parts++;
            int kind = -1, tier = 0;
            if (GcGenericKindTier(p->uid, kind, tier) && kind >= 0 && kind <= 2 &&
                tier >= 1 && tier <= 3)
                group_count[kind][tier]++;
            else
                n_unknown_parts++;
        }
    }
    double known_parts_sum = 0.0;
    int known_parts = 0;
    for (GcPreview* p = begin; p < end; ++p) {
        switch (p->type) {
            case 0: p->chance = (float)kGcCreditsPct[type]; break;
            case 1: p->chance = (float)kGcRevivePct[type]; break;
            case 9:
                p->chance = p->uid == kGcBppBoosterUid ? (float)kGcBuffPct[type] : 0.0f;
                break;
            case 11:
                p->chance = n_ship > 0 ? (float)kGcShipPct[type] / (float)n_ship : 0.0f;
                break;
            case 12: {
                int kind = -1, tier = 0;
                if (!GcGenericKindTier(p->uid, kind, tier) || kind < 0 || kind > 2 ||
                    tier < 1 || tier > 3 || group_count[kind][tier] <= 0) {
                    p->chance = -1.0f;  /* desconhecido: preenchido abaixo, nunca 0 */
                    break;
                }
                double tier_prob = tier == 1 ? kBronze[type]
                                   : tier == 2 ? kSilver[type] : kGold[type];
                if (kind == 1 && tier == 3) tier_prob = 0.0;  /* ouro arma fora */
                if (kind == 1 && tier == 2) tier_prob += kGold[type];
                p->chance = (float)(kGcPartsPct[type] * (1.0 / 3.0) * tier_prob /
                                    group_count[kind][tier]);
                if (p->chance > 0.0f) { known_parts_sum += p->chance; known_parts++; }
                break;
            }
            default: p->chance = 0.0f; break;
        }
    }
    if (n_unknown_parts > 0) {
        const float fallback = known_parts > 0
            ? (float)(known_parts_sum / known_parts)
            : (n_parts > 0 ? (float)kGcPartsPct[type] / (float)n_parts : 0.0f);
        for (GcPreview* p = begin; p < end; ++p)
            if (p->type == 12 && p->chance < 0.0f) p->chance = fallback;
    }
    /* Compacta: fora da tela tudo com chance 0 (buff XP/creditos/
     * timers, plano ouro-arma, tipos sem roll). POD 16B, sem dtor. */
    GcPreview* write = begin;
    int removed_buff = 0, removed_zero = 0;
    for (GcPreview* p = begin; p < end; ++p) {
        if (p->chance <= 0.0f) {
            if (p->type == 9) removed_buff++; else removed_zero++;
            continue;
        }
        if (write != p) *write = *p;
        ++write;
    }
    const int previews_before = (int)(end - begin);
    *(GcPreview**)(out + 4) = write;
    glog("gacha: v38.115 UI %% docas type=%d previews=%d->%d nave%d igual(%d) pecas%d planos-reais-sem-zero desconhecidos%d creditos%d buff-pecas%d revive%d buff-XP-creditos-removidos-tela%d removidos-zero%d precos25/50/100",
         type, previews_before, (int)(write - begin), kGcShipPct[type], n_ship,
         kGcPartsPct[type], n_unknown_parts, kGcCreditsPct[type],
         kGcBuffPct[type], kGcRevivePct[type], removed_buff, removed_zero);
}
static void InstallGachaPreviewPct()
{
    const uintptr_t fn = resolve_sym2("_ZNK3GUI15ServerDataProxy22getGachaRewardPreviewsE9GachaType") & ~1u;
    static const uint16_t kHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
    if (!fn || (fn & 3) != 0 || check_hook(fn, kHead, 4, 0) != 1) {
        glog("gacha: getGachaRewardPreviews nao encontrado/prologo inesperado, UI %% originais ficam");
        g_hooks_expected++;
        hook_failed("gacha::getGachaRewardPreviews");
        return;
    }
    g_gc_preview_tramp = make_trampoline(fn, 8);
    if (!g_gc_preview_tramp ||
        !install_hook_stub(fn, (uintptr_t)&GachaPreviewsHook, "gacha::getGachaRewardPreviews")) {
        g_gc_preview_tramp = 0;
        glog("gacha: hook UI %% falhou, UI %% originais ficam");
        return;
    }
    glog("gacha: v38.115 UI %% docas instalado (nave8/12/18 igual sem duplicada, pecas40/35/30 planos-reais-sem-zero, creditos40/50/60, buff-pecas20/30/40, revive10/20/30, buff-XP-creditos-removidos-tela, precos25/50/100)");
}

/* ------------------------------------------------------------------ */
/* Install (fail-closed accounting).                                   */
/* ------------------------------------------------------------------ */

void InstallGacha()
{
    auto E = [&](const char* n) {
        const uintptr_t a = resolve_sym2(n);
        if (!a) glog("gacha: missing %s", n);
        return a;
    };
    F_gc.op_new = E("_Znwj");
    F_gc.set_state = E("_ZN17PlayerDataManager8setStateEN22PlayerDataManagerState4EnumE");
    F_gc.set_player = E("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE");
    F_gc.set_ships = E("_ZN17PlayerDataManager8setShipsERKN7network5model10CollectionE");
    F_gc.set_weapons = E("_ZN17PlayerDataManager10setWeaponsERKN7network5model10CollectionE");
    F_gc.set_devices = E("_ZN17PlayerDataManager10setDevicesERKN7network5model10CollectionE");
    F_gc.write_file = E("_ZN11progression9writeFileERN2ae8resource14RootFileSystemERKNSt6__ndk112basic_stringIcNS4_"
                        "11char_traitsIcEENS4_9allocatorIcEEEERKN8protobuf7MessageE");
    F_gc.message_of_type = E("_ZN5proto20messageOfTypeWithUIDEPNS_10CollectionEij");
    F_gc.add_ship = E("_ZN11progression11ServiceBase13addUniqueShipERKN5proto6EntityERN7network5model10CollectionE");
    F_gc.monotonic_time = E("_ZN11progression16getMonotonicTimeEv");
    F_gc.boosters_ctor = E("_ZN7network5model8BoostersC1Ev");
    F_gc.error_ctor = E("_ZN7network5ErrorC1ERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS0_"
                        "4Type4EnumE");
    F_gc.error_dtor = E("_ZN7network5ErrorD2Ev");
    F_gc.emit_error = E("_ZN17PlayerDataManager9emitErrorERKNSt6__ndk112basic_stringIcNS0_11char_traitsIcEENS0_"
                        "9allocatorIcEEEERKN7network5ErrorE");
    for (const uintptr_t* p = &F_gc.op_new; p <= &F_gc.emit_error; ++p)
        if (!*p) {
            glog("gacha: game functions not found, not installed");
            g_hooks_expected++;
            hook_failed("gacha::openGachaChest");
            return;
        }

    static const uint16_t kGachaHead[] = {0xb5b0, 0xaf02, 0xb08e, 0x4604};
    const uintptr_t open_chest = resolve_sym2("_ZN16LocalDataManager14openGachaChestE9GachaType") & ~1u;
    if (!open_chest || (open_chest & 3) != 0 ||
        check_hook(open_chest, kGachaHead, 4, (uintptr_t)&GachaOpenChest) != 1) {
        glog("gacha: openGachaChest prologue not as expected (0x%08lx), not installed",
             (unsigned long)open_chest);
        g_hooks_expected++;
        hook_failed("gacha::openGachaChest");
        return;
    }
    if (!install_hook_stub(open_chest, (uintptr_t)&GachaOpenChest, "gacha::openGachaChest")) {
        glog("gacha: hook not installed");
        return;
    }
    glog("gacha: docas v38.79 Fase 4 correcao installed (service inline broker+0x5c sem deref, guarda layout fail-closed nave featured, entity null log, Fase 4 A-E intacta; %d records pesos originais relativos por categoria, caixas 25/50/100 MT, v38.115 rolls nave8/12/18 sem duplicada igual nao possuidas compensacao1000/2000/4000 pecas40/35/30 creditos40/50/60 reescalados buff-pecas20/30/40 revive10/20/30 sem buff XP/creditos, sem recompensa nao debita, "
         "peca arma foco automatico mais fraca das 11 descida tier sem ouro docas ouro->prata, concessao peca a peca sem destino compensa 150/300/600 teto1, "
         "nave/dispositivo uniforme intacto, sem grant de teste, sem ensure-all; desenho declarado NAO-original)",
         kGachaRewardCount);
    InstallGachaPreviewPct();
    glog("gacha: v38.16 fix featured ship lookup entity objectType 4416422 (tag 57329890 nao e objectType; featured nunca concedia, rollback sem debitar)");
}

}  // namespace block_gacha

using block_gacha::InstallGacha;
