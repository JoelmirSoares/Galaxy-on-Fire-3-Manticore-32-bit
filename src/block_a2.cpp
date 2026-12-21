/* block_a2.cpp — Bloco A2: shop + rewards.
 *
 * Faithful port of the Kirito bridge source (bridge-source-116/src/):
 *   InstallShop    <- shop.cpp    (+ shop_offers.inc, already in src/)
 *   InstallRewards <- rewards.cpp
 * Nothing from the old v4 / Wave 38 lines is used here.
 *
 * Prices (bridge_features.h): ships 50 MT, weapons/devices 25 MT,
 * golden ships 1000 MT, dev ships 1000 MT. Credits drop 25%, 100-500;
 * Mhaan-Tiq 25%, 1-5 per kill. Shop popups OFF, menu movie menb ON.
 *
 * Prologue verification (pristine libgofm_arm32.so, llvm-objdump
 * --triple=thumbv7-linux-androideabi, 2026-12-10):
 *   updateOffers 0xf9670c       b5d0 af02 b084 4604 (full replace, 8 B)
 *   purchaseWithMhaantiq 0xf96214 b5d0 af02 b084 4604 (full replace, 8 B)
 *   updateProducts patches 0x10d73a8 d05f / 0x10d73aa f856 0fb0 /
 *     0x10d73b0 6873 / 0x10d7424 6830 / isStoreEnabled 0x10d75dc b5d0 af02 /
 *     popup 0x125def6 e92d 41f0 — ALL MATCH the bridge's Expect() lists.
 *   MissionService::finish 0x13aa88c e92d 4ff0 af03 b087 — MATCHES.
 *     Copied 8 bytes are push.w/add/sub only: no PC-relative load/adr,
 *     no branch, so the verbatim trampoline is safe.
 *   RewardExtension::dropKillBounty 0x11443e0 b5d0 af02 — MATCHES
 *     (full replace, 8 B).
 *   finish hook 0x13aa8de holds {f408, bb3d} (b.w), NOT the original
 *     {f8d6, 1080}: the 116 .so already carries the older patched-game
 *     form, so the bridge's restore path applies (put the original
 *     ldr.w r1,[r6,#0x80] back).
 *   WeaponUpgradeView::updateUgrade 0x135df0e e92d 4ff0 af03 b081 4604
 *     (first 10 B: push.w/add/sub/mov, no PC-rel, no branch) — hook10
 *     + verbatim trampoline safe.
 *   UpgradeButton::setQuickFinish 0x1206ffc e92d 43f0 af03 b081.
 *     THREE callers (DeviceUpgradeView::updateUgrade 0x12f7e5e,
 *     ShipUpgradeView::updateUgrade 0x134a160,
 *     WeaponUpgradeView::updateUgrade 0x135dfe2; census: exactly 3
 *     BLX to PLT 0xe19284, no direct branch/literal/reloc to the
 *     entry). Weapon (bridge) and ship (v38) upgrades cost credits;
 *     each redirects only its own call site to RwWeaponQuickFinish,
 *     device untouched. v38 allocated the redirect stub with mmap
 *     within BL range -- impossible here: the whole +/-16 MB window
 *     is inside the game's RX LOAD, so it failed on the phone
 *     (73/74). v38.1 puts the 8-byte stub in the section-alignment
 *     padding at 0xed2414 (.plt ends there, .text starts 0xed2420;
 *     12 zero bytes, no section/symbol/exidx/reloc/branch target --
 *     provably dead for this 116 binary; zero preflight fails
 *     closed on any other binary). Last 4 bytes stay zero guard.
 *   WeaponUpgradeView::updateUgrade is called ONLY from update()'s
 *     tail (b.w at 0x135df0a -> veneer 0x16c1db4, sole caller), so the
 *     view-update redraw hooks updateUgrade's ENTRY instead of the
 *     tail call — exactly the bridge's scope.
 *   setupUpgradeButton 0x135e25a f6b4 e56e / 0x135e26a 2301 — MATCH.
 *     PLT 0xe18c3c verified (ARM decode) to load GOT 0x2a032b8 =
 *     HangarChildMediator::getCredits.
 *   createWeaponCache 0x13ada08 6de2 / instantUpgrade 0x13b1dfa f852 cf98 /
 *     0x13b1e18 f446 1680 — ALL MATCH.
 *   Ship component upgrades in credits (v38, work/v38-ship-credits.md,
 *     disassembly of the pristine 116 .so 2026-12-12): ship cache price
 *     helper 0x13ae122 6de2, showMhaantiqUpgradeState 0x134a5c6 f6c8 e3b8
 *     (blx getMhaanTiq PLT 0xe12d38) / 0x134a5d6 2301, instantUpgrade(Ship)
 *     0x13b1d48 f852 ef98 / 0x13b1d66 f446 1680, ShipUpgradeView::updateUgrade
 *     quick-finish call 0x134a160 f6cf e090 — ALL MATCH. Unlike the weapon,
 *     no view redraw hook: onCreditsChanged refreshes the button natively
 *     once CostsType is CREDITS.
 *   LocalDataManager::setPlayer 0xf967a6 b5f0 af03 b081 4604 (+12: e9d4
 *     561d) — MATCHES; 2 mod 4 as the bridge requires.
 *   Menu movie string at 0x26831a8 is "/swf/menu\0" — MATCHES.
 *
 * DEAD-REGION STUBS NOT REUSED (PORTING.md rule 10): the bridge puts
 * its two weapon-redraw stubs at gofm(0xfb2f80)/gofm(0xfb2f88),
 * "dead code inside ServerDataManager::startShipRepair". That is FALSE
 * for the pristine 116 .so: startShipRepair's body still branches to
 * 0xfb2f80 (beq at 0xfb2eac) and 0xfb2f7c (b at 0xfb2eb0), and 0xfb2f82+
 * is the live stack-canary epilogue of that function (the older patch
 * only overwrote 0xfb2f5c-0xfb2f7d with the bounty block). Writing an
 * 8-byte jump at 0xfb2f80/0xfb2f88 would corrupt that epilogue.
 * Therefore:
 *   - the view-update redraw hooks updateUgrade's ENTRY (see above);
 *   - the quick-finish redraw redirects ship/weapon call sites to
 *     the cave stub at 0xed2414 (v38.1; see above).
 *   - the finish-hook restore above also leaves the old bounty block
 *     at 0xfb2f5c unreachable (its only entry was the branch from
 *     finish); startShipRepair itself is untouched.
 *
 * Cross-block API (Block B, #included AFTER this file in the loader):
 * forward-declared here in namespace block_b, called as block_b::...
 */

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>

namespace block_b {
void EventsAfterMissions(uintptr_t service, uintptr_t missions, uintptr_t player);
void EventsMissionFinished(uintptr_t service, uintptr_t mission, uintptr_t player, uintptr_t ships, uintptr_t weapons,
                           uintptr_t devices, uintptr_t result);
void BossEventsBeforeFinish(uintptr_t player);
void BossEventsAfterFinish(uintptr_t service, uintptr_t player, uintptr_t ships, uintptr_t weapons, uintptr_t devices);
const char* LookupInformant(uint32_t uid, const char** name);
void BlueprintDropsCollections(uintptr_t ships, uintptr_t weapons, uintptr_t devices);
void BlueprintDropsAfterMissions(uintptr_t missions);
void BlueprintDropsBeforeFinish(uintptr_t mission);
void BlueprintDropsAfterFinish(uintptr_t service, uintptr_t ships, uintptr_t weapons, uintptr_t devices,
                               uintptr_t result);
bool InformantsWaiting();
bool BettyMigrationBlocked();  /* v38.87: oferta Betty escondida se migracao recusar */
bool InformantsRequired(uint32_t boss_uid);
void InformantsGateBosses(uintptr_t service, uintptr_t missions, uintptr_t player);
}  // namespace block_b

