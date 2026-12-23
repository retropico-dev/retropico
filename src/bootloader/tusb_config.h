//
// TinyUSB configuration: a mass storage device only (the bootloader has no USB console)
//

#ifndef BOOTLOADER_TUSB_CONFIG_H
#define BOOTLOADER_TUSB_CONFIG_H

#define CFG_TUSB_RHPORT0_MODE (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)
#define CFG_TUD_ENDPOINT0_SIZE 64

#define CFG_TUD_CDC 0
#define CFG_TUD_MSC 1
#define CFG_TUD_HID 0
#define CFG_TUD_MIDI 0
#define CFG_TUD_VENDOR 0

// bytes per read / write callback: more sectors per SD card command
#define CFG_TUD_MSC_EP_BUFSIZE 8192

#endif //BOOTLOADER_TUSB_CONFIG_H
