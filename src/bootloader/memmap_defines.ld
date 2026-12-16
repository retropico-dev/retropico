# RetroPico flash banks: one firmware per bank, at a fixed offset (the bootloader jumps there).
# Every bank is bounded: a firmware that outgrows its bank fails to link.
# The config sector and the "flash:" FatFs follow (libpico2d PICO2D_FLASH_OFFSET_CACHE / _FATFS,
# set by retropico's CMakeLists.txt for each layout): keep __FLASHLOADER_END below the config sector.

# Release layout (default), real flash footprint of the release builds + ~25% headroom
# (RP2040 / RP2350 KB: ui 194/195, nes 164/162, gb 136/135, sms 151/149, md 303/302, snes -/~326,
#  pce 173/169, ngp 184/181, lynx 143/141, cps1 -/~300).
__FLASHLOADER_START = 0;
__FLASHLOADER_LENGTH = 32k;
__UI_START = __FLASHLOADER_START + __FLASHLOADER_LENGTH;
__NES_START = __UI_START + 256k;                    # 256k for ui
__GB_START = __NES_START + 256k;                    # 256k for nes
__SMS_START = __GB_START + 192k;                    # 192k for gb
__MD_START = __SMS_START + 192k;                    # 192k for sms
__SNES_START = __MD_START + 384k;                   # 384k for md
__PCE_START = __SNES_START + 448k;                  # 448k for snes
__NGP_START = __PCE_START + 256k;                   # 256k for pce
__LYNX_START = __NGP_START + 256k;                  # 256k for ngp
__ARCADE_START = __LYNX_START + 192k;                 # 192k for lynx
__FLASHLOADER_END = __ARCADE_START + 384k;            # 384k for the arcade bank (RP2350 only): the standalone core of the current game (sd:/cores)
# ends at 2848k (0x2c8000); config sector 0x2cf000, "flash:" from 0x2d0000 (2.8 MB, 13.2 MB of 16)
