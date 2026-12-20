//
// Streaming deflate decoder (RFC 1951), see inflate.h.
// Huffman codes decode through a 9-bit lookup table, longer codes (rare) bit by bit.
//

#include <cstdlib>
#include <cstring>
#include "inflate.h"

using namespace retropico;

#define WIN_SIZE    32768u
#define WIN_MASK    (WIN_SIZE - 1)
#define BLOCK       4096u
#define IN_SIZE     4096
#define FAST_BITS   9

namespace {
    struct Huff {
        uint16_t fast[1 << FAST_BITS];  // (symbol << 4) | length, 0 = longer than FAST_BITS
        uint16_t count[16];             // codes of each length
        uint16_t sym[320];              // symbols by code (canonical order)
    };

    struct State {
        uint8_t win[WIN_SIZE];
        uint8_t in[IN_SIZE];
        Huff lit, dist, len;            // len: the code length code (dynamic blocks)
        const InflateIo *io;
        int32_t inPos, inLen;
        int32_t overrun;                // bytes read past the end of the input (zeros)
        bool inEnd, err;
        uint32_t bitBuf, bitCnt;
        uint32_t outPos;                // total bytes out (window position)
        uint32_t crc;
    };

    uint32_t s_crcTable[256];
    bool s_crcInit = false;

    const uint16_t LEN_BASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
                                   67, 83, 99, 115, 131, 163, 195, 227, 258};
    const uint8_t LEN_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
                                   5, 5, 5, 5, 0};
    const uint16_t DIST_BASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
                                    513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    const uint8_t DIST_EXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10,
                                    10, 11, 11, 12, 12, 13, 13};
    const uint8_t CL_ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

    uint8_t nextByte(State *s) {
        if (s->inPos == s->inLen) {
            if (!s->inEnd) {
                const int32_t n = s->io->read(s->io->ctx, s->in, IN_SIZE);
                if (n < 0) s->err = true;
                if (n <= 0) s->inEnd = true;
                else {
                    s->inPos = 0;
                    s->inLen = n;
                }
            }
            if (s->inEnd) {
                // the bit buffer reads ahead: a few zeros past the end are normal, more is corrupt
                if (++s->overrun > 8) s->err = true;
                return 0;
            }
        }
        return s->in[s->inPos++];
    }

    inline void need(State *s, uint32_t n) {
        while (s->bitCnt < n) {
            s->bitBuf |= static_cast<uint32_t>(nextByte(s)) << s->bitCnt;
            s->bitCnt += 8;
        }
    }

    inline uint32_t bits(State *s, uint32_t n) {
        if (n == 0) return 0;
        need(s, n);
        const uint32_t v = s->bitBuf & ((1u << n) - 1);
        s->bitBuf >>= n;
        s->bitCnt -= n;
        return v;
    }

    // canonical code from code lengths; false if over-subscribed
    bool build(Huff *h, const uint8_t *lengths, int n) {
        memset(h->count, 0, sizeof(h->count));
        memset(h->fast, 0, sizeof(h->fast));
        for (int i = 0; i < n; i++) h->count[lengths[i]]++;
        h->count[0] = 0;
        int left = 1;
        for (int l = 1; l < 16; l++) {
            left <<= 1;
            left -= h->count[l];
            if (left < 0) return false;
        }
        uint16_t offs[16];
        offs[1] = 0;
        for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h->count[l];
        for (int i = 0; i < n; i++) if (lengths[i]) h->sym[offs[lengths[i]]++] = static_cast<uint16_t>(i);

        // fast table: walk the codes in canonical order, store them bit-reversed (deflate sends
        // codes msb first in an lsb-first bit stream)
        uint32_t code = 0;
        int idx = 0;
        for (int l = 1; l <= FAST_BITS; l++) {
            for (int c = 0; c < h->count[l]; c++, idx++, code++) {
                uint32_t rev = 0;
                for (int b = 0; b < l; b++) rev |= ((code >> b) & 1) << (l - 1 - b);
                const uint16_t e = static_cast<uint16_t>(h->sym[idx] << 4 | l);
                for (uint32_t k = rev; k < (1u << FAST_BITS); k += 1u << l) h->fast[k] = e;
            }
            code <<= 1;
        }
        return true;
    }

    int decode(State *s, const Huff *h) {
        need(s, 16);
        const uint16_t e = h->fast[s->bitBuf & ((1u << FAST_BITS) - 1)];
        if (e) {
            s->bitBuf >>= e & 15;
            s->bitCnt -= e & 15;
            return e >> 4;
        }
        // longer code: bit by bit (puff)
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; l++) {
            code |= static_cast<int>(bits(s, 1));
            const int count = h->count[l];
            if (code - first < count) return h->sym[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        s->err = true;
        return 0;
    }

    inline bool put(State *s, uint8_t b) {
        s->win[s->outPos & WIN_MASK] = b;
        if ((++s->outPos & (BLOCK - 1)) == 0) {
            const uint8_t *blk = &s->win[(s->outPos - BLOCK) & WIN_MASK];
            s->crc = crc32(s->crc, blk, BLOCK);
            if (!s->io->write(s->io->ctx, blk, BLOCK)) return false;
        }
        return true;
    }

    bool codes(State *s) {
        for (;;) {
            int sym = decode(s, &s->lit);
            if (s->err) return false;
            if (sym < 256) {
                if (!put(s, static_cast<uint8_t>(sym))) return false;
                continue;
            }
            if (sym == 256) return true;
            sym -= 257;
            if (sym >= 29) return false;
            const uint32_t len = LEN_BASE[sym] + bits(s, LEN_EXTRA[sym]);
            const int ds = decode(s, &s->dist);
            if (s->err || ds >= 30) return false;
            const uint32_t dist = DIST_BASE[ds] + bits(s, DIST_EXTRA[ds]);
            if (dist > s->outPos) return false;
            for (uint32_t i = 0; i < len; i++) {
                if (!put(s, s->win[(s->outPos - dist) & WIN_MASK])) return false;
            }
        }
    }

    bool fixedTables(State *s) {
        uint8_t l[320];
        int i = 0;
        for (; i < 144; i++) l[i] = 8;
        for (; i < 256; i++) l[i] = 9;
        for (; i < 280; i++) l[i] = 7;
        for (; i < 288; i++) l[i] = 8;
        build(&s->lit, l, 288);
        for (i = 0; i < 30; i++) l[i] = 5;
        build(&s->dist, l, 30);
        return true;
    }

    bool dynamicTables(State *s) {
        const int nlen = static_cast<int>(bits(s, 5)) + 257;
        const int ndist = static_cast<int>(bits(s, 5)) + 1;
        const int ncode = static_cast<int>(bits(s, 4)) + 4;
        if (nlen > 286 || ndist > 30) return false;
        uint8_t l[320];
        memset(l, 0, 19);
        for (int i = 0; i < ncode; i++) l[CL_ORDER[i]] = static_cast<uint8_t>(bits(s, 3));
        if (!build(&s->len, l, 19)) return false;
        int i = 0;
        while (i < nlen + ndist) {
            const int sym = decode(s, &s->len);
            if (s->err) return false;
            if (sym < 16) {
                l[i++] = static_cast<uint8_t>(sym);
                continue;
            }
            uint8_t v = 0;
            int rep;
            if (sym == 16) {
                if (i == 0) return false;
                v = l[i - 1];
                rep = 3 + static_cast<int>(bits(s, 2));
            } else if (sym == 17) rep = 3 + static_cast<int>(bits(s, 3));
            else rep = 11 + static_cast<int>(bits(s, 7));
            if (i + rep > nlen + ndist) return false;
            while (rep--) l[i++] = v;
        }
        if (l[256] == 0) return false;  // no end-of-block code
        // incomplete codes are allowed (a single distance code, for example)
        return build(&s->lit, l, nlen) && build(&s->dist, l + nlen, ndist);
    }
}

