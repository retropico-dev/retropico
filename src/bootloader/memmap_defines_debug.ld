# RetroPico flash banks: one firmware per bank, at a fixed offset (the bootloader jumps there).
# Every bank is bounded: a firmware that outgrows its bank fails to link.
# The config sector and the "flash:" FatFs follow (libpico2d PICO2D_FLASH_OFFSET_CACHE / _FATFS,
# set by retropico's CMakeLists.txt for each layout): keep __FLASHLOADER_END below the config sector.

# Debug layout (CMAKE_BUILD_TYPE=Debug): bigger banks for unoptimized code.

__FLASHLOADER_START = 0;
__FLASHLOADER_LENGTH = 32k;
__UI_START = __FLASHLOADER_START + __FLASHLOADER_LENGTH;
__NES_START = __UI_START + 512k;                    # 512k for ui
__GB_START = __NES_START + 768k;                    # 768k for nes
__SMS_START = __GB_START + 512k;                    # 512k for gb
__MD_START = __SMS_START + 768k;                    # 768k for sms
__SNES_START = __MD_START + 768k;                   # 768k for md
__PCE_START = __SNES_START + 768k;                  # 768k for snes
__NGP_START = __PCE_START + 256k;                   # 256k for pce
__LYNX_START = __NGP_START + 256k;                  # 256k for ngp
__FLASHLOADER_END = __LYNX_START + 256k;            # 256k for lynx
# ends at 4896k; config sector 0x4ff000, "flash:" from 0x600000 (6 MB)
