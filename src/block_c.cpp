/* block_c.cpp — Block C: tutorial/hangar traces, lore images, mission
 * difficulty, flight tweaks, hangar return, background idle, UI
 * unchanged, flash patches, frame stats, lens flare, map pacing,
 * touch trace, dynmesh trace.
 *
 * Faithful port of the Kirito bridge source (bridge-source-116/src/),
 * adapted to the native 32-bit loader (see PORTING.md). Nothing from
 * the old v4 / Wave 38 lines is used here.
 *
 * Bridge sources:
 *   InstallTutorialTrace    <- tutorial_trace.cpp
 *   InstallHangarTrace      <- hangar_trace.cpp
 *   InstallLoreImages       <- lore_images.cpp
 *   InstallMissionDifficulty<- mission_difficulty.cpp
 *   InstallFlightTweaks     <- flight_tweaks.cpp
 *   InstallHangarReturn     <- hangar_return.cpp
 *   InstallBackgroundIdle   <- background_idle.cpp
 *   InstallUiUnchanged      <- ui_unchanged.cpp
 *   InstallFlashPatches     <- flash_patches.cpp
 *   InstallFrameStats       <- frame_stats.cpp
 *   InstallLensFlareTrace   <- lensflare_trace.cpp
 *   InstallMapPacing        <- map_pacing.cpp
 *   InstallTouchTrace       <- touch_trace.cpp
 *   InstallDynMeshTrace     <- dynmesh_trace.cpp
 *
 * Verification against the pristine game .so
 * (work/apk116/lib/arm64-v8a/libgofm_arm32.so, 2026-12-10): EVERY
 * Expect() halfword/word in this file was checked against the file
 * and matches (all 55 symbols resolve; all hook targets are 0 mod 4).
 * Every copied prologue is push/add/sub/mov/vpush or a load with a
 * base register — position independent, no PC-relative load/adr, no
 * branch — EXCEPT the vsync JNI function (see below).
 *
 * Native adaptations (behaviour preserved, mechanism changed):
 * - Probes/wraps use the loader framework (make_prehook_trampoline /
 *   make_trampoline / install_hook_stub). Where the bridge read a
 *   register the probe does not receive as an argument (r5/r6 in
 *   mission_difficulty, r10 in background_idle, the caller lr, the
 *   5th stack argument of HandleTouchInput), a small naked asm thunk
 *   reads that register/stack slot and tail-calls a normal C function.
 * - MapState (setUIState): instead of rewriting the saved r1 on the
 *   stub stack, the skip trampoline calls the original with state 0
 *   and skips the original call — same observable effect.
 * - setInactive failure detection: the bridge was fed by its
 *   __android_log_write thunk (thunks_libc.cpp). Natively the game
 *   imports __android_log_print, so this file hooks that import in
 *   the game's GOT (slot 0x2a14b14) and feeds the same check; the
 *   "asked by" address is resolved to the nearest dynamic export
 *   (bridge's DescribeGuestAddress, same output shape).
 * - Flash patches: the bridge ran FlashPatches::Scan from its
 *   `inflate` thunk (thunks_libc.cpp, discarded). Natively the game's
 *   imported `inflate` is redirected in its GOT (R_ARM_JUMP_SLOT
 *   0x2a054dc) to a wrapper that calls the real inflate from libz.so
 *   and runs the same Scan on each output, with the same per-stream
 *   contiguous-output tracking (inflateReset/inflateEnd are hooked
 *   the same way to keep the per-stream state exact). NOTE: if the
 *   .gfx path turns out to use the statically linked mz_inflate
 *   instead of the imported inflate, no "flash patch:" line will ever
 *   appear — check that on the phone test.
 * - Frame stats: the frame clock (getCurrentTime replacement) is a
 *   normal full-replacement hook. Vsync counting hooks the game's JNI
 *   nativeNotifyVSyncHappened — its prologue IS PC-relative
 *   (ldr r0,[pc,#0x38] at +4), so it cannot use the verbatim
 *   trampoline: a hand-built trampoline replays the prologue with the
 *   PC-relative load replaced by an absolute load of the same literal
 *   slot (the only fixup in this file; see BuildVSyncTrampoline).
 *   Swap counting hooks the game's imported eglSwapBuffers in its GOT
 *   (0x2a18ac4). The "frames:" report is also driven from the step
 *   probe, so the lines appear even if the swap hook fails.
 * - Lens flare: the GOT entry for rayHit (gofm(0x29e3cc4)) is verified
 *   at runtime to hold rayHit's address before it is rewritten, as
 *   the bridge does (the file itself holds 0 there: R_ARM_GLOB_DAT is
 *   resolved at load time).
 *
 * Gaps (faithful port, data/behaviour missing upstream):
 * - Lore images: the code is ported, but the .jpg files are NOT in
 *   the bridge zip (REPORT §0/§8). The game will look for
 *   /loreimages/Lore_<entry>.jpg in the mounted archives; without the
 *   files the lore entries show text only. The pictures have to be
 *   obtained and packed (mods loreimages jpg files into assets/mods.jet)
 *   — pending Joelmir.
 * - InstallMapPacing / InstallDynMeshTrace: their flags are off in
 *   the bridge (kMapSteady30Fps=false, kDynMeshTrace=false), so both
 *   return immediately, as the bridge does; the install code is kept
 *   behind the flags so flipping one works.
 * - InstallFlightTweaks steering brake: kSteeringBrakeFactor is 1.0,
 *   so that probe is not installed, as the bridge does.
 * - kForce30Fps is false: the 30 fps force is not installed.
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <sys/time.h>

namespace bc {

/* Bridge flags (bridge_features.h), kept exactly. */
constexpr bool kTutorialTrace = true;
constexpr bool kMapBackFallback = true;
constexpr bool kBrakeCamera = false;
constexpr float kBrakeCameraDistance = 1.0f;
constexpr bool kSwitchTurnResponse = true;
constexpr float kSteeringBrakeFactor = 1.0f;
constexpr float kTouchSteeringExponent = 1.0f;
constexpr bool kShipRingPictureFix = true;
constexpr bool kShipCustomizeButton = false;
constexpr bool kShipInfoAfterMission = false;
constexpr bool kBackgroundIdle = true;
constexpr int kBackgroundIdleMs = 10;
constexpr bool kSkipUnchangedUiMatrix = true;
constexpr bool kScrollListDragFix = true;
constexpr bool kLocalLoreImages = true;
constexpr bool kMapSteady30Fps = false;
constexpr bool kSteadyFrameTime = true;
constexpr bool kForce30Fps = false;
constexpr bool kLensFlareTrace = false;
constexpr bool kLensFlareSteady = true;
constexpr bool kTouchTrace = false;
constexpr bool kDynMeshTrace = false;
constexpr int kScriptDifficulty = -1;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

inline bool Expect(uintptr_t a, const uint16_t *code, int n)
{
    for (int i = 0; i < n; i++)
        if (*(volatile uint16_t *)(a + 2 * i) != code[i]) return false;
    return true;
}

/* Wrap a Thumb function: verify the 8-byte prologue, build a
 * trampoline that replays it, install the 8-byte hook. Returns the
 * trampoline (Thumb) or 0. Logs nothing; the caller logs the
 * bridge's failure line. */
inline uintptr_t WrapThumb(uintptr_t fn, const uint16_t *prologue,
                           uintptr_t hook)
{
    if (!fn || (fn & 3u)) return 0;
    if (check_hook(fn, prologue, 4, hook) != 1) return 0;
    uintptr_t tramp = make_trampoline(fn, 8);
    if (!tramp) return 0;
    if (!install_hook_stub(fn, hook, "wrap")) return 0;
    return tramp;
}

/* Entry probe: verify the prologue (n halfwords), build a pre-hook
 * trampoline that runs thunk first (original args) then replays
 * copied_len bytes and continues at fn+copied_len, install the
 * 8-byte hook. Returns false on any failure (logs nothing). */
inline bool ProbeThumb(uintptr_t fn, const uint16_t *prologue, int n,
                       int copied_len, uintptr_t thunk)
{
    if (!fn || (fn & 3u)) return false;
    if (check_hook(fn, prologue, n, 0) != 1) return false;
    uintptr_t stub = make_prehook_trampoline(fn, copied_len, thunk);
    if (!stub) return false;
    return install_hook_stub(fn, stub, "probe") != 0;
}

/* Idempotent halfword patch (bridge's Patch/PatchCode): true if the
 * bytes are already the target or were just written. */
inline bool Patch(uintptr_t a, const uint16_t *from, const uint16_t *to,
                  int n)
{
    bool is_from = true, is_to = true;
    for (int i = 0; i < n; i++) {
        uint16_t cur = *(volatile uint16_t *)(a + 2 * i);
        if (cur != from[i]) is_from = false;
        if (cur != to[i]) is_to = false;
    }
    if (is_to) return true;
    if (!is_from) return false;
    patch_write(a, to, 2 * n);
    return true;
}

/* Thumb BL to target_even (bridge's WriteBl). */
inline bool WriteBl(uintptr_t at, uintptr_t target_even)
{
    const int32_t off = static_cast<int32_t>(target_even - (at + 4));
    if (off < -(1 << 24) || off >= (1 << 24) || (off & 1)) return false;
    const uint32_t s = (static_cast<uint32_t>(off) >> 24) & 1;
    const uint32_t i1 = (static_cast<uint32_t>(off) >> 23) & 1,
                   i2 = (static_cast<uint32_t>(off) >> 22) & 1;
    const uint32_t j1 = (~(i1 ^ s)) & 1, j2 = (~(i2 ^ s)) & 1;
    uint16_t hw[2];
    hw[0] = static_cast<uint16_t>(0xF000 | (s << 10) |
                                  ((static_cast<uint32_t>(off) >> 12) & 0x3ff));
    hw[1] = static_cast<uint16_t>(0xD000 | (j1 << 13) | (j2 << 11) |
                                  ((static_cast<uint32_t>(off) >> 1) & 0x7ff));
    patch_write(at, hw, 4);
    return true;
}

/* libc++ string, read straight from the game's representation
 * (bridge's ReadString). */
inline std::string ReadString(uintptr_t s)
{
    if (!s) return {};
    const uint8_t b = *(volatile uint8_t *)s;
    if (!(b & 1)) return std::string((const char *)s + 1, b >> 1);
    return std::string(*(const char *const *)(s + 8),
                       *(volatile uint32_t *)(s + 4));
}

/* Redirect one imported function of the game lib by overwriting its
 * GOT slot (R_ARM_JUMP_SLOT). got_vaddr is the slot's address relative
 * to the lib base. */
inline void HookGotImport(uint32_t got_vaddr, uintptr_t hook_fn,
                          const char *what)
{
    uintptr_t slot = gofm(got_vaddr);
    uint32_t cur = *(volatile uint32_t *)slot;
    glog("%s: GOT em 0x%08lx (actual 0x%08x) -> 0x%08lx", what,
         (unsigned long)slot, cur, (unsigned long)hook_fn);
    patch_write(slot, &hook_fn, 4);
}

/* Executable scratch for hand-built stubs (mission difficulty,
 * vsync trampoline): alloc + RW, caller seals with SealExec. */
inline uint8_t *AllocWritable(size_t size)
{
    uint8_t *t = (uint8_t *)alloc_exec(size);
    if (!t) return nullptr;
    mprotect(t, size, PROT_READ | PROT_WRITE);
    return t;
}

inline void SealExec(uint8_t *t, size_t size)
{
    __builtin___clear_cache((char *)t, (char *)(t + size));
    mprotect(t, size, PROT_READ | PROT_EXEC);
}

/* Nearest dynamic export at or below an address (bridge's
 * DescribeGuestAddress, same output shape, lib name libgofx). */
struct SymEnt {
    uint32_t value;
    std::string name;
};

inline const std::vector<SymEnt> &SymTable()
{
    static std::vector<SymEnt> table;
    static bool loaded = false;
    if (loaded) return table;
    loaded = true;
    int fd = open(g_gofm_path, O_RDONLY);
    if (fd < 0) return table;
    Elf32_Ehdr eh;
    if (read(fd, &eh, sizeof(eh)) != (ssize_t)sizeof(eh)) {
        close(fd);
        return table;
    }
    Elf32_Phdr *ph = (Elf32_Phdr *)malloc(eh.e_phentsize * eh.e_phnum);
    if (!ph) {
        close(fd);
        return table;
    }
    lseek(fd, eh.e_phoff, SEEK_SET);
    if (read(fd, ph, eh.e_phentsize * eh.e_phnum) !=
        (ssize_t)(eh.e_phentsize * eh.e_phnum)) {
        free(ph);
        close(fd);
        return table;
    }
    Elf32_Addr symtab = 0, strtab = 0;
    uint32_t nsyms = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        if (ph[i].p_type != PT_DYNAMIC) continue;
        Elf32_Dyn *dyn = (Elf32_Dyn *)malloc(ph[i].p_filesz);
        if (!dyn) break;
        lseek(fd, ph[i].p_offset, SEEK_SET);
        read(fd, dyn, ph[i].p_filesz);
        Elf32_Addr hashtab = 0;
        for (Elf32_Dyn *d = dyn; d->d_tag != DT_NULL; d++) {
            if (d->d_tag == DT_SYMTAB) symtab = d->d_un.d_ptr;
            if (d->d_tag == DT_STRTAB) strtab = d->d_un.d_ptr;
            if (d->d_tag == DT_HASH) hashtab = d->d_un.d_ptr;
        }
        free(dyn);
        if (hashtab) {
            off_t off = 0;
            for (int j = 0; j < eh.e_phnum; j++)
                if (ph[j].p_type == PT_LOAD && hashtab >= ph[j].p_vaddr &&
                    hashtab < ph[j].p_vaddr + ph[j].p_filesz)
                    off = ph[j].p_offset + (hashtab - ph[j].p_vaddr);
            uint32_t hdr[2];
            lseek(fd, off, SEEK_SET);
            read(fd, hdr, sizeof(hdr));
            nsyms = hdr[1];
        }
        break;
    }
    if (symtab && strtab && nsyms) {
        off_t sym_off = 0, str_off = 0;
        uint32_t str_sz = 0;
        for (int j = 0; j < eh.e_phnum; j++) {
            if (ph[j].p_type != PT_LOAD) continue;
            if (symtab >= ph[j].p_vaddr &&
                symtab < ph[j].p_vaddr + ph[j].p_filesz)
                sym_off = ph[j].p_offset + (symtab - ph[j].p_vaddr);
            if (strtab >= ph[j].p_vaddr &&
                strtab < ph[j].p_vaddr + ph[j].p_filesz) {
                str_off = ph[j].p_offset + (strtab - ph[j].p_vaddr);
                str_sz = ph[j].p_filesz - (strtab - ph[j].p_vaddr);
            }
        }
        Elf32_Sym *syms = (Elf32_Sym *)malloc(nsyms * sizeof(Elf32_Sym));
        char *strs = (char *)malloc(str_sz ? str_sz : 1);
        if (syms && strs) {
            lseek(fd, sym_off, SEEK_SET);
            read(fd, syms, nsyms * sizeof(Elf32_Sym));
            lseek(fd, str_off, SEEK_SET);
            read(fd, strs, str_sz);
            for (uint32_t i = 0; i < nsyms; i++) {
                if (!syms[i].st_name || !syms[i].st_value) continue;
                SymEnt e;
                e.value = syms[i].st_value & ~1u;
                e.name = strs + syms[i].st_name;
                table.push_back(e);
            }
        }
        free(syms);
        free(strs);
    }
    free(ph);
    close(fd);
    std::stable_sort(table.begin(), table.end(),
                     [](const SymEnt &a, const SymEnt &b) {
                         return a.value < b.value;
                     });
    return table;
}

