# projeto 116 — BUILD.md

**Project:** fresh native 32-bit rebuild of Galaxy on Fire 3 from the 116 APK +
KiritoJPK's bridge loader source. **Forget everything old:** no v4 line, no Wave
38 line, no restore list, no old hooks or versions. Nothing from those lines is
carried into this project except proven low-level *mechanisms* (hook primitives,
APK assembly pipeline, dex repair tool) and two documented diagnoses
(FMOD JNI_OnLoad crash, progress-load fallback) — the *content* (which hooks,
which tables, which prices) comes fresh from Kirito's source.

**Started:** 2026-12-10 00:26 -03 (Joelmir: "Começe agora").
**Work dir:** `~/workspace/gof3-apk-analysis/new-project/`
**Delivery:** APK attached directly in the chat, NOT via Google Drive.
**Phone test remains the proof** — one test per version; the sim proves the
mechanism, never the game behaviour.

## Inputs (all verified 2026-12-10)

| Input | SHA-256 / value |
|---|---|
| `gof3_arm64_116_thra.apk` (`~/workspace/user/files/`) | `2019ab6afa3c9fbe162e49390c3abddfbb050be9a8307ae611d6273df71ac053` |
| `libgofm_arm32.so` (pristine, from the 116) | `e1343391eb2573e8343396b7201d3a6a210b2b4cad3f8e4312d3ee8f5702c211` |
| `assets/game.jet` (116) | `c5fa6da72399167171f89bfbe05d08062106b6ada9557b87b21d57db42ebdf56` |
| `classes.dex` (116, unpatched) | `d96dccbd103531ee7b36b19ff56c16ee82fff11738717774dc37250680161257` |
| `classes.dex` (patched, fmod loads restored) | `bc327bba8419c5153e015bfaaf9a1251e3456988799de85ec20c73a8c658da32` |
| Kirito source zip `gof3_arm64_bridge_12_fpf4.zip` | 74,893,619 B, 1348 files |
| Kirito source extracted | `~/workspace/gof3-apk-analysis/bridge-source-116/`, analysis in `REPORT.md` (967 lines, 25 Install...) |

## Base assembly (v1 stage, verified 2026-12-10)

`work/v1/stage/` — fresh extract of the 116 APK, META-INF excluded:
- 64-bit Dynarmic bridge `lib/arm64-v8a/libgofm.so` (SHA `072a6ccb…`, 4,875,832 B) **deleted**.
- 6 arm32 guest libs moved to `lib/armeabi-v7a/` with plain SONAMEs:
  `libgofm_arm32.so→libgofm.so`, `libfmod_arm32.so→libfmod.so`,
  `libfmodstudio_arm32.so→libfmodstudio.so`, `libcrashlytics_arm32.so→libcrashlytics.so`,
  `libcrashlytics-envelope_arm32.so→libcrashlytics-envelope.so`,
  `libunwind-crashlytics_arm32.so→libunwind-crashlytics.so`.
- `libgofm.so` and `assets/game.jet` byte-identical to the 116 (SHAs above).
- `classes.dex`: the two NOP'd `loadLibrary` invokes in
  `MainActivity.loadNativeLibraries()` restored by `work/v1/patch_dex.py`
  (same-size binary patch; only the two 6-byte NOP runs changed in the body;
  patched dex SHA matches the proven v3 dex exactly). This is the proven fix
  for the deterministic FMOD crash (`libfmod.so+0xcd3d0`, `JNI_OnLoad` of
  libfmod never ran because Java never loaded "fmod"). No loader-side
  `JNI_OnLoad` call for fmod is used — the dex restore is the single mechanism.

## Toolchain

- NDK r27c: `~/workspace/gof3-apk-analysis/build-wave38-fix15/android-ndk-r27c`
  (clang `--target=armv7a-linux-androideabi23`, `-mthumb -march=armv7-a
  -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared -llog -ldl -pthread`)
- build-tools 33.0.2: `~/workspace/gofa-investigation/launcher-build/sdk/build-tools/33.0.2`
  (`zipalign`, `apksigner`)
- `patchelf` 0.19.3.0 installed via pip (DT_NEEDED injection of the loader)
- Keystore: `~/workspace/gof3-apk-analysis/bridge-removal-116/gof3-116-native.keystore`
  (alias `gof3116native`) — **reused deliberately**: same app identity as the
  earlier 116 native test installs, so v1 installs over them and keeps saves.
  It is signing identity only, not old-line content.
- No `adb` on this VM — phone tests are arranged by the parent agent.

## Version plan (REPORT.md §7, blocks A–E)

- **v1 — Base + economy (Block A):** progress fallback (Kirito) + shop (28
  offers, bridge prices 50/25/1000/1000 MT, credit/revive bonuses) + rewards
  (kill bounty, weapon upgrades in credits, HUD refresh) + audio (6 FMOD
  buffers, runtime patch). No login bypass: the bridge does not need one
  (offline dex) and the loader-less v3 already reached the menu — if the phone
  test shows a login block, that is a finding, not an assumption.
  MissionFinish wrapper in v1 calls the original + pays the bounty; the
  Before/After calls into boss_events / blueprint_drops / events land in
  Blocks B/C (marked TODO in code).
- **v2 — Missions, events, blueprints (Block B):** contracts (createExplore
  wrapper) + events (4 seasons) + blueprint drops + mission difficulty +
  InformantsGateBosses + save redirect + volume filter (bridge_main extras).
- **v3 — Bosses and informants (Block C):** informants + boss death + boss
  ladder (complete, InformantsDone/isDead + lock group B) + boss events
  (PES::add per boss + save catch-up + `0x13aac3e` patch). Requirements carried
  from the old line's v4.2.4 as *requirements only* (not code): informant name
  long-form (`[p+8]` is a pointer) and reconnect-on-spawn.
- **v4 — Flight, hangar, system polish (Block D):** flight tweaks (brake
  camera + Switch turn + touch exponent — exponent is a decision point, it
  changes the curve) + hangar return (3 patches) + lore images (code only;
  .jpg files are NOT in the zip) + flash patches (needs an `inflate` solution)
  + frame stats (frame clock) + lens flare steady + background idle +
  UI unchanged + tutorial map-back fallback.
- **Block E — Data verification (no code):** ✅ PROVEN 2026-12-10 (subagent
  verification, read-only, `/tmp/p116datacheck/`): the 116 `data.pdb` is
  **byte-identical** to Kirito's final `golden_icon/mods/data.pdb`
  (SHA `b1cecec0287ac3669982b4e280d9d45251a949a73accc4ce3b27c30d6adaf7e5`,
  23,157,726 B) and `swf/menb.gfx` is byte-identical to
  `extras/golden_icon/mods/swf/menb.gfx` (SHA `ad362e54…`). So fixups 19–26
  are ALL present in the 116: TUTO_011 boss tutorial, `Shop_AllGoldenShips`
  (`android-fixups20-offer/item`, icon `bundle08` — fixups24), 5 single ships
  + `Ship_Shop_Dev` "Development Ships" / "11 SHIPS" (fixups25), upgrade
  prices (fixups26), Ti-Nung/Chu'Koth gold fixes (fixups21–23). 28 `_Gold_T0`
  entities present. `bundle14` now only on `Ship_Dragon`. No `mods.jet` and
  no loreimages in the 116 APK — everything is baked into `game.jet`.
  Caveat: proof rests on the SHA match to Kirito's generated output (the
  fixup scripts were not re-run; `pdb.py` is absent from the zip).

Out of scope (no bridge equivalent, decided after parity): Full Story,
tiers, CE01/CE02, Tibah-Kaan/Bh'anthar, bosses without missions, gacha,
calendar, event-reward purchase, incentivised actions, All* packs.

## Mandatory verification (skill: arm_thumb_hook_alignment_verification)

For every hook, before building:
- exact target address + address mod 4 + hook form (8-byte `ldr pc` form ONLY
  on 0 mod 4 targets; 10-byte form ONLY on 2 mod 4 targets);
- full overwritten prologue replayed in the trampoline; no instruction split
  at the patch boundary;
- alignment table (address, mod 4, form, computed jump target) run against
  the built binary — every row must pass before signing;
- counterfactual: the table check run against the previous broken source must
  FAIL there before it is trusted on the new source;
- fail-closed runtime check in the loader: refuse a mismatched form, log the
  target address;
- table result and phone result reported as SEPARATE checks; never claim a
  hook works from the table alone.

Sim (before declaring a version ready): symbol resolution + expected prologue
bytes at every hook target in the pristine `libgofm_arm32.so`; patch-byte
verification; alignment table; APK checks (`zipalign -c`, `apksigner verify`,
no arm64, game.jet SHA = 116's). The sim proves the mechanism; only the phone
test proves the game behaviour.

## Decisions / open points (for the parent agent / Joelmir)

- **Shop prices:** v1 ports the bridge's prices (ships 50 MT, weapons 25 MT,
  golden pack 1000 MT, dev ships 1000 MT). The old line used 1 MT display /
  0 charge — that decision was explicitly forgotten with the old line.
  Flag: with a ~15 MT balance the user cannot buy a 50 MT ship on the phone
  test — confirm whether bridge prices stand or a test price is wanted.
- **Touch steering exponent 1.0** (Block D): bridge has it active; it changes
  the steering curve, not the lag. Decide with Joelmir before v4.
- **Lore images:** code ports, but the `.jpg` files are not in the zip —
  source unknown; Block D will report this as a gap, not silently skip it.
- **Flash patches:** needs an `inflate` interception in native (no
  thunks_libc); solution TBD in Block D.

## Status

- [x] Inputs verified (APK / .so / game.jet / dex SHAs)
- [x] v1 stage assembled (bridge deleted, arm32 libs moved, dex patched)
- [x] Toolchain ready (NDK r27c, build-tools 33.0.2, patchelf, keystore)
- [ ] Kirito source specs (shop / rewards+progress+audio / data.pdb) — 3 reader subagents running
- [ ] v1 loader source (`src/loader_p116_v1.c` + stubs)
- [ ] Alignment table + counterfactual + sim
- [ ] v1 APK built + verified
- [ ] v1 phone test (parent agent)

---

# projeto 116 — v1 build record (subagent build, 2026-12-10 ~04:17 -03)

**APK:** `apk/GOF3_projeto116_v1.apk`
**SHA-256:** `c4cecc9b446cb21700d02f4bb5242185b66d381739bb1b29d6a4c68cc3881c6f`
**Size:** 83,333,193 bytes. **Delivery:** attached directly in the chat, NOT via Google Drive.
**Loader:** `src/loader_p116.cpp` (700 lines) + `block_a1.cpp` (105) + `block_a2.cpp` (914)
+ `block_b.cpp` (2,168) + `block_c.cpp` (2,710) + `.inc` tables verbatim.
All 25 Install functions from the bridge are ported in ONE build (not v1–v4).

## What was ported (all 25, bridge order)

| Block | Installs |
|---|---|
| A1 (`block_a1.cpp`) | InstallProgressFallback, InstallAudio |
| A2 (`block_a2.cpp`) | InstallShop, InstallRewards |
| B (`block_b.cpp`) | InstallEvents, InstallBossEvents, InstallBossLadder, InstallBossDeath, InstallInformants, InstallBlueprintDrops, InstallContracts |
| C (`block_c.cpp`) | InstallTutorialTrace, InstallHangarTrace, InstallLoreImages, InstallMissionDifficulty, InstallFlightTweaks, InstallHangarReturn, InstallBackgroundIdle, InstallUiUnchanged, InstallFlashPatches, InstallFrameStats, InstallLensFlareTrace, InstallMapPacing, InstallTouchTrace, InstallDynMeshTrace |

Plus the loader's JNI layer (ported from `bridge_main.cpp`): fmod `JNI_OnLoad` then
game `JNI_OnLoad` (same order as the bridge), save redirect to the data folder
(+ one-time copy of an existing private save), volume-key filter (24/25/164).
Bridge flags kept exactly (see `PORTING.md` §2): shop 50/25/1000/1000 MT,
contracts max 3 / XP 25%, kill bounty 25% credits 100–500 / 25% MT 1–5,
events 1/day, tickets always 30, audio 6 buffers, background idle 10 ms, etc.

## Loader architecture (decisions + fixes found during the build)

- **Adopted `src/loader_p116.c` (side chat) as the single loader base**; my own
  framework (`native.h/cpp`, `loader_main.cpp`, `hooks.h`) was moved, preserved,
  to `work/framework-alt/` (see its README). One loader only — no competing builds.
- **DT_NEEDED design BLOCKED (verified):** the game lib's `.dynstr` has no slack
  for a loader-name string (no zero runs ≥ 18 bytes), so a DT_NEEDED entry cannot
  name the loader (the `.dynamic` section has spare slots, the string has nowhere
  to go). The loader was therefore adapted to the **dlopen design**: the loader
  IS `libgofm.so`; at `JNI_OnLoad` it dlopens the game (renamed to `libgofx.so`,
  SONAME patched in place `libgofm.so`→`libgofx.so`, same length, 1 byte) and
  `libfmod.so`, installs hooks, calls fmod's `JNI_OnLoad` then the game's, and
  re-registers the two wrapped natives. No game-lib modification beyond the
  1-byte SONAME patch. **The loader MUST be used with the UNPATCHED 116 dex**
  (below) — do not combine it with the patched dex in `work/v1/stage/`.
