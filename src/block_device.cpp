/* block_device.cpp — v38 device upgrade (projeto 116).
 *
 * Local authority for LocalDataManager::{upgrade,start,speedUp,finish}
 * DeviceUpgrade, following work/v38-device-impl.md (pseudocode §7,
 * guards §6, symbols §8). In the original free game the server debited
 * and levelled; in premium these four methods are "Not implemented"
 * stubs. Costs/XP/max below are faithful to the game data census
 * (59/59 DeviceUpgrade tracks identical, v38-upgrade-dados.md); the
 * local execution itself is a declared non-original approximation,
 * like the v36 contracts. If the game data changes, the census must
 * be redone before reusing the tables.
 *
 * Hooks (5, all fail-closed: every symbol resolved and every prologue
 * verified BEFORE any patch; if anything is missing/mismatched, none
 * is installed and all five are counted as failed hooks):
 *   - upgradeDevice       0xf930f4  hook8 full-replace
 *   - startDeviceUpgrade  0xf93210  hook8 full-replace
 *   - speedUpDeviceUpgrade 0xf9332c hook8 full-replace
 *   - finishDeviceUpgrade 0xf93448  hook8 full-replace
 *     All four stubs are 0 mod 4 with prologue b5b0 af02 b08e 4604
 *     (push {r4,r5,r7,lr}; add r7,sp,#8; sub sp,#0x38; mov r4,r0),
 *     verified against the pristine libgofm_arm32.so. The originals
 *     only emitError("Failed","Not implemented"), so no trampoline.
 *     start/speed/finish collapse into the same instant path as
 *     upgrade (premium regime, timers off), mirroring native
 *     ship/weapon instant upgrades. A timed upgrade already paid in
 *     another regime (upgradeStatus==2) is completed WITHOUT debit
 *     via speed/finish, and refused via upgrade/start.
 *   - PlayerDataManager::setDevices 0xf9c97e (2 mod 4) hook10
 *     WRAPPER + verbatim trampoline, for the displayed-price ensure
 *     (v38-device-impl.md §5.3): the UI price is Device+0x28
 *     (upgradeCompletionPrice), which is 0/absent in a local save, so
 *     without this the first purchase would show 0 and debit the
 *     table price. The wrapper runs EnsureDevicePrices() on the
 *     INCOMING collection before calling the original through the
 *     trampoline, so the stored copy (CopyFrom) and the DeviceData
 *     registry update inside the original already carry the correct
 *     price for every owned device (lockState==6, by level, 0 at
 *     max). This covers load, shop grants and our own publish.
 *     Recursion: the wrapper calls ONLY the trampoline (original
 *     prologue + jump to setDevices+10), never the hooked entry, and
 *     EnsureDevicePrices is pure scalar writes that calls nothing —
 *     so the ensure cannot recurse. A nested setDevices from a
 *     listener notified inside the original re-enters the wrapper,
 *     re-runs the idempotent ensure and publishes normally.
 *     Copied 10 bytes b5b0 af02 4604 f8d4 0090 = push {r4,r5,r7,lr};
 *     add r7,sp,#8; mov r4,r0; ldr.w r0,[r4,#0x90] — no PC-relative
 *     load/adr and no branch, so the verbatim trampoline is safe
 *     (same pattern as rewards::weaponViewUpdate in block_a2.cpp).
 *
 * Strings: real std::string locals (NDK libc++, std::__ndk1, same
 * layout as the game's), exactly as EvSkipEmitError in block_b.cpp;
 * the writeFile path arguments point at the broker's own std::string
 * objects, as in the shop. Device strings (deviceId,
 * upgradeFinishedAt) are never allocated/freed here — only has-bits
 * and scalars are touched.
 *
 * Integration (loader, not this file): #include "block_device.cpp"
 * with the other blocks and call InstallDeviceUpgrade() in
 * run_installs(). Order vs the other blocks does not matter for
 * correctness: every block calls setDevices/setPlayer through the
 * resolved entry address, so the wrapper / the credits-display
 * rewrite apply whoever installs first; installs all run inside
 * JNI_OnLoad before any game thread.
 */

#include <cstdint>
#include <cstring>
#include <string>

