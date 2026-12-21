/* block_bp.cpp — v38.5 blueprint construction (base v38.4).
 *
 * Re-port of the v16 construct motor ONLY (PLANO-ATIVAR-INATIVOS Via 1):
 * no ensure-all, no gacha, no shop, no event/premium grants. Only
 * blueprints the player already owns (lockState 2, or 3 constructing)
 * with all parts complete can assemble.
 *
 * Currency proven in the binary (2026-12-12): GUI::BuyButtonNew::
 * setBlueprintReadyToAssemble(time, price, affordable) calls
 * setCosts(price, affordable, CostsType 0=CREDITS); setInstantConstruct
 * uses CostsType 1=MHAANTIQ (v38-ship-credits.md: CREDITS=0, MT=1).
 * So assembly charges proto Blueprint.completionPrice in CREDITS
 * (table below, generated from pristine data.pdb; Moornta 3000,
 * Styx 14200 match BLUEPRINTS-NAVES.md), instant charges
 * instantCompletionPrice in MT as displayed. Timer premium, no wait
 * (Joelmir decision): start/construct/finish complete instantly.
 * Already owned (lock 6) = grandfather, never charged retroactively.
 * Repeat tap harmless (owned check first). Insufficient balance
 * refuses before any mutation. Save failure rolls back lock+debit.
 *
 * Hooks: the 16 LocalDataManager stubs (construct/start/finish/
 * speedUp/instant x ship/weapon/device + purchaseBlueprintPart) are
 * replaced directly (all 0 mod 4, identical prologue b5b0 af02 b08e
 * 4604 verified in the pristine 32-bit lib) instead of the v16 vtable
 * patch, so hook accounting counts them fail-closed (77 -> 93).
 * purchaseBlueprintPart buys a missing part in MT at the static
 * data.pdb price (v16 behaviour, blueprint UI completeness).
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace block_bp {

struct BpPart {
    const char *guid;
    uint32_t uid;
    int needed;
    int mt_price; /* -1 = not buyable */
};

struct BpItem {
    int kind; /* 0 ship, 1 weapon, 2 device */
    const char *name;
    const char *guid;
    uint32_t uid;
    const char *bp_guid;
    uint32_t bp_uid;
    int32_t completion_price; /* credits, proven CostsType 0 */
    int32_t instant_price;    /* MT, proven CostsType 1 */
    float skip_per_sec;
    BpPart parts[3];
    int nparts;
};

/* 359 entries: 358 pristine data.pdb (v16 table) + Groza HONOR T0 v38.81, CRC32(guid)==uid
 * re-verified at install). Lookup only: nothing is ensured/created. */
static const BpItem kBpItems[] = {
#include "bp_items_358.inc"
};
static const int kBpCount = (int)(sizeof(kBpItems) / sizeof(kBpItems[0]));

/* Resolved game functions (symbol first, gofm() fallback = pristine
 * 32-bit lib offsets re-verified v16 2026-12-10). */
static uintptr_t g_find_ship, g_find_weapon, g_find_device;
static uintptr_t g_set_ships, g_set_weapons, g_set_devices;
static uintptr_t g_set_player, g_set_state, g_write_file;
static int g_installed = 0;

