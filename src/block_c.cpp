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
#include <deque>
#include <mutex>
#include <unordered_map>
#include <sys/time.h>
#include <sys/resource.h> /* v38.108 sonda espera: context switches thread */

namespace bc {

/* Bridge flags (bridge_features.h), kept exactly. */
constexpr bool kTutorialTrace = false; /* v38.107: traco tutorial/mapa/toque removido (funcional grandfather/mapa-fallback fica) */
constexpr bool kMapBackFallback = true;
constexpr bool kBrakeCamera = false;
constexpr float kBrakeCameraDistance = 1.0f;
constexpr bool kSwitchTurnResponse = true; /* v38.160: modo Switch continua padrao; selecao loader g_movimento */
constexpr bool kRisingMovement = false; /* v38.59: Rising desligado, decisao Joelmir voltar Switch */
constexpr float kSteeringBrakeFactor = 1.0f;
constexpr float kTouchSteeringExponent = 1.0f; /* v38.160: Switch/menos-lag 1.0; Original 3.0 em TouchCfgProbe */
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
/* v34-opengl-dialogo: TUTO_011 premium step uid (variant B content
 * since v32) and the one-shot grandfather flag: set when the start
 * hook finishes the step natively for a save that already killed
 * Tengs, consumed by the startLoadedTutorialStep hook so the script
 * (hub dialogues) is never enqueued for that completion. */
constexpr uint32_t kTutBossSystemUid = 40163740u;
static bool g_tut_grandfathered = false;
typedef void (*StartLoadedFn)(uint32_t);
static StartLoadedFn g_tut_start_loaded_tramp = nullptr;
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
    /* v34-opengl-dialogo grandfather: this save already killed Tengs,
     * so it lives after the point where the original guided flow
     * completed TUTO_011. Finish the step once through the native
     * finishTutorial (state 3 persisted, tutorials refreshed, same
     * setState 5->4 dance the start would have done) instead of
     * restarting it and replaying the informant/Tengs hub dialogues
     * on every hangar entry. The startLoaded hook below then skips
     * enqueueing the script for this completion, and the leftover
     * type-4 tutorial mission is deleted natively. Fail-closed: any
     * missing piece falls through to the normal start. */
    if (uid == kTutBossSystemUid && g_tut_finish_tramp &&
        g_tut_start_loaded_tramp && TutorialGrandfatherReady() &&
        TengsKilledInSave(dm)) {
        g_tut_grandfathered = true;
        g_tut_finish_tramp(dm, uid);
        TestGrantV23Observe(dm, "tutorial-finish"); GrantV137Observe(dm, "tutorial-finish");
        const bool failed = TutHasError(dm);
        glog("tutorial: finish %u%s (grandfather: Vh'arusTengs already "
             "killed in this save, TUTO_011 completed without dialogues)",
             uid, failed ? " -> failed" : "");
        if (!failed)
            TutorialGrandfatherDeleteMissions(dm);
        else
            g_tut_grandfathered = false;  // fail-open: script runs, retry next entry
        if (uid == g_tut_active) g_tut_active = 0;
        if (uid == g_p116_tutorial_active) g_p116_tutorial_active = 0;
        return;
    }
    g_tut_start_tramp(dm, uid);
    TestGrantV23Observe(dm, "tutorial-start"); GrantV137Observe(dm, "tutorial-start");
    bool failed = TutHasError(dm);
    glog("tutorial: start %u%s", uid, failed ? " -> failed" : "");
    if (!failed) {
        g_tut_active = uid;
        g_p116_tutorial_active = uid;  // v32 assert state
        g_tut_lines = 0;
    }
}

/* TutorialController::startLoadedTutorialStep: normally marks the
 * loaded step started and enqueues its script (startCurrentScript).
 * For the grandfathered TUTO_011 completion above the script must
 * not run at all — the dialogues are the bug — so skip the original
 * exactly once, only for that step (controller+0x98 is the loaded
 * step uid, written by loadScriptDataOfCurrentStep). Every other
 * step, and TUTO_011 in a save that has not killed Tengs, runs the
 * original unchanged. */
static void StartLoadedTutorialStepHook(uint32_t controller)
{
    if (g_tut_grandfathered && controller &&
        *(volatile uint32_t *)(controller + 0x98) == kTutBossSystemUid) {
        g_tut_grandfathered = false;
        glog("tutorial: grandfather skipped TUTO_011 script enqueue "
             "(no dialogues)");
        return;
    }
    g_tut_start_loaded_tramp(controller);
}

