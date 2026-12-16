INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __LYNX_START;
__FLASH_LENGTH = __ARCADE_START - __LYNX_START;

INCLUDE "memmap_default.ld"
