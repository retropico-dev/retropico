INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __GB_START;
__FLASH_LENGTH = __SMS_START - __GB_START;

INCLUDE "memmap_default.ld"