inline void Describe(uintptr_t addr, char *out, size_t out_size)
{
    uint32_t a = (uint32_t)(addr & ~1u);
    const std::vector<SymEnt> &t = SymTable();
    const SymEnt *best = nullptr;
    size_t lo = 0, hi = t.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (t[mid].value <= a) {
            best = &t[mid];
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (best)
        snprintf(out, out_size, "0x%08x (libgofx+0x%x, %s+0x%x)",
                 (unsigned)addr, a - (uint32_t)g_gofm_base,
                 best->name.c_str(), a - best->value);
    else
        snprintf(out, out_size, "0x%08x (libgofx+0x%x)", (unsigned)addr,
                 a - (uint32_t)g_gofm_base);
}

}  // namespace bc

/* ------------------------------------------------------------------ */
/* Tutorial trace (tutorial_trace.cpp)                                 */
/* ------------------------------------------------------------------ */
namespace bc {

constexpr uint32_t kDmError = 0x180;  // LocalDataManager: network::Error
constexpr uint32_t kMapView = 0x84, kMapState = 0xec,
                   kMapFocusedStar = 0xf0;  // GalaxyMap3DMediator

typedef void (*StartTutFn)(uint32_t, uint32_t);
typedef void (*EmitErrorFn)(uint32_t, const std::string *, uint32_t);
typedef void (*SetLastErrorFn)(uint32_t, const std::string *,
                               const std::string *);
typedef void (*SetInactiveFn)(uint32_t, uint32_t, uint32_t);
typedef void (*SetUiStateFn)(uint32_t, uint32_t);
typedef uint32_t (*ErrorNeFn)(uint32_t, uint32_t);
typedef uint32_t (*GetStarItemFn)(uint32_t, uintptr_t);

static StartTutFn g_tut_start_tramp = nullptr;
static StartTutFn g_tut_finish_tramp = nullptr;
static EmitErrorFn g_tut_emit_error_tramp = nullptr;
static SetLastErrorFn g_tut_set_last_error_tramp = nullptr;
static SetInactiveFn g_tut_set_inactive_tramp = nullptr;
static SetUiStateFn g_tut_set_ui_state_tramp = nullptr;
static ErrorNeFn g_tut_error_ne = nullptr;
static uintptr_t g_tut_error_none = 0;
static GetStarItemFn g_tut_get_star_item = nullptr;

static uint32_t g_tut_active = 0;  // uid of the running tutorial (0: none)
static int g_tut_lines = 0;
constexpr int kTutMaxLines = 400;
static thread_local int tl_tut_set_inactive = 0;
static thread_local bool tl_tut_set_inactive_failed = false;

inline bool TutDetail()
{
    if (!g_tut_active || !kTutorialTrace) return false;
    if (g_tut_lines == kTutMaxLines)
        glog("tutorial: more details of this tutorial are not logged");
    return g_tut_lines++ < kTutMaxLines;
}

inline bool TutorialTraceActive()
{
    return kTutorialTrace && g_tut_active != 0;
}

inline bool TutHasError(uint32_t dm)
{
    return g_tut_error_ne && g_tut_error_none &&
           (g_tut_error_ne(dm + kDmError, g_tut_error_none) & 0xff);
}

/* C++ class of a game object from its vtable's RTTI. */
inline std::string TutClassOf(uint32_t obj)
{
    if (!obj) return "null";
    uint32_t vptr = *(volatile uint32_t *)obj;
    if (!vptr) return "?";
    uint32_t ti = *(volatile uint32_t *)(vptr - 4);
    if (!ti) return "?";
    uint32_t name = *(volatile uint32_t *)(ti + 4);
    return name ? std::string((const char *)name) : "?";
}

inline uintptr_t TutWrap(uintptr_t fn, const uint16_t *prologue,
                         uintptr_t hook, const char *name)
{
    uintptr_t t = WrapThumb(fn, prologue, hook);
    if (!t) glog("tutorial trace: %s not wrapped (unexpected code)", name);
    return t;
}

inline bool TutProbe(uintptr_t fn, const uint16_t *prologue, int n,
                     int len, uintptr_t thunk, const char *name)
{
    bool ok = ProbeThumb(fn, prologue, n, len, thunk);
    if (!ok) glog("tutorial trace: %s not hooked (unexpected code)", name);
    return ok;
}

static void StartTutorialHook(uint32_t dm, uint32_t uid)
{
    g_tut_start_tramp(dm, uid);
    bool failed = TutHasError(dm);
    glog("tutorial: start %u%s", uid, failed ? " -> failed" : "");
    if (!failed) {
        g_tut_active = uid;
        g_tut_lines = 0;
    }
}

static void FinishTutorialHook(uint32_t dm, uint32_t uid)
{
    g_tut_finish_tramp(dm, uid);
    glog("tutorial: finish %u%s", uid,
         TutHasError(dm) ? " -> failed" : "");
    if (uid == g_tut_active) g_tut_active = 0;
}

static void EmitErrorHook(uint32_t self, const std::string *title,
                          uint32_t err)
{
    glog("progress error shown: \"%s\"",
         ReadString((uintptr_t)title).c_str());
    g_tut_emit_error_tramp(self, title, err);
}

static void SetLastErrorHook(uint32_t self, const std::string *title,
                             const std::string *msg)
{
    glog("progress service error: \"%s\" - \"%s\"",
         ReadString((uintptr_t)title).c_str(),
         ReadString((uintptr_t)msg).c_str());
    g_tut_set_last_error_tramp(self, title, msg);
}

/* GUI::BaseItem::setInactive — the caller lr is passed by the naked
 * thunk (the hook itself cannot read lr). */
static void SetInactiveBody(uint32_t item, uint32_t a, uint32_t b,
                            uint32_t lr)
{
    tl_tut_set_inactive++;
    if (tl_tut_set_inactive == 1) tl_tut_set_inactive_failed = false;
    g_tut_set_inactive_tramp(item, a, b);
    bool failed = tl_tut_set_inactive == 1 && tl_tut_set_inactive_failed;
    tl_tut_set_inactive--;
    if (failed && TutDetail()) {
        char where[160];
        Describe(lr & ~1u, where, sizeof(where));
        glog("tutorial: setInactive(%u, %u) failed on item %08x (%s), "
             "asked by %s",
             a & 0xff, b & 0xff, item, TutClassOf(item).c_str(), where);
    }
}

__attribute__((naked)) static void SetInactiveThunk()
{
    __asm__ volatile(
        "mov r3, lr\n"
        "b p116c_tut_set_inactive\n");
}

static void ScreenOpenedProbe(uint32_t /*self*/, uint32_t child)
{
    if (child && TutDetail())
        glog("tutorial: screen %#x opened (%s)",
             *(volatile uint32_t *)(child + 0x24),
             TutClassOf(child).c_str());
}

static void ScreenClosedProbe(uint32_t /*self*/, uint32_t child)
{
    if (child && TutDetail())
        glog("tutorial: screen %#x closed (%s)",
             *(volatile uint32_t *)(child + 0x24),
             TutClassOf(child).c_str());
}

inline bool FocusedStarMissing(uint32_t m)
{
    uint32_t view = *(volatile uint32_t *)(m + kMapView);
    return view && g_tut_get_star_item &&
           !g_tut_get_star_item(view, m + kMapFocusedStar);
}

static void MapOpenedProbe(uint32_t m)
{
    std::string targets;
    uint32_t tb = *(volatile uint32_t *)(m + 0x154),
             te = *(volatile uint32_t *)(m + 0x158);
    for (uint32_t p = tb; p && p < te && p - tb < 4 * 12; p += 12) {
        char t[48];
        snprintf(t, sizeof(t), " [%u %u %u]",
                 *(volatile uint32_t *)p, *(volatile uint32_t *)(p + 4),
                 *(volatile uint32_t *)(p + 8));
        targets += t;
    }
    glog("map: opened (screen %u, flow %u, location %u, selected mission "
         "%u, tutorial bits %#x, tutorial targets%s)",
         *(volatile uint32_t *)(m + 0x3c),
         *(volatile uint32_t *)(m + 0x48),
         *(volatile uint32_t *)(m + 0x50),
         *(volatile uint32_t *)(m + 0xe8),
         *(volatile uint32_t *)(m + 0x150),
         targets.empty() ? " none" : targets.c_str());
}

/* setUIState via the skip trampoline: if the map is asked for state 2
 * or 4 with no star to focus, run the original with state 0 instead
 * and skip the original call. */
static int MapStateThunk(uint32_t m, uint32_t state)
{
    if ((state != 2 && state != 4) || !FocusedStarMissing(m)) return 0;
    g_tut_set_ui_state_tramp(m, 0);
    glog("map: state %u asked without a system to focus, the galaxy "
         "view is shown instead",
         state);
    return 1;
}

static void MapBackProbe(uint32_t m, uint32_t arg)
{
    uint32_t state = *(volatile uint32_t *)(m + kMapState);
    bool no_star = (state == 2 || state == 4) && FocusedStarMissing(m);
    if (kTutorialTrace)
        glog("tutorial: galaxy map back button (%s) in map state %u%s%s",
             (arg & 0xff) ? "galaxyBtnHidden" : "back", state,
             no_star ? ", focused system not on the map" : "",
             g_tut_active ? ", tutorial running" : "");
    if (no_star && kMapBackFallback) {
        *(volatile uint32_t *)(m + kMapState) = 0;
        glog("map: back button had nothing to zoom out to, the map is "
             "closed instead");
    }
}

/* __android_log_print feed for the setInactive failure check
 * (bridge: TutorialTraceGameLog, fed by its __android_log_write
 * thunk). The game's import is hooked in its GOT; only calls made
 * while inside setInactive are formatted and scanned. */
typedef int (*LogVPrintFn)(int, const char *, const char *, va_list);
static LogVPrintFn g_tut_real_log_vprint = nullptr;

static int LogPrintHook(int prio, const char *tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (tl_tut_set_inactive > 0 && fmt) {
        char buf[512];
        va_list ap2;
        va_copy(ap2, ap);
        vsnprintf(buf, sizeof(buf), fmt, ap2);
        va_end(ap2);
        if (strstr(buf, "setInactive failed"))
            tl_tut_set_inactive_failed = true;
    }
    int r = g_tut_real_log_vprint
                ? g_tut_real_log_vprint(prio, tag, fmt, ap)
                : 0;
    va_end(ap);
    return r;
}

inline void TutInstallLogFeed()
{
    void *h = dlopen("liblog.so", RTLD_NOW);
    if (h)
        g_tut_real_log_vprint =
            (LogVPrintFn)dlsym(h, "__android_log_vprint");
    if (!g_tut_real_log_vprint) {
        glog("tutorial trace: __android_log_vprint nao encontrado, "
             "falhas de setInactive nao serao registadas");
        return;
    }
    HookGotImport(0x2a14b14, (uintptr_t)&LogPrintHook,
                  "tutorial: __android_log_print");
}

}  // namespace bc

/* extern "C" helper called by the naked SetInactive thunk (r3 = lr). */
extern "C" void p116c_tut_set_inactive(uint32_t item, uint32_t a,
                                       uint32_t b, uint32_t lr)
{
    bc::SetInactiveBody(item, a, b, lr);
}

