# retropico's bootloader

Starts the UI or a core (each one is a firmware in its own flash bank), or its own menu when a direction
key is held at power-on. See [How it works](../../README.md#how-it-works),
[Bootloader menu](../../README.md#bootloader-menu) and [Flash layout](../../README.md#flash-layout) in the
main README.

| File | |
|---|---|
| `main.cpp` | power-on: keys, reboot requests, starting a bank |
| `menu.cpp` | the menu (also builds on Linux, with `-DPLATFORM_LINUX=ON`: target `retropico-bootloader`) |
| `tests.cpp` | SD card and CPU clock tests |
| `usb_disk.cpp`, `tusb_config.h` | the SD card as a USB drive (TinyUSB) |
| `bootloader.h` | reboot requests and bank symbols, shared with the UI and the cores |
| `debug_entry.S` | entry point of the banks' ELF files: a debugger start boots that image |
| `memmap_defines*.ld`, `memmap_<bank>.ld` | flash layout (release / debug) and linker scripts |
| `uf2tool.py` | merges the firmwares into `retropico.uf2` |

`uf2tool.py` comes from [pico-flashloader](https://github.com/rhulme/pico-flashloader) (Richard Hulme,
BSD-3-Clause), which the first versions of this bootloader were based on.
