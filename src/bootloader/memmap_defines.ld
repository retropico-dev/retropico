# RetroPico flash banks: one firmware per bank, at a fixed offset (the bootloader jumps there).
# Every bank is bounded: a firmware that outgrows its bank fails to link.
# The config sector and the "flash:" FatFs follow (libpico2d PICO2D_FLASH_OFFSET_CACHE / _FATFS,
# set by retropico's CMakeLists.txt for each layout): keep __FLASHLOADER_END below the settings sector.

# Release layout (default), real flash footprint of the release builds + ~15-25% headroom
# (RP2040 / RP2350 KB: ui 247/243, nes 181/177, gb 152/149, sms 167/164, md 318/316, snes -/275,
#  pce 188/182, ngp 201/196, lynx 158/154, arcade -/330).
__FLASHLOADER_START = 0;
__FLASHLOADER_LENGTH = 192k;
__UI_START = __FLASHLOADER_START + __FLASHLOADER_LENGTH;
__NES_START = __UI_START + 288k;            # 288k for ui
__GB_START = __NES_START + 224k;            # 224k for nes
__SMS_START = __GB_START + 192k;            # 192k for gb
__MD_START = __SMS_START + 192k;            # 192k for sms
__SNES_START = __MD_START + 384k;           # 384k for md
__PCE_START = __SNES_START + 384k;          # 384k for snes
__NGP_START = __PCE_START + 224k;           # 224k for pce
__LYNX_START = __NGP_START + 256k;          # 256k for ngp
__ARCADE_START = __LYNX_START + 192k;       # 192k for lynx
__FLASHLOADER_END = __ARCADE_START + 384k;  # 384k for the arcade bank (RP2350 only): the standalone core of the current game (sd:/cores)
# ends at 2912k (0x2d8000); settings 0x2de000, config sector 0x2df000, "flash:" from 0x2e0000 (13.1 MB of 16)
