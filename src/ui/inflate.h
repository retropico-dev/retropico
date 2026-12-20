//
// Streaming deflate decoder (RFC 1951) for zipped roms: the output goes out in 4 KB blocks, straight
// to the flash file, so only a 32 KB window is kept in RAM (allocated for the copy only).
//

#ifndef RETROPICO_INFLATE_H
#define RETROPICO_INFLATE_H

#include <cstdint>

namespace retropico {
    struct InflateIo {
        // fill buf with up to cap compressed bytes: count read, 0 at the end, < 0 on error
        int32_t (*read)(void *ctx, uint8_t *buf, int32_t cap);

        // n decompressed bytes (4 KB blocks, the last one shorter): false stops with an error
        bool (*write)(void *ctx, const uint8_t *buf, int32_t n);

        void *ctx;
    };

    // method: 0 = stored, 8 = deflate. On success, crc and size are those of the output.
    // Returns false on a corrupt stream, a read or write error, or out of memory.
    bool inflateStream(const InflateIo &io, int method, uint32_t *crc, uint32_t *size);

    // CRC-32 (zip) of a buffer, continuing from crc (start with 0)
    uint32_t crc32(uint32_t crc, const uint8_t *buf, uint32_t len);
}

#endif // RETROPICO_INFLATE_H
