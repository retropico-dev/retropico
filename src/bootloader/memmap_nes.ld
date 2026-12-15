INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __NES_START;
__FLASH_LENGTH = __GB_START - __NES_START;

INCLUDE "memmap_default.ld"
