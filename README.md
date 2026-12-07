<div align="center">

<img src="launcher/icon.jpg" alt="Angry Birds Seasons" width="160">

# abseasons_nx

**Angry Birds Seasons on Nintendo Switch**

An unofficial Nintendo Switch wrapper for the Android version of
**Angry Birds Seasons**.

[![Switch](https://img.shields.io/badge/Nintendo_Switch-Homebrew-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](#)
[![Version](https://img.shields.io/badge/Version-1.0.0-4C8BF5?style=for-the-badge)](#)
[![AArch32](https://img.shields.io/badge/AArch32-32--bit-6A1B9A?style=for-the-badge)](#)

</div>

---

## About

`abseasons_nx` is a native wrapper that runs the 32-bit ARM Android build of
**Angry Birds Seasons** on Nintendo Switch. It loads the game's own
`libAngryBirdsSeasonsFull.so` (Rovio's Fusion engine, Lua 5.1 and Box2D) and
recreates the Android, JNI, libc, audio, input and graphics services it
expects under Horizon OS. The program runs in AArch32 mode, like the game's
code, and is built on [android32](https://github.com/aks796/android32), the
runtime shared by the 32-bit ports, with devkitARM and libnx32.

This release targets **Angry Birds Seasons WebPit**
(`com.rovio.angrybirdsseasons.wp`, armeabi-v7a), a fan edition of Rovio's
Angry Birds Seasons 6.6.2 with its own online servers. It ships no game code and no game data: you supply the APK of
a copy you own, and the wrapper reads everything from it.

Rovio's own Angry Birds Seasons 6.6.2 (`com.rovio.angrybirdsseasons`) has the
same library and should run as well (not tested), without the edition's
extra episodes and online play. Other versions are not supported.

Additions over the Android version:

* Controller support for levels and menus, popups included, with one Joy-Con
  held sideways as well. The ring around the highlighted button follows the
  button's own shape.
* A hand cursor, and aiming with the stick for powers used at a spot.
* The shop works offline and everything in it is free, power-ups included.
  The game's offers and reminders to buy are not shown.
* Online, the game logs in by itself as a guest named after your Switch
  profile.

---

## Controls

**R** switches between the two control schemes in a level. In the menus, the
stick or D-Pad moves between buttons and the right stick brings out the hand
cursor. The touchscreen works as on a phone.

| Input | Level | Menus |
| --- | --- | --- |
| **Left Stick** | Pull back and aim | Move between buttons |
| **D-Pad** | Fine aim while pulling back; camera to slingshot or target | Move between buttons |
| **A** | Launch, use the bird's power | Press |
| **B** | Let go of the bird | Back |
| **Right Stick** | Move the camera; up/down zoom | Hand cursor |
| **L** | Camera: slingshot or target | Previous page |
| **R** | Switch control scheme | Next page |
| **ZL / ZR** | Zoom out / in | Previous / next page |
| **X (hold)** | Restart the level | |
| **Y** | The game's camera: follow the bird, or back to the slingshot | |
| **-** | The level's menu: power-ups, the Mighty Eagle and the power birds | |
| **+** | Pause, resume | Resume |

Cursor controls (Angry Birds Reloaded style), after **R** in a level:

| Input | Action |
| --- | --- |
| **Left Stick** | Move the hand |
| **A / ZL / ZR** | Touch (hold to drag) |
| **B** | Back |
| **L** | Hand to the middle |
| **+** | Show or hide the hand |
| **-** | Gyro pointing on or off |
| **D-Pad Up / Down** | Hand speed |
| **USB mouse** | Moves the hand, left button touches |

The left stick pulls the bird the way it points, as in Angry Birds Trilogy.
`aim = push` in `config.ini` makes it point where the bird will fly instead.
After a shot the camera goes back to the slingshot by itself, unless you moved
it yourself. For a power used at a spot, a hand comes out at the bird: move it
with the left stick and press **A** to use the power there.

On the episode page, **L / R** and **ZL / ZR** move to the season before or
after the highlighted one, and the stick moves along the strip. Holding the
stick moves faster the longer it is held. In the credits, the stick scrolls.

**-** opens the level's own menu, with its power-ups, the Mighty Eagle and the
power birds as buttons for the highlight. **-** or **B** closes it.

One Joy-Con held sideways works as well: its four buttons are A, B, X and Y,
SL and SR are L and R, its + or - pauses, and pressing the stick in zooms out.
It has no right stick or second +/- button, so the camera is moved with **L**
and **Y**, and the power-ups are opened from the touchscreen.

---

## Online

With the console online, the game reaches the edition's own server: the
date, the cloud settings and the Pig Challenge's leaderboards. It logs in by
itself as a guest, named after your Switch profile's nickname (up to 12
characters), which is your name on the leaderboards. The edition's Log In
button (its Spirit Account, whose service is down) and its side panel of web
links are hidden. `online = false` in `config.ini` keeps the game offline.

When the time server cannot be reached, the date comes from the console's
clock, so the advent calendars still open by date.

---

## Build

### Requirements

* Docker
* [android32](https://github.com/aks796/android32), the runtime shared by the
  32-bit ports, at `runtime/` (a git submodule: `git clone --recursive`)
* `ghcr.io/vita2hos/devcontainer/vita2hos` (devkitARM and libnx32) for the
  32-bit program
* `devkitpro/devkita64` for the launcher
* [libnx32](https://github.com/aks796/libnx32) 4.12.0 or newer, the 32-bit
  libnx. The build finds its `prefix/` next to this folder
  (`../libnx32/prefix`), or where `DCR_LIBNX32` says
* [mesa32](https://github.com/aks796/mesa32), Mesa and libdrm_nouveau: its
  `lib/` and `include/` copied into `portlibs32/`

libnx32 and mesa32 have prebuilt releases, which work as well as building them.

Compile the 32-bit program (`abseasons_nx.nsp`) and the launcher
(`launcher/abseasons_nx.nro`, which carries the program in its RomFS):

```bash
./build.sh
launcher/build.sh
```

Or build both and lay out the SD card in `SD_CARD/` and `SD_CARD.zip`:

```bash
tools/package_sd.sh
```

See `NOTES.md` for the porting notes.

---

## Running

Requirements: a Switch with Atmosphère and sphaira.

Create this folder on the SD card and put both files in it:

```text
sd:/switch/abseasons_nx/
├── abseasons_nx.nro
└── AngryBirdsSeasonsWebPit_6-6-2.apk
```

The APK's file name does not matter. The wrapper picks the APK that holds the
game's library and renames it `game.apk`. A newer APK copied in later takes
its place, and the old one is kept as `game.apk.previous`.

1. In sphaira: **Homebrew > Angry Birds Seasons > Install Forwarder**.
2. Launch the new **Angry Birds Seasons** icon on the HOME menu. The first
   launch installs the game program for that icon (an ExeFS override in
   `sd:/atmosphere/contents/`), restarts, and unpacks the game's library from
   the APK. It shows its progress on screen.

A 32-bit program cannot run as an NRO, since hbloader is 64-bit. The NRO is a
launcher that installs the game program for its forwarder's icon.

To update, replace `abseasons_nx.nro`. The game installs the newer build
itself and restarts. To undo, delete the `exefs.nsp` the launcher wrote.

### Files

```text
sd:/switch/abseasons_nx/
├── abseasons_nx.nro
├── game.apk
├── config.ini
├── pointer.cfg
├── libAngryBirdsSeasonsFull.so
├── classes.txt
├── ring_outlines.bin
├── data/
├── debug.log
└── crash.log
```

Settings live in `config.ini`, which is written on the first launch and
explains each option in place. Saves live in `data/files/`. The shape of the
highlight ring for each button is worked out once and kept in
`ring_outlines.bin`, which can be deleted at any time. Files in a `mods/`
folder replace the APK's `assets/` files of the same path.

`all_bird_wear = true` in `config.ini` puts every hat in the Bird Wear
journal. The save keeps only what was earned, so turning it off again leaves
the collection as it was.

---

## Status

Runs on hardware: menus, levels, controller and touchscreen input, audio,
the free shop and the edition's online play. Levels run at close to 60 fps.
The menus run slower, at about 35 fps: the game's own menu scripts take most
of each frame.

Rovio's store and ads are gone. `free_shop = false` in `config.ini` turns the
free shop off.

The wrapper is built for Angry Birds Seasons 6.6.2's library. With another
version the controller bridge turns itself off, and only the touchscreen and
the hand cursor work.

---

## Credits

**Angry Birds Seasons Nintendo Switch port**: aks796

**Angry Birds Seasons**: Rovio Entertainment

**Angry Birds Seasons WebPit** and its online server: the edition's authors

The 32-bit toolchain and libnx32 come from
[vita2hos](https://github.com/xerpi/vita2hos) by xerpi. The `.so` loader
derives from the open-source Switch loader work by Andy Nguyen
(TheOfficialFloW) and fgsfds. The controls follow Angry Birds Trilogy and the
Switch port of Angry Birds Reloaded.

Built with devkitPro, libnx, Mesa, miniz and the LZMA SDK. See `LICENSE`.

---

## Contributing

Bug reports and tested improvements are welcome. Include the build number,
steps to reproduce, and `debug.log`, `config.ini` and, if the game closed by
itself, `crash.log` from the game folder. For a problem with the controls,
set `log_lua = true` in `config.ini` first: the log then records each button
move and screen.

---

## Disclaimer

This is an unofficial fan project and is not affiliated with, sponsored by or
endorsed by Nintendo or Rovio Entertainment. Angry Birds and all related
characters and trademarks belong to Rovio Entertainment.

No game code or data is included. You need your own copy of the game's APK.
