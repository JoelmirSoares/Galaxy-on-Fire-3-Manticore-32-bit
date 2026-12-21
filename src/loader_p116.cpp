/*
 * loader_p116.c — projeto 116, native 32-bit loader (v23).
 *
 * FRESH START. Content ported from KiritoJPK's bridge loader source
 * (~/workspace/gof3-apk-analysis/bridge-source-116/src/), adapted from the
 * 64-bit Dynarmic host mechanism to direct native 32-bit calls. Nothing
 * from the old v4 / Wave 38 lines is carried in: this file is written from
 * Kirito's source + the verified game binary.
 *
 * Mechanism (proven pattern, written fresh here):
 *   - The loader is built as libgofm.so (the name MainActivity loads).
 *     At JNI_OnLoad it dlopens the real game lib, renamed to libgofx.so
 *     (SONAME patched in place, same length — no game-lib surgery), and
 *     libfmod.so; installs the hooks; calls fmod's JNI_OnLoad, then the
 *     game's JNI_OnLoad (same order as the bridge); then registers all
 *     79 exported natives (port of the bridge's RegisterExportedNatives),
 *     with the two wrapped natives keeping the loader's versions (save
 *     redirect + volume-key filter).
 *   - NOTE (2026-12-10): the DT_NEEDED design in the first draft of
 *     this file is NOT usable — the game lib's .dynstr has no slack for
 *     a loader-name string (verified: no zero runs >= 18 bytes), so a
 *     DT_NEEDED entry cannot name the loader. The dlopen design above
 *     needs no game-lib modification beyond the same-length SONAME
 *     rename. The hook/trampoline framework below is unchanged.
 *   - Game functions are resolved by mangled symbol name from the loaded
 *     libgofx.so (ELF parse of the file on disk + base from
 *     /proc/self/maps).
 *   - Hooks are Thumb `ldr pc` patches (see install_hook_stub /
 *     install_hook_stub_10). Alignment is enforced fail-closed at runtime
 *     AND checked by the sim's alignment table before signing.
 *   - Trampolines replay the overwritten prologue and jump back to fn+len.
 *     NOTE: trampolines copy the prologue VERBATIM (no PC-relative fixup)
 *     — every Install must verify the prologue bytes with objdump first
 *     and must NOT install a hook whose copied bytes contain a
 *     PC-relative load/adr or a branch; flag it instead.
 *
 * Logging: Android logcat (tag GOF3Loader116) + file
 *   /storage/emulated/0/GOF3/logs/wave1.log
 * (same phone log the bridge and the old lines used, so the phone-test
 * verification greps one file).
 *
* v23 installs (v22 + TUTO_011 boss-locked popup repaired to original close semantics keeping its dialogues, + one-time test grant +999999 MT +999999 credits to a stable player id only; same 25 as v1-v12, + full native registration): Block A (progress fallback, shop, rewards, audio),
 * Block B (events, boss events, boss ladder, boss death, informants,
 * blueprint drops, contracts), Block C (tutorial/hangar traces, lore
 * images, mission difficulty, flight tweaks, hangar return, background
 * idle, UI unchanged, flash patches, frame stats, lens flare, map
 * pacing, touch trace, dynmesh trace). The Install functions live in
 * block_a.c / block_b.c / block_c.c, #included below.
 */
#include <android/log.h>
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <jni.h>
#include <malloc.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define TAG "GOF3Loader116"
#define LOGFILE "/storage/emulated/0/GOF3/logs/wave1.log"

/* ------------------------------------------------------------------ */
/* Logging                                                             */
/* ------------------------------------------------------------------ */
/* v38.64: fd persistente. Antes cada linha fazia open/write/close
 * em /storage/emulated (FUSE) na thread chamadora; rajadas de
 * spawn/falas podiam custar ms dentro do frame. Sem buffer: cada
 * linha continua escrita de imediato, crash nao perde log. */
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_log_fd = -1;
static void glog(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (len < 0) return;
    if (len > (int)sizeof(buf) - 2) len = (int)sizeof(buf) - 2;
    buf[len++] = '\n';
    buf[len] = 0;
    __android_log_print(ANDROID_LOG_INFO, TAG, "%s", buf);
    pthread_mutex_lock(&g_log_mutex);
    if (g_log_fd < 0)
        g_log_fd = open(LOGFILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g_log_fd >= 0) {
        const char *p = buf;
        int left = len;
        while (left > 0) {
            ssize_t w = write(g_log_fd, p, (size_t)left);
            if (w <= 0) break;
            p += w;
            left -= (int)w;
        }
    }
    pthread_mutex_unlock(&g_log_mutex);
}

/* ------------------------------------------------------------------ */
/* ------------------------------------------------------------------ */
/* v38.130-opengl-menu (Joelmir fila anisotropia 16x isolada,
 * limite aparelho 16 provado v38.123; alvo 8->16 clamp suporte
 * fail-closed, resto v38.128 intacto) sobre v38.128-portais-som
 * (Joelmir: ative som todos portais, adaptacao
 * declarada) sobre v38.127-audio-80 (fila audio canais 64->80 isolado,
 * sem censo da v38.124 que congelou) sobre v38.126-wingmen-groza
 * (anisotropia qualidade) sobre v38.122-vulkan-logs: armar sincrono GOT dlsym
 * (block_c) para vkCreateDevice so samplerAnisotropy apos suporte
 * + vkCreateSampler alvo16x clamp ao limite, fail-closed com retry
 * original; relogio/suboptimal/cache/logs v38.122 intactos.
 * Base v38.121 limpa sem sonda sobre v38.120 cache: sonda retirada
 * (sem agregados/relatorio10s, sem wrappers puros waitfence/submit);
 * ficam 9 wrappers funcionais BSS fail-closed (block_c) + skip do
 * vkDeviceWaitIdle de frame (SetContext teardown Scaleform, steady)
 * + relogio adaptativo
 * teto25 v38.116 intacto. Vulkan ativo via
 * AE_CONFIG do proprio motor (MENU-LOADER-INVESTIGACAO.md /
 * VULKAN-MELHORIAS-LOADER.md seccao 5): chave render.Manticore.api
 * SEM prefixo android. (com prefixo falha em silencio -> OpenGL).
 * abyss.json continua opengles; sem AE_CONFIG o caminho e o da
 * v38.114. Anti-crash-loop: marcador pendente gravado ANTES de
 * aplicar; limpo apos prova de vida (120 Application::step no
 * FsStepWrap, block_c). Marcador presente na abertura = a sessao
 * Vulkan anterior morreu antes da prova -> esta abertura cai para
 * OpenGL (fallback benigno, sem reinstalar), marcador apagado e a
 * abertura seguinte tenta Vulkan de novo. Sem marcador gravavel,
 * fail-closed: nao aplica Vulkan (nunca crash-loop sem saida).
 * Prova Vulkan no log: frames step>0 com swap 0 e fences alive 0;
 * swap ~= step = caiu/ficou em OpenGL. */

/* v38.130 menu loader preparo (Joelmir imagem Vulkan/OpenGL
 * FPS30/45/60 anisotropia off/4/8/16 save-start): controles por
 * ficheiro primeiro, tela depois. Persistencia propria externa,
 * fail-closed por chave: ausente/corrompido/fora-lista = defeito
 * atual Vulkan/60/16. Menu futuro grava atomico neste ficheiro. */
static int g_menu_renderer_vulkan = 1;
static int g_menu_fps = 60;
static int g_menu_aniso = 16;
static int g_menu_teste = 0; /* v38.136 interruptor teste: libera 120 */
static char g_menu_lang[16] = "pt"; /* v38.137 idioma do menu, defeito pt fail-closed */
static const char* const kMenuLangs[] = {"pt","en","de","es","fr","it","ru","tr","ja","ko","zh-Hans","zh-Hant"}; /* censo packs data.pdb 12 linguas */
/* v38.133: a tela do menu igual a imagem grava nas duas pastas; files/ primeiro
 * (pasta do getExternalFilesDir do menu), userdata/ a seguir. */
static const char* const kMenuSettingsPaths[] = {
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files/p116_menu_settings.txt",
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files/userdata/p116_menu_settings.txt",
    "/storage/emulated/0/GOF3/logs/p116_menu_settings.txt",
};
/* v38.159 mapeamento controle gameplay (Joelmir 2026-12-21 18:06):
 * SO 5 acoes remapeaveis (primaria, secundaria, dispositivo,
 * troca-arma, camera) + inverter-Y gameplay + sensibilidade.
 * Padrao perfeito v38.158: RT/LT/Y/RB/LB, Y normal, sens 50.
 * Ficheiro proprio permanente p116_pad_settings.txt (menu loader
 * grava atomico nas duas pastas; save-start nao o apaga; rollback
 * v38.158 ignora-o e volta ao padrao). Botoes internos Gainput:
 * A50 B51 X52 Y53 LB54 RB55 LT56 RT57 L3=58 R3=59. Start/Select/
 * D-pad nao remapeaveis (pausa/portal intactos). Invalido ou
 * duplicado = padrao inteiro fail-closed, nunca parcial. */
static int g_pad_map[5] = {57, 56, 53, 55, 54};
static int g_pad_invert_y = 0;
static int g_pad_sens = 50; /* 0..100, 50 = sensibilidade atual */
/* v38.160 movimentacao nave menu loader (Joelmir 2026-12-21):
 * 0=Original (inercia ~1s, expoente toque 3.0), 1=Original com
 * menos input lag (meia-inercia dt angular x2 ~0.5s, expoente
 * 1.0, v38.55), 2=Switch (instantaneo dt angular 31, expoente
 * 1.0, padrao atual perfeito). Sem ficheiro/invalido = Switch
 * fail-closed. Guardado em p116_pad_settings.txt movimento=
 * permanente ate modificar; rollback v38.159 ignora a chave e
 * volta Switch. Aplica toque+gamepad na missao; botoes do
 * mapeamento e menus do jogo sem pad intactos. */
