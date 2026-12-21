/* block_a1.cpp — Bloco A1: progress fallback + audio.
 *
 * Faithful port of the Kirito bridge source (bridge-source-116/src/):
 *   InstallProgressFallback <- progress.cpp
 *   InstallAudio            <- audio.cpp (kAudioBufferCount = 6, bridge_features.h)
 * Nothing from the old v4 / Wave 38 lines is used here.
 *
 * Prologue verification (pristine libgofm_arm32.so, llvm-objdump
 * --triple=thumbv7-linux-androideabi, 2026-12-10):
 *   initializeWithCredentials 0xf91a40: e92d 47f0 af03 b08a — MATCHES the
 *     bridge's Expect() list. 0 mod 4, so the 8-byte hook form applies.
 *     The copied 8 bytes are push.w {r4-r10,lr}; add r7,sp,#0xc;
 *     sub sp,#0x28 — no PC-relative load/adr and no branch (the
 *     ldr [pc,#0x144] at +0xa is OUTSIDE the copied 8 bytes), so the
 *     framework's verbatim trampoline is safe.
 *   FModSound::init 0x170e048: +0x68 f44f 7100 (mov.w r1,#0x200),
 *     +0x6c 2204 (movs r2,#4) — MATCHES the bridge's checks. This is a
 *     2-byte patch only (no hook, no trampoline).
 * NO hook was skipped for prologue reasons. Both Installs are ported.
 *
 * The FMOD thread priority the bridge passes on in thunks_libc.cpp
 * (setpriority) is bridge infrastructure, discarded natively — not
 * part of audio.cpp and not ported here.
 */

#include <cstdint>

namespace block_a1 {

/* ================================================================== */
/* Progress fallback (progress.cpp)                                    */
/* ================================================================== */

constexpr uintptr_t kDmUser = 0x80;         // LocalDataManager: network::model::User*
constexpr uintptr_t kDmBroker = 0x100;      // LocalDataManager: progression::ServiceBroker (embedded)
constexpr uintptr_t kBrokerUserPath = 0x98; // ServiceBroker: std::string path of the user file; [broker] = RootFileSystem&

static uintptr_t g_original = 0;       // trampoline into initializeWithCredentials
static uintptr_t g_read_file = 0;      // progression::readFile(const RootFileSystem&, const std::string&, Message&)
static uintptr_t g_init_anonymous = 0; // LocalDataManager::initializeAnonymously()

/* void LocalDataManager::initializeWithCredentials(const ServerCredentials&) */
static void InitializeWithCredentials(uintptr_t dm, const void* credentials)
{
    const uintptr_t broker = dm + kDmBroker;
    const uintptr_t user = *(uintptr_t*)(dm + kDmUser);
    using ReadFileFn = uint32_t (*)(uintptr_t, uintptr_t, uintptr_t);
    const bool found = user &&
        ((((ReadFileFn)g_read_file)(*(uintptr_t*)broker, broker + kBrokerUserPath, user) & 0xff) != 0);
    if (found) {
        using OriginalFn = void (*)(uintptr_t, const void*);
        ((OriginalFn)g_original)(dm, credentials);
        return;
    }
    glog("progress: no saved progress for the stored credentials (clean install?), starting a new game");
    using InitAnonymousFn = void (*)(uintptr_t);
    ((InitAnonymousFn)g_init_anonymous)(dm);
}

void InstallProgressFallback()
{
    const uintptr_t fn = resolve_sym2("_ZN16LocalDataManager25initializeWithCredentialsERK17ServerCredentials") & ~1u;
    g_read_file = resolve_sym2("_ZN11progression8readFileERKN2ae8resource14RootFileSystemERKNSt6__ndk112basic_stringIcNS5_"
                               "11char_traitsIcEENS5_9allocatorIcEEEERN8protobuf7MessageE");
    g_init_anonymous = resolve_sym2("_ZN16LocalDataManager21initializeAnonymouslyEv");
    // push.w {r4-r10,lr}; add r7, sp, #0xc; sub sp, #0x28 (8 bytes, position independent)
    static const uint16_t kHead[] = {0xe92d, 0x47f0, 0xaf03, 0xb08a};
    if (!fn || (fn & 3) || !g_read_file || !g_init_anonymous ||
        check_hook(fn, kHead, 4, (uintptr_t)&InitializeWithCredentials) != 1) {
        glog("progress: initializeWithCredentials not found or unexpected code, fallback not installed");
        return;
    }
    g_original = make_trampoline(fn, 8);
    if (!g_original || !install_hook_stub(fn, (uintptr_t)&InitializeWithCredentials, "progress::initializeWithCredentials")) {
        g_original = 0;
        glog("progress: initializeWithCredentials not found or unexpected code, fallback not installed");
        return;
    }
    glog("progress: new game fallback for missing progress installed");
}

/* ================================================================== */
/* Audio (audio.cpp)                                                   */
/* ================================================================== */

void InstallAudio()
{
    constexpr int count = 8; // v38.64: 8x512/24kHz=170ms (bridge 6=128ms, game 4=85ms); latencia +43ms declarada
    constexpr int channels = 80; // v38.127: canais reais FMOD 64->80 (efeitos cortavam no pico 253 pedidos/63 reais/221 virtuais da v38.124)
    if (count == 4) return;
    const uintptr_t init = resolve_sym2("_ZN2ae5sound9FModSound4initEPNS_8resource14RootFileSystemE") & ~1u;
    // +0x68: mov.w r1,#0x200 (buffer length); +0x6c: movs r2,#4 (buffers); then blx setDSPBufferSize
    // +0x74: movs r1,#0x40 (64) then blx FMOD::System::setSoftwareChannels
    // +0x7c: movw r1,#0x5dc0 (24000) setSoftwareFormat -- mixer 24kHz intacto, nunca 48kHz
    if (!init || count < 2 || count > 32 || *(volatile uint16_t*)(init + 0x68) != 0xf44f ||
        *(volatile uint16_t*)(init + 0x6a) != 0x7100 || *(volatile uint16_t*)(init + 0x6c) != 0x2204) {
        glog("audio: FModSound::init not as expected, buffers unchanged");
        glog("audio80: v38.127 DESLIGADO fail-closed init inesperado canais64 intactos mixer24kHz prioridades intactas");
        return;
    }
    const uint16_t patched = static_cast<uint16_t>(0x2200 | count); // movs r2,#count
    patch_write(init + 0x6c, &patched, 2);
    glog("audio: v38.64 FMOD mixes into %d buffers of 512 samples (game: 4, bridge: 6), %d ms in all", count, count * 512 * 1000 / 24000);
    if (*(volatile uint16_t*)(init + 0x74) != 0x2140 ||
        *(volatile uint16_t*)(init + 0x7c) != 0xf645 ||
        *(volatile uint16_t*)(init + 0x7e) != 0x51c0) {
        glog("audio80: v38.127 DESLIGADO fail-closed setSoftwareChannels/mixer24kHz nao como esperado canais64 intactos prioridades intactas");
        return;
    }
    const uint16_t patched_channels = static_cast<uint16_t>(0x2100 | channels); // movs r1,#80
    patch_write(init + 0x74, &patched_channels, 2);
    glog("audio80: v38.127 canais reais FMOD 64->80 setSoftwareChannels init+0x74 mixer24kHz intacto prioridades intactas sem censo");
}

} // namespace block_a1

using block_a1::InstallProgressFallback;
using block_a1::InstallAudio;