- **`g_pagesz` was never initialised** in the first draft of `loader_p116.c`
  (declared, never set) — with 0, `make_writable` computes a 0-length range and
  every hook install would fail/segfault. Fixed: initialised in `JNI_OnLoad`
  (`sysconf(_SC_PAGESIZE)`).
- **Converted to C++** (`loader_p116.c` → `loader_p116.cpp`): the block ports need
  `std::string` directly (NDK libc++, same layout as the game's statically-linked
  libc++ — verified). Added the missing casts, `extern "C"` on `JNI_OnLoad`,
  C++-style JNI calls, and an ARM-mode hook installer (`install_hook_arm`,
  for `ui_unchanged.cpp`).
- **Vsync trampoline bug found and fixed by the coordinator** (`block_c.cpp`,
  `BuildVSyncTrampoline`): the first draft's `ldr.w` immediates were wrong
  (first literal collided with the second instruction at +0x0c; the return
  address at +0x14 was never read). Corrected to `ldr.w r0,[pc,#8]` (literal
  +0x10) and `ldr.w pc,[pc,#4]` (literal +0x14), verified by Thumb
  disassembly (`@ 0x10`, `@ 0x14`). This is the only manual-fixup trampoline
  in the build (the vsync prologue is PC-relative); all other trampolines copy
  the prologue verbatim (verified PC-relative-free by the sim).
- **Rewards stubs NOT reused:** `0xfb2f80`/`0xfb2f88` are NOT dead code in the
  116 `.so` (live branches to `0xfb2f80`/`0xfb2f7c`; `0xfb2f82+` is the
  `startShipRepair` epilogue with stack canary). The quick-finish stub is
  allocated near the lib (`alloc_exec_near`, within BL ±16 MB) instead.
- **`setQuickFinish` NOT hooked at entry:** it has 3 callers (Device/Ship/Weapon
  `updateUgrade`) and the bridge only changes weapons — an entry hook would
  rewrite ship/device buttons to credits. The view-update hook is at
  `updateUgrade` entry instead (same scope: `update()` is the only caller).
- **MapPacing / DynMeshTrace ported but INACTIVE** per bridge flags
  (`kMapSteady30Fps=false`, `kDynMeshTrace=false`); steering brake inactive
  (factor 1.0). Nothing removed.
- **MissionFinish restores hook `0x13aa8de`:** the 116 `.so` already carries the
  old patched form (`f408 bb3d`); the port restores it to `f8d6 1080`.

## Dex decision (CONFLICT with the v1-stage plan above — read this)

This build uses the **116 dex AS-IS (unpatched)**:
`classes.dex` SHA `d96dccbd103531ee7b36b19ff56c16ee82fff11738717774dc37250680161257`,
`classes2.dex` SHA `56fed49c5123d5f6d6826bf1bc52465d1214bd53a94169067a7394bc54d8f16b`.
The 116 dex's `loadLibrary` for fmod is NOP'd, so the VM never calls fmod's
`JNI_OnLoad` — the loader calls it explicitly, exactly as the bridge does
(`CallGuestJniOnLoad(libfmod.so)` then `CallGuestJniOnLoad(libgofm.so)`).
The `work/v1/stage/` plan above patches the dex instead and states "no
loader-side JNI_OnLoad call for fmod". **These two mechanisms must NOT be
combined** — a patched dex + this loader would call fmod's `JNI_OnLoad` TWICE
(unproven). If the parent prefers the dex-patch mechanism, the loader's fmod
call must be removed first.

## Keystore (CONFLICT with the reuse note above — read this)

This build signs with a **NEW dedicated keystore** `work/p116.keystore`
(alias `p116`, RSA 2048, 10,000 days), created 2026-12-10, per the subagent
task ("new dedicated keystore, do not reuse old keys"). Password is in
`work/keystore-password.txt` (mode 600) — NOT in this file. Consequence: this
APK does NOT install over the old 116 native test installs (different signing
key); uninstall first (wipes that app's data — back up the save first).
The v1-stage plan above reuses `bridge-removal-116/gof3-116-native.keystore`
to keep saves; if the parent prefers reuse, re-sign with that key instead.

## Sim (work/sim_p116.py) — 0 FAIL, 0 UNRESOLVED

Run against the pristine `libgofm_arm32.so` from the 116:
- **128/128** mangled names in `resolve_sym2()` resolve in the game dynsym.
- **32/32** direct hook sites pass alignment (8 B → 0 mod 4, 10 B → 2 mod 4,
  ARM → 0 mod 4) and prologue bytes match the pristine `.so`.
- **27/27** helper-wrapper call sites (`TutWrap`/`TutProbe`/`HangarProbe`/`BdWrap`)
  pass alignment + prologue bytes.
- **18/18** fixed `gofm()` offsets inside the file.
- **Total: 205 PASS, 0 FAIL, 0 UNRESOLVED.**
- **Counterfactual validated:** corrupting one expected halfword
  (`sanitize` `0xb083`→`0xb084`) makes the sim FAIL exactly there (exit 1);
  the real source passes (exit 0). The sim is not vacuous.
- The sim itself caught and fixed 3 of its own bugs during the build (Thumb-bit
  clearing, 16/32-bit width, function-scoped `kHead` arrays) — the final run
  above is the corrected sim.

## APK verification (all pass)

- `apksigner verify`: **Verifies** (v1, v2, v3 schemes all true).
- `zipalign -c -v 4`: **Verification successful** (628 files).
- **No arm64**: only `lib/armeabi-v7a/` (7 libs: loader `libgofm.so`,
  game `libgofx.so`, `libfmod.so`, `libfmodstudio.so`, `libcrashlytics.so`,
  `libcrashlytics-envelope.so`, `libunwind-crashlytics.so`).
- `assets/game.jet` SHA = 116's (`c5fa6da7…`); `classes.dex` = unpatched 116;
  `classes2.dex` = 116's. Loader `.so` in the APK == `out/libgofm.so`
  (SHA `6ada29707ef6617e0589ea4e5db407f97c661efe184ceb0a3024da05dbd1707e`;
  rebuild is reproducible — same SHA).
- **Disassembly of the built loader `.so` (from the APK):** `JNI_OnLoad`
  present (Thumb, 0x2a770), calls `sysconf` (`_SC_PAGESIZE`), calls `dlopen`
  twice (PLT stub verified as `dlopen@LIBC` via `R_ARM_JUMP_SLOT`), imports
  `dlopen`/`dlsym`/`mmap`/`mprotect`; 31× `#0xf8df` (hook-form `ldr.w pc`
  instructions) present; strings `libgofx.so`/`libfmod.so` present; game lib
  SONAME in the APK is `libgofx.so`.

## What is NOT proven (honest limits — phone test decides)

- **The phone test is the only proof** that the game runs, the hooks fire, and
  the contents behave. The sim proves the mechanism (symbols resolve, prologues
  match, alignment is right); it cannot prove game behaviour.
- **Flash patches:** NOT proven that the `.gfx` path uses the imported `inflate`
  (`ZLibFileImpl::Inflate` 0x219ea5c is ARM; could not confirm by disassembly
  whether it uses the imported `inflate` or the static `mz_inflate` 0x15d5529).
  The port hooks the imported `inflate` (mirrors the bridge). Phone test must
  show `flash patch:` lines; if none appear, the `.gfx` path uses `mz_inflate`
  and this hook does not apply.
- **Lore images:** code ported, but the `.jpg` files are NOT in the bridge zip.
  Without them the lore entries show text only. Pending Joelmir: where do the
  `.jpg` come from (pack into `assets/mods.jet` as `mods/loreimages/*.jpg`?).
- **§4b reconnect (exact container-UID match):** ported conservatively — the
  reconnect only acts on live `OnEntityDestructed` items that watch NO entity
  and carry the has-bit `process()` tests. The exact match
  (`entityContainer == spawn target container`) is PENDING: the `proto::ScriptItem`
  field offsets are not derivable from the bridge source.
- **Shop prices are the bridge's** (ships 50 MT, weapons 25 MT, golden 1000 MT,
  dev 1000 MT). With a ~15 MT balance the user cannot buy a 50 MT ship on the
  phone test — confirm whether bridge prices stand or a test price is wanted
  (same flag as the v1 plan above).
- **Vsync manual-fixup trampoline:** reviewed and fixed by the coordinator and
  verified by disassembly, but only the phone test proves it runs (fallback:
  count vsyncs from the step hook exists in code).
- **Block A agent failure:** the first Block A subagent errored (output token
  cap) before writing anything; the block was re-dispatched as A1+A2, both
  delivered and verified. The Block B agent also hit the token cap on its final
  report, but its file was complete and verified by compilation + the sim.

## Phone test (what to check)

1. Game launches, reaches the menu (loader `JNI_OnLoad` runs, `wave1.log` shows
   `projeto 116 loader v1: ready` + the 25 install lines, no `REFUSED`/`STUB`).
2. Shop: 28 offers (21 Prog + Dragon + golden + 5 ships + dev), bridge prices,
   purchase grants the item.
3. Kill bounty, weapon upgrades in credits, contracts (max 3), events (4 seasons).
4. Boss ladder / informants / boss death / blueprint drops behave as the bridge.
5. `flash patch:` lines present (see above); lore entries (text only until `.jpg`s).
6. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.

---

# projeto 116 — v2 build record (crash fix, 2026-12-10 ~04:26 -03)

**APK:** `apk/GOF3_projeto116_v2.apk`
**SHA-256:** `40c5a222b7424de00e124106a905a391247fd9cfa02dfbf8689d560124417cb2`
**Size:** 83,488,865 bytes. **Delivery:** attached directly in the chat, NOT via Google Drive.
**Change vs v1:** ONLY the `libc++_shared.so` crash fix + version banner v1→v2.
Same 25 installs, same content, same dex/game.jet.

## The crash (phone, Joelmir, 2026-12-10 01:22:03, SM-G780G)

Crash log `crash-com-dsfishlabs-gofmanticore-10_12-01-22-03_134_14_a3zi.log`:
`java.lang.UnsatisfiedLinkError: dlopen failed: library "libc++_shared.so" not found:
needed by .../lib/arm/libgofm.so`, at `MainActivity.loadNativeLibraries
(MainActivity.java:60)`.
**Cause:** the v1 loader was converted to C++ (`std::string`) and linked
against NDK libc++ **shared** — `readelf -d out/libgofm.so` (v1) showed
`NEEDED libc++_shared.so` — but the APK does not ship that lib in
`lib/armeabi-v7a/`, so the VM's `loadLibrary("gofm")` failed at startup.
(The bridge never had this problem: its loader is 64-bit and ships its own
runtime; the game lib itself statically links its libc++.)

## The fix (option (a) — static libc++, worked first try)

Rebuilt the loader with `-static-libstdc++` added to the v1 link line
(NDK r27c `clang++`, same target/flags as v1):
`clang++ --target=armv7a-linux-androideabi23 -mthumb -march=armv7-a
-mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared -static-libstdc++
-llog -ldl -pthread -o out/libgofm.so src/loader_p116.cpp`.
No source change was needed beyond the banner (v1→v2 in
`src/loader_p116.cpp`: header comment, `v2 installs` line, log lines
`projeto 116 loader v2: JNI_OnLoad` / `projeto 116 loader v2: ready`).
The v1 loader is preserved at `work/v2/libgofm-v1.so`
(SHA `6ada29707ef6617e0589ea4e5db407f97c661efe184ceb0a3024da05dbd1707e`).

**Dependency check (the crash is gone by construction):**
- v2 loader `out/libgofm.so` (704,860 B, SHA
  `1942db7b4761f54e68981942e0a62d8c2b9451fd3738d574fac6f5e642a464aa`):
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  **no `libc++_shared.so`**.
- All 111 undefined symbols are `@LIBC` (system libc, present on every
  device); the only C++-ABI ones are `__cxa_atexit`/`__cxa_finalize`,
  which bionic's `libc.so` provides. 351 `__ndk1` symbols are DEFINED in
  the loader (static libc++ baked in).
- No other lib outside the APK is needed: the game + fmod + crashlytics
  libs are the same as v1, and the loader's only deps are the four system
  libs above.

## Re-verification (all pass, same as v1)

- **Sim** (`python3 work/sim_p116.py`): **205 PASS, 0 FAIL, 0 UNRESOLVED**
  (128/128 symbols, 32/32 hook sites, 27/27 helper call sites,
  18/18 fixed offsets).
- `apksigner verify`: **Verifies** (v1+v2+v3 schemes true, v3.1/v4 false —
  same as v1).
- `zipalign -c -v 4`: **Verification successful** (628 files).
- **No arm64**: only `lib/armeabi-v7a/` (7 libs).
- Loader `.so` in the APK == `out/libgofm.so` (SHA `1942db7b…`), and its
  `NEEDED` re-checked after extraction from the signed APK (same 4 libs).