static int g_movimento = 2;
static const char* MovimentoName(int m)
{
    return m == 0 ? "original" : m == 1 ? "original-menos-input-lag" : "switch";
}
static const char* const kPadBtnNames[] =
    {"A","B","X","Y","LB","RB","LT","RT","L3","R3"};
static const char* PadBtnName(int id)
{
    return (id >= 50 && id <= 59) ? kPadBtnNames[id - 50] : "?";
}
static const char* const kPadSettingsPaths[] = {
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files/p116_pad_settings.txt",
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files/userdata/p116_pad_settings.txt",
    "/storage/emulated/0/GOF3/logs/p116_pad_settings.txt",
};
static void LoadPadSettings(void)
{
    static const char* const kKeys[5] = {"pad_primaria","pad_secundaria",
        "pad_dispositivo","pad_troca_arma","pad_camera"};
    for (size_t i = 0; i < sizeof(kPadSettingsPaths)/sizeof(kPadSettingsPaths[0]); i++) {
        FILE* f = fopen(kPadSettingsPaths[i], "r");
        if (!f) continue;
        int map[5] = {57, 56, 53, 55, 54};
        int invert = 0, sens = 50, movimento = 2, seen = 0, bad = 0;
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            char key[64], val[64];
            if (sscanf(line, " %63[^= \t] = %63s", key, val) != 2) continue;
            int done = 0;
            for (int a = 0; a < 5; a++) {
                if (!strcmp(key, kKeys[a])) {
                    done = 1; seen++;
                    int id = -1;
                    for (int b = 0; b < 10; b++)
                        if (!strcmp(val, kPadBtnNames[b])) id = 50 + b;
                    if (id < 0) bad = 1; else map[a] = id;
                }
            }
            if (done) continue;
            if (!strcmp(key, "pad_inverter_y")) {
                seen++;
                if (!strcmp(val, "1")) invert = 1;
                else if (!strcmp(val, "0")) invert = 0;
                else bad = 1;
            } else if (!strcmp(key, "movimento")) {
                seen++;
                if (!strcmp(val, "original")) movimento = 0;
                else if (!strcmp(val, "menos_lag")) movimento = 1;
                else if (!strcmp(val, "switch")) movimento = 2;
                else bad = 1;
            } else if (!strcmp(key, "pad_sensibilidade")) {
                seen++;
                int v = atoi(val);
                if (v >= 0 && v <= 100) sens = v; else bad = 1;
            }
        }
        fclose(f);
        for (int a = 0; a < 5 && !bad; a++)
            for (int b = a + 1; b < 5; b++)
                if (map[a] == map[b]) bad = 1; /* sem duplicar acao */
        if (bad) {
            glog("controle: v38.160 mapeamento invalido/duplicado em %s fail-closed padrao RT-primaria LT-secundaria Y-dispositivo RB-troca LB-camera Y-normal sens50 movimento=switch",
                 kPadSettingsPaths[i]);
            return;
        }
        for (int a = 0; a < 5; a++) g_pad_map[a] = map[a];
        g_pad_invert_y = invert; g_pad_sens = sens; g_movimento = movimento;
        glog("controle: v38.160 mapeamento lido %s chaves=%d primaria=%s secundaria=%s dispositivo=%s troca-arma=%s camera=%s inverter-y-gameplay=%d sensibilidade=%d movimento=%s permanente-ate-modificar",
             kPadSettingsPaths[i], seen, PadBtnName(map[0]),
             PadBtnName(map[1]), PadBtnName(map[2]), PadBtnName(map[3]),
             PadBtnName(map[4]), invert, sens, MovimentoName(movimento));
        return;
    }
    glog("controle: v38.160 mapeamento ausente padrao RT-primaria LT-secundaria Y-dispositivo RB-troca LB-camera Y-normal sens50 movimento=switch fail-closed");
}
static void LoadMenuSettings(void)
{
    LoadPadSettings();
    for (size_t i = 0; i < sizeof(kMenuSettingsPaths)/sizeof(kMenuSettingsPaths[0]); i++) {
        FILE* f = fopen(kMenuSettingsPaths[i], "r");
        if (!f) continue;
        char line[256]; int seen = 0; int fps120_pendente = 0;
        while (fgets(line, sizeof(line), f)) {
            char key[64], val[64];
            if (sscanf(line, " %63[^= \t] = %63s", key, val) != 2) continue;
            if (!strcmp(key, "renderer")) {
                if (!strcmp(val, "vulkan")) { g_menu_renderer_vulkan = 1; seen++; }
                else if (!strcmp(val, "opengl")) { g_menu_renderer_vulkan = 0; seen++; }
                else glog("menu: v38.137 renderer invalido '%s' fail-closed vulkan", val);
            } else if (!strcmp(key, "fps")) {
                int v = atoi(val);
                if (v == 30 || v == 45 || v == 60) { g_menu_fps = v; seen++; }
                else if (v == 120) { fps120_pendente = 1; seen++; } /* so com teste=1, decidido no fim do ficheiro */
                else glog("menu: v38.137 fps invalido '%s' fail-closed 60", val);
            } else if (!strcmp(key, "teste")) {
                if (!strcmp(val, "1")) { g_menu_teste = 1; seen++; }
                else if (!strcmp(val, "0")) { g_menu_teste = 0; seen++; }
                else glog("menu: v38.137 teste invalido '%s' fail-closed 0", val);
            } else if (!strcmp(key, "lang")) {
                int ok = 0;
                for (size_t li = 0; li < sizeof(kMenuLangs)/sizeof(kMenuLangs[0]); li++)
                    if (!strcmp(val, kMenuLangs[li])) { ok = 1; break; }
                if (ok) { snprintf(g_menu_lang, sizeof(g_menu_lang), "%s", val); seen++; }
                else glog("menu: v38.137 lang invalido '%s' fail-closed pt", val);
            } else if (!strcmp(key, "tela")) {
                glog("menu: v38.137 tela refresh=%sHz (medido no menu, informativo)", val);
            } else if (!strcmp(key, "aniso")) {
                int v = atoi(val);
                if (v == 0 || v == 4 || v == 8 || v == 16) { g_menu_aniso = v; seen++; }
                else glog("menu: v38.137 aniso invalido '%s' fail-closed 16", val);
            }
        }
        fclose(f);
        if (fps120_pendente && g_menu_teste) {
            g_menu_fps = 120;
            glog("menu: v38.137 fps120 liberado pelo interruptor teste pode haver problemas mas jogavel");
        } else if (fps120_pendente) {
            g_menu_fps = 60;
            glog("menu: v38.137 fps120 travado em desenvolvimento fail-closed 60");
        }
        glog("menu: v38.137 settings lidas %s chaves=%d renderer=%s fps=%d aniso=%d teste=%d lang=%s persistencia-fail-closed",
             kMenuSettingsPaths[i], seen,
             g_menu_renderer_vulkan ? "vulkan" : "opengl",
             g_menu_fps, g_menu_aniso, g_menu_teste, g_menu_lang);
        return;
    }
    glog("menu: v38.137 settings ausentes defeito renderer=vulkan fps=60 aniso=16 lang=pt fail-closed");
}
static const char* const kVulkanMarkerPaths[] = {
    "/storage/emulated/0/Android/data/com.dsfishlabs.gofmanticore/files/p116_vulkan_pending.txt",
    "/storage/emulated/0/GOF3/logs/p116_vulkan_pending.txt",
};
static int g_vulkan_active = 0;
static unsigned g_vulkan_steps = 0;
static int g_vulkan_proved = 0;
/* v38.116 relogio adaptativo SO Vulkan provado (block_c liga apos
 * prova-de-vida + swap0 + fences0; fallback OpenGL nunca liga, relogio
 * OpenGL byte a byte o da v38.115). g_p116_clock_dt_ms = dt entregue
 * neste step, lido pela IA para contadores em tempo de jogo. */
