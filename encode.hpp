// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Interleaved baseline 4:4:4. Use the transpose of the reader's orthonormal
// IDCT basis. Only one 8x8 MCU and a bounded output buffer are resident.
struct JpegOutput {
    const InfiltratrFileSinkV1 &sink;
    u8 data[16384];
    size_t used=0, position=0;
    unsigned pending=0, bits=0;
    int previous[3]{};
    int status=OK;

    explicit JpegOutput(const InfiltratrFileSinkV1 &output) : sink(output) {}
    void flush() {
        if (!status && used) {
            if (used > format_limit-position) status=LIMIT;
            else status=sink.write_at(sink.context,position,data,used);
            position+=used;
        }
        used=0;
    }
    void byte(u8 n) {
        data[used++]=n;
        if (used==sizeof data) flush();
    }
    void pair(unsigned n) { byte(n>>8); byte(n); }
    void marker(u8 kind, unsigned size) { byte(255); byte(kind); pair(2+size); }
    static int step(unsigned k) {
        unsigned x=k%8, y=k/8;
        return 2+int((x*x+y*y+4)/8);
    }
    void header(unsigned width, unsigned height) {
        pair(0xffd8);
        marker(0xe0,14);
        constexpr u8 jfif[]={'J','F','I','F',0,1,1,0,0,1,0,1,0,0};
        for (u8 v : jfif) byte(v);
        marker(0xdb,65); byte(0);
        for (u8 k : zigzag) byte(step(k));
        marker(0xc0,15); byte(8); pair(height); pair(width); byte(3);
        for (unsigned k=1; k<=3; ++k) { byte(k); byte(0x11); byte(0); }
        // One DC codebook, then one AC book. EOB uses two bits, small
        // nonzero coefficients four, and all remaining symbols nine.
        marker(0xc4,17+12+17+162);
        byte(0);
        for (int i=1; i<=16; ++i) byte(i==4 ? 12 : 0);
        for (int i=0; i<12; ++i) byte(i);
        byte(16);
        for (int i=1; i<=16; ++i) byte(i==2 ? 1 : i==4 ? 4 : i==9 ? 157 : 0);
        byte(0);
        for (int run=0; run<16; ++run)
            for (int n=1; n<=10; ++n) byte(run*16+n);
        byte(0xf0);
        marker(0xda,10); byte(3);
        for (int i=1; i<=3; ++i) { byte(i); byte(0); }
        byte(0); byte(63); byte(0);
    }
    void put(unsigned code, unsigned n) {
        pending=(pending<<n) | (code&((1u<<n)-1));
        bits+=n;
        while (bits>=8) {
            bits-=8;
            const u8 value=u8(pending>>bits);
            byte(value);
            if (value==255) byte(0);
        }
    }
    static unsigned category(int value) {
        unsigned n=0;
        for (int x=__builtin_abs(value); x; x>>=1) ++n;
        return n;
    }
    void block(const double input[64], unsigned channel) {
        double rows[64];
        for (int y=0; y<8; ++y) for (int u=0; u<8; ++u) {
            double sum=0;
            for (int x=0; x<8; ++x) sum+=input[8*y+x]*basis[x][u];
            rows[8*y+u]=sum;
        }
        unsigned zeros=0;
        for (u8 k : zigzag) {
            double sum=0;
            for (int y=0; y<8; ++y) sum+=rows[8*y+k%8]*basis[y][k/8];
            int v=int(sum/step(k)+(sum<0 ? -.5 : .5));
            if (!k) {
                const int delta=v-previous[channel];
                previous[channel]=v;
                v=delta;
                put(category(v),4);
            } else {
                if (!v) { ++zeros; continue; }
                while (zeros>=16) { put(256+156,9); zeros-=16; }
                const unsigned index=zeros*10+category(v)-1;
                if (index<4) put(4+index,4);
                else put(256+index-4,9);
                zeros=0;
            }
            put(unsigned(v-(v<0)),category(v));
        }
        if (zeros) put(0,2);
    }
    void mcu(const InfiltratrSurface &s, size_t left, size_t top) {
        double values[3][64];
        for (unsigned i=0; i<64; ++i) {
            const u32 p=s.pixels[smaller(s.height-1,top+i/8)*s.width+smaller(s.width-1,left+i%8)];
            // Composite transparent pixels on white for a format without alpha.
            const double alpha=(p>>24)/255.0;
            auto colour=[=](u8 v) { return 255+(int(v)-255)*alpha; };
            const double r=colour(p>>16), g=colour(p>>8), b=colour(p);
            const double y=.299*r+.587*g+.114*b;
            values[0][i]=y-128;
            values[1][i]=(b-y)/1.772;
            values[2][i]=(r-y)/1.402;
        }
        for (unsigned c=0; c<3; ++c) block(values[c],c);
    }
};
int32_t encode(const InfiltratrSurface *s, const InfiltratrFileSinkV1 *out) {
    if (!valid(s) || !out || !out->write_at) return INVALID;
    if (s->width>65535 || s->height>65535) return LIMIT;
    JpegOutput jpg(*out);
    jpg.header(s->width,s->height);
    for (size_t y=0; y<s->height && !jpg.status; y+=8) {
        for (size_t x=0; x<s->width && !jpg.status; x+=8) jpg.mcu(*s,x,y);
        if (!jpg.status && out->progress && out->progress(out->context,smaller(y+8,s->height),s->height))
            return INFILTRATR_FILE_CANCELLED;
    }
    if (jpg.bits) jpg.put(255,8-jpg.bits);
    jpg.pair(0xffd9);
    jpg.flush();
    return jpg.status;
}