/* ------------------------------------------------------------------ */
/* Hangar trace (hangar_trace.cpp) — diagnostics only, behaviour      */
/* unchanged.                                                          */
/* ------------------------------------------------------------------ */
namespace bc {

constexpr uint32_t kHangarCtlWaitingPrefab = 0x84;

typedef uint32_t (*GetEntityPrefabFn)(uint32_t, uint32_t);
static GetEntityPrefabFn g_hangar_entity_prefab = nullptr;

inline uint32_t HangarEntityPrefab(uint32_t entity)
{
    return entity && g_hangar_entity_prefab
               ? g_hangar_entity_prefab(0, entity)
               : 0;
}

inline std::string HangarSym(uint32_t s)
{
    return s ? std::string((const char *)s) : std::string("(none)");
}

inline bool HangarProbe(uintptr_t fn, const uint16_t *prologue, int n,
                        int len, uintptr_t thunk, const char *name)
{
    bool ok = ProbeThumb(fn, prologue, n, len, thunk);
    if (!ok)
        glog("hangar trace: %s not traced (unexpected code)", name);
    return ok;
}

static void HangarCreateController(uint32_t /*self*/, uint32_t tag)
{
    glog("hangar 3d: new slot for \"%s\"",
         HangarSym(tag ? *(volatile uint32_t *)tag : 0).c_str());
}

static void HangarLoadAsset(uint32_t ctl, uint32_t key)
{
    glog("hangar 3d: slot 0x%x loads prefab %u", ctl,
         key ? *(volatile uint32_t *)key : 0);
}

static void HangarManagerLoaded(uint32_t /*self*/, uint32_t entity,
                                uint32_t tag)
{
    glog("hangar 3d: loaded prefab %u for \"%s\"",
         HangarEntityPrefab(entity),
         HangarSym(tag ? *(volatile uint32_t *)tag : 0).c_str());
}

static void HangarControllerLoaded(uint32_t ctl, uint32_t entity)
{
    glog("hangar 3d: slot 0x%x (waiting for %u) receives prefab %u", ctl,
         *(volatile uint32_t *)(ctl + kHangarCtlWaitingPrefab),
         HangarEntityPrefab(entity));
}

static void HangarSetAnchor(uint32_t ctl, uint32_t entity)
{
    glog("hangar 3d: slot 0x%x places prefab %u", ctl,
         HangarEntityPrefab(entity));
}

/* prepareLoadNext3D (manager): the caller lr is passed by the naked
 * thunk. */
static void HangarManagerPrepareBody(uint32_t /*self*/, uint32_t prefab,
                                     uint32_t state, uint32_t /*str*/,
                                     uint32_t caller_lr)
{
    glog("hangar 3d: ask prefab %u (state %u) from lib+0x%x", prefab,
         state, (caller_lr & ~1u) - (uint32_t)g_gofm_base);
}

__attribute__((naked)) static void HangarManagerPrepareThunk()
{
    __asm__ volatile(
        "push {r4, lr}\n"
        "ldr r4, [sp, #12]\n" /* caller lr (trampoline pushed r4,lr) */
        "sub sp, sp, #8\n"
        "str r4, [sp]\n" /* 5th arg */
        "bl p116c_hangar_prepare\n"
        "add sp, sp, #8\n"
        "pop {r4, pc}\n");
}

static void HangarSlotPrepare(uint32_t ctl, uint32_t key, uint32_t state)
{
    glog("hangar 3d: slot 0x%x next prefab %u (state %u, waiting for %u)",
         ctl, key ? *(volatile uint32_t *)key : 0, state,
         *(volatile uint32_t *)(ctl + kHangarCtlWaitingPrefab));
}

static void HangarSlotShows(uint32_t ctl, uint32_t key, uint32_t entity)
{
    glog("hangar 3d: slot 0x%x shows prefab %u (key %u)", ctl,
         HangarEntityPrefab(entity),
         key ? *(volatile uint32_t *)key : 0);
}

static void HangarSlotFadeIn(uint32_t ctl, uint32_t entity)
{
    glog("hangar 3d: slot 0x%x fades in prefab %u", ctl,
         HangarEntityPrefab(entity));
}

static void HangarSlotFadeOut(uint32_t ctl)
{
    glog("hangar 3d: slot 0x%x fades out", ctl);
}

static void HangarSlotWeapons(uint32_t ctl)
{
    glog("hangar 3d: slot 0x%x weapons ready", ctl);
}

static void HangarSlotUnload(uint32_t ctl)
{
    glog("hangar 3d: slot 0x%x unloads", ctl);
}

}  // namespace bc

extern "C" void p116c_hangar_prepare(uint32_t self, uint32_t prefab,
                                     uint32_t state, uint32_t str,
                                     uint32_t caller_lr)
{
    bc::HangarManagerPrepareBody(self, prefab, state, str, caller_lr);
}

/* ------------------------------------------------------------------ */
/* Mission difficulty (mission_difficulty.cpp)                         */
/* ------------------------------------------------------------------ */
namespace bc {

constexpr uint32_t kMdCtlType = 0xa8;       // MissionController: type
constexpr uint32_t kMdCtlDifficulty = 0xac;  // MissionController: 0..2
constexpr uint32_t kMdCallSite = 0x54;  // InitializeMission::update

static uint32_t g_md_controller = 0;

typedef void (*MdSetIntFn)(uintptr_t, uintptr_t, int);
static MdSetIntFn g_md_set_int = nullptr;

static void MdInitializeProbe(uint32_t controller)
{
    g_md_controller = controller;
}

inline int MdDifficulty()
{
    if (kScriptDifficulty >= 0)
        return kScriptDifficulty > 2 ? 2 : kScriptDifficulty;
    if (!g_md_controller) return 1;
    if (*(volatile uint32_t *)(g_md_controller + kMdCtlType) == 3)
        return 0;  // like the GetDifficulty command
    int d = (int)*(volatile uint32_t *)(g_md_controller +
                                        kMdCtlDifficulty);
    return d < 0 ? 0 : (d > 2 ? 2 : d);
}

/* Naked thunk for the setInt call site: r5 = script processor,
 * r6 = &"__difficulty__". Fills (r0 = manager, r1 = name, r2 = d)
 * for the stub's jump to setInt. */
__attribute__((naked)) static void MdSetArgumentsThunk()
{
    __asm__ volatile(
        "push {r4, lr}\n"
        "mov r0, r5\n"
        "mov r1, r6\n"
        "bl p116c_md_value\n"
        "mov r2, r0\n"
        "add r0, r5, #0x50\n"
        "mov r1, r6\n"
        "pop {r4, pc}\n");
}

}  // namespace bc

extern "C" int p116c_md_value(uint32_t proc, uint32_t name)
{
    (void)proc;
    (void)name;
    int d = bc::MdDifficulty();
    glog("mission difficulty: scripts get __difficulty__ = %d", d);
    return d;
}

/* ------------------------------------------------------------------ */
/* Flight tweaks (flight_tweaks.cpp)                                   */
/* ------------------------------------------------------------------ */
namespace bc {

constexpr uint32_t kFlSysDt = 144;
constexpr uint32_t kFlSysWorld = 8;
constexpr uint32_t kFlSysNormalSpeed = 268;
constexpr uint32_t kFlCamDamping = 8;
constexpr uint32_t kFlCamZForward = 44;
constexpr uint32_t kFlCamSlowMinFactor = 72;
constexpr uint32_t kFlCamSlowMax = 76;
constexpr uint32_t kFlTouchExponent = 0x2c;

inline float FlReadF(uintptr_t a)
{
    uint32_t v = *(volatile uint32_t *)a;
    float f;
    memcpy(&f, &v, 4);
    return f;
}

inline void FlWriteF(uintptr_t a, float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    *(volatile uint32_t *)a = v;
}

static void BrakeCameraProbe(uint32_t sys, uint32_t /*entity*/,
                             uint32_t cam, uint32_t /*dt_arg*/)
{
    if (!sys || !cam) return;
    float dt = FlReadF(sys + kFlSysDt);
    if (!(dt > 0.0f)) {
        uint32_t world = *(volatile uint32_t *)(sys + kFlSysWorld);
        uint32_t p = world ? *(volatile uint32_t *)(world + 0x5c) : 0;
        dt = p ? FlReadF(p) : 0.0f;
    }
    float speed = FlReadF(sys + kFlSysNormalSpeed);
    if (speed < 0.0f) speed = -speed;
    float k = FlReadF(cam + kFlCamDamping);
    float trail = 0.0f;
    if (k > 0.0f && dt > 0.0f && speed > 0.0f) {
        float a = k * dt;
        if (a < 1.0f) trail = speed * (1.0f - a) / k;
    }
    FlWriteF(cam + kFlCamSlowMinFactor, 0.0f);
    FlWriteF(cam + kFlCamSlowMax, trail * kBrakeCameraDistance);
    FlWriteF(cam + kFlCamZForward, 0.0f);
    static int logged = 0;
    if (logged < 3 && trail > 0.0f) {
        ++logged;
        glog("flight: brake camera trail %.1f (speed %.1f, damping %.2f, "
             "dt %.4f)",
             trail, speed, k, dt);
    }
}

typedef uint32_t (*GetTouchCfgFn)(uint32_t);
static GetTouchCfgFn g_fl_touch_cfg = nullptr;

static void TouchCfgProbe(uint32_t ctrl)
{
    static float logged = -1.0f;
    uint32_t cfg = g_fl_touch_cfg ? g_fl_touch_cfg(ctrl) : 0;
    if (!cfg) return;
    float want = kTouchSteeringExponent;
    uint32_t bits;
    memcpy(&bits, &want, 4);
    uint32_t old_bits = *(volatile uint32_t *)(cfg + kFlTouchExponent);
    *(volatile uint32_t *)(cfg + kFlTouchExponent) = bits;
    if (logged != want) {
        float old;
        memcpy(&old, &old_bits, 4);
        logged = want;
        glog("flight: touch steering exponent %.2f (data %.2f)", want,
             old);
    }
}

constexpr uint32_t kFlSteerTargetAngular = 40;
constexpr uint32_t kFlSteerMaxAngularAccel = 232;
constexpr uint32_t kFlSteerAngular = 376;

/* Steering brake (inactive while kSteeringBrakeFactor is 1.0; kept so
 * flipping the flag installs it, as in the bridge). */
static void SteeringBrakeProbe(uint32_t comp)
{
    using Clock = std::chrono::steady_clock;
    static uint32_t last_comp = 0;
    static Clock::time_point last;
    Clock::time_point now = Clock::now();
    float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    if (comp != last_comp) {
        last_comp = comp;
        return;
    }
    if (!(dt > 0.0f)) return;
    if (dt > 0.05f) dt = 0.05f;
    float extra_factor = kSteeringBrakeFactor - 1.0f;
    for (uint32_t i = 0; i < 3; ++i) {
        float cur = FlReadF(comp + kFlSteerAngular + 4 * i);
        float diff = FlReadF(comp + kFlSteerTargetAngular + 4 * i) - cur;
        if (cur == 0.0f || diff * cur >= 0.0f) continue;
        float limit = extra_factor *
                      FlReadF(comp + kFlSteerMaxAngularAccel + 4 * i) * dt;
        if (!(limit > 0.0f)) continue;
        float step = diff;
        if (step > limit) step = limit;
        if (step < -limit) step = -limit;
        FlWriteF(comp + kFlSteerAngular + 4 * i, cur + step);
    }
}

/* ------------------------------------------------------------------ */
/* Hangar return (hangar_return.cpp)                                   */
/* ------------------------------------------------------------------ */

inline void HangarHideCustomizeButton()
{
    uintptr_t fn = resolve_sym2(
        "_ZN3GUI18ShipSelectRingView16handleItemInCodeERKNSt6__ndk112basic_"
        "stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS_12BaseMenuItemE") &
                   ~1u;
    static const uint16_t kFrom[8] = {0xf8c6, 0x41c4, 0x2101, 0x6820,
                                      0x2200, 0x6e03, 0x4620, 0x4798};
    static const uint16_t kTo[8] = {0x2100, 0xf884, 0x1064, 0x6822,
                                    0x6a12, 0x4620, 0x4790, 0xbf00};
    if (fn && Patch(fn + 0x364, kFrom, kTo, 8))
        glog("hangar: ship customize button hidden (as on Switch)");
    else
        glog("hangar: customize button not changed (unexpected code)");
}

inline void HangarFixRingPictures()
{
    uintptr_t fn = resolve_sym2(
        "_ZN3GUI18ShipSelectRingView21convertToRingItemDataERK8ShipDataj") &
                   ~1u;
    static const uint16_t kFrom[1] = {0x2803};
    static const uint16_t kTo[1] = {0x28ff};
    if (fn && *(volatile uint16_t *)(fn + 0x152) == 0x6f68 &&
        Patch(fn + 0x158, kFrom, kTo, 1))
        glog("hangar: ring pictures of exploration blueprint ships use "
             "BP_ pictures");
    else
        glog("hangar: ring pictures not changed (unexpected code)");
}

/* ------------------------------------------------------------------ */
/* Background idle (background_idle.cpp)                               */
/* ------------------------------------------------------------------ */

static bool g_bg_idle = false;
static uint64_t g_bg_idle_rounds = 0;

/* Naked thunk: r10 = AndroidApplicationImpl* (the probe site reads it;
 * the pre-hook trampoline preserves r10, the C helper preserves it). */
__attribute__((naked)) static void BgLoopProbeThunk()
{
    __asm__ volatile(
        "mov r0, r10\n"
        "b p116c_bg_loop\n");
}

}  // namespace bc

extern "C" void p116c_bg_loop(uint32_t app)
{
    bool active = (*(volatile uint8_t *)(app + 0x45)) != 0;
    uint32_t state = *(volatile uint32_t *)(app + 0x48);
    bool started = (*(volatile uint8_t *)(app + 0x44)) != 0;
    bool steps = active && (state == 0 || state == 3 ||
                            (state == 2 && started));
    if (steps) {
        if (bc::g_bg_idle)
            glog("background: game loop runs again (rested %llu rounds "
                 "while paused)",
                 (unsigned long long)bc::g_bg_idle_rounds);
        bc::g_bg_idle = false;
        return;
    }
    if (!bc::g_bg_idle) {
        bc::g_bg_idle = true;
        bc::g_bg_idle_rounds = 0;
        glog("background: game paused (active %d, state %u), the game "
             "loop rests %d ms per round",
             active ? 1 : 0, state, bc::kBackgroundIdleMs);
    }
    bc::g_bg_idle_rounds++;
    usleep((useconds_t)bc::kBackgroundIdleMs * 1000u);
}

/* ------------------------------------------------------------------ */
/* UI unchanged (ui_unchanged.cpp) — ARM hooks.                        */
/* ------------------------------------------------------------------ */
namespace bc {

constexpr uint32_t kUiDataFlags = 0x06;  // TreeNode::NodeData: flags
constexpr uint32_t kUiFlag3D = 0x200;
constexpr uint32_t kUiDataMatrix = 0x10;

typedef void (*UiSetMatrixFn)(uint32_t, uint32_t);
static uintptr_t g_ui_set_matrix_tramp = 0;
static uintptr_t g_ui_set_matrix_3d_tramp = 0;
static std::atomic<uint64_t> g_ui_calls{0}, g_ui_skipped{0};
static std::chrono::steady_clock::time_point g_ui_last_log =
    std::chrono::steady_clock::now();

inline uint32_t UiNodeData(uint32_t node)
{
    uint32_t page = node & ~0xfffu;
    uint32_t offset = node - (page | 0x18);
    if (node < (page | 0x18) || offset % 36) return 0;
    uint32_t table = *(volatile uint32_t *)(page + 0x10);
    return table ? *(volatile uint32_t *)(table + (offset / 36) * 4 + 0x14)
                 : 0;
}

inline bool UiSame(uint32_t data, uint32_t matrix, unsigned words)
{
    for (unsigned i = 0; i < words; i++)
        if (*(volatile uint32_t *)(data + kUiDataMatrix + 4 * i) !=
            *(volatile uint32_t *)(matrix + 4 * i))
            return false;
    return true;
}

inline void UiCount(bool skipped)
{
    g_ui_calls.fetch_add(1, std::memory_order_relaxed);
    if (skipped) g_ui_skipped.fetch_add(1, std::memory_order_relaxed);
    auto now = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  now - g_ui_last_log)
                  .count();
    if (ms < 10000) return;
    g_ui_last_log = now;
    uint64_t calls = g_ui_calls.exchange(0),
             skips = g_ui_skipped.exchange(0);
    glog("ui: %llu matrix updates/s, %llu/s skipped (already in place)",
         (unsigned long long)(calls * 1000 / ms),
         (unsigned long long)(skips * 1000 / ms));
}