static int g_p116_vulkan_clock = 0;
static double g_p116_clock_dt_ms = 1000.0 / 60.0;
static int VulkanMarkerExists(void)
{
    struct stat st;
    for (size_t i = 0; i < sizeof(kVulkanMarkerPaths) / sizeof(kVulkanMarkerPaths[0]); i++)
        if (stat(kVulkanMarkerPaths[i], &st) == 0) return 1;
    return 0;
}
static void VulkanClearMarker(void)
{
    for (size_t i = 0; i < sizeof(kVulkanMarkerPaths) / sizeof(kVulkanMarkerPaths[0]); i++)
        unlink(kVulkanMarkerPaths[i]);
}
static int VulkanWriteMarker(void)
{
    for (size_t i = 0; i < sizeof(kVulkanMarkerPaths) / sizeof(kVulkanMarkerPaths[0]); i++) {
        FILE* f = fopen(kVulkanMarkerPaths[i], "w");
        if (!f) continue;
        int ok = fprintf(f, "v38.137-menu-idioma pendente\n") > 0;
        if (fflush(f) != 0) ok = 0;
        if (ok && fsync(fileno(f)) != 0) ok = 0;
        if (fclose(f) != 0) ok = 0;
        if (ok) return 1;
        unlink(kVulkanMarkerPaths[i]);
    }
    return 0;
}
static void ApplyVulkanTest(void)
{
    LoadMenuSettings();
    if (!g_menu_renderer_vulkan) {
        VulkanClearMarker();
        glog("render: v38.137-menu-idioma renderer=opengl escolhido sem AE_CONFIG fallback-seguro fps=%d aniso=%d", g_menu_fps, g_menu_aniso);
        return;
    }
    if (VulkanMarkerExists()) {
        VulkanClearMarker();
        glog("render: v38.137-menu-idioma marcador pendente da abertura anterior -> fallback OpenGL nesta abertura anti-crash-loop; proxima abertura tenta Vulkan de novo");
        return;
    }
    if (!VulkanWriteMarker()) {
        glog("render: v38.137-menu-idioma marcador nao gravavel -> fail-closed OpenGL (sem anti-crash-loop nao aplica Vulkan)");
        return;
    }
    if (setenv("AE_CONFIG", "render.Manticore.api=vulkan", 1) != 0) {
        VulkanClearMarker();
        glog("render: v38.137-menu-idioma setenv AE_CONFIG falhou -> OpenGL marcador limpo");
        return;
    }
    g_vulkan_active = 1;
    glog("render: v38.137-menu-idioma AE_CONFIG=render.Manticore.api=vulkan aplicado marcador pendente gravado; prova=frames step>0 swap0 fences0, swap~=step=OpenGL");
}
static void VulkanProofOfLife(void)
{
    if (!g_vulkan_active || g_vulkan_proved) return;
    if (++g_vulkan_steps >= 120) {
        g_vulkan_proved = 1;
        VulkanClearMarker();
        glog("render: v38.137-menu-idioma prova-de-vida steps=%u marcador limpo; proxima abertura Vulkan de novo", g_vulkan_steps);
    }
}

/* Symbol resolution: base of libgofx.so (the game lib, dlopened by
 * JNI_OnLoad) via /proc/self/maps, then ELF parse (PT_DYNAMIC ->
 * dynsym/dynstr) of the file on disk. Returns the address WITH the
 * Thumb bit, as in st_value. */
/* ------------------------------------------------------------------ */
static uintptr_t g_gofm_base;
static char g_gofm_path[512];

static int find_gofm(void)
{
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) { glog("maps: cannot open /proc/self/maps"); return 0; }
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "libgofx.so") && strstr(line, "r-xp")) {
            unsigned long start;
            if (sscanf(line, "%lx-%*lx", &start) == 1) {
                g_gofm_base = start;
                const char *p = strchr(line, '/');
                if (p) {
                    size_t n = strlen(p);
                    while (n && (p[n-1] == '\n' || p[n-1] == ' ')) n--;
                    if (n >= sizeof(g_gofm_path)) n = sizeof(g_gofm_path) - 1;
                    memcpy(g_gofm_path, p, n);
                    g_gofm_path[n] = 0;
                }
                fclose(f);
                glog("gofm base=0x%08lx path=%s",
                     (unsigned long)g_gofm_base, g_gofm_path);
                return 1;
            }
        }
    }
    fclose(f);
    glog("maps: libgofx.so not found");
    return 0;
}

static uintptr_t resolve_sym_in_uncached(const char *path, uintptr_t base,
                                const char *name)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    Elf32_Ehdr eh;
    if (read(fd, &eh, sizeof(eh)) != (ssize_t)sizeof(eh)) { close(fd); return 0; }
    Elf32_Phdr *ph = (Elf32_Phdr*)malloc(eh.e_phentsize * eh.e_phnum);
    if (!ph) { close(fd); return 0; }
    lseek(fd, eh.e_phoff, SEEK_SET);
    if (read(fd, ph, eh.e_phentsize * eh.e_phnum) !=
            (ssize_t)(eh.e_phentsize * eh.e_phnum)) {
        free(ph); close(fd); return 0;
    }
    Elf32_Addr symtab = 0, strtab = 0;
    uint32_t nsyms = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        if (ph[i].p_type != PT_DYNAMIC) continue;
        Elf32_Dyn *dyn = (Elf32_Dyn*)malloc(ph[i].p_filesz);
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
    uintptr_t result = 0;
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
        Elf32_Sym *syms = (Elf32_Sym*)malloc(nsyms * sizeof(Elf32_Sym));
        char *strs = (char*)malloc(str_sz ? str_sz : 1);
        if (syms && strs) {
            lseek(fd, sym_off, SEEK_SET);
            read(fd, syms, nsyms * sizeof(Elf32_Sym));
            lseek(fd, str_off, SEEK_SET);
            read(fd, strs, str_sz);
            for (uint32_t i = 0; i < nsyms; i++) {
                if (!syms[i].st_name) continue;
                const char *s = strs + syms[i].st_name;
                if (strcmp(s, name) == 0) {
                    result = base + syms[i].st_value;
                    break;
                }
            }
        }
        free(syms); free(strs);
    }
    free(ph);
    close(fd);
    return result;
}

/* v38.64: cache de simbolos. O parse antigo relia dynsym+dynstr
 * (~11,6 MB, ~130 mil strcmp) em CADA resolve: 338 no arranque e
 * 5 preguicosos no primeiro spawn de wingman, dentro do frame.
 * Agora o primeiro resolve constroi mapa nome->endereco uma vez
 * (primeira ocorrencia ganha, como o break antigo); os seguintes
 * sao lookup. Falha de parse cai para o caminho antigo. */
static pthread_mutex_t g_sym_mutex = PTHREAD_MUTEX_INITIALIZER;
static std::unordered_map<std::string, uintptr_t> *g_sym_cache = nullptr;
static bool g_sym_cache_failed = false;
static bool BuildSymCache(const char *path, uintptr_t base)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    Elf32_Ehdr eh;
    if (read(fd, &eh, sizeof(eh)) != (ssize_t)sizeof(eh)) { close(fd); return false; }
    Elf32_Phdr *ph = (Elf32_Phdr*)malloc(eh.e_phentsize * eh.e_phnum);
    if (!ph) { close(fd); return false; }
    lseek(fd, eh.e_phoff, SEEK_SET);
    if (read(fd, ph, eh.e_phentsize * eh.e_phnum) !=
            (ssize_t)(eh.e_phentsize * eh.e_phnum)) {
        free(ph); close(fd); return false;
    }
    Elf32_Addr symtab = 0, strtab = 0;
    uint32_t nsyms = 0;
    for (int i = 0; i < eh.e_phnum; i++) {
        if (ph[i].p_type != PT_DYNAMIC) continue;
        Elf32_Dyn *dyn = (Elf32_Dyn*)malloc(ph[i].p_filesz);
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
            uint32_t hdr[2] = {0, 0};
            lseek(fd, off, SEEK_SET);
            read(fd, hdr, sizeof(hdr));
            nsyms = hdr[1];
        }
        break;
    }
    bool ok = false;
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
        Elf32_Sym *syms = (Elf32_Sym*)malloc(nsyms * sizeof(Elf32_Sym));
        char *strs = (char*)malloc(str_sz ? str_sz : 1);
        if (syms && strs && sym_off && str_off && str_sz) {
            lseek(fd, sym_off, SEEK_SET);
            read(fd, syms, nsyms * sizeof(Elf32_Sym));
            lseek(fd, str_off, SEEK_SET);
            read(fd, strs, str_sz);
            auto *cache = new std::unordered_map<std::string, uintptr_t>();
            cache->reserve(nsyms * 2);
            for (uint32_t i = 0; i < nsyms; i++) {
                if (!syms[i].st_name || syms[i].st_name >= str_sz) continue;
                const char *s = strs + syms[i].st_name;
                if (!*s) continue;
                cache->emplace(s, base + syms[i].st_value);
            }
            g_sym_cache = cache;
            ok = !cache->empty();
            if (!ok) { delete cache; g_sym_cache = nullptr; }
        }
        free(syms); free(strs);
    }
    free(ph);
    close(fd);
    return ok;
}
static uintptr_t resolve_sym2(const char *name)
{
    uintptr_t r = 0;
    pthread_mutex_lock(&g_sym_mutex);
    if (!g_sym_cache && !g_sym_cache_failed) {
        if (!BuildSymCache(g_gofm_path, g_gofm_base))
            g_sym_cache_failed = true;
        else
            glog("resolve: v38.64 cache simbolos ELF %zu entradas (parse unico)", g_sym_cache->size());
    }
    if (g_sym_cache) {
        auto it = g_sym_cache->find(name);
        if (it != g_sym_cache->end()) r = it->second;
    }
    pthread_mutex_unlock(&g_sym_mutex);
    if (!r && g_sym_cache_failed)
        r = resolve_sym_in_uncached(g_gofm_path, g_gofm_base, name);
    if (!r) glog("resolve %s: NOT FOUND", name);
    return r;
}

/* File offset -> runtime address. */
static uintptr_t gofm(uint32_t file_off)
{
    return g_gofm_base + file_off;
}

/* ------------------------------------------------------------------ */
/* Patching + hook forms (skill: arm_thumb_hook_alignment_verification)*/
/*                                                                     */
/* 8-byte form: ldr.w pc,[pc,#0] + .word target|1                     */
/*   halfwords F8DF F000 — ONLY on targets 0 mod 4.                   */
/* 10-byte form: ldr.w pc,[pc,#4] + nop + .word target|1              */
/*   halfwords F8DF F004 BF00 — ONLY on targets 2 mod 4.              */
/* Both forms are REFUSED (fail-closed, logged) on a mismatched       */
/* alignment. The sim's alignment table must also pass on the built    */
/* binary before signing; the table result and the phone result are    */
/* reported as separate checks.                                        */
/* ------------------------------------------------------------------ */
static long g_pagesz;

