# FRANK X-COM

Official page: **[frank.rh1.tech](https://frank.rh1.tech/)** — hub for all FRANK boards and firmware.

[OpenXcom](https://openxcom.org) — the open-source engine of **UFO: Enemy Unknown** (X-COM: UFO Defense) and
**X-COM: Terror From the Deep** — ported to the Raspberry Pi Pico 2's RP2350 on the FRANK boards: HDMI picture and
sound, SD card, USB keyboard and mouse, 8 MB of PSRAM. Both games are in the one firmware: a welcome screen, then a
game selection, and the chosen one loads. Bring your own copy of the games' files.

## Screenshots

| Welcome | Game selection | Loading |
|:---:|:---:|:---:|
| ![Welcome](screenshots/welcome.png) | ![Game selection](screenshots/select.png) | ![Loading](screenshots/loading.png) |
| **Geoscape: UFO** | **Geoscape: TFTD** | **Settings (F12)** |
| ![UFO geoscape](screenshots/geoscape_ufo.png) | ![TFTD geoscape](screenshots/geoscape_tftd.png) | ![Settings](screenshots/settings.png) |
| **Battlescape: UFO** | **Battlescape: TFTD** | **Base** |
| ![UFO battle](screenshots/battle_ufo.png) | ![TFTD battle](screenshots/battle_tftd.png) | ![Base](screenshots/base.png) |
| **The globe zoomed in** | **No card** | |
| ![Globe zoomed in](screenshots/globe_zoomed.png) | ![No card](screenshots/no_card.png) | |

## Features

- UFO: Enemy Unknown and Terror From the Deep, OpenXcom's full game: geoscape, bases, research, manufacture,
  interception, battlescape, saves; the game picked at boot, the last one preselected, or started by itself
- 320x200 at 60 frames a second on HDMI (640x480, 2x2), with the games' palettes; sound over HDMI (or an I2S DAC):
  the Adlib music (OpenXcom's OPL emulation) and the sound effects
- USB keyboard and mouse (through a hub for both), OpenXcom's own key bindings
- The games' sprites, pictures and sounds kept in the flash after their first use, so the 8 MB of PSRAM holds the
  game itself; saves on the SD card
- F12 settings window over any screen, in the games' own look; board settings in `frank-xcom.ini` on the card
- An X-COM-style error screen for a missing card or missing game files (and a card put in restarts the board)

## Frame rates

Measured on the board (FRANK M2, 504 MHz), by `tools/play.py` over the console:

| Screen | FPS |
|---|---|
| Menus, base view, Ufopaedia | 60 |
| Geoscape, the clock running, zoomed in | 60 |
| Globe turning (borders, names, radar circles drawn) | 60 (59 zoomed in) |
| Battlescape, standing, scrolling, next soldier | 60 |
| Campaign battle, debriefing | 60 |

At the fastest speeds of the clock (an hour or a day a step) the game catches up with itself between frames, and a
window that opens (a UFO detected) takes a frame or two.

## Supported Boards

The firmware is built on [frank-sdk](https://github.com/rh1tech/frank-sdk). Release builds:

| Board | Picture | Sound | Input | Notes |
|---|---|---|---|---|
| **FRANK M2** (Murmulator 2.0 pinout, RP2350B) | HDMI | HDMI, I2S DAC | USB (the board's own port) | PSRAM 8 MB, microSD |

The console (for the tests below) is on the UART (GPIO 0/1): the board's USB port is the host for the keyboard and
the mouse.

## SD Card

FAT32 or exFAT. One folder, `/xcom/`:

```
/xcom/common/      OpenXcom's data (openxcom/bin/common in this repository)
/xcom/standard/    OpenXcom's rulesets (openxcom/bin/standard)
/xcom/UFO/         UFO: Enemy Unknown: GEODATA GEOGRAPH MAPS ROUTES SOUND TERRAIN UFOGRAPH UFOINTRO UNITS
/xcom/TFTD/        Terror From the Deep: ANIMS FLOP_INT GEODATA GEOGRAPH MAPS ROUTES SOUND TERRAIN UFOGRAPH UNITS
/xcom/user/        options.cfg, the saves, openxcom.log (made by the game)
/frank-xcom.ini    the board's settings (made by the settings window)
```

One of the two games is enough. `tools/mksd.sh` makes the folder from the games' CD images or installed copies:

```
tools/mksd.sh OUT path/to/UFO.iso path/to/TFTD.iso     # then copy OUT/xcom to the card's root
```

The first start of each game takes a while longer: its sprites and pictures are copied to the flash as they are
first used.

## Controls

The mouse plays the game, as on the PC; the keys are OpenXcom's (Options > Controls in the game).

| Key | Action |
|---|---|
| **F12** | Settings window (in the game) |
| Mouse, Enter | The welcome screen's CONTINUE; the game selection's choice |
| Up / Down | Another game on the selection screen |

## Settings Window (F12)

F12 opens the settings window over any of the game's screens, in that game's look. Up/Down move, Enter or Right
opens a group, Left/Right change a value, Esc goes back and closes; the mouse clicks a group, a setting, either side
of a value; the right button goes back, the wheel changes a value. **Save** writes `frank-xcom.ini` and the game's
`options.cfg`.

| Group | Setting | Values |
|---|---|---|
| **Audio** | Master volume | 0-16, everything the board plays |
| | Music, Sound, Interface volume | 0-16, the game's own |
| | Output | Stereo, Swapped, Mono |
| | Device | HDMI, I2S (those the board has); I2S by default, the picture plain DVI unless the sound is on HDMI; Del held at power-on brings DVI back |
| **Controls** | Mouse speed | 1-8 (4: as the mouse reports) |
| | Invert Y | Off, On |
| | Keyboard | US, UK, German, French |
| **Display** | FPS counter | Off, On |
| | Shift X, Shift Y | -16..16, -20..20 pixels, for a TV that cuts the edges off |
| **System** | CPU | Build, 252, 378, 504 MHz (from the next start) |
| | PSRAM | Build, 84, 100, 133, 166 MHz (from the next start) |
| | Start at boot | This game starts by itself; a key or a click within 3 s shows the selection |
| **Save** | | Writes the settings to the card |
| **Quit to games** | | Back to the game selection (asks first) |

A CPU or PSRAM clock that doesn't work doesn't lock the board out: if the board doesn't reach the game selection
with it, the next start goes back to the build's clocks.

## Building

```
git clone --recursive https://github.com/rh1tech/frank-xcom
cd frank-xcom
./build.sh M2          # build-m2/m2_frank-xcom.uf2
./release.sh           # release/m2_frank-xcom_<version>.uf2
```

Needs the Raspberry Pi Pico SDK 2.x (`PICO_SDK_PATH`, default `~/pico/pico-sdk`), the Arm GNU toolchain and Ninja.

## Flashing

Hold BOOTSEL while plugging the board in and copy the `.uf2` to the RPI-RP2 drive, or with `picotool load -v -x`.
On the bench, `./flash.sh M2` sends `~BOOT~` over the console and loads it with picotool.

## Testing on the Board

`tools/play.py SCRIPT` plays the game over the console: keys, clicks, the console's own commands, HDMI captures and
frame rates, a summary in `build/play/<script>/`. The scripts in `tools/scripts/` play a campaign of each game to a
battle and back, measure every screen, and go through the welcome screen, the game selection and the settings
window. `~C help~` on the console lists its commands (`fps`, `where`, `save`, `load`, `master`, `prof`, ...).

## The Port

`openxcom/` is OpenXcom at commit `4a4bae5f`; every change is inside `#ifdef FRANK_XCOM` and listed in
[MODIFICATIONS.md](MODIFICATIONS.md). Under it:

- `src/sdl/`, `src/mixer/`: the part of SDL 1.2 and SDL_mixer OpenXcom uses, on frank-sdk's picture, sound and
  input
- `src/port/`: the firmware's main, the card's files for newlib, the flash store, the firmware's own screens (`xui*`)
  and settings (`xcfg.c`), the console's test harness
- `third_party/`: yaml-cpp, SDL_gfx

## License

GNU General Public License v3.0 or later: see [LICENSE](LICENSE). Copyright (c) 2026 Mikhail Matveev
<xtreme@rh1.tech>.

- [OpenXcom](https://github.com/OpenXcom/OpenXcom): GPL-3.0, (c) 2010-2026 OpenXcom developers; lodepng (zlib) with it
- [yaml-cpp](https://github.com/jbeder/yaml-cpp): MIT, (c) 2008-2015 Jesse Beder
- [SDL_gfx](https://www.ferzkopp.net/wordpress/2016/01/02/sdl_gfx-sdl2_gfx/): zlib, (c) Andreas Schiffler
- [frank-sdk](https://github.com/rh1tech/frank-sdk): MIT

UFO: Enemy Unknown and X-COM: Terror From the Deep are (c) 1994-1995 MicroProse; their files are not part of this
repository.