static uint32_t BpCrc32(const char *s)
{
    static uint32_t table[256];
    static int built = 0;
    if (!built) {
        for (int n = 0; n < 256; n++) {
            uint32_t c = (uint32_t)n;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[n] = c;
        }
        built = 1;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        c = table[(c ^ *p) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* libc++ std::string (12 bytes, 32-bit): long form byte0 bit0 set,
 * [s+8] data ptr, [s+4] size; short form chars at s+1, len byte0>>1. */
static std::string BpReadStdString(uintptr_t s)
{
    if (!s) return std::string();
    unsigned char b0 = *(unsigned char *)s;
    if (b0 & 1) {
        const char *p = *(const char **)(s + 8);
        uint32_t len = *(uint32_t *)(s + 4);
        if (!p || len > 4096) return std::string();
        return std::string(p, len);
    }
    return std::string((const char *)(s + 1), b0 >> 1);
}

/* Live layout (v16, proven): dm player +0x84, ships +0x88, weapons
 * +0x8c, devices +0x90; item has-bits +0x08, lock ship +0x48 /
 * weapon +0x1c / device +0x20, cfg ship +0x30 / weapon-device +0x14;
 * BlueprintConfig elems +0x2c count +0x30; part id string* +0x10,
 * amountFound +0x14. Player credits int64 +0x50 (has-bit 0x200),
 * Mhaan-Tiq int64 +0x98 (has-bit 0x100000). */
static void *BpColl(uintptr_t dm, int kind)
{
    return *(void **)(dm + (kind == 0 ? 0x88 : (kind == 1 ? 0x8c : 0x90)));
}

static void *BpFind(uintptr_t dm, const BpItem *it)
{
    void *coll = BpColl(dm, it->kind);
    if (!coll) return nullptr;
    using FindFn = void *(*)(void *, uint32_t);
    FindFn fn = (FindFn)(it->kind == 0 ? g_find_ship
                         : (it->kind == 1 ? g_find_weapon : g_find_device));
    return fn ? fn(coll, it->uid) : nullptr;
}

static int BpLockOff(const BpItem *it)
{
    return it->kind == 0 ? 0x48 : (it->kind == 1 ? 0x1c : 0x20);
}

/* Read lock + per-part amounts. Returns 1 if present in collection. */
static int BpReadItem(uintptr_t dm, const BpItem *it, int *amounts, int *lock)
{
    void *msg = BpFind(dm, it);
    if (!msg) return 0;
    uintptr_t m = (uintptr_t)msg;
    uint8_t hb = *(uint8_t *)(m + 8);
    int lock_bit = it->kind == 0 ? 0x80 : (it->kind == 1 ? 0x08 : 0x10);
    int cfg_bit = it->kind == 0 ? 0x10 : 0x02;
    int cfg_off = it->kind == 0 ? 0x30 : 0x14;
    *lock = (hb & lock_bit) ? *(int *)(m + BpLockOff(it)) : -1;
    for (int j = 0; j < it->nparts; j++) amounts[j] = -1;
    if (!(hb & cfg_bit)) return 1;
    uintptr_t cfg = *(uintptr_t *)(m + cfg_off);
    if (!cfg) return 1;
    uintptr_t elems = *(uintptr_t *)(cfg + 0x2c);
    int n = *(int *)(cfg + 0x30);
    if (!elems || n < 0 || n > 64) return 1;
    for (int k = 0; k < n; k++) {
        uintptr_t part = *(uintptr_t *)(elems + 4 * k);
        if (!part) continue;
        uintptr_t idp = *(uintptr_t *)(part + 0x10);
        if (!idp) continue;
        std::string pid = BpReadStdString(idp);
        for (int j = 0; j < it->nparts; j++)
            if (pid == it->parts[j].guid)
                amounts[j] = *(int *)(part + 0x14);
    }
    return 1;
}

/* v38.77 Fase 3 has-bit (familia da correcao v38.76): o serializador
 * so escreve amountFound (campo 1) com has-bit 0x1 em part+0x8, e o
 * lockState com o seu has-bit em msg+0x8 (ship 0x80, weapon 0x08,
 * device 0x10, os bits que BpReadItem le). Escrever valor sem ligar o
 * bit fazia a peca creditada num slot nunca recebido sumir ao
 * reabrir. BpSet* ligam o bit e devolvem o bit anterior em
 * old_hasbit (se pedido); BpRestore* repoem valor+bit exactos para
 * rollback (compra/docas/montagem/varredura). */
static int BpLockBit(const BpItem *it)
{
    return it->kind == 0 ? 0x80 : (it->kind == 1 ? 0x08 : 0x10);
}

static int BpSetLock(uintptr_t dm, const BpItem *it, int lock,
                     int *old_hasbit = nullptr)
{
    void *msg = BpFind(dm, it);
    if (!msg) return 0;
    uintptr_t m = (uintptr_t)msg;
    if (old_hasbit) *old_hasbit = (*(uint8_t *)(m + 8) & BpLockBit(it)) ? 1 : 0;
    *(int *)(m + BpLockOff(it)) = lock;
    *(uint8_t *)(m + 8) |= (uint8_t)BpLockBit(it);
    return 1;
}

static int BpRestoreLock(uintptr_t dm, const BpItem *it, int lock, int hasbit)
{
    void *msg = BpFind(dm, it);
    if (!msg) return 0;
    uintptr_t m = (uintptr_t)msg;
    *(int *)(m + BpLockOff(it)) = lock;
    if (hasbit) *(uint8_t *)(m + 8) |= (uint8_t)BpLockBit(it);
    else *(uint8_t *)(m + 8) &= (uint8_t)~BpLockBit(it);
    return 1;
}

/* Has-bit actual do lock: -1 ausente da colecao, 0 desligado, 1 ligado. */
static int BpLockHasBit(uintptr_t dm, const BpItem *it)
{
    void *msg = BpFind(dm, it);
    if (!msg) return -1;
    return (*(uint8_t *)((uintptr_t)msg + 8) & BpLockBit(it)) ? 1 : 0;
}

static uintptr_t BpFindPart(uintptr_t dm, const BpItem *it,
                            const char *part_guid)
{
    void *msg = BpFind(dm, it);
    if (!msg) return 0;
    uintptr_t m = (uintptr_t)msg;
    int cfg_off = it->kind == 0 ? 0x30 : 0x14;
    /* Sem has-bit de config nao ha config serializavel: nao escrever
     * numa config orfa que o save nao levaria. */
    int cfg_bit = it->kind == 0 ? 0x10 : 0x02;
    if (!(*(uint8_t *)(m + 8) & cfg_bit)) return 0;
    uintptr_t cfg = *(uintptr_t *)(m + cfg_off);
    if (!cfg) return 0;
    uintptr_t elems = *(uintptr_t *)(cfg + 0x2c);
    int n = *(int *)(cfg + 0x30);
    if (!elems || n < 0 || n > 64) return 0;
    for (int k = 0; k < n; k++) {
        uintptr_t part = *(uintptr_t *)(elems + 4 * k);
        if (!part) continue;
        uintptr_t idp = *(uintptr_t *)(part + 0x10);
        if (!idp) continue;
        if (BpReadStdString(idp) == part_guid) return part;
    }
    return 0;
}

static int BpSetPartAmount(uintptr_t dm, const BpItem *it,
                           const char *part_guid, int value,
                           int *old_hasbit = nullptr)
{
    uintptr_t part = BpFindPart(dm, it, part_guid);
    if (!part) return 0;
    if (old_hasbit) *old_hasbit = (*(uint8_t *)(part + 8) & 0x1) ? 1 : 0;
    *(int *)(part + 0x14) = value;
    if (value > 0) *(uint8_t *)(part + 8) |= 0x1;
    return 1;
}

static int BpRestorePartAmount(uintptr_t dm, const BpItem *it,
                               const char *part_guid, int value, int hasbit)
{
    uintptr_t part = BpFindPart(dm, it, part_guid);
    if (!part) return 0;
    *(int *)(part + 0x14) = value;
    if (hasbit) *(uint8_t *)(part + 8) |= 0x1;
    else *(uint8_t *)(part + 8) &= (uint8_t)~0x1;
    return 1;
}

/* Has-bit amountFound da peca: -1 slot ausente, 0 desligado, 1 ligado. */
static int BpPartHasBit(uintptr_t dm, const BpItem *it, const char *part_guid)
{
    uintptr_t part = BpFindPart(dm, it, part_guid);
    if (!part) return -1;
    return (*(uint8_t *)(part + 8) & 0x1) ? 1 : 0;
}

/* Shop-proven save pattern: setState 5, writeFile x4 (broker at
 * dm+0x100, fs first field, path strings at +0xa4/+0xb0/+0xbc/+0xc8),
 * setPlayer/setShips/setWeapons/setDevices, setState 4.
 * Returns 1 only if every writeFile reports success. */
static int BpSaveRefresh(uintptr_t dm)
{
    if (!dm || !g_write_file || !g_set_player || !g_set_state) return 0;
    uintptr_t broker = dm + 0x100;
    uintptr_t fs = *(uintptr_t *)broker;
    if (!fs) return 0;
    void *player = *(void **)(dm + 0x84);
    void *ships = *(void **)(dm + 0x88);
    void *weapons = *(void **)(dm + 0x8c);
    void *devices = *(void **)(dm + 0x90);
    using SetStateFn = void (*)(void *, int);
    using SetFn = void (*)(void *, void *);
    using WriteFileFn = uint32_t (*)(uintptr_t, const std::string *, uintptr_t);
    ((SetStateFn)g_set_state)((void *)dm, 5);
    int ok = 1;
    if (player)
        ok &= (int)(((WriteFileFn)g_write_file)(
                        fs, (const std::string *)(broker + 0xa4),
                        (uintptr_t)player) & 0xff);
    if (ships)
        ok &= (int)(((WriteFileFn)g_write_file)(
                        fs, (const std::string *)(broker + 0xb0),
                        (uintptr_t)ships) & 0xff);
    if (weapons)
        ok &= (int)(((WriteFileFn)g_write_file)(
                        fs, (const std::string *)(broker + 0xbc),
                        (uintptr_t)weapons) & 0xff);
    if (devices)
        ok &= (int)(((WriteFileFn)g_write_file)(
                        fs, (const std::string *)(broker + 0xc8),
                        (uintptr_t)devices) & 0xff);
    if (player) ((SetFn)g_set_player)((void *)dm, player);
    if (ships) ((SetFn)g_set_ships)((void *)dm, ships);
    if (weapons) ((SetFn)g_set_weapons)((void *)dm, weapons);
    if (devices) ((SetFn)g_set_devices)((void *)dm, devices);
    ((SetStateFn)g_set_state)((void *)dm, 4);
    return ok;
}

static int BpItemById(uint32_t id)
{
    for (int i = 0; i < kBpCount; i++)
        if (kBpItems[i].uid == id || kBpItems[i].bp_uid == id) return i;
    return -1;
}

/* v38.77 Fase 3 varredura lock 2<->3, SO nas 11 (tabela
 * kFase3Weapons no loader): lock 2 completo no needed novo promove
 * a 3 (botao CONSTRUCT aparece, proto 3 -> UI2); lock 3 incompleto
 * no needed novo demove a 2 (volta a drops/docas, que so aceitam
 * lock 2). Lock 6 e outros locks intocados; ausente intocado;
 * naves/dispositivos completos presos sao pre-existentes, fora de
 * ambito declarado. Idempotente: estado certo = 0 transicoes.
 * gravar=1: BpSaveRefresh uma vez se houve transicoes, falha repoe
 * todos os locks (valor+bit) e retorna -1 (retry proximo load).
 * gravar=0: so memoria, transicoes devolvidas em changes[] para a
 * transacao do chamador (pos-drop: broker grava a seguir; docas/
 * compra: save unico deles, rollback via BpRollbackFase3Locks). */
int BpSweepFase3Locks(uintptr_t dm, const char *context, int gravar,
                      int log_clean, Fase3LockChange *changes,
                      int max_changes)
{
    if (!dm || !g_find_weapon) {
        glog("fase3 varredura lock: recusada (%s, dm/findWeapon nao resolvido, fail-closed)", context);
        return -1;
    }
    Fase3LockChange local[11];
    int n = 0, present = 0, other_lock = 0;
    for (int i = 0; i < kFase3Count; i++) {
        const Fase3WeaponDef &def = kFase3Weapons[i];
        int idx = BpItemById(def.uid);
        if (idx < 0) {
            glog("fase3 varredura lock: %s uid %u fora de bp_items, ignorada (%s)", def.name, def.uid, context);
            continue;
        }
        const BpItem *it = &kBpItems[idx];
        int amounts[3] = {-1, -1, -1}, lock = -1;
        if (!BpReadItem(dm, it, amounts, &lock)) continue; /* ausente */
        present++;
        if (lock != 2 && lock != 3) { other_lock++; continue; }
        int complete = 1;
        for (int j = 0; j < 3; j++) {
            int v = amounts[j] < 0 ? 0 : amounts[j];
            if (v < def.needed_new[j]) complete = 0;
        }
        int want = complete ? 3 : 2;
        if (want == lock) continue;
        int old_hasbit = 0;
        if (!BpSetLock(dm, it, want, &old_hasbit)) continue;
        Fase3LockChange ch{def.uid, lock, want, old_hasbit};
        if (n < 11) local[n] = ch;
        if (changes && n < max_changes) changes[n] = ch;
        n++;
        glog("fase3 varredura lock: %s lock %d->%d (%s, pecas %d/%d %d/%d %d/%d bronze/prata/ouro, %s)",
             def.name, lock, want, context,
             amounts[0] < 0 ? 0 : amounts[0], def.needed_new[0],
             amounts[1] < 0 ? 0 : amounts[1], def.needed_new[1],
             amounts[2] < 0 ? 0 : amounts[2], def.needed_new[2],
             complete ? "completo, CONSTRUCT disponivel" : "incompleto no needed novo, volta a drops/docas");
    }
    if (n == 0) {
        if (log_clean)
            glog("fase3 varredura lock: limpa (%s, 11 armas, %d presente(s), %d outro-lock intocada(s), 0 transicoes, idempotente)",
                 context, present, other_lock);
        return 0;
    }
    if (gravar && !BpSaveRefresh(dm)) {
        for (int i = 0; i < n && i < 11; i++) {
            int idx = BpItemById(local[i].uid);
            if (idx >= 0) BpRestoreLock(dm, &kBpItems[idx], local[i].old_lock, local[i].old_hasbit);
        }
        glog("fase3 varredura lock: save FALHOU (%s, %d transicao(oes) reposta(s) valor+bit, retry proximo load)", context, n);
        return -1;
    }
    glog("fase3 varredura lock: %d transicao(oes) (%s, %s)", n, context,
         gravar ? "gravada(s)" : "em memoria, save do chamador/broker");
    return n;
}

void BpRollbackFase3Locks(uintptr_t dm, const Fase3LockChange *changes, int n)
{
    if (!dm || !changes) return;
    for (int i = 0; i < n; i++) {
        int idx = BpItemById(changes[i].uid);
        if (idx >= 0)
            BpRestoreLock(dm, &kBpItems[idx], changes[i].old_lock, changes[i].old_hasbit);
    }
}

/* Assemble: owned blueprint (lock 2/3) + all parts -> OWNED (lock 6),
 * instant (premium no wait). instant=0 charges completionPrice in
 * credits; instant=1 charges instantCompletionPrice in MT, as the
 * native button displays. Debit exactly once; save failure rolls
 * back lock and debit. */
static void BpDoConstruct(uintptr_t dm, uint32_t id, const char *what,
                          int instant)
{
    if (!dm || !g_installed) return;
    int idx = BpItemById(id);
    if (idx < 0) {
        glog("blueprint: %s unknown id %u — ignored", what, id);
        return;
    }
    const BpItem *it = &kBpItems[idx];
    /* v38.87: Betty II pronta na loja; plano dormente nunca monta
     * (migracao remove/compensa; inconsistente recusa sem debito). */
    if (it->uid == 1062813594u) {
        glog("blueprint: %s %s Betty II pronta na loja 150 MT — montagem de plano fechada, sem debito",
             what, it->name);
        return;
    }
    int amounts[3], lock = -1;
    if (!BpReadItem(dm, it, amounts, &lock)) {
        glog("blueprint: %s %s not in collection — no ensure, ignored",
             what, it->name);
        return;
    }
    if (lock == 6) {
        glog("blueprint: %s %s already owned (lock 6, grandfather, no charge)",
             what, it->name);
        return;
    }
    if (lock != 2 && lock != 3) {
        glog("blueprint: %s %s lock %d not blueprint-owned — refused",
             what, it->name, lock);
        return;
    }
    int have = 0, need = 0;
    for (int j = 0; j < it->nparts; j++) {
        int v = amounts[j] < 0 ? 0 : amounts[j];
        if (v > it->parts[j].needed) v = it->parts[j].needed;
        have += v;
        need += it->parts[j].needed;
    }
    if (have < need) {
        glog("blueprint: %s %s incomplete %d/%d — not assembled, no charge",
             what, it->name, have, need);
        return;
    }
    void *player = *(void **)(dm + 0x84);
    if (!player) return;
    uintptr_t p = (uintptr_t)player;
    int64_t cost = instant ? it->instant_price : it->completion_price;
    if (cost < 0) cost = 0;
    uintptr_t bal_off = instant ? 0x98 : 0x50;
    uint32_t has_bit = instant ? 0x100000u : 0x200u;
    int64_t bal = *(int64_t *)(p + bal_off);
    if (bal < cost) {
        glog("blueprint: %s %s need %lld %s, have %lld — refused, no charge",
             what, it->name, (long long)cost,
             instant ? "MT" : "credits", (long long)bal);
        return;
    }
    *(int64_t *)(p + bal_off) = bal - cost;
    *(uint32_t *)(p + 8) |= has_bit;
    int old_lock_hasbit = 0;
    if (!BpSetLock(dm, it, 6, &old_lock_hasbit) || !BpSaveRefresh(dm)) {
        BpRestoreLock(dm, it, lock, old_lock_hasbit);
        *(int64_t *)(p + bal_off) = bal;
        BpSaveRefresh(dm);
        glog("blueprint: %s %s save failed — rolled back, no charge",
             what, it->name);
        return;
    }
    glog("blueprint: %s %s MONTADO (lock 6, instant, -%lld %s, balance %lld)",
         what, it->name, (long long)cost,
         instant ? "MT" : "credits", (long long)(bal - cost));
}

static void BpConstructShip(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "constructShip", 0); }
static void BpConstructWeapon(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "constructWeapon", 0); }
static void BpConstructDevice(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "constructDevice", 0); }
static void BpStartShip(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "startShipConstruction", 0); }
static void BpStartWeapon(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "startWeaponConstruction", 0); }
static void BpStartDevice(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "startDeviceConstruction", 0); }
static void BpFinishShip(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "finishShipConstruction", 0); }
static void BpFinishWeapon(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "finishWeaponConstruction", 0); }
static void BpFinishDevice(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "finishDeviceConstruction", 0); }
static void BpInstantShip(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "instantShipConstruction", 1); }
static void BpInstantWeapon(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "instantWeaponConstruction", 1); }
static void BpInstantDevice(uintptr_t dm, uint32_t id)
{ BpDoConstruct(dm, id, "instantDeviceConstruction", 1); }