static int make_writable(uintptr_t addr, size_t len)
{
    uintptr_t start = addr & ~(g_pagesz - 1);
    uintptr_t end = (addr + len + g_pagesz - 1) & ~(g_pagesz - 1);
    return mprotect((void *)start, end - start,
                    PROT_READ | PROT_WRITE | PROT_EXEC);
}

static int restore_exec(uintptr_t addr, size_t len)
{
    uintptr_t start = addr & ~(g_pagesz - 1);
    uintptr_t end = (addr + len + g_pagesz - 1) & ~(g_pagesz - 1);
    return mprotect((void *)start, end - start, PROT_READ | PROT_EXEC);
}

static void patch_write(uintptr_t addr, const void *data, size_t len)
{
    make_writable(addr, len);
    memcpy((void *)addr, data, len);
    __builtin___clear_cache((char*)addr, (char*)(addr + len));
    restore_exec(addr, len);
}

/* Returns 1 if the bytes at addr are still the original prologue,
 * 2 if our hook is already installed (same target), 0 otherwise. */
static int check_hook(uintptr_t addr, const uint16_t *orig, int n,
                      uintptr_t target_thumb)
{
    int is_orig = 1;
    for (int i = 0; i < n; i++) {
        if (*(volatile uint16_t *)(addr + 2 * i) != orig[i]) { is_orig = 0; break; }
    }
    if (is_orig) return 1;
    if (*(volatile uint16_t *)addr == 0xF8DF &&
        *(volatile uint16_t *)(addr + 2) == 0xF000 &&
        (target_thumb == 0 ||
         *(volatile uint32_t *)(addr + 4) == (uint32_t)(target_thumb | 1u)))
        return 2;
    return 0;
}

static int check_hook_10(uintptr_t addr, const uint16_t *orig, int n,
                         uintptr_t target_thumb)
{
    int is_orig = 1;
    for (int i = 0; i < n; i++) {
        if (*(volatile uint16_t *)(addr + 2 * i) != orig[i]) { is_orig = 0; break; }
    }
    if (is_orig) return 1;
    /* The literal the CPU reads depends on alignment: +6 when the target
     * is 2 mod 4, +8 when it is 0 mod 4. On a 0 mod 4 target the value at
     * +8 never matches the target, so the check fails closed (0). */
    uintptr_t lit_off = ((addr & 3u) == 2u) ? 6u : 8u;
    if (*(volatile uint16_t *)addr == 0xF8DF &&
        *(volatile uint16_t *)(addr + 2) == 0xF004 &&
        *(volatile uint16_t *)(addr + 4) == 0xBF00 &&
        (target_thumb == 0 ||
         *(volatile uint32_t *)(addr + lit_off) == (uint32_t)(target_thumb | 1u)))
        return 2;
    return 0;
}

/* v32: uid of the running tutorial step (0: none), set by the tutorial
 * trace hooks in block_c.cpp, read by the createExplore assert in
 * block_b.cpp. Read-only state for asserts; no behaviour change. */
static uint32_t g_p116_tutorial_active = 0;

/* v32 fail-closed hook accounting: every central installer attempt is
 * counted as expected, every success as installed, every failure is
 * named in the log at once and listed again in the summary line
 * `hooks: X/Y` after run_installs(). No silent skips at this layer. */
static int g_hooks_expected = 0;
static int g_hooks_installed = 0;
static char g_hooks_failed[1024] = "";
static void hook_failed(const char *what)
{
    glog("hooks: FAILED %s", what);
    size_t used = strlen(g_hooks_failed);
    if (used + strlen(what) + 2 < sizeof(g_hooks_failed))
        snprintf(g_hooks_failed + used, sizeof(g_hooks_failed) - used,
                 "%s%s", used ? ", " : "", what);
}

/* 8-byte hook. FAIL-CLOSED: refuses any target that is not 0 mod 4. */
static int install_hook_stub(uintptr_t func_even, uintptr_t target_thumb,
                             const char *what)
{
    g_hooks_expected++;
    if ((func_even & 3u) != 0u) {
        glog("hook8 REFUSED %s em 0x%08lx (alvo %lu mod 4 — usar hook10)",
             what, (unsigned long)func_even,
             (unsigned long)(func_even & 3u));
        hook_failed(what);
        return 0;
    }
    uint32_t data[2];
    data[0] = 0xF000F8DFu; /* halfwords f8df f000, little-endian */
    data[1] = (uint32_t)(target_thumb | 1u);
    patch_write(func_even, data, 8);
    glog("%s: hook8 instalado em 0x%08lx -> 0x%08lx", what,
         (unsigned long)func_even, (unsigned long)target_thumb);
    g_hooks_installed++;
    return 1;
}

/* 10-byte hook. FAIL-CLOSED: refuses any target that is not 2 mod 4. */
static int install_hook_stub_10(uintptr_t func_even, uintptr_t target_thumb,
                                const char *what)
{
    g_hooks_expected++;
    if ((func_even & 3u) != 2u) {
        glog("hook10 REFUSED %s em 0x%08lx (alvo %lu mod 4 — usar hook8)",
             what, (unsigned long)func_even,
             (unsigned long)(func_even & 3u));
        hook_failed(what);
        return 0;
    }
    uint8_t data[10];
    uint16_t *h = (uint16_t *)data;
    h[0] = 0xF8DF; h[1] = 0xF004; h[2] = 0xBF00;
    *(uint32_t *)(data + 6) = (uint32_t)(target_thumb | 1u);
    patch_write(func_even, data, 10);
    glog("%s: hook10 instalado em 0x%08lx -> 0x%08lx", what,
         (unsigned long)func_even, (unsigned long)target_thumb);
    g_hooks_installed++;
    return 1;
}

static void* alloc_exec(size_t size);

/* ARM-mode hook (for ARM targets, e.g. Scaleform TreeNode::SetMatrix).
 * Patches fn (must be 0 mod 4) with `ldr pc, [pc, #-4]` (0xE51FF004)
 * + the hook address (stored with bit 0 set so the CPU switches to
 * Thumb). Returns an ARM trampoline (bit 0 clear) that replays the
 * first `keep` ARM words verbatim then jumps back to fn+4*keep.
 * FAIL-CLOSED: refuses a non-4-aligned target and refuses when the
 * first `keep` words do not match `head`. The copied words must be
 * position-independent (no PC-relative load/adr, no branch) — verify
 * with objdump before using; the bridge's heads are push/mov only. */
static uintptr_t install_hook_arm(uintptr_t fn_even, const uint32_t* head,
                                  unsigned keep, uintptr_t hook_thumb,
                                  const char* what)
{
    g_hooks_expected++;
    if ((fn_even & 3u) != 0u) {
        glog("hookARM REFUSED %s em 0x%08lx (alvo %lu mod 4)",
             what, (unsigned long)fn_even,
             (unsigned long)(fn_even & 3u));
        hook_failed(what);
        return 0;
    }
    for (unsigned i = 0; i < keep; i++) {
        if (*(volatile uint32_t*)(fn_even + 4 * i) != head[i]) {
            glog("hookARM %s: prologo inesperado em 0x%08lx+%u (0x%08x != 0x%08x)",
                 what, (unsigned long)fn_even, 4 * i,
                 *(volatile uint32_t*)(fn_even + 4 * i), head[i]);
            hook_failed(what);
            return 0;
        }
    }
    size_t total = 4 * keep + 8;
    uint8_t* t = (uint8_t*)alloc_exec(total);
    if (!t) { glog("hookARM %s: mmap falhou", what); hook_failed(what); return 0; }
    mprotect(t, total, PROT_READ | PROT_WRITE);
    memcpy(t, (void*)fn_even, 4 * keep);
    *(uint32_t*)(t + 4 * keep) = 0xE51FF004u;      /* ldr pc, [pc, #-4] */
    *(uint32_t*)(t + 4 * keep + 4) = (uint32_t)(fn_even + 4 * keep);
    __builtin___clear_cache((char*)t, (char*)(t + total));
    mprotect(t, total, PROT_READ | PROT_EXEC);
    uint32_t patch[2] = {0xE51FF004u, (uint32_t)(hook_thumb | 1u)};
    patch_write(fn_even, patch, 8);
    glog("%s: hookARM instalado em 0x%08lx -> 0x%08lx (trampolim 0x%08lx)",
         what, (unsigned long)fn_even, (unsigned long)hook_thumb,
         (unsigned long)(uintptr_t)t);
    g_hooks_installed++;
    return (uintptr_t)t;  /* ARM: bit 0 clear */
}

static void *alloc_exec(size_t size)
{
    size = (size + g_pagesz - 1) & ~(g_pagesz - 1);
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    mprotect(p, size, PROT_READ | PROT_EXEC);
    return p;
}

/* Trampoline: replay the first copied_len bytes of the original, then
 * ldr pc -> orig+copied_len. copied_len is padded with NOP to a multiple
 * of 4 so the `ldr pc` lands on a 4-aligned offset. Returns a Thumb
 * address (bit 0 set). */
