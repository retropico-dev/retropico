INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __LYNX_START;
__FLASH_LENGTH = __FLASHLOADER_END - __LYNX_START;

INCLUDE "memmap_default.ld"
