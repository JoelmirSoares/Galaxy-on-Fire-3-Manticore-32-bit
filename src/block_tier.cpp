/* block_tier.cpp — Block Tier: ship tier/MK upgrade (v38).
 *
 * Full replacement of the LocalDataManager::upgradeShip(unsigned) stub
 * (VA 0xf92a8c, prologue b5b0 af02, 0 mod 4, 8-byte hook). The UI chain
 * ShipUpgradeView::handleUpgradeTier -> ShipUpgradeMediator (state 4,
 * channel-11 listener, ShipData UID at +0x10) -> ServerDataProxy::
 * upgradeShip(uint) -> data-manager vtable +0x48 lands here with the
 * CURRENT ship entity UID (= Hash(saved shipId GUID)). There is no
 * target/cost/confirmation argument and no confirmation popup: the tap
 * is the commit, so every check below is fail-closed and runs BEFORE
 * any debit. Design: work/v38-tier-impl.md (base v37.1); safe decisions
 * applied here: existing target entry refused at ANY lockState,
 * applyCacheData with pre-checks, all-maxed gate re-verified on
 * ShipData, generated table cross-checked against ShipData, serialized
 * GUID rename (chosen over in-place string assign: the transform and
 * applyCacheData run on a temporary Collection, so the live collection
 * is untouched until publish and save-failure rollback is exact),
 * selectedShipId updated, ships saved BEFORE player with rollback,
 * emitError on every refusal, reentrancy guard.
 *
 * Identity: the saved ship identity is the shipId GUID string
 * (Ship field 22, std::string* at Ship+0x8c, has-bit 0x200000);
 * findShip(Collection&, uint) 0x1714564 Hash()es it. Upgrading renames
 * that one entry's GUID to the target entity GUID, preserving levels,
 * equipment, slots, blueprint config, decals, repair fields and
 * lockState 6. addUniqueShip is NOT used (it would create/promote a
 * separate entry and lose or duplicate progress).
 *
 * Cost/target/GUIDs come from tier_table.inc, generated from the same
 * v38.81 pdb that ships (311 TierUpgrade records, exact UpgradeCosts,
 * never the 900+100*T formula), and are cross-checked against the
 * ShipData the UI showed (+0x10 UID, +0x140 target UID, +0x144 cost).
 * Divergence refuses without debiting.
 *
 * Gate: ShipUpgradeView::setupTierButton 0x1349be4 only attaches the
 * buy button when all 4 component types (0..3) in the ShipData vector
 * at +0xe8 (element 0x40, type +0x0, level +0xc, levels vector
 * +0x20/+0x24 of 0x28-byte entries) are at max. The handler re-verifies
 * exactly that, plus ShipData::isUpgradedToMaxLevel() 0xff6b00, and is
 * stricter than the view where the view is sloppy (missing type reads
 * past the vector there; here it refuses). The original server gate is
 * unknown; imposing the proven UI gate locally is the declared
 * approximation.
 *
 * applyCacheData(Ship&, uint) 0x13ac998 normalizes the renamed entry to
 * the target: 4 components ensured and level clamped to the target
 * track (helper 0x13ace94), device slots resized to cache counts
 * (cache+0x44 active, +0x48 passive; progression::resize<DeviceSlot>
 * 0x13acec2 keeps the HEAD slots when shrinking — verified by
 * disassembly, contrary to the earlier tail claim — so slots are NOT
 * reordered here; displaced non-empty slots are logged and their
 * devices stay owned, just unequipped), blueprintConfig rebuilt for
 * the target (origin blueprint progress is lost: declared effect),
 * possibleDecalIds pruned to the target list. EntityCache is embedded
 * at ServiceBroker+0x04 (broker ctor 0x13af85c), cross-checked against
 * *(service+0x08) of the MissionService (+0x5c) and UpgradeService
 * (+0x74) before use.
 *
 * Save/publish skeleton follows LocalDataManager::
 * instantShipComponentUpgrade 0xf929ac (setState(5) ... setPlayer,
 * setShips, emitError on error, setState(4)), made atomic: validate
 * everything, transform on a temp Collection, debit, write ships file
 * BEFORE player file (crash between = upgrade without debit, benign;
 * the inverse would be debit without upgrade), then setPlayer +
 * setShips (CopyFrom into dm+0x88 + ShipDataRegistry::update, verified
 * in setShips 0xf9c648) BEFORE setState(4), so the mediator's channel-11
 * handler finds the target ShipData. On save failure: RAM debit and
 * selectedShipId rolled back, original files rewritten (player first,
 * then ships, same crash-benign order), original state republished,
 * error emitted. Weapons/devices collections are not touched.
 *
 * NOT in scope here: the useShipUpgradeTier data toggle (handler first,
 * toggle after), wingman1/2Id references to the origin GUID (Player
 * fields 35/36, offsets unproven — if the upgraded ship is referenced
 * as a wingman that reference is left as-is; named risk), weapon-class
 * restrictions of the target (equipment preserved as-is).
 */

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace block_tier {

#include "tier_table.inc"

/* ------------------------------------------------------------------ */
/* Layout constants (provenance in the header comment / tier impl)     */
/* ------------------------------------------------------------------ */
static constexpr uintptr_t kDmPlayer = 0x84;    // LocalDataManager: Player*
static constexpr uintptr_t kDmShips = 0x88;     // LocalDataManager: ships Collection*
static constexpr uintptr_t kDmRegistry = 0xcc;  // LocalDataManager: ShipDataRegistry*
static constexpr uintptr_t kDmBroker = 0x100;   // LocalDataManager: ServiceBroker (embedded)
static constexpr uintptr_t kBrokerFs = 0x00;    // ServiceBroker: RootFileSystem*
static constexpr uintptr_t kBrokerCache = 0x04; // ServiceBroker: EntityCache (embedded)
static constexpr uintptr_t kBrokerMissionService = 0x5c;
static constexpr uintptr_t kBrokerUpgradeService = 0x74;
static constexpr uintptr_t kServiceCachePtr = 0x08;  // ServiceBase: EntityCache*
static constexpr uintptr_t kBrokerPlayerPath = 0xa4; // ServiceBroker: player file path string
static constexpr uintptr_t kBrokerShipsPath = 0xb0;  // ServiceBroker: ships file path string

static constexpr uintptr_t kPlayerHasBits = 0x08;
static constexpr uintptr_t kPlayerHasBits2 = 0x0c;
static constexpr uintptr_t kPlayerMhaantiqs = 0x98;  // int64, field 21
static constexpr uint32_t kMhaantiqsHasBit = 0x100000;
static constexpr uintptr_t kPlayerSelectedShipId = 0xf0;  // std::string*, field 33
static constexpr uint32_t kSelectedShipIdHasBit = 0x1;    // in has-bits word 2 (+0xc)

static constexpr uintptr_t kCollectionEmbedded = 0x10;  // Collection: Embedded*
static constexpr uintptr_t kEmbeddedShips = 0xb0;       // Embedded: Ship* array
static constexpr uintptr_t kEmbeddedShipsCount = 0xb4;  // Embedded: ship count

static constexpr uintptr_t kShipHasBits = 0x08;
static constexpr uintptr_t kShipActiveSlots = 0x14;   // RepeatedPtrField<DeviceSlot>
static constexpr uintptr_t kShipGenerator = 0x38;     // ShipComponent*
static constexpr uintptr_t kShipLockState = 0x48;     // field 8; owned = 6
static constexpr uint32_t kShipLockStateHasBit = 0x80;
static constexpr uintptr_t kShipPassiveSlots = 0x50;  // RepeatedPtrField<DeviceSlot>
static constexpr uintptr_t kShipPlating = 0x60;       // ShipComponent*
static constexpr uintptr_t kShipReactor = 0x7c;       // ShipComponent*
static constexpr uintptr_t kShipId = 0x8c;            // std::string* GUID, field 22
static constexpr uint32_t kShipIdHasBit = 0x200000;
static constexpr uintptr_t kShipThrust = 0x90;        // ShipComponent*
static constexpr int32_t kLockOwned = 6;

static constexpr uintptr_t kComponentLevel = 0x10;  // ShipComponent: level

/* RepeatedPtrField (resize<DeviceSlot> 0x13acec2): elements, current,
 * total (allocated incl. cleared), capacity/arena word. */
static constexpr uintptr_t kRpfElements = 0x00;
static constexpr uintptr_t kRpfCurrent = 0x04;
static constexpr uintptr_t kRpfTotal = 0x08;

static constexpr uintptr_t kShipDataUid = 0x10;
static constexpr uintptr_t kShipDataMark = 0x98;
static constexpr uintptr_t kShipDataComponents = 0xe8;  // vector<ShipComponentState>
static constexpr uintptr_t kShipDataTierTarget = 0x140;
static constexpr uintptr_t kShipDataTierCost = 0x144;
static constexpr uintptr_t kStateType = 0x00;
static constexpr uintptr_t kStateLevel = 0x0c;
static constexpr uintptr_t kStateLevelsBegin = 0x20;
static constexpr uintptr_t kStateLevelsEnd = 0x24;
static constexpr uintptr_t kStateSize = 0x40;
static constexpr uintptr_t kLevelEntrySize = 0x28;

static constexpr uintptr_t kCacheTrackStride = 0x0c;  // 4 tracks at +0/+0xc/+0x18/+0x24
static constexpr uintptr_t kCacheActiveSlots = 0x44;
static constexpr uintptr_t kCachePassiveSlots = 0x48;

struct TierFns {
    uintptr_t set_state = 0;     // PlayerDataManager::setState(Enum)
    uintptr_t set_player = 0;    // LocalDataManager::setPlayer(const Player&)
    uintptr_t set_ships = 0;     // PlayerDataManager::setShips(const Collection&)
    uintptr_t emit_error = 0;    // PlayerDataManager::emitError(const std::string&, const Error&)
    uintptr_t error_ctor = 0;    // network::Error::Error(const std::string&, Type)
    uintptr_t error_dtor = 0;    // network::Error::~Error()
    uintptr_t write_file = 0;    // progression::writeFile(fs, path, Message&)
    uintptr_t serialize = 0;     // protobuf::MessageLite::SerializeToString(std::string*) const
    uintptr_t parse = 0;         // protobuf::MessageLite::ParseFromArray(const void*, int)
    uintptr_t find_ship = 0;     // network::model::findShip(Collection&, uint)
    uintptr_t hash = 0;          // Hash(const std::string&)
    uintptr_t registry_get = 0;  // DataRegistry<ShipData,uint>::get(const uint&)
    uintptr_t apply_cache = 0;   // progression::EntityCache::applyCacheData(Ship&, uint)
    uintptr_t get_ship_cache = 0;// progression::EntityCache::getShipCache(uint)
    uintptr_t coll_default = 0;  // network::model::Collection::default_instance()
    uintptr_t coll_new = 0;      // network::model::Collection::New() const
    uintptr_t is_maxed = 0;      // ShipData::isUpgradedToMaxLevel() const
    uintptr_t string_assign = 0; // std::__ndk1::basic_string::operator=(const basic_string&)
};
static TierFns F_tier;
static uintptr_t g_tier_tmp = 0;  // reused temp Collection (parse clears, setShips copies)
static bool g_tier_inflight = false;

/* libc++ std::string at address s (12 bytes, 32-bit), sanity-checked:
 * false on a null/garbled object instead of trusting size/pointer. */
static bool TierReadString(uintptr_t s, std::string* out)
{
    if (!s) return false;
    const uint8_t b = *(volatile uint8_t*)s;
    if (!(b & 1)) {
        const size_t n = b >> 1;
        if (n > 11) return false;
        *out = std::string((const char*)(s + 1), n);
        return true;
    }
    const uint32_t n = *(const uint32_t*)(s + 4);
    const char* p = *(char* const*)(s + 8);
    if (!p || n > 256) return false;
    *out = std::string(p, n);
    return true;
}

static void TierEmitError(uintptr_t dm, const char* title, const char* message)
{
    if (!F_tier.error_ctor || !F_tier.error_dtor || !F_tier.emit_error) return;
    using ErrorCtorFn = void (*)(uintptr_t, const std::string*, int);
    using ErrorDtorFn = void (*)(uintptr_t);
    using EmitErrorFn = void (*)(uintptr_t, const std::string*, uintptr_t);
    alignas(8) uint8_t errbuf[32];
    const std::string t(title), m(message);
    ((ErrorCtorFn)F_tier.error_ctor)((uintptr_t)errbuf, &m, 0);
    ((EmitErrorFn)F_tier.emit_error)(dm, &t, (uintptr_t)errbuf);
    ((ErrorDtorFn)F_tier.error_dtor)((uintptr_t)errbuf);
}

static const TierRow* TierLookup(uint32_t uid)
{
    int lo = 0, hi = kTierTableCount - 1;  // table sorted by origin_uid
    while (lo <= hi) {
        const int mid = lo + (hi - lo) / 2;
        if (kTierTable[mid].origin_uid == uid) return &kTierTable[mid];
        if (kTierTable[mid].origin_uid < uid) lo = mid + 1;
        else hi = mid - 1;
    }
    return nullptr;
}

/* Scan a ships Collection in memory. Counts entries by exact GUID and
 * by Hash (collision guard), records lockStates. False = garbled
 * collection (fail-closed), never a guess. */
struct TierScan {
    int total = 0;
    int origin_count = 0;
    int target_count = 0;
    int origin_hash_count = 0;
    int target_hash_count = 0;
    int32_t origin_lock = -1;
    int32_t target_lock = -1;
    uintptr_t origin_ship = 0;
    uintptr_t target_ship = 0;
};

static bool TierScanShips(uintptr_t ships, const TierRow& row, TierScan* scan)
{
    using HashFn = uint32_t (*)(const std::string*);
    *scan = TierScan();
    if (!ships) return false;
    const uintptr_t embedded = *(uintptr_t*)(ships + kCollectionEmbedded);
    if (!embedded) return false;
    const uintptr_t array = *(uintptr_t*)(embedded + kEmbeddedShips);
    const int32_t count = *(int32_t*)(embedded + kEmbeddedShipsCount);
    if (count < 0 || count > 4096 || (count > 0 && !array)) return false;
    scan->total = count;
    for (int32_t i = 0; i < count; i++) {
        const uintptr_t ship = *(uintptr_t*)(array + 4 * i);
        if (!ship) return false;
        const uint32_t bits = *(uint32_t*)(ship + kShipHasBits);
        if (!(bits & kShipIdHasBit)) continue;  // no identity: cannot be origin/target
        std::string guid;
        if (!TierReadString(*(uintptr_t*)(ship + kShipId), &guid)) return false;
        const int32_t lock = (bits & kShipLockStateHasBit)
                                 ? *(int32_t*)(ship + kShipLockState) : -1;
        const uint32_t h = ((HashFn)F_tier.hash)(&guid);
        if (h == row.origin_uid) scan->origin_hash_count++;
        if (h == row.target_uid) scan->target_hash_count++;
        if (guid == row.origin_guid) {
            scan->origin_count++;
            scan->origin_lock = lock;
            scan->origin_ship = ship;
        }
        if (guid == row.target_guid) {
            scan->target_count++;
            scan->target_lock = lock;
            scan->target_ship = ship;
        }
    }
    return true;
}

/* ------------------------------------------------------------------ */
/* Serialized rename: Collection{1: Embedded{11: Ship{22: shipId}}}    */
/* Strict proto walk; every field except the one renamed shipId is     */
/* copied byte-for-byte. Any malformed input refuses.                  */
/* ------------------------------------------------------------------ */
struct TierField {
    uint32_t number = 0;
    uint32_t wire = 0;
    uint64_t value = 0;      // wire 0
    size_t raw_off = 0;      // whole field (tag+payload) in the source
    size_t raw_len = 0;
    size_t val_off = 0;      // payload (wire 2: the bytes)
    size_t val_len = 0;
};

static bool TierProtoFields(const std::string& b, std::vector<TierField>* out)
{
    out->clear();
    size_t i = 0;
    auto varint = [&](uint64_t* v) {
        *v = 0;
        for (int shift = 0; shift < 70; shift += 7) {
            if (i >= b.size()) return false;
            const uint8_t c = static_cast<uint8_t>(b[i++]);
            if (shift < 64) *v |= static_cast<uint64_t>(c & 0x7f) << shift;
            if (!(c & 0x80)) return true;
        }
        return false;
    };
    while (i < b.size()) {
        TierField f;
        f.raw_off = i;
        uint64_t tag = 0;
        if (!varint(&tag)) return false;
        f.number = static_cast<uint32_t>(tag >> 3);
        f.wire = static_cast<uint32_t>(tag & 7);
        if (f.number == 0) return false;
        if (f.wire == 0) {
            if (!varint(&f.value)) return false;
        } else if (f.wire == 2) {
            uint64_t len = 0;
            if (!varint(&len) || len > b.size() - i) return false;
            f.val_off = i;
            f.val_len = static_cast<size_t>(len);
            i += f.val_len;
        } else if (f.wire == 1) {
            if (b.size() - i < 8) return false;
            i += 8;
        } else if (f.wire == 5) {
            if (b.size() - i < 4) return false;
            i += 4;
        } else {
            return false;  // groups / reserved wires: refuse, do not guess
        }
        f.raw_len = i - f.raw_off;
        out->push_back(f);
    }
    return i == b.size();
}

static void TierVarint(std::string* o, uint64_t v)
{
    while (v >= 0x80) {
        *o += static_cast<char>(v | 0x80);
        v >>= 7;
    }
    *o += static_cast<char>(v);
}

static void TierBytesField(std::string* o, uint32_t number, const std::string& payload)
{
    TierVarint(o, (static_cast<uint64_t>(number) << 3) | 2);
    TierVarint(o, payload.size());
    *o += payload;
}

struct TierRenameStats {
    int ships = 0;
    int origin = 0;
    int target = 0;
    int32_t origin_lock = -1;
};

/* Rebuild one Ship message, renaming field 22 origin->target GUID. */
static bool TierRenameShip(const std::string& ship, const TierRow& row,
                           std::string* out, TierRenameStats* stats)
{
    std::vector<TierField> fields;
    if (!TierProtoFields(ship, &fields)) return false;
    int ship_ids = 0;
    bool is_origin = false, is_target = false;
    int32_t lock = -1;
    for (const TierField& f : fields) {
        if (f.number == 22) {  // shipId
            if (f.wire != 2) return false;  // GUID string, never a varint UID
            ship_ids++;
            const std::string guid = ship.substr(f.val_off, f.val_len);
            if (guid == row.origin_guid) is_origin = true;
            if (guid == row.target_guid) is_target = true;
        } else if (f.number == 8 && f.wire == 0) {  // lockState
            lock = static_cast<int32_t>(f.value);
        }
    }
    if (ship_ids > 1) return false;
    stats->ships++;
    if (is_target) stats->target++;
    if (!is_origin) {
        *out = ship;  // untouched, byte-identical
        return true;
    }
    stats->origin++;
    stats->origin_lock = lock;
    out->clear();
    for (const TierField& f : fields) {
        if (f.number == 22)
            TierBytesField(out, 22, row.target_guid);
        else
            out->append(ship, f.raw_off, f.raw_len);
    }
    return true;
}

static bool TierRenameCollection(const std::string& bytes, const TierRow& row,
                                 std::string* out, TierRenameStats* stats)
{
    *stats = TierRenameStats();
    std::vector<TierField> top;
    if (!TierProtoFields(bytes, &top)) return false;
    out->clear();
    bool saw_embedded = false;
    for (const TierField& f : top) {
        if (f.number != 1 || f.wire != 2) {  // not Embedded: copy raw
            out->append(bytes, f.raw_off, f.raw_len);
            continue;
        }
        saw_embedded = true;
        const std::string embedded = bytes.substr(f.val_off, f.val_len);
        std::vector<TierField> items;
        if (!TierProtoFields(embedded, &items)) return false;
        std::string new_embedded;
        for (const TierField& item : items) {
            if (item.number != 11 || item.wire != 2) {  // not a ship: copy raw
                new_embedded.append(embedded, item.raw_off, item.raw_len);
                continue;
            }
            std::string new_ship;
            if (!TierRenameShip(embedded.substr(item.val_off, item.val_len),
                                row, &new_ship, stats))
                return false;
            TierBytesField(&new_embedded, 11, new_ship);
        }
        TierBytesField(out, 1, new_embedded);
    }
    return saw_embedded;
}

/* Temp Collection via default_instance()->New(), reused across calls:
 * ParseFromArray clears before parsing (the loader's EvParse pattern)
 * and setShips CopyFrom()s out of it, so reuse cannot leak state into
 * the live collection. */
static uintptr_t TierTmpCollection()
{
    if (!g_tier_tmp) {
        using DefaultFn = uintptr_t (*)();
        using NewFn = uintptr_t (*)(uintptr_t);
        const uintptr_t def = ((DefaultFn)F_tier.coll_default)();
        if (def) g_tier_tmp = ((NewFn)F_tier.coll_new)(def);
    }
    return g_tier_tmp;
}

static bool TierParseInto(uintptr_t msg, const std::string& blob)
{
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    return msg && (((ParseFn)F_tier.parse)(msg, blob.data(),
                                           static_cast<int>(blob.size())) & 0xff) != 0;
}

static bool TierSerialize(uintptr_t msg, std::string* out)
{
    using SerializeFn = void (*)(uintptr_t, std::string*);
    out->clear();
    if (!msg) return false;
    ((SerializeFn)F_tier.serialize)(msg, out);
    return !out->empty();
}

/* Slot counts of one RepeatedPtrField<DeviceSlot> on a ship, with
 * sanity bounds. False = garbled. */
static bool TierSlotCount(uintptr_t ship, uintptr_t field, int32_t* current)
{
    const uintptr_t rpf = ship + field;
    const uintptr_t elements = *(uintptr_t*)(rpf + kRpfElements);
    const int32_t cur = *(int32_t*)(rpf + kRpfCurrent);
    const int32_t total = *(int32_t*)(rpf + kRpfTotal);
    if (cur < 0 || cur > 64 || total < cur || total > 256) return false;
    if (total > 0 && !elements) return false;
    *current = cur;
    return true;
}

static void TierComponentLevels(uintptr_t ship, int32_t levels[4])
{
    static constexpr uintptr_t kComponents[4] = {
        kShipGenerator, kShipPlating, kShipReactor, kShipThrust};
    for (int i = 0; i < 4; i++) {
        const uintptr_t comp = ship ? *(uintptr_t*)(ship + kComponents[i]) : 0;
        levels[i] = comp ? *(int32_t*)(comp + kComponentLevel) : -1;
    }
}

/* ------------------------------------------------------------------ */
/* Handler: LocalDataManager::upgradeShip(uint) replacement            */
/* ------------------------------------------------------------------ */
static void TierUpgradeShipHook(uintptr_t dm, uint32_t uid)
{
    using SetStateFn = void (*)(uintptr_t, int);
    using SetCollectionFn = void (*)(uintptr_t, uintptr_t);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string*, uintptr_t);

    if (!dm) {
        glog("tier: upgradeShip uid=%u with no data manager, ignored", uid);
        return;
    }
    if (g_tier_inflight) {
        /* The outer call owns the state machine; a nested emitError /
         * setState here could disturb the mediator mid-commit. */
        glog("tier: refuse uid=%u why=reentrant (nested call ignored)", uid);
        return;
    }
    g_tier_inflight = true;
    struct InflightGuard { ~InflightGuard() { g_tier_inflight = false; } } guard;

    /* Native skeleton: enter the busy state even on refusal, so the
     * mediator (channel-11 listener, state 4) is released/refreshed. */
    ((SetStateFn)F_tier.set_state)(dm, 5);
    auto refuse = [&](const char* why, const char* message) {
        glog("tier: refuse uid=%u why=%s", uid, why);
        TierEmitError(dm, "Failed", message);
        ((SetStateFn)F_tier.set_state)(dm, 4);
    };

    const uintptr_t player = *(uintptr_t*)(dm + kDmPlayer);
    const uintptr_t ships = *(uintptr_t*)(dm + kDmShips);
    const uintptr_t registry = *(uintptr_t*)(dm + kDmRegistry);
    const uintptr_t broker = dm + kDmBroker;
    const uintptr_t fs = *(uintptr_t*)(broker + kBrokerFs);
    if (!player || !ships || !registry || !fs)
        return refuse("not-loaded", "Not implemented");

    const TierRow* row = TierLookup(uid);
    if (!row) return refuse("no-tierupgrade", "Ship cannot be upgraded");
    if (row->target_uid == uid)
        return refuse("self-target", "Ship cannot be upgraded");
    if (row->cost_mt <= 0 || row->cost_mt > 100000)
        return refuse("bad-cost", "Not implemented");

    /* Cross-check the table against the ShipData the UI showed. */
    using RegistryGetFn = uintptr_t (*)(uintptr_t, const uint32_t*);
    const uintptr_t sd = ((RegistryGetFn)F_tier.registry_get)(registry, &uid);
    if (!sd || *(uint32_t*)(sd + kShipDataUid) != uid ||
        *(uint32_t*)(sd + kShipDataTierTarget) != row->target_uid ||
        *(int32_t*)(sd + kShipDataTierCost) != row->cost_mt) {
        glog("tier: shipdata mismatch uid=%u sd=0x%08lx sd_uid=%u sd_target=%u sd_cost=%d "
             "table target=%u cost=%d",
             uid, (unsigned long)sd,
             sd ? *(uint32_t*)(sd + kShipDataUid) : 0,
             sd ? *(uint32_t*)(sd + kShipDataTierTarget) : 0,
             sd ? *(int32_t*)(sd + kShipDataTierCost) : 0,
             row->target_uid, row->cost_mt);
        return refuse("shipdata-mismatch", "Not implemented");
    }
    const int32_t mark = *(int32_t*)(sd + kShipDataMark);

    /* All-maxed gate, re-verified exactly as setupTierButton proves it
     * (types 0..3, level >= levels-vector size), plus the native
     * isUpgradedToMaxLevel as an independent signal. */
    const uintptr_t comp_begin = *(uintptr_t*)(sd + kShipDataComponents);
    const uintptr_t comp_end = *(uintptr_t*)(sd + kShipDataComponents + 4);
    if (!comp_begin || comp_end < comp_begin ||
        (comp_end - comp_begin) % kStateSize != 0 ||
        (comp_end - comp_begin) / kStateSize != 4)
        return refuse("gate-shape", "Upgrade all components first");
    int32_t gate_level[4] = {-1, -1, -1, -1};
    int32_t gate_max[4] = {-1, -1, -1, -1};
    for (uintptr_t state = comp_begin; state < comp_end; state += kStateSize) {
        const int32_t type = *(int32_t*)(state + kStateType);
        if (type < 0 || type > 3 || gate_level[type] != -1)
            return refuse("gate-shape", "Upgrade all components first");
        const uintptr_t lv_begin = *(uintptr_t*)(state + kStateLevelsBegin);
        const uintptr_t lv_end = *(uintptr_t*)(state + kStateLevelsEnd);
        if (!lv_begin || lv_end < lv_begin ||
            (lv_end - lv_begin) % kLevelEntrySize != 0)
            return refuse("gate-shape", "Upgrade all components first");
        gate_max[type] = static_cast<int32_t>((lv_end - lv_begin) / kLevelEntrySize);
        gate_level[type] = *(int32_t*)(state + kStateLevel);
        if (gate_max[type] < 1 || gate_max[type] > 16)
            return refuse("gate-shape", "Upgrade all components first");
    }
    using IsMaxedFn = uint32_t (*)(uintptr_t);
    const bool native_maxed =
        (((IsMaxedFn)F_tier.is_maxed)(sd) & 0xff) != 0;
    for (int type = 0; type < 4; type++) {
        if (gate_level[type] < gate_max[type] || !native_maxed) {
            glog("tier: not maxed uid=%u levels=%d/%d %d/%d %d/%d %d/%d native=%d",
                 uid, gate_level[0], gate_max[0], gate_level[1], gate_max[1],
                 gate_level[2], gate_max[2], gate_level[3], gate_max[3],
                 native_maxed ? 1 : 0);
            return refuse("not-maxed", "Upgrade all components first");
        }
    }

    /* Saved-entry checks: unique owned origin, no target entry at any
     * lockState (safe decision; merge semantics of the original server
     * are unknown, never duplicate silently). */
    TierScan scan;
    if (!TierScanShips(ships, *row, &scan))
        return refuse("ships-garbled", "Not implemented");
    if (scan.origin_count != 1 || scan.origin_hash_count != 1)
        return refuse("duplicate-origin", "Not implemented");
    if (scan.origin_lock != kLockOwned)
        return refuse("origin-not-owned", "Not implemented");
    if (scan.target_count != 0 || scan.target_hash_count != 0) {
        glog("tier: target already present uid=%u -> %u count=%d lock=%d",
             uid, row->target_uid, scan.target_count, scan.target_lock);
        return refuse("target-entry-exists", "Target ship already in hangar");
    }

    const int64_t balance = static_cast<int64_t>(*(uint64_t*)(player + kPlayerMhaantiqs));
    if (balance < row->cost_mt) {
        glog("tier: insufficient uid=%u cost=%d balance=%lld",
             uid, row->cost_mt, static_cast<long long>(balance));
        return refuse("insufficient", "Not enough Mhaan-Tiq");
    }

    /* selectedShipId: only rewritten when it names the origin exactly
     * (a 36-char GUID string object of its own, never the shared
     * default), via the game's own string operator=. */
    const uintptr_t selected_ptr = *(uintptr_t*)(player + kPlayerSelectedShipId);
    std::string selected;
    const bool selected_readable =
        (*(uint32_t*)(player + kPlayerHasBits2) & kSelectedShipIdHasBit) &&
        TierReadString(selected_ptr, &selected);
    const bool selected_was_origin = selected_readable && selected == row->origin_guid;

    /* Prepare the transformed collection BEFORE debiting. */
    std::string old_bytes, new_bytes;
    if (!TierSerialize(ships, &old_bytes))
        return refuse("serialize", "Not implemented");
    TierRenameStats stats;
    if (!TierRenameCollection(old_bytes, *row, &new_bytes, &stats) ||
        stats.ships != scan.total || stats.origin != 1 || stats.target != 0 ||
        stats.origin_lock != kLockOwned || new_bytes.size() != old_bytes.size()) {
        glog("tier: transform mismatch uid=%u ships=%d/%d origin=%d target=%d lock=%d size=%zu/%zu",
             uid, stats.ships, scan.total, stats.origin, stats.target,
             stats.origin_lock, new_bytes.size(), old_bytes.size());
        return refuse("transform", "Not implemented");
    }
    const uintptr_t tmp = TierTmpCollection();
    if (!tmp || !TierParseInto(tmp, new_bytes))
        return refuse("transform-parse", "Not implemented");
    using FindShipFn = uintptr_t (*)(uintptr_t, uint32_t);
    const uintptr_t new_ship = ((FindShipFn)F_tier.find_ship)(tmp, row->target_uid);
    TierScan tmp_scan;
    if (!new_ship || !TierScanShips(tmp, *row, &tmp_scan) ||
        tmp_scan.total != scan.total || tmp_scan.target_count != 1 ||
        tmp_scan.origin_count != 0 || tmp_scan.target_lock != kLockOwned ||
        tmp_scan.target_ship != new_ship)
        return refuse("transform-verify", "Not implemented");

    /* applyCacheData pre-checks (on the temp entry only). */
    const uintptr_t entity_cache = broker + kBrokerCache;
    if (*(uintptr_t*)(broker + kBrokerMissionService + kServiceCachePtr) != entity_cache ||
        *(uintptr_t*)(broker + kBrokerUpgradeService + kServiceCachePtr) != entity_cache)
        return refuse("cache-mismatch", "Not implemented");
    using GetShipCacheFn = uintptr_t (*)(uintptr_t, uint32_t);
    const uintptr_t cache =
        ((GetShipCacheFn)F_tier.get_ship_cache)(entity_cache, row->target_uid);
    if (!cache) return refuse("cache-missing", "Not implemented");
    const int32_t cache_active = *(int32_t*)(cache + kCacheActiveSlots);
    const int32_t cache_passive = *(int32_t*)(cache + kCachePassiveSlots);
    if (cache_active < 0 || cache_active > 16 ||
        cache_passive < 0 || cache_passive > 16) {
        glog("tier: implausible cache slots uid=%u -> %u active=%d passive=%d",
             uid, row->target_uid, cache_active, cache_passive);
        return refuse("cache-slots", "Not implemented");
    }
    int32_t track_count[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4; i++) {
        const uintptr_t track = cache + i * kCacheTrackStride;
        const uintptr_t begin = *(uintptr_t*)(track);
        const uintptr_t end = *(uintptr_t*)(track + 4);
        if (!begin || end < begin || (end - begin) % 8 != 0)
            return refuse("cache-track", "Not implemented");
        track_count[i] = static_cast<int32_t>((end - begin) / 8);
        if (track_count[i] < 1 || track_count[i] > 16)
            return refuse("cache-track", "Not implemented");
    }
    int32_t slots_before[2] = {0, 0};
    if (!TierSlotCount(new_ship, kShipActiveSlots, &slots_before[0]) ||
        !TierSlotCount(new_ship, kShipPassiveSlots, &slots_before[1]))
        return refuse("slots-garbled", "Not implemented");
    int32_t levels_before[4];
    TierComponentLevels(new_ship, levels_before);
    const int32_t displaced_active =
        slots_before[0] > cache_active ? slots_before[0] - cache_active : 0;
    const int32_t displaced_passive =
        slots_before[1] > cache_passive ? slots_before[1] - cache_passive : 0;
    if (displaced_active || displaced_passive)
        glog("tier: slot shrink uid=%u -> %u active %d->%d passive %d->%d "
             "(head slots kept, tail devices unequipped but still owned)",
             uid, row->target_uid, slots_before[0], cache_active,
             slots_before[1], cache_passive);

    using ApplyCacheFn = void (*)(uintptr_t, uintptr_t, uint32_t);
    ((ApplyCacheFn)F_tier.apply_cache)(entity_cache, new_ship, row->target_uid);

    /* Post-apply verification before any debit. */
    int32_t slots_after[2] = {0, 0};
    int32_t levels_after[4];
    TierComponentLevels(new_ship, levels_after);
    TierScan applied_scan;
    bool applied_ok = TierSlotCount(new_ship, kShipActiveSlots, &slots_after[0]) &&
                      TierSlotCount(new_ship, kShipPassiveSlots, &slots_after[1]) &&
                      slots_after[0] == cache_active &&
                      slots_after[1] == cache_passive &&
                      TierScanShips(tmp, *row, &applied_scan) &&
                      applied_scan.target_count == 1 &&
                      applied_scan.origin_count == 0 &&
                      applied_scan.target_lock == kLockOwned &&
                      applied_scan.target_ship == new_ship;
    for (int i = 0; i < 4 && applied_ok; i++)
        if (levels_after[i] < 0 || levels_after[i] > track_count[i])
            applied_ok = false;
    if (!applied_ok) {
        glog("tier: applyCacheData post-check failed uid=%u -> %u slots=%d/%d levels=%d %d %d %d",
             uid, row->target_uid, slots_after[0], slots_after[1],
             levels_after[0], levels_after[1], levels_after[2], levels_after[3]);
        return refuse("apply-cache", "Not implemented");
    }

    /* Commit in RAM: exact debit + selectedShipId. */
    *(uint64_t*)(player + kPlayerMhaantiqs) =
        static_cast<uint64_t>(balance - row->cost_mt);
    *(uint32_t*)(player + kPlayerHasBits) =
        *(uint32_t*)(player + kPlayerHasBits) | kMhaantiqsHasBit;
    if (selected_was_origin) {
        using StringAssignFn = void (*)(uintptr_t, const std::string*);
        const std::string target_guid(row->target_guid);
        ((StringAssignFn)F_tier.string_assign)(selected_ptr, &target_guid);
        std::string check;
        if (!TierReadString(selected_ptr, &check) || check != row->target_guid) {
            const std::string origin_guid(row->origin_guid);
            ((StringAssignFn)F_tier.string_assign)(selected_ptr, &origin_guid);
            *(uint64_t*)(player + kPlayerMhaantiqs) = static_cast<uint64_t>(balance);
            return refuse("selected-assign", "Not implemented");
        }
    }

    /* Persist ships BEFORE player; check each write, no short-circuit
     * hiding which one failed. */
    const bool ok_ships = (((WriteFileFn)F_tier.write_file)(
                               fs, (const std::string*)(broker + kBrokerShipsPath),
                               tmp) & 0xff) != 0;
    const bool ok_player = ok_ships && (((WriteFileFn)F_tier.write_file)(
                                            fs, (const std::string*)(broker + kBrokerPlayerPath),
                                            player) & 0xff) != 0;
    if (!ok_ships || !ok_player) {
        glog("tier: save FAILED uid=%u -> %u ships=%d player=%d, rolling back",
             uid, row->target_uid, ok_ships ? 1 : 0, ok_player ? 1 : 0);
        /* Rollback RAM, then disk (player first, then ships: a crash
         * mid-rollback leaves at worst an upgrade without debit), then
         * republish the original state. */
        *(uint64_t*)(player + kPlayerMhaantiqs) = static_cast<uint64_t>(balance);
        if (selected_was_origin) {
            using StringAssignFn = void (*)(uintptr_t, const std::string*);
            const std::string origin_guid(row->origin_guid);
            ((StringAssignFn)F_tier.string_assign)(selected_ptr, &origin_guid);
        }
        const bool rb_parse = TierParseInto(tmp, old_bytes);
        const bool rb_player = (((WriteFileFn)F_tier.write_file)(
                                    fs, (const std::string*)(broker + kBrokerPlayerPath),
                                    player) & 0xff) != 0;
        const bool rb_ships = rb_parse && (((WriteFileFn)F_tier.write_file)(
                                               fs, (const std::string*)(broker + kBrokerShipsPath),
                                               tmp) & 0xff) != 0;
        glog("tier: rollback uid=%u parse=%d player=%d ships=%d balance=%lld",
             uid, rb_parse ? 1 : 0, rb_player ? 1 : 0, rb_ships ? 1 : 0,
             static_cast<long long>(balance));
        ((SetCollectionFn)F_tier.set_player)(dm, player);
        if (rb_parse) ((SetCollectionFn)F_tier.set_ships)(dm, tmp);
        return refuse("save-failed", "Save failed");
    }

    /* Publish before the final state: setShips rebuilds the target
     * ShipData and clears the origin, which the mediator then reads. */
    ((SetCollectionFn)F_tier.set_player)(dm, player);
    ((SetCollectionFn)F_tier.set_ships)(dm, tmp);
    glog("tier: upgraded uid=%u %s (%s) -> %u %s (%s) cost=%d MT balance %lld->%lld "
         "mark=%d levels %d/%d/%d/%d->%d/%d/%d/%d slots %d/%d->%d/%d "
         "selected=%s save=ok",
         uid, row->origin_name, row->origin_guid,
         row->target_uid, row->target_name, row->target_guid,
         row->cost_mt, static_cast<long long>(balance),
         static_cast<long long>(balance - row->cost_mt), mark,
         levels_before[0], levels_before[1], levels_before[2], levels_before[3],
         levels_after[0], levels_after[1], levels_after[2], levels_after[3],
         slots_before[0], slots_before[1], slots_after[0], slots_after[1],
         selected_was_origin ? "updated" : "unchanged");
    ((SetStateFn)F_tier.set_state)(dm, 4);
}

