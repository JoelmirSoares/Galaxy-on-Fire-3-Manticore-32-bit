/*
 * loader_p116.c — projeto 116, native 32-bit loader (v9).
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
* v9 installs (same 25 as v1/v2/v3/v4/v5/v6/v7/v8, + full native registration): Block A (progress fallback, shop, rewards, audio),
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
static void glog(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    __android_log_print(ANDROID_LOG_INFO, TAG, "%s", buf);
    int fd = open(LOGFILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        dprintf(fd, "%s\n", buf);
        close(fd);
    }
}

/* ------------------------------------------------------------------ */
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

static uintptr_t resolve_sym_in(const char *path, uintptr_t base,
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

static uintptr_t resolve_sym2(const char *name)
{
    uintptr_t r = resolve_sym_in(g_gofm_path, g_gofm_base, name);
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

/* 8-byte hook. FAIL-CLOSED: refuses any target that is not 0 mod 4. */
static int install_hook_stub(uintptr_t func_even, uintptr_t target_thumb,
                             const char *what)
{
    if ((func_even & 3u) != 0u) {
        glog("hook8 REFUSED %s em 0x%08lx (alvo %lu mod 4 — usar hook10)",
             what, (unsigned long)func_even,
             (unsigned long)(func_even & 3u));
        return 0;
    }
    uint32_t data[2];
    data[0] = 0xF000F8DFu; /* halfwords f8df f000, little-endian */
    data[1] = (uint32_t)(target_thumb | 1u);
    patch_write(func_even, data, 8);
    glog("%s: hook8 instalado em 0x%08lx -> 0x%08lx", what,
         (unsigned long)func_even, (unsigned long)target_thumb);
    return 1;
}

/* 10-byte hook. FAIL-CLOSED: refuses any target that is not 2 mod 4. */
static int install_hook_stub_10(uintptr_t func_even, uintptr_t target_thumb,
                                const char *what)
{
    if ((func_even & 3u) != 2u) {
        glog("hook10 REFUSED %s em 0x%08lx (alvo %lu mod 4 — usar hook8)",
             what, (unsigned long)func_even,
             (unsigned long)(func_even & 3u));
        return 0;
    }
    uint8_t data[10];
    uint16_t *h = (uint16_t *)data;
    h[0] = 0xF8DF; h[1] = 0xF004; h[2] = 0xBF00;
    *(uint32_t *)(data + 6) = (uint32_t)(target_thumb | 1u);
    patch_write(func_even, data, 10);
    glog("%s: hook10 instalado em 0x%08lx -> 0x%08lx", what,
         (unsigned long)func_even, (unsigned long)target_thumb);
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
    if ((fn_even & 3u) != 0u) {
        glog("hookARM REFUSED %s em 0x%08lx (alvo %lu mod 4)",
             what, (unsigned long)fn_even,
             (unsigned long)(fn_even & 3u));
        return 0;
    }
    for (unsigned i = 0; i < keep; i++) {
        if (*(volatile uint32_t*)(fn_even + 4 * i) != head[i]) {
            glog("hookARM %s: prologo inesperado em 0x%08lx+%u (0x%08x != 0x%08x)",
                 what, (unsigned long)fn_even, 4 * i,
                 *(volatile uint32_t*)(fn_even + 4 * i), head[i]);
            return 0;
        }
    }
    size_t total = 4 * keep + 8;
    uint8_t* t = (uint8_t*)alloc_exec(total);
    if (!t) { glog("hookARM %s: mmap falhou", what); return 0; }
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
#include "block_a1.cpp"
#include "block_a2.cpp"
#include "block_b.cpp"
#include "block_c.cpp"

static void* g_game;
static void* g_fmod;
static void* g_fmodstudio;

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
    InstallBossDeath();
    InstallBossLadder();
    InstallFrameStats();
    InstallLensFlareTrace();
    InstallDynMeshTrace();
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
    glog("projeto 116 loader v9: JNI_OnLoad");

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
    glog("projeto 116 loader v9: ready (%d natives)", nreg);
    return JNI_VERSION_1_6;
}
