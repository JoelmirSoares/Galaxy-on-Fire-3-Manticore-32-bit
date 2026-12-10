# projeto 116 v12 — Changelog: blueprint "LOREM" text fix

## Overview

projeto 116 is a native 32-bit rebuild of *Galaxy on Fire 3: Manticore*,
made from the 116 APK plus KiritoJPK's bridge/loader source, with the
Dynarmic 64-bit bridge removed entirely and the bridge's content ported
to a native 32-bit loader. The game runs 100% offline — no servers, no
bridge. v12 (2026-12-10) fixes the "LOREM" placeholder text on the
hangar blueprint buttons.

## The bug

On the hangar ship-info screen, the three blueprint buttons at the bottom
showed the placeholder text **"LOREM"** overlapping the blueprint
quantities. The quantities themselves already worked since v9 — the values
were there, but the "LOREM" text sat on top of them and made them hard to
read. "LOREM" is the Scaleform movie's default text (78 occurrences in
`game.jet`); the game never writes a real caption into those buttons, so
the placeholder stays unless native code overwrites it.

## How it was fixed (v10 → v12)

### v10 — hook the icon function

`GUI::EquipmentNavigationView::setBlueprintIcons` (Thumb `0x12fc3c0`) was
hooked directly. The hook fired on the phone with real data
(`setBlueprintIcons called (3 part(s), 3 button(s))`) and the icons and
colours worked — but "LOREM" remained, because that function sets icons,
colours and visibility, never captions.

### v11 — clear the caption (did not work)

v11 called `GUI::BaseMenuItem::setCaption` with an empty string on each
button after the original function ran. The log proved the call ran
(`blueprint icons: caption cleared (3 button(s))`), yet "LOREM" stayed
on screen. Root cause, found by disassembly: `setCaption` does not write
caption text natively — it builds GFx values and invokes the ActionScript
method `setCaptionAndResize` on the button clip, and the ActionScript side
ignores an empty caption, so the movie default "LOREM" stays.

### v12 — clear it at the anchor (fixed)

v12 calls `GUI::BaseMenuItem::setCaptionOnAnchor` directly in native
code, bypassing ActionScript:

`setCaptionOnAnchor(button, "captionAnchorBPparts_mc", "captionBPparts", "")`

The parameter order was proven by disassembly and by the SWF structure
(`menb.gfx`): 1st string = anchor name, 2nd string = nested member name,
3rd string = text. As a safeguard, v12 also calls
`setCaptionVisible(button, false, "captionAnchorBPparts_mc")`, which hides
the caption anchor regardless of its text. v11's `setCaption("")` call is
kept unchanged. The part name is deliberately NOT set as the caption —
the buttons show only their quantities, as requested.

## Proven on phone (v12, 2026-12-10, Samsung Galaxy S20 FE)

- "LOREM" is gone from all three blueprint buttons.
- Quantities are clear and readable: **11/45** (bronze), **2/18**
  (silver), **2/9** (gold).
- Log confirms both new calls fired:
  `blueprint icons: caption cleared via anchor (3 button(s))` and
  `blueprint icons: caption hidden via anchor (3 button(s))`.

## What did not change

- Quantities, icons and colours are untouched — only the "LOREM" text
  was removed.
- Everything from v9–v11 is preserved (shop, events, contracts,
  informants, bosses, blueprints, rewards, progress, audio, hangar fix).
- v12 installs over v11 with the same certificate, so the save is kept.
  No OBB restore is needed.

## Files

- `GOF3_projeto116_v10.apk` — 102,469,705 B, SHA-256
  `166219a8fa061cd48aee2e4e86fafb27cb22221258a3197d816d4a1698fe17ee`
  (simulation: 292 PASS, 0 FAIL)
- `GOF3_projeto116_v11.apk` — 102,469,705 B, SHA-256
  `4f296344958c6cf0113eee3065a937e584f3de93901df9379ed462eafa619901`
  (simulation: 293 PASS, 0 FAIL)
- `GOF3_projeto116_v12.apk` — 102,469,705 B, SHA-256
  `b541c7625372b4e7c5cc3888e36e3826ec1fe7996c8fb121c7a2ec8c5fcf3911`
  (simulation: 295 PASS, 0 FAIL)

Thanks to KiritoJPK, whose bridge/loader source made projeto 116 possible.
