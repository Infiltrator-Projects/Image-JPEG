// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "storage.hpp"

namespace {
constexpr u8 zigzag[64] = {
     0, 1, 8,16, 9, 2, 3,10,17,24,32,25,18,11, 4, 5,
    12,19,26,33,40,48,41,34,27,20,13, 6, 7,14,21,28,
    35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
    58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63
};
static u16 word(const u8 *p) { return (u16(p[0]) << 8) | p[1]; }

// Only fetch when the next bit is needed. This leaves the following
// marker intact at the end of a scan or at a restart interval.
struct Entropy {
    const u8 *p, *end;
    unsigned left = 0, byte = 0;
    bool good = true;
    unsigned bit() {
        if (!left) {
            if (p == end) { good = false; return 0; }
            byte = *p++;
            if (byte == 255) {
                if (p == end || *p != 0) { good = false; return 0; }
                ++p;
            }
            left = 8;
        }
        return (byte >> --left) & 1;
    }
    int take(int n) {
        int v = 0;
        for (int i=0; i<n; ++i) v = v*2 + int(bit());
        return v;
    }
    int signed_bits(int n) {
        if (!n) return 0;
        const int v = take(n);
        return v < (1<<(n-1)) ? v - ((1<<n)-1) : v;
    }
    bool restart(unsigned index) {
        left = 0;
        if (p == end || *p != 255) return false;
        while (p != end && *p == 255) ++p;
        return p != end && *p++ == 0xd0 + (index & 7);
    }
};
struct Codebook {
    unsigned first[16], counts[16], offsets[16];
    u8 values[256];
    bool ready;
    bool load(const u8 *&p, const u8 *end) {
        if (end-p < 16) return false;
        unsigned code = 0, total = 0;
        for (unsigned i=0; i<16; ++i) {
            first[i] = code;
            offsets[i] = total;
            counts[i] = p[i];
            total += p[i]; code += p[i];
            if (code >= (2u << i)) return false;
            code *= 2;
        }
        p += 16;
        if (!total || total > 256 || size_t(end-p) < total) return false;
        for (unsigned i=0; i<total; ++i) values[i] = *p++;
        ready = true;
        return true;
    }
    int read(Entropy &stream) const {
        unsigned code = 0;
        for (int i=0; i<16; ++i) {
            code = code*2 + stream.bit();
            const auto index = code - first[i];
            if (index < counts[i]) return values[offsets[i]+index];
        }
        return -1;
    }
};

using Coef = int16_t;
struct Scan {
    int start, stop, high, low;
    unsigned remaining = 0;
    bool progressive;

    // Refinement scans emit a correction bit for every coefficient that
    // was already nonzero, even inside a run or after an end-of-band code.
    bool refine(Entropy &bits, const Codebook &ac, Coef *block) {
        const int step = 1 << low;
        int k = start;
        auto correct = [&](Coef &v) {
            if (bits.bit() && !(__builtin_abs(int(v)) & step)) {
                const int adjusted = v + (v < 0 ? -step : step);
                if (adjusted < -32767 || adjusted > 32767) return false;
                v = Coef(adjusted);
            }
            return bits.good;
        };
        while (!remaining && k <= stop) {
            const int symbol = ac.read(bits);
            if (symbol < 0 || !bits.good) return false;
            int skip = symbol >> 4;
            const int size = symbol & 15;
            if (!size && skip < 15) {
                remaining = unsigned((1 << skip) + bits.take(skip));
                break;
            }
            if (size > 1) return false;
            const int new_value = size ? (bits.bit() ? step : -step) : 0;
            for (;;) {
                if (k > stop) return false;
                Coef &v = block[zigzag[k++]];
                if (v) { if (!correct(v)) return false; }
                else if (!skip) { v = Coef(new_value); break; }
                else --skip;
            }
        }
        if (remaining) {
            --remaining;
            for (; k<=stop; ++k) {
                Coef &v = block[zigzag[k]];
                if (v && !correct(v)) return false;
            }
        }
        return bits.good;
    }

    bool read(Entropy &bits, const Codebook &dc, const Codebook &ac, int &predictor, Coef *block) {
        if (start == 0) {
            if (high) {
                if (bits.bit()) block[0] |= Coef(1 << low);
            } else {
                const int n = dc.read(bits);
                if (n < 0 || n > 11) return false;
                predictor += bits.signed_bits(n);
                const i64 value = i64(predictor) * (1 << low);
                if (value < -32767 || value > 32767) return false;
                block[0] = Coef(value);
            }
            if (!stop) return bits.good;
        }
        if (high) return refine(bits, ac, block);
        if (remaining) { --remaining; return true; }
        int k = bigger(1, start);
        while (k <= stop) {
            const int symbol = ac.read(bits);
            if (symbol < 0 || !bits.good) return false;
            const int run = symbol >> 4, n = symbol & 15;
            if (!n) {
                if (run == 15) {
                    k += 16;
                    if (k > stop + 1) return false;
                    continue;
                }
                if (run && !progressive) return false;
                remaining = unsigned((1 << run) + bits.take(run) - 1);
                break;
            }
            k += run;
            if (k > stop || n > 10) return false;
            const int value = bits.signed_bits(n) * (1 << low);
            if (value < -32767 || value > 32767) return false;
            block[zigzag[k++]] = Coef(value);
        }
        return bits.good;
    }
};
} // namespace