static void FinishTutorialHook(uint32_t dm, uint32_t uid)
{
    g_tut_finish_tramp(dm, uid);
    TestGrantV23Observe(dm, "tutorial-finish"); GrantV137Observe(dm, "tutorial-finish");
    glog("tutorial: finish %u%s", uid,
         TutHasError(dm) ? " -> failed" : "");
    if (uid == g_tut_active) g_tut_active = 0;
    if (uid == g_p116_tutorial_active) g_p116_tutorial_active = 0;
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

/* v32 map-open consistency assert (read-only): with the tutorial bit
 * 0x80 set, the 12-byte target triple must match an existing type-3
 * (tutorial) MissionData, fields [0]/[4]/[8] equal to the triple.
 * Anything else is the impossible state of v24-v29 (zero triple, or a
 * triple no tutorial mission matches) and is logged by name. This
 * never writes mediator or mission state and never touches the
 * native map filter; it only makes a broken state visible. */
static uintptr_t g_map_assert_get_proxy = 0, g_map_assert_missions = 0,
                 g_map_assert_release = 0, g_map_assert_dealloc = 0;
static void MapAssertConsistent(uint32_t m)
{
    const uint32_t bits = *(volatile uint32_t *)(m + 0x150);
    if (!(bits & 0x80)) return;
    const uint32_t tb = *(volatile uint32_t *)(m + 0x154),
                   te = *(volatile uint32_t *)(m + 0x158);
    if (!tb || te - tb != 12) {
        glog("map: ASSERT FAILED impossible state: tutorial %u active, "
             "bits %#x, target triple size %u (want 12)",
             g_tut_active, bits, tb ? te - tb : 0);
        return;
    }
    const uint32_t cur[3] = {*(volatile uint32_t *)tb,
                             *(volatile uint32_t *)(tb + 4),
                             *(volatile uint32_t *)(tb + 8)};
    if (!cur[0] && !cur[1] && !cur[2]) {
        glog("map: ASSERT FAILED impossible state: tutorial %u active, "
             "bits %#x, target triple [0 0 0]",
             g_tut_active, bits);
        return;
    }
    if (!g_map_assert_get_proxy || !g_map_assert_missions) {
        glog("map: ASSERT UNAVAILABLE tutorial %u triple [%u %u %u] "
             "(mission enumeration symbols unresolved)",
             g_tut_active, cur[0], cur[1], cur[2]);
        return;
    }
    using GetProxyFn = uintptr_t (*)(uintptr_t, uint32_t);
    using PlayerMissionsFn = void (*)(uint32_t *, uintptr_t);
    using ReleaseSharedFn = void (*)(uintptr_t);
    using DeallocateFn = void (*)(uint32_t *);
    const uintptr_t proxy = ((GetProxyFn)g_map_assert_get_proxy)(m, 1);
    if (!proxy) {
        glog("map: ASSERT FAILED impossible state: tutorial %u triple "
             "[%u %u %u], getIProxy(1) returned null",
             g_tut_active, cur[0], cur[1], cur[2]);
        return;
    }
    uint32_t vec[3] = {0, 0, 0};  // vector<shared_ptr<MissionData const>>
    ((PlayerMissionsFn)g_map_assert_missions)(vec, proxy);
    unsigned total = 0, type3 = 0;
    bool match = false;
    for (uint32_t p = vec[0]; p && p < vec[1] && total < 4096; p += 8) {
        const uint32_t mission = *(volatile uint32_t *)p;
        if (!mission) continue;
        total++;
        if (*(volatile uint32_t *)(mission + 0x1c) != 3) continue;
        type3++;
        if (*(volatile uint32_t *)mission == cur[0] &&
            *(volatile uint32_t *)(mission + 4) == cur[1] &&
            *(volatile uint32_t *)(mission + 8) == cur[2])
            match = true;
    }
    for (uint32_t p = vec[0]; p && p < vec[1]; p += 8) {
        const uint32_t control = *(volatile uint32_t *)(p + 4);
        if (control && g_map_assert_release)
            ((ReleaseSharedFn)g_map_assert_release)(control);
    }
    if (g_map_assert_dealloc) ((DeallocateFn)g_map_assert_dealloc)(vec);
    if (match)
        glog("map: assert ok: tutorial %u triple [%u %u %u] matches a "
             "type-3 mission (%u missions, %u type-3)",
             g_tut_active, cur[0], cur[1], cur[2], total, type3);
    else
        glog("map: ASSERT FAILED impossible state: tutorial %u triple "
             "[%u %u %u] matches no type-3 mission (%u missions, "
             "%u type-3)",
             g_tut_active, cur[0], cur[1], cur[2], total, type3);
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
    MapAssertConsistent(m);  // v32 read-only assert, after the log line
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



/* v38.89: limite de 60 tentativas no fade-in do hangar (substitui o
 * NOP imediato da v9). triggerFadeIn so devolve 0 quando
 * VfxProxy::switchShipShader devolve != 1 (provado no binario:
 * entidade nula ou proxy nulo devolvem 1 sem chamar o switch; o
 * unico caminho de retorno 0 e o bne em fn+0x72 apos o switch).
 * Envolvemos triggerFadeIn (identidade slot+entidade, log final) e
 * switchShipShader (contagem real de falhas; na 60a falha devolve
 * 1 forcado, para o caminho de sucesso original correr igual a
 * v38.88 e o hangar nao travar). Fora de um triggerFadeIn nosso o
 * switch passa intacto. Registo limitado (16), so valores
 * comparados, nenhum ponteiro guardado e desreferenciado entre
 * transicoes; reset em prepare/fade-out/unload/sucesso/forcado. */
constexpr int kFadeIn60Limit = 60;
constexpr int kFadeIn60Slots = 16;
struct FadeIn60Entry {
    uint32_t ctl = 0;
    uint32_t entity = 0;
    uint32_t seq = 0;
    int failures = 0;
    bool shown = false;
    bool used = false;
};
static FadeIn60Entry g_fadein60[kFadeIn60Slots];
static uint32_t g_fadein60_seq = 0;
struct FadeIn60Ctx {
    bool active = false;
    uint32_t ctl = 0;
    uint32_t entity = 0;
    bool switch_called = false;
    bool forced = false;
    int attempts = 0;
};
static FadeIn60Ctx g_fadein60_ctx;
typedef uint32_t (*HangarFadeInFn)(uint32_t, uint32_t);
typedef uint32_t (*HangarSwitchFn)(uint32_t, uint32_t, uint32_t);
static HangarFadeInFn g_fadein60_orig_fadein = nullptr;
static HangarSwitchFn g_fadein60_orig_switch = nullptr;
static uintptr_t g_fadein60_fn = 0;

inline FadeIn60Entry *FadeIn60Find(uint32_t ctl, uint32_t entity,
                                   bool create)
{
    FadeIn60Entry *free_slot = nullptr;
    FadeIn60Entry *oldest = nullptr;
    for (int i = 0; i < kFadeIn60Slots; i++) {
        FadeIn60Entry *e = &g_fadein60[i];
        if (e->used && e->ctl == ctl && e->entity == entity) return e;
        if (!e->used && !free_slot) free_slot = e;
        if (e->used && (!oldest || e->seq < oldest->seq)) oldest = e;
    }
    if (!create) return nullptr;
    FadeIn60Entry *e = free_slot ? free_slot : oldest;
    if (!e) return nullptr;
    e->ctl = ctl;
    e->entity = entity;
    e->seq = ++g_fadein60_seq;
    e->failures = 0;
    e->shown = false;
    e->used = true;
    return e;
}

inline void FadeIn60EraseCtl(uint32_t ctl)
{
    for (int i = 0; i < kFadeIn60Slots; i++)
        if (g_fadein60[i].used && g_fadein60[i].ctl == ctl)
            g_fadein60[i].used = false;
}

static uint32_t HangarSwitchShipShaderHook(uint32_t self, uint32_t handle,
                                           uint32_t state)
{
    uint32_t r = g_fadein60_orig_switch(self, handle, state);
    if (!g_fadein60_ctx.active) return r;
    g_fadein60_ctx.switch_called = true;
    FadeIn60Entry *e = FadeIn60Find(g_fadein60_ctx.ctl,
                                    g_fadein60_ctx.entity, true);
    if (!e) return r;
    if (r == 1) {
        g_fadein60_ctx.attempts = e->failures + 1;
        g_fadein60_ctx.forced = false;
        e->used = false;
        return 1;
    }
    e->failures++;
    e->seq = ++g_fadein60_seq;
    if (e->failures >= kFadeIn60Limit) {
        g_fadein60_ctx.attempts = kFadeIn60Limit;
        g_fadein60_ctx.forced = true;
        e->used = false;
        return 1;
    }
    return r;
}

static uint32_t HangarFadeIn60Hook(uint32_t ctl, uint32_t entity)
{
    g_fadein60_ctx.active = true;
    g_fadein60_ctx.ctl = ctl;
    g_fadein60_ctx.entity = entity;
    g_fadein60_ctx.switch_called = false;
    g_fadein60_ctx.forced = false;
    g_fadein60_ctx.attempts = 0;
    uint32_t r = g_fadein60_orig_fadein(ctl, entity);
    const bool called = g_fadein60_ctx.switch_called;
    const bool forced = g_fadein60_ctx.forced;
    const int attempts = g_fadein60_ctx.attempts;
    g_fadein60_ctx.active = false;
    if (called && r == 1) {
        if (forced)
            glog("hangar fadein60: slot 0x%x prefab %u forcado apos "
                 "60 tentativas (switch falhou sempre)",
                 ctl, HangarEntityPrefab(entity));
        else
            glog("hangar fadein60: slot 0x%x prefab %u sucesso "
                 "natural em %d tentativas",
                 ctl, HangarEntityPrefab(entity), attempts);
        return r;
    }
    if (!called && r == 1) {
        FadeIn60Entry *e = FadeIn60Find(ctl, entity, false);
        const int n = (e ? e->failures : 0) + 1;
        if (e) e->used = false;
        glog("hangar fadein60: slot 0x%x prefab %u completou sem "
             "switch em %d tentativas (entidade/proxy nulo)",
             ctl, HangarEntityPrefab(entity), n);
        return r;
    }
    if (!called && r != 1) {
        /* Impossivel pelo binario (retorno 0 so via switch); se
         * acontecer, conta e no limite cai para o NOP da v9. */
        FadeIn60Entry *e = FadeIn60Find(ctl, entity, true);
        if (e && ++e->failures >= kFadeIn60Limit) {
            static const uint16_t kFrom[2] = {0x2801, 0xd144};
            static const uint16_t kTo[2] = {0x2801, 0xbf00};
            e->used = false;
            if (g_fadein60_fn && Patch(g_fadein60_fn + 0x70, kFrom, kTo, 2)) {
                glog("hangar fadein60: slot 0x%x prefab %u forcado "
                     "apos 60 tentativas sem switch (fallback NOP v9)",
                     ctl, HangarEntityPrefab(entity));
                return g_fadein60_orig_fadein(ctl, entity);
            }
        }
    }
    return r;
}


/* v38.95 integracao (origem v38.90c isolada): preview da skin HONOR no modelo 3D bloqueado,
 * correcao do crash da v38.90.
 * Causa do crash v38.90 (log wave1_21_mqy6.log, 2 sessoes): a
 * lambda local de ShipSkinUpdateHandler::Impl::updateShipSkin em
 * 0x1269dd0 tem prologo b5b0 af02 b0aa 4944; o 4o halfword e
 * ldr r1,[pc,#0x110] (stack canary via GOT). O WrapThumb copiou o
 * prologo verbatim para o trampolim sem corrigir o PC-relativo:
 * o ldr leu lixo e crashou na primeira nave comum do hangar,
 * antes da HONOR. Gate novo: census_pcrel_v38_90c.py rejeita
 * qualquer wrap que copie instrucao PC-relativa/ADR/branch.
 * Correcao: NAO envolver a lambda. Redirecionar o unico call site
 * (BLX PLT em 0x1269d42, dentro de updateShipSkin; censo BL/BLX
 * ao PLT 0xe12c00 = 1 sitio) com um BL para um stub absoluto num
 * cave morto provado (0x123f384: 12 bytes zero entre o fim de
 * GalaxyMap3DMediator::setCameraController e onDestroyView, sem
 * relocs/branches/literais a apontar para la). O stub e so
 * ldr.w pc,[pc,#0] + endereco do hook: nao copia instrucao
 * nenhuma do original, nao toca registos/stack (r0=captura,
 * LR=retorno do BL). O hook chama a lambda original no endereco
 * original, intacta. BL direto ao loader e impossivel (fora do
 * alcance +-16MB); o cave esta a 0x2a9be do call site.
 * Objetivo preview-only limitado ao prefab 491151222: se o
 * original devolver 0, a entidade for a HONOR, o ShipData nao
 * estiver no estado 4 (estado que a lambda original exige para
 * devolver a equipada) e houver exatamente um skinpack,
 * devolvemos esse skinpack. O updateShipSkin original grava o
 * indice e marca a Customization por reaplicar; nao concede
 * posse, nao grava save, nao muda preco/stats. Qualquer
 * estrutura inesperada: sem patch, comportamento v38.94
 * (fail-closed). Log uma vez por entidade, registo limitado. */
constexpr uint32_t kHonorPrefab = 491151222u;
constexpr uint32_t kShipDataState = 0x3c;
constexpr uint32_t kShipDataSkins = 340; /* vector<ShipSkinData> */
constexpr uint32_t kShipSkinDataSize = 0x20;
constexpr uint32_t kHonorLambdaOff = 0x1269dd0;
constexpr uint32_t kHonorCallSiteOff = 0x1269d42;
constexpr uint32_t kHonorCaveOff = 0x123f384;
typedef uint32_t (*HonorSkinLambdaFn)(uint32_t);
typedef uint32_t (*FacadeInstanceFn)();
typedef uint32_t (*FacadeProxyHandlerFn)(uint32_t);
typedef uint32_t (*ProxyHandlerGetProxyFn)(uint32_t, uint32_t);
typedef uint32_t (*ShipProxyGetShipDataFn)(uint32_t, uint32_t);
static HonorSkinLambdaFn g_honor_orig_lambda = nullptr;
static FacadeInstanceFn g_honor_facade_instance = nullptr;
static FacadeProxyHandlerFn g_honor_facade_handler = nullptr;
static ProxyHandlerGetProxyFn g_honor_get_proxy = nullptr;
static ShipProxyGetShipDataFn g_honor_get_ship_data = nullptr;
static uint32_t g_honor_logged[8] = {};
static int g_honor_logged_n = 0;

static uint32_t HangarHonorPreviewHook(uint32_t capture)
{
    uint32_t r = g_honor_orig_lambda(capture);
    if (r || !capture || !g_hangar_entity_prefab ||
        !g_honor_facade_instance || !g_honor_facade_handler ||
        !g_honor_get_proxy || !g_honor_get_ship_data)
        return r;
    /* Captura da lambda (provada em updateShipSkin): [0]=Impl,
     * [1]=&entity. So lemos dentro desta chamada, sem guardar
     * ponteiros entre transicoes. */
    uint32_t entity_slot = *(volatile uint32_t *)(capture + 4);
    if (!entity_slot) return r;
    uint32_t entity = *(volatile uint32_t *)entity_slot;
    if (!entity || HangarEntityPrefab(entity) != kHonorPrefab)
        return r;
    uint32_t facade = g_honor_facade_instance();
    if (!facade) return r;
    uint32_t handler = g_honor_facade_handler(facade);
    if (!handler) return r;
    uint32_t ship_proxy = g_honor_get_proxy(handler, 2);
    if (!ship_proxy) return r;
    uint32_t ship_data = g_honor_get_ship_data(ship_proxy, kHonorPrefab);
    if (!ship_data) return r;
    if (*(volatile uint32_t *)(ship_data + kShipDataState) == 4)
        return r; /* possuida: comportamento original intacto */
    uint32_t skins_begin =
        *(volatile uint32_t *)(ship_data + kShipDataSkins);
    uint32_t skins_end =
        *(volatile uint32_t *)(ship_data + kShipDataSkins + 4);
    if (!skins_begin || skins_end != skins_begin + kShipSkinDataSize)
        return r; /* exige exatamente um skinpack */
    if (!*(volatile uint32_t *)skins_begin) return r; /* uid zero */
    bool logged = false;
    for (int i = 0; i < g_honor_logged_n; i++)
        if (g_honor_logged[i] == entity) logged = true;
    if (!logged && g_honor_logged_n < 8) {
        g_honor_logged[g_honor_logged_n++] = entity;
        glog("honor preview v38.95: prefab %u bloqueada sem equipada, "
             "skin unica uid %u selecionada so para o modelo 3D do "
             "hangar (sem posse/save)",
             kHonorPrefab, *(volatile uint32_t *)skins_begin);
    }
    /* v38.90c: a lambda original devolve o UID da skin (primeira
     * palavra do ShipSkinData), nao o endereco do elemento.
     * updateShipSkin procura o retorno no vetor skinpacks do
     * CustomizationComponent e so grava skinPackIndex/dirty se
     * encontrar; devolver skins_begin (v38.90b) nunca iguala o
     * UID, o indice ficava -1 e a pintura nao aplicava. */
    return *(volatile uint32_t *)skins_begin;
}

static void HangarSlotPrepare(uint32_t ctl, uint32_t key, uint32_t state)
{
    FadeIn60EraseCtl(ctl);
}


static void HangarSlotFadeOut(uint32_t ctl)
{
    FadeIn60EraseCtl(ctl);
}


static void HangarSlotUnload(uint32_t ctl)
{
    FadeIn60EraseCtl(ctl);
}

}  // namespace bc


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

/* v38.59 camera turbo mantida da v38.58 (decisao Joelmir
 * 2026-12-15): applyFov nativo (mesmo desenho Rising),
 * probe pre-original normaliza so campos FOV provados
 * comp+80/+84/+88 para valores explicitos camera atual
 * fov 1.1-1.2, fovMin 0.7, fovMax 1.75, fail-closed
 * fora das gamas conhecidas. DampingWhenBoosting e
 * cameraShakingStrength ficam nativos: GOF3 dampingBoost
 * 5-15 contem gama Rising 9-11 e tremor por classe ja
 * existe; offsets nao provados, nao inventar escrita. */
static void BoosterCameraProbe(uint32_t sys, uint32_t /*entity*/,
                               uint32_t cam, uint32_t factor_bits)
{
    if (!sys || !cam) return;
    {
        float fov = FlReadF(cam + 80);
        float fmin = FlReadF(cam + 84);
        float fmax = FlReadF(cam + 88);
        float nfov = fov, nfmin = fmin, nfmax = fmax;
        if (fov > 0.5f && fov < 1.1f) nfov = 1.1f;
        else if (fov > 1.2f && fov < 2.0f) nfov = 1.2f;
        if (fmin > 0.5f && fmin < 0.8f) nfmin = 0.7f;
        if (fmax > 1.4f && fmax < 2.0f) nfmax = 1.75f;
        if (nfov != fov) FlWriteF(cam + 80, nfov);
        if (nfmin != fmin) FlWriteF(cam + 84, nfmin);
        if (nfmax != fmax) FlWriteF(cam + 88, nfmax);
        static int cam_logged = 0;
        if (!cam_logged && (nfov != fov || nfmin != fmin || nfmax != fmax)) {
            cam_logged = 1;
            glog("flight: v38.59 camera turbo FOV %.2f->%.2f min %.2f->%.2f max %.2f->%.2f dampingBoost/tremor nativos",
                 fov, nfov, fmin, nfmin, fmax, nfmax);
        }
    }
    float factor;
    memcpy(&factor, &factor_bits, 4);
    static int logged = 0;
    static float last_factor = 0.0f;
    if (factor > 1.05f && logged < 4 && /* v38.123 flight teto4 */
        (factor - last_factor > 0.25f || last_factor <= 1.05f)) {
        ++logged;
        last_factor = factor;
        glog("flight: v38.59 camera turbo booster FOV velocidade "
             "factor=%.2f fov=%.2f min=%.2f max=%.2f (original "
             "applyFov, dampingBoost/tremor nativos)",
             factor, FlReadF(cam + 80), FlReadF(cam + 84),
             FlReadF(cam + 88));
    } else if (factor <= 1.05f) {
        last_factor = factor;
    }
}

typedef uint32_t (*GetTouchCfgFn)(uint32_t);
static GetTouchCfgFn g_fl_touch_cfg = nullptr;

static void TouchCfgProbe(uint32_t ctrl)
{
    static float logged = -1.0f;
    uint32_t cfg = g_fl_touch_cfg ? g_fl_touch_cfg(ctrl) : 0;
    if (!cfg) return;
    float want = (g_movimento == 0) ? 3.0f : kTouchSteeringExponent;
    uint32_t bits;
    memcpy(&bits, &want, 4);
    uint32_t old_bits = *(volatile uint32_t *)(cfg + kFlTouchExponent);
    *(volatile uint32_t *)(cfg + kFlTouchExponent) = bits;
    if (logged != want) {
        float old;
        memcpy(&old, &old_bits, 4);
        logged = want;
        glog("flight: v38.160 movimento=%s touch steering exponent %.2f (data %.2f) toque+gamepad-missao",
             MovimentoName(g_movimento), want, old);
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

/* v38.160 movimentacao selecionavel no menu loader:
 * reimplementacao fiel de ECS::SteeringSystem::updateSteering
 * (0x15503c8, 428B; mesma da meia-inercia v38.32/v38.55) com
 * UMA variavel: dt do bloco angular por modo guardado.
 * Original dt x1 (inercia ~1s), Original-menos-input-lag
 * dt x2 (meia-inercia ~0.5s), Switch dt=31.0 (patch bridge
 * v38.59, alvo num frame, padrao). Bloco linear, resolucao
 * de dt e clamp identicos ao nativo. Afecta todas as naves
 * com SteeringComponent, como nos modos historicos.
 * Expoente toque: Original 3.0, restantes 1.0 (TouchCfgProbe).
 * Camera turbo applyFov/damping/tremor intacta. */
constexpr uint32_t kFlSteerTargetLinear = 88;
constexpr uint32_t kFlSteerMaxLinearAccel = 280;
constexpr uint32_t kFlSteerLinear = 364;

static float MovimentoDt(uint32_t sys)
{
    uint32_t src = *(volatile uint32_t *)(sys + 0xc0);
    if (src) return FlReadF(src + 60);
    float dt = FlReadF(sys + 144);
    if (!(dt > 0.0f)) {
        uint32_t t = *(volatile uint32_t *)(sys + 8);
        t = *(volatile uint32_t *)(t + 0x5c);
        dt = FlReadF(t);
    }
    return dt;
}

static void MovimentoBlock(uint32_t comp, uint32_t target_off,
                           uint32_t accel_off, uint32_t cur_off,
                           float dt)
{
    for (uint32_t i = 0; i < 3; ++i) {
        float cur = FlReadF(comp + cur_off + 4 * i);
        float diff = FlReadF(comp + target_off + 4 * i) - cur;
        float limit = dt * FlReadF(comp + accel_off + 4 * i);
        if (diff < -limit) diff = -limit;
        if (diff > limit) diff = limit;
        FlWriteF(comp + cur_off + 4 * i, cur + diff);
    }
}

static void MovimentoUpdateSteering(uint32_t sys, uint32_t comp)
{
    float dt = MovimentoDt(sys);
    MovimentoBlock(comp, kFlSteerTargetLinear, kFlSteerMaxLinearAccel,
                   kFlSteerLinear, dt);
    float adt = (g_movimento == 0) ? dt
              : (g_movimento == 1) ? dt * 2.0f : 31.0f;
    MovimentoBlock(comp, kFlSteerTargetAngular,
                   kFlSteerMaxAngularAccel, kFlSteerAngular, adt);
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
    uint64_t call_no = g_ui_calls.fetch_add(1, std::memory_order_relaxed);
    if (skipped) g_ui_skipped.fetch_add(1, std::memory_order_relaxed);
    if (call_no % 1024 != 0) return; /* v38.64: relogio 1/1024 chamadas */
    auto now = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  now - g_ui_last_log)
                  .count();
    if (ms < 60000) return; /* v38.123 ui agregado 60s */
    g_ui_last_log = now;
    uint64_t calls = g_ui_calls.exchange(0),
             skips = g_ui_skipped.exchange(0);
    glog("ui: v38.123 agregado60s %llu matrix updates/s, %llu/s skipped (already in place)",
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
/* GL fence retirement (v33-opengl).                                   */
/*                                                                     */
/* The Scaleform renderer creates one glFenceSync per frame and       */
/* never deletes it (~50/s). On Adreno each live GLsync holds a       */
/* sync_file descriptor, so after roughly ten minutes the process     */
/* runs out of descriptors, the driver cannot create the next fence   */
/* and the screen freezes with no crash (DIAGNOSTICO-STUTTER.md).     */
/* The game does not import the sync functions: it takes them from    */
/* eglGetProcAddress, which it does import (R_ARM_JUMP_SLOT at GOT    */
/* 0x2a36f48; the lib is BIND_NOW, so the slot already holds the      */
/* real eglGetProcAddress when the loader runs). Redirecting that     */
/* one import lets us hand the game our own fence ids (monotonic,     */
/* never reused) while the real GLsync objects stay in a registry     */
/* here. On every new fence, registry entries older than 120 s that   */
/* have signalled are deleted for real, and entries older than 300 s  */
/* are deleted regardless; an entry created under a different EGL     */
/* context is never deleted from the current one (it waits in a       */
/* deferred queue until its context is current again). A fence the    */
/* game still names after retirement counts as signalled, and repeat  */
/* delete/wait calls are harmless no-ops.                             */
/* ------------------------------------------------------------------ */
namespace bc {

constexpr uint32_t kFenceGotEglGetProcAddress = 0x2a36f48;
constexpr int64_t kFenceRetireAgeMs = 10000; /* v38.64: sinalizada >10s (era 120s) */
constexpr int64_t kFenceForceAgeMs = 30000; /* v38.64: forcada >30s (era 300s) */
constexpr uintptr_t kFenceFirstId = 0x66000001u;

/* GL sync constants (GLES3), spelled out so the loader needs no GL
 * headers and no new DT_NEEDED: the real entry points are resolved
 * with dlopen/dlsym at install time. */
constexpr uint32_t kGlObjectType = 0x9112;
constexpr uint32_t kGlSyncCondition = 0x9113;
constexpr uint32_t kGlSyncStatus = 0x9114;
constexpr uint32_t kGlSyncFlags = 0x9115;
constexpr uint32_t kGlSyncFence = 0x9116;
constexpr uint32_t kGlSyncGpuCommandsComplete = 0x9117;
constexpr uint32_t kGlSignaled = 0x9119;
constexpr uint32_t kGlAlreadySignaled = 0x911a;
constexpr uint32_t kGlConditionSatisfied = 0x911c;
constexpr uint32_t kGlWaitFailed = 0x911d;

typedef void *(*FenceSyncFn)(uint32_t, uint32_t);
typedef void (*DeleteSyncFn)(void *);
typedef uint8_t (*IsSyncFn)(void *);
typedef uint32_t (*ClientWaitSyncFn)(void *, uint32_t, uint64_t);
typedef void (*WaitSyncFn)(void *, uint32_t, uint64_t);
typedef void (*GetSyncivFn)(void *, uint32_t, int32_t, int32_t *,
                            int32_t *);
typedef void *(*GetProcAddressFn)(const char *);
typedef void *(*GetCurrentContextFn)(void);

struct FenceRealFns {
    FenceSyncFn fence_sync = nullptr;
    DeleteSyncFn delete_sync = nullptr;
    IsSyncFn is_sync = nullptr;
    ClientWaitSyncFn client_wait_sync = nullptr;
    WaitSyncFn wait_sync = nullptr;
    GetSyncivFn get_synciv = nullptr;
    GetProcAddressFn get_proc_address = nullptr;
    GetCurrentContextFn get_current_context = nullptr;
};
static FenceRealFns g_fence_real;

struct FenceEntry {
    void *real_sync;
    int64_t created_ms;
    void *context;
};
static std::mutex g_fence_mutex;
static std::unordered_map<uintptr_t, FenceEntry> g_fences;
static std::deque<uintptr_t> g_fence_order;
static std::deque<uintptr_t> g_fence_deferred;
static uintptr_t g_fence_next_id = kFenceFirstId;
static uint64_t g_fences_created = 0;
static uint64_t g_fences_retired = 0;
static uint64_t g_fences_deleted_by_game = 0;

inline int64_t FenceNowMs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

inline void *FenceCurrentContext()
{
    return g_fence_real.get_current_context
               ? g_fence_real.get_current_context()
               : nullptr;
}

/* One retirement pass over a FIFO queue; g_fence_mutex held. Stops at
 * the first entry younger than the retire age (the queue is in
 * creation order) and at the first old entry that has not signalled
 * yet and is not old enough to force. Entries belonging to another
 * EGL context are moved to the deferred queue instead of being
 * deleted from the wrong context. */
inline void FenceRetireQueue(std::deque<uintptr_t> &queue, int64_t now,
                             void *context, bool defer_other_context)
{
    while (!queue.empty()) {
        uintptr_t id = queue.front();
        auto it = g_fences.find(id);
        if (it == g_fences.end()) {  // game already deleted it
            queue.pop_front();
            continue;
        }
        int64_t age = now - it->second.created_ms;
        if (age < kFenceRetireAgeMs) break;
        if (it->second.context != context) {
            if (!defer_other_context) break;
            g_fence_deferred.push_back(id);
            queue.pop_front();
            continue;
        }
        if (age < kFenceForceAgeMs) {
            uint32_t st = g_fence_real.client_wait_sync(
                it->second.real_sync, 0, 0);
            if (st != kGlAlreadySignaled &&
                st != kGlConditionSatisfied && st != kGlWaitFailed)
                break;  // not signalled yet; retry on the next fence
        }
        g_fence_real.delete_sync(it->second.real_sync);
        g_fences.erase(it);
        queue.pop_front();
        g_fences_retired++;
    }
}

inline void FenceRetireOld(int64_t now)  // g_fence_mutex held
{
    void *context = FenceCurrentContext();
    /* Deferred entries first: they only move when their own context
     * is current again. */
    if (!g_fence_deferred.empty()) {
        auto it = g_fences.find(g_fence_deferred.front());
        if (it == g_fences.end())
            g_fence_deferred.pop_front();
        else if (it->second.context == context)
            FenceRetireQueue(g_fence_deferred, now, context, false);
    }
    FenceRetireQueue(g_fence_order, now, context, true);
}

inline bool FenceIdWasIssued(uintptr_t id)  // g_fence_mutex held
{
    return id >= kFenceFirstId && id < g_fence_next_id;
}

inline void *FenceLookup(void *id)  // real GLsync or nullptr
{
    if (!id) return nullptr;
    std::lock_guard<std::mutex> lock(g_fence_mutex);
    auto it = g_fences.find(reinterpret_cast<uintptr_t>(id));
    return it == g_fences.end() ? nullptr : it->second.real_sync;
}

static void *FenceSyncHook(uint32_t condition, uint32_t flags)
{
    void *real_sync = g_fence_real.fence_sync(condition, flags);
    if (!real_sync) return nullptr;
    uint64_t created = 0, retired = 0, deleted = 0;
    size_t alive = 0;
    uintptr_t id;
    {
        std::lock_guard<std::mutex> lock(g_fence_mutex);
        int64_t now = FenceNowMs();
        FenceRetireOld(now);
        id = g_fence_next_id++;
        if (g_fence_next_id == 0) g_fence_next_id = kFenceFirstId;
        FenceEntry entry;
        entry.real_sync = real_sync;
        entry.created_ms = now;
        entry.context = FenceCurrentContext();
        g_fences[id] = entry;
        g_fence_order.push_back(id);
        created = ++g_fences_created;
        retired = g_fences_retired;
        deleted = g_fences_deleted_by_game;
        alive = g_fences.size();
    }
    if (created % 3000 == 0)
        glog("fences: %llu created, %llu retired, %llu deleted by "
             "game, %zu alive",
             (unsigned long long)created, (unsigned long long)retired,
             (unsigned long long)deleted, alive);
    return reinterpret_cast<void *>(id);
}

static void DeleteSyncHook(void *id)
{
    if (!id) return;
    void *real_sync = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_fence_mutex);
        auto it = g_fences.find(reinterpret_cast<uintptr_t>(id));
        if (it == g_fences.end()) return;  // repeat delete: harmless
        real_sync = it->second.real_sync;
        g_fences.erase(it);
        g_fences_deleted_by_game++;
    }
    g_fence_real.delete_sync(real_sync);
}

static uint8_t IsSyncHook(void *id)
{
    if (!id) return 0;
    void *real_sync = FenceLookup(id);
    if (real_sync) return g_fence_real.is_sync(real_sync);
    std::lock_guard<std::mutex> lock(g_fence_mutex);
    return FenceIdWasIssued(reinterpret_cast<uintptr_t>(id)) ? 1 : 0;
}

static uint32_t ClientWaitSyncHook(void *id, uint32_t flags,
                                   uint64_t timeout)
{
    void *real_sync = FenceLookup(id);
    if (real_sync)
        return g_fence_real.client_wait_sync(real_sync, flags, timeout);
    std::lock_guard<std::mutex> lock(g_fence_mutex);
    /* A retired fence counts as signalled; a foreign pointer fails
     * the wait instead of hanging. */
    return FenceIdWasIssued(reinterpret_cast<uintptr_t>(id))
               ? kGlAlreadySignaled
               : kGlWaitFailed;
}

static void WaitSyncHook(void *id, uint32_t flags, uint64_t timeout)
{
    void *real_sync = FenceLookup(id);
    if (real_sync) g_fence_real.wait_sync(real_sync, flags, timeout);
    /* Retired/unknown: nothing left to wait for. */
}

static void GetSyncivHook(void *id, uint32_t pname, int32_t buf_size,
                          int32_t *length, int32_t *values)
{
    void *real_sync = FenceLookup(id);
    if (real_sync) {
        g_fence_real.get_synciv(real_sync, pname, buf_size, length,
                                values);
        return;
    }
    bool issued;
    {
        std::lock_guard<std::mutex> lock(g_fence_mutex);
        issued = FenceIdWasIssued(reinterpret_cast<uintptr_t>(id));
    }
    int32_t v = 0;
    if (issued) {
        if (pname == kGlObjectType) v = (int32_t)kGlSyncFence;
        else if (pname == kGlSyncStatus) v = (int32_t)kGlSignaled;
        else if (pname == kGlSyncCondition)
            v = (int32_t)kGlSyncGpuCommandsComplete;
        else if (pname == kGlSyncFlags) v = 0;
    }
    if (buf_size > 0 && values) values[0] = v;
    if (length) *length = buf_size > 0 ? 1 : 0;
}

/* The redirected eglGetProcAddress: sync functions get our wrappers,
 * everything else is the driver's own pointer, untouched. */
static void *GetProcAddressHook(const char *name)
{
    void *real = g_fence_real.get_proc_address(name);
    if (!name || !real) return real;
    if (!strcmp(name, "glFenceSync")) {
        g_fence_real.fence_sync = (FenceSyncFn)real;
        return (void *)&FenceSyncHook;
    }
    if (!strcmp(name, "glDeleteSync")) {
        g_fence_real.delete_sync = (DeleteSyncFn)real;
        return (void *)&DeleteSyncHook;
    }
    if (!strcmp(name, "glIsSync")) {
        g_fence_real.is_sync = (IsSyncFn)real;
        return (void *)&IsSyncHook;
    }
    if (!strcmp(name, "glClientWaitSync")) {
        g_fence_real.client_wait_sync = (ClientWaitSyncFn)real;
        return (void *)&ClientWaitSyncHook;
    }
    if (!strcmp(name, "glWaitSync")) {
        g_fence_real.wait_sync = (WaitSyncFn)real;
        return (void *)&WaitSyncHook;
    }
    if (!strcmp(name, "glGetSynciv")) {
        g_fence_real.get_synciv = (GetSyncivFn)real;
        return (void *)&GetSyncivHook;
    }
    return real;
}

/* Snapshot for the "frames:" watchdog fields. */
inline void FenceStatsSnapshot(uint64_t *created, uint64_t *retired,
                               size_t *alive)
{
    std::lock_guard<std::mutex> lock(g_fence_mutex);
    *created = g_fences_created;
    *retired = g_fences_retired;
    *alive = g_fences.size();
}

/* v38.64: CountOpenFds removido: percorria ~7400 fds a cada 10s sob mutex. */
}  // namespace bc

/* Install the fence retirement redirect, fail-closed: every real
 * entry point is resolved and the GOT slot is verified to hold the
 * real eglGetProcAddress BEFORE anything is patched. Any failure
 * leaves the game exactly as it was and is named in the hook count. */
void InstallFenceRetirement()
{
    using namespace bc;
    g_hooks_expected++;
    void *egl = dlopen("libEGL.so", RTLD_NOW);
    void *gles = dlopen("libGLESv3.so", RTLD_NOW);
    if (!gles) gles = dlopen("libGLESv2.so", RTLD_NOW);
    FenceRealFns real;
    if (egl) {
        real.get_proc_address =
            (GetProcAddressFn)dlsym(egl, "eglGetProcAddress");
        real.get_current_context =
            (GetCurrentContextFn)dlsym(egl, "eglGetCurrentContext");
    }
    if (!real.get_proc_address)
        real.get_proc_address =
            (GetProcAddressFn)dlsym(RTLD_DEFAULT, "eglGetProcAddress");
    if (!real.get_current_context)
        real.get_current_context = (GetCurrentContextFn)dlsym(
            RTLD_DEFAULT, "eglGetCurrentContext");
    /* Prefer the driver's own proc addresses (what the game would
     * have received); fall back to the GLES library symbols. */
    if (real.get_proc_address) {
        real.fence_sync =
            (FenceSyncFn)real.get_proc_address("glFenceSync");
        real.delete_sync =
            (DeleteSyncFn)real.get_proc_address("glDeleteSync");
        real.is_sync = (IsSyncFn)real.get_proc_address("glIsSync");
        real.client_wait_sync = (ClientWaitSyncFn)real.get_proc_address(
            "glClientWaitSync");
        real.wait_sync =
            (WaitSyncFn)real.get_proc_address("glWaitSync");
        real.get_synciv =
            (GetSyncivFn)real.get_proc_address("glGetSynciv");
    }
    if (gles) {
        if (!real.fence_sync)
            real.fence_sync = (FenceSyncFn)dlsym(gles, "glFenceSync");
        if (!real.delete_sync)
            real.delete_sync = (DeleteSyncFn)dlsym(gles, "glDeleteSync");
        if (!real.is_sync)
            real.is_sync = (IsSyncFn)dlsym(gles, "glIsSync");
        if (!real.client_wait_sync)
            real.client_wait_sync =
                (ClientWaitSyncFn)dlsym(gles, "glClientWaitSync");
        if (!real.wait_sync)
            real.wait_sync = (WaitSyncFn)dlsym(gles, "glWaitSync");
        if (!real.get_synciv)
            real.get_synciv = (GetSyncivFn)dlsym(gles, "glGetSynciv");
    }
    uintptr_t slot = gofm(kFenceGotEglGetProcAddress);
    uint32_t slot_value = *(volatile uint32_t *)slot;
    if (!real.get_proc_address || !real.get_current_context ||
        !real.fence_sync || !real.delete_sync || !real.is_sync ||
        !real.client_wait_sync || !real.wait_sync || !real.get_synciv ||
        slot_value != (uint32_t)(uintptr_t)real.get_proc_address) {
        glog("fences: NOT installed (eglGetProcAddress slot 0x%08x, "
             "real 0x%08lx, sync fns %s%s%s%s%s%s, context %s); game "
             "keeps the driver's fences",
             slot_value,
             (unsigned long)(uintptr_t)real.get_proc_address,
             real.fence_sync ? "" : "glFenceSync ",
             real.delete_sync ? "" : "glDeleteSync ",
             real.is_sync ? "" : "glIsSync ",
             real.client_wait_sync ? "" : "glClientWaitSync ",
             real.wait_sync ? "" : "glWaitSync ",
             real.get_synciv ? "" : "glGetSynciv ",
             real.get_current_context ? "ok" : "missing");
        hook_failed("fences::eglGetProcAddress");
        return;
    }
    g_fence_real = real;
    HookGotImport(kFenceGotEglGetProcAddress,
                  (uintptr_t)&GetProcAddressHook,
                  "fences: eglGetProcAddress");
    g_hooks_installed++;
    glog("fences: v38.64 retirement installed (signalled fences deleted "
         "after 10 s, forced after 30 s, plateau ~600)");
}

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
    /* v38.66 histograma intervalos ms: <8,8-12,12-15,15-18,18-25,
     * 25-33.2,33.2-50,50-83,83-150,>150 (inclui transicoes). */
    unsigned hist[10] = {};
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
            int b = ms < 8 ? 0 : ms < 12 ? 1 : ms < 15 ? 2
                    : ms < 18 ? 3 : ms < 25 ? 4 : ms < 33.2 ? 5
                    : ms < 50 ? 6 : ms < 83 ? 7 : ms < 150 ? 8 : 9;
            hist[b]++;
        }
        last = now;
        count++;
    }
    void Reset()
    {
        count = long_count = 0;
        max_ms = 0.0;
        for (int i = 0; i < 10; i++) hist[i] = 0;
    }
};

/* v38.106 sonda frames (Joelmir: medir primeiro): duracao corpo
 * Application::step via wrap mesmo hook (hooks139), agregados
 * atomicos, zero log por step, linha frames 10s. Sem mudar
 * comportamento/relogio; custo 2 steady_clock/step declarado. */