/* speedUp: no-op, no charge (assembly is already instant, premium). */
static void BpSpeedUpShip(uintptr_t dm, uint32_t id)
{ (void)dm; glog("blueprint: speedUpShipConstruction %u ignored (instant, no charge)", id); }
static void BpSpeedUpWeapon(uintptr_t dm, uint32_t id)
{ (void)dm; glog("blueprint: speedUpWeaponConstruction %u ignored (instant, no charge)", id); }
static void BpSpeedUpDevice(uintptr_t dm, uint32_t id)
{ (void)dm; glog("blueprint: speedUpDeviceConstruction %u ignored (instant, no charge)", id); }

/* Buy a missing part with MT at its static data.pdb price; qty
 * clamped to missing; failure restores balance. Only for blueprints
 * already owned (present, lock 2/3) — no ensure. */
static void BpPurchasePart(uintptr_t dm, uint32_t id, int32_t qty)
{
    if (!dm || !g_installed) return;
    int idx = -1, pj = -1;
    for (int i = 0; i < kBpCount && idx < 0; i++)
        for (int j = 0; j < kBpItems[i].nparts; j++)
            if (kBpItems[i].parts[j].uid == id) { idx = i; pj = j; break; }
    if (idx < 0) {
        glog("blueprint: purchase part %u unknown — ignored", id);
        return;
    }
    const BpItem *it = &kBpItems[idx];
    /* v38.87: pecas Betty nao se compram (pronta na loja 150 MT). */
    if (it->uid == 1062813594u) {
        glog("blueprint: purchase %s part Betty II pronta na loja — fechado, sem debito",
             it->name);
        return;
    }
    const BpPart *part = &it->parts[pj];
    int amounts[3], lock = -1;
    if (!BpReadItem(dm, it, amounts, &lock) || (lock != 2 && lock != 3)) {
        glog("blueprint: purchase %s part not owned blueprint (lock %d) — refused",
             it->name, lock);
        return;
    }
    if (part->mt_price < 0) {
        glog("blueprint: purchase %s part %s not buyable (price -1)",
             it->name, part->guid);
        return;
    }
    int cur = amounts[pj] < 0 ? 0 : amounts[pj];
    int missing = part->needed - cur;
    if (missing <= 0) {
        glog("blueprint: purchase %s part %s already complete",
             it->name, part->guid);
        return;
    }
    if (qty < 1) qty = 1;
    if (qty > missing) qty = missing;
    int64_t cost = (int64_t)part->mt_price * qty;
    void *player = *(void **)(dm + 0x84);
    if (!player) return;
    uintptr_t p = (uintptr_t)player;
    int64_t mt = *(int64_t *)(p + 0x98);
    if (mt < cost) {
        glog("blueprint: purchase %s part %s: need %lld MT, have %lld — refused",
             it->name, part->guid, (long long)cost, (long long)mt);
        return;
    }
    *(int64_t *)(p + 0x98) = mt - cost;
    *(uint32_t *)(p + 8) |= 0x100000u;
    int old_part_hasbit = 0;
    Fase3LockChange lock_changes[11];
    int n_lock_changes = 0;
    if (!BpSetPartAmount(dm, it, part->guid, cur + qty, &old_part_hasbit)) {
        *(int64_t *)(p + 0x98) = mt;
        glog("blueprint: purchase %s part %s slot nao gravavel (config ausente), MT restored, sem save",
             it->name, part->guid);
        return;
    }
    /* v38.77: varredura lock das 11 dentro da mesma transacao
     * (compra desligada nas 11 pelos dados, defesa em profundidade;
     * completar a ultima peca promove lock 2->3 no mesmo save). */
    n_lock_changes = BpSweepFase3Locks(dm, "compra-peca", 0, 0, lock_changes, 11);
    if (n_lock_changes < 0) n_lock_changes = 0;
    if (!BpSaveRefresh(dm)) {
        BpRollbackFase3Locks(dm, lock_changes, n_lock_changes);
        BpRestorePartAmount(dm, it, part->guid, cur, old_part_hasbit);
        *(int64_t *)(p + 0x98) = mt;
        BpSaveRefresh(dm);
        glog("blueprint: purchase %s part %s save failed — amount+hasbit+lock+MT restored",
             it->name, part->guid);
        return;
    }
    glog("blueprint: purchase %s part %s: +%d for %lld MT (balance %lld)",
         it->name, part->guid, qty, (long long)cost,
         (long long)(mt - cost));
}

