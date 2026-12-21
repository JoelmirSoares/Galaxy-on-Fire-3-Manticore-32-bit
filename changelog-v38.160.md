# Changelog — v38.160

Highlights since v12, grouped by area.

## Start menu (menu loader)

- New start menu before the game, in 12 languages, with choices saved for the next launch
- Graphics settings: Vulkan or OpenGL, 30/45/60 FPS, anisotropic filtering off/4x/8x/16x
- Controller screen: remap primary weapon, secondary weapon, devices, weapon switch and camera; invert Y switch; sensitivity bar; restore default
- Ship movement modes: Original, Original with less input lag and Switch (default), for touch and gamepad
- Gamepad navigation in the start menu; in-game menus remain touch-based

## Controller support

- Full gamepad support in missions, Xbox layout: sticks to pilot, RT primary weapon, LT secondary weapon, Y devices, RB switch weapon, LB camera, Start pause
- Turbo, brake, roll, devices, camera and weapon switching on the controller
- Custom mapping, invert Y, sensitivity and movement mode stay saved until changed again

## Gameplay and content

- 100% offline, premium regime with no waiting on timers
- 42 player ships, including boss, shop, season, Groza HONOR, Betty II and dev-pack ships
- 31 weapons: boss and shop weapons complete, blueprint weapons unlocked from the start, blueprint pieces focused on the weakest incomplete weapon
- Wingmen with radio chatter, diverse pilots and ships, and balanced damage, life and recovery
- Balanced enemy AI: enemies hunt on approach, retarget without stopping, guards patrol, escorts split between protecting and hunting, bosses retarget by phase
- Boss hunts through informants and henchmen, with boss taunts in Portuguese
- 4 classic 2018 event seasons back in the game, event contracts, tickets and blueprint building without waiting
- Mission rules respected, including restricted missions without secondary weapons or wingmen
- More rewarding progression: player XP x5, credits x3, rebalanced shop, dock and upgrade prices

## Graphics, audio and performance

- Vulkan and OpenGL paths, with anisotropic filtering up to 16x for sharper textures
- Smooth 60 FPS pacing and adaptive clock, so the game runs at the correct speed
- Full sound with 80 audio channels and portal sounds

## Repository

- Loader source updated to v38.160 in `src/`
- Start-menu source added in `menu-src/`
- Cover, start-menu, controller and gameplay images, plus a gamepad gameplay video, in `docs/media/`
- No APK, OBB, original game assets or signing keys in this repository
