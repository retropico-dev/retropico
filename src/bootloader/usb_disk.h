//
// The SD card as a USB drive (TinyUSB mass storage device)
//

#ifndef BOOTLOADER_USB_DISK_H
#define BOOTLOADER_USB_DISK_H

#include <cstdint>

namespace retropico {
    class UsbDisk {
    public:
        // false: no SD card
        static bool start();

        // call all the time
        static void task();

        static void stop();

        static bool connected();    // a computer uses the drive

        static bool ejected();      // the computer ejected it: safe to leave

        static uint32_t readKb();

        static uint32_t writtenKb();

        static bool failed();       // a read or a write failed
    };
}

#endif //BOOTLOADER_USB_DISK_H