static void UiSetMatrixHook(uint32_t node, uint32_t matrix)
{
    uint32_t data = UiNodeData(node);
    if (data && !(*(volatile uint16_t *)(data + kUiDataFlags) &
                  kUiFlag3D) &&
        UiSame(data, matrix, 8)) {
        UiCount(true);
        return;
    }
    UiCount(false);
    ((UiSetMatrixFn)g_ui_set_matrix_tramp)(node, matrix);
}

static void UiSetMatrix3DHook(uint32_t node, uint32_t matrix)
{
    uint32_t data = UiNodeData(node);
    if (data && (*(volatile uint16_t *)(data + kUiDataFlags) &
                 kUiFlag3D) &&
        UiSame(data, matrix, 12)) {
        UiCount(true);
        return;
    }
    UiCount(false);
    ((UiSetMatrixFn)g_ui_set_matrix_3d_tramp)(node, matrix);
}

/* ------------------------------------------------------------------ */
/* Flash patches (flash_patches.cpp)                                   */
/*                                                                     */
/* Native approach (see file header): the game's imported `inflate`   */
/* is redirected in its GOT to InflateHook, which calls the real       */
/* inflate from libz.so and runs the same Scan on each output.        */
/* ------------------------------------------------------------------ */

struct FlashPatch {
    const char *name;
    const char *find;     // hex
    const char *replace;  // hex, same length
    std::atomic<int> applied{0};
};

static FlashPatch g_flash_patches[] = {
    {"GUIScrollList.handleMouseOut: a drag ends when the finger leaves "
     "the list",
     "d030"
     "608617609003468a2501d166b624d166b724468c2602"
     "11060000d0d14f901c0147",
     "d030"
     "d0d166fd232a12080000468c26011004000029292702"
     "11060000d0d14f901c0147"},
};

constexpr int kFlashPatchCount =
    static_cast<int>(sizeof(g_flash_patches) / sizeof(g_flash_patches[0]));
constexpr unsigned kFlashMaxLen = 64;

struct FlashBytes {
    uint8_t find[kFlashMaxLen], replace[kFlashMaxLen];
    unsigned len = 0;
};

static FlashBytes g_flash_bytes[kFlashPatchCount];
static bool g_flash_ready = false;

inline int FlashNibble(char c)
{
    return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
}

inline unsigned FlashHex(const char *s, uint8_t *out)
{
    unsigned n = 0;
    for (; s[0] && s[1] && n < kFlashMaxLen; s += 2)
        out[n++] =
            static_cast<uint8_t>(FlashNibble(s[0]) << 4 |
                                 FlashNibble(s[1]));
    return n;
}

inline void FlashScan(const uint8_t *begin, const uint8_t *end,
                      unsigned carried)
{
    if (!g_flash_ready || end <= begin) return;
    const unsigned back = carried < kFlashMaxLen - 1
                              ? carried
                              : kFlashMaxLen - 1;
    const uint8_t *start = begin - back;
    const size_t size = (size_t)(end - start);
    for (int i = 0; i < kFlashPatchCount; i++) {
        const FlashBytes &b = g_flash_bytes[i];
        if (!b.len || size < b.len) continue;
        const uint8_t *p = start;
        const uint8_t *last = start + size - b.len;
        while (p <= last) {
            p = (const uint8_t *)memchr(p, b.find[0],
                                        (size_t)(last - p) + 1);
            if (!p) break;
            if (memcmp(p, b.find, b.len) == 0 &&
                p + b.len > start + back) {
                memcpy((void *)p, b.replace, b.len);
                int n = ++g_flash_patches[i].applied;
                if (n <= 3)
                    glog("flash patch: %s (at %08x)",
                         g_flash_patches[i].name, (unsigned)(uintptr_t)p);
                p += b.len;
            } else {
                p++;
            }
        }
    }
}

/* Per-stream inflate output tracking (bridge: GuestStream out_end /
 * out_run; z_stream next_out is at +12, avail_out at +16). */
struct InflState {
    const uint8_t *end = nullptr;
    unsigned run = 0;
};

static std::unordered_map<uintptr_t, InflState> g_infl_states;
static std::mutex g_infl_mutex;

typedef int (*InflateFn)(void *, int);
typedef int (*InflateResetFn)(void *);
typedef int (*InflateEndFn)(void *);
static InflateFn g_real_inflate = nullptr;
static InflateResetFn g_real_inflate_reset = nullptr;
static InflateEndFn g_real_inflate_end = nullptr;

inline uint8_t *InflNextOut(uintptr_t strm)
{
    return *(uint8_t **)(strm + 12);
}

static int InflateHook(void *strm, int flush)
{
    if (!strm || !g_real_inflate) return -2;  // Z_STREAM_ERROR
    uint8_t *out0 = InflNextOut((uintptr_t)strm);
    int r = g_real_inflate(strm, flush);
    if (g_flash_ready) {
        uint8_t *out1 = InflNextOut((uintptr_t)strm);
        std::lock_guard<std::mutex> lock(g_infl_mutex);
        unsigned carried = 0;
        auto it = g_infl_states.find((uintptr_t)strm);
        if (it != g_infl_states.end() && it->second.end == out0)
            carried = it->second.run;
        if (out0 && out1 > out0) {
            FlashScan(out0, out1, carried);
            InflState st;
            st.end = out1;
            st.run = carried + (unsigned)(out1 - out0);
            g_infl_states[(uintptr_t)strm] = st;
        }
    }
    return r;
}

static int InflateResetHook(void *strm)
{
    int r = g_real_inflate_reset ? g_real_inflate_reset(strm) : -2;
    std::lock_guard<std::mutex> lock(g_infl_mutex);
    auto it = g_infl_states.find((uintptr_t)strm);
    if (it != g_infl_states.end()) {
        it->second.end = nullptr;
        it->second.run = 0;
    }
    return r;
}

static int InflateEndHook(void *strm)
{
    int r = g_real_inflate_end ? g_real_inflate_end(strm) : -2;
    std::lock_guard<std::mutex> lock(g_infl_mutex);
    g_infl_states.erase((uintptr_t)strm);
    return r;
}

}  // namespace bc

/* ------------------------------------------------------------------ */
/* Frame stats + steady frame time (frame_stats.cpp)                   */
/* ------------------------------------------------------------------ */
namespace bc {

using FsClock = std::chrono::steady_clock;
constexpr double kFsLongMs = 25.0;
constexpr double kFsFrameMs = 1000.0 / 60.0;

struct FsSeries {
    FsClock::time_point last{};
    unsigned count = 0, long_count = 0;
    double max_ms = 0.0;
    void Tick(FsClock::time_point now)
    {
        if (last != FsClock::time_point{}) {
            double ms =
                std::chrono::duration<double, std::milli>(now - last)
                    .count();
            if (ms < 1000.0) {
                if (ms > kFsLongMs) long_count++;
                max_ms = std::max(max_ms, ms);
            }
        }
        last = now;
        count++;
    }
    void Reset()
    {
        count = long_count = 0;
        max_ms = 0.0;
    }
};

static std::mutex g_fs_mutex;
static FsSeries g_fs_vsync, g_fs_step, g_fs_swap;
static unsigned g_fs_vsync_passed = 0;
static unsigned g_fs_resyncs = 0;
static unsigned g_fs_frame_fixes = 0;
static FsClock::time_point g_fs_report{};

static double g_fs_frame_clock = -1.0;
static double g_fs_clock_base = 0.0;
static uint64_t g_fs_clock_frames = 0;
static thread_local bool tl_fs_frame_time_pending = false;
static thread_local uint64_t tl_fs_frame_time = 0;
static uint64_t g_fs_passed_total = 0;
static uint64_t g_fs_passed_at_step = 0;
static double g_fs_fixed_clock = -1.0;
constexpr uint64_t kFsRenderTimeOffsetMs = 8;
static thread_local bool tl_fs_render_time_pending = false;

inline void FsMaybeReport(FsClock::time_point now)  // g_fs_mutex held
{
    if (g_fs_report == FsClock::time_point{}) g_fs_report = now;
    if (now - g_fs_report < std::chrono::seconds(10)) return;
    g_fs_report = now;
    if (g_fs_step.count == 0 && g_fs_swap.count == 0) return;
    glog("frames: vsync %u (to game %u, late %u, longest %.1f ms) | "
         "step %u (late %u, longest gap %.1f ms) | swap %u (late %u, "
         "longest %.1f ms)%s (whole-frame corrections %u)",
         g_fs_vsync.count, g_fs_vsync_passed, g_fs_vsync.long_count,
         g_fs_vsync.max_ms, g_fs_step.count, g_fs_step.long_count,
         g_fs_step.max_ms, g_fs_swap.count, g_fs_swap.long_count,
         g_fs_swap.max_ms,
         !kSteadyFrameTime
             ? ""
             : g_fs_resyncs ? " | frame clock resynced"
                            : " | frame clock steady",
         g_fs_frame_fixes);
    g_fs_resyncs = 0;
    g_fs_frame_fixes = 0;
    g_fs_vsync.Reset();
    g_fs_step.Reset();
    g_fs_swap.Reset();
    g_fs_vsync_passed = 0;
}

inline double FsWallMs()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return static_cast<double>(tv.tv_sec) * 1000.0 +
           static_cast<double>(tv.tv_usec) / 1000.0;
}

inline uint64_t FsAdvanceFrameClock()  // g_fs_mutex held
{
    double wall = FsWallMs();
    uint64_t frames_before = g_fs_clock_frames;
    bool restarted = false;
    uint64_t passed = g_fs_passed_total - g_fs_passed_at_step;
    g_fs_passed_at_step = g_fs_passed_total;
    if (g_fs_frame_clock < 0.0) {
        g_fs_clock_base = std::floor(wall);
        g_fs_clock_frames = 0;
        restarted = true;
    } else {
        uint64_t frames;
        if (g_fs_passed_total > 0)
            frames = std::max<uint64_t>(1, passed);
        else
            frames = static_cast<uint64_t>(
                std::max(1.0, std::floor((wall - g_fs_frame_clock) /
                                             kFsFrameMs +
                                         0.5)));
        g_fs_clock_frames += frames;
        double diff = wall - (g_fs_clock_base +
                              static_cast<double>(g_fs_clock_frames) *
                                  kFsFrameMs);
        if (std::fabs(diff) > 4 * kFsFrameMs) {
            g_fs_clock_base = std::floor(wall);
            g_fs_clock_frames = 0;
            g_fs_resyncs++;
            restarted = true;
        } else if (diff > 1.5 * kFsFrameMs) {
            g_fs_clock_frames++;
            g_fs_frame_fixes++;
        } else if (diff < -1.5 * kFsFrameMs && frames > 1) {
            g_fs_clock_frames--;
            g_fs_frame_fixes++;
        }
    }
    g_fs_frame_clock = g_fs_clock_base +
                       std::floor(static_cast<double>(g_fs_clock_frames) *
                                  kFsFrameMs);
    tl_fs_frame_time = static_cast<uint64_t>(g_fs_frame_clock);
    tl_fs_frame_time_pending = true;
    return restarted ? 0 : g_fs_clock_frames - frames_before;
}

inline void FsAdvanceFixedClock(double step_ms)  // g_fs_mutex held
{
    double wall = FsWallMs();
    g_fs_fixed_clock = g_fs_fixed_clock < 0.0
                           ? std::floor(wall)
                           : g_fs_fixed_clock + step_ms;
    double behind = wall - g_fs_fixed_clock;
    if (behind > 1000.0 || behind < -4 * kFsFrameMs) {
        g_fs_fixed_clock = std::floor(wall);
        g_fs_resyncs++;
    }
    g_fs_frame_clock = g_fs_fixed_clock;
    tl_fs_frame_time = static_cast<uint64_t>(g_fs_fixed_clock);
    tl_fs_frame_time_pending = true;
}

static void FsStepProbe(uint32_t app)
{
    FsClock::time_point now = FsClock::now();
    std::lock_guard<std::mutex> lock(g_fs_mutex);
    g_fs_step.Tick(now);
    FsMaybeReport(now);  // also driven from the step probe, so the
                         // "frames:" lines appear even if the swap
                         // hook is not installed
    if (!kSteadyFrameTime) return;
    float rate = 0.0f;
    if (app) {
        uint32_t bits = *(volatile uint32_t *)(app + 0xb4);
        memcpy(&rate, &bits, 4);
    }
    if (rate >= 1.0f && rate <= 240.0f) {
        FsAdvanceFixedClock(1000.0 / static_cast<double>(rate));
    } else {
        g_fs_fixed_clock = -1.0;
        FsAdvanceFrameClock();
    }
}

static void FsRenderProbe(uint32_t /*self*/, uint32_t /*arg*/)
{
    tl_fs_render_time_pending = true;
}

static uint64_t FsGetCurrentTimeHook()
{
    if (tl_fs_render_time_pending) {
        tl_fs_render_time_pending = false;
        if (tl_fs_frame_time)
            return tl_fs_frame_time + kFsRenderTimeOffsetMs;
    }
    if (tl_fs_frame_time_pending) {
        tl_fs_frame_time_pending = false;
        return tl_fs_frame_time;
    }
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return static_cast<uint64_t>(tv.tv_sec) * 1000u +
           static_cast<uint64_t>(tv.tv_usec) / 1000u;
}

inline void FsOnVsync(bool passed, bool tick)
{
    std::lock_guard<std::mutex> lock(g_fs_mutex);
    g_fs_vsync.Tick(FsClock::now());
    if (passed) g_fs_vsync_passed++;
    if (tick) g_fs_passed_total++;
}

inline void FsOnSwap()
{
    FsClock::time_point now = FsClock::now();
    std::lock_guard<std::mutex> lock(g_fs_mutex);
    g_fs_swap.Tick(now);
    FsMaybeReport(now);
}

/* 60 Hz vsync pacing (bridge: Jni::PassVsyncAt60Hz): the display may
 * run faster than 60 Hz; the frame clock counts whole 60 Hz frames.
 * Only the counting is paced here — the game's own vsync handling is
 * always called. */
