![Galaxy on Fire 3: Manticore Rebuild](docs/media/cover.jpg)

# Galaxy on Fire 3: Manticore — 32-bit Rebuild

The space adventure that defined a generation is back, now **100% offline** and running on **32-bit Android devices** too.

Pilot legendary fighters, hunt bosses across the Neox Sector, complete contracts, build your fleet and fight alongside your wingmen in intense space battles, with no internet required and **no waiting on timers**.

## What's new in v38.183

- **OBB check and automatic download** in the start menu: game files are verified on every launch, and a missing or corrupted file is downloaded, extracted and validated before starting
- **Backup save / Restore save** in the start menu, with confirmation and an automatic backup before restoring. Backups are kept in the **GOF 3 Backup** folder in your internal storage, easy to find and copy, and Restore reads from that same folder
- **Mission-end cutscene**: you and your wingmen jump out together at the end of the mission, like the original
- **Blueprint pieces doubled** (weapon totals now 16 to 44) with a **50% focus floor** for your weakest incomplete weapon
- **Informant ending freeze fixed** and **fewer stutters**: the shader cache no longer writes during missions
- **Start menu reorganized**: Settings and Controller screens in one clean, aligned layout, with a controller LED
- **REBUILD title** under the logo on the title screen

![Start menu with graphics settings](docs/media/start-menu-settings.jpg)

![Controller settings with remapping, invert Y, sensitivity and movement mode](docs/media/controller-settings.jpg)

**[Watch the gamepad gameplay video](docs/media/gamepad-gameplay.mp4)**

## Features

- **42 ships** to collect, including boss ships, season ships, Groza HONOR and Betty II
- **31 weapons** and devices to build your fighter your way
- **Wingmen** fighting by your side, with radio chatter during battle
- **Boss hunts**: track the informant, defeat the henchman and reveal the boss
- **Contracts, rewards and blueprints** to keep your progress moving
- **4 classic event seasons** back in the game
- **New start menu** in **12 languages**: Vulkan or OpenGL, 30/45/60 FPS, anisotropic filtering up to 16x, choices saved
- **Controller support** in missions, Xbox layout, with remapping, invert Y and sensitivity
- **Three ship movement modes**: Original, Original with less input lag and Switch (default)
- **More rewarding progression**, made for playing, not waiting
- Full sound and **fully offline**: download, install and play anywhere

![Gameplay near a carrier](docs/media/gameplay-carrier.jpg)

![Gameplay near a planet](docs/media/gameplay-planet.jpg)

## Controller layout

- Left and right sticks: pilot and aim
- **RT**: primary weapon · **LT**: secondary weapon
- **Y**: devices · **RB**: switch weapon · **LB**: camera
- **Start**: pause
- The controller also navigates the start menu. In-game menus remain touch-based.
- Primary weapon, secondary weapon, devices, weapon switch and camera can be remapped in the start menu. Invert Y, sensitivity and movement mode are saved until you change them again.

## Install

**Updates are APK-only.** The OBB game files do not need to be downloaded again for each update: the start menu (menu loader) inside the APK checks the OBB files automatically and downloads, extracts and validates anything that is missing or corrupted. You only install the new APK.

1. Download the latest APK from the [v38.183 release](https://github.com/JoelmirSoares/Galaxy-on-Fire-3-Manticore-32-bit/releases/tag/v38.183).
2. Install the APK and open the game. On a first install, the start menu downloads and sets up the OBB game files automatically.
3. Manual alternative: download [com.dsfishlabs.gofmanticore.zip](https://github.com/JoelmirSoares/Galaxy-on-Fire-3-Manticore-32-bit/releases/download/v12/com.dsfishlabs.gofmanticore.zip) (1.8 GB) and extract it so the `com.dsfishlabs.gofmanticore` folder ends up in `Android/obb/` on your device. The OBB files are the same for this APK version.
4. Back up your save before updating. The start menu also has Backup save / Restore save.

## About this repository

This repository contains the project's own 32-bit loader source code (`src/`) and start-menu source code (`menu-src/`). The APK and OBB ZIP are provided as release downloads above. No signing keys are included.

See [changelog-v38.183.md](changelog-v38.183.md) for what changed since v38.160, and [changelog-v38.160.md](changelog-v38.160.md) for the highlights since v12.

*Fan project, not affiliated with the original developers or publishers.*