static std::atomic<uint64_t> g_fs_stepdur_n{0}, g_fs_stepdur_sum_us{0};
static std::atomic<uint64_t> g_fs_stepdur_max_us{0};
static std::atomic<uint64_t> g_fs_stepdur_gt167{0}, g_fs_stepdur_gt25{0};
static std::atomic<uint64_t> g_fs_stepdur_gt33{0};
/* v38.108 sonda espera (corrige v38.107): log telefone provou swap
 * FORA do Application::step (semswap=n swaps=0) e combate pesado
 * parede20.8ms CPU thread5-9ms = espera/bloqueio dentro do passo,
 * nao CPU saturada. Qualidade0%/720p e subir qualidade nao muda
 * frame skip (Joelmir): nao cortar qualidade. Desenho novo, hooks
 * existentes step/render-probe/swap, sem hook novo, zero log/frame:
 * passo parede/cpu/espera(parede-cpu)+max+>4/>8ms; pre-render
 * (inicio passo->RenderManager renderSplit/NonSplit probe existente)
 * vs render (probe->fim passo), cada parede/cpu/espera; swap a parte
 * parede/cpu/espera+tid igual/diferente do passo; gaps fim-passo->
 * inicio-swap e fim-swap->inicio-passo; context switches voluntarios/
 * involuntarios da thread no passo (getrusage RUSAGE_THREAD). */
struct FsCpuAgg {
    std::atomic<uint64_t> n{0}, wall_sum{0}, cpu_sum{0}, wait_sum{0}, wait_max{0};
    std::atomic<uint64_t> wait_gt4{0}, wait_gt8{0};
    std::atomic<uint64_t> render_n{0}, pre_wall{0}, pre_cpu{0}, pre_wait{0};
    std::atomic<uint64_t> rend_wall{0}, rend_cpu{0}, rend_wait{0}, rend_wait_max{0};
    std::atomic<uint64_t> swap_n{0}, swap_wall{0}, swap_cpu{0}, swap_wait{0}, swap_max{0};
    std::atomic<uint64_t> swap_same_tid{0}, swap_diff_tid{0};
    std::atomic<uint64_t> gap_step_swap_n{0}, gap_step_swap_sum{0}, gap_step_swap_max{0};
    std::atomic<uint64_t> gap_swap_step_n{0}, gap_swap_step_sum{0}, gap_swap_step_max{0};
    std::atomic<uint64_t> ctx_vol{0}, ctx_invol{0};
    void Reset() {
        n.store(0); wall_sum.store(0); cpu_sum.store(0); wait_sum.store(0); wait_max.store(0);
        wait_gt4.store(0); wait_gt8.store(0);
        render_n.store(0); pre_wall.store(0); pre_cpu.store(0); pre_wait.store(0);
        rend_wall.store(0); rend_cpu.store(0); rend_wait.store(0); rend_wait_max.store(0);
        swap_n.store(0); swap_wall.store(0); swap_cpu.store(0); swap_wait.store(0); swap_max.store(0);
        swap_same_tid.store(0); swap_diff_tid.store(0);
        gap_step_swap_n.store(0); gap_step_swap_sum.store(0); gap_step_swap_max.store(0);
        gap_swap_step_n.store(0); gap_swap_step_sum.store(0); gap_swap_step_max.store(0);
        ctx_vol.store(0); ctx_invol.store(0);
    }
};
static FsCpuAgg g_fs_cpu;
inline uint64_t FsWallUs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
               FsClock::now().time_since_epoch()).count();
}
inline uint64_t FsThreadCpuUs()
{
    struct timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000);
}
inline void FsCpuMax(std::atomic<uint64_t> &a, uint64_t v)
{
    uint64_t cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}
inline void FsCtxSwitches(long *vol, long *invol)
{
    struct rusage ru;
    if (getrusage(RUSAGE_THREAD, &ru) != 0) { *vol = *invol = 0; return; }
    *vol = ru.ru_nvcsw; *invol = ru.ru_nivcsw;
}
static thread_local bool tl_fs_step_active = false;
static thread_local uint64_t tl_fs_step_wall0 = 0, tl_fs_step_cpu0 = 0;
static thread_local uint64_t tl_fs_render_wall = 0, tl_fs_render_cpu = 0;
static thread_local bool tl_fs_render_seen = false;
static thread_local long tl_fs_ctx_vol0 = 0, tl_fs_ctx_invol0 = 0;
static std::atomic<int> g_fs_step_tid{0};
static std::atomic<uint64_t> g_fs_last_step_end_wall{0};
static std::atomic<uint64_t> g_fs_last_swap_end_wall{0};
static uintptr_t g_fs_step_tramp = 0;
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
/* v38.72 relogio suave + sonda audio/eventos log-only; sem hooks shader. */
static float g_fs_rate_last = 0.0f;
static uint64_t g_fs_behind_n = 0;
static double g_fs_behind_sum = 0.0, g_fs_behind_max = 0.0;
static double g_fs_behind_last = 0.0;
static uint64_t g_fs_extra_n = 0, g_fs_smooth_n = 0;
static double g_fs_extra_sum = 0.0, g_fs_extra_min = 0.0;
static double g_fs_extra_max = 0.0;
static double g_fs_dt_sum = 0.0, g_fs_dt_min = 0.0, g_fs_dt_max = 0.0;
static unsigned g_fs_steps_since_swap = 0;
static unsigned g_fs_steps_per_swap[4] = {};
static unsigned g_fs_gap_resyncs = 0, g_fs_rate_invalid = 0;
static uint64_t g_fs_clamp_pos = 0, g_fs_clamp_neg = 0;
static unsigned g_fs_dt_hist[7] = {}; /* 0,1-15,16,17,18-33,34-66,>66 */
static uint64_t g_fs_prev_frame_time = 0;
static FsClock::time_point g_fs_last_step{};
/* v38.116 relogio adaptativo Vulkan: periodo real suavizado (EMA
 * sobe 1/8, desce 1/4), dt piso16.667 teto25ms. So liga com Vulkan
 * provado (prova-de-vida + swap total0 + fences criadas0); swap
 * aparecer desliga de vez na sessao. OpenGL/fallback: ramo antigo. */
static uint64_t g_fs_swap_total = 0;
static double g_fs_period_ema = kFsFrameMs;
static uint64_t g_fs_adapt_n = 0;
static int g_fs_adapt_log_pending = 0;
static int g_fs_adapt_tried = 0;
/* v38.135 fps120-sem-acelerar (sobre v38.133, NAO v38.134): a
 * v38.134 acelerou hangar/mapa/animacoes/icones/falas/cutscene
 * (piso dt16.667 ligado em passos rapidos fora da missao, mundo
 * ate 1.59x, hard95; log FPS120-TRANSICAO-LOG-V38.134). Desenho
 * novo, so fps>60, defeito Vulkan/60/16 intacto:
 * - dt base = periodo real suavizado EMA v38.133 clamp8.333-25;
 * - boost SO na janela de entrada de missao: sinal limpo
 *   p116_current_proto_type() (block_b: -1 fora de missao, >=1
 *   entre MissionService::start e finish/abort; leitura int sem
 *   deref, ja usado por spawn/portais). Transicao -1->>=1 arma
 *   janela de 2000ms de parede; renovacao SO gap>150ms com a
 *   janela ainda ativa; saida rapida media ultimos30 passos
 *   >90/s; proto<1 fecha a janela. Fora da janela aplicado=0
 *   (hangar/mapa/animacoes/icones/falas/cutscene velocidade
 *   v38.133 normal);
 * - na janela, dt segue o periodo real medio dos ultimos ~60
 *   passos (gaps de loading <=150ms amortizados no anel, clamp
 *   8.333-25) SO com behind>0; anel limpo ao armar e em gap>150
 *   (gap maior e ressync de loading, nao entra na media);
 * - teto de avanco: dt <= behind_pre+16.667, ou seja o relogio
 *   de jogo nunca passa mais de 16.667ms a frente da parede
 *   (mundo dt_total/parede <=1.02 em janelas >=~1.7s e no total
 *   dos cenarios da sim); extra de atraso teto 1% da base a
 *   fps>60 (antes 0.5ms fixo = +6%/passo a 120, recuperacao
 *   acelerada apos transicao);
 * - ressync sem perdao a fps>60: behind<-66.7 ja nao repoe o
 *   relogio (o teto de avanco impede la chegar); behind<-33
 *   desliga o boost ate behind>=0. Hard so behind>1000 (atraso
 *   enorme, evita recuperacao acelerada depois). */
extern "C" int p116_current_proto_type();  // v38.104 block_b
static double g_fs_ring60[60] = {};
static int g_fs_ring_head = 0, g_fs_ring_n = 0;
static double g_fs_ring_sum = 0.0;
static int g_fs_proto_prev = -1;
static double g_fs_boost_deadline = -1.0e18;
static int g_fs_boost_suspended = 0;
static uint64_t g_fs_boost_applied = 0;
/* v38.140 fps60-sem-acelerar (sobre v38.139 controle-sinal; log
 * wave1_8_6760 fps=60 teste=0 tela120Hz): em cena leve o motor
 * deu ate 1035 passos/10s com dt piso16.667 = mundo ate 1.73x
 * hangar/mapa, behind negativo perdoado por ressync hard. Nao era
 * 120 nem controle. Correcao, fps<=60 (30/45/60), dois
 * renderizadores (ramo adaptativo Vulkan e ramo OpenGL antigo):
 * - pacing por prazo tambem a 60 em MenuFpsPace (antes so
 *   30/45; a 60 confiava no present, que a 120Hz nao segura);
 * - teto de avanco igual ao v38.135: dt<=behind_pre+16.667,
 *   relogio nunca >16.667ms a frente da parede, mesmo se um
 *   passo escapar ao pacing (pausa a girar, spike);
 * - ressync sem perdao: hard so atraso>1000ms; behind negativo
 *   ja nao repoe o relogio na parede (teto impede la chegar).
 * Contador semacelerar60-teto na linha opengl-menu 10s. */
static uint64_t g_fs_advance_clamped60 = 0;
static void FsRingClear() { g_fs_ring_head = 0; g_fs_ring_n = 0; g_fs_ring_sum = 0.0; }
static void FsRingPush(double v) {
    if (g_fs_ring_n < 60) { g_fs_ring_sum += v; g_fs_ring_n++; }
    else g_fs_ring_sum += v - g_fs_ring60[g_fs_ring_head];
    g_fs_ring60[g_fs_ring_head] = v;
    g_fs_ring_head = (g_fs_ring_head + 1) % 60;
}
static double FsRingMeanLast(int k) {
    if (g_fs_ring_n < k) return 0.0;
    double sum = 0.0;
    for (int i = 1; i <= k; i++)
        sum += g_fs_ring60[(g_fs_ring_head - i + 120) % 60];
    return sum / (double)k;
}
constexpr uint64_t kFsRenderTimeOffsetMs = 8;
static thread_local bool tl_fs_render_time_pending = false;


/* v38.129 anisotropia16 sobre v38.128 portais-som (Joelmir fila
 * 16x isolada, limite16 provado telefone): so alvo 8->16 clamp
 * suporte fail-closed; wrappers v38.123 abaixo intactos.
 * v38.123 anisotropia sobre v38.122 logs (Joelmir qualidade):
 * GOT dlsym sincrono + wrappers device/sampler abaixo, alvo16x
 * clamp limite fail-closed; resto vulkan-limpa/cache/logs intacto.
 * v38.121 vulkan-limpa sobre v38.120 cache: retirados agregados, relatorio
 * sonda-vk 10s e wrappers puros vkWaitForFences/vkQueueSubmit;
 * ficam 9 wrappers funcionais (acquire/present/qwait/dwait/
 * pipe-gfx/pipe-comp/pipe-cache-create/destroy/getdata) para
 * suboptimal-sucesso, skip dwait fail-closed e cache disco.
 * Relogio teto25/AE_CONFIG/anti-crash-loop intactos, hooks123.
 * v38.120 cache pipelines disco sobre v38.119 suboptimal
 * (Joelmir 2026-12-19 aprovou cache): motor LE
 * /userdata/shader_cache_vk em VulkanRenderer::initialize
 * (0x16d9431: existe? abre, le 4B tamanho + dados, entrega como
 * initialData ao vkCreatePipelineCache em this+0x708, device
 * this+0x44c; erro -> retry cache vazio) mas NUNCA grava
 * (censo GOT Thumb+ARM: vkCreatePipelineCache so 2 sitios em
 * initialize 0x16d959e/0x16d95ba, vkGetPipelineCacheData e
 * vkMergePipelineCaches zero chamadores). Formato ficheiro =
 * uint32 tamanho + blob cru; quem valida compatibilidade e o
 * driver, motor nao valida cabecalho/UUID. userdata redirecionada
 * pelo loader (SetDataPaths) para Android/data/<pkg>/files/
 * userdata/, logo gravamos exactamente ai, escrita atomica
 * tmp+fsync+rename+fsync-dir, nunca truncar valido antes de ter
 * substituto completo (prefixo absurdo e o caso perigoso do
 * leitor). Captura device+cache no wrapper pipe-gfx/comp (cache
 * nasce antes do 1o step, polling chegaria tarde ao create):
 * so cache do MOTOR (retorno em createPipeline_ 0x16e0040..
 * 0x16e0f60, blx 0x16e0c60 cache [renderer+0x708]); Scaleform
 * GetPipelineState (ARM, blx 0x1ff9d78, cache [HAL+0x2270]) se
 * usar outro cache e contado outro-cache e NAO gravado no
 * ficheiro do motor; se partilhar o mesmo, pipelines dele
 * contam sujas tambem. Momento seguro: spec exige sincronizacao
 * externa do cache e criacao corre em worker -- rwlock nosso:
 * criacao de pipelines rdlock (paralelo intacto), gravacao
 * wrlock so durante vkGetPipelineCacheData (copia), escrita do
 * ficheiro fora do lock em thread separada (main nunca bloqueia
 * em IO FUSE). Disparo no fim do step so se TODOS: Vulkan
 * provado (relogio adaptativo), cache motor capturado, sujas>0,
 * >=5s sem criacao de pipeline, inflight0, >=20s desde ultima
 * gravacao/tentativa, <20 gravacoes/sessao. Destroy do cache
 * capturado limpa captura ANTES do real (saver re-verifica sob
 * wrlock; handle destruido nunca usado). Blob validado
 * fail-closed: 32B<=tamanho<=64MB, headerSize32 headerVersion1,
 * senao nao grava. Ficheiro e cache descartavel: nao toca save/
 * gameplay; incompativel apos update driver -> motor cai para
 * vazio como hoje. Sonda passa a 11 funcoes (+create/destroy/
 * getdata pipeline cache BSS 0x2b12098/0x2b120a0/0x2b120a4),
 * armar fail-closed tudo-ou-nada igual; create visto regista
 * initialDataSize (prova 2a sessao leu ficheiro; create antes
 * do polling nao e visto, declarado). Sonda/relogio teto25/
 * suboptimal/skip dwait intactos, hooks123 sem hook novo.
 * v38.119 suboptimal sobre v38.118 sem-espera (Joelmir
 * 2026-12-19 tratar nao ideal como sucesso): censo forense
 * corrigiu a v38.118 -- o dwait 1x/frame nao e teardown
 * Scaleform, e VulkanRenderer::recreateSwapchain_ (retorno
 * 0x16dcfdc) a correr todos os frames porque vkQueuePresentKHR
 * devolve VK_SUBOPTIMAL_KHR em 100% dos frames e executePasses
 * trata SUBOPTIMAL como ordem de recriar swapchain+framebuffers
 * (dwait+destruticao/recriacao por frame, 5,3-10,7ms missao).
 * Correcao loader-only no wrapper do present da sonda: com
 * Vulkan provado (relogio adaptativo ligado), SUBOPTIMAL do
 * present vira VK_SUCCESS contado no log; recriacao so em
 * VK_ERROR_OUT_OF_DATE_KHR (present/acquire intactos, disturb
 * steady intacto). Fora de Vulkan provado nao converte
 * (contado sub-sem-converter; OpenGL nem chama Vulkan).
 * Skip dwait v38.118 NAO afrouxado: retorno 0x16dcfdc nao
 * entra na lista (dwait ali protege destruicao a seguir);
 * sitios SetContext/steady60/fail-closed iguais. Risco
 * nomeado: superficie mudar de tamanho sem OUT_OF_DATE pode
 * deixar imagem esticada ate proxima recriacao. Acquire
 * SUBOPTIMAL (flag do motor) nao e convertido: rsub acquire
 * foi 0 em todos os logs; se aparecer, recria como antes.
 * v38.118 sem-espera sobre v38.117 sonda interna Vulkan
 * (Joelmir 2026-12-19 teste sem espera total): sonda da v38.117
 * ligada + skip fail-closed do vkDeviceWaitIdle de frame.
 * Censo de chamadores no libgofx.so (GOT_PREL Thumb+ARM, texto
 * inteiro): vkDeviceWaitIdle so tem 3 sitios -- Scaleform
 * RenderSync::SetContext teardown (blx 0x2009cec, retorno
 * 0x2009cf0), FenceWrapperList::SetContext teardown (blx
 * 0x20099b8, retorno 0x20099bc) e InitVulkan (enchimento da
 * tabela). Sonda v38.117 mediu 1 dwait/frame, 6,9ms na missao:
 * e o teardown de contexto Scaleform por frame, nao present.
 * Skip SO se TODOS: retorno num dos 2 sitios SetContext, dentro
 * do Application::step nesta thread, primeiro dwait do step,
 * relogio adaptativo Vulkan ligado, e >=60 steps steady
 * consecutivos (parede<=50ms, sem gap>50ms, sem criacao de
 * pipeline, sem OUT_OF_DATE, sem QueueWaitIdle). Qualquer
 * perturbacao zera steady e o dwait volta a ser real (transicao,
 * shutdown, InitVulkan e retorno desconhecido sempre reais).
 * Risco nomeado: motor pode depender da espera antes de
 * reutilizar/destruir recursos -- corrupcao visual ou crash,
 * sobretudo transicao; steady+retorno isolam o frame sustentado.
 * Sonda original:
 * wrappers na tabela BSS de 159 ponteiros do motor (precedente v34
 * present/acquire provado no telefone, VULKAN-MELHORIAS-LOADER.md
 * seccao 0/1). Oito funcoes: vkWaitForFences, vkAcquireNextImageKHR,
 * vkQueuePresentKHR, vkQueueSubmit, vkQueueWaitIdle,
 * vkDeviceWaitIdle, vkCreateGraphicsPipelines,
 * vkCreateComputePipelines. Enderecos BSS censados no libgofx.so da
 * v38.116 (readelf symtab OBJECT GLOBAL 4B): waitfence 0x2b12040,
 * acquire 0x2b121f4, present 0x2b121f8, submit 0x2b11fe8,
 * qwait 0x2b11fec, dwait 0x2b11ff0, pipe-gfx 0x2b120ac,
 * pipe-comp 0x2b120b0. Armar fail-closed tudo-ou-nada: os 8
 * simbolos tem de resolver por nome exacto para o endereco exacto,
 * senao sonda desligada e jogo intacto. Troca deferida por polling
 * no FsStepWrap (ponteiros do driver nascem null e o InitVulkan
 * reescreve a tabela a cada chamada; re-inicializacao que sobrescreva
 * volta a ser trocada). Ponteiro dentro da imagem do jogo nunca e
 * trocado. Wrapper chama o real FORA de qualquer mutex nosso, so
 * atomicos relaxados, zero log por chamada, agregados 10 s na linha
 * sonda-vk. Zero comportamento: argumentos e retorno passados
 * intactos, ABI ARM32 com handles 64-bit em pares de registos.
 * OpenGL/fallback: sem chamadas Vulkan os contadores ficam a zero.
 * Sem hook novo (hooks123): troca de ponteiro BSS, nao trampolim. */
/* v38.123 anisotropia qualidade sobre v38.122 logs (Joelmir
 * 2026-12-19, otimizacao primeiro qualidade depois): config do
 * motor=1 (sampler so liga >=2) e pEnabledFeatures=NULL, duas
 * razoes independentes para estar desligada (pesquisa v38.121).
 * Device/sampler nascem antes do 1o step, polling BSS chega
 * tarde: armar SINCRONO redirecionando o import dlsym na GOT do
 * jogo (0x2a14544, R_ARM_JUMP_SLOT dlsym@LIBC, BIND_NOW) no
 * JNI_OnLoad, antes de qualquer InitVulkan (dlopen libvulkan.so
 * + dlsym vk* para a tabela BSS 159). Wrapper dlsym so atua se
 * o ponteiro real vive em libvulkan.so (dladdr) e o nome esta
 * na lista vigiada; tudo o resto passa intacto. Tambem envolve
 * vkGetInstanceProcAddr/vkGetDeviceProcAddr para re-resolucao
 * nao escapar. vkCreateDevice: consulta suporte real
 * (vkGetPhysicalDeviceFeatures samplerAnisotropy offset76/220)
 * e limite (vkGetPhysicalDeviceProperties limits.
 * maxSamplerAnisotropy offset568/816, offsets ARM32 do header
 * Vulkan NDK verificados) ANTES de pedir; copia create-info
 * (40B, pEnabledFeatures offset36) e features (preserva as do
 * motor, NULL=zero) ligando SO samplerAnisotropy; pNext
 * presente = fail-closed original (features2 nao auditado);
 * falha do create modificado = retry original uma vez.
 * vkCreateSampler (72B, sType31, mag12/min16/mipmap20,
 * anisotropyEnable40/maxAnisotropy44): so device com feature
 * ligada nossa e filtro LINEAR/LINEAR, copia e forca enable=1
 * max=alvo16x clamp ao limite reportado; NEAREST intacto;
 * falha = retry original. Sem suporte/limite<=1/sem consulta
 * = comportamento v38.122 exacto. OpenGL/fallback: InitVulkan
 * pode sondar suporte, mas sem device Vulkan nao ha sampler
 * alterado. Logs suporte/limite/alvo e samplers alterados em
 * marcos (1/10/50/100/depois 100 em 100), nunca por chamada.
 * hooks123 mantidos: redirect GOT + wrappers como os BSS
 * funcionais, fora da contagem de trampolins; FAILED nomeado
 * no log e anisotropia desligada, jogo intacto. */
typedef int (*VkAnisoCreateDeviceFn)(void *, const void *,
                                     const void *, void **);
typedef int (*VkAnisoCreateSamplerFn)(void *, const void *,
                                      const void *, uint64_t *);