- `classes.dex` = unpatched 116 (`d96dccbd…`), `assets/game.jet` = 116's
  (`c5fa6da7…`) — unchanged from v1.
- **Packaging note:** the first v2 zip deflated `libgofx.so` (APK 53 MB);
  v1 stores it uncompressed. Rebuilt with `libgofx.so` STORED (like v1):
  final APK 83,488,865 B (~101 KB larger than v1 — the bigger loader).

## Signing (same key as v1 — installs over v1, no uninstall)

Signed with `work/p116.keystore` (alias `p116`, v1+v2+v3 schemes).
Certificate SHA-256 `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
— identical to v1, so **v2 installs over v1 and keeps the save**.
Note: `apksigner --key-pass file:...` fails on this keystore
(`end of file reached`) — the password file holds one line; omit
`--key-pass` and apksigner defaults the key password to the keystore
password. That is how v2 was signed.

## Phone test (what to check — same as v1, plus the crash is gone)

1. Game launches (no more `UnsatisfiedLinkError`), reaches the menu;
   `wave1.log` shows `projeto 116 loader v2: ready` + the 25 install
   lines, no `REFUSED`/`STUB`.
2. Shop: 28 offers, bridge prices, purchase grants the item.
3. Kill bounty, weapon upgrades in credits, contracts (max 3), events
   (4 seasons).
4. Boss ladder / informants / boss death / blueprint drops behave as the
   bridge.
5. `flash patch:` lines present; lore entries (text only until `.jpg`s).
6. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.

---

# projeto 116 — v3 build record (crash fix, 2026-12-10 ~04:30 -03)

**APK:** `apk/GOF3_projeto116_v3.apk`
**SHA-256:** `e621e46ff80669508d6c4a4cfdecfcda98e9f4a176c09a3d7b354a4242fb463b`
**Size:** 83,480,649 bytes. **Delivery:** attached directly in the chat, NOT via Google Drive.
**Loader:** `src/loader_p116.cpp` (v3) + `src/natives_table.inc` (verbatim copy of the bridge's table).
Only change vs v2: full native-method registration (below). Same 25 installs, same flags.

## The crash (phone, Joelmir, 2026-12-10 01:29:45, SM-G780G)

Crash log `JJ_15_cjtu.log`:
`java.lang.UnsatisfiedLinkError: No implementation found for boolean
com.dsfishlabs.ae3.NativeHandler.isCrashreportingEnabled()` at
`AE3Activity.onCreate (AE3Activity.java:160)` ← `MainActivity.onCreate
(MainActivity.java:82)`. This is AFTER `loadNativeLibraries` — the v2
loader loaded fine (no more `libc++_shared.so` error). The first native
call in `onCreate` has no implementation.

## Cause (proven, three independent pieces)

1. **The v2 loader assumed the game's `JNI_OnLoad` registers the
   natives.** Its comment said: "the game's own JNI_OnLoad already
   registered the rest as real native pointers" — and it only
   re-registered the 2 wrapped natives. That assumption is FALSE.
2. **Disassembly of the game's `JNI_OnLoad`** (`libgofx.so` 0x15da501,
   220 B, Thumb, via NDK `llvm-objdump --triple=thumbv7-linux-androideabi`):
   it only calls FindClass (table offset 0x18), GetObjectClass (0x7c),
   GetMethodID (0x84) and NewGlobalRef (0x54), then returns
   `JNI_VERSION_1_6` (0x10004). **No call to RegisterNatives (offset
   0x35c) anywhere in the 220 bytes.** It only caches classes/methods.
3. **Default JNI lookup cannot see a dlopened lib.** In the original
   game the dex loaded the game lib directly via `System.loadLibrary`,
   so the VM found the `Java_*` symbols. Here the game lib
   (`libgofx.so`) is dlopened by the loader, so the VM's default lookup
   never sees it — and nothing registered the methods. The crash is the
   proof: `isCrashreportingEnabled` IS exported by the game lib
   (`libgofx.so` 0x15db551, 4 B — a stub returning false) but was never
   registered.

**How the bridge avoids this:** `bridge_main.cpp` `RegisterExportedNatives`
iterates `kNatives` (79 entries, `natives_table.inc`, "generated from the
smali of 2.1.3"), resolves each symbol in `libgofm.so` / `libfmod.so` /
`libfmodstudio.so`, makes a guest trampoline and `RegisterNatives` each
one (wrapping `nativeSetDataPaths` and `nativeHandleKeyboardInput`,
pacing `nativeNotifyVSyncHappened` at 60 Hz, full display on
`nativeOnResume`). The bridge's `JNI_OnLoad` calls it AFTER the guest
`JNI_OnLoad`s — the same order used here.

**Symbol mapping (verified by `readelf --dyn-syms` on the v2 APK libs):**
all 79 table symbols resolve — 77 in `libgofx.so` (game), 2 in
`libfmod.so` (`Java_org_fmod_MediaCodec_fmodGetSize`,
`Java_org_fmod_MediaCodec_fmodReadAt`), 0 missing, 0 in crashlytics /
fmodstudio. `libgofx.so` DT_NEEDED pulls in fmod/fmodstudio/crashlytics
as dependencies, so dlopening the game loads them all.

## The fix (port of RegisterExportedNatives, native form)

- `src/natives_table.inc`: verbatim copy of the bridge's table
  (SHA `7c57a905d871973a355ffd39188db7de6cbce9df494997c53b4b4a10d21249d3`,
  identical to the bridge source).
- `src/loader_p116.cpp`: new `register_exported_natives(env)` —
  iterates the 79 entries, `dlsym` in `{libgofx.so, libfmod.so,
  libfmodstudio.so}` (bridge order; `libfmodstudio.so` now dlopened
  explicitly — it was already loaded as a game dependency), registers
  the direct function pointer (the implementations ARE real 32-bit
  functions; no thunk needed), keeps the loader's `SetDataPaths` /
  `KeyboardInput` wrappers for those two names, logs
  `registered %d native methods` (bridge format). The
  `nativeNotifyVSyncHappened` / `nativeOnResume` bridge wrappers
  (60 Hz pacing / full display) are bridge-specific and NOT ported:
  pacing is handled by `InstallMapPacing`; the direct game pointers
  are registered instead.
- `JNI_OnLoad` now calls it AFTER the fmod + game `JNI_OnLoad`s (same
  order as the bridge) and logs `projeto 116 loader v3: ready
  (%d natives)`. The old wrapped-only block (and its false comment)
  is removed. Banner v2→v3.
- The v2 loader is preserved at `work/v3/libgofm-v2.so`.

**This fixes the whole class, not just one symbol:** every one of the
79 natives the dex can call (`NativeHandler`, `FacebookWrapper`,
`IAPStoreWrapper`, `GoogleGamesWrapper`, `FyberWrapper`,
`PlatformIdentification`, `JniHelper`, `AEMediaDataSource`,
`AEVideoPlayer`, `org/fmod/MediaCodec`, …) is now registered. The
next failure after `isCrashreportingEnabled` cannot be another
missing native from this table.

## Sim (extended — section [4], 289 PASS, 0 FAIL, 0 UNRESOLVED)

`python3 work/sim_p116.py` (same pristine game lib): sections [1]–[3]
unchanged (128/128 symbols, 32/32 hook sites, 27/27 helper sites,
18/18 offsets). New section [4]: the loader's table has 79 entries,
is byte-identical to the bridge's table, all 79 symbols resolve
(77 game + 2 fmod), the 2 wrapped methods are present, and the built
loader contains `registered %d native methods` + `projeto 116 loader
v3`. Total **289 PASS, 0 FAIL, 0 UNRESOLVED** (was 205).
**Counterfactual validated:** corrupting one symbol
(`isCrashreportingEnabled` → `...EnableX`) makes the sim FAIL exactly
there (2 FAIL: table differs + symbol not exported; 78/79 resolved).
The check is not vacuous.

## Build + packaging (reproducible)

- Loader rebuilt with the v2 command (NDK r27c `clang++`,
  `--target=armv7a-linux-androideabi23 -mthumb -march=armv7-a
  -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared
  -static-libstdc++ -llog -ldl -pthread`):
  `out/libgofm.so` 716,728 B, SHA
  `1a1e12f555d69509043b2ffab5d1556feb38d37b62783cfadca6b3505a6e616e`.
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  still no `libc++_shared.so`.
- Packaging: `work/v3/package_v3.py` (new, saved) — fresh copy of
  `work/v2/stage/` with the v3 loader in place; zip in v2 APK entry
  order, `libgofx.so` STORED, everything else DEFLATED, old META-INF
  signatures excluded. Then `zipalign -p -f 4` + `apksigner` with
  `work/p116.keystore` (alias `p116`, `--ks-pass file:...`, `--key-pass`
  omitted per the v2 note). APK 83,480,649 B.

## Verification (all pass)

- **Sim:** **289 PASS, 0 FAIL, 0 UNRESOLVED** (see above).
- `apksigner verify`: **Verifies** (v1+v2+v3 schemes true, v3.1/v4
  false — same as v1/v2).
- `zipalign -c -v 4`: **Verification successful**.
- **No arm64**: only `lib/armeabi-v7a/` (7 libs).
- Loader `.so` in the APK == `out/libgofm.so` (SHA `1a1e12f5…`), and
  its `NEEDED` re-checked after extraction from the signed APK (same
  4 system libs). Loader strings in the APK:
  `projeto 116 loader v3: JNI_OnLoad`,
  `projeto 116 loader v3: ready (%d natives)`,
  `registered %d native methods`.
- `classes.dex` = unpatched 116 (`d96dccbd…`), `assets/game.jet` =
  116's (`c5fa6da7…`) — unchanged from v1/v2.
- **Signing:** same keystore as v1/v2, certificate SHA-256
  `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
  — identical, so **v3 installs over v2 and keeps the save**.

## Phone test (what to check)

1. Game launches (no more `UnsatisfiedLinkError`); `wave1.log` shows
   `projeto 116 loader v3: ready (79 natives)` + `registered 79 native
   methods`, no `nao encontrado` / `falhou` lines; reaches the menu.
2. Then the v1/v2 list: shop (28 offers, bridge prices), kill bounty,
   weapon upgrades in credits, contracts (max 3), events (4 seasons),
   boss ladder / informants / boss death / blueprint drops as the
   bridge, `flash patch:` lines, lore entries (text only until `.jpg`s).
3. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.

---

# projeto 116 — v4 build record (crash fix, 2026-12-10 ~04:56 -03)

**APK:** `apk/GOF3_projeto116_v4.apk`
**SHA-256:** `81324600af98ee63e508e2072623384aa799e6ab682ad353bcb3a6d9a58cb2b5`
**Size:** 80,375,881 bytes. **Delivery:** attached directly in the chat, NOT via Google Drive.
**Change vs v3:** ONLY the dex swap (116 intact dex → bridge offline dex,
no Adjust SDK) + version banner v3→v4. Same loader code (25 installs,
79 natives), same game lib, same `game.jet`.

## The crash (phone, Joelmir, 2026-12-10 01:37:06, SM-G780G)

Tombstone `~/workspace/user/files/1_16_pxue.log` (pid 9990, tid 10366,
Thread-19, process uptime 15 s):
`signal 6 (SIGABRT)`, abort message `'PRODUCTION: Adjust is running in
Production mode. Use this setting only for the build that you want to
publish. Set the environment to `sandbox` if you want to test your app!'`
Backtrace: `abort` ← `__assert2` ← libgofx.so (`0x2380105`/`0x2381069`/
`0x2381093`, libc++abi terminate machinery) ← `std::terminate()+62` ←
`DataController::init()+882` ← `GameLogic::GameLogic` ←
`GameDirector::init` ← `StartState::initGame` ← `StartState::onEnter` ←
`Application::update` ← `ManticoreApplication::update` ←
`Application::step` ← `AndroidApplicationImpl::run` ← `ae_main`.

## Cause — proven, and a correction to the first hypothesis

**The first hypothesis (Adjust SDK aborts the game) is WRONG, and the
evidence proves it.** The abort message is the Adjust production text,
but the Adjust SDK does not abort anything:

- `DataController::init()` (libgofx.so `0x1067884`) calls
  `StaticGameDataInitializer::init(bool)` (`0x1066908`) with the config
  key `"useRemoteStaticData"`; if it returns 0, the code logs
  `'Failed to load static game data'` (31 chars, `.rodata` `0x266dc2c`,
  line 375) and hits `AE_ASSERT(false)` at DataController.cpp:376
  (`AssertLogLine` ctor/dtor with file `DataController.cpp`, line
  `0x178` = 376, expression `'false'`), then calls `std::terminate()`
  directly (PLT `0xdd9e04` = `_ZSt9terminatev`, resolved via GOT
  `0x29ee350`). The tombstone frame `DataController::init()+882`
  (`0x1067bf6`/`0x1067bf7`) is exactly that `blx terminate`.
  So the crash is the **static-game-data init failing**, not an Adjust
  abort.