namespace block_device {

/* Tables gated by the v37.1 data census: 59/59 DeviceUpgrade tracks
 * identical, 5 levels each. Indexed by current level (0-based). */
static const int kDeviceCreditCosts[5] = {1000, 2500, 5000, 10000, 25000};
static const int kDeviceRequiredXp[5] = {100, 200, 300, 400, 500};
static const int kDeviceMaxLevel = 5;

/* Layout (v38-device-impl.md §3, proven in the v37.1 shop/skip). */
static constexpr uintptr_t kDmPlayer = 0x84;   // LocalDataManager: Player*
static constexpr uintptr_t kDmDevices = 0x90;  // LocalDataManager: devices Collection*
static constexpr uintptr_t kDmBroker = 0x100;  // LocalDataManager: ServiceBroker (embedded)
static constexpr uintptr_t kDmError = 0x180;   // LocalDataManager: network::Error (broker+0x80)
static constexpr uintptr_t kBrokerPlayerPath = 0xa4;   // ServiceBroker: std::string paths
static constexpr uintptr_t kBrokerDevicesPath = 0xc8;
static constexpr uintptr_t kPlayerHasBits = 0x08;
static constexpr uintptr_t kPlayerCredits = 0x50;      // int64
static constexpr uint32_t kPlayerCreditsHasBit = 0x200;
static constexpr uintptr_t kCollEmbedded = 0x10;       // Collection: Embedded*
static constexpr uintptr_t kEmbeddedDevices = 0x40;    // Embedded: devices elements*, count at +4
/* network::model::Device (0x44 bytes): offsets + has-bits. */
static constexpr uintptr_t kDevHasBits = 0x08;
static constexpr uintptr_t kDevLevel = 0x1c;           // 0-based, max 5
static constexpr uintptr_t kDevLockState = 0x20;       // owned == 6
static constexpr uintptr_t kDevCompletionPrice = 0x28; // credits price shown in the UI
static constexpr uintptr_t kDevInstantPrice = 0x2c;
static constexpr uintptr_t kDevSkipPricePerSec = 0x38; // float
static constexpr uintptr_t kDevStatus = 0x3c;          // == 2: timed upgrade running
static constexpr uintptr_t kDevXp = 0x40;
static constexpr uint32_t kDevLevelBit = 0x008;
static constexpr uint32_t kDevLockBit = 0x010;
static constexpr uint32_t kDevCompletionPriceBit = 0x020;
static constexpr uint32_t kDevFinishedAtBit = 0x040;
static constexpr uint32_t kDevFinishedAtClientBit = 0x080;
static constexpr uint32_t kDevInstantPriceBit = 0x100;
static constexpr uint32_t kDevSkipPriceBit = 0x200;
static constexpr uint32_t kDevStatusBit = 0x400;
static constexpr uint32_t kDevXpBit = 0x800;

struct DeviceFns {
    uintptr_t set_player = 0;    // LocalDataManager::setPlayer (credits display rewrite applies)
    uintptr_t set_devices = 0;   // PlayerDataManager::setDevices (hooked entry: ensure wrapper)
    uintptr_t set_state = 0;     // PlayerDataManager::setState
    uintptr_t emit_error = 0;    // PlayerDataManager::emitError
    uintptr_t error_ctor = 0;    // network::Error::Error(const std::string&, Type)
    uintptr_t error_dtor = 0;    // network::Error::~Error
    uintptr_t error_reset = 0;   // network::Error::reset
    uintptr_t write_file = 0;    // progression::writeFile
    uintptr_t find_device = 0;   // network::model::findDevice(Collection&, unsigned)
};
static DeviceFns F_dev;
static uintptr_t g_set_devices_original = 0;  // trampoline into setDevices
static bool g_device_installed = false;
static bool g_device_upgrade_busy = false;

/* Error popup, verbatim pattern of EvSkipEmitError (block_b.cpp). */
static void DeviceEmitError(uintptr_t dm, const char* title, const char* message)
{
    if (!dm || !F_dev.error_ctor || !F_dev.error_dtor || !F_dev.emit_error) return;
    using ErrorCtorFn = void (*)(uintptr_t, const std::string*, int);
    using ErrorDtorFn = void (*)(uintptr_t);
    using EmitErrorFn = void (*)(uintptr_t, const std::string*, uintptr_t);
    alignas(8) uint8_t errbuf[32];
    const std::string t(title), m(message);
    ((ErrorCtorFn)F_dev.error_ctor)((uintptr_t)errbuf, &m, 0);
    ((EmitErrorFn)F_dev.emit_error)(dm, &t, (uintptr_t)errbuf);
    ((ErrorDtorFn)F_dev.error_dtor)((uintptr_t)errbuf);
}

/* Displayed-price ensure: every owned device in the collection gets
 * upgradeCompletionPrice = CreditCosts[level] (0 at max level), with
 * its has-bit set, before the collection is published/saved. Pure
 * scalar writes; calls nothing, so it cannot recurse. Devices that
 * are not owned, have a corrupt level, or are mid timed-upgrade
 * (status==2, price already paid in that regime) are left untouched.
 * Returns how many devices were corrected; logs only on a change, so
 * the steady state (every setDevices) stays silent. */
static int EnsureDevicePrices(uintptr_t devices)
{
    if (!devices || (devices & 3)) return 0;
    const uintptr_t embedded = *(uintptr_t*)(devices + kCollEmbedded);
    if (!embedded || (embedded & 3)) return 0;
    const uintptr_t items = *(uintptr_t*)(embedded + kEmbeddedDevices);
    const uint32_t count = *(uint32_t*)(embedded + kEmbeddedDevices + 4);
    if (count == 0) return 0;
    if (!items || count > 4096) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            glog("device-upgrade: ensure refused, devices collection looks wrong (items 0x%08lx count %u)",
                 (unsigned long)items, count);
        }
        return 0;
    }
    int owned = 0, changed = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uintptr_t device = *(uintptr_t*)(items + 4 * i);
        if (!device || (device & 3)) continue;
        const uint32_t has = *(uint32_t*)(device + kDevHasBits);
        const int lock = (has & kDevLockBit) ? *(int32_t*)(device + kDevLockState) : 0;
        if (lock != 6) continue;
        const int level = (has & kDevLevelBit) ? *(int32_t*)(device + kDevLevel) : 0;
        if (level < 0 || level > kDeviceMaxLevel) continue;  // corrupt: never clamp
        const int status = (has & kDevStatusBit) ? *(int32_t*)(device + kDevStatus) : 0;
        if (status == 2) continue;  // timed upgrade running: do not rewrite its price
        owned++;
        const int price = level < kDeviceMaxLevel ? kDeviceCreditCosts[level] : 0;
        if ((has & kDevCompletionPriceBit) && *(int32_t*)(device + kDevCompletionPrice) == price)
            continue;
        *(int32_t*)(device + kDevCompletionPrice) = price;
        *(uint32_t*)(device + kDevHasBits) = has | kDevCompletionPriceBit;
        changed++;
    }
    if (changed)
        glog("device-upgrade: ensure completionPrice corrected %d of %d owned device(s) "
             "(credits by level, 0 at max)", changed, owned);
    return changed;
}

