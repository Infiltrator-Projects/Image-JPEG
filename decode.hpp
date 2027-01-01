// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "transform.hpp"
namespace {
constexpr size_t probe_bytes = 32, format_limit = max_input;
static bool matches(const u8 *p, size_t n) { return n>=3 && p[0]==255 && p[1]==216 && p[2]==255; }

struct JPEG {
    Plane comp[4];
    Codebook dc[4], ac[4];
    u16 qt[4][64];
    int width, height, nc, max_h, max_v, cols, rows, restart;
    int adobe, orient;
    unsigned scans;
    bool progressive;
    size_t work;
    ~JPEG() { for (auto &c : comp) c.clear(); }

    int frame(const u8 *p, size_t len, bool multi) {
        if (nc || len < 6) return BAD;
        if (p[0] != 8) return UNAVAILABLE;
        progressive = multi;
        height = word(p+1); width = word(p+3); nc = p[5];
        if (!width || !height || len != size_t(6+3*nc)) return BAD;
        if (nc != 1 && nc != 3 && nc != 4) return UNAVAILABLE;
        if (size_t(width)*height > max_pixels) return LIMIT;
        int sum = 0;
        for (int i=0; i<nc; ++i) {
            auto &c = comp[i];
            c.id = p[6+3*i];
            for (int j=0; j<i; ++j) if (comp[j].id == c.id) return BAD;
            c.hx = p[7+3*i] >> 4; c.vy = p[7+3*i] & 15;
            c.table = p[8+3*i];
            if (c.hx<1 || c.hx>4 || c.vy<1 || c.vy>4 || c.table > 3) return BAD;
            max_h = bigger(max_h, c.hx); max_v = bigger(max_v, c.vy);
            sum += c.hx*c.vy;
        }
        if (sum > 10 && nc>1) return BAD;
        cols = (width+8*max_h-1)/(8*max_h);
        rows = (height+8*max_v-1)/(8*max_v);
        size_t total = 0;
        for (int i=0; i<nc; ++i) {
            auto &c = comp[i];
            c.cols = cols*c.hx; c.rows = rows*c.vy;
            c.width = (width*c.hx+max_h-1)/max_h;
            c.height = (height*c.vy+max_v-1)/max_v;
            total += c.count();
            if (total > 160u*1024*1024) return LIMIT;
            c.blocks = static_cast<Coef *>(pages(c.count()*sizeof(Coef)));
            if (!c.blocks) return NOMEM;
        }
        return OK;
    }
    int scan(const u8 *p, size_t len, const u8 *&cursor, const u8 *end) {
        if (!nc || !len || !p[0] || p[0] > nc || len != size_t(4+2*p[0])) return BAD;
        if (++scans > 256) return LIMIT;
        const int n = p[0];
        const auto *spec = p+1+2*n;
        Scan band{spec[0],spec[1],spec[2]>>4,spec[2]&15,0,progressive};
        if (band.start>band.stop || band.stop>63 || band.high>13 || band.low>13) return BAD;
        if (progressive) {
            if ((!band.start && band.stop) || (band.start && n!=1) ||
                (band.high && band.high != band.low+1)) return BAD;
        } else if (band.start || band.stop != 63 || band.high || band.low) return BAD;
        Plane *order[4]{};
        for (int i=0; i<n; ++i) {
            for (int j=0; j<nc; ++j) if (comp[j].id==p[1+2*i]) order[i] = &comp[j];
            if (!order[i]) return BAD;
            Plane &c = *order[i];
            c.dc = p[2+2*i]>>4; c.ac = p[2+2*i]&15; c.predictor = 0;
            if (c.dc>=4 || c.ac>=4 || !qt[c.table][0]) return BAD;
            if (!band.start && !band.high && !dc[c.dc].ready) return BAD;
            if (band.stop && !ac[c.ac].ready) return BAD;
            if (band.start && !c.precision[0]) return BAD;
            if (!c.precision[0])
                for (int k=0; k<64; ++k) c.quant[k] = qt[c.table][k];
            for (int k=band.start; k<=band.stop; ++k) {
                if (c.precision[k] != (band.high ? band.high+1 : 0)) return BAD;
                c.precision[k] = u8(band.low+1);
            }
            work += (c.count()/64) * (band.stop-band.start+1);
            if (work > 768u*1024*1024) return LIMIT;
        }
        Entropy bits{cursor,end};
        const int mx = n==1 ? (order[0]->width+7)/8 : cols;
        const int my = n==1 ? (order[0]->height+7)/8 : rows;
        unsigned rst = 0;
        int since = 0;
        for (int y=0; y<my; ++y) for (int x=0; x<mx; ++x) {
            if (restart && since == restart) {
                if (band.remaining || !bits.restart(rst++)) return BAD;
                since = 0;
                for (int i=0; i<n; ++i) order[i]->predictor = 0;
            }
            ++since;
            for (int i=0; i<n; ++i) {
                Plane &c = *order[i];
                const int nx = n==1 ? 1 : c.hx, ny = n==1 ? 1 : c.vy;
                for (int row=0; row<ny; ++row) for (int col=0; col<nx; ++col) {
                    const size_t index = size_t(ny*y+row)*c.cols + nx*x + col;
                    if (!band.read(bits,dc[c.dc],ac[c.ac],c.predictor,c.blocks+64*index)) return BAD;
                }
            }
        }
        cursor = bits.p;
        return bits.good && !band.remaining ? OK : BAD;
    }
    u32 pixel(int x, int y) const {
        auto channel = [&](int i) { return comp[i].at(x,y,max_h,max_v); };
        int r = channel(0), g = r, b = r;
        if (nc >= 3) {
            g = channel(1); b = channel(2);
            const bool rgb = adobe == 0 || (comp[0].id=='R' && comp[1].id=='G' && comp[2].id=='B');
            if ((nc==3 && !rgb) || (nc==4 && adobe==2)) {
                const int luma = r, u = g-128, v = b-128;
                r = clip(luma + ((91881*v+32768)>>16));
                g = clip(luma - ((22554*u+46802*v+32767)>>16));
                b = clip(luma + ((116130*u+32768)>>16));
            }
            if (nc == 4) {
                const int k = adobe < 0 ? 255-channel(3) : channel(3);
                auto ink = [=,this](int value) { return ((adobe==0 ? value : 255-value)*k+127)/255; };
                r = ink(r); g = ink(g); b = ink(b);
            }
        }
        return argb(255,r,g,b);
    }
    int finish(Picture &im) {
        if (!nc || !scans) return BAD;
        for (int i=0; i<nc; ++i) {
            if (!comp[i].precision[0]) return BAD;
            if (!comp[i].unpack()) return NOMEM;
        }
        const bool swap = orient>=5;
        const int status = im.allocate(swap ? height : width,swap ? width : height);
        if (status) return status;
        im.depth = 8;
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
            const int a = orient==2 || orient==3 || orient==7 || orient==8 ? width-1-x : x;
            const int b = orient==3 || orient==4 || orient==6 || orient==7 ? height-1-y : y;
            im.pixels[swap ? size_t(a)*im.w+b : size_t(b)*im.w+a] = pixel(x,y);
        }
        return OK;
    }
    int read(const u8 *data, size_t len, Picture &im) {
        if (!matches(data,len)) return BAD;
        const u8 *cursor = data+2, *end = data+len;
        adobe = -1; orient = 1;
        while (cursor < end) {
            if (*cursor!=255) return BAD;
            while (cursor < end && *cursor==255) ++cursor;
            if (cursor == end) return BAD;
            const int marker = *cursor++;
            if (marker == 0xd9) return finish(im);
            if (!marker || (marker>=0xd0 && marker<=0xd8) || end-cursor<2) return BAD;
            const int length = word(cursor);
            if (length<2 || length > end-cursor) return BAD;
            const u8 *p = cursor+2;
            cursor += length;
            const size_t n = length-2;
            int status = OK;
            if (marker==0xdb) {
                while (p < cursor) {
                    const int id = *p & 15, wide = *p++ >> 4;
                    if (id>3 || wide>1 || cursor-p < 64*(1+wide)) return BAD;
                    for (int i=0; i<64; ++i) {
                        u16 q = wide ? word(p) : *p;
                        if (!q) return BAD;
                        qt[id][zigzag[i]] = q;
                        p += 1+wide;
                    }
                }
            } else if (marker==0xc4) {
                while (p < cursor) {
                    const int id = *p++;
                    if (id & ~0x13) return BAD;
                    if (!(id&16 ? ac : dc)[id&3].load(p,cursor)) return BAD;
                }
            } else if (marker==0xdd) {
                if (n!=2) return BAD;
                restart = word(p);
            } else if (marker==0xe1) {
                im.camera.extract(p,n);
                const int direction = orientation(p,n);
                if (direction) orient = direction;
            } else if (marker==0xee && n>=12 && p[0]=='A' && p[1]=='d' && p[2]=='o' && p[3]=='b' && p[4]=='e') {
                adobe = p[11];
            } else if (marker>=0xc0 && marker<=0xc2) status = frame(p,n,marker==0xc2);
            else if (marker==0xda) status = scan(p,n,cursor,end);
            else if ((marker<0xe0 || marker>0xef) && marker!=0xfe) return UNAVAILABLE;
            if (status) return status;
        }
        return BAD;
    }
};
static int decode(const u8 *data, size_t length, Picture &im) {
    JPEG file{};
    return file.read(data,length,im);
}
} // namespace