/* All 16 stubs: 0 mod 4, identical prologue (verified in pristine
 * lib). Preflight every target before patching any (all-or-nothing
 * at this layer; hook accounting names failures). */
static const uint16_t kBpHead[4] = {0xB5B0, 0xAF02, 0xB08E, 0x4604};

struct BpHook {
    const char *sym;
    uint32_t off;
    void *fn;
    const char *what;
};

static const BpHook kBpHooks[] = {
    {"_ZN16LocalDataManager13constructShipEj", 0xf93e5c,
     (void *)&BpConstructShip, "blueprint::constructShip"},
    {"_ZN16LocalDataManager15constructWeaponEj", 0xf93f78,
     (void *)&BpConstructWeapon, "blueprint::constructWeapon"},
    {"_ZN16LocalDataManager15constructDeviceEj", 0xf94094,
     (void *)&BpConstructDevice, "blueprint::constructDevice"},
    {"_ZN16LocalDataManager21startShipConstructionEj", 0xf941b0,
     (void *)&BpStartShip, "blueprint::startShipConstruction"},
    {"_ZN16LocalDataManager23startWeaponConstructionEj", 0xf942cc,
     (void *)&BpStartWeapon, "blueprint::startWeaponConstruction"},
    {"_ZN16LocalDataManager23startDeviceConstructionEj", 0xf943e8,
     (void *)&BpStartDevice, "blueprint::startDeviceConstruction"},
    {"_ZN16LocalDataManager22finishShipConstructionEj", 0xf94504,
     (void *)&BpFinishShip, "blueprint::finishShipConstruction"},
    {"_ZN16LocalDataManager24finishWeaponConstructionEj", 0xf94620,
     (void *)&BpFinishWeapon, "blueprint::finishWeaponConstruction"},
    {"_ZN16LocalDataManager24finishDeviceConstructionEj", 0xf9473c,
     (void *)&BpFinishDevice, "blueprint::finishDeviceConstruction"},
    {"_ZN16LocalDataManager23speedUpShipConstructionEj", 0xf94858,
     (void *)&BpSpeedUpShip, "blueprint::speedUpShipConstruction"},
    {"_ZN16LocalDataManager23instantShipConstructionEj", 0xf94974,
     (void *)&BpInstantShip, "blueprint::instantShipConstruction"},
    {"_ZN16LocalDataManager25instantWeaponConstructionEj", 0xf94a90,
     (void *)&BpInstantWeapon, "blueprint::instantWeaponConstruction"},
    {"_ZN16LocalDataManager25instantDeviceConstructionEj", 0xf94bac,
     (void *)&BpInstantDevice, "blueprint::instantDeviceConstruction"},
    {"_ZN16LocalDataManager25speedUpWeaponConstructionEj", 0xf94cc8,
     (void *)&BpSpeedUpWeapon, "blueprint::speedUpWeaponConstruction"},
    {"_ZN16LocalDataManager25speedUpDeviceConstructionEj", 0xf94de4,
     (void *)&BpSpeedUpDevice, "blueprint::speedUpDeviceConstruction"},
    {"_ZN16LocalDataManager21purchaseBlueprintPartEji", 0xf95d14,
     (void *)&BpPurchasePart, "blueprint::purchaseBlueprintPart"},
};