inline bool FsPassVsyncAt60Hz()
{
    using Clock = std::chrono::steady_clock;
    constexpr double kPeriodMs = 1000.0 / 60.0;
    constexpr int kWindow = 31;
    static std::mutex m;
    static Clock::time_point last{};
    static double recent[kWindow];
    static int recent_count = 0, recent_pos = 0;
    static int divisor = 0;
    static int candidate = -1, candidate_count = 0;
    static int counter = 0;
    static double acc = 0.0;
    std::lock_guard<std::mutex> lock(m);
    Clock::time_point now = Clock::now();
    if (last == Clock::time_point{}) {
        last = now;
        return true;
    }
    double dt =
        std::chrono::duration<double, std::milli>(now - last).count();
    last = now;
    if (dt > 100.0) {
        counter = 0;
        acc = 0.0;
        return true;
    }
    recent[recent_pos] = dt;
    recent_pos = (recent_pos + 1) % kWindow;
    if (recent_count < kWindow) recent_count++;
    if (recent_count == kWindow) {
        double sorted[kWindow];
        std::copy(recent, recent + kWindow, sorted);
        std::nth_element(sorted, sorted + kWindow / 2,
                         sorted + kWindow);
        double interval = sorted[kWindow / 2];
        double ratio = kPeriodMs / interval;
        int nearest = static_cast<int>(ratio + 0.5);
        int wanted = (nearest >= 1 && std::fabs(ratio - nearest) < 0.15)
                         ? nearest
                         : 0;
        if (wanted == candidate) {
            candidate_count++;
        } else {
            candidate = wanted;
            candidate_count = 1;
        }
        if (candidate != divisor && candidate_count >= 60) {
            divisor = candidate;
            counter = 0;
            if (divisor > 0)
                glog("vsync: display at about %.0f Hz, the game gets "
                     "every %d. vsync",
                     1000.0 / interval, divisor);
            else
                glog("vsync: display at about %.0f Hz, the game gets "
                     "vsyncs by elapsed time",
                     1000.0 / interval);
        }
    }
    if (divisor > 0) {
        if (++counter < divisor) return false;
        counter = 0;
        return true;
    }
    acc = std::min(acc + std::min(dt, 100.0), kPeriodMs * 1.5);
    if (acc < kPeriodMs * 0.5) return false;
    acc -= kPeriodMs;
    return true;
}

/* Forward declarations (defined below, after the frame-stats code). */
inline bool MapPacingPass();
inline void DynMeshOnSwap();

/* Vsync JNI hook. The function's prologue is PC-relative
 * (push {r7,lr}; mov r7,sp; ldr r0,[pc,#0x38]; movs r1,#1), so the
 * verbatim trampoline cannot be used: BuildVSyncTrampoline replays
 * the prologue with the PC-relative load replaced by an absolute load
 * of the same literal slot, then continues at fn+8. */
typedef void (*VSyncFn)(JNIEnv *, jobject);
static VSyncFn g_fs_vsync_tramp = nullptr;

inline uintptr_t BuildVSyncTrampoline(uintptr_t fn_even)
{
    uint16_t ldr_hw = *(volatile uint16_t *)(fn_even + 4);  // 0x480e
    if ((ldr_hw & 0xff00u) != 0x4800u) return 0;
    uint32_t lit_off = (ldr_hw & 0xffu) * 4;
    uintptr_t lit_addr = ((fn_even + 8 + 3) & ~3u) + lit_off;
    uint8_t *t = AllocWritable(24);
    if (!t) return 0;
    uint16_t *h = (uint16_t *)t;
    /* Layout (t is page-aligned, so all addresses below are 0 mod 4):
     *   +0x00 push {r7,lr} | +0x02 mov r7,sp
     *   +0x04 ldr.w r0,[pc,#8]  -> literal at +0x10 (PC=+0x08, +8)
     *   +0x08 ldr r0,[r0]       (the literal slot's value)
     *   +0x0a movs r1,#1
     *   +0x0c ldr.w pc,[pc,#4]  -> literal at +0x14 (PC=+0x10, +4)
     *   +0x10 lit_addr (address of the original literal slot)
     *   +0x14 fn_even+8 | 1 (return address)
     * NOTE (coordinator fix, 2026-12-10): the first draft had the first
     * ldr.w with imm #4 (literal at +0x0c) and the second with imm #0
     * (literal at +0x10) — the +0x0c literal collided with the second
     * instruction and the return address at +0x14 was never read. The
     * immediates and literal offsets above are the corrected ones. */
    h[0] = 0xB580;  // push {r7, lr}
    h[1] = 0x466F;  // mov r7, sp
    h[2] = 0xF8DF;
    h[3] = 0x0008;  // ldr.w r0, [pc, #8] -> literal at +0x10
    h[4] = 0x6800;  // ldr r0, [r0]  (the literal slot's value)
    h[5] = 0x2101;  // movs r1, #1
    h[6] = 0xF8DF;
    h[7] = 0xF004;  // ldr.w pc, [pc, #4] -> literal at +0x14
    *(uint32_t *)(t + 0x10) = (uint32_t)lit_addr;
    *(uint32_t *)(t + 0x14) = (uint32_t)((fn_even + 8) | 1u);
    SealExec(t, 24);
    return (uintptr_t)t | 1u;
}

static void FsVSyncHook(JNIEnv *env, jobject thiz)
{
    bool tick = FsPassVsyncAt60Hz();
    bool pass = tick && MapPacingPass();
    FsOnVsync(pass, tick);
    if (g_fs_vsync_tramp) g_fs_vsync_tramp(env, thiz);
}

inline void FsInstallVSyncHook();  // uses MapPacingPass, defined below

typedef int (*SwapFn)(void *, void *);
static SwapFn g_fs_real_swap = nullptr;

static int FsSwapHook(void *dpy, void *surf)
{
    int r = g_fs_real_swap ? g_fs_real_swap(dpy, surf) : 0;
    FsOnSwap();
    DynMeshOnSwap();
    return r;
}

inline void FsInstallSwapHook()
{
    void *h = dlopen("libEGL.so", RTLD_NOW);
    if (h) g_fs_real_swap = (SwapFn)dlsym(h, "eglSwapBuffers");
    if (!g_fs_real_swap)
        g_fs_real_swap = (SwapFn)dlsym(RTLD_DEFAULT, "eglSwapBuffers");
    if (!g_fs_real_swap) {
        glog("frame stats: eglSwapBuffers nao encontrado, swap nao "
             "contado");
        return;
    }
    HookGotImport(0x2a18ac4, (uintptr_t)&FsSwapHook,
                  "frame stats: eglSwapBuffers");
}

/* ------------------------------------------------------------------ */
/* Lens flare (lensflare_trace.cpp)                                    */
/* ------------------------------------------------------------------ */

constexpr uint32_t kLfGotRayHit = 0x29e3cc4;
constexpr uint32_t kLfSrcHidden = 0x14;
constexpr uint32_t kLfSrcSprites = 0x2c;
constexpr uint32_t kLfHitEntity = 0x18;
constexpr uint32_t kLfHitFraction = 0x1c;
constexpr float kLfHitLimit = 0.99999f;
constexpr int kLfMaxLines = 400;

typedef void (*LfShootFn)(uint32_t, uint32_t, uint32_t, uint32_t);
typedef void (*LfRayHitFn)(uint32_t, uint32_t, uint32_t);
typedef uint32_t (*LfEntityOfFn)(uint32_t);
typedef void (*LfGetEntityNameFn)(std::string *, uint32_t);

static uintptr_t g_lf_shoot_tramp = 0;
static uintptr_t g_lf_ray_hit_orig = 0;
static LfEntityOfFn g_lf_entity_of = nullptr;
static LfGetEntityNameFn g_lf_entity_name = nullptr;

enum LfState { kLfShown = 0, kLfBlocked = 1, kLfBehind = 2 };
struct LfSource {
    LfState shown_state = kLfShown;
    LfState last_raw = kLfShown;
    uint32_t ignored = 0;
};
static std::unordered_map<uint32_t, LfSource> g_lf_sources;
static thread_local uint32_t tl_lf_hit_entity = 0;
static thread_local float tl_lf_hit_fraction = 0.0f;
static thread_local bool tl_lf_hit = false;
static int g_lf_lines = 0;

inline std::string LfEntityName(uint32_t entity)
{
    if (!entity || !g_lf_entity_name) return "?";
    std::string s;
    g_lf_entity_name(&s, entity);
    return s.empty() ? "?" : s;
}

static void LfRayHitHook(uint32_t a0, uint32_t hit, uint32_t hidden)
{
    ((LfRayHitFn)g_lf_ray_hit_orig)(a0, hit, hidden);
    tl_lf_hit = true;
    tl_lf_hit_entity = *(volatile uint32_t *)(hit + kLfHitEntity);
    uint32_t f = *(volatile uint32_t *)(hit + kLfHitFraction);
    memcpy(&tl_lf_hit_fraction, &f, 4);
}

inline void LfLog(uint32_t src, LfState state, uint32_t ignored)
{
    if (!kLensFlareTrace || g_lf_lines >= kLfMaxLines) return;
    uint32_t sprites =
        (*(volatile uint32_t *)(src + kLfSrcSprites + 4) -
         *(volatile uint32_t *)(src + kLfSrcSprites)) /
        0x18;
    std::string name =
        g_lf_entity_of ? LfEntityName(g_lf_entity_of(src)) : "?";
    char extra[64] = "";
    if (ignored)
        snprintf(extra, sizeof(extra),
                 " (%u one-frame changes ignored before)", ignored);
    if (state == kLfShown) {
        glog("lens flare: \"%s\" (%u sprites) shown%s", name.c_str(),
             sprites, extra);
    } else if (state == kLfBlocked) {
        glog("lens flare: \"%s\" (%u sprites) hidden, the ray to the "
             "camera hits \"%s\" at %.3f of the way%s",
             name.c_str(), sprites,
             LfEntityName(tl_lf_hit_entity).c_str(), tl_lf_hit_fraction,
             extra);
    } else {
        glog("lens flare: \"%s\" (%u sprites) hidden, behind the "
             "camera%s",
             name.c_str(), sprites, extra);
    }
    if (++g_lf_lines == kLfMaxLines)
        glog("lens flare: more changes are not logged");
}

static void LfShootRayToCamHook(uint32_t sys, uint32_t src,
                                uint32_t cam_pos, uint32_t camera)
{
    tl_lf_hit = false;
    tl_lf_hit_entity = 0;
    ((LfShootFn)g_lf_shoot_tramp)(sys, src, cam_pos, camera);
    bool hidden = (*(volatile uint16_t *)(src + kLfSrcHidden) & 0xff) != 0;
    bool blocked = hidden && tl_lf_hit &&
                   tl_lf_hit_fraction <= kLfHitLimit;
    LfState raw = !hidden ? kLfShown : blocked ? kLfBlocked : kLfBehind;
    auto it = g_lf_sources.find(src);
    if (it == g_lf_sources.end()) {
        LfSource s;
        s.shown_state = raw;
        s.last_raw = raw;
        g_lf_sources.emplace(src, s);
        LfLog(src, raw, 0);
        return;
    }
    LfSource &s = it->second;
    LfState out = raw;
    if (kLensFlareSteady && raw != kLfBehind &&
        raw != s.shown_state && s.shown_state != kLfBehind &&
        raw != s.last_raw) {
        out = s.shown_state;
        ++s.ignored;
        uint8_t byte = out == kLfShown ? 0 : 1;
        uint16_t cur = *(volatile uint16_t *)(src + kLfSrcHidden);
        *(volatile uint16_t *)(src + kLfSrcHidden) =
            (uint16_t)((cur & 0xff00) | byte);
    }
    s.last_raw = raw;
    if (out != s.shown_state) {
        s.shown_state = out;
        LfLog(src, out, s.ignored);
        s.ignored = 0;
    }
}

/* ------------------------------------------------------------------ */
/* Map pacing (map_pacing.cpp) — flag off, returns immediately.        */
/* ------------------------------------------------------------------ */

static std::atomic<int64_t> g_map_ms{-100000};
static bool g_map_logged_on = false;

inline int64_t MapNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

static void MapUpdateProbe(uint32_t /*self*/, uint32_t /*arg*/)
{
    if (!g_map_logged_on) {
        g_map_logged_on = true;
        glog("map pacing: galaxy map shown, it runs at a steady 30 fps");
    }
    g_map_ms.store(MapNowMs(), std::memory_order_relaxed);
}

inline bool MapPacingPass()
{
    if (!kMapSteady30Fps) return true;
    static bool skip_next = false;
    if (MapNowMs() - g_map_ms.load(std::memory_order_relaxed) > 250) {
        skip_next = false;
        return true;
    }
    skip_next = !skip_next;
    return !skip_next;
}

inline void FsInstallVSyncHook()
{
    uintptr_t fn = resolve_sym2(
        "Java_com_dsfishlabs_ae3_NativeHandler_"
        "nativeNotifyVSyncHappened") &
                   ~1u;
    static const uint16_t kPrologue[4] = {0xb580, 0x466f, 0x480e, 0x2101};
    if (!fn || (fn & 3) || !Expect(fn, kPrologue, 4)) {
        glog("frame stats: nativeNotifyVSyncHappened not as expected, "
             "vsyncs counted from the step hook");
        return;
    }
    uintptr_t tramp = BuildVSyncTrampoline(fn);
    if (!tramp) {
        glog("frame stats: nativeNotifyVSyncHappened not as expected, "
             "vsyncs counted from the step hook");
        return;
    }
    g_fs_vsync_tramp = (VSyncFn)tramp;
    if (!install_hook_stub(fn, (uintptr_t)&FsVSyncHook,
                           "frame stats: vsync")) {
        g_fs_vsync_tramp = nullptr;
        return;
    }
    glog("frame stats: vsync counted from "
         "nativeNotifyVSyncHappened");
}

/* ------------------------------------------------------------------ */
/* Touch trace (touch_trace.cpp) — diagnostics only.                   */
/* ------------------------------------------------------------------ */

static int g_touch_lines = 0;
static int g_touch_moves[10] = {};
constexpr int kTouchMaxLines = 600;

inline bool TouchWanted()
{
    return kTouchTrace || TutorialTraceActive();
}

inline bool TouchBudget() { return g_touch_lines++ < kTouchMaxLines; }

/* HandleTouchInput's 5th argument (y) is on the stack; the naked
 * thunk reads it ([sp+24]: the pre-hook trampoline pushed 24 bytes)
 * and passes it to the C helper. */
__attribute__((naked)) static void TouchProbeThunk()
{
    __asm__ volatile(
        "push {r4, lr}\n"
        "ldr r4, [sp, #32]\n" /* y (entry sp+24) */
        "sub sp, sp, #8\n"
        "str r4, [sp]\n" /* 5th arg */
        "bl p116c_touch_probe\n"
        "add sp, sp, #8\n"
        "pop {r4, pc}\n");
}

