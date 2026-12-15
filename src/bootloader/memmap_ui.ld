INCLUDE "memmap_defines.ld"

__FLASH_OFFSET = __UI_START;
__FLASH_LENGTH = __NES_START - __UI_START;

INCLUDE "memmap_default.ld"