namespace block_a2 {

/* ------------------------------------------------------------------ */
/* Shared helpers                                                      */
/* ------------------------------------------------------------------ */

/* libc++ std::string at address s (12 bytes, 32-bit): long form when
 * byte 0 bit 0 is set — [s+8] is the DATA POINTER, [s+4] the size. */
static std::string ReadStdString(uintptr_t s)
{
    if (!s) return {};
    const uint8_t b = *(volatile uint8_t*)s;
    if (!(b & 1)) return std::string((const char*)(s + 1), b >> 1);
    return std::string(*(char* const*)(s + 8), *(const uint32_t*)(s + 4));
}

static bool Expect16(uintptr_t a, const uint16_t* code, int n)
{
    for (int i = 0; i < n; i++)
        if (*(volatile uint16_t*)(a + 2 * i) != code[i]) return false;
    return true;
}

/* Patch halfwords after checking the original code; true when the
 * target already holds the patched bytes (idempotent). */
static bool Patch16(uintptr_t a, const uint16_t* from, const uint16_t* to, int n)
{
    if (!Expect16(a, from, n)) return Expect16(a, to, n);
    patch_write(a, to, 2 * n);
    return true;
}

/* Thumb BL from src to dst (both Thumb code addresses). */
static void WriteBl(uintptr_t src, uintptr_t dst)
{
    const uint32_t off = (uint32_t)(dst - (src + 4));
    const uint32_t s = (off >> 31) & 1, i1 = (off >> 23) & 1, i2 = (off >> 22) & 1;
    const uint32_t j1 = (~(i1 ^ s)) & 1, j2 = (~(i2 ^ s)) & 1;
    const uint16_t h[2] = {(uint16_t)(0xF000 | (s << 10) | ((off >> 12) & 0x3ff)),
                           (uint16_t)(0xD000 | (j1 << 13) | (j2 << 11) | ((off >> 1) & 0x7ff))};
    patch_write(src, h, 4);
}

/* Thumb BLX from src (Thumb) to dst (ARM code, e.g. a PLT entry). */
static void WriteBlx(uintptr_t src, uintptr_t dst)
{
    const uint32_t off = (uint32_t)(dst - ((src + 4) & ~3u));
    const uint32_t s = (off >> 31) & 1, i1 = (off >> 23) & 1, i2 = (off >> 22) & 1;
    const uint32_t j1 = (~(i1 ^ s)) & 1, j2 = (~(i2 ^ s)) & 1;
    const uint16_t h[2] = {(uint16_t)(0xF000 | (s << 10) | ((off >> 12) & 0x3ff)),
                           (uint16_t)(0xC000 | (j1 << 13) | (j2 << 11) | ((off >> 1) & 0x7fe))};
    patch_write(src, h, 4);
}

/* 8-byte Thumb jump (ldr.w pc,[pc,#0] + address) written at a. */
static void JumpTo(uintptr_t a, uintptr_t target_thumb)
{
    const uint32_t w[2] = {0xF000F8DFu, (uint32_t)(target_thumb | 1u)};
    patch_write(a, w, 8);
}

/* ================================================================== */
/* Shop (shop.cpp)                                                     */
/* ================================================================== */

#include "shop_offers.inc"

struct ShopFns {
    uintptr_t op_new = 0;            // operator new(unsigned)
    uintptr_t parse = 0;             // protobuf::MessageLite::ParseFromArray
    uintptr_t collection_ctor = 0;   // network::model::Collection::Collection()
    uintptr_t empty_ctor = 0;        // network::model::Empty::Empty()
    uintptr_t set_offers = 0;        // PlayerDataManager::setOffers
    uintptr_t set_state = 0;         // PlayerDataManager::setState
    uintptr_t set_player = 0;        // LocalDataManager::setPlayer
    uintptr_t set_ships = 0, set_weapons = 0, set_devices = 0;
    uintptr_t event_add = 0;         // progression::ProgressionEventService::add
    uintptr_t write_file = 0;        // progression::writeFile
    uintptr_t coll_result_ctor = 0, coll_result_ready = 0, coll_result_ptr = 0;
    uintptr_t empty_result_ctor = 0, empty_result_ready = 0, empty_result_failed = 0, empty_result_ptr = 0;
};
static ShopFns F_shop;

static uintptr_t g_shop_store_controller = 0;  // InAppStoreController (seen when it calls updateOffers)
static uintptr_t g_shop_data_manager = 0;      // LocalDataManager (seen in updateOffers / purchaseWithMhaantiq)

// LocalDataManager / ServiceBroker / Player layout.
static constexpr uintptr_t kShDmPlayer = 0x84, kShDmShips = 0x88, kShDmWeapons = 0x8c, kShDmDevices = 0x90,
                           kShDmBroker = 0x100;
static constexpr uintptr_t kShBrokerEvents = 0x50, kShBrokerPlayerPath = 0xa4, kShBrokerShipsPath = 0xb0,
                           kShBrokerWeaponsPath = 0xbc, kShBrokerDevicesPath = 0xc8;
static constexpr uintptr_t kShPlayerHasBits = 0x08, kShPlayerMhaantiqs = 0x98, kShPlayerEventIds = 0xc0;
static constexpr uint32_t kShMhaantiqsHasBit = 0x100000;
static constexpr uintptr_t kShUpdateProducts = 0x10d7378, kShUpdateProductsEnd = 0x10d74a0;

// v38.137 precos loja naves +25% (Joelmir tudo numa build, opcao1
// suave melhorias): comum 60-90 -> 75-113 MT (112.5->113), HONOR75->94,
// Betty375->469 (arredondado inteiro mais proximo, declarado);
// pacote Gold 1250->938 (-25%), Dev600->540 (-10%), sem Betty Gold,
// arma/dispositivo25 intactos. Tela=cobrado: ShopListedPrice e
// cobranca usam ShopOfferPrice. Sem cobranca retroativa.
static constexpr int kShopWeaponPrice = 25, kShopGoldenShipsPrice = 938,
                     kShopDevShipsPrice = 540, kShopBettyPrice = 469,
                     kShopHonorPrice = 94;
struct ShopShipPrice { const char* name; int price; };
static const ShopShipPrice kShopShipPrices[] = {
    {"Prog01_ShipWeapon_ClassicNivelianPower", 75},   // Aegir
    {"Prog03_ShipWeapon_LegendOfTheBloodstar", 88},   // Bloodstar
    {"Prog05_ShipWeapon_BigBadBeauties", 88},         // Albatross
    {"Prog07_ShipWeapon_TheVosskElite", 88},          // Chu'Koth
    {"Prog09_ShipWeapon_TerranPowerHouse", 94},       // Atlas
    {"Prog11_ShipWeapon_BlastToThePast", 88},         // Mar'Dk
    {"Prog14_ShipWeapon_LegacyOfVosskPower", 88},     // H'Soc
    {"Prog17_ShipWeapon_VosskBigBossStyle", 106},      // Shamash II
    {"Prog20_ShipWeapon_TerranSwiftPower", 94},       // Nereus
    {"Prog23_ShipWeapon_NivelianPowerEvolution", 106}, // Atauno Gr'gath
    {"Prog26_ShipWeapon_BestOfRigantVortex", 113},     // Sona-teh
    {"Ship_Dragon", 106},                              // Cronus Dragon
    {"Ship_Shop_ShoterPaah", 94}, {"Ship_Shop_GlKaMesh", 94},
    {"Ship_Shop_Gorgon", 94}, {"Ship_Shop_Acheron", 94},
    {"Ship_Shop_AtaunoRheepGrgath", 106},
    {"Ship_Shop_GrozaHonor", kShopHonorPrice},
    {"Ship_Shop_BettyII", kShopBettyPrice},
};
static int ShopOfferPrice(const ShopOffer& o)
{
    if (strcmp(o.name, "Shop_AllGoldenShips") == 0) return kShopGoldenShipsPrice;
    if (strcmp(o.name, "Ship_Shop_Dev") == 0) return kShopDevShipsPrice;
    for (const ShopShipPrice& sp : kShopShipPrices)
        if (strcmp(o.name, sp.name) == 0) return sp.price;
    if (o.price == 0) return 0;
    return kShopWeaponPrice;  // arma/dispositivo avulso 25
}
static int ShopListedPrice(const ShopOffer& o)
{
    const int p = ShopOfferPrice(o);
    return p > 0 ? p : 1;
}

// Credits and revive coins in the items' rewards (data: ProgressionReward
// "shop-<item>-reward"). The event grants only ships, weapons, devices, xp
// and Mhaan-Tiq, so these are added here.
struct ShopBonus {
    const char* name;
    int credits;
    int revives;
};
static const ShopBonus kShopBonus[] = {
    {"Prog01_ShipWeapon_ClassicNivelianPower", 20000, 10}, {"Prog02_Weapon_KickstartCluster", 5000, 5},
    {"Prog03_ShipWeapon_LegendOfTheBloodstar", 20000, 10}, {"Prog05_ShipWeapon_BigBadBeauties", 20000, 10},
    {"Prog05_Weapon_Extra_1", 5000, 5},                     {"Prog07_ShipWeapon_TheVosskElite", 20000, 10},
    {"Prog07_Weapon_TrimsBestProjectile", 5000, 5},         {"Prog09_ShipWeapon_TerranPowerHouse", 22500, 10},
    {"Prog11_ShipWeapon_BlastToThePast", 20000, 10},        {"Prog14_ShipWeapon_LegacyOfVosskPower", 25000, 10},
    {"Prog14_Weapon_RocketHeaven", 5000, 5},                {"Prog17_ShipWeapon_VosskBigBossStyle", 27500, 10},
    {"Prog18_Weapon_RocketStorm", 5000, 5},                 {"Prog20_ShipWeapon_TerranSwiftPower", 30000, 10},
    {"Prog21_WeaponRocketParadise", 5000, 5},               {"Prog23_ShipWeapon_NivelianPowerEvolution", 32500, 10},
    {"Prog24_Weapon_RocketPower", 5000, 5},                 {"Prog26_ShipWeapon_BestOfRigantVortex", 100000, 10},
    {"Ship_Dragon", 100000, 0},
};
static constexpr uintptr_t kShPlayerCredits = 0x50, kShCreditsHasBit = 0x200;
static constexpr uintptr_t kShPlayerRevives = 0xd8, kShRevivesHasBit = 0x40000000;  // revivePoints (int64)

static bool ShopPlayerHasEvent(uintptr_t player, const char* event_id)
{
    const uintptr_t elems = *(uintptr_t*)(player + kShPlayerEventIds);
    const uintptr_t n = *(uintptr_t*)(player + kShPlayerEventIds + 4);
    for (uintptr_t i = 0; elems && i < n; i++)
        if (ReadStdString(*(uintptr_t*)(elems + 4 * i)) == event_id) return true;
    return false;
}

static void ShopVarint(std::string& o, uint64_t v)
{
    while (v >= 0x80) {
        o += static_cast<char>(v | 0x80);
        v >>= 7;
    }
    o += static_cast<char>(v);
}
static void ShopBytes(std::string& o, int field, const std::string& b)
{
    ShopVarint(o, (static_cast<uint32_t>(field) << 3) | 2);
    ShopVarint(o, b.size());
    o += b;
}

// network::model::Collection { _embedded(1) { offers(9) { mhaantiqPrice(7),
// purchasableItemId(8), purchasableItemOfferId(9) } } }
static std::string ShopBuildOffers(uintptr_t player, int* count)
{
    std::string embedded;
    *count = 0;
    for (const ShopOffer& o : kShopOffers) {
        if (player && ShopPlayerHasEvent(player, o.event_id)) continue;
        /* v38.87: migracao Betty recusada/inconsistente = oferta
         * escondida ate resolver (fail-closed, plano intacto). */
        if (strcmp(o.name, "Ship_Shop_BettyII") == 0 && block_b::BettyMigrationBlocked()) continue;
        std::string offer;
        ShopVarint(offer, 7 << 3);
        ShopVarint(offer, static_cast<uint32_t>(ShopListedPrice(o)));
        ShopBytes(offer, 8, o.item_id);
        ShopBytes(offer, 9, o.offer_id);
        ShopBytes(embedded, 9, offer);
        ++*count;
    }
    std::string collection;
    ShopBytes(collection, 1, embedded);
    return collection;
}

static bool ShopParseInto(uintptr_t msg, const std::string& blob)
{
    using ParseFn = uint32_t (*)(uintptr_t, const void*, int);
    const size_t n = blob.size();
    void* buf = malloc(n + 1);
    if (!buf) return false;
    memcpy(buf, blob.data(), n);
    const uint32_t ok = ((ParseFn)F_shop.parse)(msg, buf, static_cast<int>(n));
    free(buf);
    return (ok & 0xff) != 0;
}

static uintptr_t ShopSucceededPurchase()
{
    using OpNewFn = uintptr_t (*)(unsigned);
    using VoidFn = void (*)(uintptr_t);
    const uintptr_t p = ((OpNewFn)F_shop.op_new)(0x9c);  // AsyncTaskResult<ActionTaskResult<Empty>>
    ((VoidFn)F_shop.empty_result_ctor)(p);
    memset((void*)(p + 0xc), 0, 0x60);  // ActionTaskResult<Empty>: Empty + Linked (unique_ptrs)
    ((VoidFn)F_shop.empty_ctor)(p + 0xc);
    *(uint8_t*)(p + 8) = 1;
    ((VoidFn)F_shop.empty_result_ready)(p);
    return p;
}

/* std::shared_ptr<AsyncTaskResult<Collection>> LocalDataManager::updateOffers()
 * r0 = sret, r1 = this. Full replacement: the original just returns
 * "not implemented". */
static uintptr_t ShopUpdateOffers(uintptr_t sret, uintptr_t dm)
{
    /* The store controller is the caller's r4, and lr tells whether the
     * call came from InAppStoreController::updateProducts. Both must be
     * read before any call: the prologue only pushes them. */
    uintptr_t r4v = 0;
    __asm__ volatile("mov %0, r4" : "=r"(r4v));
    const uintptr_t lr = (uintptr_t)__builtin_return_address(0);
    g_shop_data_manager = dm;
    if (lr >= gofm(kShUpdateProducts) && lr < gofm(kShUpdateProductsEnd)) g_shop_store_controller = r4v;

    using OpNewFn = uintptr_t (*)(unsigned);
    using VoidFn = void (*)(uintptr_t);
    using SetOffersFn = void (*)(uintptr_t, uintptr_t);
    using SharedPtrFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    int count = 0;
    const std::string blob = ShopBuildOffers(*(uintptr_t*)(dm + kShDmPlayer), &count);
    const uintptr_t p = ((OpNewFn)F_shop.op_new)(0x54);  // AsyncTaskResult<Collection>
    ((VoidFn)F_shop.coll_result_ctor)(p);
    ((VoidFn)F_shop.collection_ctor)(p + 0xc);  // value
    *(uint8_t*)(p + 8) = 1;                     // has value
    const bool ok = ShopParseInto(p + 0xc, blob);
    ((SetOffersFn)F_shop.set_offers)(dm, p + 0xc);
    ((VoidFn)F_shop.coll_result_ready)(p);
    ((SharedPtrFn)F_shop.coll_result_ptr)(sret, p, 0);
    glog("shop: %d Mhaan-Tiq offers listed%s", count, ok ? "" : " (parse failed)");
    return sret;
}

/* std::shared_ptr<AsyncTaskResult<ActionTaskResult<Empty>>>
 * LocalDataManager::purchaseWithMhaantiq(const std::string& offerId)
 * r0 = sret, r1 = this, r2 = offer id. Full replacement. */
static uintptr_t ShopPurchaseWithMhaantiq(uintptr_t sret, uintptr_t dm, const std::string* offer_id)
{
    using SetStateFn = void (*)(uintptr_t, int);
    using SetCollectionFn = void (*)(uintptr_t, uintptr_t);
    using EventAddFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, const std::string&);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string*, uintptr_t);
    using SharedPtrFn = void (*)(uintptr_t, uintptr_t, uintptr_t);
    g_shop_data_manager = dm;
    const std::string offer_id_str = offer_id ? *offer_id : std::string();
    const uintptr_t player = *(uintptr_t*)(dm + kShDmPlayer);

    const ShopOffer* offer = nullptr;
    for (const ShopOffer& o : kShopOffers)
        if (offer_id_str == o.offer_id) offer = &o;
    const int64_t balance = player ? static_cast<int64_t>(*(uint64_t*)(player + kShPlayerMhaantiqs)) : 0;
    std::string error;
    if (!offer) error = "unknown offer";
    else if (!player) error = "no player";
    else if (ShopPlayerHasEvent(player, offer->event_id)) error = "already owned";
    else if (strcmp(offer->name, "Ship_Shop_BettyII") == 0 && block_b::BettyMigrationBlocked())
        error = "betty migration blocked";
    else if (balance < ShopOfferPrice(*offer)) error = "not enough Mhaan-Tiq";
    if (!error.empty()) {
        // Reported as a finished purchase without any change: a failed result opens the store's error popup.
        glog("shop: purchase of %s refused: %s (balance %lld)", offer ? offer->name : offer_id_str.c_str(), error.c_str(),
             static_cast<long long>(balance));
        if (g_shop_store_controller) *(uint32_t*)(g_shop_store_controller + 0x58) = 0;
        ((SharedPtrFn)F_shop.empty_result_ptr)(sret, ShopSucceededPurchase(), 0);
        return sret;
    }

    ((SetStateFn)F_shop.set_state)(dm, 5);
    const int price = ShopOfferPrice(*offer);
    *(uint64_t*)(player + kShPlayerMhaantiqs) = static_cast<uint64_t>(balance - price);
    *(uint32_t*)(player + kShPlayerHasBits) = *(uint32_t*)(player + kShPlayerHasBits) | kShMhaantiqsHasBit;

    const uintptr_t broker = dm + kShDmBroker;
    const uintptr_t ships = *(uintptr_t*)(dm + kShDmShips), weapons = *(uintptr_t*)(dm + kShDmWeapons),
                    devices = *(uintptr_t*)(dm + kShDmDevices);
    const std::string event_id(offer->event_id);
    ((EventAddFn)F_shop.event_add)(broker + kShBrokerEvents, player, ships, weapons, devices, event_id);
    const bool granted = ShopPlayerHasEvent(player, offer->event_id);
    int bonus_credits = 0, bonus_revives = 0;
    for (const ShopBonus& b : kShopBonus)
        if (granted && strcmp(b.name, offer->name) == 0) {
            bonus_credits = b.credits;
            bonus_revives = b.revives;
        }
    if (bonus_credits) {
        *(uint64_t*)(player + kShPlayerCredits) = *(uint64_t*)(player + kShPlayerCredits) + (uint64_t)bonus_credits;
        *(uint32_t*)(player + kShPlayerHasBits) = *(uint32_t*)(player + kShPlayerHasBits) | kShCreditsHasBit;
    }
    if (bonus_revives) {
        *(uint64_t*)(player + kShPlayerRevives) = *(uint64_t*)(player + kShPlayerRevives) + (uint64_t)bonus_revives;
        *(uint32_t*)(player + kShPlayerHasBits) = *(uint32_t*)(player + kShPlayerHasBits) | kShRevivesHasBit;
    }

    const uintptr_t fs = *(uintptr_t*)(broker);
    const bool saved = (((WriteFileFn)F_shop.write_file)(fs, (const std::string*)(broker + kShBrokerPlayerPath), player) & 0xff) &&
                       (((WriteFileFn)F_shop.write_file)(fs, (const std::string*)(broker + kShBrokerShipsPath), ships) & 0xff) &&
                       (((WriteFileFn)F_shop.write_file)(fs, (const std::string*)(broker + kShBrokerWeaponsPath), weapons) & 0xff) &&
                       (((WriteFileFn)F_shop.write_file)(fs, (const std::string*)(broker + kShBrokerDevicesPath), devices) & 0xff);

    ((SetCollectionFn)F_shop.set_player)(dm, player);
    ((SetCollectionFn)F_shop.set_ships)(dm, ships);
    ((SetCollectionFn)F_shop.set_weapons)(dm, weapons);
    ((SetCollectionFn)F_shop.set_devices)(dm, devices);
    ((SetStateFn)F_shop.set_state)(dm, 4);
    if (g_shop_store_controller) *(uint32_t*)(g_shop_store_controller + 0x58) = 0;  // re-list the offers next frame

    glog("shop: bought %s for %d Mhaan-Tiq (balance %lld -> %lld), rewards %s (+%d credits, +%d revives), save %s",
         offer->name, price, static_cast<long long>(balance), static_cast<long long>(balance - price),
         granted ? "granted" : "NOT granted", bonus_credits, bonus_revives, saved ? "ok" : "FAILED");
    ((SharedPtrFn)F_shop.empty_result_ptr)(sret, ShopSucceededPurchase(), 0);
    return sret;
}

