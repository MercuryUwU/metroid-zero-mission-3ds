# Metroid Zero Mission for 3DS

> **Version 1.0.** Tested on a New 3DS.

The GBA game, recompiled to run directly on the New 3DS. It is not an emulator. 

<img src="images/cover.png" alt="Fan-made box cover" width="420">

## Support

Donations are very much appreciated, but never required: ☕ [ko-fi.com/mercuryuwu](https://ko-fi.com/mercuryuwu)

## Download

- [Download 1.0 (.zip)](downloads/MetroidZeroMission-3DS-v1.0.zip): `.cia` for FBI and `.3dsx` for the Homebrew Launcher.

Keep this download private: the program contains some of the original game's own tables, compiled from the decompilation's source.

**No ROM is included.** You need your own copy: Metroid Zero Mission (USA), 8 MB, sha1 `5de8536afe1f0078ee6fe1089f890e8c7aa0a6e8`.

## Install

Your New 3DS, New 3DS XL or New 2DS XL needs custom firmware (Luma3DS).
1. Unzip the download.
2. Put your ROM (any file name) in `/3ds/MetroidZeroMission/` on the SD card.
3. Install `MetroidZeroMission-3DS-v1.0.cia` with FBI, or start `MetroidZeroMission-3DS-v1.0.3dsx` from the Homebrew Launcher.

## New in 1.0

- First full release: the same build as 0.4, with a new version number.
- The bottom screen always opens on the Map.
- Since 0.3: Map and Items pages. "Go to" shows the Chozo statue hints you have found.
- Since 0.2: picture sizes Wide, Full, Original and Small.

## Controls

| 3DS | Game |
|---|---|
| D-Pad | D-Pad |
| A / B / L / R | the same |
| X / Y / ZL / ZR | A / B / L / R |

Bottom screen: Map (tap for the whole area), Items, and Save (Save, Load, 3 slots, Screen).

## Report a bug

Open a [bug report](../../issues/new?template=bug_report.yml) with your 3DS model, the app version, `/3ds/MetroidZeroMission/log.txt` and a photo of the screen.

## Build it yourself

See [source/BUILD.txt](source/BUILD.txt). It needs your own ROM. Code made from the ROM is not in this repository.

## More 3DS ports

- [Beetle Adventure Racing! (N64)](https://github.com/MercuryUwU/beetle-adventure-racing-3ds)
- [Ogre Battle 64: Person of Lordly Caliber (N64)](https://github.com/MercuryUwU/ogre-battle-64-3ds)
- [Quest 64 (N64)](https://github.com/MercuryUwU/quest-64-3ds)
- [Blast Corps (N64)](https://github.com/MercuryUwU/blast-corps-3ds)
- [Hybrid Heaven (N64)](https://github.com/MercuryUwU/hybrid-heaven-3ds)
- [Chase H.Q. II (Genesis)](https://github.com/MercuryUwU/chase-hq-2-3ds)
- [007 The World Is Not Enough (N64)](https://github.com/MercuryUwU/007-the-world-is-not-enough-3ds)
- [1080 Snowboarding (N64)](https://github.com/MercuryUwU/1080-snowboarding-3ds)
- [Super Robot Taisen 64 (N64)](https://github.com/MercuryUwU/super-robot-taisen-64-3ds)
- [Final Fantasy (NES)](https://github.com/MercuryUwU/final-fantasy-3ds)
- [Sonic The Hedgehog (Genesis)](https://github.com/MercuryUwU/sonic-the-hedgehog-3ds)
- [Sonic The Hedgehog 2 (Genesis)](https://github.com/MercuryUwU/sonic-the-hedgehog-2-3ds)
- **Metroid Zero Mission (GBA)** ⬅ this repo
- [Metroid Fusion (GBA)](https://github.com/MercuryUwU/metroid-fusion-3ds)
- [Digimon Rumble Arena (PS1)](https://github.com/MercuryUwU/digimon-rumble-arena-3ds)

## Credits and licenses

- 3DS port and testing: [MercuryUwU](https://github.com/MercuryUwU)
- [metroid-zm-recomp](https://github.com/kalasyan/metroid-zm-recomp) by kalasyan (port layer, GPL-3.0)
- [metroidret/mzm](https://github.com/metroidret/mzm) decompilation (MIT)
- Software PPU from [Project Picori](https://github.com/999sian/tmc)
- [devkitPro](https://github.com/devkitPro), libctru and citro2d
- Icon and banner: original artwork made for this project

License: GPL-3.0 (see LICENSE), following metroid-zm-recomp's port layer. The decompilation is MIT. Other licenses are in [licenses](licenses).

Metroid Zero Mission is a trademark of its owners. This is a free fan project, not made, approved or supported by the game's publishers. Please don't ask for ROMs or share them.
