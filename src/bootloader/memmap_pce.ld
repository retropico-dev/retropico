INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __PCE_START;
__FLASH_LENGTH = __NGP_START - __PCE_START;

INCLUDE "memmap_default.ld"