/* setPositionToScrollPercentage: the caller lr is passed by the naked
 * thunk ([sp+4]: the pre-hook trampoline pushed r4,lr). */
__attribute__((naked)) static void ScrollProbeThunk()
{
    __asm__ volatile(
        "ldr r3, [sp, #4]\n" /* caller lr */
        "b p116c_scroll_probe\n");
}

/* ------------------------------------------------------------------ */
/* DynMesh trace (dynmesh_trace.cpp) — flag off, returns immediately.  */
/* ------------------------------------------------------------------ */

constexpr int kDmMaxDetail = 60;

static std::atomic<uint32_t> g_dm_uploads{0}, g_dm_produced{0};
static std::atomic<uint32_t> g_dm_early{0}, g_dm_now{0}, g_dm_late{0};
static std::atomic<int> g_dm_upload_tid{0}, g_dm_produce_tid{0};
static std::atomic<int> g_dm_late_logged{0};
static std::mutex g_dm_tid_mutex;
static std::vector<int> g_dm_upload_tids;
static std::mutex g_dm_mutex;
struct DmFrame {
    uint32_t uploads, produced;
};
static std::vector<DmFrame> g_dm_frames;
static DmFrame g_dm_hist[3]{};
static int g_dm_detail = 0;
static int g_dm_pending_detail = -1;
static uint64_t g_dm_frame_no = 0;
static int64_t g_dm_last_summary_ms = 0;
static uint32_t g_dm_typical = 0;

inline int64_t DmNowMs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 +
           ts.tv_nsec / 1000000;
}

static void DmUploadProbe(uint32_t renderer, uint32_t handle)
{
    g_dm_uploads.fetch_add(1, std::memory_order_relaxed);
    int tid = gettid();
    if (!g_dm_upload_tid.load(std::memory_order_relaxed))
        g_dm_upload_tid.store(tid);
    {
        std::lock_guard<std::mutex> lock(g_dm_tid_mutex);
        if (std::find(g_dm_upload_tids.begin(), g_dm_upload_tids.end(),
                      tid) == g_dm_upload_tids.end() &&
            g_dm_upload_tids.size() < 8) {
            g_dm_upload_tids.push_back(tid);
            glog("dyn mesh: uploads also run on thread %d", tid);
        }
    }
    if (!renderer || !handle) return;
    uint32_t frame = *(volatile uint32_t *)(handle + 0xc),
             drawing = *(volatile uint32_t *)(renderer + 0xac);
    if (frame > drawing) {
        g_dm_early.fetch_add(1, std::memory_order_relaxed);
    } else if (frame == drawing) {
        g_dm_now.fetch_add(1, std::memory_order_relaxed);
    } else {
        g_dm_late.fetch_add(1, std::memory_order_relaxed);
        if (g_dm_late_logged.fetch_add(1) < 40)
            glog("dyn mesh: data for frame %u arrived when frame %u is "
                 "next to draw (thread %d): dropped by the game",
                 frame, drawing, tid);
    }
}

static void DmProduceProbe(uint32_t /*self*/)
{
    g_dm_produced.fetch_add(1, std::memory_order_relaxed);
    if (!g_dm_produce_tid.load(std::memory_order_relaxed))
        g_dm_produce_tid.store(gettid());
}

inline bool DmShort(const DmFrame &f)
{
    return g_dm_typical >= 4 && f.uploads * 4 < g_dm_typical * 3;
}

inline void DmSummary(int64_t now)  // g_dm_mutex held
{
    g_dm_last_summary_ms = now;
    if (g_dm_frames.empty()) return;
    std::vector<uint32_t> up, pr;
    for (const DmFrame &f : g_dm_frames) {
        up.push_back(f.uploads);
        pr.push_back(f.produced);
    }
    std::sort(up.begin(), up.end());
    std::sort(pr.begin(), pr.end());
    uint32_t median = up[up.size() / 2];
    uint32_t shorts = 0, none_produced = 0, zero_up = 0;
    for (const DmFrame &f : g_dm_frames) {
        if (g_dm_typical >= 4 && f.uploads * 4 < g_dm_typical * 3)
            ++shorts;
        if (f.produced == 0) ++none_produced;
        if (f.uploads == 0) ++zero_up;
    }
    glog("dyn mesh: %zu frames | uploads per frame min %u, median %u, "
         "max %u; %u frames short (<75%% of %u), %u with none | meshes "
         "made per frame min %u, median %u, max %u; %u frames with none "
         "made | upload thread %d, game thread %d | uploads for a later "
         "frame %u, for the next frame %u, too late (dropped) %u",
         g_dm_frames.size(), up.front(), median, up.back(), shorts,
         g_dm_typical, zero_up, pr.front(), pr[pr.size() / 2], pr.back(),
         none_produced, g_dm_upload_tid.load(),
         g_dm_produce_tid.load(), g_dm_early.exchange(0),
         g_dm_now.exchange(0), g_dm_late.exchange(0));
    if (median >= 4) g_dm_typical = median;
    g_dm_frames.clear();
}

inline void DynMeshOnSwap()
{
    if (!kDynMeshTrace) return;
    DmFrame f{g_dm_uploads.exchange(0), g_dm_produced.exchange(0)};
    std::lock_guard<std::mutex> lock(g_dm_mutex);
    ++g_dm_frame_no;
    g_dm_frames.push_back(f);
    if (g_dm_pending_detail >= 0) {
        glog("dyn mesh: short frame %llu: uploads %u (frame before %u, "
             "after %u), meshes made %u (before %u, after %u)",
             (unsigned long long)(g_dm_frame_no - 1), g_dm_hist[0].uploads,
             g_dm_hist[1].uploads, f.uploads, g_dm_hist[0].produced,
             g_dm_hist[1].produced, f.produced);
        g_dm_pending_detail = -1;
    }
    if (DmShort(f) && g_dm_detail < kDmMaxDetail) {
        g_dm_pending_detail = 1;
        if (++g_dm_detail == kDmMaxDetail)
            glog("dyn mesh: more short frames are only counted");
    }
    g_dm_hist[2] = g_dm_hist[1];
    g_dm_hist[1] = g_dm_hist[0];
    g_dm_hist[0] = f;
    int64_t now = DmNowMs();
    if (!g_dm_last_summary_ms) g_dm_last_summary_ms = now;
    if (now - g_dm_last_summary_ms >= 10000) DmSummary(now);
}

}  // namespace bc

/* extern "C" helpers called by the naked touch thunks. */
extern "C" void p116c_touch_probe(uint32_t mgr, int id, int action,
                                  int x, int y)
{
    (void)mgr;
    int slot = id >= 0 && id < 10 ? id : 9;
    if (action == 2) {
        bc::g_touch_moves[slot]++;
        return;
    }
    if (!bc::TouchWanted() || !bc::TouchBudget()) {
        bc::g_touch_moves[slot] = 0;
        return;
    }
    if (action == 0)
        glog("touch: id %d down at %d,%d", id, x, y);
    else if (action == 1)
        glog("touch: id %d up at %d,%d after %d moves", id, x, y,
             bc::g_touch_moves[slot]);
    else
        glog("touch: id %d action %d at %d,%d", id, action, x, y);
    bc::g_touch_moves[slot] = 0;
}

extern "C" void p116c_scroll_probe(uint32_t list, uint32_t x_bits,
                                   uint32_t y_bits, uint32_t caller_lr)
{
    if (!bc::TouchWanted() || bc::g_touch_lines >= bc::kTouchMaxLines)
        return;
    char where[160];
    bc::Describe(caller_lr & ~1u, where, sizeof(where));
    if (strstr(where, "GalaxyMap")) return;
    bc::g_touch_lines++;
    float x, y;
    memcpy(&x, &x_bits, 4);
    memcpy(&y, &y_bits, 4);
    glog("touch: scroll list %08x set to %.2f / %.2f by %s", list, x, y,
         where);
}

/* ------------------------------------------------------------------ */
/* Install functions (called by run_installs() in loader_p116.cpp,    */
/* in the bridge's order).                                             */
/* ------------------------------------------------------------------ */

void InstallTutorialTrace()
{
    using namespace bc;
    g_tut_error_ne =
        (ErrorNeFn)resolve_sym2("_ZNK7network5ErrorneERKS0_");
    g_tut_error_none = resolve_sym2("_ZN7network5Error5kNoneE");
    TutInstallLogFeed();
    static const uint16_t kStart[4] = {0xe92d, 0x43f0, 0xaf03, 0xb089};
    static const uint16_t kFinish[4] = {0xb5f0, 0xaf03, 0xb085, 0x4604};
    static const uint16_t kEmit[4] = {0xe92d, 0x47f0, 0xaf03, 0xb084};
    static const uint16_t kSetLast[4] = {0xe92d, 0x41f0, 0xaf03, 0xb088};
    g_tut_start_tramp = (StartTutFn)TutWrap(
        resolve_sym2("_ZN16LocalDataManager13startTutorialEj") & ~1u,
        kStart, (uintptr_t)&StartTutorialHook, "trace::startTutorial");
    g_tut_finish_tramp = (StartTutFn)TutWrap(
        resolve_sym2("_ZN16LocalDataManager14finishTutorialEj") & ~1u,
        kFinish, (uintptr_t)&FinishTutorialHook,
        "trace::finishTutorial");
    g_tut_emit_error_tramp = (EmitErrorFn)TutWrap(
        resolve_sym2(
            "_ZN17PlayerDataManager9emitErrorERKNSt6__ndk112basic_"
            "stringIcNS0_11char_traitsIcEENS0_9allocatorIcEEEERKN7network5"
            "ErrorE") &
            ~1u,
        kEmit, (uintptr_t)&EmitErrorHook, "trace::emitError");
    g_tut_set_last_error_tramp = (SetLastErrorFn)TutWrap(
        resolve_sym2(
            "_ZN11progression13ServiceBroker12setLastErrorENSt6__ndk112"
            "basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKS7_") &
            ~1u,
        kSetLast, (uintptr_t)&SetLastErrorHook, "trace::setLastError");
    if (kTutorialTrace) {
        static const uint16_t kSetInactive[4] = {0xe92d, 0x4ff0, 0xaf03,
                                                 0xb0e3};
        g_tut_set_inactive_tramp = (SetInactiveFn)TutWrap(
            resolve_sym2("_ZN3GUI8BaseItem11setInactiveEbb") & ~1u,
            kSetInactive, (uintptr_t)&SetInactiveThunk,
            "trace::setInactive");
        static const uint16_t kReg[4] = {0xb5b0, 0xaf02, 0xb082, 0x4605};
        TutProbe(resolve_sym2(
                     "_ZN3GUI14ParentMediator21registerChildMediatorEPNS_"
                     "13ChildMediatorE") &
                     ~1u,
                 kReg, 4, 8, (uintptr_t)&ScreenOpenedProbe,
                 "trace::registerChildMediator");
        static const uint16_t kUnreg[4] = {0xe92d, 0x41f0, 0xaf03,
                                           0x4605};
        TutProbe(resolve_sym2(
                     "_ZN3GUI14ParentMediator23unregisterChildMediatorEPNS_"
                     "13ChildMediatorE") &
                     ~1u,
                 kUnreg, 4, 8, (uintptr_t)&ScreenClosedProbe,
                 "trace::unregisterChildMediator");
    }
    if (kTutorialTrace || kMapBackFallback) {
        g_tut_get_star_item = (GetStarItemFn)resolve_sym2(
            "_ZN3GUI15GalaxyMap3DView11getStarItemERKN2ae6SymbolE");
        static const uint16_t kBack[5] = {0xe92d, 0x43f0, 0xaf03, 0xf5ad,
                                          0x7d41};
        if (TutProbe(resolve_sym2(
                         "_ZN3GUI19GalaxyMap3DMediator16handleBackButtonEb") &
                         ~1u,
                     kBack, 5, 10, (uintptr_t)&MapBackProbe,
                     "map::GalaxyMap3DMediator::handleBackButton") &&
            kMapBackFallback)
            glog("map: back button closes the map when the focused "
                 "system is not on it");
        static const uint16_t kOpened[4] = {0xb5f0, 0xaf03, 0xb0d5,
                                            0x4604};
        TutProbe(resolve_sym2(
                     "_ZN3GUI19GalaxyMap3DMediator19onScreenConstructedEv") &
                     ~1u,
                 kOpened, 4, 8, (uintptr_t)&MapOpenedProbe,
                 "map::GalaxyMap3DMediator::onScreenConstructed");
        if (kMapBackFallback) {
            uintptr_t fn = resolve_sym2(
                "_ZN3GUI19GalaxyMap3DMediator10setUIStateENS_10GM_UIStateE") &
                           ~1u;
            static const uint16_t kState[4] = {0xe92d, 0x41f0, 0xaf03,
                                               0xb084};
            if (fn && check_hook(fn, kState, 4, 0) == 1) {
                g_tut_set_ui_state_tramp =
                    (SetUiStateFn)make_trampoline(fn, 8);
                uintptr_t skip = make_prehook_trampoline_skip(
                    fn, (uintptr_t)&MapStateThunk, 1);
                if (g_tut_set_ui_state_tramp && skip)
                    install_hook_stub(
                        fn, skip,
                        "map::GalaxyMap3DMediator::setUIState");
            } else {
                glog("tutorial trace: "
                     "map::GalaxyMap3DMediator::setUIState not hooked "
                     "(unexpected code)");
            }
        }
    }
    glog("tutorial trace: installed%s",
         kTutorialTrace ? " (with screen, map back and touch details)"
                        : "");
}

