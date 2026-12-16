INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __CPS1_START;
__FLASH_LENGTH = __FLASHLOADER_END - __CPS1_START;

INCLUDE "memmap_default.ld"
