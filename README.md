<h1 align="center">RetroPico</h1>

<p align=center>
  <img src="https://github.com/retropico-dev/retropico/raw/dev/docs/pics/retropico-pic-01.jpg" width="50%" height="50%" alt="RetroPico !">
</p>

RetroPico is "yet another" RP2040 / RP2350 handheld device.

The whole project was done by myself, and I'm very proud of it. This includes familiarizing with microcontrollers, writing a cross platform framework for linux and the chosen one (rp2040), porting some emulators, designing a pcb and finally buying, designing and printing a 3d case for it.

The main goal was to make a cheap handheld capable of running a few 8 bit consoles on a homemade tiny device, which can be "easily" (with a few soldering skills) done at a reasonable price. Finally, it would be totally open source, of course. The cost of the device is currently ~40€ for the components (and shipping). Building instructions and documentation is in the work.

While a lot of work has been put into the emulated systems (60 fps, sram, save states, ...), the emulation is far from perfect: a few games won't run, more will have graphical glitches, but the fun is here.

- [Supported systems](#supported-systems)
- [How it works](#how-it-works)
- [Flash layout](#flash-layout)
- [SD card layout](#sd-card-layout)
- [Controls](#controls)
- [Building](#building)
- [Hardware](#hardware)

## Supported systems

Each system is its own emulator, written for the RP2040 / RP2350 and kept in its own repository
(`external/cores`). They all share the same C core API and front-end glue (`src/cores`).

| System | Core | RP2040 | RP2350 | Notes |
|---|---|:--:|:--:|---|
| NES / Famicom | [nespico](https://github.com/retropico-dev/retropico-nes) | ✓ | ✓ | common mappers |
| Game Boy / Game Boy Color | [gbpico](https://github.com/retropico-dev/retropico-gb) | ✓ | ✓ | MBC1/2/3 (+RTC)/5 |
| Master System / Game Gear | [smspico](https://github.com/retropico-dev/retropico-sms) | ✓ | ✓ | |
| Mega Drive / Genesis | [mdpico](https://github.com/retropico-dev/retropico-md) | ✓ | ✓ | |
| PC Engine / TurboGrafx-16 | [pcepico](https://github.com/retropico-dev/retropico-pce) | ✓ | ✓ | HuCard |
| Neo Geo Pocket / Color | [ngppico](https://github.com/retropico-dev/retropico-ngp) | ✓ | ✓ | needs the BIOS |
| Atari Lynx | [lynxpico](https://github.com/retropico-dev/retropico-lynx) | ✓ | ✓ | needs the boot ROM |
| Super Nintendo | [snespico](https://github.com/retropico-dev/retropico-snes) | some games | ✓ | Super FX, DSP-1, S-RTC, ... On the RP2040: games that fit in its memory (Super Mario World, Zelda: A Link to the Past, Donkey Kong Country...), no Super FX / S-DD1. Not tried on a board yet |
| Arcade: Capcom CPS1 / CPS1.5 | [cpspico](https://github.com/retropico-dev/retropico-cps1) | | ✓ | standalone core, `.cps` packs, see [Arcade](#arcade) |
| Arcade: Capcom CPS2 | [cpspico](https://github.com/retropico-dev/retropico-cps1) | | ✓ | standalone core `cp2.bin`, `.cp2` packs; needs 8 MB of PSRAM, see [Arcade](#arcade). Street Fighter Alpha at full speed, most games not tried on a board yet |
| Arcade: Toki (TAD 1989) | [tokipico](https://github.com/retropico-dev/retropico-toki) | | ✓ | standalone core, `.tok` pack, see [Arcade](#arcade) |
| Arcade: Konami 1989-1992 (Teenage Mutant Ninja Turtles, Turtles in Time, Sunset Riders, X-Men, The Simpsons, Parodius Da!...) | [konpico](https://github.com/retropico-dev/retropico-konami) | | ✓ | standalone core `kon.bin`, `.kon` packs, see [Arcade](#arcade), Sunset Riders at full speed (59.2 fps) |
| Arcade: Sega System 16 (Golden Axe, Altered Beast, Shinobi, E-SWAT, Fantasy Zone...) | [s16pico](https://github.com/retropico-dev/retropico-system16) | | ✓ | standalone core `s16.bin`, `.s16` packs, see [Arcade](#arcade) |
| Arcade: Sega System 18 (Alien Storm, Laser Ghost, Moonwalker, Shadow Dancer...) | [s18pico](https://github.com/retropico-dev/retropico-system18) | | ✓ | standalone core `s18.bin`, `.s18` packs, see [Arcade](#arcade) |
| Neo Geo | [neopico](https://github.com/retropico-dev/retropico-neogeo) | | ✓ | standalone core `neo.bin`, `.neo` packs; games over ~13 MB (Metal Slug) also need 8 MB of PSRAM, see [Arcade](#arcade) |

Each core's README lists what is emulated, the supported mappers / chips and the expected speed.

## How it works

The flash holds a small **bootloader**, the **UI** (rom browser) and **one firmware per system**, each
linked at its own flash offset. Only one of them runs at a time; switching is a reboot.

1. **Power on:** the bootloader reads the *config sector*, which names the system to start (`"NES"`,
   `"MD"`, ...), and jumps to that firmware. With no valid name, or an invalid firmware in that bank, it
   starts the UI. With a **direction key held at power-on**, it opens [its menu](#bootloader-menu).
2. **UI:** browse the SD card (`sd:/roms/<system>`), pick a game. The UI copies the rom into the flash
   file system (`flash:/rom/`, as one contiguous file), writes the system name in the config sector
   and reboots.
3. **Core:** the system firmware maps the rom straight from flash (XIP, no copy in RAM: RAM is kept for
   the emulator), loads its battery save and its save state from the SD card, and resumes the game where
   it was left. **START + SELECT** opens the in-game menu (state slots, auto load state, frameskip, fps,
   volume, reset); QUIT GAME there writes the save state and reboots into the UI.

**Favorites and recent games**: B in a game list makes a game a favorite, or not any more (yellow star). The system
menu (SELECT) starts with RECENT, the last 20 games played, and FAVORITES, up to 200 games, of all systems. They are
text files, a game per line: `sd:/saves/recent.txt` and `sd:/saves/favorites.txt`.

**Super Nintendo screen** (RP2350, 320x240 display): SCREEN = WIDE in the in-game menu stretches the 256 pixels to
the full width.

**Atari Lynx screen**: 320x204 (2x) on a 320x240 display. On a 240x240 one, 240x153 (the right proportions), or
240x204 with SCREEN = TALL in the in-game menu (less black, but everything is a third taller).

**Battery**: on boards that can read the battery voltage (see the pinout table), the UI header and the
in-game menu show its level, in 6 squares (LiPo voltages: about 4.07 V and more is full, under 3.55 V is empty).
The debug log has the same level in percent; it adds "usb" when USB is plugged in: the voltage is then the USB
supply's, and the level is shown full (the board can't see the battery behind it).
The RP2040-Plus measures the battery behind a diode: 300 mV are added to make up for it. To adjust it, charge the
battery fully, unplug USB and compare the voltage of the log with a multimeter's (or 4.1 V), then change
`PICO2D_BATTERY_DROP_MV` by the difference.

**Saves** (`sd:/saves/<system>/`): the battery save (`.srm`, the game's own save) and a save state of the
last session (`.sav`). The battery save is also written while playing, a few seconds after the game saved,
so switching the console off without quitting keeps it; the save state is written when quitting. A
"new game" (START in the UI) skips the save state once; AUTO LOAD STATE = OFF (UI settings or in-game
menu) always skips it. RESET GAME (in-game menu, press it twice) restarts the running game from power on: battery
saves and state slots are kept, but quitting then writes the new session's save state over the old one.
The in-game menu shows a small picture of the game for the selected state slot (a `.bmp` file next to the state;
not for the Super Nintendo on the RP2040, which has no memory left for it).

**PAL / NTSC:** Mega Drive and Super Nintendo games say it in their header; NES and Master System games go
by their file name (No-Intro / GoodTools region tags: `(Europe)`, `(France)`, `(Europe, Australia)`,
`(E)`, ... run at 50 Hz; `(USA, Europe)`, `(World)` at 60 Hz).

Keeping the rom in flash means games up to several MB run on a chip with 264 KB (RP2040) or 520 KB
(RP2350) of RAM.

**Arcade cores are standalone:** they are not in `retropico.uf2` but on the SD card
(`sd:/cores/<ext>.bin`). They share one flash bank, the *arcade bank*. When an arcade game is launched,
the UI writes the core matching the game's extension into that bank, then copies the game and reboots
as usual (config `"ARCADE"`). It only rewrites the sectors that differ, so launching another game of
the same core writes nothing. The bank's first sector (the one the bootloader checks) is erased first
and written last, so an interrupted update leaves an invalid bank, and the UI starts instead. A new
arcade core needs no change to retropico: build it for the arcade bank and name it after its game
files' extension.

## Flash layout

16 MB of flash is required. The banks come from [`src/bootloader/memmap_defines.ld`](src/bootloader/memmap_defines.ld)
(release, the default) or `memmap_defines_debug.ld` (`CMAKE_BUILD_TYPE=Debug`, banks of 384 KB to 1 MB), one linker
script per firmware (`memmap_<system>.ld`). Every bank is bounded: a firmware that outgrows it fails
to link. The FatFs offset is passed to libpico2d (`PICO2D_FLASH_OFFSET_FATFS`) by `CMakeLists.txt`.

| Release offset | Size | Content | Debug offset |
|---|---|---|---|
| `0x000000` | 192 KB | bootloader | `0x000000` |
| `0x030000` | 288 KB | UI | `0x030000` |
| `0x078000` | 224 KB | NES core | `0x0b0000` |
| `0x0b0000` | 192 KB | Game Boy core | `0x170000` |
| `0x0e0000` | 192 KB | Master System / Game Gear core | `0x1f0000` |
| `0x110000` | 384 KB | Mega Drive core | `0x270000` |
| `0x170000` | 384 KB | SNES core | `0x370000` |
| `0x1d0000` | 224 KB | PC Engine core | `0x470000` |
| `0x208000` | 256 KB | Neo Geo Pocket core | `0x4f0000` |
| `0x248000` | 192 KB | Lynx core | `0x570000` |
| `0x278000` | 384 KB | arcade bank: the standalone core of the current arcade game (RP2350 only) | `0x5d0000` |
| `0x2d8000` | 28 KB | free | `0x690000` |
| `0x2de000` | 4 KB | settings of the UI and the cores (volume, frameskip, last game...) | `0x69e000` |
| `0x2df000` | 4 KB | config sector (system to boot, CPU, SD card and LCD clocks) | `0x69f000` |
| `0x2e0000` | 13.1 MB | FatFs `flash:` (the current rom in `flash:/rom/`) | `0x6a0000` (9.4 MB) |

Switching between a release and a debug build moves `flash:`: it is formatted again (the rom is copied
again from the SD card). Relaunching the game already in `flash:/rom/` skips the copy (same name, size,
first and last 4 KB). A new system needs a bank in both layouts, a `memmap_<system>.ld`, an entry in
the bootloader's `coreImage()` (`src/bootloader/main.cpp`) and in the UI.

## SD card layout

FAT32 card:

```
roms/nes  roms/gb  roms/sms  roms/gg  roms/md  roms/snes  roms/pce  roms/ngp  roms/lynx  roms/arcade
saves/<system>      sram and save states, written by the cores (saves/arcade for the arcade games)
cores/cps.bin       arcade cores (RP2350): <build>/sdcard/cores/*.bin, picked by the game's extension
cores/tok.bin
bios/ngp.bin        Neo Geo Pocket Color BIOS
bios/lynxboot.img   Lynx boot ROM (512 bytes)
```

Console roms can also be zipped (`.zip`, deflate or stored, as made by any zip tool). The UI unzips
the rom straight into the flash while copying it (a 32 KB window in RAM, only during the copy), so
loading takes about as long as with the plain rom: the flash writes are the slow part. A zip holding
several files uses its biggest one (zips often carry a readme too). The rom keeps its own name in
flash, so its saves are the same as the unzipped rom's. Arcade packs are never zipped.

### Arcade

Arcade games go in `roms/arcade`. Each one needs its core in `cores/`, named after the game file's
extension. The build writes the cores to `<build>/sdcard/cores/`: copy that folder to the card. A
missing or wrong core is reported by the UI, and nothing is written to the flash.

The systems menu lists all the arcade games together, or those of one core: under ARCADE there is a line
for each core that has games on the card (found by the packs' extensions).

The pack tools name the file after the game (`Metal Slug - Super Vehicle-001.neo`), which is the name the UI
shows. `-o` gives another name, or the folder to write to. A game's saves are named after its pack: rename them
too (`saves/arcade`) if you rename a pack.

| Games | Core | Pack |
|---|---|---|
| Capcom CPS1 / CPS1.5 | `cores/cps.bin` | `.cps`, made on a PC from MAME zips with cpspico's [`tools/cps1pack.py`](https://github.com/retropico-dev/retropico-cps1/blob/main/tools/cps1pack.py) (`cps1pack.py ffight.zip`; QSound games also need `qsound.zip`) |
| Capcom CPS2 | `cores/cp2.bin` | `.cp2`, from MAME's zip and `qsound.zip` with cpspico's [`tools/cps2pack.py`](https://github.com/retropico-dev/retropico-cps1/blob/main/tools/cps2pack.py) (`cps2pack.py spf2t.zip qsound.zip`, needs numpy). One file in `roms/arcade`; as for the Neo Geo, a big one has a second part that stays on the SD card: loaded into PSRAM at start, or streamed (graphics only) |
| Toki | `cores/tok.bin` | `.tok`, from MAME's `toki.zip` with tokipico's [`tools/tokipack.py`](https://github.com/retropico-dev/retropico-toki/blob/main/tools/tokipack.py) (`tokipack.py toki.zip`) |
| Neo Geo | `cores/neo.bin` | `.neo`, from MAME's `neogeo.zip` (UniBIOS 4.0) and the game zip with neopico's [`tools/neopack.py`](https://github.com/retropico-dev/retropico-neogeo/blob/main/tools/neopack.py) (`neopack.py neogeo.zip mslug.zip`). Always one file in `roms/arcade`. A game bigger than `flash:` (Metal Slug: 22 MB, Metal Slug 2: 32 MB) has a second part (program, samples, the sprites that don't fit): only the first part is copied to `flash:`, the rest is loaded into PSRAM or streamed from the SD card while the game runs (needs PSRAM). Older packs with a separate `.nev` still work |
| Konami 1989-1992 | `cores/kon.bin` | `.kon`, made with konpico's [`tools/konpack.py`](https://github.com/retropico-dev/retropico-konami/blob/main/tools/konpack.py) from MAME's zip (`konpack.py xmen.zip`; the versions accepted are in its [GAMES.md](https://github.com/retropico-dev/retropico-konami/blob/main/GAMES.md)); the pack says which game it is |
| Sega System 16A / 16B, most games ([list](https://github.com/retropico-dev/retropico-system16/blob/main/GAMES.md)) | `cores/s16.bin` | `.s16`, from MAME's zip with s16pico's [`tools/s16pack.py`](https://github.com/retropico-dev/retropico-system16/blob/main/tools/s16pack.py) (`s16pack.py goldnaxe.zip`, needs numpy). Fantasy Zone II needs PSRAM |
| Sega System 18, all games ([list](https://github.com/retropico-dev/retropico-system18/blob/main/GAMES.md)) | `cores/s18.bin` | `.s18`, from MAME's zip with s18pico's [`tools/s18pack.py`](https://github.com/retropico-dev/retropico-system18/blob/main/tools/s18pack.py) (`s18pack.py shdancer.zip`, needs numpy). Desert Breaker needs PSRAM |

**Supported games**, per core:

| Core | Games |
|---|---|
| [Capcom CPS1 / CPS1.5](https://github.com/retropico-dev/retropico-cps1/blob/main/GAMES.md) | 34 games: Final Fight, Street Fighter II, Cadillacs and Dinosaurs, Ghouls'n Ghosts... |
| [Capcom CPS2](https://github.com/retropico-dev/retropico-cps1/blob/main/GAMES_CPS2.md) | 40 games: Super Puzzle Fighter II Turbo, Street Fighter Alpha 1 to 3, Alien vs. Predator, Marvel Vs. Capcom... |
| [Neo Geo](https://github.com/retropico-dev/retropico-neogeo/blob/main/GAMES.md) | 62 games without PSRAM, 60 more with it, plus homebrew: Metal Slug, Samurai Shodown, The King of Fighters '94 to '97... |
| [Konami](https://github.com/retropico-dev/retropico-konami/blob/main/GAMES.md) | Teenage Mutant Ninja Turtles, Turtles in Time, Sunset Riders, X-Men, The Simpsons, Parodius Da!, Punk Shot, Thunder Cross II, Lightning Fighters, Bells & Whistles |
| [Sega System 16](https://github.com/retropico-dev/retropico-system16/blob/main/GAMES.md) | 32 games: Golden Axe, Altered Beast, Shinobi, E-SWAT, Alien Syndrome, Fantasy Zone, Wonder Boy III... |
| [Sega System 18](https://github.com/retropico-dev/retropico-system18/blob/main/GAMES.md) | Shadow Dancer, Michael Jackson's Moonwalker |
| [Toki](https://github.com/retropico-dev/retropico-toki/blob/main/GAMES.md) | Toki |

The CPS1 and Neo Geo lists come from MAME's data: most of their games should work but haven't been tried.

A pack takes 2–13 MB of the `flash:` space; the first launch copies it there, which takes a while for the
big ones. In game: A = button 1, B = button 2, SELECT = coin, START = start. Toki shows its DIP
switch screen at power-on: press START. Neo Geo: A = A, B = B, SELECT = C, START = start.
CPS2: SELECT + A / B = buttons 3 / 4; in the 6 button games A / B = light punch / kick and SELECT + A / B = heavy
punch / kick; the coin goes in when SELECT is released.
System 16: SELECT + A / B = buttons 3 / 4 (Passing Shot); the coin goes in when SELECT is released.
System 18: SELECT + A = button 3 (Shadow Dancer's ninja magic); the coin goes in when SELECT is released.
Konami: SELECT + A = button 3 (X-Men's mutant power); the coin goes in when SELECT is released (in Teenage Mutant Ninja
Turtles it also starts the game).
The D-pad moves Laser Ghost's crosshair and Wally's pointer; the vertical games (Desert Breaker, Hammer Away) are shown upright.

PSRAM (Neo Geo games bigger than `flash:`, RP2350 only): 8 MB on QMI CS1. Its chip select is `RETROPICO_PSRAM_CS`
(default GP0; GP8, GP19 or GP47 also work); a board with `PICO_PSRAM` (e.g. Pimoroni Pico Plus 2)
uses libpico2d's `PICO_PSRAM_CS` (default GP47) instead.

## Controls

| Buttons | Action |
|---|---|
| **UI:** D-pad | browse (LEFT / RIGHT: a page) |
| **UI:** A | play the game, resuming the last session |
| **UI:** START | new game: play it without resuming the last session |
| **UI:** SELECT | systems menu (under ARCADE: the games of one arcade core only) |
| **In game:** D-pad, A, B, SELECT, START | the console's pad (each core maps them to its system) |
| **In game:** START + SELECT | save and quit to the UI |
| VOL+ / VOL- | volume (a bar shows it at the top of the game picture) |
| UP, DOWN, LEFT or RIGHT held at power-on | [bootloader menu](#bootloader-menu) |

## Bootloader menu

Hold a direction key at power-on, or pick BOOTLOADER MENU in the UI settings. In builds with
`PICO_DEBUG_UART`, the arrow keys of the serial console work too, for a second after power-on.

| Item | |
|---|---|
| RESUME | start the last game |
| UI | start the UI, whatever the last game is |
| MOUNT SDCARD | the SD card becomes a USB drive on the computer (USB full speed: 1 MB/s at most) |
| SDCARD MAX SPEED | reads the card faster and faster, up to the first error, and saves the best clock |
| OVERCLOCK MAX SPEED | tests the CPU, RAM, flash and PSRAM faster and faster, then the best clock for a minute, and saves it |
| LCD MAX SPEED | shows a moving picture with test patterns faster and faster: you say if it is perfect (A) or not (B, or no answer for 20 seconds), and the fastest perfect clock is saved |
| BOOTLOADER | the chip's USB bootloader (BOOTSEL), to flash a new `retropico.uf2` |
| FORMAT FLASH | formats `flash:` (the copied game and the UI settings) |

The bootloader runs at the chip's stock clock and voltage, so it always works, even after saving a clock
that turns out to be unstable: open the menu and press SELECT in OVERCLOCK MAX SPEED to go back to the
default. The tests run at the clocks of the games (1.30 V above the stock clock), one reboot per clock:
a crash only ends the test (the watchdog reboots after 8 seconds), and nothing is saved before the end.
A minute can't prove a clock stable for hours: if a game crashes later, go back to the default.

| | Default | Clocks tried (MHz, exact from the 12 MHz crystal) |
|---|---|---|
| RP2350 | 360 | 252, 300, 324, 336, 360, 372, 384, 396 |
| RP2040 | 280 | 200, 240, 252, 264, 276, 280, 288, 300 |

The LCD and SD card clocks are divided from the CPU clock: run their tests again after changing it.

In `PICO_DEBUG_USB` builds the bootloader has no console: use the buttons.

## Building

The [pico-sdk](https://github.com/raspberrypi/pico-sdk) is fetched by CMake if `PICO_SDK_PATH` is not
set. Clone with the submodules (`git clone --recursive`, or `git submodule update --init --recursive`).

**Device** (the default board is the Waveshare RP2040-Plus 16 MB):

```
cmake -S . -B build -DPICO_USE_BOOTLOADER=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

`build/retropico.uf2` contains the bootloader, the UI and every core but the arcade ones at their
offsets (merged by `src/bootloader/uf2tool.py`): copy it to the board in BOOTSEL mode. For an RP2350,
set `-DPICO_BOARD=<your 16 MB RP2350 board>` (the RP2350 [pinout](#pinout) is then used); the arcade
cores are then built too, in `build/sdcard/cores/` (see [Arcade](#arcade)).

| Option | Default | |
|---|---|---|
| `PICO_USE_BOOTLOADER` | OFF | build the bootloader and the merged `retropico.uf2` (needed on the device) |
| `PICO_BOARD` | `waveshare_rp2040_plus_16mb` | pico-sdk board |
| `PICO_DEBUG_UART` / `PICO_DEBUG_USB` | OFF | stdio for logs |
| `PICO_PSRAM` | OFF | PSRAM support |
| `PICO_DISPLAY_WIDTH` / `PICO_DISPLAY_HEIGHT` | 240 / 240 | LCD size: 240x240, or 320x240 (`-DPICO_DISPLAY_WIDTH=320`, a 240x320 ST7789 in landscape). The UI uses the whole screen; each core centres its picture (Genesis, SNES, PC Engine, Neo Geo, CPS1, the Konami games, System 16, System 18 and Toki show their full width instead of a 240 crop) |
| `PICO_DISPLAY_ROTATION` | 0 (90 when wider than tall) | LCD rotation; use 270 if a 320x240 picture is upside down |

The pins come from libpico2d: `PICO2D_PINOUT` picks the [pinout](#pinout) (`rp2040` or `rp2350`, by
default from the chip), and any single pin can be changed with `-DGPIO_PIN_<NAME>=<gpio>` (`-1` = not
connected), for example `-DGPIO_PIN_LCD_BL=13`. The bootloader uses the same pins.

**Release package:** `cmake --build build --target release` builds everything, then writes
`build/release/retropico-<version>-<chip>-<board>-<display>.zip`: `retropico.uf2`, plus an `sdcard`
folder to copy to the card (empty `roms/<system>`, `saves/<system>` and `bios` folders, and `cores`
with the arcade cores on RP2350) and a short `README.txt`. The version is `git describe` of the
sources. The GitHub workflow `.github/workflows/release.yml` builds it for an RP2040 board
(Waveshare RP2040-Plus 16 MB, 240x240) and an RP2350 board (Pimoroni Pico Plus 2, 320x240): run it from
the Actions tab, or push a `v*` tag to publish a GitHub release with both zips. Private core
repositories need a `SUBMODULES_TOKEN` secret (a token that can read them).

**Linux** (SDL2, for development):

```
cmake -S . -B build-linux -DPLATFORM_LINUX=ON
cmake --build build-linux -j
```

It builds the UI and the cores as Linux programs. The flash file system is the image `flash.raw` and
the SD card the image `sd.img` (FAT, created in the working directory if missing). Pick a game in
`retropico-ui`, then run the system's program (`retropico-md`, ...) from the same directory: it plays the
game the UI copied to `flash.raw`. Keys: arrows, keypad `1` / `2` (A / B), keypad `4` / `5` (START /
SELECT), keypad `+` / `-` (volume).

I use [JetBrains CLion](https://www.jetbrains.com/clion/) IDE for all my open sources projects, thanks for the support !

## Hardware

### Pinout

The LCD (ST7789, SPI driven by PIO), the SD card (SPI driven by PIO) and the amplifier (I2S) can use
any free GPIOs, except that I2S LRCLK must be BCLK + 1. Buttons are active low with the internal pull-ups.

| Function | `GPIO_PIN_` name | RP2040 board | RP2350 board |
|---|---|:-:|:-:|
| LCD SCK | `LCD_CLK` | 5 | 10 |
| LCD MOSI | `LCD_DIN` | 4 | 11 |
| LCD DC | `LCD_DC` | 2 | 8 |
| LCD CS | `LCD_CS` | 1 | 9 |
| LCD RESET | `LCD_RST` | 3 | - (software reset) |
| LCD backlight | `LCD_BL` | 0 | 13 |
| SD SCK | `SD_CLK` | 22 | 18 |
| SD MOSI | `SD_MOSI` | 21 | 19 |
| SD MISO | `SD_MISO` | 27 | 20 |
| SD CS | `SD_CS` | 26 | 23 |
| I2S DIN | `AUDIO_DATA` | 20 | 24 |
| I2S BCLK | `AUDIO_CLOCK` | 18 | 25 |
| I2S LRCLK | `AUDIO_LRC` | 19 | 26 |
| UP / DOWN / LEFT / RIGHT | `BTN_UP` ... | 8 / 10 / 9 / 11 | 1 / 2 / 3 / 4 |
| A / B | `BTN_A` / `BTN_B` | 15 / 14 | 5 / 6 |
| SELECT / START | `BTN_SELECT` / `BTN_START` | 12 / 13 | 16 / 15 |
| VOL+ / VOL- | `BTN_VOL_UP` / `BTN_VOL_DOWN` | 6 / 7 | 21 (R) / 22 (L) |
| Power latch (driven high at boot) | `PWR_HOLD` | - | 28 |
| Battery voltage (ADC) | `VBAT` | 29 | 29 |
| USB plugged in (high) | `VBUS` | 24 | - |
| Debug UART TX / RX (`PICO_DEBUG_UART`, UART0 or 1 from the pins) | `UART_TX` / `UART_RX` | 16 / 17 | 0 / - |

On the RP2350 board, these are wired but not used yet: X (7), Y (14), power button (12), LCD TE (17) and
charge status (27). The L and R shoulder buttons are the volume buttons.

### PCB

TOP | BOT
:--:|:--:
![](docs/pics/PCB_RetroPico-top-v1.2_2024-11-10.svg) | ![](docs/pics/PCB_RetroPico-bottom-v1.2_2024-11-10.svg)

### Components
- 6 x 6x6x5mm "Mute Switch Silicone Keypad Push Button Switch 2Pins Silent Switches" ([pic](docs/pics/components/2p-tactile-switch-6x6x5mm.jpg), [link](https://aliexpress.com/item/4000678658427.html))
- 1 x 9x3.5x3.5mm "3 Feet 2 Gears, Handle Length 2MM Side Patch Slide Switch" ([pic](docs/pics/components/toggle-switch-9x3.5x3.5mm.jpg), [link](https://aliexpress.com/item/1005001393065450.html))
- 5 x 3x6x4.3mm "SMD Tactile Tact Push Button Switch 2Pin" ([pic](docs/pics/components/tactile-push-button-3x6x4.3mm.jpg), [link](https://aliexpress.com/item/1005006195658674.html))
- 1 x 1.25mm "JST Connector Horizontal SMD Socket 1.25 Pitch Pin Header 2P" ([pic](docs/pics/components/jst-1.25mm.jpg), [link](https://aliexpress.com/item/4000691147583.html))
- 1 x "TFT IPS LCD Display Module 1.54 inch 240x240 SPI ST7789" ([pic](docs/pics/components/1.54-tft-ips.jpg), [link](https://aliexpress.com/item/1005004688575288.html))
- 1 x "Micro SD Card Mini TF Card Reader Module SPI interfaces with level converter chip 5V/3.3V" ([pic](docs/pics/components/sd-module.jpg), [link](https://aliexpress.com/item/1865616455.html))
- 1 x "High Quality MAX98357 MAX98357A I2S 3W Class D Amplifier Breakout Interface I2S DAC Decoder for Audio" ([pic](docs/pics/components/max98357a.jpg), [link](https://aliexpress.com/item/33043664469.html))
- 1 x "Waveshare RP2040-Plus 16MB" ([pic](docs/pics/components/waveshare-rp2040-plus.jpg), [link](https://aliexpress.com/item/1005007298252311.html))
- 1 x "Ultra Thin Mini Speaker 8 ohm 2 Watt 2W 8R Speaker Diameter 20MM" ([pic](docs/pics/components/hp-2w8r-20mm.jpg), [link](https://aliexpress.com/item/1005005376301547.html))
- 1 x "EEMB Batterie 3.7V 820mAh 653042 Batterie Lipo 3.7V" (or similar size: 44x30.5x6.8mm) ([pic](docs/pics/components/820mah-lipo.jpg), [link](https://www.amazon.com/dp/B08HJ53Q3C))
- 1 x RetroPico PCB ([pic](docs/pics/components/retropico-pcb-v1.1.jpg), [TODO](TODO))
- 1 x RetroPico Case (TODO)