typedef void (*VkAnisoGetFeaturesFn)(void *, void *);
typedef void (*VkAnisoGetPropertiesFn)(void *, void *);
typedef void *(*VkAnisoGetProcAddrFn)(void *, const char *);
static std::atomic<uintptr_t> g_vka_real_create_device{0};
static std::atomic<uintptr_t> g_vka_real_create_sampler{0};
static std::atomic<uintptr_t> g_vka_real_get_features{0};
static std::atomic<uintptr_t> g_vka_real_get_properties{0};
static std::atomic<uintptr_t> g_vka_real_get_instance_proc{0};
static std::atomic<uintptr_t> g_vka_real_get_device_proc{0};
static std::atomic<uintptr_t> g_vka_enabled_device{0};
static std::atomic<uint32_t> g_vka_limit_bits{0};
static std::atomic<uint32_t> g_vka_target_bits{0};
static std::atomic<uint64_t> g_vka_samplers_total{0};
static std::atomic<uint64_t> g_vka_samplers_altered{0};
static std::atomic<uint64_t> g_vka_samplers_skipped{0};
static std::atomic<uint64_t> g_vka_samplers_already{0};
static int g_vka_armed = 0;
inline float VkAnisoBitsFloat(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, 4);
    return f;
}
inline uint32_t VkAnisoFloatBits(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, 4);
    return bits;
}
inline bool VkAnisoIsLibVulkan(void *p)
{
    Dl_info info;
    if (!p || !dladdr(p, &info) || !info.dli_fname) return false;
    return strstr(info.dli_fname, "libvulkan.so") != nullptr;
}
static int VkAnisoCreateDevice(void *physical, const void *info,
                               const void *allocator,
                               void **device_out)
{
    uintptr_t real = g_vka_real_create_device.load(
        std::memory_order_relaxed);
    if (!real) return -3; /* VK_ERROR_INITIALIZATION_FAILED */
    VkAnisoCreateDeviceFn create =
        reinterpret_cast<VkAnisoCreateDeviceFn>(real);
    uintptr_t get_feat = g_vka_real_get_features.load(
        std::memory_order_relaxed);
    uintptr_t get_props = g_vka_real_get_properties.load(
        std::memory_order_relaxed);
    if (!physical || !info || !device_out || !get_feat ||
        !get_props) {
        glog("anisotropia: v38.123 createDevice sem consulta "
             "suporte (physical/info/out/features/properties "
             "%d/%d/%d/%d/%d) -> original fail-closed",
             physical != nullptr, info != nullptr,
             device_out != nullptr, get_feat != 0, get_props != 0);
        return create(physical, info, allocator, device_out);
    }
    alignas(8) unsigned char features[220];
    alignas(8) unsigned char properties[816];
    memset(features, 0, sizeof(features));
    memset(properties, 0, sizeof(properties));
    reinterpret_cast<VkAnisoGetFeaturesFn>(get_feat)(
        physical, features);
    reinterpret_cast<VkAnisoGetPropertiesFn>(get_props)(
        physical, properties);
    uint32_t supported = 0;
    float limit = 0.0f;
    memcpy(&supported, features + 76, 4);
    memcpy(&limit, properties + 568, 4);
    char device_name[257];
    memcpy(device_name, properties + 20, 256);
    device_name[256] = 0;
    device_name[strnlen(device_name, 256)] = 0;
    bool limit_ok = limit > 1.0f && limit <= 1024.0f;
    float wanted = (float)g_menu_aniso;
    float target = (limit_ok && wanted > 1.0f) ? (limit < wanted ? limit : wanted) : 0.0f;
    g_vka_limit_bits.store(VkAnisoFloatBits(limit),
                           std::memory_order_relaxed);
    g_vka_target_bits.store(VkAnisoFloatBits(target),
                            std::memory_order_relaxed);
    const void *p_next = nullptr;
    const void *enabled_features = nullptr;
    memcpy(&p_next, (const char *)info + 4, 4);
    memcpy(&enabled_features, (const char *)info + 36, 4);
    glog("anisotropia: v38.123 suporte samplerAnisotropy=%u "
         "limite=%.2f alvo=%.2f device=%s pNext=%p "
         "pEnabledFeatures=%p (alvo16x clamp limite, so esta "
         "feature)",
         supported, (double)limit, (double)target, device_name,
         p_next, enabled_features);
    if (!supported || !limit_ok || p_next || target <= 1.0f) {
        glog("anisotropia: v38.123 DESLIGADA fail-closed "
             "(suporte=%u limite=%.2f pNext=%p) -> device "
             "original v38.122",
             supported, (double)limit, p_next);
        int r = create(physical, info, allocator, device_out);
        if (r == 0 && device_out && *device_out &&
            (uintptr_t)*device_out ==
                g_vka_enabled_device.load(
                    std::memory_order_relaxed))
            g_vka_enabled_device.store(
                0, std::memory_order_relaxed);
        return r;
    }
    alignas(8) unsigned char info_copy[40];
    alignas(8) unsigned char features_copy[220];
    memcpy(info_copy, info, sizeof(info_copy));
    if (enabled_features)
        memcpy(features_copy, enabled_features,
               sizeof(features_copy));
    else
        memset(features_copy, 0, sizeof(features_copy));
    uint32_t one = 1;
    memcpy(features_copy + 76, &one, 4);
    void *features_ptr = features_copy;
    memcpy(info_copy + 36, &features_ptr, 4);
    int r = create(physical, info_copy, allocator, device_out);
    if (r != 0) {
        glog("anisotropia: v38.123 createDevice modificado "
             "falhou resultado=%d -> retry original fail-closed",
             r);
        if (device_out) *device_out = nullptr;
        r = create(physical, info, allocator, device_out);
        if (r == 0)
            glog("anisotropia: v38.123 retry original OK, "
                 "anisotropia desligada nesta sessao");
        return r;
    }
    if (device_out && *device_out)
        g_vka_enabled_device.store((uintptr_t)*device_out,
                                   std::memory_order_relaxed);
    glog("anisotropia: v38.123 device criado resultado=0 "
         "samplerAnisotropy=1 alvo=%.2f limite=%.2f; samplers "
         "LINEAR passam a %.2fx clamp",
         (double)target, (double)limit, (double)target);
    return r;
}
static int VkAnisoCreateSampler(void *device, const void *info,
                                const void *allocator,
                                uint64_t *sampler_out)
{
    uintptr_t real = g_vka_real_create_sampler.load(
        std::memory_order_relaxed);
    if (!real) return -3;
    VkAnisoCreateSamplerFn create =
        reinterpret_cast<VkAnisoCreateSamplerFn>(real);
    uint64_t total = g_vka_samplers_total.fetch_add(
                         1, std::memory_order_relaxed) + 1;
    float target = VkAnisoBitsFloat(g_vka_target_bits.load(
        std::memory_order_relaxed));
    uint32_t s_type = 0, mag = 0, min_f = 0, mipmap = 0;
    uint32_t enable = 0;
    float max_aniso = 0.0f;
    if (info) {
        memcpy(&s_type, (const char *)info + 0, 4);
        memcpy(&mag, (const char *)info + 12, 4);
        memcpy(&min_f, (const char *)info + 16, 4);
        memcpy(&mipmap, (const char *)info + 20, 4);
        memcpy(&enable, (const char *)info + 40, 4);
        memcpy(&max_aniso, (const char *)info + 44, 4);
    }
    bool ours = device && info && sampler_out && s_type == 31 &&
                (uintptr_t)device ==
                    g_vka_enabled_device.load(
                        std::memory_order_relaxed) &&
                target > 1.0f && mag == 1 && min_f == 1;
    if (!ours) {
        g_vka_samplers_skipped.fetch_add(
            1, std::memory_order_relaxed);
        return create(device, info, allocator, sampler_out);
    }
    if (enable && max_aniso >= target) {
        g_vka_samplers_already.fetch_add(
            1, std::memory_order_relaxed);
        return create(device, info, allocator, sampler_out);
    }
    alignas(8) unsigned char info_copy[72];
    memcpy(info_copy, info, sizeof(info_copy));
    uint32_t one = 1;
    memcpy(info_copy + 40, &one, 4);
    memcpy(info_copy + 44, &target, 4);
    int r = create(device, info_copy, allocator, sampler_out);
    if (r != 0) {
        glog("anisotropia: v38.123 createSampler modificado "
             "falhou resultado=%d total=%llu -> retry original "
             "fail-closed",
             r, (unsigned long long)total);
        if (sampler_out) *sampler_out = 0;
        return create(device, info, allocator, sampler_out);
    }
    uint64_t altered = g_vka_samplers_altered.fetch_add(
                           1, std::memory_order_relaxed) + 1;
    if (altered == 1 || altered == 10 || altered == 50 ||
        altered == 100 || altered % 100 == 0)
        glog("anisotropia: v38.123 samplers alterados=%llu "
             "total=%llu ignorados=%llu ja=%llu alvo=%.2f "
             "limite=%.2f mag=%u min=%u mipmap=%u antes "
             "enable=%u max=%.2f",
             (unsigned long long)altered,
             (unsigned long long)total,
             (unsigned long long)g_vka_samplers_skipped.load(
                 std::memory_order_relaxed),
             (unsigned long long)g_vka_samplers_already.load(
                 std::memory_order_relaxed),
             (double)target,
             (double)VkAnisoBitsFloat(g_vka_limit_bits.load(
                 std::memory_order_relaxed)),
             mag, min_f, mipmap, enable, (double)max_aniso);
    return r;
}
inline void *VkAnisoWatch(const char *name, void *real,
                          bool require_libvulkan)
{
    if (!name || !real) return real;
    if (require_libvulkan && !VkAnisoIsLibVulkan(real))
        return real;
    if (!strcmp(name, "vkCreateDevice")) {
        g_vka_real_create_device.store((uintptr_t)real,
                                       std::memory_order_relaxed);
        return (void *)&VkAnisoCreateDevice;
    }
    if (!strcmp(name, "vkCreateSampler")) {
        g_vka_real_create_sampler.store(
            (uintptr_t)real, std::memory_order_relaxed);
        return (void *)&VkAnisoCreateSampler;
    }
    if (!strcmp(name, "vkGetPhysicalDeviceFeatures")) {
        g_vka_real_get_features.store((uintptr_t)real,
                                      std::memory_order_relaxed);
        return real;
    }
    if (!strcmp(name, "vkGetPhysicalDeviceProperties")) {
        g_vka_real_get_properties.store(
            (uintptr_t)real, std::memory_order_relaxed);
        return real;
    }
    if (!strcmp(name, "vkGetInstanceProcAddr") ||
        !strcmp(name, "vkGetDeviceProcAddr")) {
        if (name[5] == 'I')
            g_vka_real_get_instance_proc.store(
                (uintptr_t)real, std::memory_order_relaxed);
        else
            g_vka_real_get_device_proc.store(
                (uintptr_t)real, std::memory_order_relaxed);
        return name[5] == 'I'
                   ? (void *)+[](void *instance,
                                  const char *n) -> void * {
                         uintptr_t fn =
                             g_vka_real_get_instance_proc.load(
                                 std::memory_order_relaxed);
                         if (!fn) return nullptr;
                         void *r = reinterpret_cast<
                             VkAnisoGetProcAddrFn>(fn)(instance, n);
                         return VkAnisoWatch(n, r, false);
                     }
                   : (void *)+[](void *device,
                                  const char *n) -> void * {
                         uintptr_t fn =
                             g_vka_real_get_device_proc.load(
                                 std::memory_order_relaxed);
                         if (!fn) return nullptr;
                         void *r = reinterpret_cast<
                             VkAnisoGetProcAddrFn>(fn)(device, n);
                         return VkAnisoWatch(n, r, false);
                     };
    }
    return real;
}
static void *VkAnisoDlsymHook(void *handle, const char *symbol)
{
    void *real = dlsym(handle, symbol);
    return VkAnisoWatch(symbol, real, true);
}
inline void VkAnisoInstall()
{
    if (g_vka_armed) return;
    struct Item { const char *name; uint32_t bss_off; };
    static const Item kItems[] = {
        {"vkCreateDevice", 0x2b11fccu},
        {"vkCreateSampler", 0x2b120c0u},
        {"vkGetPhysicalDeviceFeatures", 0x2b11facu},
        {"vkGetPhysicalDeviceProperties", 0x2b11fb8u},
        {"vkGetInstanceProcAddr", 0x2b11fc4u},
        {"vkGetDeviceProcAddr", 0x2b11fc8u},
    };
    for (const Item &it : kItems) {
        uintptr_t sym = resolve_sym2(it.name);
        if (sym != gofm(it.bss_off)) {
            glog("anisotropia: v38.123 FAILED %s simbolo "
                 "0x%08lx esperado 0x%08lx; GOT dlsym nao "
                 "tocada, anisotropia desligada jogo intacto "
                 "hooks123",
                 it.name, (unsigned long)sym,
                 (unsigned long)gofm(it.bss_off));
            return;
        }
    }
    uintptr_t slot = gofm(0x2a14544u);
    uint32_t slot_value = *(volatile uint32_t *)slot;
    void *real_dlsym = dlsym(RTLD_DEFAULT, "dlsym");
    if (!real_dlsym) real_dlsym = (void *)&dlsym;
    Dl_info slot_info;
    bool slot_is_dlsym =
        slot_value == (uint32_t)(uintptr_t)real_dlsym ||
        (dladdr((void *)(uintptr_t)slot_value, &slot_info) &&
         slot_info.dli_sname &&
         !strcmp(slot_info.dli_sname, "dlsym"));
    if (!slot_is_dlsym) {
        glog("anisotropia: v38.123 FAILED dlsym GOT 0x2a14544 "
             "slot 0x%08x real 0x%08lx; nao toca, anisotropia "
             "desligada jogo intacto hooks123",
             slot_value, (unsigned long)(uintptr_t)real_dlsym);
        return;
    }
    HookGotImport(0x2a14544u, (uintptr_t)&VkAnisoDlsymHook,
                  "anisotropia: dlsym GOT sincrono v38.123");
    g_vka_armed = 1;
    glog("anisotropia: v38.123 instalada GOT dlsym sincrono "
         "antes InitVulkan vigia vkCreateDevice/vkCreateSampler/"
         "features/properties/proc-addr alvo16x clamp limite "
         "so samplerAnisotropy fail-closed retry-original "
         "hooks123 relogio/suboptimal/cache/logs intactos");
}
enum VkLimpaIdx {
    kVkAcquire = 0, kVkPresent,
    kVkQueueWait, kVkDeviceWait, kVkPipeGfx, kVkPipeComp,
    kVkPipeCacheCreate, kVkPipeCacheDestroy, kVkPipeCacheGetData,
    kVkCount
};
static std::atomic<int> g_vkl_sub_logged{0};
/* v38.118 sem-espera: steady (skip so em regime provado). */
static std::atomic<int> g_vkl_steady_steps{0};
static std::atomic<uint64_t> g_vkl_last_step_start_us{0};
static std::atomic<int> g_vkl_skip_logged{0};
static thread_local int tl_vkl_dwait_in_step = 0;
/* v38.120 cache pipelines disco: estado captura/gravacao. */
static pthread_rwlock_t g_vkc_lock = PTHREAD_RWLOCK_INITIALIZER;
static std::atomic<uint64_t> g_vkc_device{0};
static std::atomic<uint64_t> g_vkc_cache{0};
static std::atomic<uint64_t> g_vkc_dirty{0};
static std::atomic<uint64_t> g_vkc_last_pipe_us{0};
static std::atomic<int> g_vkc_inflight{0};
static std::atomic<int> g_vkc_saving{0};
static std::atomic<uint64_t> g_vkc_saves{0};
static std::atomic<uint64_t> g_vkc_last_save_us{0};
static const char *const kVkCacheFinal =
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore"
    "/files/userdata/shader_cache_vk";
static const char *const kVkCacheTmp =
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore"
    "/files/userdata/shader_cache_vk.p116tmp";
static const char *const kVkCacheDir =
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore"
    "/files/userdata";
inline void VkLimpaDisturb()
{
    g_vkl_steady_steps.store(0, std::memory_order_relaxed);
}
static int g_vkl_armed = 0;
static bool g_vkl_bad_logged = false;
static uintptr_t g_vkl_slots[kVkCount] = {};
static std::atomic<uintptr_t> g_vkl_real[kVkCount];
typedef int (*VkAcquireFn)(void *, uint64_t, uint64_t, uint64_t,
                           uint64_t, uint32_t *);
typedef int (*VkPresentFn)(void *, const void *);
typedef int (*VkWaitIdleFn)(void *);
typedef int (*VkCreatePipelinesFn)(void *, uint64_t, uint32_t,
                                   const void *, const void *,
                                   uint64_t *);
typedef int (*VkCreatePipelineCacheFn)(void *, const void *,
                                       const void *, uint64_t *);
typedef void (*VkDestroyPipelineCacheFn)(void *, uint64_t,
                                         const void *);
typedef int (*VkGetPipelineCacheDataFn)(void *, uint64_t, size_t *,
                                        void *);
/* v38.120 captura cache do motor: retorno em createPipeline_
 * (0x16e0041+3860) ou initialize (0x16d9431+776). Outro chamador
 * (Scaleform) so conta sujas se partilhar o mesmo cache. */
inline void VkCacheCapture(void *device, uint64_t cache,
                           uint32_t infos, uintptr_t ret_off,
                           bool from_create)
{
    if (!device || !cache) return;
    bool engine = from_create
        ? (ret_off >= 0x16d9430u && ret_off < 0x16d9738u)
        : (ret_off >= 0x16e0040u && ret_off < 0x16e0f60u);
    uint64_t cur = g_vkc_cache.load(std::memory_order_relaxed);
    if (engine) {
        if (cur != cache) {
            g_vkc_device.store((uint64_t)(uintptr_t)device,
                               std::memory_order_relaxed);
            g_vkc_cache.store(cache, std::memory_order_relaxed);
            g_vkc_dirty.store(0, std::memory_order_relaxed);
            glog("cache-vk: v38.123 capturado cache do motor "
                 "device 0x%08lx cache 0x%llx origem %s; gravar "
                 "apos 5s sem criar pipelines, atomico "
                 "userdata/shader_cache_vk",
                 (unsigned long)(uintptr_t)device,
                 (unsigned long long)cache,
                 from_create ? "create-initialize"
                             : "createPipeline");
        }
        if (infos)
            g_vkc_dirty.fetch_add(infos,
                                  std::memory_order_relaxed);
    } else if (cur && cache == cur) {
        if (infos)
            g_vkc_dirty.fetch_add(infos,
                                  std::memory_order_relaxed);
    } else {
        return; /* outro cache (Scaleform): nao gravar no do motor */
    }
    g_vkc_last_pipe_us.store(FsWallUs(),
                             std::memory_order_relaxed);
}
static int VkLimpaAcquire(void *device, uint64_t swapchain,
                          uint64_t timeout, uint64_t semaphore,
                          uint64_t fence, uint32_t *image_index)
{
    uintptr_t real = g_vkl_real[kVkAcquire].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    int r = reinterpret_cast<VkAcquireFn>(real)(
        device, swapchain, timeout, semaphore, fence, image_index);
    if (r == -1000001004) /* VK_ERROR_OUT_OF_DATE_KHR */
        VkLimpaDisturb(); /* v38.118 swapchain: dwait real */
    return r;
}
static int VkLimpaPresent(void *queue, const void *present_info)
{
    uintptr_t real = g_vkl_real[kVkPresent].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    int r = reinterpret_cast<VkPresentFn>(real)(queue, present_info);
    if (r == 1000001003 && g_p116_vulkan_clock) {
        /* nao ideal = sucesso; recriar so OUT_OF_DATE */
        if (g_vkl_sub_logged.exchange(
                1, std::memory_order_relaxed) == 0)
            glog("suboptimal: v38.123 present SUBOPTIMAL "
                 "tratado como sucesso (Vulkan provado, "
                 "recriar so OUT_OF_DATE, sem sonda, "
                 "skip dwait nao afrouxado)");
        return 0; /* VK_SUCCESS: sem recreateSwapchain_ */
    }
    if (r == -1000001004)
        VkLimpaDisturb(); /* v38.118 swapchain: dwait real */
    return r;
}
static int VkLimpaQueueWaitIdle(void *queue)
{
    VkLimpaDisturb(); /* v38.118 espera total rara: dwait real */
    uintptr_t real = g_vkl_real[kVkQueueWait].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    int r = reinterpret_cast<VkWaitIdleFn>(real)(queue);
    return r;
}
static int VkLimpaDeviceWaitIdle(void *device)
{
    uintptr_t real = g_vkl_real[kVkDeviceWait].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    /* v38.118 sem-espera fail-closed: skip so do dwait de frame
     * (SetContext teardown Scaleform) em regime steady provado.
     * Retorno censado: RenderSync::SetContext 0x2009cf0,
     * FenceWrapperList::SetContext 0x20099bc; InitVulkan e
     * qualquer outro retorno sempre reais. */
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    uintptr_t ret_off = ret >= gofm(0) ? (ret & ~(uintptr_t)1) - gofm(0) : 0;
    bool retorno_frame = ret_off == 0x2009cf0u ||
                         ret_off == 0x20099bcu;
    int steady = g_vkl_steady_steps.load(std::memory_order_relaxed);
    if (retorno_frame && tl_fs_step_active &&
        tl_vkl_dwait_in_step == 0 && g_p116_vulkan_clock &&
        steady >= 60) {
        tl_vkl_dwait_in_step++;
        if (g_vkl_skip_logged.exchange(1,
                                       std::memory_order_relaxed) == 0)
            glog("sem-espera: v38.123 dwait de frame PULADO "
                 "retorno=0x%08lx steady=%d (SetContext teardown, "
                 "sem sonda, relogio teto25; transicao/shutdown "
                 "continuam reais)",
                 (unsigned long)ret_off, steady);
        return 0; /* VK_SUCCESS sem esvaziar a GPU */
    }
    if (!retorno_frame || !tl_fs_step_active ||
        tl_vkl_dwait_in_step != 0)
        VkLimpaDisturb(); /* transicao/shutdown/segunda: real */
    if (tl_fs_step_active) tl_vkl_dwait_in_step++;
    int r = reinterpret_cast<VkWaitIdleFn>(real)(device);
    return r;
}
static int VkLimpaCreateGraphicsPipelines(void *device, uint64_t cache,
                                          uint32_t info_count,
                                          const void *infos,
                                          const void *allocator,
                                          uint64_t *pipelines)
{
    VkLimpaDisturb(); /* v38.118 transicao: dwait real */
    uintptr_t real = g_vkl_real[kVkPipeGfx].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    uintptr_t ret_off = ret >= gofm(0)
        ? (ret & ~(uintptr_t)1) - gofm(0) : 0;
    pthread_rwlock_rdlock(&g_vkc_lock); /* v38.120 sync externa */
    g_vkc_inflight.fetch_add(1, std::memory_order_relaxed);
    int r = reinterpret_cast<VkCreatePipelinesFn>(real)(
        device, cache, info_count, infos, allocator, pipelines);
    g_vkc_inflight.fetch_sub(1, std::memory_order_relaxed);
    pthread_rwlock_unlock(&g_vkc_lock);
    VkCacheCapture(device, cache, info_count, ret_off, false);
    return r;
}
static int VkLimpaCreateComputePipelines(void *device, uint64_t cache,
                                         uint32_t info_count,
                                         const void *infos,
                                         const void *allocator,
                                         uint64_t *pipelines)
{
    VkLimpaDisturb(); /* v38.118 transicao: dwait real */
    uintptr_t real = g_vkl_real[kVkPipeComp].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    uintptr_t ret_off = ret >= gofm(0)
        ? (ret & ~(uintptr_t)1) - gofm(0) : 0;
    pthread_rwlock_rdlock(&g_vkc_lock); /* v38.120 sync externa */
    g_vkc_inflight.fetch_add(1, std::memory_order_relaxed);
    int r = reinterpret_cast<VkCreatePipelinesFn>(real)(
        device, cache, info_count, infos, allocator, pipelines);
    g_vkc_inflight.fetch_sub(1, std::memory_order_relaxed);
    pthread_rwlock_unlock(&g_vkc_lock);
    VkCacheCapture(device, cache, info_count, ret_off, false);
    return r;
}
/* v38.120 wrappers pipeline cache: pass-through exacto, wrlock
 * (sincronizacao externa vs criacao de pipelines e vs saver).
 * Create regista initialDataSize (prova leitura do ficheiro);
 * destroy limpa captura antes do real; getdata do motor nunca
 * chamado no censo, wrapper so por simetria/seguranca. */
