INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __NGP_START;
__FLASH_LENGTH = __LYNX_START - __NGP_START;

INCLUDE "memmap_default.ld"