/* shop.cpp: network::model::Player of the data manager (0 until known). */
static uintptr_t ShopPlayer()
{
    return g_shop_data_manager ? *(uintptr_t*)(g_shop_data_manager + kShDmPlayer) : 0;
}

void InstallShop()
{
    auto E = [&](const char* n) {
        const uintptr_t a = resolve_sym2(n);
        if (!a) glog("shop: missing %s", n);
        return a;
    };
    F_shop.op_new = E("_Znwj");
    F_shop.parse = E("_ZN8protobuf11MessageLite14ParseFromArrayEPKvi");
    F_shop.collection_ctor = E("_ZN7network5model10CollectionC1Ev");
    F_shop.empty_ctor = E("_ZN7network5model5EmptyC1Ev");
    F_shop.set_offers = E("_ZN17PlayerDataManager9setOffersERKN7network5model10CollectionE");
    F_shop.set_state = E("_ZN17PlayerDataManager8setStateEN22PlayerDataManagerState4EnumE");
    F_shop.set_player = E("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE");
    F_shop.set_ships = E("_ZN17PlayerDataManager8setShipsERKN7network5model10CollectionE");
    F_shop.set_weapons = E("_ZN17PlayerDataManager10setWeaponsERKN7network5model10CollectionE");
    F_shop.set_devices = E("_ZN17PlayerDataManager10setDevicesERKN7network5model10CollectionE");
    F_shop.event_add = E("_ZN11progression23ProgressionEventService3addERN7network5model6PlayerERNS2_10CollectionES6_S6_"
                         "RKNSt6__ndk112basic_stringIcNS7_11char_traitsIcEENS7_9allocatorIcEEEE");
    F_shop.write_file = E("_ZN11progression9writeFileERN2ae8resource14RootFileSystemERKNSt6__ndk112basic_stringIcNS4_"
                          "11char_traitsIcEENS4_9allocatorIcEEEERKN8protobuf7MessageE");
    F_shop.coll_result_ctor = E("_ZN7network15AsyncTaskResultINS_5model10CollectionEEC2Ev");
    F_shop.coll_result_ready = E("_ZN7network15AsyncTaskResultINS_5model10CollectionEE8setReadyEv");
    F_shop.coll_result_ptr = E("_ZNSt6__ndk110shared_ptrIN7network15AsyncTaskResultINS1_5model10CollectionEEEEC2IS5_EEPT_"
                               "NS_9enable_ifIXsr14is_convertibleIS9_PS5_EE5valueENS6_5__natEE4typeE");
    F_shop.empty_result_ctor = E("_ZN7network15AsyncTaskResultINS_16ActionTaskResultINS_5model5EmptyEEEEC2Ev");
    F_shop.empty_result_ready = E("_ZN7network15AsyncTaskResultINS_16ActionTaskResultINS_5model5EmptyEEEE8setReadyEv");
    F_shop.empty_result_failed = E("_ZN7network15AsyncTaskResultINS_16ActionTaskResultINS_5model5EmptyEEEE10makeFailedERKNSt6__"
                                   "ndk112basic_stringIcNS6_11char_traitsIcEENS6_9allocatorIcEEEE");
    F_shop.empty_result_ptr = E("_ZNSt6__ndk110shared_ptrIN7network15AsyncTaskResultINS1_16ActionTaskResultINS1_5model5EmptyEEEEE"
                                "EC2IS7_EEPT_NS_9enable_ifIXsr14is_convertibleISB_PS7_EE5valueENS8_5__natEE4typeE");
    for (const uintptr_t* p = &F_shop.op_new; p <= &F_shop.empty_result_ptr; ++p)
        if (!*p) return;

    /* Full-replace hooks (8 B). The bridge's Redirect checks nothing;
     * this port additionally requires the known prologue, fail-closed. */
    static const uint16_t kShopHead[] = {0xb5d0, 0xaf02};
    const uintptr_t update_offers = resolve_sym2("_ZN16LocalDataManager12updateOffersEv") & ~1u;
    const uintptr_t purchase = resolve_sym2("_ZN16LocalDataManager20purchaseWithMhaantiqERKNSt6__ndk112basic_stringIcNS0_"
                                            "11char_traitsIcEENS0_9allocatorIcEEEE") &
                               ~1u;
    bool ok = false;
    if (update_offers && (update_offers & 3) == 0 && Expect16(update_offers, kShopHead, 2) &&
        purchase && (purchase & 3) == 0 && Expect16(purchase, kShopHead, 2) &&
        install_hook_stub(update_offers, (uintptr_t)&ShopUpdateOffers, "shop::updateOffers") &&
        install_hook_stub(purchase, (uintptr_t)&ShopPurchaseWithMhaantiq, "shop::purchaseWithMhaantiq"))
        ok = true;
    else
        glog("shop: cannot redirect updateOffers / purchaseWithMhaantiq");

    // InAppStoreController::updateProducts: request offers while the stored marker (+0x58) is not 1,
    // instead of when the server field nextLimitedStoreOfferUpdateAt changes.
    static const uint16_t kP1f[] = {0xd05f}, kP1t[] = {0xbf00};
    static const uint16_t kP2f[] = {0xf856, 0x0fb0}, kP2t[] = {0x2001, 0xbf00};
    static const uint16_t kP3f[] = {0x6873}, kP3t[] = {0x2300};
    static const uint16_t kP4f[] = {0x6830}, kP4t[] = {0x2001};
    static const uint16_t kP5f[] = {0xb5d0, 0xaf02}, kP5t[] = {0x2001, 0x4770};
    ok = ok && Patch16(gofm(0x10d73a8), kP1f, kP1t, 1) &&                     // beq (no server field) -> nop
         Patch16(gofm(0x10d73aa), kP2f, kP2t, 2) &&                          // ldr r0,[r6,#0xb0]! -> movs r0,#1
         Patch16(gofm(0x10d73b0), kP3f, kP3t, 1) &&                          // ldr r3,[r6,#4] -> movs r3,#0
         Patch16(gofm(0x10d7424), kP4f, kP4t, 1) &&                          // ldr r0,[r6] -> movs r0,#1 (marker)
         Patch16(gofm(0x10d75dc), kP5f, kP5t, 2);                            // isStoreEnabled: return true
    // PopupOfferIntroMediator::holdBackPopupOfferIntros: return true, so the hangar never shows the "special
    // offer" popup (Kurul presenting a shop item on sale). It had no close button: the only way out was opening the
    // shop. The listed prices (25/50) are far below the items' old Mhaan-Tiq prices, so every offer counted as a sale.
    static const uint16_t kP6f[] = {0xe92d, 0x41f0}, kP6t[] = {0x2001, 0x4770};
    if (Patch16(gofm(0x125def6), kP6f, kP6t, 2)) glog("shop: special offer popups off");
    glog("shop: %s (%zu offers)", ok ? "installed" : "NOT installed", sizeof(kShopOffers) / sizeof(kShopOffers[0]));

    // Interface movie: "/swf/menu" (every menu mediator and BaseUI use this one string) becomes "/swf/menb". The APK
    // base's game.jet has swf/menb.gfx, the OBB's menu.gfx with the shop pictures of the bridge's offers (the frames
    // "bundleShip_*" of OffersBundlesPacks, made by extras/golden_icon/menu_shop_icons.py) and the golden ships
    // roulette. A file of the same name in game.jet did not replace the OBB's menu.gfx: the shop kept showing the
    // OBB's pictures (an unknown icon name falls back to the first one, the event ship).
    {
        const uintptr_t path = gofm(0x26831a8);  // "/swf/menu\0" (.rodata)
        static const char kOld[] = "/swf/menu";
        if (memcmp((const void*)path, kOld, sizeof(kOld)) == 0) {
            const uint8_t b = 'b';
            patch_write(path + 8, &b, 1);
            glog("shop: interface movie /swf/menb (shop pictures)");
        } else {
            glog("shop: interface movie path not found, the shop keeps the OBB's pictures");
        }
    }
}