static int VkLimpaCreatePipelineCache(void *device,
                                      const void *info,
                                      const void *allocator,
                                      uint64_t *cache_out)
{
    uintptr_t real = g_vkl_real[kVkPipeCacheCreate].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    uint32_t inicial = 0;
    if (info) memcpy(&inicial, (const char *)info + 12, 4);
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    uintptr_t ret_off = ret >= gofm(0)
        ? (ret & ~(uintptr_t)1) - gofm(0) : 0;
    pthread_rwlock_wrlock(&g_vkc_lock);
    int r = reinterpret_cast<VkCreatePipelineCacheFn>(real)(
        device, info, allocator, cache_out);
    pthread_rwlock_unlock(&g_vkc_lock);
    glog("cache-vk: v38.123 create inicial %u resultado %d "
         "retorno 0x%08lx (inicial>0 = leu shader_cache_vk; "
         "erro+retry vazio = incompativel)",
         inicial, r, (unsigned long)ret_off);
    if (r == 0 && cache_out && *cache_out)
        VkCacheCapture(device, *cache_out, 0, ret_off, true);
    return r;
}
static void VkLimpaDestroyPipelineCache(void *device,
                                        uint64_t cache,
                                        const void *allocator)
{
    uintptr_t real = g_vkl_real[kVkPipeCacheDestroy].load(
        std::memory_order_relaxed);
    if (!real) {
        return;
    }
    if (cache && cache == g_vkc_cache.load(
                              std::memory_order_relaxed)) {
        /* Limpar ANTES do real: saver re-verifica sob wrlock e
         * nunca usa handle destruido. */
        g_vkc_cache.store(0, std::memory_order_relaxed);
        g_vkc_device.store(0, std::memory_order_relaxed);
        g_vkc_dirty.store(0, std::memory_order_relaxed);
        glog("cache-vk: v38.123 destroy cache capturado, "
             "captura limpa antes do real");
    }
    pthread_rwlock_wrlock(&g_vkc_lock);
    reinterpret_cast<VkDestroyPipelineCacheFn>(real)(
        device, cache, allocator);
    pthread_rwlock_unlock(&g_vkc_lock);
}
static int VkLimpaGetPipelineCacheData(void *device,
                                       uint64_t cache,
                                       size_t *data_size,
                                       void *data)
{
    uintptr_t real = g_vkl_real[kVkPipeCacheGetData].load(
        std::memory_order_relaxed);
    if (!real) {
        return -3;
    }
    pthread_rwlock_wrlock(&g_vkc_lock);
    int r = reinterpret_cast<VkGetPipelineCacheDataFn>(real)(
        device, cache, data_size, data);
    pthread_rwlock_unlock(&g_vkc_lock);
    return r;
}
/* v38.120 saver: thread separada, GetData sob wrlock (copia),
 * escrita atomica fora do lock. Fail-closed em cada passo;
 * falha nao toca ficheiro valido nem save. */
static void *VkCacheSaver(void *)
{
    uint64_t t_start = FsWallUs();
    uint64_t device = g_vkc_device.load(std::memory_order_relaxed);
    uint64_t cache = g_vkc_cache.load(std::memory_order_relaxed);
    uint64_t dirty_snap = g_vkc_dirty.load(
        std::memory_order_relaxed);
    const char *fail = nullptr;
    void *buf = nullptr;
    size_t size = 0;
    bool locked = false;
    for (int i = 0; i < 20 && !locked; i++) {
        if (pthread_rwlock_trywrlock(&g_vkc_lock) == 0)
            locked = true;
        else
            usleep(100000);
    }
    if (!locked) fail = "wrlock ocupado 2s";
    if (!fail && (!device || !cache || !dirty_snap ||
                  g_vkc_cache.load(std::memory_order_relaxed) !=
                      cache ||
                  g_vkc_device.load(std::memory_order_relaxed) !=
                      device ||
                  !g_p116_vulkan_clock))
        fail = "captura mudou/sem Vulkan provado";
    uintptr_t real = g_vkl_real[kVkPipeCacheGetData].load(
        std::memory_order_relaxed);
    uintptr_t base = gofm(0);
    if (!fail && (!real || (real >= base &&
                            real < base + 0x3600000u)))
        fail = "getdata real ausente/dentro-imagem";
    if (!fail) {
        size_t want = 0;
        int r = reinterpret_cast<VkGetPipelineCacheDataFn>(real)(
            (void *)(uintptr_t)device, cache, &want, nullptr);
        if (r != 0 || want < 32 || want > 64u * 1024u * 1024u) {
            fail = "getdata tamanho invalido";
        } else {
            buf = malloc(want);
            if (!buf) {
                fail = "malloc";
            } else {
                size = want;
                r = reinterpret_cast<VkGetPipelineCacheDataFn>(
                        real)((void *)(uintptr_t)device, cache,
                              &size, buf);
                if (r != 0 || size < 32)
                    fail = "getdata copia falhou";
            }
        }
    }
    if (locked) pthread_rwlock_unlock(&g_vkc_lock);
    if (!fail && buf) {
        uint32_t header_size = 0, header_version = 0;
        memcpy(&header_size, buf, 4);
        memcpy(&header_version, (const char *)buf + 4, 4);
        if (header_size != 32 || header_version != 1)
            fail = "cabecalho blob invalido";
    }
    if (!fail && buf) {
        int fd = open(kVkCacheTmp, O_WRONLY | O_CREAT | O_TRUNC,
                      0644);
        if (fd < 0) {
            fail = "abrir tmp";
        } else {
            uint32_t prefix = (uint32_t)size;
            const char *parts[2] = {(const char *)&prefix,
                                    (const char *)buf};
            size_t lens[2] = {4, size};
            for (int pi = 0; pi < 2 && !fail; pi++) {
                size_t off = 0;
                while (off < lens[pi]) {
                    ssize_t w = write(fd, parts[pi] + off,
                                      lens[pi] - off);
                    if (w <= 0) { fail = "escrever tmp"; break; }
                    off += (size_t)w;
                }
            }
            if (!fail && fsync(fd) != 0) fail = "fsync tmp";
            if (close(fd) != 0 && !fail) fail = "fechar tmp";
            if (!fail && rename(kVkCacheTmp, kVkCacheFinal) != 0)
                fail = "rename atomico";
            if (!fail) {
                int dfd = open(kVkCacheDir, O_RDONLY);
                if (dfd >= 0) { fsync(dfd); close(dfd); }
            }
            if (fail) unlink(kVkCacheTmp);
        }
    }
    uint64_t dur_ms = (FsWallUs() - t_start) / 1000;
    g_vkc_last_save_us.store(FsWallUs(),
                             std::memory_order_relaxed);
    if (fail) {
        glog("cache-vk: v38.123 gravacao FALHOU %s bytes %zu "
             "sujas %llu duracao %llu ms; ficheiro anterior e "
             "save intactos, retry apos quiet+20s",
             fail, size, (unsigned long long)dirty_snap,
             (unsigned long long)dur_ms);
    } else {
        uint64_t cur = g_vkc_dirty.load(
            std::memory_order_relaxed);
        while (true) {
            uint64_t sub = dirty_snap < cur ? dirty_snap : cur;
            if (g_vkc_dirty.compare_exchange_weak(
                    cur, cur - sub, std::memory_order_relaxed))
                break;
        }
        g_vkc_saves.fetch_add(1, std::memory_order_relaxed);
        glog("cache-vk: v38.123 gravado userdata/shader_cache_vk "
             "bytes %zu pipelines-sujas %llu duracao %llu ms "
             "atomico tmp+fsync+rename; proxima sessao le "
             "inicial>0",
             size, (unsigned long long)dirty_snap,
             (unsigned long long)dur_ms);
    }
    if (buf) free(buf);
    g_vkc_saving.store(0, std::memory_order_relaxed);
    return nullptr;
}
/* Disparo fim do step: atomicos apenas, thread so quando due. */
inline void VkCacheMaybeSave()
{
    if (!g_p116_vulkan_clock) return;
    if (g_vkc_saving.load(std::memory_order_relaxed)) return;
    if (!g_vkc_dirty.load(std::memory_order_relaxed)) return;
    if (!g_vkc_cache.load(std::memory_order_relaxed) ||
        !g_vkc_device.load(std::memory_order_relaxed))
        return;
    if (g_vkc_inflight.load(std::memory_order_relaxed) != 0)
        return;
    if (g_vkc_saves.load(std::memory_order_relaxed) >= 20)
        return;
    uint64_t now = FsWallUs();
    uint64_t last_pipe = g_vkc_last_pipe_us.load(
        std::memory_order_relaxed);
    if (!last_pipe || now < last_pipe ||
        now - last_pipe < 5000000ull)
        return; /* quiet 5s sem criar pipelines */
    uint64_t last_save = g_vkc_last_save_us.load(
        std::memory_order_relaxed);
    if (last_save && now - last_save < 20000000ull)
        return; /* throttle 20s entre gravacoes/tentativas */
    if (g_vkc_saving.exchange(1, std::memory_order_relaxed) != 0)
        return;
    pthread_t th;
    if (pthread_create(&th, nullptr, VkCacheSaver, nullptr) != 0) {
        g_vkc_saving.store(0, std::memory_order_relaxed);
        g_vkc_last_save_us.store(now, std::memory_order_relaxed);
        glog("cache-vk: v38.123 gravacao FALHOU pthread_create; "
             "jogo intacto");
        return;
    }
    pthread_detach(th);
}
struct VkLimpaItem {
    const char *name;
    uint32_t bss_off;
    uintptr_t hook;
};
static const VkLimpaItem kVkLimpaItems[kVkCount] = {
    {"vkAcquireNextImageKHR", 0x2b121f4u,
     (uintptr_t)&VkLimpaAcquire},
    {"vkQueuePresentKHR", 0x2b121f8u, (uintptr_t)&VkLimpaPresent},
    {"vkQueueWaitIdle", 0x2b11fecu,
     (uintptr_t)&VkLimpaQueueWaitIdle},
    {"vkDeviceWaitIdle", 0x2b11ff0u,
     (uintptr_t)&VkLimpaDeviceWaitIdle},
    {"vkCreateGraphicsPipelines", 0x2b120acu,
     (uintptr_t)&VkLimpaCreateGraphicsPipelines},
    {"vkCreateComputePipelines", 0x2b120b0u,
     (uintptr_t)&VkLimpaCreateComputePipelines},
    {"vkCreatePipelineCache", 0x2b12098u,
     (uintptr_t)&VkLimpaCreatePipelineCache},
    {"vkDestroyPipelineCache", 0x2b120a0u,
     (uintptr_t)&VkLimpaDestroyPipelineCache},
    {"vkGetPipelineCacheData", 0x2b120a4u,
     (uintptr_t)&VkLimpaGetPipelineCacheData},
};
/* Troca no step, fora de mutex: leitura volatil de 8 palavras por
 * step; escrita de uma palavra alinhada (chamador concorrente le o
 * real ou o wrapper, e o wrapper chama o real guardado antes). */
inline void VkLimpaPoll()
{
    if (!g_vkl_armed) return;
    uintptr_t base = gofm(0);
    for (int i = 0; i < kVkCount; i++) {
        uint32_t cur = *(volatile uint32_t *)g_vkl_slots[i];
        if (cur == (uint32_t)kVkLimpaItems[i].hook || cur == 0)
            continue;
        if (cur >= base && cur < base + 0x3600000u) {
            if (!g_vkl_bad_logged) {
                g_vkl_bad_logged = true;
                glog("vulkan-limpa: v38.123 FAILED %s ponteiro 0x%08x "
                     "dentro da imagem do jogo, nao troca; wrapper "
                     "fica fora dessa funcao, jogo intacto",
                     kVkLimpaItems[i].name, cur);
            }
            continue;
        }
        g_vkl_real[i].store(cur, std::memory_order_relaxed);
        *(volatile uint32_t *)g_vkl_slots[i] =
            (uint32_t)kVkLimpaItems[i].hook;
    }
}
inline void VkLimpaInstall()
{
    for (int i = 0; i < kVkCount; i++) {
        uintptr_t sym = resolve_sym2(kVkLimpaItems[i].name);
        if (sym != gofm(kVkLimpaItems[i].bss_off)) {
            glog("vulkan-limpa: v38.123 FAILED %s simbolo 0x%08lx "
                 "esperado 0x%08lx; wrappers desligados tudo-ou-nada, "
                 "jogo intacto hooks123",
                 kVkLimpaItems[i].name, (unsigned long)sym,
                 (unsigned long)gofm(kVkLimpaItems[i].bss_off));
            return;
        }
        g_vkl_slots[i] = sym;
    }
    g_vkl_armed = 1;
    glog("vulkan-limpa: v38.123 instalada 9 funcoes funcionais "
         "BSS verificadas acquire/present/qwait/dwait/pipe-gfx/"
         "pipe-comp/pipe-cache-create/destroy/getdata sem sonda "
         "medicao sem relatorio10s hooks123 sem hook novo relogio "
         "teto25 suboptimal-present-sucesso recriar-so-out-of-date "
         "steady60 fail-closed "
         "cache-disco quiet5s atomico anti-crash-loop "
         "logs-quentes v38.123 bd60+1/100 script24+1/100 "
         "diag40+1/250 danger-teto500-fluxos ui60s flight4 "
         "essenciais boss-death/guard/crash sincrono");
}
/* v38.127 audio80: canais reais 64->80 (patch init block_a1) +
 * medicao AGREGADA so, sem censo: a v38.124 congelou com o censo
 * de bancos/eventos/instancias na thread do update -- aqui nao ha
 * passeio por grafo nenhum, so getters agregados FMOD
 * (getChannelsPlaying/getCPUUsage/getSoftwareChannels/Format)
 * apos o update original, 1/6 updates, guarda reentrancia, amostra
 * saltada na retoma (gap>1s), duracao medida a volta de tudo
 * incluindo a amostra, agregados 10s junto ao frames. GOT
 * Studio::update 0x2a19df0 verificado == real, fail-closed GOT
 * intocada; fora da contagem de trampolins (hooks123, como GOT
 * dlsym anisotropia). Prioridades/mixer24kHz intactos. */
struct Audio80Agg {
    std::atomic<uint64_t> n{0}, sum_us{0}, max_us{0}, gap_max_us{0};
    std::atomic<uint64_t> samples{0}, query_fail{0}, resume_skip{0};
    std::atomic<int> chan_max{0}, real_max{0}, virtual_max{0};
    std::atomic<uint64_t> virtual_pos{0}, real76{0}, real80{0};
    std::atomic<int> cpu_max_x100{0}, dsp_max_x100{0};
    std::atomic<int> stream_max_x100{0}, update_max_x100{0};
    std::atomic<int> soft_chan{0}, sample_rate{0};
};
static Audio80Agg g_audio80;
static std::atomic<uint64_t> g_audio80_total{0};
static std::atomic<uint64_t> g_audio80_last_us{0};
static std::atomic<bool> g_audio80_in_sample{false};
static std::atomic<bool> g_audio80_config_logged{false};
inline uint64_t Audio80NowUs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline void Audio80MaxU64(std::atomic<uint64_t> &a, uint64_t v)
{
    uint64_t cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(
               cur, v, std::memory_order_relaxed)) {}
}
inline void Audio80MaxInt(std::atomic<int> &a, int v)
{
    int cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(
               cur, v, std::memory_order_relaxed)) {}
}
typedef int (*Audio80UpdateFn)(void *);
typedef int (*Audio80GetLowFn)(void *, void **);
typedef int (*Audio80GetChannelsFn)(void *, int *, int *);
typedef int (*Audio80GetCpuFn)(void *, float *, float *, float *,
                               float *, float *);
typedef int (*Audio80GetSoftChanFn)(void *, int *);
typedef int (*Audio80GetSoftFmtFn)(void *, int *, int *, int *);
static Audio80UpdateFn g_audio80_real_update = nullptr;
static Audio80GetLowFn g_audio80_get_low = nullptr;
static Audio80GetChannelsFn g_audio80_get_channels = nullptr;
static Audio80GetCpuFn g_audio80_get_cpu = nullptr;
static Audio80GetSoftChanFn g_audio80_get_soft_chan = nullptr;
static Audio80GetSoftFmtFn g_audio80_get_soft_fmt = nullptr;
/* v38.128 portais-som: tocar jump_gate_npc pedido por spawn de
 * script (D'rak) na thread Studio::update, so API FMOD Studio
 * directa getEvent/createInstance/start/release -- sem censo,
 * sem passeio por bancos/eventos/instancias (v38.124 congelou),
 * prio128 original do evento, instancia libertada logo apos
 * start (fire-and-forget original). Simbolos em falta =
 * desligado fail-closed, medicao audio80 intacta. */