int InstallBlueprintConstruction(void)
{
    g_find_ship = resolve_sym2("_ZN7network5model8findShipERNS0_10CollectionEj");
    if (!g_find_ship) g_find_ship = gofm(0x1714565);
    g_find_weapon = resolve_sym2("_ZN7network5model10findWeaponERNS0_10CollectionEj");
    if (!g_find_weapon) g_find_weapon = gofm(0x17146e9);
    g_find_device = resolve_sym2("_ZN7network5model10findDeviceERNS0_10CollectionEj");
    if (!g_find_device) g_find_device = gofm(0x171486d);
    g_set_ships = resolve_sym2("_ZN17PlayerDataManager8setShipsERKN7network5model10CollectionE");
    if (!g_set_ships) g_set_ships = gofm(0xf9c649);
    g_set_weapons = resolve_sym2("_ZN17PlayerDataManager10setWeaponsERKN7network5model10CollectionE");
    if (!g_set_weapons) g_set_weapons = gofm(0xf9c80b);
    g_set_devices = resolve_sym2("_ZN17PlayerDataManager10setDevicesERKN7network5model10CollectionE");
    if (!g_set_devices) g_set_devices = gofm(0xf9c97f);
    g_set_player = resolve_sym2("_ZN16LocalDataManager9setPlayerERKN7network5model6PlayerE");
    if (!g_set_player) g_set_player = gofm(0xf967a7);
    g_set_state = resolve_sym2("_ZN17PlayerDataManager8setStateEN22PlayerDataManagerState4EnumE");
    if (!g_set_state) g_set_state = gofm(0xf9bbe9);
    g_write_file = resolve_sym2("_ZN11progression9writeFileERN2ae8resource14RootFileSystemERKNSt6__ndk112basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEERKN8protobuf7MessageE");
    if (!g_write_file) g_write_file = gofm(0x13b246d);
    uintptr_t need[9] = {g_find_ship, g_find_weapon, g_find_device,
        g_set_ships, g_set_weapons, g_set_devices, g_set_player,
        g_set_state, g_write_file};
    for (int i = 0; i < 9; i++)
        if (!need[i]) {
            glog("blueprint: unresolved game function #%d — install aborted", i);
            return 0;
        }
    if (kBpCount != 359) {
        glog("blueprint: table has %d entries, want 359 — install aborted",
             kBpCount);
        return 0;
    }
    for (int i = 0; i < kBpCount; i++) {
        const BpItem *it = &kBpItems[i];
        if (BpCrc32(it->guid) != it->uid ||
            BpCrc32(it->bp_guid) != it->bp_uid) {
            glog("blueprint: CRC mismatch on %s — install aborted", it->name);
            return 0;
        }
        for (int j = 0; j < it->nparts; j++)
            if (BpCrc32(it->parts[j].guid) != it->parts[j].uid) {
                glog("blueprint: CRC mismatch on %s part %d — install aborted",
                     it->name, j);
                return 0;
            }
    }
    /* Preflight: every stub original or already ours. */
    uintptr_t bp_t0 = resolve_sym2("_ZN16LocalDataManager13constructShipEj");
    if (!bp_t0) bp_t0 = gofm(0xf93e5c + 1);
    bp_t0 = bp_t0 & ~1u;
    if ((bp_t0 & 3u) != 0 || check_hook(bp_t0, kBpHead, 4, (uintptr_t)&BpConstructShip) == 0) {
        glog("blueprint: constructShip prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t1 = resolve_sym2("_ZN16LocalDataManager15constructWeaponEj");
    if (!bp_t1) bp_t1 = gofm(0xf93f78 + 1);
    bp_t1 = bp_t1 & ~1u;
    if ((bp_t1 & 3u) != 0 || check_hook(bp_t1, kBpHead, 4, (uintptr_t)&BpConstructWeapon) == 0) {
        glog("blueprint: constructWeapon prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t2 = resolve_sym2("_ZN16LocalDataManager15constructDeviceEj");
    if (!bp_t2) bp_t2 = gofm(0xf94094 + 1);
    bp_t2 = bp_t2 & ~1u;
    if ((bp_t2 & 3u) != 0 || check_hook(bp_t2, kBpHead, 4, (uintptr_t)&BpConstructDevice) == 0) {
        glog("blueprint: constructDevice prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t3 = resolve_sym2("_ZN16LocalDataManager21startShipConstructionEj");
    if (!bp_t3) bp_t3 = gofm(0xf941b0 + 1);
    bp_t3 = bp_t3 & ~1u;
    if ((bp_t3 & 3u) != 0 || check_hook(bp_t3, kBpHead, 4, (uintptr_t)&BpStartShip) == 0) {
        glog("blueprint: startShipConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t4 = resolve_sym2("_ZN16LocalDataManager23startWeaponConstructionEj");
    if (!bp_t4) bp_t4 = gofm(0xf942cc + 1);
    bp_t4 = bp_t4 & ~1u;
    if ((bp_t4 & 3u) != 0 || check_hook(bp_t4, kBpHead, 4, (uintptr_t)&BpStartWeapon) == 0) {
        glog("blueprint: startWeaponConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t5 = resolve_sym2("_ZN16LocalDataManager23startDeviceConstructionEj");
    if (!bp_t5) bp_t5 = gofm(0xf943e8 + 1);
    bp_t5 = bp_t5 & ~1u;
    if ((bp_t5 & 3u) != 0 || check_hook(bp_t5, kBpHead, 4, (uintptr_t)&BpStartDevice) == 0) {
        glog("blueprint: startDeviceConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t6 = resolve_sym2("_ZN16LocalDataManager22finishShipConstructionEj");
    if (!bp_t6) bp_t6 = gofm(0xf94504 + 1);
    bp_t6 = bp_t6 & ~1u;
    if ((bp_t6 & 3u) != 0 || check_hook(bp_t6, kBpHead, 4, (uintptr_t)&BpFinishShip) == 0) {
        glog("blueprint: finishShipConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t7 = resolve_sym2("_ZN16LocalDataManager24finishWeaponConstructionEj");
    if (!bp_t7) bp_t7 = gofm(0xf94620 + 1);
    bp_t7 = bp_t7 & ~1u;
    if ((bp_t7 & 3u) != 0 || check_hook(bp_t7, kBpHead, 4, (uintptr_t)&BpFinishWeapon) == 0) {
        glog("blueprint: finishWeaponConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t8 = resolve_sym2("_ZN16LocalDataManager24finishDeviceConstructionEj");
    if (!bp_t8) bp_t8 = gofm(0xf9473c + 1);
    bp_t8 = bp_t8 & ~1u;
    if ((bp_t8 & 3u) != 0 || check_hook(bp_t8, kBpHead, 4, (uintptr_t)&BpFinishDevice) == 0) {
        glog("blueprint: finishDeviceConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t9 = resolve_sym2("_ZN16LocalDataManager23speedUpShipConstructionEj");
    if (!bp_t9) bp_t9 = gofm(0xf94858 + 1);
    bp_t9 = bp_t9 & ~1u;
    if ((bp_t9 & 3u) != 0 || check_hook(bp_t9, kBpHead, 4, (uintptr_t)&BpSpeedUpShip) == 0) {
        glog("blueprint: speedUpShipConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t10 = resolve_sym2("_ZN16LocalDataManager23instantShipConstructionEj");
    if (!bp_t10) bp_t10 = gofm(0xf94974 + 1);
    bp_t10 = bp_t10 & ~1u;
    if ((bp_t10 & 3u) != 0 || check_hook(bp_t10, kBpHead, 4, (uintptr_t)&BpInstantShip) == 0) {
        glog("blueprint: instantShipConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t11 = resolve_sym2("_ZN16LocalDataManager25instantWeaponConstructionEj");
    if (!bp_t11) bp_t11 = gofm(0xf94a90 + 1);
    bp_t11 = bp_t11 & ~1u;
    if ((bp_t11 & 3u) != 0 || check_hook(bp_t11, kBpHead, 4, (uintptr_t)&BpInstantWeapon) == 0) {
        glog("blueprint: instantWeaponConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t12 = resolve_sym2("_ZN16LocalDataManager25instantDeviceConstructionEj");
    if (!bp_t12) bp_t12 = gofm(0xf94bac + 1);
    bp_t12 = bp_t12 & ~1u;
    if ((bp_t12 & 3u) != 0 || check_hook(bp_t12, kBpHead, 4, (uintptr_t)&BpInstantDevice) == 0) {
        glog("blueprint: instantDeviceConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t13 = resolve_sym2("_ZN16LocalDataManager25speedUpWeaponConstructionEj");
    if (!bp_t13) bp_t13 = gofm(0xf94cc8 + 1);
    bp_t13 = bp_t13 & ~1u;
    if ((bp_t13 & 3u) != 0 || check_hook(bp_t13, kBpHead, 4, (uintptr_t)&BpSpeedUpWeapon) == 0) {
        glog("blueprint: speedUpWeaponConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t14 = resolve_sym2("_ZN16LocalDataManager25speedUpDeviceConstructionEj");
    if (!bp_t14) bp_t14 = gofm(0xf94de4 + 1);
    bp_t14 = bp_t14 & ~1u;
    if ((bp_t14 & 3u) != 0 || check_hook(bp_t14, kBpHead, 4, (uintptr_t)&BpSpeedUpDevice) == 0) {
        glog("blueprint: speedUpDeviceConstruction prologue mismatch — install aborted");
        return 0;
    }
    uintptr_t bp_t15 = resolve_sym2("_ZN16LocalDataManager21purchaseBlueprintPartEji");
    if (!bp_t15) bp_t15 = gofm(0xf95d14 + 1);
    bp_t15 = bp_t15 & ~1u;
    if ((bp_t15 & 3u) != 0 || check_hook(bp_t15, kBpHead, 4, (uintptr_t)&BpPurchasePart) == 0) {
        glog("blueprint: purchaseBlueprintPart prologue mismatch — install aborted");
        return 0;
    }
    g_installed = 1;
    int n = 0;
    n += install_hook_stub(bp_t0, (uintptr_t)&BpConstructShip, "constructShip");
    n += install_hook_stub(bp_t1, (uintptr_t)&BpConstructWeapon, "constructWeapon");
    n += install_hook_stub(bp_t2, (uintptr_t)&BpConstructDevice, "constructDevice");
    n += install_hook_stub(bp_t3, (uintptr_t)&BpStartShip, "startShipConstruction");
    n += install_hook_stub(bp_t4, (uintptr_t)&BpStartWeapon, "startWeaponConstruction");
    n += install_hook_stub(bp_t5, (uintptr_t)&BpStartDevice, "startDeviceConstruction");
    n += install_hook_stub(bp_t6, (uintptr_t)&BpFinishShip, "finishShipConstruction");
    n += install_hook_stub(bp_t7, (uintptr_t)&BpFinishWeapon, "finishWeaponConstruction");
    n += install_hook_stub(bp_t8, (uintptr_t)&BpFinishDevice, "finishDeviceConstruction");
    n += install_hook_stub(bp_t9, (uintptr_t)&BpSpeedUpShip, "speedUpShipConstruction");
    n += install_hook_stub(bp_t10, (uintptr_t)&BpInstantShip, "instantShipConstruction");
    n += install_hook_stub(bp_t11, (uintptr_t)&BpInstantWeapon, "instantWeaponConstruction");
    n += install_hook_stub(bp_t12, (uintptr_t)&BpInstantDevice, "instantDeviceConstruction");
    n += install_hook_stub(bp_t13, (uintptr_t)&BpSpeedUpWeapon, "speedUpWeaponConstruction");
    n += install_hook_stub(bp_t14, (uintptr_t)&BpSpeedUpDevice, "speedUpDeviceConstruction");
    n += install_hook_stub(bp_t15, (uintptr_t)&BpPurchasePart, "purchaseBlueprintPart");
    glog("blueprint: v38.5 construction installed (%d/16) — owned blueprints only, "
         "assembly completionPrice credits / instant MT, premium no wait, "
         "no ensure-all/gacha/shop; v38.77 Fase 3 has-bit amount/lock + "
         "varredura lock 2<->3 so nas 11, sem hook novo", n);
    return n;
}

}  // namespace block_bp

using block_bp::InstallBlueprintConstruction;
