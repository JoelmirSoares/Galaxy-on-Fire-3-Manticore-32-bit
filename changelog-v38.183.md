# Galaxy on Fire 3: Manticore Rebuild v38.183 — Changelog

Everything that changed since the v38.160 release, in detail.

## Start menu and game files (OBB)

- **OBB check on every launch**: the start menu verifies the two OBB game files before the game opens. When everything is correct, a green notice confirms the files are verified.
- **Optional full verification**: a button in Settings runs a complete integrity check of both OBB files whenever you want.
- **Automatic OBB download**: if an OBB file is missing or corrupted, the start menu downloads only the file that is needed, extracts it into the correct folder and validates it before starting. You no longer need to move files by hand on a first install.
- **Resume support**: an interrupted OBB download can continue instead of starting from zero.
- **Offline-safe**: with no connection, an intact OBB keeps working exactly as before. The game itself remains 100% offline.
- **Controller LED**: the start menu shows whether an external gamepad is connected.
- **Reorganized Settings and Controller screens**: one clean, aligned layout. Graphics options (Vulkan/OpenGL, 30/45/60 FPS, anisotropic filtering), controller remapping, invert Y, sensitivity and the three movement modes are all still there, in all 12 languages, with choices saved.

## Save backup

- **Backup save** in the start menu: creates a dated copy of your save in the **GOF 3 Backup** folder in your internal storage, where you can easily find it, copy it or move it to another device.
- **Restore save** reads from that same **GOF 3 Backup** folder by default, with a confirmation step. Before restoring, the menu automatically backs up your current save first, so a restore can always be undone.
- Clear on-screen messages if a backup or restore cannot be completed, instead of a generic error.

## Gameplay

- **Mission-end cutscene**: when a mission is won, your ship and your wingmen jump out together, like in the original game, before the rewards screen.
- **Informant ending fixed**: the informant death scene now finishes cleanly before the next dialogue. The total freeze that could happen at the end of an informant mission is gone.
- **Blueprint pieces doubled**: completing a blueprint weapon now takes 16 to 44 pieces in total, depending on the weapon. Pieces you already own were kept and counted in the new totals.
- **Blueprint focus floor 50%**: at least half of the relevant pieces you earn go to your weakest incomplete weapon. The last weapons in the collection keep progressing instead of being diluted across everything else.
- **Corrected weapon stats on screen**: the numbers shown for weapons now match their real values.
- **Test grants removed**: a new save no longer starts with a huge test balance of MT and credits. Progress is earned by playing, as intended.

## Performance and stability

- **Shader cache no longer writes during missions**: cache saving now happens only outside missions, removing a source of stutters in combat.
- **No fake loading bar**: the start menu opens directly. The per-API shader cache (Vulkan and OpenGL kept separate) is still used, so repeat launches stay fast.
- Short stutters can still appear in very busy scenes with many enemies, effects and sounds at once. This is known and still being worked on.

## Visual

- **REBUILD title** under the Galaxy on Fire 3 logo on the title screen.

## Economy

- XP, credits, MT rewards and all prices are **unchanged** in this update. Only blueprint piece totals and the piece focus rule changed, as described above.

## Install and upgrade

- This release contains the **APK only**, and that is how every future update will work: **updates are APK-only**, because the start menu (menu loader) inside the APK checks the OBB game files automatically and downloads, extracts and validates anything missing or corrupted. There is no OBB ZIP to download again for an update.
- **Updating**: install the APK over the previous version and keep playing. Back up your save first — the start menu Backup save button does this for you.
- **First install**: install the APK and open the game; the start menu downloads and sets up the OBB game files automatically. A manual OBB ZIP download is also linked in the release notes for anyone who prefers it. The OBB files are the same as in previous versions.

*Fan project, not affiliated with the original developers or publishers.*