- The Adjust SDK in the 116 dex (`AdjustWrapper.initialize` →
  `isMasterBuild()` = true → environment `"production"` → `AdjustConfig`
  → `checkEnvironment` → `ILogger.Assert("PRODUCTION: Adjust…")`) only
  **logs** the message: `com.adjust.sdk.Logger.Assert` is
  `Log.println(Log.ASSERT, "Adjust", msg)` + `Log.e` — no abort, no
  throw, no `android_set_abort_message`. No `.so` in the APK imports
  `android_set_abort_message` (only our own loader lists it as UND,
  unused) and the string `"PRODUCTION: Adjust"` is not in libgofx.so
  (ASCII nor UTF-16); it is only in the 116 dex (offset 6871042).
  How the Adjust text became the tombstone abort message is **not
  determined** from the source/dex/.so (the terminate handler calls
  `__assert2` — tombstone frame #01 — but `__assert2`'s formatted
  message would be the assert expression, not the Adjust text; the
  mechanism is undetermined and does not change the fix).
- **The bridge 116 ships the SAME intact dex as v3** (116 APK
  `classes.dex` MD5 `d4b03c2b…` == v3 stage dex, 8,753,028 B, 120
  `com.adjust.sdk` types, full Adjust SDK in production mode) and it
  works. So Adjust in production mode cannot be the crash cause.
- `useRemoteStaticData` is `true` in `assets/default/abyss.json`
  (identical file in the 116 APK and v3, 49,200 B), so `init` takes
  the **remote** path: `RootFileSystem::findFiles` for the downloaded
  static data (`/userdata/remote_data.pdb`, `.rodata` `0x2666e38`); if
  none is found, a fallback loop tries `/data.pdb` (`0x2666e18`) and
  `/data/data.pdb` (`0x2666e28`) via `initilizeFromFile`; if both fail
  → return false → the assert above. The bundled static data
  (`data.pdb`, 23,157,726 B) **is** in `game.jet` (146 entries, in the
  APK), reached via the mounts (`resource.selectMount = 3`:
  `playstore://main.obb`, `playstore://patch.obb`,
  `apk+tin://game.jet`). The bridge source has **no hook** for
  `StaticGameDataInitializer` / the download / `useRemoteStaticData`
  (grep over `bridge-source-116/src`), and the offline dex does **not**
  change the data paths (`nativeSetDataPaths` call site is the same
  structure in both dexes; `loadNativeLibraries` is byte-identical:
  `fmodL`/`fmod`/`gofm`). So the bridge avoids the assert only because
  the data was already on the phone (OBB + app data intact from months
  of running it), not by code.
- **Most likely trigger (not yet phone-verified): the OBB and/or the
  app data were wiped when v1 required uninstalling the bridge 116**
  (new keystore; uninstall wipes `/data/data/…` and
  `Android/obb/com.dsfishlabs.gofmanticore/`). v1/v2 crashed earlier
  (dlopen / natives) and never reached this point, so v3 is the first
  version to hit the missing-data assert. The OBBs exist in the
  workspace (`gof3-music/obb/main.2305141…obb` 1,236,607,995 B +
  `patch.2305141…obb` 736,884,123 B, TIN format, 41,286 + 1,775
  entries). **The phone could not be checked: `adb devices` on the PC
  (DESKTOP-1GDIA7F, reachable via Tailscale) shows no devices
  attached, so whether the OBB is present on the phone is UNKNOWN.**
  If v4 still crashes at the same assert with the OBB restored, the
  next step is a mount/`init` hook, not another dex change.

## The fix (option (a) — the bridge offline dex)