static uintptr_t make_trampoline(uintptr_t orig_even, int copied_len)
{
    int padded = (copied_len + 3) & ~3;
    int ret_off = padded;
    int lit_off = ret_off + 4;
    int total = lit_off + 4;
    uint8_t *t = (uint8_t*)alloc_exec(total);
    if (!t) { glog("trampoline: mmap falhou"); return 0; }
    mprotect(t, total, PROT_READ | PROT_WRITE);
    memcpy(t, (void *)orig_even, copied_len);
    if (padded != copied_len)
        *(uint16_t *)(t + copied_len) = 0xBF00; /* nop (alinhamento) */
    uint16_t *h = (uint16_t *)(t + ret_off);
    h[0] = 0xF8DF; h[1] = 0xF000;
    *(uint32_t *)(t + lit_off) = (uint32_t)((orig_even + copied_len) | 1u);
    __builtin___clear_cache((char*)t, (char*)(t + total));
    mprotect(t, total, PROT_READ | PROT_EXEC);
    return (uintptr_t)t | 1u;
}

/* Pre-hook trampoline: push r0-r3/r4/lr, blx thunk, pop, replay the
 * copied prologue, ldr pc -> orig+copied_len. The thunk runs first with
 * the original arguments; its return value is discarded (use the _skip
 * variant when the return value must decide whether to run the original).
 * Layout note: the thunk literal is placed at a 4-aligned offset so the
 * `ldr ip,[pc,#imm]` reads the right word. */
static uintptr_t make_prehook_trampoline(uintptr_t orig_even, int copied_len,
                                         uintptr_t thunk_thumb)
{
    int padded = (copied_len + 3) & ~3;
    int ret_off = 0x10 + padded;
    int lit_off = ret_off + 4;
    int thunk_lit = (lit_off + 4 + 3) & ~3;
    int total = thunk_lit + 4;
    uint8_t *t = (uint8_t*)alloc_exec(total);
    if (!t) { glog("trampoline: mmap falhou"); return 0; }
    mprotect(t, total, PROT_READ | PROT_WRITE);
    uint16_t *h = (uint16_t *)t;
    h[0] = 0xB40F;                            /* push {r0-r3} */
    h[1] = 0xB510;                            /* push {r4, lr} */
    h[2] = 0xF8DF;
    h[3] = 0xC000 | (uint16_t)(thunk_lit - 8); /* ldr ip,[pc,#imm] */
    h[4] = 0x47E0;                            /* blx ip */
    h[5] = 0xE8BD; h[6] = 0x4010;             /* pop.w {r4, lr} */
    h[7] = 0xBC0F;                            /* pop {r0-r3} */
    memcpy(t + 0x10, (void *)orig_even, copied_len);
    if (padded != copied_len)
        *(uint16_t *)(t + 0x10 + copied_len) = 0xBF00; /* nop */
    h[ret_off / 2] = 0xF8DF;
    h[ret_off / 2 + 1] = 0xF000;              /* ldr pc, [pc, #0] */
    *(uint32_t *)(t + lit_off) = (uint32_t)((orig_even + copied_len) | 1u);
    if (thunk_lit != lit_off + 4)
        *(uint16_t *)(t + lit_off + 4) = 0xBF00; /* nop */
    *(uint32_t *)(t + thunk_lit) = (uint32_t)(thunk_thumb | 1u);
    __builtin___clear_cache((char*)t, (char*)(t + total));
    mprotect(t, total, PROT_READ | PROT_EXEC);
    return (uintptr_t)t | 1u;
}

/* Pre-hook trampoline with skip: if the thunk returns != 0, return to the
 * caller immediately (bx lr, original NOT run, return value = thunk's in
 * r0); if it returns 0, replay the prologue and continue at orig+8.
 * Only the 8-byte prologue form is supported (skip != 0 selects bne). */
static uintptr_t make_prehook_trampoline_skip(uintptr_t orig_even,
                                              uintptr_t thunk_thumb, int skip)
{
    const int total = 0x30;
    uint8_t *t = (uint8_t*)alloc_exec(total);
    if (!t) { glog("trampoline: mmap falhou"); return 0; }
    mprotect(t, total, PROT_READ | PROT_WRITE);
    uint16_t *h = (uint16_t *)t;
    h[0x00 / 2] = 0xB40F;                     /* push {r0-r3} */
    h[0x02 / 2] = 0xB510;                     /* push {r4, lr} */
    h[0x04 / 2] = 0xF8DF; h[0x06 / 2] = 0xC020; /* ldr ip, [pc, #0x20] */
    h[0x08 / 2] = 0x47E0;                     /* blx ip */
    h[0x0a / 2] = 0x4684;                     /* mov ip, r0 */
    h[0x0c / 2] = 0xE8BD; h[0x0e / 2] = 0x4010; /* pop.w {r4, lr} */
    h[0x10 / 2] = 0xBC0F;                     /* pop {r0-r3} */
    h[0x12 / 2] = 0xF1BC; h[0x14 / 2] = 0x0F00; /* cmp ip, #0 */
    h[0x16 / 2] = skip ? 0xD105 : 0xBF00;     /* bne +0x24 / nop */
    memcpy(t + 0x18, (void *)orig_even, 8);   /* 4 halfwords do prologo */
    h[0x20 / 2] = 0xF8DF; h[0x22 / 2] = 0xF008; /* ldr pc, [pc, #8] */
    h[0x24 / 2] = 0x4770;                     /* bx lr */
    h[0x26 / 2] = 0xBF00;                     /* nop */
    *(uint32_t *)(t + 0x28) = (uint32_t)(thunk_thumb | 1u);
    *(uint32_t *)(t + 0x2c) = (uint32_t)((orig_even + 8) | 1u);
    __builtin___clear_cache((char*)t, (char*)(t + total));
    mprotect(t, total, PROT_READ | PROT_EXEC);
    return (uintptr_t)t | 1u;
}

/* ================================================================== */
/* JNI wrappers (ported from bridge_main.cpp, native design)           */
/*                                                                     */
/* The bridge re-registered ALL natives because its guest functions    */
/* needed JNI trampolines. Here the game lib is loaded natively, so    */
/* its own JNI_OnLoad registers real function pointers and only the    */
/* two WRAPPED natives need re-registering after it runs.              */
/* ================================================================== */

/* Volume keys stay with Android (bridge_main.cpp): the game treats any
 * key as "skip" during videos and cutscenes, and skipping a video from
 * its key handler stops the Android video player on the game thread,
 * which crashes ("only the original thread that created a view
 * hierarchy can touch its views"). */
typedef void (*KeyboardInputFn)(JNIEnv*, jobject, jint, jboolean);
static KeyboardInputFn g_keyboard_input;
static void JNICALL KeyboardInput(JNIEnv* env, jobject thiz, jint key,
                                  jboolean down)
{
    if (key == 24 || key == 25 || key == 164) return; /* VOLUME_UP/_DOWN/_MUTE */
    g_keyboard_input(env, thiz, key, down);
}

/* Save folder (bridge_main.cpp, kSaveInDataFolder=true): AE3Activity
 * hands the game three folders — getExternalFilesDir
 * (Android/data/<pkg>/files, "data"), the OBB folder and getFilesDir
 * (the app's private folder, "writable"). The game keeps its progress
 * and options in <writable>userdata/, which no file manager can reach.
 * The writable folder is replaced by the data folder, so the save is in
 * Android/data/com.dsfishlabs.gofmanticore/files/userdata/ next to
 * userSettings.json. On the first start, an existing save in the
 * private folder is copied there (the original is kept). */
typedef void (*SetDataPathsFn)(JNIEnv*, jclass, jstring, jstring, jstring);
static SetDataPathsFn g_set_data_paths;

