# MercuryGX2

A Sega Saturn emulator for the Nintendo Wii U, running natively under Aroma.

MercuryGX2 is built on the Yabause core with the Seta GX SH-2 recompiler,
ported to PowerPC and the Wii U's own graphics (GX2). The Saturn's VDP2
background layers are drawn by the Wii U GPU, and the emulator spreads its
work over all three CPU cores: the SH-2 CPUs on one, sound (SCSP + 68000) on
another, video preparation on the third.

> **Status: early, experimental (v0.2.0).** Some games run at full speed on a
> real Wii U, others are still slow or show glitches. See
> [Game status](#game-status). Português: [abaixo](#português).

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
   read from each disc.
3. Put your games anywhere on the SD card, for example
   `sd:/mercurygx2/games/<game>/<game>.cue`. Subfolders are searched.
4. Start MercuryGX2 from the Wii U menu. On the first run it asks for the
   games folder; you can change it later in **Settings**.

**Covers:** in **Settings → Game covers**, press **A** to download the
missing covers from the internet (libretro-thumbnails project), matched by
the `.cue` file name (Redump names work best). You can also put your own PNG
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
- **BIOS region**: Automatic (from the disc), Japan, North America or Europe.
- **Frameskip**: Off, up to 1 frame, up to 2 frames.
- **Games folder**.
- **Game covers**: download the missing covers.
- **Write diagnostic log** (off by default): writes
  `sd:/mercurygx2/logs/diagnostic.log` for bug reports.

**In a game**, press **−** or touch the GamePad screen to pause (**L3 + R3**
also works). From the pause screen you can resume (**B** or **−**), change the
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
| Marvel Super Heroes vs. Street Fighter (4 MiB cart) | Good |
| Radiant Silvergun | Good; some intro scenes slower |
| Sonic Jam | Playable; slow game-select menu, hiccups in the Mega Drive games |

Other games are untested. Reports are welcome: turn on the diagnostic log,
play until the problem shows, and attach `logs/diagnostic.log`.

Not done yet: save states, managing saves from the menu, input remapping,
a second player.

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
- **Mbed TLS** and Mozilla's root certificates, for the cover downloads.
- Covers from the **libretro-thumbnails** project.
- The menu text uses the Wii U's own system font; no font is shipped.
- wut and devkitPro.

Sega Saturn is a trademark of Sega. This project is not affiliated with Sega
or Nintendo.

---

## Português

Emulador de Sega Saturn para Wii U, nativo no Aroma. Baseado no Yabause com
o recompilador SH-2 do Seta GX; o VDP2 é desenhado pela GPU do Wii U e o
trabalho é dividido entre os três núcleos.

**Estado: versão inicial e experimental (v0.2.0).** Alguns jogos rodam a 60
quadros no console; outros ainda ficam lentos ou com defeitos.

**Instalação**

1. Copie `MercuryGX2.wuhb` para `sd:/wiiu/apps/`.
2. Coloque suas BIOS em `sd:/mercurygx2/bios/`: `saturn_bios_J.bin`
   (Japão), `saturn_bios_U.bin` (América do Norte), `saturn_bios_E.bin`
   (Europa). O emulador não inclui BIOS nem jogos.
3. Coloque os jogos (`.cue` + `.bin`) em qualquer pasta do cartão SD, por
   exemplo `sd:/mercurygx2/games/`. As subpastas também são lidas.
4. Na primeira vez, o emulador pede a pasta dos jogos; ela pode ser trocada
   em **Configurações**.

**Capas:** em **Configurações → Capas dos jogos**, aperte **A** para baixar
da internet as capas que faltam (projeto libretro-thumbnails), pelo nome do
`.cue`. Também dá para colocar PNG ou JPEG com o nome do `.cue` (ou o código
do produto) em `sd:/mercurygx2/covers/`.

**Saves:** a memória interna do Saturn fica em
`sd:/mercurygx2/saves/backup.bin`.

**Uso**

- Na lista: **X** troca a visualização (carrossel, grade, lista), **A**
  inicia o jogo, **−** abre as configurações, **+** sai. A tela de toque
  funciona nos menus.
- Configurações: tela do jogo (TV ou GamePad; imagem e som vão só para a tela
  escolhida), região da BIOS (automática pelo disco ou fixa), frameskip, pasta
  dos jogos, capas e log de diagnóstico (desligado por padrão).
- No jogo, **−** ou um toque na tela do GamePad pausa (**L3 + R3** também).
- Controles: direcional, A/B/C = A/B/ZR, X/Y/Z = X/Y/ZL, L/R = L/R,
  Start = +.

Licença GPL versão 2. Créditos e avisos de terceiros acima e em
`THIRD_PARTY_NOTICES.md`.