void InstallTierUpgrade()
{
    auto E = [&](const char* n) {
        const uintptr_t a = resolve_sym2(n);
        if (!a) glog("tier: missing %s", n);
        return a;
    };
    F_tier.set_state = E("_ZN17PlayerDataManager8setStateEN22PlayerDataManagerState4EnumE");
    F_tier.set_player = E("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE");
    F_tier.set_ships = E("_ZN17PlayerDataManager8setShipsERKN7network5model10CollectionE");
    F_tier.emit_error = E("_ZN17PlayerDataManager9emitErrorERKNSt6__ndk112basic_stringIcNS0_11char_traitsIcEENS0_"
                          "9allocatorIcEEEERKN7network5ErrorE");
    F_tier.error_ctor = E("_ZN7network5ErrorC1ERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS0_"
                          "4Type4EnumE");
    F_tier.error_dtor = E("_ZN7network5ErrorD2Ev");
    F_tier.write_file = E("_ZN11progression9writeFileERN2ae8resource14RootFileSystemERKNSt6__ndk112basic_stringIcNS4_"
                          "11char_traitsIcEENS4_9allocatorIcEEEERKN8protobuf7MessageE");
    F_tier.serialize = E("_ZNK8protobuf11MessageLite17SerializeToStringEPNSt6__ndk112basic_stringIcNS1_11char_traitsIcEENS1_"
                         "9allocatorIcEEEE");
    F_tier.parse = E("_ZN8protobuf11MessageLite14ParseFromArrayEPKvi");
    F_tier.find_ship = E("_ZN7network5model8findShipERNS0_10CollectionEj");
    F_tier.hash = E("_Z4HashRKNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEE");
    F_tier.registry_get = E("_ZN12DataRegistryI8ShipDatajE3getERKj");
    F_tier.apply_cache = E("_ZN11progression11EntityCache14applyCacheDataERN7network5model4ShipEj");
    F_tier.get_ship_cache = E("_ZN11progression11EntityCache12getShipCacheEj");
    F_tier.coll_default = E("_ZN7network5model10Collection16default_instanceEv");
    F_tier.coll_new = E("_ZNK7network5model10Collection3NewEv");
    F_tier.is_maxed = E("_ZNK8ShipData20isUpgradedToMaxLevelEv");
    F_tier.string_assign = E("_ZNSt6__ndk112basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEaSERKS5_");
    for (const uintptr_t* p = &F_tier.set_state; p <= &F_tier.string_assign; ++p)
        if (!*p) {
            glog("tier: game functions not found, not installed");
            return;
        }

    /* Table sanity at install: sorted, unique origins, census counts. */
    int actionable = 0, self_target = 0;
    for (int i = 0; i < kTierTableCount; i++) {
        if (i > 0 && kTierTable[i].origin_uid <= kTierTable[i - 1].origin_uid) {
            glog("tier: table not sorted/unique at %d, not installed", i);
            return;
        }
        if (kTierTable[i].target_uid == kTierTable[i].origin_uid) self_target++;
        else actionable++;
    }
    if (kTierTableCount != 311 || actionable != 272 || self_target != 39) {
        glog("tier: table census %d rows %d actionable %d self-target, not installed",
             kTierTableCount, actionable, self_target);
        return;
    }

    /* Full-replace hook (8 B): upgradeShip stub at VA 0xf92a8c, prologue
     * b5b0 af02 (push {r4,r5,r7,lr}; add r7,sp,#8), 0 mod 4. */
    static const uint16_t kTierHead[] = {0xb5b0, 0xaf02};
    const uintptr_t target =
        resolve_sym2("_ZN16LocalDataManager11upgradeShipEj") & ~1u;
    if (!target || target != gofm(0xf92a8c) || (target & 3) != 0 ||
        check_hook(target, kTierHead, 2, 0) != 1) {
        glog("tier: upgradeShip stub mismatch at 0x%08lx (expected 0x%08lx), not installed",
             (unsigned long)target, (unsigned long)gofm(0xf92a8c));
        return;
    }
    if (!install_hook_stub(target, (uintptr_t)&TierUpgradeShipHook, "tier::upgradeShip")) {
        glog("tier: hook not installed");
        return;
    }
    glog("tier: installed (%d rows, %d actionable, %d self-target refused)",
         kTierTableCount, actionable, self_target);
}

}  // namespace block_tier

using block_tier::InstallTierUpgrade;