void InstallHangarTrace()
{
    using namespace bc;
    g_hangar_entity_prefab = (GetEntityPrefabFn)resolve_sym2(
        "_ZN3GUI18HangarAssetManager17getEntityPrefabIdERN2ae3ecs6EntityE");
    static const uint16_t kCreate[4] = {0xe92d, 0x41f0, 0xaf03, 0xb0fe};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI18HangarAssetManager23createAssetController3DEN2"
                    "ae6SymbolE") &
                    ~1u,
                kCreate, 4, 8, (uintptr_t)&HangarCreateController,
                "trace::hangarCreate3D");
    static const uint16_t kLoad[5] = {0xe92d, 0x41f0, 0xaf03, 0xf5ad,
                                      0x7d22};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D18loadAssetAsynchronENS_"
                    "9EntityKeyE") &
                    ~1u,
                kLoad, 5, 10, (uintptr_t)&HangarLoadAsset,
                "trace::hangarLoad3D");
    static const uint16_t kMgrLoaded[4] = {0xe92d, 0x4ff0, 0xaf03, 0xb0d1};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI18HangarAssetManager17onAsynchronLoad3DEPN2ae3ecs"
                    "6EntityENS1_6SymbolE") &
                    ~1u,
                kMgrLoaded, 4, 8, (uintptr_t)&HangarManagerLoaded,
                "trace::hangarLoaded3D");
    static const uint16_t kCtlLoaded[4] = {0xe92d, 0x41f0, 0xaf03, 0xb0aa};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D17onAsynchronLoad3DEPN2"
                    "ae3ecs6EntityE") &
                    ~1u,
                kCtlLoaded, 4, 8, (uintptr_t)&HangarControllerLoaded,
                "trace::hangarSlotLoaded3D");
    static const uint16_t kAnchor[4] = {0xe92d, 0x41f0, 0xaf03, 0xb0d2};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D11setAnchor3DERN2ae3ecs"
                    "6EntityE") &
                    ~1u,
                kAnchor, 4, 8, (uintptr_t)&HangarSetAnchor,
                "trace::hangarAnchor3D");
    static const uint16_t kMgrPrep[4] = {0xe92d, 0x47f0, 0xaf03, 0xb0e6};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI18HangarAssetManager17prepareLoadNext3DEjN17Avai"
                    "labilityState4EnumERKNSt6__ndk112basic_stringIcNS3_11ch"
                    "ar_traitsIcEENS3_9allocatorIcEEEEfbN3ECS8RaceType4EnumE"
                    "N5boost8optionalI13ShipEquipmentEEN2ae6SymbolE") &
                    ~1u,
                kMgrPrep, 4, 8, (uintptr_t)&HangarManagerPrepareThunk,
                "trace::hangarAsk3D");
    static const uint16_t kCtlPrep[5] = {0xe92d, 0x4ff0, 0xaf03, 0xf5ad,
                                         0x7d23};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D17prepareLoadNext3DENS_"
                    "9EntityKeyEN17AvailabilityState4EnumERKNSt6__ndk112bas"
                    "ic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEEfb"
                    "N3ECS8RaceType4EnumEN5boost8optionalI13ShipEquipmentEE") &
                    ~1u,
                kCtlPrep, 5, 10, (uintptr_t)&HangarSlotPrepare,
                "trace::hangarNext3D");
    static const uint16_t kShows[5] = {0xe92d, 0x47f0, 0xaf03, 0xf5ad,
                                       0x6d9e};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D14setAssetLoadedENS_9En"
                    "tityKeyEPN2ae3ecs6EntityE") &
                    ~1u,
                kShows, 5, 10, (uintptr_t)&HangarSlotShows,
                "trace::hangarShows3D");
    static const uint16_t kFadeIn[4] = {0xe92d, 0x47f0, 0xaf03, 0xb084};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D13triggerFadeInEPN2ae3e"
                    "cs6EntityE") &
                    ~1u,
                kFadeIn, 4, 8, (uintptr_t)&HangarSlotFadeIn,
                "trace::hangarFadeIn3D");
    /* v9 — the hangar freeze (v8 phone test, wave1_23_qakf.log):
     * triggerFadeIn returns 0 whenever VfxProxy::switchShipShader
     * fails, so setAssetLoaded returns 0 and update() retries at
     * frame rate forever; the slot never settles (no colour, no
     * GuiUpdateMessage 0x58, no transform attach) and the hangar UI
     * freezes. The dissolve shader is cosmetic; the completion is
     * what the slot needs. NOP the `bne` after the switchShipShader
     * result check (fn+0x72: cmp r0,#1 at +0x70, bne +0x72), so the
     * fade-in runs its full success path (hover, [this+0x60] /
     * [this+0x70], sound) even when the shader switch fails, and
     * setAssetLoaded completes. The success path is safe without
     * the shader: dissolveValueSet/dissolve are null-safe (the
     * VfxProxy returns early when the VfxController is null) and
     * the remaining steps do not depend on the shader. */
    uintptr_t fadein = resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D13triggerFadeInEPN2ae3e"
                    "cs6EntityE") &
                    ~1u;
    static const uint16_t kFadeInFrom[2] = {0x2801, 0xd144};
    static const uint16_t kFadeInTo[2] = {0x2801, 0xbf00};
    if (fadein && Patch(fadein + 0x70, kFadeInFrom, kFadeInTo, 2))
        glog("hangar: fade-in completes even when the ship shader "
             "switch fails (v9 fix)");
    else
        glog("hangar: fade-in shader check not as expected, the slot "
             "may keep retrying");
    static const uint16_t kFadeOut[4] = {0xe92d, 0x41f0, 0xaf03, 0xb0d4};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D14triggerFadeOutEv") &
                    ~1u,
                kFadeOut, 4, 8, (uintptr_t)&HangarSlotFadeOut,
                "trace::hangarFadeOut3D");
    static const uint16_t kWeapons[5] = {0xb5d0, 0xaf02, 0x4604, 0xf894,
                                         0x0078};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D15onWeaponsLoadedEv") &
                    ~1u,
                kWeapons, 5, 10, (uintptr_t)&HangarSlotWeapons,
                "trace::hangarWeapons3D");
    static const uint16_t kUnload[4] = {0xb5b0, 0xaf02, 0xb084, 0x4604};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D6unloadEv") &
                    ~1u,
                kUnload, 4, 8, (uintptr_t)&HangarSlotUnload,
                "trace::hangarUnload3D");
    glog("hangar trace: installed");
}

void InstallLoreImages()
{
    using namespace bc;
    if (!kLocalLoreImages) return;
    uintptr_t open = resolve_sym2(
        "_ZN3GUI25LoreScreenCategoryHandler11openElementEPK15LoreElementData") &
                     ~1u;
    uintptr_t path = resolve_sym2(
        "_ZN3GUI9LoreProxy15createImagePathERKNSt6__ndk112basic_stringIcNS1_"
        "11char_traitsIcEENS1_9allocatorIcEEEE") &
                     ~1u;
    uintptr_t dir = resolve_sym2(
        "_ZN3GUI5Image22loadImageFromDirectoryERKNSt6__ndk112basic_stringIc"
        "NS1_11char_traitsIcEENS1_9allocatorIcEEEEi") &
                    ~1u;
    // openElement+0x10e: blx LoreProxy::createImageUrl
    // openElement+0x11a: blx Image::loadImageFromUrl
    uintptr_t call_url = open + 0x10e, call_load = open + 0x11a;
    static const uint16_t kBlx[2] = {0xf45a, 0xea1a};
    if (!open || !path || !dir || !Expect(call_url, kBlx, 2) ||
        !Expect(call_load, kBlx, 2)) {
        glog("lore: openElement not as expected, lore pictures stay "
             "online-only");
        return;
    }
    if (!WriteBl(call_url, path) || !WriteBl(call_load, dir)) {
        glog("lore: lore picture calls out of range");
        return;
    }
    glog("lore: pictures load from /loreimages in the game data (put "
         "them in the mods folder)");
}

void InstallMissionDifficulty()
{
    using namespace bc;
    uintptr_t update = resolve_sym2(
        "_ZN17GameDirectorAtoms17InitializeMission6updateEf") &
                       ~1u;
    uintptr_t init = resolve_sym2(
        "_ZN17MissionController17initializeMissionERK24MissionInstantiationData") &
                     ~1u;
    uintptr_t set_int = resolve_sym2(
        "_ZN21MissionIntegerManager6setIntERKNSt6__ndk112basic_stringIcNS0_"
        "11char_traitsIcEENS0_9allocatorIcEEEEi");
    uintptr_t site = update + kMdCallSite;
    static const uint16_t kSite[5] = {0xf105, 0x0050, 0x4631, 0xf04f,
                                      0x32ff};
    static const uint16_t kInit[5] = {0xe92d, 0x43f0, 0xaf03, 0xf5ad,
                                      0x7d4f};
    if (!update || !init || !set_int || (site & 3) || (init & 3) ||
        !Expect(site, kSite, 5) || !Expect(init, kInit, 5)) {
        glog("mission difficulty: unexpected code, not installed");
        return;
    }
    g_md_set_int = (MdSetIntFn)set_int;
    uintptr_t probe =
        make_prehook_trampoline(init, 10, (uintptr_t)&MdInitializeProbe);
    if (!probe) return;
    // Stub for the setInt call: push {lr}; ldr.w ip,[thunk]; blx ip;
    // pop {lr}; ldr.w pc,[setInt].
    uint8_t *stub = AllocWritable(32);
    if (!stub) return;
    uint16_t *code = (uint16_t *)stub;
    code[0] = 0xb500;
    code[1] = 0xf8df;
    code[2] = 0xc00c;
    code[3] = 0x47e0;
    code[4] = 0xf85d;
    code[5] = 0xeb04;
    code[6] = 0xf8df;
    code[7] = 0xf004;
    *(uint32_t *)(stub + 16) =
        (uint32_t)((uintptr_t)&MdSetArgumentsThunk | 1u);
    *(uint32_t *)(stub + 20) = (uint32_t)(set_int | 1u);
    SealExec(stub, 32);
    // Call site (14 bytes): ldr.w ip,[pc,#4]; blx ip; b.n resume;
    // .word stub|1; nop
    uint16_t patch[7] = {0xF8DF, 0xC004, 0x47E0, 0xE002, 0, 0, 0xBF00};
    uint32_t stub_addr = (uint32_t)((uintptr_t)stub | 1u);
    memcpy(patch + 4, &stub_addr, 4);
    patch_write(site, patch, 14);
    if (!install_hook_stub(init, probe,
                           "difficulty::initializeMission"))
        return;
    glog("mission difficulty: premium mission scripts get the mission's "
         "difficulty (__difficulty__)");
}

void InstallFlightTweaks()
{
    using namespace bc;
    if (!kBrakeCamera) {
        uintptr_t fn = resolve_sym2(
            "_ZN3ECS23CameraThirdPersonSystem8applyFovERN2ae3ecs6EntityEPNS_"
            "26CameraThirdPersonComponentEf") &
                       ~1u;
        // slow branch: vldr s2, [r6, #84] (fov_min) ->
        // vldr s2, [r6, #80] (fov)
        static const uint16_t kFovFrom[2] = {0xed96, 0x1a15};
        static const uint16_t kFovTo[2] = {0xed96, 0x1a14};
        static const uint16_t kPrologue[4] = {0xe92d, 0x4ff0, 0xaf03,
                                              0xb081};
        bool fov = fn && Patch(fn + 0xf2, kFovFrom, kFovTo, 2);
        bool probe = fov && ProbeThumb(fn, kPrologue, 4, 8,
                                       (uintptr_t)&BrakeCameraProbe);
        if (probe)
            glog("flight: camera keeps the normal flight distance when "
                 "the ship slows down (x%.2f, boost unchanged)",
                 kBrakeCameraDistance);
        else
            glog("flight: brake camera not changed (unexpected code)");
    }
    if (kSwitchTurnResponse) {
        uintptr_t fn = resolve_sym2(
            "_ZNK3ECS14SteeringSystem14updateSteeringERNS_17SteeringComponentE") &
                       ~1u;
        static const uint16_t kCheck[2] = {0xed91, 0x6a3a};
        static const uint16_t kFrom[4] = {0xd002, 0xed92, 0x0a0f, 0xe00a};
        static const uint16_t kTo[4] = {0xeeb3, 0x0a0f, 0xe00b, 0xbf00};
        if (fn && Expect(fn + 0xf6, kCheck, 2) &&
            Patch(fn + 0xd8, kFrom, kTo, 4))
            glog("flight: turns follow the stick at once (as on Switch)");
        else
            glog("flight: turn response not changed (unexpected code)");
    }
    if (kSteeringBrakeFactor > 1.0f) {
        uintptr_t fn = resolve_sym2(
            "_ZN3ECS17SteeringComponent23relativeAngularVelocityERKN3glm6det"
            "ail5tvec3IfEE") &
                       ~1u;
        static const uint16_t kPrologue[4] = {0xeebf, 0x3a00, 0xed91,
                                              0x0a00};
        if (fn && ProbeThumb(fn, kPrologue, 4, 8,
                             (uintptr_t)&SteeringBrakeProbe))
            glog("flight: turns slow down %.1fx faster when the stick is "
                 "released or reversed",
                 kSteeringBrakeFactor);
        else
            glog("flight: steering brake not changed (unexpected code)");
    }
    if (kTouchSteeringExponent > 0.0f) {
        g_fl_touch_cfg = (GetTouchCfgFn)resolve_sym2(
            "_ZNK15InputController18getTouchControlCfgEv");
        uintptr_t fn = resolve_sym2(
            "_ZN15InputController21updateTouchControlCfgEv") &
                       ~1u;
        // push {r4-r7,lr}; add r7,sp,#12; sub sp,#0x44; mov r4,r0
        // (8 bytes); ldr r0,[r6,#0x2c] at +0x34
        static const uint16_t kCheck[3] = {0x6af0, 0xf8c5, 0x00f4};
        static const uint16_t kPrologue[4] = {0xb5f0, 0xaf03, 0xb091,
                                              0x4604};
        if (!fn || !g_fl_touch_cfg || !Expect(fn + 0x34, kCheck, 3) ||
            !ProbeThumb(fn, kPrologue, 4, 8,
                        (uintptr_t)&TouchCfgProbe))
            glog("flight: touch steering exponent not changed "
                 "(unexpected code)");
    }
}

void InstallHangarReturn()
{
    using namespace bc;
    if (!kShipCustomizeButton) HangarHideCustomizeButton();
    if (kShipRingPictureFix) HangarFixRingPictures();
    if (kShipInfoAfterMission) return;
    uintptr_t fn = resolve_sym2(
        "_ZN3GUI20HangarParentMediator19openInitialMediatorEv") &
                   ~1u;
    // +0x6c: ldr r1,[r6,#0x50]; ldr r1,[r1,#0x44]; cmp r1,#1;
    // bne +0x7c -> ... b +0x7c (always the main hangar)
    uintptr_t a = fn + 0x72;
    if (fn && *(volatile uint16_t *)(fn + 0x6c) == 0x6d31 &&
        *(volatile uint16_t *)(fn + 0x6e) == 0x6c49 &&
        *(volatile uint16_t *)(fn + 0x70) == 0x2901 &&
        (*(volatile uint16_t *)a == 0xd13e ||
         *(volatile uint16_t *)a == 0xe03e)) {
        uint16_t v = 0xe03e;
        patch_write(a, &v, 2);
        glog("hangar: returns to the main hangar after a mission");
    } else {
        glog("hangar: return screen not changed (unexpected code)");
    }
}

