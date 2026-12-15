INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __SMS_START;
__FLASH_LENGTH = __MD_START - __SMS_START;

INCLUDE "memmap_default.ld"