typedef int (*PortalGetEventFn)(void *, const char *, void **);
typedef int (*PortalCreateInstanceFn)(void *, void **);
typedef int (*PortalInstanceFn)(void *);
static PortalGetEventFn g_portal_get_event = nullptr;
static PortalCreateInstanceFn g_portal_create_instance = nullptr;
static PortalInstanceFn g_portal_instance_start = nullptr;
static PortalInstanceFn g_portal_instance_release = nullptr;
static volatile unsigned g_portal_played = 0;
static volatile unsigned g_portal_play_fail = 0;
static void PortalSomPlayScript(void *studio)
{
    if (!studio || !g_portal_get_event || !g_portal_create_instance ||
        !g_portal_instance_start || !g_portal_instance_release)
        return;
    if (!PortalSomTakePending()) return;
    void *desc = nullptr;
    void *inst = nullptr;
    int r1 = g_portal_get_event(
        studio, "event:/sfx/general/jump_gate_npc", &desc);
    int r2 = (r1 == 0 && desc)
        ? g_portal_create_instance(desc, &inst) : -1;
    int r3 = (r2 == 0 && inst) ? g_portal_instance_start(inst) : -1;
    if (inst) g_portal_instance_release(inst);
    if (r3 == 0) {
        unsigned n = __sync_fetch_and_add(&g_portal_played, 1) + 1;
        if (n <= 20 || (n % 20) == 0)
            glog("portais-som: v38.128 jump_gate_npc tocado n=%u "
                 "spawn-script prio128 original teto1/7s", n);
    } else {
        unsigned n = __sync_fetch_and_add(&g_portal_play_fail, 1) + 1;
        if (n <= 5)
            glog("portais-som: v38.128 jump_gate_npc FALHOU n=%u "
                 "getEvent=%d create=%d start=%d fail-closed",
                 n, r1, r2, r3);
    }
}
static void Audio80Sample(void *studio)
{
    void *core = nullptr;
    int channels = -1, real = -1;
    float dsp = -1, stream = -1, geometry = -1, update = -1, total = -1;
    if (!studio || !g_audio80_get_low || !g_audio80_get_channels ||
        !g_audio80_get_cpu ||
        g_audio80_get_low(studio, &core) != 0 || !core ||
        g_audio80_get_channels(core, &channels, &real) != 0 ||
        channels < 0 || channels > 4096 || real < 0 || real > 4096 ||
        g_audio80_get_cpu(core, &dsp, &stream, &geometry, &update,
                          &total) != 0) {
        g_audio80.query_fail.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    int virt = channels > real ? channels - real : 0;
    g_audio80.samples.fetch_add(1, std::memory_order_relaxed);
    Audio80MaxInt(g_audio80.chan_max, channels);
    Audio80MaxInt(g_audio80.real_max, real);
    Audio80MaxInt(g_audio80.virtual_max, virt);
    if (virt > 0)
        g_audio80.virtual_pos.fetch_add(1, std::memory_order_relaxed);
    if (real >= 76)
        g_audio80.real76.fetch_add(1, std::memory_order_relaxed);
    if (real >= 80)
        g_audio80.real80.fetch_add(1, std::memory_order_relaxed);
    if (total >= 0.0f && total < 1000.0f)
        Audio80MaxInt(g_audio80.cpu_max_x100,
                      (int)(total * 100.0f + 0.5f));
    if (dsp >= 0.0f && dsp < 1000.0f)
        Audio80MaxInt(g_audio80.dsp_max_x100,
                      (int)(dsp * 100.0f + 0.5f));
    if (stream >= 0.0f && stream < 1000.0f)
        Audio80MaxInt(g_audio80.stream_max_x100,
                      (int)(stream * 100.0f + 0.5f));
    if (update >= 0.0f && update < 1000.0f)
        Audio80MaxInt(g_audio80.update_max_x100,
                      (int)(update * 100.0f + 0.5f));
    if (!g_audio80_config_logged.exchange(true,
                                          std::memory_order_relaxed)) {
        int soft = -1, rate = -1, mode = -1, raw = -1;
        if (g_audio80_get_soft_chan &&
            g_audio80_get_soft_chan(core, &soft) == 0 &&
            soft > 0 && soft <= 1024)
            g_audio80.soft_chan.store(soft, std::memory_order_relaxed);
        if (g_audio80_get_soft_fmt &&
            g_audio80_get_soft_fmt(core, &rate, &mode, &raw) == 0 &&
            rate > 0 && rate <= 192000)
            g_audio80.sample_rate.store(rate,
                                        std::memory_order_relaxed);
        glog("audio80: v38.127 config canais-software %d taxa %d "
             "(esperado 80/24000, so leitura agregada sem censo)",
             g_audio80.soft_chan.load(std::memory_order_relaxed),
             g_audio80.sample_rate.load(std::memory_order_relaxed));
    }
}
static int Audio80UpdateHook(void *studio)
{
    uint64_t t0 = Audio80NowUs();
    uint64_t last = g_audio80_last_us.exchange(t0,
                                               std::memory_order_relaxed);
    uint64_t gap = (last && t0 > last) ? t0 - last : 0;
    if (gap) Audio80MaxU64(g_audio80.gap_max_us, gap);
    int r = g_audio80_real_update ? g_audio80_real_update(studio) : 0;
    PortalSomPlayScript(studio); /* v38.128, so se pedido devido */
    uint64_t total =
        g_audio80_total.fetch_add(1, std::memory_order_relaxed) + 1;
    if ((total % 6) == 0) {
        if (gap > 1000000) {
            /* retoma apos pausa: nao amostrar nesta chamada */
            g_audio80.resume_skip.fetch_add(1,
                                            std::memory_order_relaxed);
        } else if (!g_audio80_in_sample.exchange(
                       true, std::memory_order_relaxed)) {
            Audio80Sample(studio);
            g_audio80_in_sample.store(false,
                                      std::memory_order_relaxed);
        }
    }
    uint64_t dur = Audio80NowUs() - t0; /* inclui a amostra */
    g_audio80.n.fetch_add(1, std::memory_order_relaxed);
    g_audio80.sum_us.fetch_add(dur, std::memory_order_relaxed);
    Audio80MaxU64(g_audio80.max_us, dur);
    return r;
}
static void Audio80ReportLine(char *buf, size_t cap)
{
    uint64_t n = g_audio80.n.exchange(0);
    uint64_t sum = g_audio80.sum_us.exchange(0);
    snprintf(buf, cap,
        "audio80: v38.127 updates%llu janela n%llu duravg%.3f "
        "max%.1f gapmax%.1f amostras%llu canaismax%d reaismax%d "
        "virtuaismax%d virt>0 %llu reais76 %llu reais80 %llu "
        "cpu max%.2f dsp%.2f stream%.2f update%.2f qfail%llu "
        "retoma-saltadas%llu soft%d taxa%d sem-censo",
        (unsigned long long)g_audio80_total.load(
            std::memory_order_relaxed),
        (unsigned long long)n,
        n ? sum / 1000.0 / n : 0.0,
        g_audio80.max_us.exchange(0) / 1000.0,
        g_audio80.gap_max_us.exchange(0) / 1000.0,
        (unsigned long long)g_audio80.samples.exchange(0),
        g_audio80.chan_max.exchange(0),
        g_audio80.real_max.exchange(0),
        g_audio80.virtual_max.exchange(0),
        (unsigned long long)g_audio80.virtual_pos.exchange(0),
        (unsigned long long)g_audio80.real76.exchange(0),
        (unsigned long long)g_audio80.real80.exchange(0),
        g_audio80.cpu_max_x100.exchange(0) / 100.0,
        g_audio80.dsp_max_x100.exchange(0) / 100.0,
        g_audio80.stream_max_x100.exchange(0) / 100.0,
        g_audio80.update_max_x100.exchange(0) / 100.0,
        (unsigned long long)g_audio80.query_fail.exchange(0),
        (unsigned long long)g_audio80.resume_skip.exchange(0),
        g_audio80.soft_chan.load(std::memory_order_relaxed),
        g_audio80.sample_rate.load(std::memory_order_relaxed));
}
inline void FsInstallAudio80()
{
    void *studio_lib = dlopen("libfmodstudio.so", RTLD_NOW);
    void *core_lib = dlopen("libfmod.so", RTLD_NOW);
    void *upd = studio_lib ? dlsym(studio_lib,
        "_ZN4FMOD6Studio6System6updateEv") : nullptr;
    void *get_low = studio_lib ? dlsym(studio_lib,
        "_ZNK4FMOD6Studio6System17getLowLevelSystemEPPNS_6SystemE")
        : nullptr;
    void *get_channels = core_lib ? dlsym(core_lib,
        "_ZN4FMOD6System18getChannelsPlayingEPiS1_") : nullptr;
    void *get_cpu = core_lib ? dlsym(core_lib,
        "_ZN4FMOD6System11getCPUUsageEPfS1_S1_S1_S1_") : nullptr;
    void *get_soft_chan = core_lib ? dlsym(core_lib,
        "_ZN4FMOD6System19getSoftwareChannelsEPi") : nullptr;
    void *get_soft_fmt = core_lib ? dlsym(core_lib,
        "_ZN4FMOD6System17getSoftwareFormatEPiP16FMOD_SPEAKERMODES1_")
        : nullptr;
    uintptr_t slot = gofm(0x2a19df0);
    uint32_t cur = *(volatile uint32_t *)slot;
    if (!upd || !get_low || !get_channels || !get_cpu ||
        !get_soft_chan || !get_soft_fmt ||
        cur != (uint32_t)(uintptr_t)upd) {
        glog("audio80: v38.127 medicao DESLIGADA fail-closed FMOD "
             "update NAO instalado slot 0x%08x real 0x%08lx "
             "jogo intacto hooks123 sem-censo",
             cur, (unsigned long)(uintptr_t)upd);
        return;
    }
    g_audio80_real_update = (Audio80UpdateFn)upd;
    g_audio80_get_low = (Audio80GetLowFn)get_low;
    g_audio80_get_channels = (Audio80GetChannelsFn)get_channels;
    g_audio80_get_cpu = (Audio80GetCpuFn)get_cpu;
    g_audio80_get_soft_chan = (Audio80GetSoftChanFn)get_soft_chan;
    g_audio80_get_soft_fmt = (Audio80GetSoftFmtFn)get_soft_fmt;
    g_portal_get_event = (PortalGetEventFn)(studio_lib ? dlsym(
        studio_lib, "_ZNK4FMOD6Studio6System8getEventEPKcPPNS0_16EventDescriptionE") : nullptr);
    g_portal_create_instance = (PortalCreateInstanceFn)(studio_lib ? dlsym(
        studio_lib, "_ZNK4FMOD6Studio16EventDescription14createInstanceEPPNS0_13EventInstanceE") : nullptr);
    g_portal_instance_start = (PortalInstanceFn)(studio_lib ? dlsym(
        studio_lib, "_ZN4FMOD6Studio13EventInstance5startEv") : nullptr);
    g_portal_instance_release = (PortalInstanceFn)(studio_lib ? dlsym(
        studio_lib, "_ZN4FMOD6Studio13EventInstance7releaseEv") : nullptr);
    if (!g_portal_get_event || !g_portal_create_instance ||
        !g_portal_instance_start || !g_portal_instance_release)
        glog("portais-som: v38.128 spawn-script DESLIGADO fail-closed simbolos FMOD Studio em falta latch-por-leva intacto jogo intacto");
    else
        glog("portais-som: v38.128 spawn-script armado getEvent jump_gate_npc prio128 original sem-censo fail-closed");
    HookGotImport(0x2a19df0, (uintptr_t)&Audio80UpdateHook,
                  "audio80::FMOD::Studio::System::update");
    glog("audio80: v38.127 medicao agregada instalada GOT update "
         "base1/6 canais reais virtuais CPU FMOD agregados10s "
         "sem-censo sem-grafo retoma-saltada hooks123");
}
static char g_audio80_report_pending[1024];
static bool g_audio80_report_ready = false;

/* v38.130 OpenGL melhorias: anisotropia paridade (GOT
 * glTexParameteri 0x2a187ac censado R_ARM_JUMP_SLOT; real via
 * libGLESv3 verificado, slot diferente = nao toca fail-closed),
 * so MIN_FILTER mipmap-linear, clamp ao maximo consultado
 * glGetFloatv(0x84ff), alvo menu aniso; cache shader hit
 * agregado (glProgramBinary=hit, glCompileShader=miss,
 * glLinkProgram, glGetProgramBinary=gravacao) sem censo/grafo;
 * transicao agregada gaps step. MSAA/sombra/HDR inviaveis fora. */
typedef void (*GlTexParameteriFn)(uint32_t, uint32_t, int);
typedef void (*GlTexParameterfFn)(uint32_t, uint32_t, float);
typedef void (*GlGetFloatvFn)(uint32_t, float *);
typedef void (*GlShaderFn)(uint32_t);
typedef void (*GlProgramBinaryFn)(uint32_t, uint32_t, const void *, int);
typedef void (*GlGetProgramBinaryFn)(uint32_t, int, int *, uint32_t *, void *);
static GlTexParameteriFn g_gl_real_texparami = nullptr;
static GlTexParameterfFn g_gl_texparamf = nullptr;
static GlGetFloatvFn g_gl_getfloatv = nullptr;
static GlShaderFn g_gl_real_compile = nullptr, g_gl_real_link = nullptr;
static GlProgramBinaryFn g_gl_real_progbin = nullptr;
static GlGetProgramBinaryFn g_gl_real_getprogbin = nullptr;
static std::atomic<uint64_t> g_gl_aniso_altered{0}, g_gl_aniso_skipped{0};
static std::atomic<uint32_t> g_gl_aniso_limit_bits{0};
static std::atomic<uint64_t> g_gl_cache_hit{0}, g_gl_cache_miss{0};
static std::atomic<uint64_t> g_gl_cache_link{0}, g_gl_cache_store{0};
static std::atomic<uint64_t> g_gl_cache_hit_us{0}, g_gl_cache_miss_us{0};
static std::atomic<uint64_t> g_trans_gap_n{0}, g_trans_gap_sum_us{0};
/* v38.133 teste 120: histograma agregado intervalos de passo, sem censo */
static std::atomic<uint64_t> g_fps120_le10{0}, g_fps120_le14{0}, g_fps120_le20{0}, g_fps120_gt20{0};
static std::atomic<uint64_t> g_trans_gap_max_us{0};
static void GlTexParameteriHook(uint32_t target, uint32_t pname, int param)
{
    if (g_gl_real_texparami) g_gl_real_texparami(target, pname, param);
    bool mipmap_linear = pname == 0x2801 &&
        (param == 0x2701 || param == 0x2703);
    if (!mipmap_linear || g_menu_aniso <= 0 || !g_gl_texparamf ||
        !g_gl_getfloatv) {
        g_gl_aniso_skipped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    float limit = 0.0f;
    uint32_t bits = g_gl_aniso_limit_bits.load(std::memory_order_relaxed);
    memcpy(&limit, &bits, 4);
    if (limit <= 1.0f) {
        g_gl_getfloatv(0x84ff, &limit);
        if (!(limit > 1.0f && limit <= 1024.0f)) {
            g_gl_aniso_skipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        memcpy(&bits, &limit, 4);
        g_gl_aniso_limit_bits.store(bits, std::memory_order_relaxed);
        glog("opengl-aniso: v38.130 suporte limite=%.2f alvo=%d clamp fail-closed so-mipmap-linear",
             (double)limit, g_menu_aniso);
    }
    float applied = limit < (float)g_menu_aniso ? limit : (float)g_menu_aniso;
    g_gl_texparamf(target, 0x84fe, applied);
    uint64_t n = g_gl_aniso_altered.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1 || n == 10 || n == 50 || n == 100 || n % 100 == 0)
        glog("opengl-aniso: v38.130 texturas alteradas=%llu ignoradas=%llu aplicado=%.2f limite=%.2f alvo=%d",
             (unsigned long long)n,
             (unsigned long long)g_gl_aniso_skipped.load(std::memory_order_relaxed),
             (double)applied, (double)limit, g_menu_aniso);
}
static void GlCompileHook(uint32_t s) {
    uint64_t t0 = FsWallUs();
    if (g_gl_real_compile) g_gl_real_compile(s);
    g_gl_cache_miss.fetch_add(1, std::memory_order_relaxed);
    g_gl_cache_miss_us.fetch_add(FsWallUs() - t0, std::memory_order_relaxed);
}
static void GlLinkHook(uint32_t p) {
    if (g_gl_real_link) g_gl_real_link(p);
    g_gl_cache_link.fetch_add(1, std::memory_order_relaxed);
}
static void GlProgramBinaryHook(uint32_t p, uint32_t fmt, const void *bin, int len) {
    uint64_t t0 = FsWallUs();
    if (g_gl_real_progbin) g_gl_real_progbin(p, fmt, bin, len);
    g_gl_cache_hit.fetch_add(1, std::memory_order_relaxed);
    g_gl_cache_hit_us.fetch_add(FsWallUs() - t0, std::memory_order_relaxed);
}
static void GlGetProgramBinaryHook(uint32_t p, int buf, int *len, uint32_t *fmt, void *bin) {
    if (g_gl_real_getprogbin) g_gl_real_getprogbin(p, buf, len, fmt, bin);
    g_gl_cache_store.fetch_add(1, std::memory_order_relaxed);
}
inline bool GlGotInstall(uint32_t got, const char *name, uintptr_t hook, void **real_out)
{
    void *h = dlopen("libGLESv3.so", RTLD_NOW);
    void *real = h ? dlsym(h, name) : nullptr;
    if (!real) real = dlsym(RTLD_DEFAULT, name);
    uintptr_t slot = gofm(got);
    uint32_t cur = *(volatile uint32_t *)slot;
    if (!real || cur != (uint32_t)(uintptr_t)real) {
        glog("opengl: v38.130 %s DESLIGADO fail-closed slot 0x%08x real 0x%08lx GOT intocada jogo intacto",
             name, cur, (unsigned long)(uintptr_t)real);
        return false;
    }
    *real_out = real;
    HookGotImport(got, hook, name);
    return true;
}
inline void FsInstallOpenGlMenu()
{
    void *h = dlopen("libGLESv3.so", RTLD_NOW);
    g_gl_texparamf = (GlTexParameterfFn)(h ? dlsym(h, "glTexParameterf") : nullptr);
    g_gl_getfloatv = (GlGetFloatvFn)(h ? dlsym(h, "glGetFloatv") : nullptr);
    bool a = GlGotInstall(0x2a187ac, "glTexParameteri",
                          (uintptr_t)&GlTexParameteriHook,
                          (void **)&g_gl_real_texparami);
    bool b = GlGotInstall(0x2a18a1c, "glCompileShader",
                          (uintptr_t)&GlCompileHook, (void **)&g_gl_real_compile);
    bool c = GlGotInstall(0x2a18a2c, "glLinkProgram",
                          (uintptr_t)&GlLinkHook, (void **)&g_gl_real_link);
    bool d = GlGotInstall(0x2a18904, "glProgramBinary",
                          (uintptr_t)&GlProgramBinaryHook,
                          (void **)&g_gl_real_progbin);
    bool e = GlGotInstall(0x2a188dc, "glGetProgramBinary",
                          (uintptr_t)&GlGetProgramBinaryHook,
                          (void **)&g_gl_real_getprogbin);
    glog("opengl-menu: v38.130 instalado aniso=%d texparami=%d cache-hit compile=%d link=%d progbin=%d getprogbin=%d transicao-agregada sem-censo semacelerar120 v38.135 boost-so-entrada-missao proto media60 teto-avanco16.667 fps=%d renderer=%s hooks123",
         g_menu_aniso, a, b, c, d, e, g_menu_fps,
         g_menu_renderer_vulkan ? "vulkan" : "opengl");
}
static char g_fs_report_pending[2048];
static char g_opengl_report_pending[1024];
static bool g_opengl_report_ready = false;
static bool g_fs_report_ready = false;
inline void FsFlushReport()
{
    char buf[2048];
    char abuf[1024];
    bool have_frames = false;
    bool have_audio80 = false;
    char gbuf[1024]; bool have_gl = false;
    {
        std::lock_guard<std::mutex> lock(g_fs_mutex);
        if (g_fs_report_ready) {
            memcpy(buf, g_fs_report_pending, sizeof(buf));
            g_fs_report_ready = false;
            have_frames = true;
        }
        if (g_audio80_report_ready) {
            memcpy(abuf, g_audio80_report_pending, sizeof(abuf));
            g_audio80_report_ready = false;
            have_audio80 = true;
        }
        if (g_opengl_report_ready) {
            memcpy(gbuf, g_opengl_report_pending, sizeof(gbuf));
            g_opengl_report_ready = false;
            have_gl = true;
        }
    }
    if (have_frames)
        glog("%s", buf); /* v38.64: escrita fora do mutex do frame */
    if (have_audio80)
        glog("%s", abuf); /* v38.127 audio80 agregado 10s */
    if (have_gl)
        glog("%s", gbuf); /* v38.130 opengl/cache/transicao 10s */
}
inline void FsMaybeReport(FsClock::time_point now)  // g_fs_mutex held
{
    if (g_fs_report == FsClock::time_point{}) g_fs_report = now;
    if (now - g_fs_report < std::chrono::seconds(10)) return;
    g_fs_report = now;
    if (g_fs_step.count == 0 && g_fs_swap.count == 0) return;
    uint64_t fences_created = 0, fences_retired = 0;
    size_t fences_alive = 0;
    FenceStatsSnapshot(&fences_created, &fences_retired, &fences_alive);
    snprintf(g_fs_report_pending, sizeof(g_fs_report_pending),
         "frames: v38.72 vsync %u (to game %u, late %u, longest %.1f ms) | "
         "step %u (late %u, longest gap %.1f ms) hist[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u] "
         "stepdur v38.115 n %llu avg %.3f max %.3f >16.7 %llu >25 %llu >33 %llu | "
         "swap %u (late %u, longest %.1f ms) hist[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u] "
         "steps/swap[%u,%u,%u,%u] | "
         "clock rate %.2f behind fim %.1f max %.1f avg %.1f extra avg %.3f "
         "min %.3f max %.3f clamp+ %llu clamp- %llu dt avg %.3f min %.3f max %.3f "
         "dthist[%u,%u,%u,%u,%u,%u,%u] hard %u gap %u rateinv %u smooth %llu%s | "
         "relogio-vk v38.116 adapt %d n %llu ema %.3f piso16.667 teto25 | "
         "espera v38.115 n %llu parede %.3f cpu %.3f espera %.3f max %.3f >4 %llu >8 %llu "
         "render_n %llu pre %.3f/%.3f/%.3f rend %.3f/%.3f/%.3f rendmax %.3f "
         "swap_n %llu swap %.3f/%.3f/%.3f max %.3f tid_igual %llu tid_dif %llu "
         "gap_passo_swap %.3f max %.3f gap_swap_passo %.3f max %.3f ctx_vol %.2f ctx_invol %.2f | "
         "fds %d | fences alive %zu created %llu retired %llu",
         g_fs_vsync.count, g_fs_vsync_passed, g_fs_vsync.long_count,
         g_fs_vsync.max_ms, g_fs_step.count, g_fs_step.long_count,
         g_fs_step.max_ms,
         g_fs_step.hist[0], g_fs_step.hist[1], g_fs_step.hist[2],
         g_fs_step.hist[3], g_fs_step.hist[4], g_fs_step.hist[5],
         g_fs_step.hist[6], g_fs_step.hist[7], g_fs_step.hist[8],
         g_fs_step.hist[9],
         (unsigned long long)g_fs_stepdur_n.load(),
         g_fs_stepdur_n.load() ? g_fs_stepdur_sum_us.load() / 1000.0 /
                                     g_fs_stepdur_n.load() : 0.0,
         g_fs_stepdur_max_us.load() / 1000.0,
         (unsigned long long)g_fs_stepdur_gt167.load(),
         (unsigned long long)g_fs_stepdur_gt25.load(),
         (unsigned long long)g_fs_stepdur_gt33.load(),
         g_fs_swap.count, g_fs_swap.long_count, g_fs_swap.max_ms,
         g_fs_swap.hist[0], g_fs_swap.hist[1], g_fs_swap.hist[2],
         g_fs_swap.hist[3], g_fs_swap.hist[4], g_fs_swap.hist[5],
         g_fs_swap.hist[6], g_fs_swap.hist[7], g_fs_swap.hist[8],
         g_fs_swap.hist[9],
         g_fs_steps_per_swap[0], g_fs_steps_per_swap[1],
         g_fs_steps_per_swap[2], g_fs_steps_per_swap[3],
         g_fs_rate_last, g_fs_behind_last, g_fs_behind_max,
         g_fs_behind_n ? g_fs_behind_sum / g_fs_behind_n : 0.0,
         g_fs_extra_n ? g_fs_extra_sum / g_fs_extra_n : 0.0,
         g_fs_extra_min, g_fs_extra_max,
         (unsigned long long)g_fs_clamp_pos,
         (unsigned long long)g_fs_clamp_neg,
         g_fs_extra_n ? g_fs_dt_sum / g_fs_extra_n : 0.0,
         g_fs_dt_min, g_fs_dt_max,
         g_fs_dt_hist[0], g_fs_dt_hist[1], g_fs_dt_hist[2],
         g_fs_dt_hist[3], g_fs_dt_hist[4], g_fs_dt_hist[5],
         g_fs_dt_hist[6], g_fs_resyncs, g_fs_gap_resyncs,
         g_fs_rate_invalid,
         (unsigned long long)g_fs_smooth_n,
         !kSteadyFrameTime ? "" : g_fs_resyncs ? " resynced" : " steady",
         g_p116_vulkan_clock, (unsigned long long)g_fs_adapt_n,
         g_fs_period_ema,
         (unsigned long long)g_fs_cpu.n.load(),
         g_fs_cpu.n.load() ? g_fs_cpu.wall_sum.load() / 1000.0 / g_fs_cpu.n.load() : 0.0,
         g_fs_cpu.n.load() ? g_fs_cpu.cpu_sum.load() / 1000.0 / g_fs_cpu.n.load() : 0.0,
         g_fs_cpu.n.load() ? g_fs_cpu.wait_sum.load() / 1000.0 / g_fs_cpu.n.load() : 0.0,
         g_fs_cpu.wait_max.load() / 1000.0,
         (unsigned long long)g_fs_cpu.wait_gt4.load(),
         (unsigned long long)g_fs_cpu.wait_gt8.load(),
         (unsigned long long)g_fs_cpu.render_n.load(),
         g_fs_cpu.render_n.load() ? g_fs_cpu.pre_wall.load() / 1000.0 / g_fs_cpu.render_n.load() : 0.0,
         g_fs_cpu.render_n.load() ? g_fs_cpu.pre_cpu.load() / 1000.0 / g_fs_cpu.render_n.load() : 0.0,
         g_fs_cpu.render_n.load() ? g_fs_cpu.pre_wait.load() / 1000.0 / g_fs_cpu.render_n.load() : 0.0,
         g_fs_cpu.render_n.load() ? g_fs_cpu.rend_wall.load() / 1000.0 / g_fs_cpu.render_n.load() : 0.0,
         g_fs_cpu.render_n.load() ? g_fs_cpu.rend_cpu.load() / 1000.0 / g_fs_cpu.render_n.load() : 0.0,
         g_fs_cpu.render_n.load() ? g_fs_cpu.rend_wait.load() / 1000.0 / g_fs_cpu.render_n.load() : 0.0,
         g_fs_cpu.rend_wait_max.load() / 1000.0,
         (unsigned long long)g_fs_cpu.swap_n.load(),
         g_fs_cpu.swap_n.load() ? g_fs_cpu.swap_wall.load() / 1000.0 / g_fs_cpu.swap_n.load() : 0.0,
         g_fs_cpu.swap_n.load() ? g_fs_cpu.swap_cpu.load() / 1000.0 / g_fs_cpu.swap_n.load() : 0.0,
         g_fs_cpu.swap_n.load() ? g_fs_cpu.swap_wait.load() / 1000.0 / g_fs_cpu.swap_n.load() : 0.0,
         g_fs_cpu.swap_max.load() / 1000.0,
         (unsigned long long)g_fs_cpu.swap_same_tid.load(),
         (unsigned long long)g_fs_cpu.swap_diff_tid.load(),
         g_fs_cpu.gap_step_swap_n.load() ? g_fs_cpu.gap_step_swap_sum.load() / 1000.0 / g_fs_cpu.gap_step_swap_n.load() : 0.0,
         g_fs_cpu.gap_step_swap_max.load() / 1000.0,
         g_fs_cpu.gap_swap_step_n.load() ? g_fs_cpu.gap_swap_step_sum.load() / 1000.0 / g_fs_cpu.gap_swap_step_n.load() : 0.0,
         g_fs_cpu.gap_swap_step_max.load() / 1000.0,
         g_fs_cpu.n.load() ? (double)g_fs_cpu.ctx_vol.load() / g_fs_cpu.n.load() : 0.0,
         g_fs_cpu.n.load() ? (double)g_fs_cpu.ctx_invol.load() / g_fs_cpu.n.load() : 0.0,
         -1, fences_alive, (unsigned long long)fences_created,
         (unsigned long long)fences_retired);
    {
        uint64_t hit = g_gl_cache_hit.load(), miss = g_gl_cache_miss.load();
        snprintf(g_opengl_report_pending, sizeof(g_opengl_report_pending),
            "opengl-menu: v38.130 renderer=%s fps=%d aniso-alvo=%d aniso-alteradas=%llu aniso-ignoradas=%llu cache-hit=%llu cache-miss-compile=%llu link=%llu store=%llu hit-us=%llu miss-us=%llu transicao-gaps=%llu gap-soma-ms=%.1f gap-max-ms=%.1f fps120-passo<=10ms=%llu <=14ms=%llu <=20ms=%llu >20ms=%llu semacelerar120-aplicado=%llu semacelerar60-teto=%llu pacing60 sem-censo",
            g_menu_renderer_vulkan ? "vulkan" : "opengl", g_menu_fps, g_menu_aniso,
            (unsigned long long)g_gl_aniso_altered.load(),
            (unsigned long long)g_gl_aniso_skipped.load(),
            (unsigned long long)hit, (unsigned long long)miss,
            (unsigned long long)g_gl_cache_link.load(),
            (unsigned long long)g_gl_cache_store.load(),
            (unsigned long long)g_gl_cache_hit_us.load(),
            (unsigned long long)g_gl_cache_miss_us.load(),
            (unsigned long long)g_trans_gap_n.load(),
            g_trans_gap_sum_us.load() / 1000.0,
            g_trans_gap_max_us.load() / 1000.0,
            (unsigned long long)g_fps120_le10.load(),
            (unsigned long long)g_fps120_le14.load(),
            (unsigned long long)g_fps120_le20.load(),
            (unsigned long long)g_fps120_gt20.load(),
            (unsigned long long)g_fs_boost_applied,
            (unsigned long long)g_fs_advance_clamped60);
        g_opengl_report_ready = true;
    }
    g_fs_report_ready = true;
    Audio80ReportLine(g_audio80_report_pending,
                      sizeof(g_audio80_report_pending));
    g_audio80_report_ready = true;
    g_fs_resyncs = 0;
    g_fs_frame_fixes = 0;
    g_fs_vsync.Reset();
    g_fs_step.Reset();
    g_fs_swap.Reset();
    g_fs_vsync_passed = 0;
    g_fs_behind_n = 0; g_fs_behind_sum = g_fs_behind_max = 0.0;
    g_fs_extra_n = g_fs_smooth_n = 0;
    g_fs_extra_sum = g_fs_extra_min = g_fs_extra_max = 0.0;
    g_fs_dt_sum = g_fs_dt_min = g_fs_dt_max = 0.0;
    for (int i = 0; i < 4; i++) g_fs_steps_per_swap[i] = 0;
    g_fs_gap_resyncs = g_fs_rate_invalid = 0;
    g_fs_clamp_pos = g_fs_clamp_neg = 0;
    for (int i = 0; i < 7; i++) g_fs_dt_hist[i] = 0;
    g_fs_adapt_n = 0;
    g_fs_cpu.Reset();
    g_fs_stepdur_n.store(0); g_fs_stepdur_sum_us.store(0);
    g_fs_stepdur_max_us.store(0); g_fs_stepdur_gt167.store(0);
    g_fs_stepdur_gt25.store(0); g_fs_stepdur_gt33.store(0);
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

inline void FsAdvanceFixedClock(double step_ms, double interval_ms)  // g_fs_mutex held
{
    double wall = FsWallMs();
    /* v38.116: liga adaptativo so Vulkan provado a apresentar
     * (swap0+fences0, assinatura do log v38.115); swap = OpenGL. */
    if (!g_p116_vulkan_clock && !g_fs_adapt_tried && g_vulkan_active &&
        g_vulkan_proved) {
        g_fs_adapt_tried = 1;
        if (g_fs_swap_total == 0) {
        uint64_t fc = 0, fr = 0; size_t fa = 0;
        FenceStatsSnapshot(&fc, &fr, &fa);
        if (fc == 0 && fa == 0) {
            g_p116_vulkan_clock = 1;
            g_fs_period_ema = kFsFrameMs;
            g_fs_adapt_log_pending = 1;
        }
        }
    } else if (g_p116_vulkan_clock && g_fs_swap_total > 0) {
        g_p116_vulkan_clock = 0;
        g_fs_adapt_log_pending = -1;
    }
    /* v38.135: janela de entrada de missao so fps>60 (proto limpo,
     * sem deref). Arma na transicao -1->>=1; proto<1 fecha. */
    int proto135 = -1;
    if (g_menu_fps > 60) {
        proto135 = p116_current_proto_type();
        if (g_fs_proto_prev < 1 && proto135 >= 1) {
            g_fs_boost_deadline = wall + 2000.0;
            g_fs_boost_suspended = 0;
            FsRingClear();
        }
        if (proto135 < 1) g_fs_boost_deadline = -1.0e18;
        g_fs_proto_prev = proto135;
    }
    if (g_fs_fixed_clock < 0.0) {
        g_fs_fixed_clock = std::floor(wall);
        g_p116_clock_dt_ms = step_ms;
    } else if (interval_ms > 150.0) {
        /* Gap unico >150ms = pausa/transicao: ressync dentro do
         * loading, behind_post=banda morta, sem 24s a +3%.
         * v38.135: renovacao da janela SO neste gap e so com a
         * janela ainda ativa em missao (pausa isolada fora da
         * entrada nao arma nada); anel limpo, gap nao entra na
         * media60. */
        if (g_menu_fps > 60) {
            if (proto135 >= 1 && wall <= g_fs_boost_deadline)
                g_fs_boost_deadline = wall + 2000.0;
            FsRingClear();
        }
        g_fs_fixed_clock = std::floor(wall - step_ms);
        g_fs_gap_resyncs++;
        g_fs_behind_last = wall - g_fs_fixed_clock;
        g_p116_clock_dt_ms = step_ms;
    } else {
        /* v38.66/v38.67 ressync suave: correccao proporcional limitada em
         * vez de acumular ate ao salto de 1s. extra=(behind-step)*1%
         * clamp [-1%,+3%] do step (60Hz: [-0.167,+0.500]ms/step).
         * Defice 6 steps/10s (596 vs 602) equilibra behind ~28ms;
         * pausa/transicao recupera a +3% sem salto. Hard resync so
         * >1000ms atras (pausa longa) ou >4 frames a frente. */
        double behind_pre = wall - g_fs_fixed_clock;
        double extra, dt;
        if (g_p116_vulkan_clock || g_menu_fps > 60) { /* v38.133: 120 adaptativo piso8.333 teto25 dois renderizadores; tela segura 60 = dt16.667 sem acelerar */
            /* v38.116 adaptativo: dt segue periodo real suavizado,
             * piso16.667 (nunca acelera alem de 60) teto25 (1.5x
             * nominal, degrau seguro Joelmir; 33.3 so com prova).
             * Correccao atraso ate +0.5 dentro do teto. Intervalo
             * fora 8..50ms (spike/transicao) nao alimenta EMA. */
            if (interval_ms >= (g_menu_fps > 60 ? 4.0 : 8.0) && interval_ms <= 50.0) {
                double alpha = interval_ms > g_fs_period_ema
                                   ? 0.125 : 0.25;
                g_fs_period_ema +=
                    (interval_ms - g_fs_period_ema) * alpha;
            }
            double cap_ms = 1000.0 / (double)g_menu_fps;
            double base = std::max(cap_ms,
                                   std::min(std::max(25.0, cap_ms), g_fs_period_ema));
            if (g_menu_fps > 60) {
                /* v38.135 sem-acelerar: media60 + boost so entrada */
                if (interval_ms > 0.0) FsRingPush(interval_ms);
                double base_fast = base;
                double mean60 = g_fs_ring_n
                    ? g_fs_ring_sum / (double)g_fs_ring_n : base_fast;
                double base_mean = std::max(cap_ms,
                                            std::min(25.0, mean60));
                int window = proto135 >= 1 &&
                             wall <= g_fs_boost_deadline;
                if (window && g_fs_ring_n >= 30 &&
                    FsRingMeanLast(30) < 1000.0 / 90.0) {
                    window = 0; /* saida rapida media30 >90/s */
                    g_fs_boost_deadline = -1.0e18;
                }
                if (behind_pre < -33.0) g_fs_boost_suspended = 1;
                if (g_fs_boost_suspended && behind_pre >= 0.0)
                    g_fs_boost_suspended = 0;
                int boost = window && !g_fs_boost_suspended &&
                            behind_pre > 0.0;
                if (boost) base = std::max(base_fast, base_mean);
                extra = (behind_pre - base) * 0.01;
                if (extra < 0.0) extra = 0.0;
                double extra_cap = 0.01 * base; /* 1% a 120 */
                if (extra > extra_cap) {
                    extra = extra_cap; g_fs_clamp_pos++;
                }
                dt = std::min(25.0, base + extra);
                /* teto de avanco: behind_post >= -16.667 sempre */
                double advance_cap = behind_pre + 16.667;
                if (dt > advance_cap)
                    dt = advance_cap > 0.0 ? advance_cap : 0.0;
                if (boost && base_mean > base_fast + 0.001 &&
                    dt > base_fast + 0.001)
                    g_fs_boost_applied++;
            } else {
                extra = (behind_pre - base) * 0.01;
                if (extra < 0.0) extra = 0.0;
                if (extra > 0.5) { extra = 0.5; g_fs_clamp_pos++; }
                dt = std::min(std::max(25.0, cap_ms), base + extra);
            }
            g_fs_adapt_n++;
        } else {
            extra = (behind_pre - step_ms) * 0.01;
            double lo = -0.01 * step_ms, hi = 0.03 * step_ms;
            if (extra < lo) { extra = lo; g_fs_clamp_neg++; }
            if (extra > hi) { extra = hi; g_fs_clamp_pos++; }
            dt = step_ms + extra;
        }
        if (g_menu_fps <= 60) {
            /* v38.140 teto de avanco fps<=60: behind_post>=-16.667 */
            double advance_cap60 = behind_pre + 16.667;
            if (dt > advance_cap60) {
                dt = advance_cap60 > 0.0 ? advance_cap60 : 0.0;
                g_fs_advance_clamped60++;
            }
        }
        g_p116_clock_dt_ms = dt;
        g_fs_fixed_clock += dt;
        double behind = wall - g_fs_fixed_clock;
        g_fs_behind_n++;
        g_fs_behind_sum += behind;
        g_fs_behind_last = behind;
        if (behind > g_fs_behind_max) g_fs_behind_max = behind;
        if (g_fs_extra_n == 0 || extra < g_fs_extra_min)
            g_fs_extra_min = extra;
        if (g_fs_extra_n == 0 || extra > g_fs_extra_max)
            g_fs_extra_max = extra;
        if (g_fs_extra_n == 0 || dt < g_fs_dt_min) g_fs_dt_min = dt;
        if (g_fs_extra_n == 0 || dt > g_fs_dt_max) g_fs_dt_max = dt;
        g_fs_extra_n++;
        g_fs_extra_sum += extra;
        g_fs_dt_sum += dt;
        if (extra > 0.001 || extra < -0.001) g_fs_smooth_n++;
        /* v38.135/v38.140: sem perdao do avanco em qualquer fps
         * (behind negativo nunca repoe o relogio; teto de avanco
         * impede la chegar, boost120 desliga atras de -33 ate
         * behind>=0). Hard so atraso >1000ms. */
        if (behind > 1000.0) {
            g_fs_fixed_clock = std::floor(wall);
            g_fs_resyncs++;
            g_fs_behind_last = wall - g_fs_fixed_clock;
        }
    }
    g_fs_frame_clock = g_fs_fixed_clock;
    tl_fs_frame_time = static_cast<uint64_t>(g_fs_fixed_clock);
    tl_fs_frame_time_pending = true;
    if (g_fs_prev_frame_time && tl_fs_frame_time >= g_fs_prev_frame_time) {
        uint64_t dti = tl_fs_frame_time - g_fs_prev_frame_time;
        int b = dti == 0 ? 0 : dti < 16 ? 1 : dti == 16 ? 2
                : dti == 17 ? 3 : dti <= 33 ? 4 : dti <= 66 ? 5 : 6;
        g_fs_dt_hist[b]++;
    }
    g_fs_prev_frame_time = tl_fs_frame_time;
}

static void FsStepProbe(uint32_t app)
{
    FsClock::time_point now = FsClock::now();
    std::unique_lock<std::mutex> lock(g_fs_mutex);
    double interval_ms = g_fs_last_step == FsClock::time_point{}
        ? 0.0
        : std::chrono::duration<double, std::milli>(now - g_fs_last_step)
              .count();
    if (interval_ms > 50.0 && interval_ms < 10000.0) {
        uint64_t us = (uint64_t)(interval_ms * 1000.0);
        g_trans_gap_n.fetch_add(1, std::memory_order_relaxed);
        g_trans_gap_sum_us.fetch_add(us, std::memory_order_relaxed);
        uint64_t cur = g_trans_gap_max_us.load(std::memory_order_relaxed);
        while (us > cur && !g_trans_gap_max_us.compare_exchange_weak(cur, us, std::memory_order_relaxed)) {}
    }
    if (g_menu_fps > 60 && interval_ms > 0.0 && interval_ms < 1000.0) {
        if (interval_ms <= 10.0) g_fps120_le10.fetch_add(1, std::memory_order_relaxed);
        else if (interval_ms <= 14.0) g_fps120_le14.fetch_add(1, std::memory_order_relaxed);
        else if (interval_ms <= 20.0) g_fps120_le20.fetch_add(1, std::memory_order_relaxed);
        else g_fps120_gt20.fetch_add(1, std::memory_order_relaxed);
    }
    g_fs_last_step = now;
    g_fs_step.Tick(now);
    g_fs_steps_since_swap++;
    FsMaybeReport(now);  // also driven from the step probe, so the
                         // "frames:" lines appear even if the swap
                         // hook is not installed
    if (!kSteadyFrameTime) { lock.unlock(); FsFlushReport(); return; }
    float rate = 0.0f;
    if (app) {
        uint32_t bits = *(volatile uint32_t *)(app + 0xb4);
        memcpy(&rate, &bits, 4);
    }
    g_fs_rate_last = rate;
    if (rate >= 1.0f && rate <= 240.0f) {
        FsAdvanceFixedClock(1000.0 / (double)g_menu_fps, interval_ms); (void)rate;
    } else {
        g_fs_rate_invalid++;
        g_fs_fixed_clock = -1.0;
        FsAdvanceFrameClock();
    }
    int adapt_log = g_fs_adapt_log_pending;
    g_fs_adapt_log_pending = 0;
    lock.unlock();
    if (adapt_log > 0)
        glog("relogio-vk: v38.116 adaptativo LIGADO Vulkan provado swap0 fences0 dt piso16.667 teto25 ema periodo real decisao-IA100ms respiro5s; OpenGL intacto");
    else if (adapt_log < 0)
        glog("relogio-vk: v38.116 adaptativo DESLIGADO swap apareceu (OpenGL) relogio antigo v38.115");
    FsFlushReport();
}

static uint64_t g_menu_last_step_us = 0;
static void MenuFpsPace(void)
{
    if (g_menu_fps > 60) { g_menu_last_step_us = FsWallUs(); return; }
    /* v38.140: pacing por prazo tambem a 60 (tela120Hz nao segura
     * os passos no present; sem isto mundo ate 1.73x no hangar). */
    uint64_t period = 1000000u / (uint64_t)g_menu_fps;
    uint64_t now = FsWallUs();
    if (g_menu_last_step_us && now > g_menu_last_step_us &&
        now - g_menu_last_step_us < period) {
        uint64_t wait = period - (now - g_menu_last_step_us);
        if (wait > 1000) usleep((useconds_t)(wait - 500));
        while (FsWallUs() - g_menu_last_step_us < period) { }
    }
    g_menu_last_step_us = FsWallUs();
}
static void FsStepWrap(uint32_t app)
{
    MenuFpsPace(); /* v38.130 fps30/45 + v38.140 fps60 pacing prazo */
    VkLimpaPoll(); /* v38.123 troca BSS fora de mutex, 9 leituras */
    FsStepProbe(app);  // ordem relogio suave identica
    if (!g_fs_step_tramp) return;
    FsClock::time_point t0 = FsClock::now();
    tl_fs_step_active = true;
    tl_vkl_dwait_in_step = 0; /* v38.120 primeiro dwait do step */
    tl_fs_step_wall0 = FsWallUs();
    {
        uint64_t prev_start = g_vkl_last_step_start_us.exchange(
            tl_fs_step_wall0, std::memory_order_relaxed);
        if (prev_start && (tl_fs_step_wall0 <= prev_start ||
                           tl_fs_step_wall0 - prev_start > 50000))
            VkLimpaDisturb(); /* v38.118 gap/pausa: dwait real */
    }
    tl_fs_step_cpu0 = FsThreadCpuUs();
    tl_fs_render_seen = false;
    tl_fs_render_wall = tl_fs_render_cpu = 0;
    FsCtxSwitches(&tl_fs_ctx_vol0, &tl_fs_ctx_invol0);
    g_fs_step_tid.store(gettid(), std::memory_order_relaxed);
    {
        uint64_t last_swap = g_fs_last_swap_end_wall.load(std::memory_order_relaxed);
        if (last_swap && tl_fs_step_wall0 > last_swap && tl_fs_step_wall0 - last_swap < 1000000) {
            uint64_t gap = tl_fs_step_wall0 - last_swap;
            g_fs_cpu.gap_swap_step_n.fetch_add(1, std::memory_order_relaxed);
            g_fs_cpu.gap_swap_step_sum.fetch_add(gap, std::memory_order_relaxed);
            FsCpuMax(g_fs_cpu.gap_swap_step_max, gap);
        }
    }
    ((void (*)(uint32_t))g_fs_step_tramp)(app);
    VulkanProofOfLife(); /* v38.116: limpa marcador apos 120 steps; adaptativo liga no step seguinte se swap0/fences0 */
    uint64_t wall1 = FsWallUs(), cpu1 = FsThreadCpuUs();
    long vol1 = 0, invol1 = 0;
    FsCtxSwitches(&vol1, &invol1);
    tl_fs_step_active = false;
    VkCacheMaybeSave(); /* v38.120 quiet5s thread separada */
    g_fs_last_step_end_wall.store(wall1, std::memory_order_relaxed);
    if (wall1 > tl_fs_step_wall0 &&
        wall1 - tl_fs_step_wall0 <= 50000) {
        if (g_vkl_steady_steps.load(std::memory_order_relaxed) <
            100000)
            g_vkl_steady_steps.fetch_add(1,
                                         std::memory_order_relaxed);
    } else {
        VkLimpaDisturb(); /* v38.118 step longo: dwait real */
    }
    uint64_t us = (uint64_t)std::chrono::duration_cast<
        std::chrono::microseconds>(FsClock::now() - t0).count();
    if (us >= 1000000) return;
    {
        uint64_t wall = wall1 - tl_fs_step_wall0;
        uint64_t cpu = cpu1 - tl_fs_step_cpu0;
        uint64_t wait = wall > cpu ? wall - cpu : 0;
        g_fs_cpu.n.fetch_add(1, std::memory_order_relaxed);
        g_fs_cpu.wall_sum.fetch_add(wall, std::memory_order_relaxed);
        g_fs_cpu.cpu_sum.fetch_add(cpu, std::memory_order_relaxed);
        g_fs_cpu.wait_sum.fetch_add(wait, std::memory_order_relaxed);
        FsCpuMax(g_fs_cpu.wait_max, wait);
        if (wait > 4000) g_fs_cpu.wait_gt4.fetch_add(1, std::memory_order_relaxed);
        if (wait > 8000) g_fs_cpu.wait_gt8.fetch_add(1, std::memory_order_relaxed);
        if (vol1 > tl_fs_ctx_vol0)
            g_fs_cpu.ctx_vol.fetch_add((uint64_t)(vol1 - tl_fs_ctx_vol0), std::memory_order_relaxed);
        if (invol1 > tl_fs_ctx_invol0)
            g_fs_cpu.ctx_invol.fetch_add((uint64_t)(invol1 - tl_fs_ctx_invol0), std::memory_order_relaxed);
        if (tl_fs_render_seen && tl_fs_render_wall >= tl_fs_step_wall0 &&
            tl_fs_render_wall <= wall1) {
            uint64_t pre_w = tl_fs_render_wall - tl_fs_step_wall0;
            uint64_t pre_c = tl_fs_render_cpu > tl_fs_step_cpu0
                ? tl_fs_render_cpu - tl_fs_step_cpu0 : 0;
            uint64_t rend_w = wall1 - tl_fs_render_wall;
            uint64_t rend_c = cpu1 > tl_fs_render_cpu ? cpu1 - tl_fs_render_cpu : 0;
            uint64_t pre_wait = pre_w > pre_c ? pre_w - pre_c : 0;
            uint64_t rend_wait = rend_w > rend_c ? rend_w - rend_c : 0;
            g_fs_cpu.render_n.fetch_add(1, std::memory_order_relaxed);
            g_fs_cpu.pre_wall.fetch_add(pre_w, std::memory_order_relaxed);
            g_fs_cpu.pre_cpu.fetch_add(pre_c, std::memory_order_relaxed);
            g_fs_cpu.pre_wait.fetch_add(pre_wait, std::memory_order_relaxed);
            g_fs_cpu.rend_wall.fetch_add(rend_w, std::memory_order_relaxed);
            g_fs_cpu.rend_cpu.fetch_add(rend_c, std::memory_order_relaxed);
            g_fs_cpu.rend_wait.fetch_add(rend_wait, std::memory_order_relaxed);
            FsCpuMax(g_fs_cpu.rend_wait_max, rend_wait);
        }
    }
    g_fs_stepdur_n.fetch_add(1, std::memory_order_relaxed);
    g_fs_stepdur_sum_us.fetch_add(us, std::memory_order_relaxed);
    uint64_t cur = g_fs_stepdur_max_us.load(std::memory_order_relaxed);
    while (us > cur && !g_fs_stepdur_max_us.compare_exchange_weak(
               cur, us, std::memory_order_relaxed)) {}
    if (us > 16700) g_fs_stepdur_gt167.fetch_add(1, std::memory_order_relaxed);
    if (us > 25000) g_fs_stepdur_gt25.fetch_add(1, std::memory_order_relaxed);
    if (us > 33300) g_fs_stepdur_gt33.fetch_add(1, std::memory_order_relaxed);
}

static void FsRenderProbe(uint32_t /*self*/, uint32_t /*arg*/)
{
    tl_fs_render_time_pending = true;
    if (tl_fs_step_active && !tl_fs_render_seen) {
        tl_fs_render_seen = true;
        tl_fs_render_wall = FsWallUs();
        tl_fs_render_cpu = FsThreadCpuUs();
    }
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
    {
        std::lock_guard<std::mutex> lock(g_fs_mutex);
        g_fs_swap_total++;
        g_fs_swap.Tick(now);
        unsigned sp = g_fs_steps_since_swap;
        g_fs_steps_per_swap[sp >= 3 ? 3 : sp]++;
        g_fs_steps_since_swap = 0;
        FsMaybeReport(now);
    }
    FsFlushReport();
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
    static unsigned eval_skip = 0; /* v38.64 */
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
    if (recent_count == kWindow &&
        (divisor == 0 || candidate != divisor ||
         (++eval_skip % 60) == 0)) { /* v38.64: estavel avalia 1/60 */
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
    /* v38.108: swap medido a parte (fora do passo, provado v38.107). */
    uint64_t w0 = FsWallUs(), c0 = FsThreadCpuUs();
    {
        uint64_t last_step = g_fs_last_step_end_wall.load(std::memory_order_relaxed);
        if (last_step && w0 > last_step && w0 - last_step < 1000000) {
            uint64_t gap = w0 - last_step;
            g_fs_cpu.gap_step_swap_n.fetch_add(1, std::memory_order_relaxed);
            g_fs_cpu.gap_step_swap_sum.fetch_add(gap, std::memory_order_relaxed);
            FsCpuMax(g_fs_cpu.gap_step_swap_max, gap);
        }
    }
    int r = g_fs_real_swap ? g_fs_real_swap(dpy, surf) : 0;
    uint64_t w1 = FsWallUs(), c1 = FsThreadCpuUs();
    g_fs_last_swap_end_wall.store(w1, std::memory_order_relaxed);
    if (w1 - w0 < 1000000) {
        uint64_t wall = w1 - w0, cpu = c1 - c0;
        uint64_t wait = wall > cpu ? wall - cpu : 0;
        g_fs_cpu.swap_n.fetch_add(1, std::memory_order_relaxed);
        g_fs_cpu.swap_wall.fetch_add(wall, std::memory_order_relaxed);
        g_fs_cpu.swap_cpu.fetch_add(cpu, std::memory_order_relaxed);
        g_fs_cpu.swap_wait.fetch_add(wait, std::memory_order_relaxed);
        FsCpuMax(g_fs_cpu.swap_max, wall);
        if (gettid() == g_fs_step_tid.load(std::memory_order_relaxed))
            g_fs_cpu.swap_same_tid.fetch_add(1, std::memory_order_relaxed);
        else
            g_fs_cpu.swap_diff_tid.fetch_add(1, std::memory_order_relaxed);
    }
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
    if (kTutorialTrace) TutInstallLogFeed(); /* v38.107 fora sem traco */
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
    /* v34-opengl-dialogo: prologue push {r4,r5,r7,lr}; add r7,sp,#8;
     * sub sp,#0xa8; mov r4,r0 — position independent, 0 mod 4. */
    static const uint16_t kStartLoaded[4] = {0xb5b0, 0xaf02, 0xb0aa,
                                             0x4604};
    g_tut_start_loaded_tramp = (StartLoadedFn)TutWrap(
        resolve_sym2("_ZN18TutorialController23startLoadedTutorialStepEv") &
            ~1u,
        kStartLoaded, (uintptr_t)&StartLoadedTutorialStepHook,
        "tutorial::startLoadedTutorialStep");
    /* v38.107: emitError/setLastError trace removidos (so log). */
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
        /* v38.107: map opened/assert trace removido; back-fallback fica. */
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
    glog("tutorial funcional: grandfather+mapa-fallback instalados "
         "(traco tutorial/mapa/toque removido v38.107)");
}

void InstallHangarTrace()
{
    using namespace bc;
    g_hangar_entity_prefab = (GetEntityPrefabFn)resolve_sym2(
        "_ZN3GUI18HangarAssetManager17getEntityPrefabIdERN2ae3ecs6EntityE");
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
    /* v38.89: limite de 60 tentativas por slot no fade-in, em vez
     * do NOP imediato da v9 (que forcava sucesso na 1a tentativa e
     * podia deixar naves de anel sem skin/holograma/animacao).
     * Binario provado: triggerFadeIn 0x11be7a0 (0 mod 4, prologo
     * e92d 47f0 af03 b084) devolve 1 sem switch se entidade/proxy
     * nulos e 0 so se VfxProxy::switchShipShader 0x12bc80c (0 mod
     * 4, prologo b5b0 af02 4614 460d) devolver != 1 (cmp/bne em
     * +0x70/+0x72, bytes 2801 d144); setAssetLoaded devolve 0 e
     * update() repete no quadro seguinte. Envolvemos os dois com
     * hook8; na 60a falha do switch o wrapper devolve 1 forcado e
     * o caminho de sucesso original corre (igual a v38.88), sem
     * travar. Se qualquer wrap/bytes falhar, fallback fail-closed
     * para o NOP imediato da v9 (comportamento v38.88). */
    static const uint16_t kFadeIn[4] = {0xe92d, 0x47f0, 0xaf03, 0xb084};
    static const uint16_t kSwitch[4] = {0xb5b0, 0xaf02, 0x4614, 0x460d};
    static const uint16_t kFadeInFrom[2] = {0x2801, 0xd144};
    static const uint16_t kFadeInTo[2] = {0x2801, 0xbf00};
    uintptr_t fadein = resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D13triggerFadeInEPN2ae3e"
                    "cs6EntityE") &
                    ~1u;
    uintptr_t switchfn = resolve_sym2(
                    "_ZN3GUI8VfxProxy16switchShipShaderEN2ae9GenHandleILj18"
                    "ELj14EEEN15HangarShipState4EnumE") &
                    ~1u;
    g_fadein60_fn = fadein;
    bool fadein60_ok = false;
    if (fadein && switchfn && Expect(fadein + 0x70, kFadeInFrom, 2)) {
        uintptr_t tramp_switch = WrapThumb(
            switchfn, kSwitch, (uintptr_t)&HangarSwitchShipShaderHook);
        if (tramp_switch) {
            g_fadein60_orig_switch = (HangarSwitchFn)tramp_switch;
            uintptr_t tramp_fadein = WrapThumb(
                fadein, kFadeIn, (uintptr_t)&HangarFadeIn60Hook);
            if (tramp_fadein) {
                g_fadein60_orig_fadein = (HangarFadeInFn)tramp_fadein;
                fadein60_ok = true;
            }
        }
    }
    if (fadein60_ok) {
        glog("hangar fadein60: limite 60 tentativas por slot "
             "instalado (sem NOP imediato v9, hooks138)");
    } else {
        /* v38.107: probe fadein trace removido; fallback NOP fica. */
        if (fadein && Patch(fadein + 0x70, kFadeInFrom, kFadeInTo, 2))
            glog("hangar fadein60: hook falhou, fallback NOP "
                 "imediato v9 (comportamento v38.94)");
        else
            glog("hangar: fade-in shader check not as expected, "
                 "the slot may keep retrying");
    }

    /* v38.95 integracao: preview skin HONOR bloqueada sem envolver a
     * lambda (ver HangarHonorPreviewHook). Simbolos de apoio e
     * enderecos provados antes de qualquer patch; call site e cave
     * verificados byte a byte; se algo falhar, nao patcha
     * (fail-closed, comportamento v38.94) e regista a falha. */
    g_honor_facade_instance = (FacadeInstanceFn)resolve_sym2(
        "_ZN3GUI6Facade8instanceEv");
    g_honor_facade_handler = (FacadeProxyHandlerFn)resolve_sym2(
        "_ZN3GUI6Facade15getProxyHandlerEv");
    g_honor_get_proxy = (ProxyHandlerGetProxyFn)resolve_sym2(
        "_ZN3GUI12ProxyHandler8getProxyENS_8PROXY_IDE");
    g_honor_get_ship_data = (ShipProxyGetShipDataFn)resolve_sym2(
        "_ZNK3GUI9ShipProxy11getShipDataEj");
    uintptr_t honor_lambda = resolve_sym2(
                    "_ZZN3GUI21ShipSkinUpdateHandler4Impl14updateShipSkin"
                    "EvENKUlvE_clEv") &
                    ~1u;
    uintptr_t honor_caller = resolve_sym2(
                    "_ZN3GUI21ShipSkinUpdateHandler4Impl14updateShipSkin"
                    "Ev") &
                    ~1u;
    const uintptr_t honor_callsite = gofm(kHonorCallSiteOff);
    const uintptr_t honor_cave = gofm(kHonorCaveOff);
    static const uint16_t kHonorCallOrig[2] = {0xf7a8, 0xe75e};
    bool honor_ok = false;
    if (honor_lambda == gofm(kHonorLambdaOff) &&
        honor_caller == gofm(0x1269cec) &&
        honor_callsite > honor_caller &&
        honor_callsite < honor_caller + 228 &&
        g_honor_facade_instance && g_honor_facade_handler &&
        g_honor_get_proxy && g_honor_get_ship_data &&
        g_hangar_entity_prefab &&
        Expect(honor_callsite, kHonorCallOrig, 2)) {
        /* Cave: 12 bytes zero, ou ja o nosso stub + guarda zero. */
        bool cave_zero = true;
        for (int i = 0; i < 3; i++)
            if (*(volatile uint32_t *)(honor_cave + 4 * i) != 0)
                cave_zero = false;
        bool cave_ours =
            *(volatile uint32_t *)honor_cave == 0xF000F8DFu &&
            *(volatile uint32_t *)(honor_cave + 4) ==
                (uint32_t)((uintptr_t)&HangarHonorPreviewHook | 1u) &&
            *(volatile uint32_t *)(honor_cave + 8) == 0;
        if (cave_zero || cave_ours) {
            g_honor_orig_lambda =
                (HonorSkinLambdaFn)(honor_lambda | 1u);
            if (cave_zero) {
                uint32_t stub[2] = {0xF000F8DFu,
                                    (uint32_t)((uintptr_t)
                                                   &HangarHonorPreviewHook |
                                               1u)};
                patch_write(honor_cave, stub, 8);
            }
            honor_ok = WriteBl(honor_callsite, honor_cave) &&
                       !Expect(honor_callsite, kHonorCallOrig, 2) &&
                       *(volatile uint32_t *)honor_cave == 0xF000F8DFu &&
                       *(volatile uint32_t *)(honor_cave + 8) == 0;
        }
    }
    g_hooks_expected++;
    if (honor_ok) {
        g_hooks_installed++;
        glog("honor preview v38.95: instalada call-site 0x1269d42 "
             "cave 0x123f384 (so prefab 491151222 bloqueada, "
             "sem wrap da lambda, hooks138)");
    } else {
        hook_failed("honor-preview::updateShipSkin-callsite");
        glog("honor preview v38.95: patch falhou, comportamento "
             "v38.94 (modelo sem skin)");
    }
    static const uint16_t kFadeOut[4] = {0xe92d, 0x41f0, 0xaf03, 0xb0d4};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D14triggerFadeOutEv") &
                    ~1u,
                kFadeOut, 4, 8, (uintptr_t)&HangarSlotFadeOut,
                "trace::hangarFadeOut3D");
    static const uint16_t kUnload[4] = {0xb5b0, 0xaf02, 0xb084, 0x4604};
    HangarProbe(resolve_sym2(
                    "_ZN3GUI23HangarAssetController3D6unloadEv") &
                    ~1u,
                kUnload, 4, 8, (uintptr_t)&HangarSlotUnload,
                "trace::hangarUnload3D");
    glog("hangar funcional: fadein60+honor-preview instalados (traco puro removido v38.107)");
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
        /* v38.58: applyFov original inteiro; probe
         * normaliza FOV Rising antes do original. */
        static const uint16_t kPrologue[4] = {0xe92d, 0x4ff0, 0xaf03,
                                              0xb081};
        static const uint16_t kFovMinSite[2] = {0xed96, 0x1a15};
        bool probe = fn && Expect(fn + 0xf2, kFovMinSite, 2) &&
                     ProbeThumb(fn, kPrologue, 4, 8,
                                (uintptr_t)&BoosterCameraProbe);
        if (probe)
            glog("flight: v38.59 camera turbo booster "
                 "instalada (FOV 1.1-1.2 min0.7 max1.75, "
                 "dampingBoost/tremor nativos)");
        else {
            hook_failed("flight::boosterCamera");
            glog("flight: v38.59 camera turbo NAO instalada "
                 "(codigo inesperado; applyFov original fica)");
        }
    }
    if (kSwitchTurnResponse) {
        /* v38.160: hook updateSteering fiel (v38.32/v38.55)
         * com dt angular por modo do loader. Checks prologo +
         * site-dt + carga maxAngularAccel fail-closed; se
         * falhar, nativo original fica e hooks X/Y denuncia. */
        uintptr_t fn = resolve_sym2(
            "_ZNK3ECS14SteeringSystem14updateSteeringERNS_17SteeringComponentE") &
                       ~1u;
        static const uint16_t kPrologue[4] = {0xf8d0, 0x20c0, 0xb112,
                                              0xed92};
        static const uint16_t kDtSite[4] = {0xd002, 0xed92, 0x0a0f,
                                            0xe00a};
        static const uint16_t kCheck[2] = {0xed91, 0x6a3a};
        if (fn && !(fn & 3u) && Expect(fn, kPrologue, 4) &&
            Expect(fn + 0xd8, kDtSite, 4) &&
            Expect(fn + 0xf6, kCheck, 2) &&
            install_hook_stub(fn, (uintptr_t)&MovimentoUpdateSteering,
                              "flight::movimentoLoader"))
            glog("flight: v38.160 movimento-loader instalado modo=%s "
                 "original-dt-x1-inercia1s-expoente3 "
                 "menos-lag-dt-x2-meia-inercia0.5s-expoente1 "
                 "switch-dt31-instantaneo-expoente1-padrao "
                 "linear/camera-turbo intactos toque+gamepad",
                 MovimentoName(g_movimento));
        else {
            if (!fn || (fn & 3u) || !Expect(fn, kPrologue, 4) ||
                !Expect(fn + 0xd8, kDtSite, 4) ||
                !Expect(fn + 0xf6, kCheck, 2)) {
                g_hooks_expected++;
                hook_failed("flight::movimentoLoader");
            }
            glog("flight: v38.160 movimento-loader NAO instalado "
                 "(codigo inesperado; resposta original fica)");
        }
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

/* v38.96 item1 (esferas vermelhas gigantes): patch de 2 instrucoes
 * em ECS::ScaleOverTimeSystem::update (0x15192b4, 444 B), sem hook
 * novo (hooks138). Causa provada no binario pristino 116:
 * escala += (alvo-atual) * dt/restante, com restante =
 * (float)((double)(start+duration) - now) em s4 (+0x124) e dt em
 * s24: s24 = *([world+0x5c]) em +0xfe, e World::deltaTime(uint)
 * (0x1676220) devolve exactamente [ [this+0x5c] + idx*4 ], ou
 * seja s24 = deltaTime(0); s24 e callee-saved (d12, vpush
 * d8-d12) e sobrevive a chamada world() de +0x108; o numerador
 * da divisao em +0x128 e vdiv s0,s24,s4. Com o relogio suave de
 * quadros inteiros 60 Hz (kSteadyFrameTime desde v38.66) uma
 * duracao em quadros inteiros acaba com restante = erro de
 * arredondamento float do start, quase zero positivo: o passo
 * overshoota dt/restante (centenas de vezes) e a bolha de
 * escudo/explosao de mina fica gigante ate ao fim da vida.
 * Correcao portada a mao da ponte (testada la, nao no 32 bits),
 * bytes verificados antes, fail-closed sem patch parcial:
 *  +0x130 vcmpe.f32 s4,#0 (eeb5 2ac0) -> vcmpe.f32 s4,s24
 *         (eeb4 2acc): restante < dt entra no ramo final em vez
 *         de so restante < 0; passos intermédios (restante>=dt)
 *         inalterados.
 *  +0x14e strb sb,[r5,#-2] (f805 9c02) -> vmov.f32 s0,s2
 *         (eeb0 0a41): nesse ramo a escala aplicada e o alvo
 *         (s2, carregado +0x110 e nao sobrescrito) em vez da
 *         escala overshootada; a flag done nao e gravada nesse
 *         caminho, os quadros seguintes repetem o mesmo ramo e
 *         mantem o alvo ate o efeito ser removido (o outro
 *         caminho continua a gravar done ao atingir o alvo). */
void InstallScaleOverTimeFix()
{
    using namespace bc;
    uintptr_t fn = resolve_sym2(
        "_ZN3ECS19ScaleOverTimeSystem6updateEv") & ~1u;
    static const uint16_t kCmpFrom[2] = {0xeeb5, 0x2ac0};
    static const uint16_t kCmpTo[2] = {0xeeb4, 0x2acc};
    static const uint16_t kDoneFrom[2] = {0xf805, 0x9c02};
    static const uint16_t kDoneTo[2] = {0xeeb0, 0x0a41};
    bool ok = fn == gofm(0x15192b4) &&
              (Expect(fn + 0x130, kCmpFrom, 2) ||
               Expect(fn + 0x130, kCmpTo, 2)) &&
              (Expect(fn + 0x14e, kDoneFrom, 2) ||
               Expect(fn + 0x14e, kDoneTo, 2));
    if (ok)
        ok = Patch(fn + 0x130, kCmpFrom, kCmpTo, 2) &&
             Patch(fn + 0x14e, kDoneFrom, kDoneTo, 2) &&
             Expect(fn + 0x130, kCmpTo, 2) &&
             Expect(fn + 0x14e, kDoneTo, 2);
    if (ok)
        glog("esferas v38.96: ScaleOverTime ultimo passo no alvo "
             "instalado (remaining<dt, sem esfera gigante, hooks138)");
    else
        glog("esferas v38.96: NAO instalado (codigo inesperado; "
             "comportamento v38.95 fica)");
}

/* v38.96 item3 (armas brancas do buff Overheating Projectiles):
 * sem hook novo (hooks138), so aparencia. Provado no binario
 * pristino: attachEffectsToWeapons (0x108aa60, 924 B) le a cor
 * de um literal de 16 B via adr r2,#748 em +0x82 (a2bb; vld1.64
 * {d10,d11} em +0x88), literal em fn+0x370 com floats
 * (219,101,101,255) — escala 0-255 onde o material usa 0-1
 * (stop() repoe valores normais) — e o multiplicador 20.0f via
 * movs r2,#0 + movt r2,#0x41a0 em +0x21a (f2c4 12a0). Com
 * cor*20 cada canal passa muito de 1 e as armas estouram para
 * branco ~5 s. Correcao portada a mao da ponte, bytes
 * verificados antes, fail-closed sem patch parcial: literal
 * /255 (restauracao: 0.859,0.396,0.396,1.000) e multiplicador
 * 20->4 (movt r2,#0x4080, f2c4 0280; gosto do colaborador,
 * declarado, aprovado pelo Joelmir ao escolher o item).
 * Dano/cadencia/duracao do buff e stats intactos. O literal so
 * tem este xref adr em todo o .text (censo 2026-12-17). */
void InstallWeaponGlowFix()
{
    using namespace bc;
    uintptr_t fn = resolve_sym2(
        "_ZN3ECS40DeviceLogicWingmanOverheatingProjectiles"
        "22attachEffectsToWeaponsEv") & ~1u;
    static const float kOldRgba[4] = {219.f, 101.f, 101.f, 255.f};
    static const float kNewRgba[4] = {219.f / 255.f, 101.f / 255.f,
                                      101.f / 255.f, 1.f};
    static const uint16_t kMovtFrom[2] = {0xf2c4, 0x12a0};
    static const uint16_t kMovtTo[2] = {0xf2c4, 0x0280};
    bool ok = fn == gofm(0x108aa60) &&
              *(volatile uint16_t *)(fn + 0x82) == 0xa2bb &&
              (Expect(fn + 0x21a, kMovtFrom, 2) ||
               Expect(fn + 0x21a, kMovtTo, 2));
    uintptr_t lit = fn + 0x370;
    if (ok) {
        bool is_old = true, is_new = true;
        for (int i = 0; i < 4; i++) {
            uint32_t cur = *(volatile uint32_t *)(lit + 4 * i);
            uint32_t o, n;
            memcpy(&o, &kOldRgba[i], 4);
            memcpy(&n, &kNewRgba[i], 4);
            if (cur != o) is_old = false;
            if (cur != n) is_new = false;
        }
        ok = is_old || is_new;
        if (ok && is_old) patch_write(lit, kNewRgba, 16);
    }
    if (ok)
        ok = Patch(fn + 0x21a, kMovtFrom, kMovtTo, 2) &&
             Expect(fn + 0x21a, kMovtTo, 2);
    if (ok)
        glog("brilho v38.96: Overheating cor (219,101,101,255)/255 "
             "e multiplicador 20->4 instalado (so aparencia, "
             "hooks138)");
    else
        glog("brilho v38.96: NAO instalado (codigo inesperado; "
             "comportamento v38.95 fica)");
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
    g_fs_step_tramp = WrapThumb(step, kStep, (uintptr_t)&FsStepWrap);
    if (!g_fs_step_tramp) {
        glog("frame stats: Application::step not found, game updates "
             "are not timed");
        return;
    }
    glog("frame stats: installed (\"frames:\" lines every 10 s)");
    glog("frames: v38.123 linha essencial 10s stepdur mesmo hook hooks123 "
         "sem mudar comportamento/relogio");
    glog("relogio-vk: v38.116 adaptativo so Vulkan provado swap0 fences0 dt piso16.667 teto25 ema sobe1/8 desce1/4 decisao-IA100ms respiro50decisoes=5s tempo-jogo; OpenGL/fallback relogio v38.115 intacto hooks123");
    VkLimpaInstall(); /* v38.123 fail-closed tudo-ou-nada */
    VkAnisoInstall(); /* v38.123 GOT dlsym sincrono fail-closed */
    FsInstallAudio80(); /* v38.127 GOT update agregado sem censo fail-closed */
    FsInstallOpenGlMenu(); /* v38.130 OpenGL aniso/cache/transicao GOT fail-closed */
    glog("frames: v38.123 parede cpu espera passo pre-render render "
         "swap-a-parte tid gaps ctx-switches linha essencial sem mudar jogo "
         "qualidade0 720p sem cortar qualidade");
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
    /* v38.107: toque trace removido, sem hook. */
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