static int CopyTree(const char* from, const char* to, int* files)
{
    mkdir(to, 0770);
    DIR* d = opendir(from);
    if (!d) return 0;
    int ok = 1;
    struct dirent* e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char src[1024], dst[1024];
        snprintf(src, sizeof(src), "%s/%s", from, e->d_name);
        snprintf(dst, sizeof(dst), "%s/%s", to, e->d_name);
        struct stat st;
        if (stat(src, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { ok = CopyTree(src, dst, files) && ok; continue; }
        FILE* in = fopen(src, "rb");
        FILE* out = in ? fopen(dst, "wb") : NULL;
        if (!in || !out) ok = 0;
        else {
            char buf[65536]; size_t n;
            while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
                if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
            ++*files;
        }
        if (in) fclose(in);
        if (out && fclose(out) != 0) ok = 0;
    }
    closedir(d);
    return ok;
}

static void JString(JNIEnv* env, jstring s, char* out, size_t outsz)
{
    out[0] = 0;
    if (!s) return;
    const char* c = env->GetStringUTFChars(s, NULL);
    if (c) {
        strncpy(out, c, outsz - 1);
        out[outsz - 1] = 0;
        env->ReleaseStringUTFChars(s, c);
    }
}

static void JNICALL SetDataPaths(JNIEnv* env, jclass cls, jstring data,
                                 jstring obb, jstring writable)
{
    char data_dir[512], old_dir[512];
    JString(env, data, data_dir, sizeof(data_dir));
    JString(env, writable, old_dir, sizeof(old_dir));
    if (!data_dir[0] || !strcmp(data_dir, old_dir)) {
        g_set_data_paths(env, cls, data, obb, writable);
        return;
    }
    char old_save[1024], new_save[1024];
    snprintf(old_save, sizeof(old_save), "%suserdata", old_dir);
    snprintf(new_save, sizeof(new_save), "%suserdata", data_dir);
    struct stat st;
    if (stat(new_save, &st) != 0 && stat(old_save, &st) == 0) {
        int files = 0;
        int ok = CopyTree(old_save, new_save, &files);
        glog("save: copied %d files of the save from %s to %s%s", files,
             old_save, new_save, ok ? "" : " (some files could not be copied)");
    }
    glog("save: progress and options are kept in %s", new_save);
    g_set_data_paths(env, cls, data, obb, data);
}

/* ================================================================== */
/* Install blocks (ported from the Kirito bridge source). Each block  */
/* file defines its Install* functions using the framework above;     */
/* they are #included here so all helpers stay static in this one     */
/* translation unit.                                                   */
/* ================================================================== */
namespace ia_eq { static void SetAtiva(int, int, const char *); static void OnHostileSpawn(uintptr_t, int); static void TickFromWingmanUpdate(uintptr_t); static int Ativa(); }

/* v38.77 Fase 3 armas (decisoes A-F Joelmir 2026-12-16): tabela unica
 * das 11 blueprint restantes, partilhada por block_b (catch-up prog=0,
 * excesso F, drops foco automatico) e block_bp (varredura lock 2<->3),
 * porque block_b e incluido ANTES de block_bp. Ordem da tabela = ordem
 * do foco automatico: escala fraca->forte 8,8,8,9,10,10,11,11,13,17,22
 * com desempate FIXO declarado nesta ordem (BurstLaser_MK3 <
 * AutoCannon_MK1 < PlasmaSprayer_MK1; Rocket_MK1 < MassDriver XCY;
 * BeamLaser Kat. < ScatterPlasma Disseminador). needed_old = bp_items
 * v38.76 (slot0/1/2); needed_new = divisao bronze/prata/ouro aprovada
 * (slot0 bronze, slot1 prata, slot2 ouro; nas 5 starter o tier dos
 * slots 1/2 e novo nos dados). cost_new = montagem 300 creditos/peca.
 * GUIDs/uids conferidos contra bp_items_358.inc v38.76 (censo
 * FASE3-DADOS.md); o gate da build tem de censar esta tabela ==
 * pdb == bp_items_358.inc == blueprint_parts.inc nas 11. */
struct Fase3WeaponDef {
    const char* name;
    uint32_t uid;
    const char* guid;
    const char* part_guid[3];
    uint32_t part_uid[3];
    int needed_old[3];
    int needed_new[3];
    int cost_new; /* creditos de montagem (300/peca) */
    int starter;  /* 1 = 3 slots bronze antigos, redistribuir 1x (F) */
    int scale;    /* total needed_new, ordem do foco */
};
static const Fase3WeaponDef kFase3Weapons[] = {
    {"BurstLaser_MK3", 3332055006u, "8fbe5797-6f20-479f-a049-03728e4608b2",
     {"01af6818-f5ef-4143-acfd-c9a58b8e6cbe", "338aefd9-a6a0-49bb-a542-2f2ae48763d9", "75ba4265-b0d2-4adc-b8dd-a4ccd9dcf946"},
     {228262834u, 446728306u, 1823827542u}, {2, 3, 1}, {5, 2, 1}, 2400, 1, 8},
    {"AutoCannon_MK1_Fighter", 370010972u, "0b2f7907-ce13-45b5-806a-fcb235076a6c",
     {"fd645ac3-547b-474c-8585-4df5c83370c5", "915fbfb2-c54e-4e24-9f10-a5809807db25", "292ddfe0-53eb-4853-9c18-2826b146dcc0"},
     {94974850u, 369106740u, 2420004180u}, {1, 3, 2}, {5, 2, 1}, 2400, 1, 8},
    {"PlasmaSprayer_MK1_Fighter", 3311718013u, "6f4f9fc5-ff78-4bb4-a97e-9d351863615a",
     {"7680b21d-fa75-4dcd-a267-10f1dbd468f4", "37366705-1073-4862-81af-30d82eb31ef6", "8abb2843-be7f-424d-a32b-c56c5472909c"},
     {422295555u, 667669870u, 2254660976u}, {3, 1, 2}, {5, 2, 1}, 2400, 1, 8},
    {"Mine", 3267171369u, "a4b61f46-eb48-45b7-a45c-f02b2860aefe",
     {"f695d18f-6a90-40bb-8f17-8dfbf530ea69", "74790a9f-a5c2-4a97-acf8-5e7f0a858c6e", "a4d41b51-c66a-4f78-a8c0-86d2a2def7e6"},
     {2231420830u, 1651383976u, 3556781368u}, {3, 2, 1}, {6, 2, 1}, 2700, 0, 9},
    {"Rocket_MK1_Fighter", 3451986164u, "f6b09814-25fa-4fc1-9242-e5c255828cba",
     {"87eb1ac7-53f1-4be6-ab45-1f532e383969", "1906f571-e204-403b-84ab-479c0a7db85e", "a0c8c7ab-a8a6-4a6b-b4ae-0425f929814c"},
     {755616058u, 836746756u, 1214408602u}, {3, 2, 1}, {7, 2, 1}, 3000, 1, 10},
    {"MassDriver_E2017S01", 2266333494u, "e0e9e3ee-3c0a-44df-a730-49d6d1d010c8",
     {"36ef0fe7-d785-4cde-b6fd-e667411d2a62", "1b0128ee-b2cf-4781-bee8-ec679977976e", "e41e8e23-f38d-489c-9e99-7aaf30a4e076"},
     {3244182374u, 151436900u, 4163496317u}, {32, 12, 4}, {7, 2, 1}, 3000, 0, 10},
    {"BeamLaser_1_event", 1195735218u, "bc72a4d9-85b5-454f-8997-377b2d6bb863",
     {"ffc23f5b-2ef2-4e7d-bfb3-ba054a0e69ec", "0205f00b-a6e8-4053-8428-63ec7bf306e2", "658639dd-bc91-46b3-9cc3-8a1e4deacbf6"},
     {1046782241u, 3970707847u, 3646138551u}, {57, 23, 12}, {7, 3, 1}, 3300, 0, 11},
    {"ScatterPlasma_E2017S01", 1756054401u, "4c38e602-d8d7-4774-83d9-c6b22c1a92c0",
     {"62300860-1bd5-41ac-a4ea-99a06dae3451", "9b31e346-01c4-4a0a-a794-6f4d018b822d", "9f506629-8da9-4421-91ba-bcf956993abb"},
     {1665373457u, 1885628494u, 2796940736u}, {1, 0, 0}, {7, 3, 1}, 3300, 0, 11},
    {"MachineGun_MK3", 2130778134u, "65484cf7-b361-4e11-aa54-999ab0dd0c82",
     {"bd848bb1-74fe-491f-aa94-d0904fdc8c2c", "f122b938-47a9-4bee-b680-a20e88b8980b", "48c3a746-e86a-448e-b1b0-2fd26ed3643f"},
     {149098525u, 622664230u, 2569945830u}, {1, 3, 2}, {8, 3, 2}, 3900, 1, 13},
    {"BurstLaser_3", 2612289017u, "a013ac36-42a3-45cd-b866-a7cce96b386a",
     {"5bdc004b-4be2-4d1d-9824-58d586870092", "5d5b5b3c-3207-4937-9894-0c4c90e82adb", "4d8aae4b-e3c4-4b56-b444-8d11d56a2a75"},
     {2172636999u, 347693883u, 2582672412u}, {90, 27, 7}, {9, 5, 3}, 5100, 0, 17},
    {"Dismantler_3", 3029224472u, "99bf17dd-8b8a-4efa-a2b1-b07f8c4677f2",
     {"1284226f-9b3d-4cf5-8d96-123f028f7df0", "2a519e33-bef3-4ede-9201-775f4e4b8584", "c1aa07d5-1930-4a29-93ee-19439ed1efaf"},
     {390746168u, 2506980065u, 2727715166u}, {1, 1, 1}, {10, 7, 5}, 6600, 0, 22},
};
static const int kFase3Count = (int)(sizeof(kFase3Weapons) / sizeof(kFase3Weapons[0]));

/* Varredura lock 2<->3 das 11 (block_bp.cpp, incluido depois de
 * block_b): gravar=1 grava uma vez e faz rollback interno em falha
 * (retorna -1); gravar=0 so memoria e devolve as transicoes em
 * changes[] para o chamador (docas/compra) as incluir na sua
 * transacao/rollback. Sem hook novo (134/134). */
struct Fase3LockChange { uint32_t uid; int old_lock; int new_lock; int old_hasbit; };
namespace block_bp {
int BpSweepFase3Locks(uintptr_t dm, const char* context, int gravar, int log_clean,
                      Fase3LockChange* changes, int max_changes);
void BpRollbackFase3Locks(uintptr_t dm, const Fase3LockChange* changes, int n);
}
/* v38.110 diagnostico spawn/IA D'rak (crash v38.109 apos OED vigia>=3,
 * breadcrumbs/ScriptItems emparelhados): janela armada pelo OED-process
 * com watches>=3 (block_b), so dentro dela spawn/IA logam, teto proprio
 * de linhas, resto da sessao silencioso. Estado partilhado definido
 * aqui porque block_ia (antes) e block_spawn (depois) o leem e block_b
 * o arma. So escalares atomicos, sem deref novo. Desarma no OED-fire/
 * dtor do item que armou. */
static unsigned g_diag_window = 0;      /* 1 = janela aberta */
static uintptr_t g_diag_item = 0;       /* OED que armou */
static unsigned g_diag_lines = 0;
static unsigned g_diag_suprimidos = 0;
static unsigned g_diag_ia_enter = 0;
static unsigned g_diag_ia_exit = 0;
/* v38.122 logs quentes (mantido v38.123): diag spawn/IA amostrado (primeiras 40
 * linhas, depois 1/250) com suprimidos contados; sincrono,
 * nunca assincrono. Janela vigia>=3 e guard intactos. */
static bool DiagPassa() {
    const unsigned n = __sync_fetch_and_add(&g_diag_lines, 1) + 1;
    if (n <= 40 || n % 250 == 0) return true;
    __sync_fetch_and_add(&g_diag_suprimidos, 1);
    return false;
}
static bool DiagOn() { return g_diag_window != 0; }
#include "block_falas.cpp" /* v38.34 falas; v38.45 voz genero por piloto */
#include "block_boss_falas.cpp" /* v38.61 falas boss/informante: taunt52 PT + entourage intro */
#include "block_portal_feixe.cpp" /* v38.68 feixe portal salto tubo vfx_jump_000; v38.72 portal+audio-eventos */
static void EscalaWingman42(int, uint32_t, uintptr_t, uintptr_t); /* v38.42 definido em block_wingmen_equilibrio.cpp */
static void TentaEscalaDanoWing(uintptr_t, const char *); /* v38.43 retry dano, idem */
#include "block_wingmen_faccao.cpp" /* v38.35 faccao Player=2; v38.45 defenseLevel6 */
#include "block_wingmen_agressivas.cpp" /* v38.36 stance0 sempre */
#include "block_wingmen_disparo.cpp" /* v38.38 behaviors vazios */
#include "block_wingmen_equilibrio.cpp" /* v38.42 escala + v38.43 retry + v38.44 semquota; v38.63 tetos duros wingmen fracas */
#include "block_wingmen_miss.cpp"
#include "block_wingmen_recuperacao.cpp" /* v38.99 recuperacao30s + parar armas */ /* v38.48 miss limpo alvo wingman; v38.54 restritas pausa metade defesa4 + erro jogador1/6 */
#include "block_ia_equilibrada.cpp" /* v38.52 IA equilibrada; v38.53 ajuste numeros; v38.54 so restrita pausa metade */
#include "block_a1.cpp"
#include "block_a2.cpp"
#include "block_b.cpp"
#include "block_c.cpp"
#include "block_device.cpp"
#include "block_tier.cpp"
#include "block_bp.cpp"
#include "block_wingmen.cpp"
#include "block_gacha.cpp"  /* v38.10: docas, conversao declarada */
#include "block_spawn.cpp"  /* v38.29: dobrar naves hostis x2 cap12 */
#include "block_danger.cpp"  /* v38.104 perigo original tudo + bonus Pain proporcional */
#include "block_controle.cpp" /* v38.151 correcoes controle D-pad/L A destacado cursor R/RT hooks139 */

static void* g_game;
static void* g_fmod;
static void* g_fmodstudio;

/* v38.8 hangar camera (decisao Joelmir, SKINS-DISTORCIDAS.md):
 * dolly-zoom no showroom do RingMediator — adaptacao de apresentacao
 * NAO-original declarada. Original (RingMediator::onStateChange
 * 0x121bcac): FOV vertical = 80 - 10*clamp((aspect-1.3333)/0.4444,0,1)
 * (70 graus em 16:9 ou mais largo, sem compensacao ultrawide) e
 * setZoomDistanceTotal(28.0) em 0x121c110 — nave de ~23 unidades a 28
 * da camera, ampliacao perto/longe ~2.39x, o "esticado" das capturas.
 * Patch de 2 sitios, fail-closed (bytes originais verificados antes de
 * escrever; qualquer divergencia recusa e conta como falha):
 *   1. 0x121c110 movt r1,#0x41e0 (28.0) -> movt r1,#0x4234 (45.0)
 *   2. 0x121c1dc literal pool 80.0f -> 57.0f, logo FOV = 57-10*clamp
 *      (47 graus em 16:9/ultrawide, 57 em 4:3, fallback sem janela 57)
 * Enquadramento mantido: 28*tan(35)=19.61 vs 45*tan(23.5)=19.57;
 * perto/longe cai para ~1.69x. Showroom partilhado por todas as
 * classes (scout/fighter/gunship); FOV por classe fora do showroom
 * (42.7/46.2/49.7), intro/moveShowroomCam, zoom clamp [10,90] e
 * offsetY ficam intocados. Risco so-telefone: camera a 45 pode entrar
 * na geometria/plataforma do hangar em algum angulo. */
static void InstallHangarCamera(void)
{
    struct CamPatch {
        uint32_t off;
        uint32_t orig;
        uint32_t patched;
        const char* what;
    };
    static const CamPatch kPatches[] = {
        {0x121c110u, 0x11e0f2c4u, 0x2134f2c4u,
         "camera showroom distancia 28->45 (movt r1 0x41e0->0x4234)"},
        {0x121c1dcu, 0x42a00000u, 0x42640000u,
         "camera showroom FOV base 80->57 (70->47 em 16:9/ultrawide)"},
    };
    for (const CamPatch& p : kPatches) {
        g_hooks_expected++;
        uintptr_t addr = gofm(p.off);
        uint32_t cur = *(volatile uint32_t*)addr;
        if (cur == p.patched) {
            glog("camera: %s ja aplicado em 0x%08lx", p.what,
                 (unsigned long)addr);
            g_hooks_installed++;
            continue;
        }
        if (cur != p.orig) {
            glog("camera: RECUSADO %s em 0x%08lx (bytes 0x%08x != original 0x%08x)",
                 p.what, (unsigned long)addr, cur, p.orig);
            hook_failed(p.what);
            continue;
        }
        patch_write(addr, &p.patched, 4);
        uint32_t after = *(volatile uint32_t*)addr;
        if (after != p.patched) {
            glog("camera: FALHOU %s em 0x%08lx (leitura 0x%08x != 0x%08x)",
                 p.what, (unsigned long)addr, after, p.patched);
            hook_failed(p.what);
            continue;
        }
        glog("camera: %s aplicado em 0x%08lx (adaptacao NAO-original, dolly-zoom showroom)",
             p.what, (unsigned long)addr);
        g_hooks_installed++;
    }
    glog("camera: v38.8 showroom distancia 45 FOV 57-10*clamp (47 ultrawide), enquadramento 45*tan(23.5)=19.57 vs 28*tan(35)=19.61, perto/longe 1.69x vs 2.39x");
}

static void run_installs(void)
{
    /* Bridge order (bridge_main.cpp JNI_OnLoad). The trace/diagnostic
     * installs are included: they are part of the bridge's behaviour. */
    InstallShop();
    InstallRewards();
    InstallProgressFallback();
    InstallTutorialTrace();
    InstallHangarTrace();
    InstallLoreImages();
    InstallMissionDifficulty();
    InstallFlightTweaks();
    InstallScaleOverTimeFix();  /* v38.96 item1 esferas: patch 2 instrucoes, sem hook novo */
    InstallWeaponGlowFix();  /* v38.96 item3 brilho Overheating: literal+movt, sem hook novo */
    InstallHangarReturn();
    InstallInformants();
    InstallBossEvents();
    InstallBlueprintDrops();
    InstallContracts();
    InstallBackgroundIdle();
    InstallUiUnchanged();
    InstallAudio();
    InstallMapPacing();
    InstallTouchTrace();
    InstallFlashPatches();
    InstallEvents();
    InstallWeaponOrder();  /* v38.18: ordem hangar familia/tier; v38.19: + anel */
    InstallShipOrder();  /* v38.19: ordem hangar naves por raca */
    InstallEventSkip();
    InstallEventSkipRefresh();
    InstallBossDeath();
    InstallBossLadder();
    InstallFrameStats();
    InstallFenceRetirement();  /* v33-opengl: GL fence retirement */
    InstallLensFlareTrace();
    InstallDynMeshTrace();
    InstallPowerPainLog();  /* v38.104: Pain invertido sem nerf + captura bonus */
    InstallDeviceUpgrade();  /* v38: device upgrade local instant credits */
    InstallTierUpgrade();    /* v38: tier/MK local, toggle in data */
    InstallBlueprintConstruction();  /* v38.5: blueprint assembly, owned only */
    InstallGacha();  /* v38.10: docas 25/50/100 rolls independentes v38.25, conversao declarada NAO-original */
    InstallHangarCamera();  /* v38.8: showroom dolly-zoom 28/70 -> 45/47 */
    InstallWingmen();  /* v38.30: plantel10 aleatorios, CHANGE piloto+nave 100cr */
    InstallDoubleShips();  /* v38.29: hostis x2 cap12, wingmen/boss/big-ships x1 */
    InstallEnemyDanger50();  /* v38.104 perigo original tudo + bonus Pain, recompensa/informante iguais */
    InstallFalas();  /* v38.34: falas wingmen so-log, sem escudo/sonda */
    InstallBossFalas();  /* v38.61: taunt boss PT sem-voz + entourage Kyyrrk (hooks134) */
    InstallWingmenFaccao();  /* v38.35: faccao Player=2 plantel10, fail-closed */
    InstallWingmenKillRatio();  /* v38.35: killRatio um degrau original acima */
    InstallWingmenAgressivas();  /* v38.36: stance0 sempre + mapping dados */
    InstallWingmenDisparo();     /* v38.38: recriar armas + resetLate */
    InstallWingmenEquilibrio();  /* v38.42 escala; v38.43 retry; v38.44 semquota; v38.63 tetos EHP75 regen75 dano40 sem hook novo */
    InstallWingmenMiss();
    InstallWingmenRecuperacao(); /* v38.99 tempo30 fixos + DoNothing stopAttacking */        /* v38.48 wingmen; v38.54 restrita defesa4 pausa metade erro1/6 */
    InstallIaEquilibrada(); /* v38.72 portal+sonda audio/eventos (hooks134) */
    InstallPortalFeixe();
    InstallControleMapeamento(); /* v38.151 controle correcoes hooks139 tudo-ou-nada fail-closed */ /* v38.68 feixe portal salto; sonda audio/eventos em block_c sem hook novo (hooks134) */ /* v38.52 IA equilibrada, v38.53 ajuste, v38.62 drone KillerDrone excluido sem hook novo (hooks134) */
    /* v32: fail-closed summary. X<Y means named failures above; the
     * phone log must show hooks: X/Y with X == Y. */
    glog("hooks: %d/%d", g_hooks_installed, g_hooks_expected);
    if (g_hooks_installed != g_hooks_expected)
        glog("hooks: ASSERT FAILED %d of %d hooks not installed: %s",
             g_hooks_expected - g_hooks_installed, g_hooks_expected,
             g_hooks_failed[0] ? g_hooks_failed : "(unnamed)");
}

/* ------------------------------------------------------------------ */
/* Native-method registration (port of bridge_main.cpp
 * RegisterExportedNatives). The game's JNI_OnLoad does NOT call
 * RegisterNatives — verified by disassembly of libgofx.so JNI_OnLoad
 * (0x15da501, 220 B, Thumb): it only does FindClass (0x18),
 * GetObjectClass (0x7c), GetMethodID (0x84) and NewGlobalRef (0x54),
 * then returns JNI_VERSION_1_6. In the original game the dex loaded
 * the game lib directly, so the VM's default lookup found the Java_*
 * symbols. Here the game lib is dlopened by the loader, so default
 * lookup cannot see it — every Java_* native must be registered
 * explicitly, exactly as the bridge does. The implementations are real
 * 32-bit functions in the game/fmod libs, so the function pointers are
 * registered directly (no thunk). The two wrapped natives keep the
 * loader's versions (save redirect / volume-key filter). The
 * nativeNotifyVSyncHappened / nativeOnResume bridge wrappers
 * (60 Hz pacing / full display) are bridge-specific and NOT ported:
 * pacing is handled by InstallMapPacing; the direct game pointers are
 * registered instead. */
/* ------------------------------------------------------------------ */
struct NativeEntry { const char* cls; const char* name; const char* sig; const char* symbol; };
static const NativeEntry kNatives[] = {
#include "natives_table.inc"
};

/* v38.139-controle-sinal: prova de sinal isolada. O Java do jogo
 * (AE3Activity/Gainput Fishlabs) ja chama nativePadAxis/Button;
 * registamos wrappers que so contam/amostram no log e chamam o
 * original sempre, sem mudar gameplay/pausa/menus do jogo. Sem
 * trampolim novo: hooks continuam 123. Eixo amostrado por
 * quantizacao 0.25 e teto; botao amostrado com teto. */
typedef void (*PadAxisFn)(JNIEnv*, jobject, jint, jint, jfloat);
typedef void (*PadButtonFn)(JNIEnv*, jobject, jint, jint, jboolean);
static PadAxisFn g_pad_axis = NULL;
static PadButtonFn g_pad_button = NULL;
static int g_pad_axis_log = 0;
static int g_pad_button_log = 0;
static int g_pad_axis_last[64];
static bool g_pad_axis_seen[64];
static void PadAxisProbe(JNIEnv* env, jobject thiz, jint device, jint axis, jfloat value)
{
    int q = (int)(value * 4.0f + (value >= 0.0f ? 0.5f : -0.5f));
    int slot = (axis >= 0 && axis < 64) ? axis : 63;
    if (g_pad_axis_log < 240 && (!g_pad_axis_seen[slot] || g_pad_axis_last[slot] != q)) {
        g_pad_axis_seen[slot] = true;
        g_pad_axis_last[slot] = q;
        ++g_pad_axis_log;
        glog("controle-sinal: v38.139 nativePadAxis device=%d eixo=%d valor=%.3f amostra=%d original-sempre", device, axis, value, g_pad_axis_log);
    }
    if (g_pad_axis) g_pad_axis(env, thiz, device, axis, value);
}
static void PadButtonProbe(JNIEnv* env, jobject thiz, jint device, jint button, jboolean down)
{
    if (g_pad_button_log < 240) {
        ++g_pad_button_log;
        glog("controle-sinal: v38.139 nativePadButton device=%d botao=%d down=%d amostra=%d original-sempre", device, button, down ? 1 : 0, g_pad_button_log);
    }
    if (g_pad_button) g_pad_button(env, thiz, device, button, down);
}

static int register_exported_natives(JNIEnv* env)
{
    int registered = 0;
    void* libs[3] = { g_game, g_fmod, g_fmodstudio };
    for (size_t i = 0; i < sizeof(kNatives) / sizeof(kNatives[0]); i++) {
        const NativeEntry& e = kNatives[i];
        void* fn = NULL;
        for (int l = 0; l < 3; l++) {
            if (!libs[l]) continue;
            fn = dlsym(libs[l], e.symbol);
            if (fn) break;
        }
        if (!fn) { glog("native nao encontrado: %s", e.symbol); continue; }
        /* Wrappers keep the loader's versions (bridge does the same). */
        if (strcmp(e.name, "nativeSetDataPaths") == 0) {
            g_set_data_paths = (SetDataPathsFn)fn;
            fn = (void*)SetDataPaths;
        } else if (strcmp(e.name, "nativeHandleKeyboardInput") == 0) {
            g_keyboard_input = (KeyboardInputFn)fn;
            fn = (void*)KeyboardInput;
        } else if (strcmp(e.name, "nativePadAxis") == 0) {
            g_pad_axis = (PadAxisFn)fn;
            fn = (void*)PadAxisProbe;
        } else if (strcmp(e.name, "nativePadButton") == 0) {
            g_pad_button = (PadButtonFn)fn;
            fn = (void*)PadButtonProbe;
        }
        jclass cls = env->FindClass(e.cls);
        if (!cls) {
            glog("classe nao encontrada: %s (%s)", e.cls, e.name);
            env->ExceptionClear();
            continue;
        }
        JNINativeMethod m = { const_cast<char*>(e.name), const_cast<char*>(e.sig), fn };
        if (env->RegisterNatives(cls, &m, 1) != JNI_OK) {
            glog("RegisterNatives falhou: %s.%s", e.cls, e.name);
            env->ExceptionClear();
        } else {
            ++registered;
        }
        env->DeleteLocalRef(cls);
    }
    glog("registered %d native methods", registered);
    glog("controle: v38.160 wrappers nativePadAxis/Button instalados=%d/%d sinal-v38.139-original-sempre menus-facade-direto gatilhos-dex104-105 hooks128", g_pad_axis ? 1 : 0, g_pad_button ? 1 : 0);
    return registered;
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* reserved)
{
    /* g_pagesz was never initialised in the first draft of this file;
     * with 0, make_writable computes a 0-length range and every hook
     * install would fail (or segfault on the memcpy). Initialise it
     * here, before anything patches. */
    g_pagesz = sysconf(_SC_PAGESIZE);
    if (g_pagesz <= 0) g_pagesz = 4096;
    glog("projeto 116 loader v38.160-movimento-loader: JNI_OnLoad");
    ApplyVulkanTest();

    g_game = dlopen("libgofx.so", RTLD_NOW);
    if (!g_game) { glog("dlopen libgofx.so FALHOU: %s", dlerror()); return JNI_ERR; }
    g_fmod = dlopen("libfmod.so", RTLD_NOW);
    if (!g_fmod) glog("dlopen libfmod.so falhou (continuar): %s", dlerror());
    g_fmodstudio = dlopen("libfmodstudio.so", RTLD_NOW);
    if (!g_fmodstudio) glog("dlopen libfmodstudio.so falhou (continuar): %s", dlerror());

    if (!find_gofm()) {
        glog("game lib nao encontrado em /proc/self/maps");
        return JNI_ERR;
    }

    run_installs();

    /* fmod first, then the game — same order as the bridge
     * (CallGuestJniOnLoad libfmod.so, then libgofm.so). */
    JNIEnv* env = NULL;
    if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    typedef jint (*JniOnLoadFn)(JavaVM*, void*);
    if (g_fmod) {
        JniOnLoadFn f = (JniOnLoadFn)dlsym(g_fmod, "JNI_OnLoad");
        if (f) { jint v = f(vm, NULL); glog("libfmod.so JNI_OnLoad -> 0x%x", v); }
        else glog("libfmod.so sem JNI_OnLoad");
    }
    JniOnLoadFn gf = (JniOnLoadFn)dlsym(g_game, "JNI_OnLoad");
    if (!gf) { glog("libgofx.so sem JNI_OnLoad"); return JNI_ERR; }
    jint gv = gf(vm, NULL);
    glog("libgofx.so JNI_OnLoad -> 0x%x", gv);

    /* Register ALL exported natives (port of bridge_main.cpp
     * RegisterExportedNatives, after the JNI_OnLoads — same order as
     * the bridge). The game's JNI_OnLoad does NOT register them (it
     * only does FindClass/GetMethodID/NewGlobalRef — verified by
     * disassembly), and the VM's default lookup cannot see a dlopened
     * lib, so without this the first native call in onCreate
     * (isCrashreportingEnabled) crashes with UnsatisfiedLinkError. */
    int nreg = register_exported_natives(env);
    glog("projeto 116 loader v38.160-movimento-loader: ready (%d natives)", nreg);
    return JNI_VERSION_1_6;
}
