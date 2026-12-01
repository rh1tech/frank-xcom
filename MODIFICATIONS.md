# Changes to the vendored code

`openxcom/` is OpenXcom (GPL-3.0) at commit `4a4bae5f` (see `openxcom/UPSTREAM`).
Every change is inside `#ifdef FRANK_XCOM` (or `#ifndef`), so the upstream
code is still there beside it; `FRANK_XCOM_TRACE` marks debugging traces only.
`third_party/` holds yaml-cpp 0.8.0 (unchanged) and SDL_gfx (one file changed).

## Memory: 8 MB of PSRAM

| File | Change | Why |
|---|---|---|
| `Mod/Mod.cpp`, `Mod/Mod.h` | Full-screen pictures (GEOGRAPH, UFOGRAPH) and unit sprite sets are registered at load and read when first asked for; pictures and sets are written to the flash store and drawn from there; modResources' changes made as each picture is read; TFTD's palette copied before it is changed | All pictures decoded at start took more than the 8 MB |
| `Mod/MapDataSet.cpp` | A battle's terrain sprites from the flash store | ~0.5 MB a battle |
| `Engine/Font.cpp` | No Chinese, Japanese or Korean glyph sheets | Up to 1.7 MB each |
| `Engine/Sound.h`, `Engine/SoundSet.h` | Accessors for the samples (moved to the flash store) | ~1 MB of sounds |
| `Engine/Surface.cpp`, `Engine/Surface.h` | `frankUseBuffer` (pixels somewhere else: the flash, the frame buffer); one surface's pixels in SRAM on request; row spans for blitNShade | The flash store, SRAM for what is drawn every frame |
| `Mod/SoldierNamePool.*` | Name lists in one buffer | ~0.45 MB as separate strings |
| `Engine/Language.*` | Strings packed in one sorted buffer | ~120 bytes of overhead per string |
| `Savegame/Tile.h`, `SavedBattleGame.*` | Tile fields in the sizes their values need; the tiles in blocks of 512 (40 KB), not one allocation each | 200 bytes x up to 14400 tiles; one block of 1.2 MB (a TFTD port) was more than the heap had in one piece |
| `Savegame/SavedGame.cpp`, `SavedBattleGame.*` | The save written as it is made, straight into the file (`src/port/yaml_stream.h`), renamed into place | The whole save as one YAML tree took 3 MB at a battle's start |
| `Engine/FlcPlayer.cpp` | Videos over 1 MB are skipped | The player reads a whole video into memory (TFTD's run to 12 MB) |

## Speed

| File | Change |
|---|---|
| `Engine/Screen.cpp` | The game draws straight into the frame buffer (no copy, 64 KB of SRAM less) |
| `Geoscape/Globe.*` | Shading and projection in single precision (no double FPU); the visible polygons projected into one array in SRAM; the land and ocean cached while the view stays, the shading too while the sun has not moved by a game minute or so; the shading split by rows between both cores, its noise and the zoom's textures in SRAM; the land split between the cores; the layers drawn every frame in SRAM; the points' sines and cosines kept in 16 bits; `pointBack`, `polarToCart` and the radar circles in single precision; the markers drawn straight onto the screen (no layer of their own: its SRAM went to the borders and names); the names written once and kept; `getPolygonFromLonLat` (`insideLand`) on the same single-precision table |
| `Geoscape/GeoscapeState.cpp` | The globe in SRAM; the background (drawn once) blitted from its rows' spans, not under the globe's own pixels; the side line taken into the sidebar; up to an hour a step, the 5-second steps run 8 ms a frame, not all of a tick's in one frame |
| `Engine/Adlib/fmopl.cpp` | The level and sine tables (96 KB in the PSRAM, two reads for every operator of every sample) replaced by 2 KB in SRAM giving the same values; the update in SRAM. The music took half of core 1, now a quarter |
| `Battlescape/Map.*`, `Battlescape/BattlescapeState.cpp`, `Battlescape/Camera.cpp`, `Mod/MapData.cpp`, `Engine/SurfaceSet.cpp`, `Savegame/Tile.cpp` | The map and the icons in SRAM; the hot drawing code in SRAM; the tiles' animation on core 1 after the redraw; the map drawn and blitted only above the icons (they have no transparent pixel) |
| `Engine/Surface.cpp` | blitNShade for 8-bit surfaces: four pixels at a time, only each row's non-transparent span, the shades from tables; `frankFreeze`: a surface drawn once blitted from its rows' spans |
| `Engine/SurfaceSet.cpp`, `src/sdl/fsdl.c` | A set's frames on one palette get it once, not compared frame by frame (thousands of 1 KB palettes on every new window) |
| `Engine/Logger.h` | On the card only the warnings and errors (every line opened, wrote and closed the file: milliseconds in the middle of play); all of it on the console |
| `third_party/SDL_gfx/SDL_gfxPrimitives.c` | texturedPolygon (the globe's land): texels copied directly, a 32-bit division, an insertion sort |
| `Engine/Zoom.cpp` | No scalers built (the 320x200 picture is shown as it is) |

## The platform

| File | Change |
|---|---|
| `Engine/CrossPlatform.cpp` | No pwd.h, execinfo.h, dlfcn.h (newlib on bare metal) |
| `Engine/RNG.cpp`, `src/port/main.cpp` | The generator seeded from the chip's randomness (upstream: time(0), 0 here: a xorshift at 0 stays 0, every roll the same); a seed of 0 from a save ignored |
| `Engine/Logger.h` | The log on the console too (and see above) |
| `Engine/Game.cpp`, `Engine/Game.h` | The console's requests carried out at the top of the loop; the state stack readable; frame timing |
| `src/port/main.cpp` | `Options::FPS` 0: the flip waits for the blank, OpenXcom's own limiter (whole milliseconds, 17 for 16.7) beside it dropped frames |

## The firmware's own screens (not OpenXcom's code)

| File | What |
|---|---|
| `src/port/xui.h`, `xui_draw.cpp`, `xui_pages.cpp` | X-COM-style screens drawn without the engine: the game's PALETTES.DAT, BACKPALS.DAT and BACK01.SCR, OpenXcom's FontBig/FontSmall, and Window, TextButton, Text, TextList's selector and Cursor drawn as OpenXcom draws them |
| `src/port/xui_screens.cpp` | The welcome screen and the game selection at boot (mouse and keys; the last game preselected; Start at boot), the F12 settings window over any screen (Audio, Controls, Display, System, Save, Quit to games) |
| `src/port/xcfg.c` | `frank-xcom.ini` at the card's root: clocks (with frank-idtech1's fall-back to the build's), picture shift, keyboard layout, mouse speed, volume, stereo, output, the game started at boot |
| `tools/xui_preview/` | The screens drawn on the Mac from the games' files, to PNG |
| `src/sdl/fsdl.c` | `FSDL_KeyHook`: F12 kept from the game |
