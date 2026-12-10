# Galaxy on Fire 3: Manticore — native 32-bit (projeto 116)

Native 32-bit rebuild of *Galaxy on Fire 3: Manticore* (Deep Silver Fishlabs)
for Android, so the game works **100% offline** after the servers shut down.

The original game became unplayable when its servers closed. This project
rebuilds it from the 116 APK plus the bridge/loader source, removes the
Dynarmic 64-bit bridge entirely, and ports the bridge's content to a native
32-bit loader. The result is the same game, running natively in 32-bit, with
the shop, events, contracts, informants, bosses, blueprints, rewards and
progress working offline.

*Galaxy on Fire 3: Manticore* is a space shooter set in the Neox sector. The
player is a bounty hunter operating from the Manticore mothership, taking
contracts, fighting bosses, upgrading ships and weapons, and advancing the
story, accompanied by two wingmen. There are three ship classes — Scouts,
Fighters and Gunships — and plasma, laser and ballistic weapons.

> **Previous direction superseded.** Earlier work on this repository (the
> Wave 38 line) is archived history only. Projeto 116 starts from scratch:
> no Wave 38 code, no restore list, no old hooks or versions are carried
> over. The content comes fresh from KiritoJPK's bridge source.

## Screenshots

Official game screenshots (Deep Silver Fishlabs):