Replace `classes.dex` + `classes2.dex` with the bridge offline dex
from `bridge-source-116/extras/base_clean_delta.zip` (the dex of
Kirito's offline build):
- `classes.dex` 8,753,028 B → 2,315,344 B (SHA
  `0f09029e726c353011ae01c08c83aa854e039fe77c8d2a1a2cb07e2121445cec`);
  `classes2.dex` 1,401,360 B → 69,164 B (SHA
  `8027aaf42b7ddec6d78c4e9c0f36cbc145ff71bd7992cf5d126d41cf75056237`).
- **No `com.adjust.sdk` at all** (0 types in the v4 dex, verified with
  `dexdump`): the Adjust SDK is gone, so there is no production-mode
  init, no Adjust network call, and no Adjust abort message.
  `AdjustWrapper.initialize/onPause/onResume` are empty `return-void`
  stubs; `isDebugBuild`/`isMasterBuild` remain declared natives.
- Compatibility verified before building: all 14 classes owning our
  79 natives exist in the offline dex (incl. `NativeHandler`,
  `MainActivity`, `FacebookWrapper`, `FyberWrapper`,
  `GoogleGamesWrapper`, `IAPStoreWrapper`, `JniHelper`,
  `LocalizationHelper`, `PermissionWrapper`,
  `PlatformIdentification`, `SocialWrapper`, `AdjustWrapper`,
  `AEMediaDataSource`, `AEVideoPlayer`); `isCrashreportingEnabled`
  (v2 fix), `nativeMain`, `nativeSetDataPaths` all present.
- **What this fix does NOT do:** it does not change the data paths,
  the mounts, or `StaticGameDataInitializer::init`. If the OBB/data
  is missing on the phone, v4 can still hit the same
  `DataController::init` assert. See the phone-test note below — the
  OBB must be restored first.

## Sim (289 PASS, 0 FAIL, 0 UNRESOLVED)

`python3 work/sim_p116.py` (sim updated: banner check `v3`→`v4`):
sections [1]–[3] unchanged (128/128 symbols, 32/32 hook sites, 27/27
helper sites, 18/18 offsets); section [4]: 79/79 natives resolved
(77 game + 2 fmod), table byte-identical to the bridge's, loader
contains `projeto 116 loader v4` + `registered %d native methods`.
Total **289 PASS, 0 FAIL, 0 UNRESOLVED**.

## Build + packaging (reproducible)

- Loader rebuilt with the v2/v3 command (NDK r27c `clang++`,
  `--target=armv7a-linux-androideabi23 -mthumb -march=armv7-a
  -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared
  -static-libstdc++ -llog -ldl -pthread`):
  `out/libgofm.so` 716,728 B, SHA
  `86e873c5f1dc5dc3bb292b1e40061cd732bb3a1ed21653d6fdac714e18596b65`.
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  still no `libc++_shared.so`. Only the banner changed (v3→v4 in
  `src/loader_p116.cpp`: header, `v4 installs` line, log lines
  `projeto 116 loader v4: JNI_OnLoad` / `projeto 116 loader v4: ready`).
  The v3 loader is preserved at `work/v4/libgofm-v3.so`
  (SHA `1a1e12f555d69509043b2ffab5d1556feb38d37b62783cfadca6b3505a6e616e`).
- Packaging: `work/v4/package_v4.py` (new, saved) — fresh copy of
  `work/v3/stage/` with the v4 loader in place AND `classes.dex` /
  `classes2.dex` replaced by the offline dex; zip in v3 APK entry
  order, `libgofx.so` STORED, everything else DEFLATED, old META-INF
  signatures excluded. Then `zipalign -p -f 4` + `apksigner` with
  `work/p116.keystore` (alias `p116`, `--ks-pass file:...`,
  `--key-pass` omitted per the v2 note). APK 80,375,881 B (smaller
  than v3 because the offline dex is ~6.5 MB smaller).

## Verification (all pass)

- **Sim:** **289 PASS, 0 FAIL, 0 UNRESOLVED** (see above).
- `apksigner verify`: **Verifies** (v1+v2+v3 schemes true, v3.1/v4
  false — same as v1/v2/v3).
- `zipalign -c -v 4`: **Verification successful**.
- **No arm64**: only `lib/armeabi-v7a/` (7 libs), 0 `arm64` entries,
  631 files.
- Loader `.so` in the APK == `out/libgofm.so` (SHA `86e873c5…`), and
  its `NEEDED` re-checked after extraction from the signed APK (same
  4 system libs). Loader strings in the APK:
  `projeto 116 loader v4: JNI_OnLoad`,
  `projeto 116 loader v4: ready (%d natives)`,
  `registered %d native methods`.
- `classes.dex` / `classes2.dex` in the APK == the offline dex
  (`0f09029e…` / `8027aaf4…`); `dexdump` on the APK dex: **0
  `com/adjust/sdk` types**. `assets/game.jet` = 116's
  (`c5fa6da72399167171f89bfbe05d08062106b6ada9557b87b21d57db42ebdf56`) —
  unchanged from v1/v2/v3.
- **Signing:** same keystore as v1/v2/v3, certificate SHA-256
  `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
  — identical, so **v4 installs over v3 and keeps the save**.

## Phone test (what to check — READ FIRST: the OBB)

1. **Before installing v4, restore the OBB on the phone if it was
   wiped by the v1 uninstall:** copy
   `gof3-music/obb/main.2305141.com.dsfishlabs.gofmanticore.obb` and
   `patch.2305141.com.dsfishlabs.gofmanticore.obb` to
   `/sdcard/Android/obb/com.dsfishlabs.gofmanticore/` and confirm
   with `adb shell ls` that both files are there. Without the OBB,
   v4 is expected to crash at the same `DataController::init` assert
   as v3 (the dex swap does not fix missing data). If the OBB is
   already present, skip this step.
2. Install v4 over v3 (same key, no uninstall, save kept). Game
   launches; `wave1.log` shows `projeto 116 loader v4: ready
   (79 natives)` + `registered 79 native methods`, no
   `nao encontrado` / `falhou` lines; reaches the menu. There must
   be **no Adjust log lines at all** (the SDK is gone).
3. Then the v1/v2/v3 list: shop (28 offers, bridge prices), kill
   bounty, weapon upgrades in credits, contracts (max 3), events
   (4 seasons), boss ladder / informants / boss death / blueprint
   drops as the bridge, `flash patch:` lines, lore entries (text
   only until `.jpg`s).
4. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.
5. **If v4 still crashes at `DataController::init` with the OBB
   present**, capture the tombstone + `wave1.log` — the next step is
   a mount/`StaticGameDataInitializer::init` hook, not another dex
   change.

---

# projeto 116 — v5 build record (crash fix, 2026-12-10 ~05:08 -03)

**APK:** `apk/GOF3_projeto116_v5.apk`
**SHA-256:** `79a70c39dd14ba80623b29a8691f90cca6b56df14a09c4be3ca3bcb5e226f301`
**Size:** 80,375,881 bytes. **Delivery:** attached directly in the chat, NOT via Google Drive.
**Change vs v4:** ONLY the AndroidManifest.xml swap (116 manifest → bridge
offline manifest) + version banner v4→v5. Same loader code (25 installs,
79 natives), same offline dex, same game lib, same `game.jet`, same
resources. (Total size happens to equal v4's byte-for-byte — coincidence of
zip/deflate + alignment; the APK hashes differ and the manifest/loader
hashes below prove the content changed.)

## The crash (phone, Joelmir, 2026-12-10 ~02:07, SM-G780G)

Log `~/workspace/user/files/abc_18_01zp.log`:
`java.lang.RuntimeException: Unable to get provider
com.google.firebase.provider.FirebaseInitProvider:
java.lang.ClassNotFoundException: Didn't find class
"com.google.firebase.provider.FirebaseInitProvider" on path:
DexPathList[[zip file ".../base.apk"]...]` — at
`ActivityThread.installProvider` → `installContentProviders` →
`handleBindApplication`. The app crashes BEFORE the game starts: Android
instantiates every `<provider>` declared in the manifest at bind time, and
the FirebaseInitProvider class does not exist in the dex.

## Cause — proven, not assumed

v4 swapped ONLY the dex (116 intact → bridge offline dex) but KEPT the 116
AndroidManifest.xml. The offline dex has 1,754 classes; the 116 dex has
10,414. Cross-check of every manifest component against both dexes
(`work/v5/axml.py` + `dexdump`, full tables in `work/v5/`):

- Offline manifest (bridge `base_clean_delta.zip`): 7 components
  (ManticoreApplication, DownloaderService, SplashScreenActivity,
  QualitySettingsActivity, MainActivity, NotificationReceiver,
  support FileProvider) — **all 7 exist in the offline dex**.
- v4 (116) manifest: the same 7 PLUS 35 SDK components — Facebook (4),
  Firebase (5: ManticoreFirebaseMessagingService,
  ManticoreFirebaseInstanceIDService, FirebaseMessagingService,
  FirebaseInstanceIdReceiver/Service, **FirebaseInitProvider**),
  AdjustReferrerReceiver, GMS (9), Fyber (5), Chartboost (1), Tapjoy (5),
  Unity Ads (2), AppLovin (2) — **all 35 are MISSING from the offline dex
  and PRESENT in the 116 dex**. FirebaseInitProvider is just the first
  provider Android tries to instantiate; the other 34 would have failed
  next (providers at startup, the rest on first use).

The full attribute diff confirms the offline manifest is the 116 manifest
minus SDK entries only: package, versionCode 2305141, versionName 2.1.3,
uses-sdk (min 23, target 27), permissions, application icon/label/theme/
banner and the 7 game components are byte-identical in attributes. The 5
resource ids the offline manifest references (label `0x7f0b002f`, icon
`0x7f070059`, banner `0x7f07005d`, theme `0x7f0c00c2`, FILE_PROVIDER_PATHS
`0x7f0e0000`) all resolve in the v4 (116) `resources.arsc` (verified with
`aapt2 dump resources`). The delta's `resources.arsc` differs from 116's
by only 8 bytes (705,464 vs 705,472) — stripped SDK strings; keeping the
116 resources (a superset) is safe, so only the manifest was swapped.

That the bridge ships dex + manifest as a pair is also the bridge's own
design: `base_clean_delta.zip` contains BOTH the offline dex AND the
offline manifest (plus resources.arsc, res/, assets) as the delta applied
to the base APK. v4 applied only half the delta.

## The fix — use the bridge's offline manifest

`work/v5/package_v5.py` (new, saved): fresh copy of `work/v4/stage/`
(offline dex, 116 resources, game data) with `lib/armeabi-v7a/libgofm.so`
replaced by the rebuilt v5 loader and `AndroidManifest.xml` replaced by
the offline manifest from `base_clean_delta.zip` (6,432 bytes, SHA
`c5aaa747ff9426df…`). No other file changed. The alternative (deleting the
35 SDK declarations from the 116 manifest by hand) would produce the same
result minus the SDK meta-data/permissions; using the bridge's own file is
exact and needs no hand-editing of binary XML.

## Sim (289 PASS, 0 FAIL, 0 UNRESOLVED)

`python3 work/sim_p116.py` (banner check `v4`→`v5`): sections [1]–[3]
unchanged (128/128 symbols, 32/32 hook sites, 27/27 helper sites, 18/18
offsets); section [4]: 79/79 natives resolved (77 game + 2 fmod), table
byte-identical to the bridge's, loader contains
`projeto 116 loader v5` + `registered %d native methods`.
Total **289 PASS, 0 FAIL, 0 UNRESOLVED**.

## Build + packaging (reproducible)

- Loader rebuilt with the v2/v3/v4 command (NDK r27c `clang++`,
  `--target=armv7a-linux-androideabi23 -mthumb -march=armv7-a
  -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared
  -static-libstdc++ -llog -ldl -pthread`):
  `out/libgofm.so` 716,728 B, SHA
  `42cb262b78e57b7ba1243debaa61174db811619a3a89d7d50780c110a395ccef`.
  Rebuild reproduced byte-identically (second build, same SHA).
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  still no `libc++_shared.so`. Only the banner changed (v4→v5 in
  `src/loader_p116.cpp`: header, `v5 installs` line, log lines
  `projeto 116 loader v5: JNI_OnLoad` / `projeto 116 loader v5: ready`).
  The v4 loader is preserved at `work/v5/libgofm-v4.so`
  (SHA `86e873c5f1dc5dc3bb292b1e40061cd732bb3a1ed21653d6fdac714e18596b65`).
- Packaging: `work/v5/package_v5.py` (new, saved) — fresh copy of
  `work/v4/stage/` with the v5 loader in place AND `AndroidManifest.xml`
  replaced by the offline manifest; zip in v4 APK entry order,
  `libgofx.so` STORED, everything else DEFLATED, old META-INF
  signatures excluded. Then `zipalign -p -f 4` + `apksigner` with
  `work/p116.keystore` (alias `p116`, `--ks-pass file:...`,
  `--key-pass` omitted per the v2 note). APK 80,375,881 B.

## Verification (all pass)

- **Sim:** **289 PASS, 0 FAIL, 0 UNRESOLVED** (see above).
- `apksigner verify`: **Verifies** (v1+v2+v3 schemes true, v3.1/v4
  false — same as v1/v2/v3/v4).
- `zipalign -c -v 4`: **Verification successful**.
- **No arm64**: only `lib/armeabi-v7a/` (7 libs), 0 `arm64` entries,
  631 files.
- Loader `.so` in the APK == `out/libgofm.so` (SHA `42cb262b…`), and
  its `NEEDED` re-checked after extraction from the signed APK (same
  4 system libs). Loader strings in the APK:
  `projeto 116 loader v5: JNI_OnLoad`,
  `projeto 116 loader v5: ready (%d natives)`,
  `registered %d native methods`.
- `AndroidManifest.xml` in the APK == the offline manifest (6,432 B,
  SHA `c5aaa747…`); `classes.dex` / `classes2.dex` in the APK == the
  offline dex (`0f09029e…` / `8027aaf4…`); `assets/game.jet` = 116's
  (`c5fa6da72399167171f89bfbe05d08062106b6ada9557b87b21d57db42ebdf56`) —
  unchanged from v1–v4.
- **Manifest/dex consistency on the FINAL v5 APK** (re-checked after
  signing with `work/v5/axml.py` + the offline class list): all 6
  declared components (5 game + FileProvider) exist in the dex, **0
  missing**; the manifest bytes contain **no** `firebase`, `adjust`,
  `facebook`, `fyber`, `chartboost`, `tapjoy`, `unity3d`, `applovin` or
  `google.android.gms` strings at all.
- **Signing:** same keystore as v1/v2/v3/v4, certificate SHA-256
  `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
  — identical, so **v5 installs over v4 and keeps the save**.

## Phone test (what to check — the OBB warning from v4 still applies)

1. **Before installing v5, restore the OBB on the phone if it was
   wiped by the v1 uninstall:** copy
   `gof3-music/obb/main.2305141.com.dsfishlabs.gofmanticore.obb` and
   `patch.2305141.com.dsfishlabs.gofmanticore.obb` to
   `/sdcard/Android/obb/com.dsfishlabs.gofmanticore/` and confirm
   with `adb shell ls` that both files are there. Without the OBB,
   v5 is expected to crash at the same `DataController::init` assert
   as v3 (the manifest fix does not fix missing data). If the OBB is
   already present, skip this step.
2. Install v5 over v4 (same key, no uninstall, save kept). The app
   must now get PAST the bind stage that killed v4: no
   `FirebaseInitProvider` / `ClassNotFoundException` crash.
   `wave1.log` shows `projeto 116 loader v5: ready (79 natives)` +
   `registered 79 native methods`, no `nao encontrado` / `falhou`
   lines; reaches the menu. There must be **no Adjust or Firebase
   log lines at all** (both SDKs are gone from dex + manifest).
3. Then the v1–v4 list: shop (28 offers, bridge prices), kill bounty,
   weapon upgrades in credits, contracts (max 3), events (4 seasons),
   boss ladder / informants / boss death / blueprint drops as the
   bridge, `flash patch:` lines, lore entries (text only until `.jpg`s).
4. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.
5. **If v5 still crashes at `DataController::init` with the OBB
   present**, capture the tombstone + `wave1.log` — the next step is
   a mount/`StaticGameDataInitializer::init` hook, not another dex or
   manifest change.

---

# v6 — `assets/game.jet` was DEFLATED; the APK TIN reader needs it STORED

## CORRECTION — the OBB diagnosis was wrong

The v4/v5 note said the v1 uninstall might have wiped the OBB and
that v5 would crash at `DataController::init` without it. **Wrong.**
Joelmir confirmed 2026-12-10 02:17 that the OBB is INTACT on the
phone (`main.2305141` + `patch.2305141` present). The v5 crash
(tombstone 2026-12-10 02:16:45, SM-G780G, SIGABRT,
`DataController.cpp:336: "No such file: /data.pdb"`) happened WITH
the OBB present. Never again assume a missing OBB — the file exists;
the game failed to find `/data.pdb` for a different reason, proven
below. The v5 phone-test step 1 above ("restore the OBB") is
retracted: no OBB restore is needed for v6.

## Diagnosis (proven by disassembly of `libgofx.so`, the 32-bit game lib)

The crash site, step by step (all addresses in
`work/v5/stage/lib/armeabi-v7a/libgofx.so`):

1. `DataController::init` (`0x1067885`) calls
   `StaticGameDataInitializer::init(bool)` with `useRemote` read from
   the `useRemoteStaticData` config key (`true` in
   `assets/default/abyss.json`). With no downloaded remote data,
   `init` falls back to `"/data.pdb"` (`.rodata` `0x2666e18`) and
   calls `initilizeFromFile("/data.pdb")` (`0x1066c95`).
2. `initilizeFromFile` calls `RootFileSystem::getStream("/data.pdb")`;
   it returns NULL (`0x1066cc8`: `cbz r0 → 0x1066d44`), and the code
   aborts with `AssertLogLineC1` line `0x150`=336 and the stream
   `"No such file: "` + path — byte-identical to the tombstone
   message. The second fallback (`"/data/data.pdb"`) is never tried
   because the assert is fatal inside the first call.
3. `/data.pdb` (23,157,726 B) lives inside `assets/game.jet`
   (verified byte-identical to Kirito's golden output). It reaches
   the root filesystem only through mount 3 (`selectMount=3` in
   `abyss.json`): `playstore://main.obb`, `playstore://patch.obb`,
   `apk+tin://game.jet`. Mounts run BEFORE `DataController::init`
   (proven call chain: `ManticoreApplication::initialize` →
   `Application::initialize` → `executeConfig_()` →
   `executeConfigMountUnmount` → `executeConfig_mount_` → …
   → `StartState::onEnter` → `StartState::initGame` →
   `GameDirector::init` → `DataController::init`).
4. The `apk+tin://game.jet` mount resolves to
   `ae::resource::android::makeAPKTinFileFromUri` (`0x15d971c`:
   `strncmp(uri, "apk+tin://", 10)`, then `makeAPKTinFile(uri+10)`)
   → `ae::resource::android::makeAPKTinFile` (`0x15d9480`), which
   opens **the APK file itself as a ZIP** via
   `mz_zip_reader_init_file(archive, ae::gAndroidSourcePath.c_str(), 0)`
   (`0x15d9528`), locates `"assets/game.jet"` (prepending `"assets/"`
   if needed), and hands the entry's raw byte range to `makeTinFile`
   as a TIN archive.
5. **The decisive check in `makeAPKTinFile`** (`0x15d95ae`–`0x15d95da`):
   it compares the ZIP entry's `m_comp_size` and `m_uncomp_size`
   and asserts `fileStat.m_uncomp_size == fileStat.m_comp_size`
   (`AndroidAPKTinFile.cpp:97`) — i.e. **the entry must be STORED
   (uncompressed)**, because the TIN reader reads the raw range
   directly; there is no inflate path.
6. **The 116 APK stores it; our v5 APK deflated it.**
   `python3 zipfile`: 116 APK `assets/game.jet` =
   `compress_type=0` (STORED, 46,770,643 B); v5 APK =
   `compress_type=8` (DEFLATED, 28,321,725 B compressed). In fact the
   116 APK has 397 STORED / 249 DEFLATED entries, while v5 had 1
   STORED (`libgofx.so`) / 630 DEFLATED — `work/v5/package_v5.py`
   deflated everything except `libgofx.so`. With a deflated entry,
   the TIN parse runs over zlib bytes, yields no `/data.pdb`, and
   `DataController::init` aborts exactly as the tombstone shows.

Ruled out (checked, not assumed): the Java data paths are
instruction-identical in the 116 dex and the offline dex
(`AE3Activity.setDirectoriesToNativeSide`); `nativeSetSourceDirPath`
(the only writer of `ae::gAndroidSourcePath`) is in the 79-entry
natives table (byte-identical to the bridge's), its symbol exists in
`libgofx.so` (`0x15db65c`), it is called from `AE3Activity.onCreate`
in both dexes, and it is outside the `try` that swallows
`setDirectoriesToNativeSide` failures — so `gAndroidSourcePath` is
set in v5 and the APK path is correct; the loader calls the game's
`JNI_OnLoad` (which caches the app ClassLoader) in the same order
as the bridge. The game lib is byte-identical to the bridge's
32-bit lib. The single difference that explains the crash is the
ZIP compression method of `assets/game.jet`. **No hook is needed:**
the v5 BUILD.md hint ("next step is a mount /
`StaticGameDataInitializer::init` hook") is superseded — the fix is
packaging, not code.

## The fix (packaging only — no game/loader logic change)

- `work/v6/package_v6.py` (new, saved): stage = fresh copy of
  `work/v5/stage/` (offline dex + offline manifest already in
  place) with the v6 loader; zip in v5 APK entry order; **the
  compression method of every entry is taken from the ORIGINAL 116
  APK** (397 STORED / 249 DEFLATED there) — entries not present in
  the 116 APK keep the v5 treatment (`libgofx.so` STORED, the rest
  DEFLATED). The script asserts `assets/game.jet` is STORED in the
  116 map and again in the produced APK.
- Loader: only the banner changed (v5→v6 in `src/loader_p116.cpp`:
  header, `v6 installs` line, log lines
  `projeto 116 loader v6: JNI_OnLoad` /
  `projeto 116 loader v6: ready`); sim banner check updated the
  same way in `work/sim_p116.py`. The v5 loader is preserved at
  `work/v6/libgofm-v5.so` (SHA `42cb262b…`).

## Build + packaging (reproducible)

- Loader rebuilt with the v2/v3/v4/v5 command (NDK r27c `clang++`,
  `--target=armv7a-linux-androideabi23 -mthumb -march=armv7-a
  -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared
  -static-libstdc++ -llog -ldl -pthread`):
  `out/libgofm.so` 716,728 B, SHA
  `1e937a20d8dc167a09ba4498a62f1f52bc0cb6d23203a0308c512e10835eb9c8`.
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  still no `libc++_shared.so`.
- Packaging: `work/v6/package_v6.py` → unsigned APK 99,300,067 B
  (382 STORED, 246 DEFLATED, 621 methods taken from the 116 APK).
  Then `zipalign -p -f 4` + `apksigner` with `work/p116.keystore`
  (alias `p116`, `--ks-pass file:...`, `--key-pass` omitted per the
  v2 note). Note: `apksigner` needs `java` on PATH — on this VM it
  is at `~/workspace/gofa-investigation/launcher-build/jdk-17.0.21.1+2/bin/java`
  (first sign attempt failed with `java: not found` until PATH was
  set). Final APK 99,360,841 B.

## Verification (all pass)

- **Sim:** **289 PASS, 0 FAIL, 0 UNRESOLVED** (128/128 symbols,
  32/32 hook sites, 27/27 helper sites, 18/18 offsets, 79/79
  natives; loader contains `projeto 116 loader v6` +
  `registered %d native methods`).
- `apksigner verify`: **Verifies** (v1+v2+v3 schemes true, v3.1/v4
  false — same as v1–v5).
- `zipalign -c -v 4`: **Verification successful**.
- **No arm64**: only `lib/armeabi-v7a/` (7 libs), 0 `arm64` entries,
  631 files.
- Loader `.so` in the APK == `out/libgofm.so` (SHA `1e937a20…`), and
  its `NEEDED` re-checked after extraction from the signed APK (same
  4 system libs). Loader strings in the APK:
  `projeto 116 loader v6: JNI_OnLoad`,
  `projeto 116 loader v6: ready (%d natives)`,
  `registered %d native methods`.
- **`assets/game.jet` in the final APK: STORED (method 0),
  46,770,643 B, SHA `c5fa6da72399167171f89bfbe05d08062106b6ada9557b87b21d57db42ebdf56`
  — identical to the 116 APK's.** This is the fix, verified on the
  artefact, not just on the script.
- `AndroidManifest.xml` in the APK == the offline manifest (6,432 B,
  SHA `c5aaa747…`); `classes.dex` / `classes2.dex` in the APK == the
  offline dex (`0f09029e…` / `8027aaf4…`) — unchanged from v5.
- **Signing:** same keystore as v1–v5, certificate SHA-256
  `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
  — identical, so **v6 installs over v5 and keeps the save**.

## Deliverable

- `apk/GOF3_projeto116_v6.apk` — 99,360,841 B, SHA-256
  `64c1f397305313eaa4fea5e611a2d6cd72dae311720927d84b95e566c52352a2`.
  Attached directly in the chat (never Google Drive).

## Phone test (what to check)

1. **No OBB restore needed.** The OBB is intact on the phone; do
   NOT copy it again. If in doubt, confirm with `adb shell ls`
   that both files are in
   `/sdcard/Android/obb/com.dsfishlabs.gofmanticore/`.
2. Install v6 over v5 (same key, no uninstall, save kept). The app
   must now get PAST `DataController::init`: `wave1.log` shows
   `projeto 116 loader v6: ready (79 natives)` +
   `registered 79 native methods`, no `nao encontrado` / `falhou`
   lines; reaches the menu. The `DataController.cpp:336` abort must
   be gone.
3. Then the v1–v5 list: shop (28 offers, bridge prices), kill bounty,
   weapon upgrades in credits, contracts (max 3), events (4 seasons),
   boss ladder / informants / boss death / blueprint drops as the
   bridge, `flash patch:` lines, lore entries (text only until `.jpg`s).
4. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.
5. **If v6 still crashes at `DataController::init`**, capture the
   tombstone + `wave1.log` — the next step is a mount /
   `StaticGameDataInitializer::init` hook, not another dex, manifest
   or packaging change (packaging is now proven correct: game.jet
   STORED, byte-identical to the 116 APK's).


# v7 — offline dex has no Firebase/GMS/Facebook classes; back to the 116 dex + 116 manifest

## The crash (phone, Joelmir, 2026-12-10 02:53:24, SM-G780G)

Tombstone `~/workspace/user/files/porra_21_wvk8.log`. Progress: v6
passed `DataController::init` (the STORED game.jet fix worked) and
reached the game loop. New crash, different from v1–v5:

- signal 6 (SIGABRT). Abort message: `JNI DETECTED ERROR IN
  APPLICATION: java_class == null in call to GetStaticMethodID`.
- Backtrace: `JniAbort` → `GetStaticMethodID` →
  `JniHelper::callStaticVoidVoidMethod(char const*, char const*)+98`
  (pc `0x015a9ccf`) →
  `InitializeOnlineServices::update(float)+230` (pc `0x010a99f3`) →
  `GameDirector::updateRequest` → `GameDirector::update` →
  `Application::update` → `ManticoreApplication::update` →
  `Application::step` → `AndroidApplicationImpl::run` → `ae_main`.

## Cause — proven by disassembly + dex analysis (not assumed)

The frame pcs in the tombstone are the CALL SITES (Thumb bit set),
not return addresses — proven by frame #06: the only
`GetStaticMethodID` call in `callStaticVoidVoidMethod` is the `blx r4`
at `0x15a9cce` (r4 = `JNIEnv->[0x1c4]`, index 113), and the tombstone
pc `0x15a9ccf` is exactly that instruction + 1. So frame #07's pc
`0x10a99f3` is the `blx 0xdf11b0` at `0x10a99f2` in
`InitializeOnlineServices::update` — **not** the `blx 0xdf11a4` at
`0x10a99ee` (GameCenterWrapper, an empty `bx lr` stub) as first read.

PLT stubs resolved to GOT slots with the v6 `resolve.py` mapping
(verified by hand-decoding the stub at `0xdf11a4`: it loads GOT
`0x29f5f30`, the `.rel.plt` slot of
`GameCenterWrapper::requestAuthentication`):

- `0xdf1198` = `AccountDataStorage::getActiveCredentials()`
- `0xdf11a4` = `GameCenterWrapper::requestAuthentication()` (empty stub)
- `0xdf11b0` = `PushNotificationWrapper::registerForRemoteNotifications()`
- `0xdf11bc` = `GooglePlayGamesWrapper::requestAuthentication()`
- `0xdf11c8` = `FacebookWrapper::initialize()`

`PushNotificationWrapper::registerForRemoteNotifications`
(`0x15adcfd`, 20 bytes) loads two string literals and TAIL-CALLS
(`b.w`) the veneer at `0x16c6ba4` (`bx pc; mov r8,r8; ldr ip,[pc];
add pc,ip,pc`), which jumps to PLT `0xdda128` =
`JniHelper::callStaticVoidVoidMethod`. The tail call is why no
`registerForRemoteNotifications` frame appears in the backtrace —
`update()` looks like the direct caller. The literals resolve to:

- class: `com/dsfishlabs/gofmanticore/ManticoreFirebaseInstanceIDService`
- method: `r` (the string is the linker-merged tail of
  `PermissionWrapper`; the class's public static `()V` method in the
  116 dex is `initializeC` — the exact name does not change the
  crash, see below)

`callStaticVoidVoidMethod` (`0x15a9c6d`) does
`FindClass(className)` then `GetStaticMethodID(clazz, method, "()V")`.
`FindClass` returned NULL, so `GetStaticMethodID` aborted with
`java_class == null`. Why NULL — dex analysis (own Python DEX
parser, cross-checked with `dexdump` from `work/tools/bt34`):

- **Offline dex (the one in the v6 APK, 1,754 classes total):
  `ManticoreFirebaseInstanceIDService` NOT defined,
  `FirebaseInstanceIdService` NOT defined, ZERO `firebase` types.**
- **116 dex (10,414 classes): the class IS defined, superclass
  `FirebaseInstanceIdService` IS defined (superclass `zzb`), 88
  firebase types; methods `<clinit>`, `<init>`, `getToken`,
  `initializeC`, `receivedToken` (static native), virtual
  `onTokenRefresh`.**

The same tail-call pattern (`b.w 0x16c6ba4`) is used by
`GooglePlayGamesWrapper::requestAuthentication` (GMS) and
`FacebookWrapper::initialize` (Facebook), both called from the same
`update()` right after the push call. The offline dex has none of
those SDK classes either (`Games`, `FacebookSdk` absent; only the
game's own wrapper classes are present). So stubbing one call would
only move the crash to the next — the offline dex itself is the
problem.

**Correction to the v4 direction:** the offline dex was a wrong turn.
The v3 `DataController` crash was the DEFLATED `game.jet` (fixed by
v6 STORED packaging), not the Adjust SDK — its `Logger.Assert` only
logs, it never aborts (proven in v4). The bridge APK ships the
INTACT 116 dex + 116 manifest and works, so v7 goes back to them.
No hook, no stub, no dex surgery.

## The fix — 116 dex + 116 manifest, v6 packaging kept

`work/v7/package_v7.py` (new, saved): stage = fresh copy of the v6
stage, with `classes.dex` / `classes2.dex` / `AndroidManifest.xml`
replaced by the 116 versions (byte-identical to the original 116 APK,
asserted by SHA-256 before packaging), and the loader replaced by the
v7 loader. Entry order = v6 APK namelist; compression per entry =
the method that entry had in the original 116 APK (397 STORED / 249
DEFLATED); `libgofx.so` STORED. `assets/game.jet` STORED, as in v6.

Coherence re-verified for the revert (v5 `axml.py` + own DEX parser):
the 116 manifest declares 41 components (7 game + 34 SDK: Facebook,
Firebase incl. `FirebaseInitProvider`, Adjust, GMS, Fyber,
Chartboost, Tapjoy, Unity, AppLovin) and **all 41 are present in the
116 dex**. Package `com.dsfishlabs.gofmanticore`, versionCode
2305141, versionName 2.1.3 — identical to the bridge APK.

## Sim (289 PASS, 0 FAIL, 0 UNRESOLVED)

`work/sim_p116.py` (banner check updated v6→v7 at line 694, same as
every version): **289 PASS, 0 FAIL, 0 UNRESOLVED** (128/128 symbols,
32/32 hook sites, 27/27 helper sites, 18/18 offsets, 79/79 natives;
loader contains `projeto 116 loader v7` +
`registered %d native methods`). First run showed 288/1 FAIL only
because the sim still expected the v6 banner string; after the
one-line update it is 289/0/0.

## Build + packaging (reproducible)

- Loader rebuilt with the v2/v3/v4/v5/v6 command (NDK r27c `clang++`,
  `--target=armv7a-linux-androideabi23 -mthumb -march=armv7-a
  -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared
  -static-libstdc++ -llog -ldl -pthread`):
  `out/libgofm.so` 716,728 B, SHA
  `8db604bc8e53dd4fc97288b93fd385686eb7195fbf3655e1a51302d46d659b19`.
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  still no `libc++_shared.so`. Only the banner changed (v6→v7 in
  `src/loader_p116.cpp`: header, `v7 installs` line, log lines
  `projeto 116 loader v7: JNI_OnLoad` /
  `projeto 116 loader v7: ready`). The v6 loader is preserved at
  `work/v7/libgofm-v6.so`.
- Packaging: `work/v7/package_v7.py` → unsigned APK 102,405,788 B
  (382 STORED, 246 DEFLATED, 621 methods taken from the 116 APK).
  Then `zipalign -p -f 4` + `apksigner` with `work/p116.keystore`
  (alias `p116`, `--ks-pass file:...`, `--key-pass` omitted per the
  v2 note). Note: `apksigner` needs `java` on PATH — on this VM it
  is at `~/workspace/gofa-investigation/launcher-build/jdk-17.0.21.1+2/bin/java`.
  Final APK 102,465,609 B (bigger than v6 because the 116 dex is
  ~6.5 MB larger than the offline dex).

## Verification (all pass)

- **Sim:** **289 PASS, 0 FAIL, 0 UNRESOLVED** (see above).
- `apksigner verify`: **Verifies** (v1+v2+v3 schemes true, v3.1/v4
  false — same as v1–v6).
- `zipalign -c -v 4`: **Verification successful**.
- **No arm64**: only `lib/armeabi-v7a/` (7 libs), 0 `arm64` entries,
  631 files.
- Loader `.so` in the APK == `out/libgofm.so` (SHA `8db604bc…`), and
  its `NEEDED` re-checked after extraction from the signed APK (same
  4 system libs). Loader strings in the APK:
  `projeto 116 loader v7: JNI_OnLoad`,
  `projeto 116 loader v7: ready (%d natives)`,
  `registered %d native methods`. No `v6` banner left.
- **`assets/game.jet` in the final APK: STORED (method 0),
  46,770,643 B, SHA `c5fa6da72399167171f89bfbe05d08062106b6ada9557b87b21d57db42ebdf56`
  — identical to the 116 APK's.** The v6 packaging fix is preserved.
- `classes.dex` / `classes2.dex` / `AndroidManifest.xml` in the APK
  == the 116 APK's, byte for byte (8,753,028 / 1,401,360 / 19,340 B;
  SHA `d96dccbd…` / `56fed49c…` / `9e108743…`).
- **Signing:** same keystore as v1–v6, certificate SHA-256
  `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
  — identical, so **v7 installs over v6 and keeps the save**.

## Deliverable

- `apk/GOF3_projeto116_v7.apk` — 102,465,609 B, SHA-256
  `a97f9f129268524b98e1e2e30a47e98deb2e4395eafbc27e906dbf3123dad796`.
  Attached directly in the chat (never Google Drive).

## Phone test (what to check)

1. **No OBB restore needed.** The OBB is intact on the phone; do
   NOT copy it again.
2. Install v7 over v6 (same key, no uninstall, save kept). The app
   must now get PAST `InitializeOnlineServices::update`: `wave1.log`
   shows `projeto 116 loader v7: ready (79 natives)` +
   `registered 79 native methods`, no `JNI DETECTED ERROR` /
   `java_class == null` lines; reaches the menu. The Firebase /
   push-notification JNI abort must be gone.
3. Then the v1–v6 list: shop (28 offers, bridge prices), kill bounty,
   weapon upgrades in credits, contracts (max 3), events (4 seasons),
   boss ladder / informants / boss death / blueprint drops as the
   bridge, `flash patch:` lines, lore entries (text only until `.jpg`s).
4. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.
5. **If v7 still crashes at `InitializeOnlineServices::update` or
   later in the online-services init**, capture the tombstone +
   `wave1.log` — the next step would be to look at the exact
   `GetStaticMethodID` call site (class/method) in the new tombstone,
   not another dex change (the dex is now byte-identical to the
   bridge APK's, which works).

---

# v8 — the Hash crash: one dereference too many (loader bug, not the game)

## The v7 crash

Tombstone from Joelmir (`hgggg_22_8ubf.log`, 2026-12-10 03:33:47, SM-G780G,
Thread-25, process uptime 19 s):

- `signal 11 (SIGSEGV), code 1 (SEGV_MAPERR), fault addr 0x00000031` —
  null pointer dereference.
- Backtrace has **one frame only**: `#00 pc 01712384 libgofx.so
  (Hash(std::__ndk1::basic_string<char, ...> const&)+0)` — the
  tombstone is truncated, no caller frames.
- Registers: `r0 = 0x00000031`, `r1 = 0xcf61e385`, `r3 = 0x00000031`,
  `pc = 0xcf61e384`, `lr = 0xe56ba971` (stale — see below).
- Abort message is the Adjust "PRODUCTION" line — **a red herring**,
  proven in v4: the Adjust SDK's `Logger.Assert` only logs
  (`Log.println` + `Log.e`), it never aborts, and this crash is a
  segfault, not an assert. Do not blame Adjust again without proof.

v7 got past the v6 JNI/Firebase crash and past `DataController::init`,
and died later, at save load (see below).

## Cause, proven (disassembly + registers + bridge source)

**`Hash` itself** (`libgofx.so` `0x1712384`, Thumb, CRC32 — the game's
string hash):

```
1712384: ldrb r2, [r0]        ; byte 0 of the string object
1712386: ldr  r1, [r0, #0x8]  ; long form: data pointer
1712388: tst.w r2, #0x1       ; bit 0 = long flag
171238e: addeq r1, r0, #0x1   ; short form: inline data at s+1
1712390: ldrb r0, [r1]        ; first byte of the data
```

The faulting instruction is the very first one (`ldrb r2, [r0]`) and
the fault address is `0x31` — so **Hash was entered with r0 = 0x31**,
a bogus string pointer. And `r1 = 0xcf61e385` is exactly the game's
Hash address itself (lib base `0xcdf0c000` + `0x1712385`, Thumb bit).

**0x31 = 49 = capacity 48 | 1** — the first word of a long-form
libc++ `std::string` holding a 36-character string (a boss GUID, e.g.
`4b317a00-a00c-4393-9930-aee81576b238`). The string layout is the one
`ReadStdString` already documents (`src/block_b.cpp`): long form when
byte 0 bit 0 is set — `[s+8]` data pointer, `[s+4]` size, `[s+0]`
capacity|1; short form keeps the chars at `s+1`.

**The caller is the loader, not the game.** The v7 loader's
`BeKilledBosses` (`out/libgofm.so`, disassembled) does, for each
killed boss:

```
38a0a: ldr r1, [sp, #0xc]   ; r1 = &g_be_hash
38a0c: ldr r0, [r0]          ; r0 = *(id) — FIRST WORD of the string object
38a0e: ldr r1, [r1]          ; r1 = g_be_hash = Hash address
38a10: blx r1                ; Hash(r0 = 0x31)
```

That matches the tombstone registers exactly (r0 = 0x31, r1 = Hash).
The `lr` value (`0x175e971`, inside `Wingman::ByteSize`) is stale: it
points at a `blt` instruction, not after any call — the Hash call was
reached with lr left over from an earlier call, so it says nothing
about the caller.

**The porting mistake.** The bridge passes the string pointer
directly — `boss_events.cpp:84` /
`informants.cpp:113,139,192,228,233,244,267`:
`Guest::Call1(g_hash, id)`, where `id` is the value read from the
struct field (comment: `KilledBoss: bossId std::string*`,
`kMissionBossId = 0x1c // std::string*`). The native port added one
dereference too many — `*(std::string**)(id)` — which loads the first
word OF the string object instead of the string pointer. Five sites
had the bug; three were correct and are untouched:

| site (block_b.cpp) | argument | verdict |
|---|---|---|
| 606 `BeKilledBosses` | `id` (already loaded from `k + 0x14`) | WRONG — fixed |
| 784 `InfKilledBosses` | `id` (already loaded from `k + 0x14`) | WRONG — fixed |
| 814 `InfWaitingInformant` | `id` (already loaded from `msg + 0x10`) | WRONG — fixed |
| 897 `InformantsGateBosses` listing | `loc_id` (already loaded from `loc + 0x10`) | WRONG — fixed |
| 913 `InformantsGateBosses` unlocked list | `s` (already loaded from `locs + 4*i`) | WRONG — fixed |
| 862 `InfStartHook` | `mission + kInfMissionBossId` (field ADDRESS) | correct — the one dereference fetches the pointer |
| 902, 936 `InformantsGateBosses` | `m + kInfMissionBossId` (field ADDRESS) | correct — untouched |

**Most likely crasher:** `BeKilledBosses` via `BeSanitizeHook`
(`ProgressionEventService::sanitize`, which the bridge runs "ao
carregar o save"). It is the first Hash call in the startup sequence
(save load, after `DataController::init` and
`InitializeOnlineServices`), and Joelmir's save has killed bosses —
the first one's 36-char GUID gives the first word `0x31` on the very
first iteration. `InfKilledBosses` (same bug) would have crashed the
same way a moment later, in `InformantsGateBosses` after
`createExplore`, so all five sites were fixed, not just one.

**Excluded:** the game's own 134 call sites to the Hash PLT stub
(`0xddb7c0`, found by a binary scan of `.text` for Thumb BL/BLX-imm
and ARM BL targeting it) — the game's code is compiled correctly and
the bridge version runs the same game code with the same save without
crashing, so a game-side caller cannot produce this signature. The
loader's call sequence is the only one that produces r0 = 0x31 AND
r1 = Hash address together.

## The fix — pass the string pointer, don't dereference it

In `src/block_b.cpp`, the five sites now pass `(const std::string*)id`
(or `loc_id` / `s`) directly to the game's `Hash`, exactly as the
bridge does. A comment was added above `BeKilledBosses` explaining
the distinction (loaded pointer value vs. field address) so the bug
is not reintroduced. The three correct sites are unchanged.

## Sim (289 PASS, 0 FAIL, 0 UNRESOLVED)

`work/sim_p116.py` (banner check updated v7→v8 at line 694, same as
every version): **289 PASS, 0 FAIL, 0 UNRESOLVED** (128/128 symbols,
32/32 hook sites, 27/27 helper sites, 18/18 offsets, 79/79 natives;
loader contains `projeto 116 loader v8` +
`registered %d native methods`).

## Build + packaging (reproducible)

- Loader rebuilt with the v2/v3/v4/v5/v6/v7 command (NDK r27c
  `clang++`, `--target=armv7a-linux-androideabi23 -mthumb
  -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC
  -shared -static-libstdc++ -llog -ldl -pthread`):
  `out/libgofm.so` 716,712 B, SHA
  `18bc66ef77417e8c4976b110f57ce7a70b0950d0b68ad30bdf8e274e9833138b`.
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  still no `libc++_shared.so`. Only the banner changed (v7→v8 in
  `src/loader_p116.cpp`: header, `v8 installs` line, log lines
  `projeto 116 loader v8: JNI_OnLoad` /
  `projeto 116 loader v8: ready`) plus the five Hash call sites in
  `src/block_b.cpp`. The v7 loader is preserved at
  `work/v8/libgofm-v7.so` (SHA `8db604bc…`, as in the v7 record).
- **Fix confirmed in the built loader** (disassembly, v7 vs v8):
  v7 `BeKilledBosses` had `38a0c: ldr r0, [r0]` before `blx r1`;
  v8 has no such load — r0 keeps `id` (loaded at `38a04:
  ldr r0, [r0, #0x14]`) and `38a0c: ldr r1, [r1]` loads only the
  Hash address before `38a0e: blx r1`.
- Packaging: `work/v8/package_v8.py` (copy of `package_v7.py`, base =
  v7 APK, stage = copy of `work/v7/stage` + v8 loader; 116 dex/manifest
  re-verified byte-identical to the 116 APK) → unsigned APK
  102,405,769 B (382 STORED, 246 DEFLATED, 621 methods from 116).
  Then `zipalign -p -f 4` + `apksigner` with `work/p116.keystore`
  (alias `p116`, `--ks-pass file:...`, `--key-pass` omitted per the
  v2 note). `apksigner` needs `java` on PATH — on this VM it is at
  `~/workspace/gofa-investigation/launcher-build/jdk-17.0.21.1+2/bin/java`.
  Final APK 102,465,609 B (same size as v7 — only the loader changed).

## Verification (all pass)

- **Sim:** **289 PASS, 0 FAIL, 0 UNRESOLVED** (see above).
- `apksigner verify -v`: **Verifies** (v1+v2+v3 schemes true,
  v3.1/v4 false — same as v1–v7).
- `zipalign -c -v 4`: **Verification succesful** (zipalign's own
  spelling).
- **No arm64**: only `lib/armeabi-v7a/` (7 libs), 0 `arm64` entries,
  631 files.
- Loader `.so` in the APK == `out/libgofm.so` (SHA `18bc66ef…`), and
  its `NEEDED` re-checked after extraction from the signed APK (same
  4 system libs). Loader strings in the APK:
  `projeto 116 loader v8: JNI_OnLoad`,
  `projeto 116 loader v8: ready (%d natives)`. No `v7` banner left.
- **`assets/game.jet` in the final APK: STORED (method 0),
  46,770,643 B, SHA `c5fa6da72399167171f89bfbe05d08062106b6ada9557b87b21d57db42ebdf56`
  — identical to the 116 APK's.** The v6 packaging fix is preserved.
- `classes.dex` / `classes2.dex` / `AndroidManifest.xml` in the APK
  == the 116 APK's, byte for byte (8,753,028 / 1,401,360 / 19,340 B;
  SHA `d96dccbd…` / `56fed49c…` / `9e108743…`).
- **Signing:** same keystore as v1–v7, certificate SHA-256
  `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
  — identical, so **v8 installs over v7 and keeps the save**.

## Deliverable

- `apk/GOF3_projeto116_v8.apk` — 102,465,609 B, SHA-256
  `3992fd71484de9f158f71e6f2a24e82f15e9f109e731442e19fd15b6020a48f5`.
  Attached directly in the chat (never Google Drive).

## Phone test (what to check)

1. **No OBB restore needed.** The OBB is intact on the phone; do
   NOT copy it again.
2. Install v8 over v7 (same key, no uninstall, save kept). The app
   must now get PAST the save-load sanitize: `wave1.log` shows
   `projeto 116 loader v8: ready (79 natives)` +
   `registered 79 native methods`, no `SIGSEGV` / `Hash` /
   `fault addr 0x31` lines; reaches the menu. The boss-events and
   informants paths are exactly what this fix unblocks — expect the
   `boss events:` and `informants:` log lines from the sanitize and
   the mission listing.
3. Then the v1–v7 list: shop (28 offers, bridge prices), kill bounty,
   weapon upgrades in credits, contracts (max 3), events (4 seasons),
   boss ladder / informants / boss death / blueprint drops as the
   bridge, `flash patch:` lines, lore entries (text only until `.jpg`s).
4. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.
5. **If v8 still crashes at `Hash`**, capture the tombstone +
   `wave1.log` — the next step would be to compare the new tombstone's
   registers against the v8 loader's call sites (the five fixed sites
   no longer dereference; a remaining crash would point at a different
   site or at the game's own data).

# v9 — the hangar freeze: the 3D slot never settles

## The v8 phone test

Joelmir tested v8 (2026-12-10 06:14) and reported: "Sofreu um
congelamento durante o menu" — the game reached the menu/hangar for
the first time in projeto 116, then froze in the menu. Log
`~/workspace/user/files/wave1_23_qakf.log` (4811 lines, cumulative;
the v8 run is only lines 3726–4811 — the first ~2800 lines are the
OLD `GOF3Loader v6.2` / `v6.3` runs and must not be confused with v8).

v8 timeline: `projeto 116 loader v8: JNI_OnLoad` (line 3726), hooks
install, `projeto 116 loader v8: ready (79 natives)` (line 3828),
save loaded, shop/events/contracts working, `flash patch: 1 interface
fix(es) applied when the menus load`. Joelmir played two missions
(informant killed, missions won, rewards, contracts), returned to the
hangar, and the game froze there. The log ends at line 4811 with a
frames line (`step 563 ... | swap 563 ...`) — the game loop keeps
running at ~60 fps, so it is not a deadlock of the game loop; it is
the hangar/UI not responding.

## Cause, proven (log + disassembly of libgofx.so)

**The hangar 3D slot never completes its fade-in.** The slot cycles
`shows prefab ...` / `fades in prefab ...` at frame rate and never
settles: slot `0x7f422500` showed/faded in prefab `2967654789` **47
times** in the first hangar visit (lines 3907–~4000), and slot
`0x77500dc0` did the same **17 times** in the final (frozen) visit
(lines 4755–4810). The cycle is the retry loop, proven by
disassembly (`HangarAssetController3D::update` `0x11be439`,
`setAssetLoaded` `0x11be5a9`, `triggerFadeIn` `0x11be7a0`,
`VfxProxy::switchShipShader` `0x12bc80d`,
`VfxController::switchShipShader` `0x1196b4c`):

- `update` calls `setAssetLoaded` when the show-pending flag
  (`[this+0x100]`) is set and the fade timer (`[this+0x1c]`) is <= 0;
  it clears the flag and sets state (`[this+0x50]`) = 3 only if
  `setAssetLoaded` returns 1.
- `setAssetLoaded` calls `triggerFadeIn` first; if that returns != 1
  it returns 0 immediately, so `update` retries.
- `triggerFadeIn` returns 1 when the entity or the VfxProxy is null,
  and returns 0 **only** when `VfxProxy::switchShipShader` returns
  != 1 (`cmp r0,#1` / `bne` at `0x11be810`–`0x11be812`).
- The entity is proven non-null: the log's `shows prefab
  2967654789` comes from `EntityPrefab(entity)`, which returns 0 for
  a null entity.
- `VfxProxy::switchShipShader` returns 0 iff
  `Facade::instance()->game()->getController<VfxController>()` is
  null, or `VfxController::switchShipShader` returns 0 — the latter
  fails when `activeWorld()` is null, the handle index is out of
  range, the handle generation mismatches, the entity is null, or
  the entity lacks a `ShapeMatReplacementSystem` component.

So **the shader switch always fails in our build**, the fade-in
never completes, and the completion steps of `setAssetLoaded`
(destroy redundant components, `setAssetColor`, `GuiUpdateMessage
0x58`, transform attach) never run. **Why the switch fails is NOT
yet proven** (VfxController null vs. handle/world mismatch) — the
fix does not depend on it (see below), and it is the remaining open
question if the freeze persists.

**The retry loop alone is NOT the freeze** — visit 1 had the same
loop (47 retries) and the game worked afterwards (Joelmir played
missions). What is different in the frozen visit: the ring switches
prefabs — `2967654789` (state 1) → `1821734081` (state 2) →
`2967654789` (state 1), asked by `RingMediator::loadShipAsset`
(lib+`0x121c73a`) — while the slot never settles, so the hangar UI
never receives the "ship loaded" message and the ring/ship-selection
never becomes usable. The fix makes the slot settle, which is the
precondition for the hangar UI to work.

**Cleared suspects:**

- The blueprint ensure / Collection `lockState=2` lines
  (`blueprints:... acrescentado a Collection (lockState=2
  BLUEPRINT_OWNED...)`) are from the OLD loader runs (lines
  216–223), not v8; v8's blueprint hook only logs drops.
- The prefab tag is always `"imvalid"` — proven to be a literal
  string in `libgofx.so` `.rodata` (file offset `0x267d29c`),
  immediately after `"Hangar3dAsset"`. It is the game's own tag for
  prefabs loaded by hash, not a truncation or a failed lookup.
- The prefab IDs (`2967654789`, `1821734081`, `1598552528`,
  `254669982`) are **not** CRC32 / CRC32C / FNV-1a / FNV-1 / djb2 /
  sdbm / Jenkins / Murmur3 of any string in `data.pdb` (235,592
  strings) or any asset path in `game.jet` / the OBB (41,286 files).
  They are opaque build-time IDs; which ships they are is
  undetermined and not needed for the fix.
- The old-loader logs contain **zero** `"hangar 3d"` lines, so no
  bridge-vs-native hangar comparison is possible from this file.
- The Adjust `"PRODUCTION"` message is the already-proven red
  herring (v4).

## The fix — complete the fade-in even when the shader switch fails

In `src/block_c.cpp` (`InstallHangarTrace`), NOP the `bne` after the
`switchShipShader` result check in `triggerFadeIn` (fn+`0x72`:
`cmp r0,#1` at +`0x70` = `0x2801`, `bne` at +`0x72` = `0xd144` →
`nop` `0xbf00`, via the loader's `Patch()` helper, which verifies the
`from` bytes at runtime and logs if they do not match). The fade-in
then runs its full success path (hover setup, `[this+0x60]` /
`[this+0x70]`, sound) even when the shader switch fails, and
`setAssetLoaded` completes — so the slot settles (state 3), the
`GuiUpdateMessage 0x58` fires, and the retry loop stops.

Why this is safe: the success path does not depend on the shader
having switched. `dissolveValueSet` / `dissolve` are null-safe (the
`VfxProxy` returns early when the `VfxController` is null, proven by
disassembly at `0x12bc7ba` / `0x12bc7e8`); `startShipFadeIn` is a
method on the `ShipEquipmentUpdateHandler`, not via the
`VfxController`; the hover setup uses the `HoverController` from
`[this+0x7c]`; `[this+0x60]` / `[this+0x70]` are just stored values
(the waiting prefab id and the availability state). The dissolve
shader effect itself is skipped — cosmetic only. The fix is robust
to the unproven sub-cause (VfxController null vs. handle/world
mismatch): in both cases the dissolve is impossible, and completing
without it is the correct behaviour. The patch touches only
`triggerFadeIn` (a hangar-only function, called from
`setAssetLoaded`); the existing hangar-trace probe on the same
function is unchanged.

## Sim (289 PASS, 0 FAIL, 0 UNRESOLVED)

`work/sim_p116.py` (banner check updated v8→v9 at line 694):
**289 PASS, 0 FAIL, 0 UNRESOLVED** (128/128 symbols, 32/32 hook
sites, 27/27 helper sites, 18/18 offsets, 79/79 natives; loader
contains `projeto 116 loader v9` + `registered %d native methods`).

## Build + packaging (reproducible)

- Loader rebuilt with the v2/v3/v4/v5/v6/v7/v8 command (NDK r27c
  `clang++`, `--target=armv7a-linux-androideabi23 -mthumb
  -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC
  -shared -static-libstdc++ -llog -ldl -pthread`):
  `out/libgofm.so` 717,032 B, SHA
  `11c27fca8ec7f4ed4a722f5ee85751811c698d1bcab140b75f81f809a59cf84c`.
  `NEEDED` = `liblog.so`, `libdl.so`, `libm.so`, `libc.so` ONLY —
  still no `libc++_shared.so`. Only the banner changed (v8→v9 in
  `src/loader_p116.cpp`: header, `v9 installs` line, log lines
  `projeto 116 loader v9: JNI_OnLoad` /
  `projeto 116 loader v9: ready`) plus the fade-in patch in
  `src/block_c.cpp`. The v8 loader is preserved at
  `work/v9/libgofm-v8.so` (SHA `18bc66ef…`, as in the v8 record).
- **Fix confirmed in the built loader** (disassembly of
  `InstallHangarTrace`): the `Patch()` check loads `movw r3,
  #0xd144` and `movw r1, #0x2801`, reads `[fadein+0x70]` /
  `[fadein+0x72]` (`ldrh r0, [r4, #112]!` / `ldrh r2, [r4, #0x2]`),
  and branches to the patch-write path when the `from` bytes match
  (or to the already-patched path when it reads `0xbf00`).
- Packaging: `work/v9/package_v9.py` (copy of `package_v8.py`, base =
  v8 APK, stage = copy of `work/v8/stage` + v9 loader; 116 dex/manifest
  re-verified byte-identical to the 116 APK) → unsigned APK
  102,405,904 B (382 STORED, 246 DEFLATED, 621 methods from 116).
  Then `zipalign -p -f 4` + `apksigner` with `work/p116.keystore`
  (alias `p116`, `--ks-pass file:...`, `--key-pass` omitted per the
  v2 note). `apksigner` needs `java` on PATH — on this VM it is at
  `~/workspace/gofa-investigation/launcher-build/jdk-17.0.21.1+2/bin/java`.
  Final APK 102,465,609 B (same size as v8 — only the loader changed).

## Verification (all pass)

- **Sim:** **289 PASS, 0 FAIL, 0 UNRESOLVED** (see above).
- `apksigner verify -v`: **Verifies** (v1+v2+v3 schemes true,
  v3.1/v4 false — same as v1–v8).
- `zipalign -c -v 4`: **Verification succesful** (zipalign's own
  spelling).
- **No arm64**: only `lib/armeabi-v7a/` (7 libs), 0 `arm64` entries,
  631 files.
- Loader `.so` in the APK == `out/libgofm.so` (SHA `11c27fca…`), and
  its `NEEDED` re-checked after extraction from the signed APK (same
  4 system libs). Loader strings in the APK:
  `projeto 116 loader v9: JNI_OnLoad`,
  `projeto 116 loader v9: ready (%d natives)`,
  `hangar: fade-in completes even when the ship shader switch fails
  (v9 fix)`. No `v8` banner left.
- **`assets/game.jet` in the final APK: STORED (method 0),
  46,770,643 B, SHA `c5fa6da72399167171f89bfbe05d08062106b6ada9557b87b21d57db42ebdf56`
  — identical to the 116 APK's.** The v6 packaging fix is preserved.
- `classes.dex` / `classes2.dex` / `AndroidManifest.xml` in the APK
  == the 116 APK's, byte for byte (8,753,028 / 1,401,360 / 19,340 B;
  SHA `d96dccbd…` / `56fed49c…` / `9e108743…`).
- **Signing:** same keystore as v1–v8, certificate SHA-256
  `b62a8dad08547873ab51eb29558a55ffc3a2a7873afb1bb8af0e7b77c7a0a6ff`
  — identical, so **v9 installs over v8 and keeps the save**.

## Deliverable

- `apk/GOF3_projeto116_v9.apk` — 102,465,609 B, SHA-256
  `1a79de2d0c17939a4339ca62714859e6abed9dba78daa597d7df7c3d5a1a7849`.
  Attached directly in the chat (never Google Drive).

## Phone test (what to check)

1. **No OBB restore needed.** The OBB is intact on the phone; do
   NOT copy it again.
2. Install v9 over v8 (same key, no uninstall, save kept). The log
   must show `projeto 116 loader v9: ready (79 natives)` +
   `hangar: fade-in completes even when the ship shader switch fails
   (v9 fix)` at startup.
3. **The decisive check:** in the hangar, each `shows prefab ...` /
   `fades in prefab ...` pair must appear **once per ship load**, not
   47x / 17x in a row. The hangar must stay usable after returning
   from a mission — change ships on the ring, go to the map, start a
   mission, return. No freeze.
4. Then the v1–v8 list: shop (28 offers, bridge prices), kill bounty,
   weapon upgrades in credits, contracts (max 3), events (4 seasons),
   boss ladder / informants / boss death / blueprint drops as the
   bridge, `flash patch:` lines, lore entries (text only until `.jpg`s).
5. No crash on exit; save persists in
   `Android/data/com.dsfishlabs.gofmanticore/files/userdata/`.
6. **If v9 still freezes in the hangar**, send `wave1.log` + a screen
   video of the freeze (what was on screen when it stopped
   responding) — the next step would be a diagnostic hook on
   `VfxController::switchShipShader` to determine whether the
   `VfxController` is null or the entity handle fails in the active
   world, since the freeze would then have a different cause than
   the never-settling slot.