uint32_t retropico::crc32(uint32_t crc, const uint8_t *buf, uint32_t len) {
    if (!s_crcInit) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            s_crcTable[i] = c;
        }
        s_crcInit = true;
    }
    crc = ~crc;
    while (len--) crc = s_crcTable[(crc ^ *buf++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

bool retropico::inflateStream(const InflateIo &io, int method, uint32_t *crc, uint32_t *size) {
    if (method != 0 && method != 8) return false;
    auto *s = static_cast<State *>(malloc(sizeof(State)));
    if (!s) return false;
    s->io = &io;
    s->inPos = s->inLen = 0;
    s->overrun = 0;
    s->inEnd = s->err = false;
    s->bitBuf = s->bitCnt = 0;
    s->outPos = 0;
    s->crc = 0;

    bool ok = true;
    if (method == 0) {
        // stored: copy through the window (same 4 KB blocks)
        for (;;) {
            const int32_t n = io.read(io.ctx, s->in, IN_SIZE);
            if (n < 0) ok = false;
            if (n <= 0) break;
            for (int32_t i = 0; i < n && ok; i++) ok = put(s, s->in[i]);
            if (!ok) break;
        }
    } else {
        bool last = false;
        while (ok && !last) {
            last = bits(s, 1);
            const uint32_t type = bits(s, 2);
            if (type == 0) {
                // stored block: byte aligned LEN, NLEN
                s->bitBuf >>= s->bitCnt & 7;
                s->bitCnt -= s->bitCnt & 7;
                const uint32_t len = bits(s, 16);
                const uint32_t nlen = bits(s, 16);
                if ((len ^ 0xffff) != nlen) ok = false;
                for (uint32_t i = 0; i < len && ok; i++) ok = put(s, static_cast<uint8_t>(bits(s, 8)));
            } else if (type == 1) {
                ok = fixedTables(s) && codes(s);
            } else if (type == 2) {
                ok = dynamicTables(s) && codes(s);
            } else ok = false;
            if (s->err) ok = false;
        }
    }

    // the last, partial block
    const uint32_t tail = s->outPos & (BLOCK - 1);
    if (ok && tail) {
        const uint8_t *blk = &s->win[(s->outPos - tail) & WIN_MASK];
        s->crc = crc32(s->crc, blk, tail);
        ok = io.write(io.ctx, blk, static_cast<int32_t>(tail));
    }
    if (crc) *crc = s->crc;
    if (size) *size = s->outPos;
    free(s);
    return ok;
}
