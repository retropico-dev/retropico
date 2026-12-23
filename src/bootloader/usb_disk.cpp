//
// The SD card as a USB drive, see usb_disk.h
//

#include "usb_disk.h"

#ifdef PICO_BUILD

#include <cstring>
#include <string>
#include <tusb.h>
#include <pico/unique_id.h>
#include <pico/time.h>
#include "sdcard.h"

using namespace p2d;
using namespace retropico;

static bool s_ejected, s_failed;
static uint32_t s_sectors;
static uint64_t s_read, s_written;

bool UsbDisk::start() {
    s_ejected = s_failed = false;
    s_read = s_written = 0;
    if (!io_sdcard_init()) return false;
    uint16_t block_size;
    io_sdcard_get_size(block_size, s_sectors);
    return s_sectors && tusb_init();
}

void UsbDisk::task() { tud_task(); }

void UsbDisk::stop() {
    tud_disconnect();
    sleep_ms(100);      // the computer sees it go
}

bool UsbDisk::connected() { return tud_mounted() && !tud_suspended(); }

bool UsbDisk::ejected() { return s_ejected; }

bool UsbDisk::failed() { return s_failed; }

uint32_t UsbDisk::readKb() { return (uint32_t) (s_read / 1024); }

uint32_t UsbDisk::writtenKb() { return (uint32_t) (s_written / 1024); }

// ---- descriptors

#define USB_VID 0xCafe      // TinyUSB's test vendor id
#define USB_PID 0x4052
#define EP_MSC_OUT 0x01
#define EP_MSC_IN 0x81

static const tusb_desc_device_t s_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0,
    .bDeviceSubClass = 0,
    .bDeviceProtocol = 0,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1
};

static const uint8_t s_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN, 0, 250),
    TUD_MSC_DESCRIPTOR(0, 0, EP_MSC_OUT, EP_MSC_IN, 64),
};

extern "C" {
uint8_t const *tud_descriptor_device_cb(void) { return (const uint8_t *) &s_device; }

uint8_t const *tud_descriptor_configuration_cb(uint8_t) { return s_config; }

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t) {
    static uint16_t desc[33];
    char id[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    const char *str;
    switch (index) {
        case 0: // languages: english
            desc[0] = TUSB_DESC_STRING << 8 | 4;
            desc[1] = 0x0409;
            return desc;
        case 1: str = "retropico";
            break;
        case 2: str = "retropico SD card";
            break;
        case 3: pico_get_unique_board_id_string(id, sizeof(id));
            str = id;
            break;
        default: return nullptr;
    }
    int n = 0;
    while (str[n] && n < 32) {
        desc[1 + n] = (uint8_t) str[n];
        n++;
    }
    desc[0] = (uint16_t) (TUSB_DESC_STRING << 8 | (2 * n + 2));
    return desc;
}

// ---- mass storage

void tud_msc_inquiry_cb(uint8_t, uint8_t vendor_id[8], uint8_t product_id[16], uint8_t product_rev[4]) {
    memcpy(vendor_id, "retropic", 8);
    memcpy(product_id, "SD card         ", 16);
    memcpy(product_rev, "1.0 ", 4);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    if (!s_ejected) return true;
    tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3a, 0x00);   // no medium
    return false;
}

void tud_msc_capacity_cb(uint8_t, uint32_t *block_count, uint16_t *block_size) {
    *block_count = s_sectors;
    *block_size = 512;
}

bool tud_msc_start_stop_cb(uint8_t, uint8_t, bool start, bool load_eject) {
    if (load_eject) s_ejected = !start;
    return true;
}

// offset and bufsize are multiples of 512 (CFG_TUD_MSC_EP_BUFSIZE is)
int32_t tud_msc_read10_cb(uint8_t, uint32_t lba, uint32_t offset, void *buffer, uint32_t bufsize) {
    if (io_sdcard_read(lba + offset / 512, 0, buffer, bufsize) != (int32_t) bufsize) {
        s_failed = true;
        return -1;
    }
    s_read += bufsize;
    return (int32_t) bufsize;
}

int32_t tud_msc_write10_cb(uint8_t, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t bufsize) {
    if (io_sdcard_write(lba + offset / 512, 0, buffer, bufsize) != (int32_t) bufsize) {
        s_failed = true;
        return -1;
    }
    s_written += bufsize;
    return (int32_t) bufsize;
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *, uint16_t) {
    // SYNCHRONIZE CACHE (10): writes are done when they return
    if (scsi_cmd[0] == 0x35) return 0;
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);
    return -1;
}
}

#else

// Linux: simulated
#include <ctime>
using namespace retropico;
static time_t s_start;

bool UsbDisk::start() {
    s_start = time(nullptr);
    return true;
}

void UsbDisk::task() {}

void UsbDisk::stop() {}

bool UsbDisk::connected() { return time(nullptr) - s_start >= 1; }

bool UsbDisk::ejected() { return false; }

bool UsbDisk::failed() { return false; }

uint32_t UsbDisk::readKb() { return (uint32_t) (time(nullptr) - s_start) * 900; }

uint32_t UsbDisk::writtenKb() { return 0; }

#endif