/* ================================================================== */
/* Rewards (rewards.cpp)                                               */
/* ================================================================== */

struct RewardsFns {
    uintptr_t next_bounty = 0;    // KillBountyGenerator::generateNext
    uintptr_t msg_ctor = 0;       // GuiUpdateMessage::GuiUpdateMessage(MESSAGE_TYPE, int, unsigned)
    uintptr_t msg_move = 0;       // GuiUpdateMessage::GuiUpdateMessage(GuiUpdateMessage&&)
    uintptr_t msg_dtor = 0;       // GuiUpdateMessage::~GuiUpdateMessage
    uintptr_t msg_push_slow = 0;  // std::vector<GuiUpdateMessage>::__push_back_slow_path
};
static RewardsFns F_rw;

static uintptr_t g_rw_finish_original = 0;  // trampoline: first 8 bytes of MissionService::finish + jump back
static uintptr_t g_rw_quick_finish = 0;      // GUI::UpgradeButton::setQuickFinish(int, unsigned, bool)
static uintptr_t g_rw_buy_set_costs = 0;     // GUI::BuyButtonNew::setCosts(unsigned, bool, CostsType)
static uintptr_t g_rw_update_ugrade = 0;     // GUI::WeaponUpgradeView::updateUgrade()

// RewardExtension layout
static constexpr uintptr_t kRwExtBounty = 0x58, kRwExtMessages = 0x5c;
static constexpr uint32_t kRwFinishReasonAbort = 10;
static constexpr uintptr_t kRwResultFinishReason = 0x30;
static constexpr uintptr_t kRwMsgSize = 0x268;
static constexpr uint32_t kRwMsgLoot = 0x1f;  // GuiUpdateMessage type for loot pickups
static constexpr uint32_t kRwLootCredits = 1, kRwLootMhaantiq = 2;
// network::model::Player / MissionResult layout
static constexpr uintptr_t kRwPlayerHasBits = 0x08, kRwPlayerCredits = 0x50, kRwPlayerMhaantiqs = 0x98;
static constexpr uint32_t kRwCreditsHasBit = 0x200, kRwMhaantiqsHasBit = 0x100000;
static constexpr uintptr_t kRwResultBountyCredits = 0x18;

static constexpr int kRwMhaantiqChancePercent = 25, kRwMhaantiqMin = 1, kRwMhaantiqMax = 5;
static constexpr int kRwCreditsDropChance = 25, kRwCreditsDropMin = 100, kRwCreditsDropMax = 500;

static uintptr_t g_rw_ext = 0;      // RewardExtension of the running mission
static int64_t g_rw_mhaantiq = 0;   // Mhaan-Tiq collected in the running mission
static int64_t g_rw_credits = 0;    // credits shown as picked up in the running mission
static bool g_rw_budget_logged = false;
static std::mt19937 g_rw_rng{std::random_device{}()};

/* v38.98 bounty (correcao gerador em block_b + log resumido da
 * sonda v38.97 mantido, aprovado Joelmir 2026-12-17): o log
 * setup/drop/finish continua capado para provar no telefone que
 * bruto/creditado >0 e o teto nao e passado; pagamento/finish
 * intactos (pago=max(reportado,recolhido)+contrato, uma vez por
 * finish; duplicado so observado). Reusa os hooks existentes setupKillBounty
 * (block_b), dropKillBounty e MissionService::finish (aqui); nenhum
 * hook novo (hooks136). So le campos que o codigo existente ja le na
 * mesma chamada (gerador ext+0x3c..0x58), nunca dereferencia a
 * entidade (so regista o valor do ponteiro), logs capados (primeiros
 * 30 drops, depois 1 em cada 20; trocas de ext ate 10). Causas que
 * separa: setup inativo/available=0/yscale=0 (gerador rende 0),
 * drops=0 (abate nao chegou ao drop: gate a montante/wingman),
 * bruto>0 mas creditado=0 (teto), troca de ext a meio (recolhido
 * resetado), finish duplicado (so observar, sem idempotencia nova).
 * Nao ha drop fisico para apanhar neste caminho: dropKillBounty
 * credita directo ext+0x58/g_rw_credits e posta a mensagem de loot. */
static int g_bp_setups = 0, g_bp_drops = 0, g_bp_creditados = 0;
static int g_bp_zero = 0, g_bp_ponte = 0, g_bp_teto = 0;
static int g_bp_trocas_ext = 0, g_bp_finish_seq = 0;
static int g_bp_setups_desde_finish = 0;
static int64_t g_bp_soma_bruto = 0, g_bp_soma_creditado = 0;
static int64_t g_bp_perdido_troca = 0;
static uintptr_t g_bp_last_finish_mission = 0;
static float BpFloat(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, 4);
    return f;
}
extern "C" void p116_bounty_probe_setup(uintptr_t ext, int available, int prog,
                                        int ativo, int inicial_nativo,
                                        int teto_nativo, int decremento,
                                        uint32_t yscale_bits,
                                        int inicial_final, int teto_final,
                                        int decremento_final,
                                        uint32_t yscale_final_bits,
                                        int total_ext)
{
    g_bp_setups++;
    g_bp_setups_desde_finish++;
    /* v38.107: bounty detalhado removido (provado v38.98); so finish resume. */
}
static void BpTrocaExt(uintptr_t ext)
{
    if (ext == g_rw_ext || !g_rw_ext) return;
    g_bp_trocas_ext++;
    g_bp_perdido_troca += g_rw_credits;
}
static bool BpLogDrop(int n) { return n <= 30 || (n % 20) == 0; }

static void RwPostLootMessage(uintptr_t ext, uint32_t kind, uint32_t amount)
{
    using MsgCtorFn = void (*)(uintptr_t, uint32_t, uint32_t, uint32_t);
    using MsgMoveFn = void (*)(uintptr_t, uintptr_t);
    using MsgDtorFn = void (*)(uintptr_t);
    using PushSlowFn = void (*)(uintptr_t, uintptr_t);
    const uintptr_t msg = (uintptr_t)malloc(kRwMsgSize);
    if (!msg) return;
    ((MsgCtorFn)F_rw.msg_ctor)(msg, kRwMsgLoot, kind, amount);
    const uintptr_t vec = ext + kRwExtMessages;
    const uintptr_t end = *(uintptr_t*)(vec + 4), cap = *(uintptr_t*)(vec + 8);
    if (end < cap) {
        ((MsgMoveFn)F_rw.msg_move)(end, msg);
        *(uintptr_t*)(vec + 4) = end + kRwMsgSize;
    } else {
        ((PushSlowFn)F_rw.msg_push_slow)(vec, msg);
    }
    ((MsgDtorFn)F_rw.msg_dtor)(msg);
    free((void*)msg);
}

