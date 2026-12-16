INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __LYNX_START;
__FLASH_LENGTH = __CPS1_START - __LYNX_START;

INCLUDE "memmap_default.ld"
