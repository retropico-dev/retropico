INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __MD_START;
__FLASH_LENGTH = __SNES_START - __MD_START;

INCLUDE "memmap_default.ld"