/* setDevices wrapper: ensure the incoming collection BEFORE the
 * original copies it into the data manager and updates the
 * DeviceData registry, so the UI never sees the local-save 0 price.
 * Calls only the trampoline — no recursion (see header). */
static void SetDevicesHook(uintptr_t dm, uintptr_t devices)
{
    EnsureDevicePrices(devices);
    using SetDevicesFn = void (*)(uintptr_t, uintptr_t);
    if (g_set_devices_original)
        ((SetDevicesFn)g_set_devices_original)(dm, devices);
}

enum DeviceVia { kViaUpgrade, kViaStart, kViaSpeed, kViaFinish };
static const char* ViaName(DeviceVia via)
{
    switch (via) {
        case kViaStart: return "start";
        case kViaSpeed: return "speed";
        case kViaFinish: return "finish";
        default: return "upgrade";
    }
}

/* One instant upgrade, mirroring native instantWeaponUpgrade:
 * setState(5) -> Error::reset -> mutate -> writeFile(player+devices,
 * no short-circuit) -> setPlayer/setDevices publish (always, even on
 * save failure: RAM/disk divergence is declared, no rollback, as
 * native) -> emitError on save failure -> setState(4), whose state
 * transition closes the mediator channel-11 cycle and refreshes the
 * view. Every guard runs before any mutation; a refusal debits
 * nothing, writes nothing, publishes nothing and shows the error
 * popup (no setState: nothing started — same as the stub/skip). */
