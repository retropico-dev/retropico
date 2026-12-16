# RetroPico flash banks: one firmware per bank, at a fixed offset (the bootloader jumps there).
# Every bank is bounded: a firmware that outgrows its bank fails to link.
# The config sector and the "flash:" FatFs follow (libpico2d PICO2D_FLASH_OFFSET_CACHE / _FATFS,
# set by retropico's CMakeLists.txt for each layout): keep __FLASHLOADER_END below the config sector.

# Debug layout (CMAKE_BUILD_TYPE=Debug): bigger banks for unoptimized code (rp2040 -Og: md 867 KB,
# nes 592 KB, pce 336 KB, gb 301 KB, ui 198 KB, ngp 194 KB, sms 162 KB, lynx 154 KB, with USB stdio).

__FLASHLOADER_START = 0;
__FLASHLOADER_LENGTH = 32k;
__UI_START = __FLASHLOADER_START + __FLASHLOADER_LENGTH;
__NES_START = __UI_START + 512k;                    # 512k for ui
__GB_START = __NES_START + 768k;                    # 768k for nes
__SMS_START = __GB_START + 512k;                    # 512k for gb
__MD_START = __SMS_START + 512k;                    # 512k for sms
__SNES_START = __MD_START + 1024k;                   # 1024k for md
__PCE_START = __SNES_START + 1024k;                  # 1024k for snes
__NGP_START = __PCE_START + 512k;                   # 512k for pce
__LYNX_START = __NGP_START + 512k;                  # 512k for ngp
__ARCADE_START = __LYNX_START + 384k;                 # 384k for lynx
__FLASHLOADER_END = __ARCADE_START + 768k;            # 768k for the arcade bank (RP2350 only)
# ends at 6560k (0x668000); config sector 0x67f000, "flash:" from 0x680000 (6.5 MB, 9.5 MB of 16)