void InstallBackgroundIdle()
{
    using namespace bc;
    if (!kBackgroundIdle || kBackgroundIdleMs <= 0) return;
    uintptr_t run = resolve_sym2(
        "_ZN2ae3app22AndroidApplicationImpl3runEv") &
                    ~1u;
    uintptr_t site = run + 0x4c8;
    // ldr.w r0,[r10,#0x48]; movw r5,#0xa0a1 | movt r5,#0xa0a0 (stays)
    static const uint16_t kMoved[6] = {0xf8da, 0x0048, 0xf24a,
                                       0x05a1, 0xf2ca, 0x05a0};
    bool ok = run && !(site & 3);
    for (unsigned i = 0; ok && i < 6; i++)
        ok = *(volatile uint16_t *)(site + 2 * i) == kMoved[i];
    if (!ok) {
        glog("background: AndroidApplicationImpl::run not as expected, "
             "the loop keeps spinning while paused");
        return;
    }
    uintptr_t stub = make_prehook_trampoline(
        site, 8, (uintptr_t)&BgLoopProbeThunk);
    if (!stub) return;
    if (!install_hook_stub(site, stub, "background::loopProbe")) return;
    glog("background: the game loop rests %d ms per round while the "
         "game is paused",
         kBackgroundIdleMs);
}

void InstallUiUnchanged()
{
    using namespace bc;
    if (!kSkipUnchangedUiMatrix) return;
    uintptr_t set2d = resolve_sym2(
        "_ZN9Scaleform6Render8TreeNode9SetMatrixERKNS0_9Matrix2x4IfEE");
    uintptr_t set3d = resolve_sym2(
        "_ZN9Scaleform6Render8TreeNode11SetMatrix3DERKNS0_9Matrix3x4IfEE");
    // push {r4,r5,r11,lr}; mov r5,r1; mov r1,#1; mov r4,r0
    static const uint32_t k2d[4] = {0xe92d4830, 0xe1a05001, 0xe3a01001,
                                    0xe1a04000};
    // push {r4,r5,r6,lr}; mov r6,r1; mov r4,r0
    static const uint32_t k3d[3] = {0xe92d4070, 0xe1a06001, 0xe1a04000};
    if (!set2d || !set3d || (set2d & 3) || (set3d & 3)) {
        glog("ui: Scaleform TreeNode::SetMatrix not found, unchanged");
        return;
    }
    g_ui_set_matrix_tramp = install_hook_arm(
        set2d, k2d, 4, (uintptr_t)&UiSetMatrixHook,
        "ui::TreeNode::SetMatrix");
    g_ui_set_matrix_3d_tramp = install_hook_arm(
        set3d, k3d, 3, (uintptr_t)&UiSetMatrix3DHook,
        "ui::TreeNode::SetMatrix3D");
    if (!g_ui_set_matrix_tramp || !g_ui_set_matrix_3d_tramp)
        glog("ui: unexpected Scaleform code (2D %s, 3D %s)",
             g_ui_set_matrix_tramp ? "ok" : "not hooked",
             g_ui_set_matrix_3d_tramp ? "ok" : "not hooked");
    else
        glog("ui: interface elements moved to where they already are "
             "no longer count as changed");
}

void InstallFlashPatches()
{
    using namespace bc;
    if (!kScrollListDragFix) return;
    int ok = 0;
    for (int i = 0; i < kFlashPatchCount; i++) {
        FlashBytes &b = g_flash_bytes[i];
        uint8_t rep[kFlashMaxLen];
        b.len = FlashHex(g_flash_patches[i].find, b.find);
        if (FlashHex(g_flash_patches[i].replace, rep) != b.len ||
            !b.len) {
            glog("flash patch: %s has a bad replacement, skipped",
                 g_flash_patches[i].name);
            b.len = 0;
            continue;
        }
        memcpy(b.replace, rep, b.len);
        ok++;
    }
    g_flash_ready = ok > 0;
    if (g_flash_ready) {
        void *h = dlopen("libz.so", RTLD_NOW);
        if (h) g_real_inflate = (InflateFn)dlsym(h, "inflate");
        if (!g_real_inflate)
            g_real_inflate =
                (InflateFn)dlsym(RTLD_DEFAULT, "inflate");
        if (g_real_inflate) {
            HookGotImport(0x2a054dc, (uintptr_t)&InflateHook,
                          "flash: inflate");
            void *hr = h ? dlsym(h, "inflateReset") : nullptr;
            if (hr) {
                g_real_inflate_reset = (InflateResetFn)hr;
                HookGotImport(0x2a3b67c, (uintptr_t)&InflateResetHook,
                              "flash: inflateReset");
            }
            void *he = h ? dlsym(h, "inflateEnd") : nullptr;
            if (he) {
                g_real_inflate_end = (InflateEndFn)he;
                HookGotImport(0x2a054e0, (uintptr_t)&InflateEndHook,
                              "flash: inflateEnd");
            }
        } else {
            glog("flash patch: inflate nao encontrado, as correcoes nao "
                 "serao aplicadas");
            g_flash_ready = false;
        }
    }
    glog("flash patch: %d interface fix(es) applied when the menus load",
         ok);
}

void InstallFrameStats()
{
    using namespace bc;
    uintptr_t step = resolve_sym2("_ZN2ae3app11Application4stepEv") & ~1u;
    // push.w {r4-r11,lr}; add r7,sp,#12; sub sp,#4 (8 bytes)
    static const uint16_t kStep[4] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
    if (!step || (step & 3) || !Expect(step, kStep, 4)) {
        glog("frame stats: Application::step not found, game updates "
             "are not timed");
        return;
    }
    if (!ProbeThumb(step, kStep, 4, 8, (uintptr_t)&FsStepProbe)) {
        glog("frame stats: Application::step not found, game updates "
             "are not timed");
        return;
    }
    glog("frame stats: installed (\"frames:\" lines every 10 s)");
    if (kSteadyFrameTime) {
        // push {r7,lr}; mov r7,sp; sub sp,#0x18; ldr r0,[pc,#0x58]
        uintptr_t now = resolve_sym2("_ZN2ae14getCurrentTimeEv") & ~1u;
        static const uint16_t kNow[4] = {0xb580, 0x466f, 0xb086, 0x4816};
        if (!now || (now & 3) || !Expect(now, kNow, 4)) {
            glog("frame stats: ae::getCurrentTime not as expected, "
                 "steady frame time is off");
        } else if (!install_hook_stub(now, (uintptr_t)&FsGetCurrentTimeHook,
                                      "time::ae::getCurrentTime")) {
            glog("frame stats: ae::getCurrentTime not as expected, "
                 "steady frame time is off");
        } else {
            glog("frame time: game updates advance by whole 60 Hz "
                 "frames");
            // renderSplit_: push.w {r4-r10,lr}; add r7,sp,#12;
            // vpush {d8}
            static const uint16_t kSplit[5] = {0xe92d, 0x47f0, 0xaf03,
                                               0xed2d, 0x8b02};
            // renderNonSplit_: push.w {r4-r11,lr}; add r7,sp,#12;
            // sub sp,#4
            static const uint16_t kNonSplit[4] = {0xe92d, 0x4ff0, 0xaf03,
                                                  0xb081};
            bool split = ProbeThumb(
                resolve_sym2(
                    "_ZN2ae6render13RenderManager12renderSplit_Ej") &
                    ~1u,
                kSplit, 5, 10, (uintptr_t)&FsRenderProbe);
            bool non_split = ProbeThumb(
                resolve_sym2(
                    "_ZN2ae6render13RenderManager15renderNonSplit_Ej") &
                    ~1u,
                kNonSplit, 4, 8, (uintptr_t)&FsRenderProbe);
            if (split && non_split)
                glog("frame time: animated textures follow the frame "
                     "clock");
            else
                glog("frame time: RenderManager::render not as expected, "
                     "animated textures use the wall clock");
        }
    }
    if (kForce30Fps) {
        // inactive (false): the game lib already forces the 60 fps path.
    }
    FsInstallVSyncHook();
    FsInstallSwapHook();
}

void InstallLensFlareTrace()
{
    using namespace bc;
    if (!kLensFlareTrace && !kLensFlareSteady) return;
    g_lf_entity_of = (LfEntityOfFn)resolve_sym2(
        "_ZNK2ae3ecs16DefaultComponentIN3ECS21LensFlareSourceSystemEE6entityEv");
    g_lf_entity_name = (LfGetEntityNameFn)resolve_sym2(
        "_ZN9GameUtils13getEntityNameERN2ae3ecs6EntityE");
    uintptr_t shoot = resolve_sym2(
        "_ZN3ECS21LensFlareSourceSystem13shootRayToCamERNS_24LensFlareSource"
        "ComponentERKN3glm6detail5tvec3IfEERN2ae3ecs15CameraComponentE") &
                      ~1u;
    uintptr_t ray_hit = resolve_sym2(
        "_ZN3ECS21LensFlareSourceSystem6rayHitERKN2ae3ecs24CollisionRayInters"
        "ectionEPb");
    // shootRayToCam: push.w {r4-r11,lr}; add r7,sp,#12; sub sp,#4
    static const uint16_t kShoot[4] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
    // rayHit: vldr s0,[pc,#24] (0.99999); movs r0,#0;
    // vldr s2,[r1,#28] (fraction)
    static const uint16_t kRayHit[5] = {0xed9f, 0x0a06, 0x2000, 0xed91,
                                        0x1a07};
    uintptr_t got = gofm(kLfGotRayHit);
    if (!shoot || (shoot & 3) || !Expect(shoot, kShoot, 4) || !ray_hit ||
        !Expect(ray_hit & ~1u, kRayHit, 5) ||
        *(volatile uint32_t *)got != (uint32_t)ray_hit) {
        glog("lens flares: not hooked (unexpected code)");
        return;
    }
    g_lf_shoot_tramp =
        WrapThumb(shoot, kShoot, (uintptr_t)&LfShootRayToCamHook);
    if (!g_lf_shoot_tramp) {
        glog("lens flares: not hooked (unexpected code)");
        return;
    }
    g_lf_ray_hit_orig = ray_hit;
    uintptr_t hook = (uintptr_t)&LfRayHitHook;
    patch_write(got, &hook, 4);
    glog("lens flares:%s%s",
         kLensFlareSteady ? " one-frame glare flicker ignored;" : "",
         kLensFlareTrace
             ? " \"lens flare:\" lines when a flare source is shown or "
               "hidden"
             : "");
}

void InstallMapPacing()
{
    using namespace bc;
    if (!kMapSteady30Fps) return;
    uintptr_t fn = resolve_sym2(
        "_ZN3GUI15GalaxyMap3DView11updateStateEfRKNS_10GM_UIStateE") &
                   ~1u;
    // push.w {r4-r11,lr}; add r7,sp,#12; sub sp,#4
    static const uint16_t kHead[4] = {0xe92d, 0x4ff0, 0xaf03, 0xb081};
    if (!fn || (fn & 3) || !Expect(fn, kHead, 4)) {
        glog("map pacing: GalaxyMap3DView::updateState not as expected, "
             "map runs at 60 fps");
        return;
    }
    if (!ProbeThumb(fn, kHead, 4, 8, (uintptr_t)&MapUpdateProbe))
        glog("map pacing: GalaxyMap3DView::updateState not as expected, "
             "map runs at 60 fps");
    else
        glog("map pacing: the galaxy map runs at a steady 30 fps");
}

void InstallTouchTrace()
{
    using namespace bc;
    if (!kTouchTrace && !kTutorialTrace) return;
    // push.w {r4-r10,lr}; add r7,sp,#12; sub sp,#8
    static const uint16_t kTouch[4] = {0xe92d, 0x47f0, 0xaf03, 0xb082};
    uintptr_t touch = resolve_sym2(
        "_ZN7gainput12InputManager16HandleTouchInputEiiii") &
                      ~1u;
    bool t = touch && ProbeThumb(touch, kTouch, 4, 8,
                                 (uintptr_t)&TouchProbeThunk);
    bool s = false;
    if (kTouchTrace) {
        // push {r4-r7,lr}; add r7,sp,#12; sub sp,#4; vpush {d8,d9}
        static const uint16_t kScroll[5] = {0xb5f0, 0xaf03, 0xb081,
                                            0xed2d, 0x8b04};
        uintptr_t scroll = resolve_sym2(
            "_ZN3GUI10ScrollList29setPositionToScrollPercentageEff") &
                           ~1u;
        s = scroll && ProbeThumb(scroll, kScroll, 5, 10,
                                 (uintptr_t)&ScrollProbeThunk);
    }
    glog("touch trace: touches %s%s, scroll list positions %s (at most "
         "%d lines)",
         t ? "logged" : "NOT hooked",
         kTouchTrace ? "" : " during tutorials",
         s ? "logged" : "not logged", kTouchMaxLines);
}

void InstallDynMeshTrace()
{
    using namespace bc;
    if (!kDynMeshTrace) return;
    // push.w {r4-r8,lr}; add r7,sp,#12; sub sp,#0x1e0
    static const uint16_t kCopy[4] = {0xe92d, 0x41f0, 0xaf03, 0xb0f8};
    // push.w {r4-r9,lr}; add r7,sp,#12; sub.w sp,sp,#0x314
    static const uint16_t kUnmap[5] = {0xe92d, 0x43f0, 0xaf03, 0xf5ad,
                                       0x7d45};
    uintptr_t copy = resolve_sym2(
        "_ZN2ae6render6opengl14OpenGlRenderer17copyDataToBuffer_EPNS0_"
        "18MappedBufferHandleE") &
                     ~1u;
    bool a = false;
    if (copy && ProbeThumb(copy, kCopy, 4, 8, (uintptr_t)&DmUploadProbe))
        a = true;
    else
        glog("dyn mesh trace: %s not hooked (unexpected code)",
             "dynmesh::copyDataToBuffer_");
    uintptr_t unmap = resolve_sym2(
        "_ZN2ae6render6opengl14OpenGlRenderer28unmapDynamicMeshVertexBufferE"
        "PNS0_18MappedBufferHandleEjRKNS_4AabbE") &
                      ~1u;
    bool b = false;
    if (unmap && ProbeThumb(unmap, kUnmap, 5, 10,
                            (uintptr_t)&DmProduceProbe))
        b = true;
    else
        glog("dyn mesh trace: %s not hooked (unexpected code)",
             "dynmesh::unmapDynamicMeshVertexBuffer");
    if (a || b)
        glog("dyn mesh trace: installed (\"dyn mesh:\" lines every 10 s)");
}