extern "C" int p116_ct_bounty_active();
extern "C" void p116_ct_bounty_reset();
extern "C" int p116_ct_selected_credits(uintptr_t mission);
extern "C" void p116_power_ctx_clear();
extern "C" void p116_pain_bonus_clear();  // v38.104
extern "C" void p116_current_proto_type_clear();  // v38.104

// void RewardExtension::dropKillBounty(ae::ecs::Entity&)   r0 = this,
// r1 = entidade (v38.98: so o valor, nunca dereferenciada)
static void RwDropKillBounty(uintptr_t ext, uintptr_t entity)
{
    /* v36 contract: native kill bounty generator (initial from orphan
     * table, decrement/cap native) instead of bridge random drops. */
    if (p116_ct_bounty_active() && F_rw.next_bounty) {
        BpTrocaExt(ext);
        if (ext != g_rw_ext) {
            g_rw_ext = ext;
            g_rw_mhaantiq = 0;
            g_rw_credits = 0;
            g_rw_budget_logged = false;
        }
        const bool bp_ok = ext && !(ext & 3u);
        const int bp_inicial = bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x3c)) : -999;
        const int bp_decremento = bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x44)) : -999;
        const uint32_t bp_yscale = bp_ok ? *(uint32_t*)(ext + 0x4c) : 0;
        const int bp_contador = bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x50)) : -999;
        const int bp_acumulado = bp_ok ? static_cast<int32_t>(*(uint32_t*)(ext + 0x54)) : -999;
        using NextFn = int (*)(uintptr_t);
        int amount = ((NextFn)F_rw.next_bounty)(ext + 0x3c);
        const int bp_bruto = amount;
        const int32_t total = static_cast<int32_t>(*(uint32_t*)(ext + kRwExtBounty));
        const int32_t cap = static_cast<int32_t>(*(uint32_t*)(ext + 0x40));
        const bool bp_teto_mordeu = cap > 0 && total + amount > cap;
        if (cap > 0 && total + amount > cap) amount = cap - total;
        if (amount >= 1) {
            *(uint32_t*)(ext + kRwExtBounty) = static_cast<uint32_t>(total + amount);
            g_rw_credits += amount;
            RwPostLootMessage(ext, kRwLootCredits, static_cast<uint32_t>(amount));
        }
        g_bp_drops++;
        g_bp_soma_bruto += bp_bruto;
        if (bp_teto_mordeu) g_bp_teto++;
        if (amount >= 1) {
            g_bp_creditados++;
            g_bp_soma_creditado += amount;
        } else {
            g_bp_zero++;
        }
        return;
    }
    BpTrocaExt(ext);
    if (ext != g_rw_ext) {
        g_rw_ext = ext;
        g_rw_mhaantiq = 0;
        g_rw_credits = 0;
        g_rw_budget_logged = false;
    }
    if (!g_rw_budget_logged) {
        g_rw_budget_logged = true;
        glog("rewards: credits drop %d%% per kill, %d-%d", kRwCreditsDropChance, kRwCreditsDropMin, kRwCreditsDropMax);
    }
    int bp_ponte_creditos = 0, bp_ponte_mt = 0;
    if (std::uniform_int_distribution<int>(0, 99)(g_rw_rng) < kRwCreditsDropChance) {
        const int lo = std::max(1, kRwCreditsDropMin);
        const int hi = std::max(lo, kRwCreditsDropMax);
        const int32_t credits = std::uniform_int_distribution<int>(lo, hi)(g_rw_rng);
        bp_ponte_creditos = credits;
        const int64_t total = static_cast<int64_t>(static_cast<int32_t>(*(uint32_t*)(ext + kRwExtBounty))) + credits;
        *(uint32_t*)(ext + kRwExtBounty) = static_cast<uint32_t>(total > INT32_MAX ? INT32_MAX : total);
        g_rw_credits += credits;
        RwPostLootMessage(ext, kRwLootCredits, static_cast<uint32_t>(credits));
    }
    if (std::uniform_int_distribution<int>(0, 99)(g_rw_rng) < kRwMhaantiqChancePercent) {
        const int n = std::uniform_int_distribution<int>(kRwMhaantiqMin, kRwMhaantiqMax)(g_rw_rng);
        bp_ponte_mt = n;
        g_rw_mhaantiq += n;
        RwPostLootMessage(ext, kRwLootMhaantiq, static_cast<uint32_t>(n));
    }
    g_bp_drops++;
    g_bp_ponte++;
    if (bp_ponte_creditos >= 1) {
        g_bp_creditados++;
        g_bp_soma_creditado += bp_ponte_creditos;
    } else {
        g_bp_zero++;
    }
}

static void RwAddInt64(uintptr_t player, uintptr_t field, uint32_t hasbit, int64_t v)
{
    *(uint64_t*)(player + field) = *(uint64_t*)(player + field) + static_cast<uint64_t>(v);
    *(uint32_t*)(player + kRwPlayerHasBits) = *(uint32_t*)(player + kRwPlayerHasBits) | hasbit;
}


/* Component XP = mission XP / 4 (v38.1, decisao Joelmir, aproximacao
 * NAO-original marcada): native finish credits the FULL reward XP to
 * each of the 4 ship components (780 -> Groza L1 req 220 in 1 contract);
 * snapshot before the trampoline, rewrite to before + xp/4 after it
 * (780 -> 195/componente, Groza L1 em 2 contratos). Player XP inteiro,
 * armas/dispositivo mantem credito nativo inteiro (decisao so
 * componentes). Ship resolution mirrors native findShip(ships,
 * *(player+0xf0)) 0x17145ec read-only: embedded ships array, shipId
 * has-bit, exact GUID string, first match; no lockState check. */
static constexpr uintptr_t kRwPlayerSelectedShipId = 0xf0;
static constexpr uintptr_t kRwCollectionEmbedded = 0x10;
static constexpr uintptr_t kRwEmbeddedShips = 0xb0, kRwEmbeddedShipsCount = 0xb4;
static constexpr uintptr_t kRwShipHasBits = 0x08, kRwShipId = 0x8c;
static constexpr uint32_t kRwShipIdHasBit = 0x200000;
static constexpr uintptr_t kRwComponentXp = 0x34;
static constexpr uintptr_t kRwComponentOffsets[4] = {0x7c, 0x38, 0x60, 0x90};

static bool RwReadString(uintptr_t s, std::string* out)
{
    if (!s) return false;
    const uint8_t b = *(volatile uint8_t*)s;
    if (!(b & 1)) {
        if ((b >> 1) > 11) return false;
        *out = std::string((const char*)(s + 1), b >> 1);
        return true;
    }
    const uint32_t n = *(const uint32_t*)(s + 4);
    const char* ptr = *(char* const*)(s + 8);
    if (!ptr || n > 256) return false;
    *out = std::string(ptr, n);
    return true;
}

struct RwComponentSnapshot {
    uintptr_t ship = 0;
    std::string guid;
    int32_t before[4] = {0, 0, 0, 0};
};

static RwComponentSnapshot RwSnapshotComponents(uintptr_t player, uintptr_t ships, uintptr_t result)
{
    RwComponentSnapshot snap;
    if (!player || !ships || !result ||
        *(uint32_t*)(result + kRwResultFinishReason) != 1)
        return snap;
    std::string selected;
    if (!RwReadString(*(uintptr_t*)(player + kRwPlayerSelectedShipId), &selected))
        return snap;
    const uintptr_t embedded = *(uintptr_t*)(ships + kRwCollectionEmbedded);
    if (!embedded) return snap;
    const uintptr_t array = *(uintptr_t*)(embedded + kRwEmbeddedShips);
    const int32_t count = *(int32_t*)(embedded + kRwEmbeddedShipsCount);
    if (count < 0 || count > 4096 || (count > 0 && !array)) return snap;
    for (int32_t i = 0; i < count; i++) {
        const uintptr_t ship = *(uintptr_t*)(array + 4 * i);
        if (!ship) return RwComponentSnapshot();
        if (!(*(uint32_t*)(ship + kRwShipHasBits) & kRwShipIdHasBit)) continue;
        std::string guid;
        if (!RwReadString(*(uintptr_t*)(ship + kRwShipId), &guid))
            return RwComponentSnapshot();
        if (guid != selected) continue;
        snap.ship = ship;
        snap.guid = guid;
        for (int c = 0; c < 4; c++) {
            const uintptr_t comp = *(uintptr_t*)(ship + kRwComponentOffsets[c]);
            snap.before[c] = comp ? *(int32_t*)(comp + kRwComponentXp) : 0;
        }
        return snap;
    }
    return snap;
}

static void RwQuarterComponentXp(const RwComponentSnapshot& snap, int64_t mission_xp, uint32_t reason)
{
    if (!snap.ship || mission_xp <= 0) {
        glog("xp: components skipped reason=%u mission=%lld ship=%s", reason,
             static_cast<long long>(mission_xp),
             snap.ship ? snap.guid.c_str() : "not-found");
        return;
    }
    /* v38.137: jogador x5, componentes mantem ritmo atual baixo:
     * componente = XP original/4 = XP pago x5 /20, nao instantaneo.
     * Armas/dispositivo sem escritor local XP, intactos. */
    const int64_t quarter = mission_xp / 20;
    int32_t native_after[4], final_xp[4];
    for (int c = 0; c < 4; c++) {
        const uintptr_t comp = *(uintptr_t*)(snap.ship + kRwComponentOffsets[c]);
        native_after[c] = comp ? *(int32_t*)(comp + kRwComponentXp) : snap.before[c];
        const int64_t target = static_cast<int64_t>(snap.before[c]) + quarter;
        final_xp[c] = static_cast<int32_t>(
            std::max<int64_t>(INT32_MIN, std::min<int64_t>(INT32_MAX, target)));
        if (comp) *(int32_t*)(comp + kRwComponentXp) = final_xp[c];
    }
    glog("xp: components mission=%lld quarter=%lld ship=%s "
         "reactor %d/%d/%d generator %d/%d/%d plating %d/%d/%d thrust %d/%d/%d "
         "(before/native/final, v38.137 componente=XPoriginal/4=pago-x5/20 ritmo atual)",
         static_cast<long long>(mission_xp), static_cast<long long>(quarter),
         snap.guid.c_str(),
         snap.before[0], native_after[0], final_xp[0],
         snap.before[1], native_after[1], final_xp[1],
         snap.before[2], native_after[2], final_xp[2],
         snap.before[3], native_after[3], final_xp[3]);
}

