//
// Zipped roms, see zip.h. Zip64 and encrypted zips are not supported (roms are far below 4 GB).
//

#include <cstdio>
#include <cstring>
#include "ff.h"
#include "inflate.h"
#include "zip.h"

using namespace p2d;
using namespace retropico;

static uint16_t rd16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

static uint32_t rd32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16) | static_cast<uint32_t>(p[3]) << 24;
}

bool retropico::zipFind(const std::string &path, ZipEntry *entry) {
    const Io::File file(path);
    if (!file.isOpen()) return false;
    const uint32_t len = file.getLength();
    if (len < 22) return false;

    // end of central directory record: the last 22 bytes, plus a comment (up to 64 KB, but a few
    // hundred bytes at most in practice): search the last 4 KB
    static uint8_t buf[4096];
    const uint32_t tailLen = len < sizeof(buf) ? len : sizeof(buf);
    if (file.read(len - tailLen, tailLen, reinterpret_cast<char *>(buf)) != static_cast<int32_t>(tailLen))
        return false;
    int eocd = -1;
    for (int i = static_cast<int>(tailLen) - 22; i >= 0; i--) {
        if (rd32(buf + i) == 0x06054b50) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) return false;
    const uint16_t count = rd16(buf + eocd + 10);
    uint32_t pos = rd32(buf + eocd + 16);

    // central directory: keep the biggest file
    bool found = false;
    for (uint16_t n = 0; n < count; n++) {
        uint8_t h[46];
        if (file.read(pos, 46, reinterpret_cast<char *>(h)) != 46 || rd32(h) != 0x02014b50) return false;
        const uint16_t nameLen = rd16(h + 28);
        const uint32_t next = pos + 46 + nameLen + rd16(h + 30) + rd16(h + 32);
        char name[256];
        const uint16_t keep = nameLen < sizeof(name) - 1 ? nameLen : sizeof(name) - 1;
        if (file.read(pos + 46, keep, name) != keep) return false;
        name[keep] = 0;
        const uint32_t size = rd32(h + 24);
        const bool isDir = keep > 0 && name[keep - 1] == '/';
        const bool encrypted = rd16(h + 8) & 1;
        if (!isDir && !encrypted && size > 0 && (!found || size > entry->size)) {
            const char *base = strrchr(name, '/');
            entry->name = base ? base + 1 : name;
            entry->method = rd16(h + 10);
            entry->crc = rd32(h + 16);
            entry->packedSize = rd32(h + 20);
            entry->size = size;
            entry->headerOffset = rd32(h + 42);
            found = true;
        }
        pos = next;
    }
    return found && !entry->name.empty() && (entry->method == 0 || entry->method == 8);
}

namespace {
    struct Ctx {
        const Io::File *src;
        const Io::File *dst;
        uint32_t inPos, inEnd;
        uint32_t outPos, outSize;
        const Io::CopyProgressCallback *callback;
    };

    int32_t zipRead(void *c, uint8_t *buf, int32_t cap) {
        auto *ctx = static_cast<Ctx *>(c);
        const uint32_t left = ctx->inEnd - ctx->inPos;
        const uint32_t n = left < static_cast<uint32_t>(cap) ? left : static_cast<uint32_t>(cap);
        if (n == 0) return 0;
        const int32_t r = ctx->src->read(ctx->inPos, n, reinterpret_cast<char *>(buf));
        if (r <= 0) return -1;
        ctx->inPos += static_cast<uint32_t>(r);
        return r;
    }

    bool zipWrite(void *c, const uint8_t *buf, int32_t n) {
        auto *ctx = static_cast<Ctx *>(c);
        if (ctx->outPos + static_cast<uint32_t>(n) > ctx->outSize) return false;   // bigger than announced
        if (ctx->dst->write(ctx->outPos, static_cast<uint32_t>(n), reinterpret_cast<const char *>(buf)) != n) {
            printf("zipExtract: write failed at offset %lu\r\n", static_cast<unsigned long>(ctx->outPos));
            return false;
        }
        ctx->outPos += static_cast<uint32_t>(n);
        // 0-30 %: the flash erased up front (Io::prepareFlashFile)
        if (*ctx->callback) (*ctx->callback)(static_cast<uint8_t>(30 + static_cast<uint64_t>(ctx->outPos) * 70 / ctx->outSize));
        return true;
    }
}

bool retropico::zipExtract(const std::string &path, const ZipEntry &entry, const std::string &dst,
                           const Io::CopyProgressCallback &callback) {
    const Io::File src(path);
    if (!src.isOpen()) return false;

    // the data starts after the local header, whose name / extra lengths can differ from the
    // central directory's
    uint8_t h[30];
    if (src.read(entry.headerOffset, 30, reinterpret_cast<char *>(h)) != 30 || rd32(h) != 0x04034b50) {
        printf("zipExtract: bad local header in %s\r\n", path.c_str());
        return false;
    }
    const uint32_t data = entry.headerOffset + 30 + rd16(h + 26) + rd16(h + 28);
    if (data + entry.packedSize > src.getLength()) return false;

    const Io::File out(dst, Io::File::OpenMode::Write);
    if (!out.isOpen()) return false;
    // contiguous in flash (the cores map the rom in place), erased up front
    if (!Io::prepareFlashFile(out, entry.size, callback)) {
        printf("zipExtract: could not allocate %lu contiguous bytes in flash\r\n",
               static_cast<unsigned long>(entry.size));
        return false;
    }
    struct WriteDone {
        ~WriteDone() { Io::flashWriteDone(); }
    } writeDone;

    Ctx ctx{&src, &out, data, data + entry.packedSize, 0, entry.size, &callback};
    const InflateIo io{zipRead, zipWrite, &ctx};
    uint32_t crc = 0, size = 0;
    if (!inflateStream(io, entry.method, &crc, &size)) {
        printf("zipExtract: %s: corrupt data, write error or out of memory\r\n", path.c_str());
        return false;
    }
    if (size != entry.size || crc != entry.crc) {
        printf("zipExtract: %s: bad crc or size (%08lx / %08lx)\r\n", path.c_str(),
               static_cast<unsigned long>(crc), static_cast<unsigned long>(entry.crc));
        return false;
    }
    return true;
}

bool retropico::zipSameAsFile(const ZipEntry &entry, const std::string &flashPath) {
    const Io::File file(flashPath);
    if (!file.isOpen() || file.getLength() != entry.size) return false;
    // the flash copy is memory mapped: a CRC over it is quick (no sd card read)
    if (file.getPtr()) return crc32(0, file.getPtr(), entry.size) == entry.crc;
    static uint8_t buf[4096];
    uint32_t crc = 0;
    for (uint32_t off = 0; off < entry.size;) {
        const int32_t n = file.read(off, sizeof(buf), reinterpret_cast<char *>(buf));
        if (n <= 0) return false;
        crc = crc32(crc, buf, static_cast<uint32_t>(n));
        off += static_cast<uint32_t>(n);
    }
    return crc == entry.crc;
}