![Space battle — homing missiles](https://www.alistdaily.com/wp-content/uploads/2016/05/GOF3_by_DeepSilverFISHLABS_Screenshot02_HomingMissiles.jpg)
*Space battle — homing missiles (via AListDaily)*

![NeoVegas station](https://www.gamesource.it/wp-content/uploads/2016/12/GOF3-ManticoreScreen05-NeoVegas-1024x576.jpg)
*NeoVegas station (via GameSource)*

![Capital ship battle](https://www.appgefahren.de/wp-content/uploads/2015/09/Galaxy-On-Fire-3-Manticore-3.jpg)
*Capital ship battle (via appgefahren)*

## Current status

**v12 — 2026-12-10. The game works on the phone, and the blueprint
"LOREM" text is fixed.**

- Reaches the menu and the hangar; the hangar freeze is fixed.
- A full mission was played and **won** on the phone (Samsung Galaxy S20
  FE, SM-G780G): boss **Tripura** killed, boss event
  `Trim_Grind_Boss_02_Killed` raised, rewards **+2,181 credits, +18
  Mhaan-Tiq**, blueprint drops (1 silver + 6 bronze + 1 gold), contracts
  (3 on the map), informants and the galaxy map working, ~60 fps steady,
  clean pause. No crash or error in the log.
- Flash patches proven working (`flash patch: 1 interface fix(es)
  applied when the menus load`).
- Installs over v8 without uninstalling and keeps the save.
- **v10–v12 — blueprint buttons:** v10 hooked `setBlueprintIcons`
  directly (icons and colours work); v11 tried clearing the "LOREM"
  caption via `setCaption("")` — the log showed the call ran, but the
  text stayed, because `setCaption` goes through ActionScript
  `setCaptionAndResize`, which ignores an empty caption. v12 clears it
  in native code with `setCaptionOnAnchor` on
  `captionAnchorBPparts_mc` (plus a `setCaptionVisible(false)` safeguard).
  **Phone test: "LOREM" is gone** — the three buttons show their
  quantities cleanly (11/45, 2/18, 2/9).

## What is in this repository

| Path | What it is |
|---|---|
| `src/` | The native 32-bit loader (`libgofm.so`): `loader_p116.cpp` plus `block_a1/a2/b/c.cpp` with the 25 ported `Install...` hooks, and the data tables (`.inc`) the loader uses |
| `BUILD.md` | Full build record, v1–v12: every crash, its proven cause, its fix, and the verification for each version |
| `tools/` | Packaging scripts (`package_v3.py`–`package_v12.py`), the dex patch (`patch_dex.py`), and the simulation/verification script (`sim_p116.py`, 295 checks) |

## What the loader does

The loader is `libgofm.so`. The game library is renamed `libgofx.so`.
At `JNI_OnLoad` the loader dlopens the game and `libfmod.so`, runs all 25
installs, calls fmod's `JNI_OnLoad` then the game's, and registers all 79
JNI natives from the bridge's table. Ported from the bridge source:

- **Shop** — 28 offers (bridge prices: ships 50 MT, weapons 25 MT,
  golden/development ships 1000 MT)
- **Rewards** — credits/MT per kill, weapon upgrades in credits
- **Progress** — new game when the save is missing, offline login
- **Events** — 4 seasons × 12 challenges = 48
- **Contracts** — up to 3 on the map
- **Informants / boss ladder / boss death / boss events** — 77 bosses,
  per-boss progression events
- **Blueprints** — drops of 671 part types; 147 blueprint items
- **Flight tweaks, hangar return, lore images, flash fix, tutorial /
  hangar / touch tracking, idle-in-pause, UI, audio (FMOD 6 buffers),
  map pacing 60 Hz, frame stats, lens flare, dynmesh**
- Save redirected to the app data folder; volume keys ignored during
  videos; 79 JNI methods registered

## How to build

The build is documented step by step in `BUILD.md` (inputs, base
assembly, toolchain, mandatory verification). In short:

1. **Inputs (not in this repository):** the original 116 APK
   (`gof3_arm64_116_thra.apk`, SHA-256
   `2019ab6afa3c9fbe162e49390c3abddfbb050be9a8307ae611d6273df71ac053`),
   and a signing keystore. The APK, the OBB and the keystore are never
   committed. The port itself was based on KiritoJPK's bridge/loader
   source, shared privately — it is not included here and is not
   needed to build from this repository (see Credits).
2. **Toolchain:** Android NDK r27c
   (`clang --target=armv7a-linux-androideabi23 -mthumb -march=armv7-a
   -mfpu=vfpv3-d16 -mfloat-abi=softfp -O2 -fPIC -shared -llog -ldl
   -pthread`), build-tools 33.0.2 (`zipalign`, `apksigner`).
3. **Build the loader** from `src/` (one translation unit;
   `loader_p116.cpp` includes the block files) as `libgofm.so`.
4. **Package** with `tools/package_v12.py` (it stages the 116 APK
   contents, swaps in the loader, and copies each entry's compression
   method from the original 116 APK — `assets/game.jet` **must** be
   STORED, not DEFLATED; see v6 below), then sign with `apksigner`.
   The packaging scripts reference the local 116 APK path
   (`/home/hatch/workspace/user/files/gof3_arm64_116_thra.apk`) —
   adapt it to your machine.
5. **Verify before any phone test:** `tools/sim_p116.py` must report
   **295 PASS / 0 FAIL / 0 UNRESOLVED**, plus `apksigner verify`,
   `zipalign -c`, and zero arm64 (only `armeabi-v7a`). Simulation
   proves the mechanism, never the gameplay — the phone test decides.

## History (v1–v12)

Each version fixed the crash the previous one hit on the phone. Full
detail in `BUILD.md`.

| Version | Date | What happened |
|---|---|---|
| v1 | 2026-12-10 | All 25 hooks ported in one native 32-bit build. Crashed on launch: `dlopen failed: library "libc++_shared.so" not found`. |
| v2 | 2026-12-10 | Loader rebuilt with static libc++. Crashed on unregistered natives: `No implementation found for NativeHandler.isCrashreportingEnabled()`. |
| v3 | 2026-12-10 | Ported `RegisterExportedNatives`: all 79 natives registered. Crashed in `DataController::init` (static game data failed to load). |
| v4 | 2026-12-10 | Swapped to the bridge's offline dex (Adjust gone). Crashed on `FirebaseInitProvider` — the manifest still declared it. (Also proved: the Adjust "PRODUCTION" message is a red herring — its assert only logs, never aborts.) |
| v5 | 2026-12-10 | Offline manifest. Crashed in `DataController::init`: `No such file: /data.pdb`. The OBB was intact on the phone — not a missing OBB. |
| v6 | 2026-12-10 | **Root cause found:** `assets/game.jet` was DEFLATED in the APK, but the game's TIN reader requires it STORED. Packaging now copies each entry's compression method from the original 116 APK. Crashed later with a JNI error: `java_class == null` in `GetStaticMethodID` — the offline dex has no Firebase class. |
| v7 | 2026-12-10 | Back to the 116 intact dex + 116 manifest, keeping the v6 packaging. Crashed with SIGSEGV, null dereference in `Hash(std::string)`. |
| v8 | 2026-12-10 | **Our loader bug:** `BeKilledBosses` dereferenced the string pointer once too many before calling `Hash` (passed `0x31` instead of the pointer); 5 call sites fixed. Reached the menu for the first time — then froze in the hangar: the 3D slot cycled endlessly between two ship prefabs, never completing the fade-in (`switchShipShader` always 0). |
| v9 | 2026-12-10 | NOPs the branch after the `switchShipShader` check in `triggerFadeIn`, so the fade-in completes even when the shader switch fails. **Phone test: works** — hangar freeze fixed, full mission played and won (see status above). |
| v10 | 2026-12-10 | Hooks `setBlueprintIcons` directly (`0x12fc3c0`) — the hangar blueprint buttons get their icons and colours. Hook fired on the phone (3 parts, 3 buttons), but the "LOREM" placeholder text remained. |
| v11 | 2026-12-10 | Tries to remove "LOREM" by calling `setCaption("")` on each button. The log showed the call ran, but the text stayed: `setCaption` goes through ActionScript `setCaptionAndResize`, which ignores an empty caption. |
| v12 | 2026-12-10 | Clears the caption in native code with `setCaptionOnAnchor` on `captionAnchorBPparts_mc`, plus a `setCaptionVisible(false)` safeguard. **Phone test: "LOREM" is gone** — quantities read cleanly (11/45, 2/18, 2/9). |

v9 APK: 102,465,609 bytes, SHA-256
`1a79de2d0c17939a4339ca62714859e6abed9dba78daa597d7df7c3d5a1a7849`.
v12 APK: 102,469,705 bytes, SHA-256
`b541c7625372b4e7c5cc3888e36e3826ec1fe7996c8fb121c7a2ec8c5fcf3911`.
APKs are not committed (over GitHub's 100 MB file limit); releases are
delivered directly.

## Credits

- **KiritoJPK** — creator of the 64-bit bridge and its loader source,
  which this project ports to native 32-bit. The bridge source itself
  was shared privately and is not included here — only the ported
  loader is.
- **Joelmir Soares** — project owner, phone testing (twelve versions in
  one day), and the save the fixes were validated against.
- *Galaxy on Fire 3: Manticore* is © Deep Silver Fishlabs. This is an
  unofficial fan rebuild to keep the game playable offline; no game
  assets, APK or OBB are distributed here.

## Open points

- Shop prices are the bridge's (50/25/1000/1000 MT); no test-price
  decision yet.
- Lore images (`.jpg`) were not in the bridge source zip — their origin
  is unknown; lore works as text only for now.
- Exact informant/boss script reconnect by container UID is still
  pending.
- Why `VfxController::switchShipShader` fails in this build is not yet
  proven (null controller vs. handle/world mismatch) — the v9 fix does
  not depend on it, but it is the next question if the hangar misbehaves.