// void MissionService::finish(Mission&, Player&, Collection& ships, Collection& weapons,
//                             Collection& devices, const MissionResult&)
// r0 = this (service), r1 = mission, r2 = player, r3..r5 = ships/weapons/devices,
// [sp] = result. Full replacement: the original runs first (trampoline),
// then the rewards are added before the broker saves the player.
static void RwMissionFinish(uintptr_t service, uintptr_t mission, uintptr_t player, uintptr_t ships, uintptr_t weapons,
                            uintptr_t devices, uintptr_t result)
{
    using FinishFn = void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
    static unsigned finish_crumb_seq = 0;
    const unsigned fcrumb = __sync_fetch_and_add(&finish_crumb_seq, 1) + 1;
    glog("finish-crumb v38.115 #%u enter service=%08x mission=%08x result=%08x", fcrumb, (unsigned)service, (unsigned)mission, (unsigned)result);
    glog("finish-crumb v38.115 #%u antes BossEventsBeforeFinish", fcrumb);
    block_b::BossEventsBeforeFinish(player);
    glog("finish-crumb v38.115 #%u antes BlueprintDropsBeforeFinish", fcrumb);
    block_b::BlueprintDropsBeforeFinish(mission);
    const int64_t xp_before = static_cast<int64_t>(*(uint64_t*)(player + 0x110));
    const RwComponentSnapshot comp_snap = RwSnapshotComponents(player, ships, result);
    glog("finish-crumb v38.115 #%u antes finish-original", fcrumb);
    ((FinishFn)g_rw_finish_original)(service, mission, player, ships, weapons, devices, result);
    glog("finish-crumb v38.115 #%u exit finish-original", fcrumb);
    const int64_t xp_after = static_cast<int64_t>(*(uint64_t*)(player + 0x110));
    glog("xp: mission finish Player.xp %lld -> %lld (+%lld)",
         static_cast<long long>(xp_before), static_cast<long long>(xp_after),
         static_cast<long long>(xp_after - xp_before));
    RwQuarterComponentXp(comp_snap, xp_after - xp_before,
                         *(uint32_t*)(result + kRwResultFinishReason));
    glog("finish-crumb v38.115 #%u antes BlueprintDropsAfterFinish", fcrumb);
    block_b::BlueprintDropsAfterFinish(service, ships, weapons, devices, result);  // won: the mission's blueprint parts
    glog("finish-crumb v38.115 #%u antes BossEventsAfterFinish", fcrumb);
    block_b::BossEventsAfterFinish(service, player, ships, weapons, devices);      // boss kills raise their events

    const int32_t reported = static_cast<int32_t>(*(uint32_t*)(result + kRwResultBountyCredits));
    // The game's own total (RewardExtension bounty) can come back as 0, e.g. when the mission changes
    // location; the credits the player saw being picked up are counted here as well and the larger
    // amount is paid. An aborted mission (left via the menu) pays nothing, as in the original game.
    const bool aborted = *(uint32_t*)(result + kRwResultFinishReason) == kRwFinishReasonAbort;
    /* v36: native finish pays selected MT/XP, not creditsReward. */
    const int contract_credits =
        (!aborted && *(uint32_t*)(result + kRwResultFinishReason) == 1)
            ? p116_ct_selected_credits(mission) : -1;
    const int64_t credits = aborted ? 0 : std::max<int64_t>(reported, g_rw_credits) +
                                              (contract_credits > 0 ? contract_credits : 0);
    if (contract_credits > 0)
        glog("rewards: selected reward credits +%d (native finish does not pay creditsReward, wrapper paga uma vez)",
             contract_credits);
    const int64_t mhaantiq = aborted ? 0 : g_rw_mhaantiq;
    if (credits > 0) RwAddInt64(player, kRwPlayerCredits, kRwCreditsHasBit, credits);
    if (mhaantiq > 0) RwAddInt64(player, kRwPlayerMhaantiqs, kRwMhaantiqsHasBit, mhaantiq);
    glog("rewards: mission %s +%lld credits (picked up %lld, game total %d, now %lld), +%lld Mhaan-Tiq (now %lld)",
         aborted ? "aborted" : "end", static_cast<long long>(credits), static_cast<long long>(g_rw_credits), reported,
         static_cast<long long>(*(uint64_t*)(player + kRwPlayerCredits)), static_cast<long long>(mhaantiq),
         static_cast<long long>(*(uint64_t*)(player + kRwPlayerMhaantiqs)));
    g_bp_finish_seq++;
    glog("bounty v38.98 finish #%d missao=0x%08lx razao=%u "
         "abortada=%d setups=%d drops=%d creditados=%d zero=%d ponte=%d "
         "teto_mordeu=%d soma_bruto=%lld soma_creditado=%lld "
         "trocas_ext=%d perdido_troca=%lld recolhido=%lld reportado=%d "
         "contrato_creditos=%d pago=%lld duplicado_suspeito=%d "
         "(pagamento intacto, uma vez por finish)",
         g_bp_finish_seq, (unsigned long)mission,
         *(uint32_t*)(result + kRwResultFinishReason), aborted ? 1 : 0,
         g_bp_setups, g_bp_drops, g_bp_creditados, g_bp_zero, g_bp_ponte,
         g_bp_teto, static_cast<long long>(g_bp_soma_bruto),
         static_cast<long long>(g_bp_soma_creditado), g_bp_trocas_ext,
         static_cast<long long>(g_bp_perdido_troca),
         static_cast<long long>(g_rw_credits), reported, contract_credits,
         static_cast<long long>(credits),
         (g_bp_finish_seq > 1 && mission == g_bp_last_finish_mission &&
          g_bp_setups_desde_finish == 0) ? 1 : 0);
    g_bp_last_finish_mission = mission;
    g_bp_setups = g_bp_drops = g_bp_creditados = g_bp_zero = 0;
    g_bp_ponte = g_bp_teto = g_bp_trocas_ext = 0;
    g_bp_setups_desde_finish = 0;
    g_bp_soma_bruto = g_bp_soma_creditado = g_bp_perdido_troca = 0;
    g_rw_mhaantiq = 0;
    g_rw_credits = 0;
    g_rw_budget_logged = false;
    g_rw_ext = 0;
    p116_ct_bounty_reset();
    p116_power_ctx_clear();  // v38.4 difficulty power context ends with the mission
    p116_pain_bonus_clear();  // v38.104 bonus Pain nao vaza p/ proxima missao
    p116_current_proto_type_clear();  // v38.104 tipo nao vaza
    wingmen_miss::SetRestritaAtiva(0, "mission finish");  // v38.50 restrita nao vaza p/ proxima missao
    ia_eq::SetAtiva(0, -1, "mission finish");  // v38.52 IA nao vaza
    glog("finish-crumb v38.115 #%u antes EventsMissionFinished", fcrumb);
    block_b::EventsMissionFinished(service, mission, player, ships, weapons, devices, result);
    glog("finish-crumb v38.115 #%u exit", fcrumb);
}

/* ------------------------------------------------------------------ */
/* Weapon upgrades in credits (rewards.cpp)                            */
/* ------------------------------------------------------------------ */

// GUI::UpgradeButton layout
static constexpr uintptr_t kRwButtonAnim = 0x178, kRwButtonBuy = 0x150, kRwButtonCreditsCost = 0x180,
                           kRwButtonMhaantiqCost = 0x184;
static constexpr uint32_t kRwCostsCredits = 0;

// Replaces the call UpgradeButton::setQuickFinish(seconds, price, affordable)
// in WeaponUpgradeView::updateUgrade and ShipUpgradeView::updateUgrade via
// BL to the cave stub (0xed2414). Only those call sites are redirected, so
// the device caller runs the original. Generic: affordable and funds are
// recomputed in credits.
static void RwWeaponQuickFinish(uintptr_t button, uint32_t seconds, uint32_t price, uint32_t affordable)
{
    using QuickFinishFn = void (*)(uintptr_t, uint32_t, uint32_t, uint32_t);
    using SetCostsFn = void (*)(uintptr_t, uint32_t, uint32_t, uint32_t);
    if (const uintptr_t player = ShopPlayer())
        affordable = static_cast<int64_t>(*(uint64_t*)(player + kRwPlayerCredits)) >= static_cast<int64_t>(price);
    float anim;
    const uint32_t raw = *(uint32_t*)(button + kRwButtonAnim);
    memcpy(&anim, &raw, 4);
    ((QuickFinishFn)g_rw_quick_finish)(button, seconds, price, affordable);
    if (anim > 0.0f) return;  // the original ignores the call while the button animates
    *(uint32_t*)(button + kRwButtonCreditsCost) = price;
    *(uint32_t*)(button + kRwButtonMhaantiqCost) = 0;
    if (const uintptr_t buy = *(uintptr_t*)(button + kRwButtonBuy))
        ((SetCostsFn)g_rw_buy_set_costs)(buy, price, affordable, kRwCostsCredits);
}

// GUI::BuyButtonNew layout: Flash values of the costs icon and text (type 0x0a = display object once
// attached), costs type, affordable flag and the per-type price slots.
static constexpr uintptr_t kRwBuyIconClip = 0x174, kRwBuyTextClip = 0x194, kRwBuyAffordable = 0x1f4,
                           kRwBuyCostsType = 0x1fc, kRwBuyCreditsCost = 0x200, kRwBuyMhaantiqCost = 0x204;
static constexpr uintptr_t kRwViewSelectedButton = 0x11c;

static bool RwClipReady(uintptr_t value) { return (*(uint32_t*)(value) & 0x8f) == 0x0a; }

