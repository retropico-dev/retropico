INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __ARCADE_START;
__FLASH_LENGTH = __FLASHLOADER_END - __ARCADE_START;

INCLUDE "memmap_default.ld"
