//
// Zipped roms: the rom inside a .zip goes to flash already decompressed, so the cores never see
// the zip (the flash file has the rom's own name, which also names its saves).
//

#ifndef RETROPICO_ZIP_H
#define RETROPICO_ZIP_H

#include <string>
#include "io.h"

namespace retropico {
    struct ZipEntry {
        std::string name;       // file name inside the zip, without folders
        uint32_t crc = 0;
        uint32_t packedSize = 0;
        uint32_t size = 0;
        uint32_t headerOffset = 0;
        uint16_t method = 0;    // 0 stored, 8 deflate
    };

    // the rom of a zip: its biggest file (zips sometimes hold a readme too)
    bool zipFind(const std::string &path, ZipEntry *entry);

    // decompress the entry to dst (a flash: file, kept contiguous for the cores), CRC checked
    bool zipExtract(const std::string &path, const ZipEntry &entry, const std::string &dst,
                    const p2d::Io::CopyProgressCallback &callback);

    // true if the flash copy is this entry already (same size and CRC)
    bool zipSameAsFile(const ZipEntry &entry, const std::string &flashPath);
}

#endif // RETROPICO_ZIP_H
