# MercuryGX2

A Sega Saturn emulator for the Nintendo Wii U, running natively under Aroma.

MercuryGX2 is built on the Yabause core with the Seta GX SH-2 recompiler,
ported to PowerPC and the Wii U's own graphics (GX2). The Saturn's VDP2
background layers are drawn by the Wii U GPU, and the emulator spreads its
work over all three CPU cores: the SH-2 CPUs on one, sound (SCSP + 68000) on
another, video preparation on the third.

> **Status: early, experimental (v0.3.0).** Many games run at full speed on a
> real Wii U, others are still slow or show glitches. See
> [Game status](#game-status) and [Known issues](#known-issues).

## What you need

- A Wii U with the [Aroma](https://aroma.foryour.cafe/) environment.
- Your own Saturn BIOS files. MercuryGX2 does not include any BIOS or games.
- Your games as `.cue` + `.bin` disc images (one data track `BINARY` 2352).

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
4. Start MercuryGX2 from the Wii U menu. On the first run it asks for the
   games folder; you can change it later in **Settings**.

**Covers:** in **Settings → Game covers**, press **A** to download the
missing covers from the internet (libretro-thumbnails project), matched by
the `.cue` file name (Redump names work best; letter case and extra region
tags are tolerated). You can also put your own PNG
or JPEG named like the `.cue` file (or the product code, for example
`T-10627G.png`) in `sd:/mercurygx2/covers/`.

**Saves:** the Saturn's internal backup memory (where games save) is kept in
`sd:/mercurygx2/saves/backup.bin`.

## Using it

The game list has three views (carousel, grid, list); **X** switches between
them, **A** starts a game, **−** opens Settings, **+** exits. The touch screen
works in the menus.

**Settings**

- **Game screen**: TV or GamePad. The game picture *and sound* go only to the
  screen you choose; the other one stays dark.
- **BIOS region**: Automatic (from the file name and the disc), Japan, North
  America or Europe.
- **Frameskip**: Off, up to 1 frame, up to 2 frames.
- **FPS counter** (off by default): frames per second in the top-left corner
  of the game picture.
- **Touch screen** (on by default): Off ignores the GamePad touch screen
  during games, so an accidental touch does not pause.
- **Games folder**.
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
screen or frameskip, or go back to the list.

**Controls** (GamePad or Pro Controller 1):

| Saturn | Wii U |
| --- | --- |
| D-pad | D-pad |
| A / B / C | A / B / ZR |
| X / Y / Z | X / Y / ZL |
| L / R | L / R |
| Start | + |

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
| Marvel Super Heroes vs. Street Fighter (4 MiB cart) | Good; occasional sprite glitches, see Known issues |
| Radiant Silvergun | Good; some intro scenes slower |
| Sonic Jam | Good |
| Guardian Heroes | Full speed |
| Resident Evil | Full speed |
| Rayman | Good; some sound effects missing (coins) |
| Saturn Bomberman | Full speed |
| Panzer Dragoon II Zwei | Good; menu at 30 fps, 3D scenes a little below full speed |
| Panzer Dragoon | Good; a little below full speed in 3D |
| Sega Rally Championship | Playable; below full speed in races |
| NiGHTS into Dreams... | Playable; slow (around 40 fps) |
| Daytona USA: Championship Circuit Edition | Slow: menu at 30 fps, races around 40 fps |

Other games are untested. Reports are welcome: turn on the diagnostic log,
play until the problem shows, and attach `logs/diagnostic.log`.

Not done yet: save states, managing saves from the menu, input remapping,
a second player.

## Known issues

- **Marvel Super Heroes vs. Street Fighter:** occasional missing sprite
  pieces and, after long sessions, a crash ("Seta error 5"). The SCU DSP
  writes past its usual output and overwrites the game's VDP1 command queue
  pointer; the cause is still being investigated.
- **3D games (Daytona USA, Sega Rally, Panzer Dragoon):** the VDP1 drawing on
  the third CPU core is the limit; below full speed the game itself runs
  slower (no frame skipping by default).
- **Daytona USA and Panzer Dragoon II menus:** 30 fps (four high-resolution
  background layers on the GPU).
- **NiGHTS into Dreams...:** limited by the two emulated SH-2 CPUs.
- **Rayman:** the coin pickup sound is not heard.
- **Sega Rally dust / Daytona scenery:** drawn as on the Saturn (mesh dots;
  original draw distance), not bugs.

## Building

You need devkitPro with devkitPPC, wut (built with wut 1.9.1) and
wuhbtool, Python 3, and the CafeGLSL shader compiler with the two patches in
`tools/cafeglsl` (see its README), which turns the VDP2 shaders into Wii U
GPU programs.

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
- Covers from the **libretro-thumbnails** project.
- The menu text uses the Wii U's own system font; no font is shipped.
- wut and devkitPro.

Sega Saturn is a trademark of Sega. This project is not affiliated with Sega
or Nintendo.
