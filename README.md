# MercuryGX2

A Sega Saturn emulator for the Nintendo Wii U, running natively under Aroma.

MercuryGX2 is built on the Yabause core with the Seta GX SH-2 recompiler,
ported to PowerPC and the Wii U's own graphics (GX2). The Saturn's VDP2
background layers are drawn by the Wii U GPU, and the emulator spreads its
work over all three CPU cores: the SH-2 CPUs on one, sound (SCSP + 68000) on
another, video preparation on the third.

> **Status: early, experimental (v0.6.0).** Many games run at full speed on a
> real Wii U, others are still slow or show glitches. See
> [Game status](#game-status) and [Known issues](#known-issues).

## What you need

- A Wii U with the [Aroma](https://aroma.foryour.cafe/) environment.
- Your own Saturn BIOS files. MercuryGX2 does not include any BIOS or games.
- Your games as `.cue` + `.bin` disc images (`BINARY` tracks: MODE1/2352,
  MODE2/2352, AUDIO, MODE1/2048), `.chd` (chdman CD images) or `.iso` (one
  data track; no CD music).

## Installing

1. Copy `MercuryGX2.wuhb` to `sd:/wiiu/apps/`.
2. Copy your BIOS files to `sd:/mercurygx2/bios/` with these names:

   | Region | File name |
   | --- | --- |
   | Japan | `saturn_bios_J.bin` |
   | North America | `saturn_bios_U.bin` |
   | Europe | `saturn_bios_E.bin` |

   You only need the regions of the games you play. By default the region is
   chosen per game: the region in the file name first (for example
   *(USA)*, *(Europe)*, *(Japan)*), then USA, Japan, Europe, among the
   regions the disc accepts and the BIOS files you have.
3. Put your games anywhere on the SD card, for example
   `sd:/mercurygx2/games/<game>/<game>.cue`. Subfolders are searched.
   Games can also be on a FAT32 USB drive in either port (connected before
   starting MercuryGX2, MBR or no partition table, 512-byte sectors): choose
   **USB drive** or **USB drive 2** in the games folder screen. Saves, covers and settings stay
   on the SD card.
4. Start MercuryGX2 from the Wii U menu. On the first run it asks for the
   games folder; you can change it later in **Settings**.

**Covers:** in **Settings → Game covers**, press **A** to download the
missing covers from the internet (libretro-thumbnails project), matched by
the `.cue` file name (Redump names work best; letter case and extra region
tags are tolerated). You can also put your own PNG
or JPEG named like the `.cue` file (or the product code, for example
`T-10627G.png`) in `sd:/mercurygx2/covers/`.

**Saves:** each game has its own Saturn backup memory in
`sd:/mercurygx2/saves/<game>.bkr`. On a game's first start it is a copy of
the shared `backup.bin` used before 0.6.0. Games that do not use a RAM
cartridge also get a 4 Mbit backup memory cartridge (`<game>.bcr`).

**Multi-disc games:** put an `.m3u` playlist (one disc file per line) next
to the discs. The game shows once in the list, starts from disc 1 and keeps
one save for all its discs. Choose **Disc** in the pause screen to change
discs.

## Using it

The game list has three views (carousel, grid, list); **X** switches between
them, **A** starts a game, **−** opens Settings, **+** exits. The touch screen
works in the menus.

**Settings**

- **Game screen**: TV or GamePad. The game picture *and sound* go only to the
  screen you choose; the other one stays dark.
- **BIOS region**: Automatic (from the file name and the disc), Japan, North
  America or Europe.
- **Picture shape**: 4:3 (the Saturn's) or 16:9 (the picture stretched over
  the whole screen). Also in the pause screen.
- **Frameskip**: Off, up to 1 frame, up to 2 frames.
- **Controller**: the Wii U button for each Saturn button (see Controls).
- **FPS counter** (off by default): frames per second in the top-left corner
  of the game picture.
- **Touch screen** (on by default): Off ignores the GamePad touch screen
  during games, so an accidental touch does not pause.
- **Games folder**: on the SD card or a FAT32 USB drive.
- **Game covers**: download the missing covers.
- **Clean names** (on by default): shows *Sega Rally (USA)* as *Sega Rally*;
  disc numbers such as *(Disc 2)* stay.
- **Updates**: **A** looks for a newer release on this GitHub page, **A**
  again downloads it and **A** once more installs it and restarts the app. A
  quiet check also runs a few seconds after the menu opens and shows a notice
  when there is a new version.
- **Write diagnostic log** (off by default): writes
  `sd:/mercurygx2/logs/diagnostic.log` for bug reports.

**In a game**, press **−** or touch the GamePad screen to pause (**L3 + R3**
also works; the touch can be turned off in Settings). From the pause screen you can resume (**B** or **−**), change the
screen, frameskip, controller layout or disc (multi-disc games), or go back
to the list.

**Controls** (GamePad or Pro Controller 1), by default:

| Saturn | Wii U |
| --- | --- |
| D-pad | D-pad |
| A / B / C | A / B / ZR |
| X / Y / Z | X / Y / ZL |
| L / R | L / R |
| Start | + |

In **Settings → Controller** (or Controller in the pause screen), select a
Saturn button, press **A**, then press the Wii U button you want for it;
**Y** restores the defaults. Giving a button that another Saturn button had
swaps the two. The layout is saved.

The **left stick** works as the D-pad, except in games made for the Saturn
3D Control Pad (NiGHTS into Dreams, Sonic Jam, Daytona USA CCE, The House
of the Dead, ...): there it is the 3D Control Pad's analog stick, and L and
R are its analog triggers. The disc says which controllers it supports.

RAM cartridges (1 MiB / 4 MiB) are selected automatically for the games that
need them.

## Game status

Tested on a real Wii U (no frameskip):

| Game | Status |
| --- | --- |
| Battle Garegga | Full speed |
| DoDonPachi | Full speed |
| Magical Night Dreams: Cotton 2 | Full speed |
| Magical Night Dreams: Cotton Boomerang | Good; some high-resolution screens slower |
| Dezaemon 2 | Full speed |
| Layer Section | Full speed |
| Marvel Super Heroes vs. Street Fighter (4 MiB cart) | Good; fights around 55 fps |
| Radiant Silvergun | Good; some intro scenes slower |
| Sonic Jam | Good |
| Guardian Heroes | Full speed |
| Resident Evil | Full speed |
| Rayman | Full speed |
| Saturn Bomberman | Full speed |
| Panzer Dragoon II Zwei | Good; 3D scenes a little below full speed |
| Panzer Dragoon | Good; a little below full speed in 3D |
| Sega Rally Championship | Playable; below full speed in races |
| NiGHTS into Dreams... | Playable; around 47 fps |
| Daytona USA: Championship Circuit Edition | Good; races around 57 fps |
| Die Hard Arcade | Playable; around 50 fps |
| Fighters Megamix | Good; almost full speed |
| The House of the Dead | Full speed |
| Astal | Runs |
| Mortal Kombat Trilogy | Good |
| Gex | Good |
| Deep Fear | Good |
| Mr. Bones | Runs |
| Sexy Parodius | Good |
| X-Men: Children of the Atom | Good |
| X-Men vs. Street Fighter | Good |
| Vampire Savior | Good |
| Pandemonium! | Full speed |
| Tomb Raider | Good |
| Clockwork Knight 2 | Good |
| Burning Rangers | Playable; around 40–45 fps in play |

Other games are untested. Reports are welcome: turn on the diagnostic log,
play until the problem shows, and attach `logs/diagnostic.log`.

Not done yet: save states, managing saves from the menu, a second player.

## Known issues

- **Marvel Super Heroes vs. Street Fighter:** fights run at about 55 fps
  (the emulated main SH-2 and the SCU DSP fill one Wii U core).
- **Burning Rangers:** about 40–45 fps in play; the two emulated SH-2 CPUs
  fill one Wii U core.
- **3D games (Sega Rally, Panzer Dragoon, NiGHTS):** the emulated SH-2 CPUs
  or the VDP1 drawing are the limit; below full speed the game itself runs
  slower (no frame skipping by default).
- **`.iso` images** have no CD music: games that wait for their music can
  stop (Rayman stays on its first logo). Use `.cue` + `.bin` or `.chd`.
- **16:9** stretches the 4:3 picture; Saturn games have no wider view.
- **USB drive:** FAT32 only, connected before starting MercuryGX2; needs
  Aroma's Mocha (part of Aroma).
- **Sega Rally dust / Daytona scenery:** drawn as on the Saturn (mesh dots;
  original draw distance), not bugs.

## Building

You need devkitPro with devkitPPC, wut (built with wut 1.9.1) and
wuhbtool, Python 3, the CafeGLSL shader compiler with the two patches in
`tools/cafeglsl` (see its README), which turns the VDP2 shaders into Wii U
GPU programs, and libfat and libmocha for the USB drive, built from the
sources and patches listed in `third_party/usb-libraries` and installed in
`$WUT_ROOT/usr` (`lib/libfat.a`, `lib/libmocha.a` and their headers).

```sh
export DEVKITPRO=/opt/devkitpro
make release CAFEGLSL=/path/to/glslcompiler
```

This builds `build-wiiu-release/MercuryGX2.wuhb` with the options of the
release (`RELEASE_OPTIONS` at the end of the `Makefile`).

## License and credits

MercuryGX2 is free software under the GNU General Public License version 2
(see `LICENSE`). Third-party code keeps its own notices; see
`THIRD_PARTY_NOTICES.md`.

- **Yabause** (Guillaume Duhamel, Theo Berkau, Fabien Coulon and
  contributors): the Saturn core.
- **Seta GX** (fadedled): the SH-2 recompiler for PowerPC.
- The menu was inspired by **WiiUStation** by cassiojsl. It is a new
  implementation; no code or artwork was copied.
- **stb_truetype** and **stb_image** by Sean Barrett (public domain / MIT).
- **Mbed TLS** and Mozilla's root certificates, for the cover and update downloads.
- The **libretro-common** CHD reader (RetroArch team, MIT), for `.chd` images.
- **libfat** (Michael Chisholm, Wii U fork by the wiiu-env team) and
  **libmocha** (wiiu-env, LGPL-3.0), for the USB drive.
- Covers from the **libretro-thumbnails** project.
- The menu text uses the Wii U's own system font; no font is shipped.
- wut and devkitPro.

Sega Saturn is a trademark of Sega. This project is not affiliated with Sega
or Nintendo.