// Replaces the tail call WeaponUpgradeView::update -> updateUgrade.
// updateUgrade's only caller is update() (see the header), so this runs
// as an entry hook on updateUgrade itself: original first, then the
// redraw — the same order as the bridge.
static void RwWeaponViewUpdate(uintptr_t view)
{
    using UpdateUgradeFn = void (*)(uintptr_t);
    using SetCostsFn = void (*)(uintptr_t, uint32_t, uint32_t, uint32_t);
    static uintptr_t last_buy = 0, last_cost = 0, last_affordable = 0, frames = 0;
    ((UpdateUgradeFn)g_rw_update_ugrade)(view);
    const uintptr_t button = *(uintptr_t*)(view + kRwViewSelectedButton);
    const uintptr_t buy = button ? *(uintptr_t*)(button + kRwButtonBuy) : 0;
    if (!buy || !RwClipReady(buy + kRwBuyIconClip) || !RwClipReady(buy + kRwBuyTextClip)) return;
    const uint32_t type = *(uint32_t*)(buy + kRwBuyCostsType);
    if (type != 0 && type != 1) return;  // other states (e.g. upgrade finished) keep their look
    const uint32_t cost = *(uint32_t*)(buy + (type == 1 ? kRwBuyMhaantiqCost : kRwBuyCreditsCost));
    uint32_t affordable = *(uint8_t*)(buy + kRwBuyAffordable);
    if (const uintptr_t player = ShopPlayer())
        affordable = static_cast<int64_t>(*(uint64_t*)(player + kRwPlayerCredits)) >= static_cast<int64_t>(cost);
    ++frames;
    if (type == 0 && buy == last_buy && cost == last_cost && affordable == last_affordable && frames < 30) return;
    frames = 0;
    // UpgradeButton::handleUpgrade opens the "not enough" popup with the button's own funds
    // (credits +0x180, Mhaan-Tiq +0x184); keep them as credits like the redrawn price.
    *(uint32_t*)(button + kRwButtonCreditsCost) = cost;
    *(uint32_t*)(button + kRwButtonMhaantiqCost) = 0;
    last_buy = buy;
    last_cost = cost;
    last_affordable = affordable;
    ((SetCostsFn)g_rw_buy_set_costs)(buy, cost, affordable, kRwCostsCredits);
}

static constexpr uintptr_t kRwQuickFinishCave = 0xed2414;

// Cave state: 1 = 12 zero bytes (free), 2 = our stub + zero guard,
// 0 = anything else (fail closed, never overwrite unknown code).
static int RwQuickFinishCaveState()
{
    const uintptr_t cave = gofm(kRwQuickFinishCave);
    static const uint16_t kJump[] = {0xf8df, 0xf000};  // ldr.w pc, [pc, #0]
    const bool guard = *(volatile uint32_t*)(cave + 8) == 0;
    if (!guard) return 0;
    if (*(volatile uint32_t*)cave == 0 && *(volatile uint32_t*)(cave + 4) == 0) return 1;
    if (Expect16(cave, kJump, 2) &&
        *(volatile uint32_t*)(cave + 4) == (uint32_t)((uintptr_t)&RwWeaponQuickFinish | 1u))
        return 2;
    return 0;
}

static void RwInstallWeaponUpgradeCredits()
{
    g_rw_quick_finish = resolve_sym2("_ZN3GUI13UpgradeButton14setQuickFinishEijb");
    g_rw_buy_set_costs = resolve_sym2("_ZN3GUI12BuyButtonNew8setCostsEjbNS_9CostsType4EnumE");
    // WeaponUpgradeView::updateUgrade: blx setQuickFinish -> bl to the
    // cave stub -> RwWeaponQuickFinish (v38.1; near mmap cannot land
    // in BL range, the window is inside the game RX LOAD).
    static const uint16_t kCallFrom[] = {0xf6bb, 0xe150};
    const uintptr_t call_site = gofm(0x135dfe2);
    const int cave_state = RwQuickFinishCaveState();
    if (g_rw_quick_finish && g_rw_buy_set_costs && cave_state &&
        Expect16(call_site, kCallFrom, 2)) {
        if (cave_state == 1) JumpTo(gofm(kRwQuickFinishCave), (uintptr_t)&RwWeaponQuickFinish);
        WriteBl(call_site, gofm(kRwQuickFinishCave) | 1);
    } else {
        glog("rewards: weapon quick-finish price not redrawn (unexpected code)");
    }
    // WeaponUpgradeView::updateUgrade entry hook (see RwWeaponViewUpdate): the
    // bridge replaced update()'s tail call; updateUgrade's only caller is update().
    g_rw_update_ugrade = resolve_sym2("_ZN3GUI17WeaponUpgradeView12updateUgradeEv");
    static const uint16_t kUgradeHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb081, 0x4604};
    const uintptr_t update_ugrade = g_rw_update_ugrade & ~1u;
    if (g_rw_update_ugrade && g_rw_buy_set_costs && update_ugrade &&
        check_hook_10(update_ugrade, kUgradeHead, 5, (uintptr_t)&RwWeaponViewUpdate) == 1) {
        g_rw_update_ugrade = make_trampoline(update_ugrade, 10);
        if (!g_rw_update_ugrade || !install_hook_stub_10(update_ugrade, (uintptr_t)&RwWeaponViewUpdate,
                                                         "rewards::weaponViewUpdate")) {
            g_rw_update_ugrade = 0;
            glog("rewards: weapon upgrade price not redrawn (unexpected code)");
        }
    } else {
        glog("rewards: weapon upgrade price not redrawn (unexpected code)");
    }
    // WeaponUpgradeView::setupUpgradeButton gave the upgrade button its price as Mhaan-Tiq
    // (setCosts(price, mhaantiq >= price, MHAANTIQ)): tapping it with too few Mhaan-Tiq opened the
    // "you need more Mhaan-Tiq" popup even though the upgrade is paid with credits. It now uses
    // HangarChildMediator::getCredits and CostsType CREDITS.
    static const uint16_t kGetMhFrom[] = {0xf6b4, 0xe56e};
    static const uint16_t kCostsFrom[] = {0x2301}, kCostsTo[] = {0x2300};
    const uintptr_t get_mhaantiq_call = gofm(0x135e25a), costs_type = gofm(0x135e26a);
    const uintptr_t get_credits = gofm(0xe18c3c);  // PLT entry of HangarChildMediator::getCredits
    bool setup_ok = false;
    if (Expect16(get_mhaantiq_call, kGetMhFrom, 2) && Expect16(costs_type, kCostsFrom, 1)) {
        WriteBlx(get_mhaantiq_call, get_credits);
        patch_write(costs_type, kCostsTo, 2);  // movs r3, #0 (CostsType CREDITS)
        setup_ok = true;
    } else if (Expect16(costs_type, kCostsTo, 1)) {
        setup_ok = true;  // already patched
    }
    if (!setup_ok) glog("rewards: weapon upgrade button still checks Mhaan-Tiq (unexpected code)");
    static const uint16_t kCacheFrom[] = {0x6de2}, kCacheTo[] = {0x6c62};
    static const uint16_t kInstFrom[] = {0xf852, 0xcf98}, kInstTo[] = {0xf852, 0xcf50};
    static const uint16_t kBitFrom[] = {0xf446, 0x1680}, kBitTo[] = {0xf446, 0x7600};
    const bool ok = setup_ok &&
        // EntityCache::createWeaponCache: per-level price = creditCosts (+0x44) instead of instantCompletionPrice (+0x5c)
        Patch16(gofm(0x13ada08), kCacheFrom, kCacheTo, 1) &&
        // UpgradeService::instantUpgrade(Weapon&, Player&): ldr r12, [r2, #0x98]! (mhaantiqs) -> #0x50 (credits)
        Patch16(gofm(0x13b1dfa), kInstFrom, kInstTo, 2) &&
        // and its has-bit: orr r6, r6, #0x100000 -> #0x200
        Patch16(gofm(0x13b1e18), kBitFrom, kBitTo, 2);
    glog("rewards: weapon upgrades %s", ok ? "cost credits" : "NOT patched (unexpected code)");
}

/* ------------------------------------------------------------------ */
/* Ship component upgrades in credits (v38)                            */
/* ------------------------------------------------------------------ */

// Ship component instant upgrade: Mhaan-Tiq -> credits (CreditCosts),
// the weapon conversion's analogue (work/v38-ship-credits.md). The
// native credits state is NOT used: its price (upgradeCompletionPrice)
// has no local writer and would read 0/stale, so the premium "MT" state
// is kept and only its currency/affordable/type are switched, after the
// cache price becomes CreditCosts — display and debit then read the
// same number. No view redraw hook (onCreditsChanged refreshes the
// button natively once the type is CREDITS).
//
// FAIL-CLOSED, all-or-nothing (stricter than the weapon, which installs
// in pieces): every site, both symbols and the cave stub are
// checked BEFORE any game byte is written — a partial conversion
// (credits display / Mhaan-Tiq debit or vice versa) must never happen.
// Each site may hold the original or the already-patched bytes
// (idempotent). Failure is registered in the hooks accounting, not
// only in this log line.
static void RwInstallShipUpgradeCredits()
{
    g_hooks_expected++;
    auto fail = [](const char* site) {
        glog("rewards: ship upgrades NOT patched (%s)", site);
        hook_failed("rewards::shipUpgradeCredits");
    };
    if (!g_rw_quick_finish) g_rw_quick_finish = resolve_sym2("_ZN3GUI13UpgradeButton14setQuickFinishEijb");
    if (!g_rw_buy_set_costs)
        g_rw_buy_set_costs = resolve_sym2("_ZN3GUI12BuyButtonNew8setCostsEjbNS_9CostsType4EnumE");
    if (!g_rw_quick_finish || !g_rw_buy_set_costs) {
        fail("setQuickFinish/setCosts symbol not found");
        return;
    }
    // 1: ship cache price helper: ldr r2, [r4, #0x5c] (instantCompletionPrice)
    //    -> ldr r2, [r4, #0x44] (CreditCosts); feeds display and debit alike.
    static const uint16_t kCacheFrom[] = {0x6de2}, kCacheTo[] = {0x6c62};
    // 2: showMhaantiqUpgradeState: blx HangarChildMediator::getMhaanTiq
    //    (PLT 0xe12d38) -> blx getCredits (PLT 0xe18c3c, as the weapon).
    static const uint16_t kGetMhFrom[] = {0xf6c8, 0xe3b8}, kGetCrTo[] = {0xf6ce, 0xe33a};
    // 3: showMhaantiqUpgradeState: movs r3, #1 (CostsType MHAANTIQ) -> #0 (CREDITS).
    static const uint16_t kCostsFrom[] = {0x2301}, kCostsTo[] = {0x2300};
    // 4: UpgradeService::instantUpgrade(Ship&, Player&, ShipComponentType):
    //    ldr lr, [r2, #0x98]! (mhaantiqs) -> #0x50 (credits).
    static const uint16_t kInstFrom[] = {0xf852, 0xef98}, kInstTo[] = {0xf852, 0xef50};
    // 5: and its has-bit: orr r6, r6, #0x100000 -> #0x200.
    static const uint16_t kBitFrom[] = {0xf446, 0x1680}, kBitTo[] = {0xf446, 0x7600};
    // 6: ShipUpgradeView::updateUgrade: blx setQuickFinish -> bl to
    //    the cave stub (shared with weapon, installed by either).
    static const uint16_t kCallFrom[] = {0xf6cf, 0xe090};
    struct Site {
        uintptr_t addr;
        const uint16_t* from;
        const uint16_t* to;
        int n;
        const char* what;
    };
    const Site sites[] = {
        {gofm(0x13ae122), kCacheFrom, kCacheTo, 1, "unexpected code at 0x13ae122 (ship cache price)"},
        {gofm(0x134a5c6), kGetMhFrom, kGetCrTo, 2, "unexpected code at 0x134a5c6 (showMhaantiqUpgradeState getMhaanTiq)"},
        {gofm(0x134a5d6), kCostsFrom, kCostsTo, 1, "unexpected code at 0x134a5d6 (showMhaantiqUpgradeState CostsType)"},
        {gofm(0x13b1d48), kInstFrom, kInstTo, 2, "unexpected code at 0x13b1d48 (instantUpgrade(Ship) balance)"},
        {gofm(0x13b1d66), kBitFrom, kBitTo, 2, "unexpected code at 0x13b1d66 (instantUpgrade(Ship) has-bit)"},
    };
    // Preflight: 1 = original, 2 = already patched, 0 = neither.
    int state[5];
    for (int i = 0; i < 5; i++) {
        state[i] = Expect16(sites[i].addr, sites[i].from, sites[i].n)
                       ? 1
                       : (Expect16(sites[i].addr, sites[i].to, sites[i].n) ? 2 : 0);
        if (!state[i]) {
            fail(sites[i].what);
            return;
        }
    }
    const uintptr_t call_site = gofm(0x134a160);
    const bool call_orig = Expect16(call_site, kCallFrom, 2);
    const int cave_state = RwQuickFinishCaveState();
    if (!call_orig && cave_state != 2) {
        fail("unexpected code at 0x134a160 (ShipUpgradeView::updateUgrade setQuickFinish call)");
        return;
    }
    if (!cave_state) {
        fail("quick-finish cave 0xed2414 not zero/stub (unexpected binary)");
        return;
    }
    // Apply (Patch16/WriteBlx/WriteBl only where the original bytes are).
    if (cave_state == 1) JumpTo(gofm(kRwQuickFinishCave), (uintptr_t)&RwWeaponQuickFinish);
    for (int i = 0; i < 5; i++)
        if (state[i] == 1) {
            if (i == 1)
                WriteBlx(sites[i].addr, gofm(0xe18c3c));  // PLT of HangarChildMediator::getCredits
            else
                Patch16(sites[i].addr, sites[i].from, sites[i].to, sites[i].n);
        }
    if (call_orig) WriteBl(call_site, gofm(kRwQuickFinishCave) | 1);
    // Re-verify the final bytes of all six sites + cave stub/guard.
    for (int i = 0; i < 5; i++)
        if (!Expect16(sites[i].addr, sites[i].to, sites[i].n)) {
            glog("rewards: ship upgrades patch FAILED verification (%s)", sites[i].what);
            hook_failed("rewards::shipUpgradeCredits");
            return;
        }
    if (RwQuickFinishCaveState() != 2) {
        glog("rewards: ship upgrades patch FAILED verification (cave stub)");
        hook_failed("rewards::shipUpgradeCredits");
        return;
    }
    g_hooks_installed++;
    glog("rewards: ship upgrades cost credits (quick-finish cave stub 0xed2414)");
}

