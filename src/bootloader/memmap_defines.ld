# UI    FLASH:      144772 B     16376 KB      0.86%
# NES   FLASH:      256736 B     15864 KB      1.58%
# GB    FLASH:      133108 B     15352 KB      0.85%
# SMS   FLASH:        253 KB   15720192 B      1.65%

# MD    FLASH:      ~300k
# SNES  FLASH:      ~400k (RP2350 only)
# PCE   FLASH:      ~175k
# NGP   FLASH:      ~185k
# LYNX  FLASH:      ~190k
# ~2100k used of 5Mb total reserved (see libpico2d "FLASH_TARGET_OFFSET_CACHE")

__FLASHLOADER_START = 0;
__FLASHLOADER_LENGTH = 1 * 32k;                              # 64k for bootloader (safe)
__UI_START = __FLASHLOADER_START + __FLASHLOADER_LENGTH;

# release mode
#__NES_START = __UI_START + 512k;                            # 512k for ui
#__GB_START = __NES_START + 384k;                            # 384k for nes
#__SMS_START = __GB_START + 256k;                            # 256k for gb
#__MD_START = __SMS_START + 384k;                            # 384k for sms
#__SNES_START = __MD_START + 512k;                           # 512k for md
#__PCE_START = __SNES_START + 512k;                          # 512k for snes
#__FLASHLOADER_END = __PCE_START + 512k;                     # 512k for pce

# debug mode
__NES_START = __UI_START + 512k;                            # 512k for ui
__GB_START = __NES_START + 768k;                            # 768k for nes
__SMS_START = __GB_START + 512k;                            # 512k for gb
__MD_START = __SMS_START + 768k;                            # 768k for sms
__SNES_START = __MD_START + 768k;                           # 768k for md
__PCE_START = __SNES_START + 768k;                          # 768k for snes (RP2350 only)
__NGP_START = __PCE_START + 256k;                           # 256k for pce
__LYNX_START = __NGP_START + 256k;                          # 256k for ngp
__FLASHLOADER_END = __LYNX_START + 256k;                    # 256k for lynx (ends at 4896k, below the 5 MB cache)
