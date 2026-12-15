INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __SNES_START;
__FLASH_LENGTH = __PCE_START - __SNES_START;

INCLUDE "memmap_default.ld"