// LocalDataManager::setPlayer(const Player&) rewritten as new Thumb code (same as the original plus a
// creditsChanged call per listener, vtable slot 0x0c, and a reviveCoinsChanged call, slot 0x14, next to
// mhaantiqChanged, slot 0x10). PlayerDataManager::setPlayer only tells them what differs from the player it
// holds, and the bridge (shop bundles, kill rewards) changes that very player, so nothing differed.
static void RwInstallCreditsDisplay()
{
    const uintptr_t set_player = resolve_sym2("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE") & ~1u;
    const uintptr_t pdm_set_player = resolve_sym2("_ZN17PlayerDataManager9setPlayerERKN7network5model6PlayerE");
    // push; add r7; sub sp; mov r4,r0; blx PlayerDataManager::setPlayer; ldrd r5,r6,[r4,#116]
    static const uint16_t kHead[] = {0xb5f0, 0xaf03, 0xb081, 0x4604};
    static const uint16_t kLdrd[] = {0xe9d4, 0x561d};
    if (!set_player || !pdm_set_player || (set_player & 3) != 2 || !Expect16(set_player, kHead, 4) ||
        !Expect16(set_player + 12, kLdrd, 2)) {
        glog("rewards: credits display not refreshed after spending (unexpected code)");
        return;
    }
    static const uint16_t kCode[] = {
        0xb5f0, 0xaf03, 0xb081, 0x4604,  // push {r4-r7,lr}; add r7,sp,#12; sub sp,#4; mov r4,r0
        0xf8df, 0xc040, 0x47e0,          // ldr.w ip,[pc,#64] (PlayerDataManager::setPlayer); blx ip
        0xe9d4, 0x561d,                  // ldrd r5,r6,[r4,#116] (listeners)
        0x42b5, 0xd018,                  // loop: cmp r5,r6; beq end
        0xf8d4, 0x0084, 0xf8d0, 0x1098,  // ldr.w r0,[r4,#0x84] (Player); ldr.w r1,[r0,#0x98] (mhaantiqs)
        0x6828, 0x6802, 0x6912, 0x4790,  // ldr r0,[r5]; ldr r2,[r0]; ldr r2,[r2,#0x10]; blx r2
        0xf8d4, 0x0084, 0x6d01,          // ldr.w r0,[r4,#0x84]; ldr r1,[r0,#0x50] (credits)
        0x6828, 0x6802, 0x68d2, 0x4790,  // ldr r0,[r5]; ldr r2,[r0]; ldr r2,[r2,#0xc]; blx r2
        0xf8d4, 0x0084, 0xf8d0, 0x10d8,  // ldr.w r0,[r4,#0x84]; ldr.w r1,[r0,#0xd8] (revivePoints)
        0x6828, 0x6802, 0x6952, 0x4790,  // ldr r0,[r5]; ldr r2,[r0]; ldr r2,[r2,#0x14] (reviveCoinsChanged); blx r2
        0x3504, 0xe7e4,                  // adds r5,#4; b loop
        0xb001, 0xbdf0,                  // end: add sp,#4; pop {r4-r7,pc}
    };
    const size_t code_size = (80 + (size_t)g_pagesz - 1) & ~((size_t)g_pagesz - 1);
    uint8_t* code = (uint8_t*)alloc_exec(80);
    if (!code) {
        glog("rewards: credits display not refreshed after spending (unexpected code)");
        return;
    }
    mprotect(code, code_size, PROT_READ | PROT_WRITE);
    for (size_t i = 0; i < sizeof(kCode) / 2; ++i)
        *(uint16_t*)(code + 2 * i) = kCode[i];
    *(uint32_t*)(code + 76) = (uint32_t)(pdm_set_player | 1u);
    __builtin___clear_cache((char*)code, (char*)(code + 80));
    mprotect(code, code_size, PROT_READ | PROT_EXEC);
    const uint16_t nop = 0xBF00;
    patch_write(set_player, &nop, 2);  // nop, so the jump is 4-byte aligned
    JumpTo(set_player + 2, (uintptr_t)code | 1u);
    glog("rewards: credits and revive coins displays refresh when they change in place");
}

void InstallRewards()
{
    F_rw.next_bounty = resolve_sym2("_ZN19KillBountyGenerator12generateNextEv");
    F_rw.msg_ctor = resolve_sym2("_ZN16GuiUpdateMessageC2E12MESSAGE_TYPEij");
    F_rw.msg_move = resolve_sym2("_ZN16GuiUpdateMessageC2EOS_");
    F_rw.msg_dtor = resolve_sym2("_ZN16GuiUpdateMessageD2Ev");
    F_rw.msg_push_slow = resolve_sym2(
        "_ZNSt6__ndk16vectorI16GuiUpdateMessageNS_9allocatorIS1_EEE21__push_back_slow_pathIS1_EEvOT_");
    const uintptr_t drop = resolve_sym2("_ZN15RewardExtension14dropKillBountyERN2ae3ecs6EntityE") & ~1u;
    const uintptr_t finish =
        resolve_sym2("_ZN11progression14MissionService6finishERN7network5model7MissionERNS2_6PlayerERNS2_"
                     "10CollectionES8_S8_RKNS2_13MissionResultE") &
        ~1u;
    if (!F_rw.next_bounty || !F_rw.msg_ctor || !F_rw.msg_move || !F_rw.msg_dtor || !F_rw.msg_push_slow || !drop ||
        !finish || (drop & 3) || (finish & 3)) {
        glog("rewards: symbols not found, not installed");
        return;
    }

    // Older patched game libraries add the bounty to Mhaan-Tiq inside finish (branch at 0x13aa8de);
    // put the original instruction back (ldr.w r1, [r6, #0x80]).
    const uintptr_t hook = gofm(0x13aa8de);
    static const uint16_t kHookOrig[] = {0xf8d6, 0x1080};
    static const uint16_t kHookPatched[] = {0xf408, 0xbb3d};
    if (!Expect16(hook, kHookOrig, 2)) {
        if (Expect16(hook, kHookPatched, 2)) {
            patch_write(hook, kHookOrig, 4);
        } else {
            glog("rewards: unexpected code in MissionService::finish, not installed");
            return;
        }
    }
    // finish starts with push.w {r4-r11,lr}; add r7,sp,#0xc; sub sp,#0x1c (8 bytes, position independent)
    static const uint16_t kFinishHead[] = {0xe92d, 0x4ff0, 0xaf03, 0xb087};
    static const uint16_t kDropHead[] = {0xb5d0, 0xaf02};
    if (!Expect16(finish, kFinishHead, 4) || !Expect16(drop, kDropHead, 2)) {
        glog("rewards: unexpected function prologue, not installed");
        return;
    }
    g_rw_finish_original = make_trampoline(finish, 8);
    if (!g_rw_finish_original) {
        glog("rewards: unexpected function prologue, not installed");
        return;
    }

    RwInstallWeaponUpgradeCredits();
    RwInstallShipUpgradeCredits();  // same phase, before any ship cache is created
    RwInstallCreditsDisplay();
    install_hook_stub(drop, (uintptr_t)&RwDropKillBounty, "rewards::dropKillBounty");
    install_hook_stub(finish, (uintptr_t)&RwMissionFinish, "rewards::missionFinish");
    glog("rewards: installed (%d%% credits %d-%d, %d%% Mhaan-Tiq %d-%d per kill)", kRwCreditsDropChance,
         kRwCreditsDropMin, kRwCreditsDropMax, kRwMhaantiqChancePercent, kRwMhaantiqMin, kRwMhaantiqMax);
}

}  // namespace block_a2

using block_a2::InstallRewards;
using block_a2::InstallShop;
