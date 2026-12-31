// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "entropy.hpp"
namespace {
// B[x][k] = cos((2x+1)k*pi/16) / 2, with column zero divided by sqrt(2).
constexpr double basis[8][8] = {
    {0.353553390593274, 0.490392640201615, 0.461939766255643, 0.415734806151273, 0.353553390593274, 0.277785116509801, 0.191341716182545, 0.097545161008064},
    {0.353553390593274, 0.415734806151273, 0.191341716182545, -0.097545161008064, -0.353553390593274, -0.490392640201615, -0.461939766255643, -0.277785116509801},
    {0.353553390593274, 0.277785116509801, -0.191341716182545, -0.490392640201615, -0.353553390593274, 0.097545161008064, 0.461939766255643, 0.415734806151273},
    {0.353553390593274, 0.097545161008064, -0.461939766255643, -0.277785116509801, 0.353553390593274, 0.415734806151273, -0.191341716182545, -0.490392640201615},
    {0.353553390593274, -0.097545161008064, -0.461939766255643, 0.277785116509801, 0.353553390593274, -0.415734806151273, -0.191341716182545, 0.490392640201615},
    {0.353553390593274, -0.277785116509801, -0.191341716182545, 0.490392640201615, -0.353553390593273, -0.097545161008065, 0.461939766255644, -0.415734806151272},
    {0.353553390593274, -0.415734806151273, 0.191341716182545, 0.097545161008064, -0.353553390593274, 0.490392640201615, -0.461939766255644, 0.277785116509802},
    {0.353553390593274, -0.490392640201615, 0.461939766255643, -0.415734806151272, 0.353553390593273, -0.277785116509801, 0.191341716182543, -0.097545161008063}
};
static int clip(int v) { return smaller(255,bigger(v,0)); }
static u8 sample_byte(double value) {
    return value <= -128 ? 0 : value >= 127 ? 255 : u8(value + 128.5);
}
static void inverse(const Coef *block, const u16 *quant, u8 *out, size_t stride) {
    double rows[8][8];
    for (int y=0; y<8; ++y) {
        const auto *line = block + y*8;
        bool dc_only = true;
        for (int i=1; i<8; ++i) if (line[i]) dc_only = false;
        for (int x=0; x<8; ++x) {
            double v = line[0]*double(quant[y*8])*basis[x][0];
            if (!dc_only)
                for (int k=1; k<8; ++k) v += line[k]*double(quant[y*8+k])*basis[x][k];
            rows[y][x] = v;
        }
    }
    for (int y=0; y<8; ++y) for (int x=0; x<8; ++x) {
        double v = 0;
        for (int k=0; k<8; ++k) v += rows[k][x]*basis[y][k];
        out[y*stride+x] = sample_byte(v);
    }
}
struct Plane {
    int id, hx, vy, table, dc, ac, predictor;
    int cols, rows, width, height;
    u16 quant[64];
    u8 precision[64];
    Coef *blocks;
    u8 *samples;
    size_t count() const { return size_t(cols)*rows*64; }
    void clear() {
        release(blocks, count()*sizeof(Coef)); blocks = nullptr;
        release(samples, count()); samples = nullptr;
    }
    bool unpack() {
        samples = static_cast<u8 *>(pages(count()));
        if (!samples) return false;
        for (int y=0; y<(height+7)/8; ++y)
            for (int x=0; x<(width+7)/8; ++x)
                inverse(blocks+64*(size_t(y)*cols+x),quant,
                        samples+size_t(y)*64*cols+x*8,cols*8);
        release(blocks,count()*sizeof(Coef));
        blocks = nullptr;
        return true;
    }
    int at(int x, int y, int hmax, int vmax) const {
        const size_t pitch = cols*8;
        if (hx==hmax && vy==vmax) return samples[y*pitch+x];
        // Chroma samples are centred on their sampling cells.
        const int fx = bigger(0,(2*x+1)*hx*128/hmax - 128);
        const int fy = bigger(0,(2*y+1)*vy*128/vmax - 128);
        const int x0 = smaller(width-1,fx>>8), x1 = smaller(width-1,x0+1);
        const int y0 = smaller(height-1,fy>>8), y1 = smaller(height-1,y0+1);
        const int a = fx & 255, b = fy & 255;
        const int top = samples[y0*pitch+x0]*(256-a) + samples[y0*pitch+x1]*a;
        const int bottom = samples[y1*pitch+x0]*(256-a) + samples[y1*pitch+x1]*a;
        return (top*(256-b) + bottom*b + 32768) >> 16;
    }
};

static int orientation(const u8 *v, size_t n) {
    if (n<14 || v[0]!='E' || v[1]!='x' || v[2]!='i' || v[3]!='f' || v[4] || v[5]) return 0;
    n -= 6; v += 6;
    const bool little = v[0]=='I';
    if (v[0]!=v[1] || (!little && v[0]!='M')) return 0;
    auto short_at = [=](size_t p) -> u32 { return little ? v[p]+v[p+1]*256 : word(v+p); };
    auto long_at = [=](size_t p) -> u32 {
        return little ? short_at(p) | (short_at(p+2)<<16) : (short_at(p)<<16) | short_at(p+2);
    };
    if (short_at(2) != 42) return 0;
    size_t offset = long_at(4);
    if (offset > n-2) return 0;
    const u32 entries = short_at(offset);
    offset += 2;
    if (entries > (n-offset)/12) return 0;
    for (u32 i=0; i<entries; ++i, offset+=12) {
        if (short_at(offset)==274 && short_at(offset+2)==3 && long_at(offset+4)==1) {
            const u32 value = short_at(offset+8);
            return value >= 1 && value <= 8 ? int(value) : 0;
        }
    }
    return 0;
}
} // namespace