static void DeviceUpgradeImpl(uintptr_t dm, uint32_t uid, DeviceVia via)
{
    if (g_device_upgrade_busy) {
        glog("device-upgrade: reentrant via %s uid %u ignored", ViaName(via), uid);
        return;
    }
    struct BusyGuard {
        ~BusyGuard() { g_device_upgrade_busy = false; }
    };
    g_device_upgrade_busy = true;
    BusyGuard busy;

    const uintptr_t player = dm ? *(uintptr_t*)(dm + kDmPlayer) : 0;
    const uintptr_t devices = dm ? *(uintptr_t*)(dm + kDmDevices) : 0;
    const uintptr_t broker = dm ? dm + kDmBroker : 0;
    const uintptr_t fs = broker ? *(uintptr_t*)broker : 0;
    if (!dm || !player || !devices || !fs) {
        glog("device-upgrade: via %s uid %u refused, collections not loaded", ViaName(via), uid);
        DeviceEmitError(dm, "Failed", "Upgrade not available");
        return;
    }
    /* Empty collection: refuse without findDevice, which would
     * allocate the Embedded and set a has-bit even on refusal. */
    const uintptr_t embedded = *(uintptr_t*)(devices + kCollEmbedded);
    if (!embedded || *(uint32_t*)(embedded + kEmbeddedDevices + 4) == 0) {
        glog("device-upgrade: via %s uid %u refused, no devices in collection", ViaName(via), uid);
        DeviceEmitError(dm, "Failed", "Upgrade not available");
        return;
    }
    using FindDeviceFn = uintptr_t (*)(uintptr_t, uint32_t);
    const uintptr_t device = ((FindDeviceFn)F_dev.find_device)(devices, uid);
    if (!device) {
        glog("device-upgrade: via %s uid %u refused, unknown device", ViaName(via), uid);
        DeviceEmitError(dm, "Failed", "Upgrade not available");
        return;
    }

    const uint32_t has = *(uint32_t*)(device + kDevHasBits);
    const int level = (has & kDevLevelBit) ? *(int32_t*)(device + kDevLevel) : 0;
    const int lock = (has & kDevLockBit) ? *(int32_t*)(device + kDevLockState) : 0;
    const int status = (has & kDevStatusBit) ? *(int32_t*)(device + kDevStatus) : 0;
    const int xp = (has & kDevXpBit) ? *(int32_t*)(device + kDevXp) : 0;
    const bool completing_timed =
        status == 2 && (via == kViaSpeed || via == kViaFinish);

    if (lock != 6) {
        glog("device-upgrade: via %s uid %u refused, device not owned (lockState %d)",
             ViaName(via), uid, lock);
        DeviceEmitError(dm, "Failed", "Upgrade not available");
        return;
    }
    if (level < 0 || level >= kDeviceMaxLevel) {
        glog("device-upgrade: via %s uid %u refused, level %d (max %d)",
             ViaName(via), uid, level, kDeviceMaxLevel);
        DeviceEmitError(dm, "Failed",
                        level >= kDeviceMaxLevel ? "Device already at max level"
                                                  : "Upgrade not available");
        return;
    }
    if (status == 2 && !completing_timed) {
        glog("device-upgrade: via %s uid %u refused, timed upgrade already running",
             ViaName(via), uid);
        DeviceEmitError(dm, "Failed", "Upgrade not available");
        return;
    }
    /* No RequiredPlayerLevel in the device data (census), so there is
     * no player-level guard to apply. XP was already validated at the
     * original start when completing a timed upgrade. */
    if (!completing_timed && xp < kDeviceRequiredXp[level]) {
        glog("device-upgrade: via %s uid %u refused, xp %d < required %d at level %d",
             ViaName(via), uid, xp, kDeviceRequiredXp[level], level);
        DeviceEmitError(dm, "Failed", "Not enough XP");
        return;
    }
    const int price = completing_timed ? 0 : kDeviceCreditCosts[level];
    const int64_t balance = *(int64_t*)(player + kPlayerCredits);
    if (balance < price) {
        glog("device-upgrade: via %s uid %u refused, balance %lld credits < price %d at level %d",
             ViaName(via), uid, (long long)balance, price, level);
        DeviceEmitError(dm, "Failed", "Not enough credits");
        return;
    }

    using SetStateFn = void (*)(uintptr_t, int);
    using SetCollectionFn = void (*)(uintptr_t, uintptr_t);
    using ErrorResetFn = void (*)(uintptr_t);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string*, uintptr_t);
    ((SetStateFn)F_dev.set_state)(dm, 5);
    ((ErrorResetFn)F_dev.error_reset)(dm + kDmError);

    if (price > 0) {
        *(int64_t*)(player + kPlayerCredits) = balance - price;
        *(uint32_t*)(player + kPlayerHasBits) |= kPlayerCreditsHasBit;
    }
    const int new_level = level + 1;
    *(int32_t*)(device + kDevLevel) = new_level;
    *(int32_t*)(device + kDevXp) = 0;       // xp reset, mirrors weapon instantUpgrade
    *(int32_t*)(device + kDevStatus) = 0;   // not upgrading
    *(int32_t*)(device + kDevCompletionPrice) =
        new_level < kDeviceMaxLevel ? kDeviceCreditCosts[new_level] : 0;
    *(int32_t*)(device + kDevInstantPrice) = 0;
    *(uint32_t*)(device + kDevSkipPricePerSec) = 0;  // float 0.0
    uint32_t new_has = has | kDevLevelBit | kDevXpBit | kDevStatusBit |
                       kDevCompletionPriceBit | kDevInstantPriceBit | kDevSkipPriceBit;
    new_has &= ~kDevFinishedAtClientBit;
    new_has &= ~kDevFinishedAtBit;  // string* itself untouched
    *(uint32_t*)(device + kDevHasBits) = new_has;

    /* Persist the ensured prices of every owned device too, not just
     * this one's next price (the publish below re-ensures, silently). */
    EnsureDevicePrices(devices);

    const bool ok_player =
        (((WriteFileFn)F_dev.write_file)(fs, (const std::string*)(broker + kBrokerPlayerPath),
                                         player) & 0xff) != 0;
    const bool ok_devices =
        (((WriteFileFn)F_dev.write_file)(fs, (const std::string*)(broker + kBrokerDevicesPath),
                                         devices) & 0xff) != 0;
    const bool saved = ok_player && ok_devices;

    ((SetCollectionFn)F_dev.set_player)(dm, player);
    ((SetCollectionFn)F_dev.set_devices)(dm, devices);  // wrapper: ensure + original
    if (!saved) DeviceEmitError(dm, "Failed", "Save failed");
    ((SetStateFn)F_dev.set_state)(dm, 4);
    glog("device-upgrade: uid %u via %s level %d->%d price %d credits %lld->%lld save %s",
         uid, ViaName(via), level, new_level, price, (long long)balance,
         (long long)(balance - price), saved ? "ok" : "FAILED");
}

static void HookUpgradeDevice(uintptr_t dm, uint32_t uid) { DeviceUpgradeImpl(dm, uid, kViaUpgrade); }
static void HookStartDevice(uintptr_t dm, uint32_t uid) { DeviceUpgradeImpl(dm, uid, kViaStart); }
static void HookSpeedDevice(uintptr_t dm, uint32_t uid) { DeviceUpgradeImpl(dm, uid, kViaSpeed); }
static void HookFinishDevice(uintptr_t dm, uint32_t uid) { DeviceUpgradeImpl(dm, uid, kViaFinish); }

void InstallDeviceUpgrade()
{
    if (g_device_installed) {
        glog("device-upgrade: already installed, ignoring second install");
        return;
    }
    auto E = [&](const char* n) {
        const uintptr_t a = resolve_sym2(n);
        if (!a) glog("device-upgrade: missing %s", n);
        return a;
    };
    /* Resolve EVERYTHING before patching anything (fail-closed, no
     * partial install: never leave start/speed/finish as stubs with
     * upgrade active, nor the price ensure without the upgrade). */
    F_dev.set_player = E("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE");
    F_dev.set_devices = E("_ZN17PlayerDataManager10setDevicesERKN7network5model10CollectionE");
    F_dev.set_state = E("_ZN17PlayerDataManager8setStateEN22PlayerDataManagerState4EnumE");
    F_dev.emit_error = E("_ZN17PlayerDataManager9emitErrorERKNSt6__ndk112basic_stringIcNS0_"
                         "11char_traitsIcEENS0_9allocatorIcEEEERKN7network5ErrorE");
    F_dev.error_ctor = E("_ZN7network5ErrorC1ERKNSt6__ndk112basic_stringIcNS1_11char_traitsIcEE"
                         "NS1_9allocatorIcEEEENS0_4Type4EnumE");
    F_dev.error_dtor = E("_ZN7network5ErrorD2Ev");
    F_dev.error_reset = E("_ZN7network5Error5resetEv");
    F_dev.write_file = E("_ZN11progression9writeFileERN2ae8resource14RootFileSystemERKNSt6__ndk1"
                         "12basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEERKN8protobuf7MessageE");
    F_dev.find_device = E("_ZN7network5model10findDeviceERNS0_10CollectionEj");
    const uintptr_t upgrade = resolve_sym2("_ZN16LocalDataManager13upgradeDeviceEj") & ~1u;
    const uintptr_t start = resolve_sym2("_ZN16LocalDataManager18startDeviceUpgradeEj") & ~1u;
    const uintptr_t speed = resolve_sym2("_ZN16LocalDataManager20speedUpDeviceUpgradeEj") & ~1u;
    const uintptr_t finish = resolve_sym2("_ZN16LocalDataManager19finishDeviceUpgradeEj") & ~1u;
    const uintptr_t set_devices = resolve_sym2("_ZN17PlayerDataManager10setDevicesERKN7network5model10CollectionE") & ~1u;

    static const uint16_t kStubHead[] = {0xb5b0, 0xaf02, 0xb08e, 0x4604};
    static const uint16_t kSetDevicesHead[] = {0xb5b0, 0xaf02, 0x4604, 0xf8d4, 0x0090};
    const bool symbols_ok = F_dev.set_player && F_dev.set_devices && F_dev.set_state &&
                            F_dev.emit_error && F_dev.error_ctor && F_dev.error_dtor &&
                            F_dev.error_reset && F_dev.write_file && F_dev.find_device &&
                            upgrade && start && speed && finish;
    const bool prologues_ok =
        symbols_ok && (upgrade & 3) == 0 && (start & 3) == 0 && (speed & 3) == 0 &&
        (finish & 3) == 0 && (set_devices & 3) == 2 &&
        check_hook(upgrade, kStubHead, 4, (uintptr_t)&HookUpgradeDevice) == 1 &&
        check_hook(start, kStubHead, 4, (uintptr_t)&HookStartDevice) == 1 &&
        check_hook(speed, kStubHead, 4, (uintptr_t)&HookSpeedDevice) == 1 &&
        check_hook(finish, kStubHead, 4, (uintptr_t)&HookFinishDevice) == 1 &&
        check_hook_10(set_devices, kSetDevicesHead, 5, (uintptr_t)&SetDevicesHook) == 1;
    uintptr_t trampoline = 0;
    if (prologues_ok) trampoline = make_trampoline(set_devices, 10);
    if (!prologues_ok || !trampoline) {
        glog("device-upgrade: %s, not installed (no partial hooks)",
             !symbols_ok ? "game functions not found"
                         : (!prologues_ok ? "unexpected prologue/alignment"
                                          : "setDevices trampoline failed"));
        /* Count all five as expected+failed so the hooks: X/Y summary
         * asserts instead of silently skipping this feature. */
        const char* names[5] = {"device::upgradeDevice", "device::startDeviceUpgrade",
                                "device::speedUpDeviceUpgrade", "device::finishDeviceUpgrade",
                                "device::setDevicesEnsure"};
        for (const char* n : names) {
            g_hooks_expected++;
            hook_failed(n);
        }
        return;
    }
    g_set_devices_original = trampoline;
    /* Alignment/prologues/trampoline are all pre-verified and installs
     * run single-threaded in JNI_OnLoad, so no install below can fail
     * after another succeeded (install_hook_stub* only refuses on the
     * alignment already checked). */
    const bool ok =
        install_hook_stub(upgrade, (uintptr_t)&HookUpgradeDevice, "device::upgradeDevice") &&
        install_hook_stub(start, (uintptr_t)&HookStartDevice, "device::startDeviceUpgrade") &&
        install_hook_stub(speed, (uintptr_t)&HookSpeedDevice, "device::speedUpDeviceUpgrade") &&
        install_hook_stub(finish, (uintptr_t)&HookFinishDevice, "device::finishDeviceUpgrade") &&
        install_hook_stub_10(set_devices, (uintptr_t)&SetDevicesHook, "device::setDevicesEnsure");
    if (!ok) {
        glog("device-upgrade: ASSERT FAILED hook install failed after pre-checks");
        return;
    }
    g_device_installed = true;
    glog("device-upgrade installed (4 stubs hook8 instant in credits 1000/2500/5000/10000/25000, "
         "xp 100/200/300/400/500, max level 5; setDevices hook10 ensure completionPrice of owned "
         "devices before publish; local authority NAO-original, costs/xp/max from data census)");
}

}  // namespace block_device

using block_device::InstallDeviceUpgrade;
