// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Keep a short list of camera fields owned by the reader. Follow at most
// the primary and Exif directories. Ignore invalid or unknown tag entries.
struct CameraTags {
    struct Field { const char *key; char value[128]; };
    Field fields[18];
    unsigned used;
    static char *number(char *dst, u32 v) {
        if (v>=10) dst=number(dst,v/10);
        *dst++=char('0'+v%10);
        *dst=0;
        return dst;
    }
    void extract(const u8 *p, size_t n) {
        if (n<14 || p[0]!='E'||p[1]!='x'||p[2]!='i'||p[3]!='f'||p[4]||p[5]) return;
        p+=6; n-=6;
        bool le=p[0]=='I';
        if (p[0]!=p[1] || (!le && p[0]!='M')) return;
        auto get16=[=](size_t i)->u32 { return le ? p[i]+256u*p[i+1] : 256u*p[i]+p[i+1]; };
        auto get32=[=](size_t i)->u32 {
            return le ? get16(i)+(get16(i+2)<<16) : (get16(i)<<16)+get16(i+2);
        };
        if (get16(2)!=42) return;
        size_t directory=get32(4);
        for (int pass=0; pass<2 && directory; ++pass) {
            if (directory>n-2) break;
            size_t count=get16(directory), at=directory+2;
            if (count>(n-at)/12) break;
            directory=0;
            for (size_t i=0; i<count && used<18; ++i, at+=12) {
                u32 type=get16(at+2), items=get32(at+4);
                if (!items) continue;
                const char *key=nullptr;
                switch (get16(at)) {
                case 0x010e: key="Description"; break;
                case 0x010f: key="Camera make"; break;
                case 0x0110: key="Camera model"; break;
                case 0x0112: key="EXIF orientation"; break;
                case 0x0131: key="Software"; break;
                case 0x0132: key="Modified"; break;
                case 0x013b: key="Artist"; break;
                case 0x8298: key="Copyright"; break;
                case 0x829a: key="Exposure (s)"; break;
                case 0x829d: key="Aperture (f-number)"; break;
                case 0x8769: if (!pass && type==4 && items==1) directory=get32(at+8); continue;
                case 0x8827: key="ISO"; break;
                case 0x9003: key="Date taken"; break;
                case 0x920a: key="Focal length (mm)"; break;
                case 0xa434: key="Lens"; break;
                default: continue;
                }
                char *v=fields[used].value;
                if (type==2) {
                    size_t pos=items<=4 ? at+8 : get32(at+8);
                    if (pos>n || items>n-pos || !p[pos]) continue;
                    size_t j=0;
                    for (; j<127 && j<items && p[pos+j]; ++j)
                        v[j]=p[pos+j]>=32 && p[pos+j]<127 ? char(p[pos+j]) : ' ';
                    v[j]=0;
                } else if (type==3 && items==1) number(v,get16(at+8));
                else if (type==4 && items==1) number(v,get32(at+8));
                else if (type==5 && items==1) {
                    size_t pos=get32(at+8);
                    if (pos>n-8 || !get32(pos+4)) continue;
                    u32 a=get32(pos), b=get32(pos+4);
                    if (a && a<b && b%a==0) {
                        *v++='1'; *v++='/'; number(v,b/a);
                    } else {
                        v=number(v,a/b);
                        u32 part=u32(u64(a%b)*1000/b);
                        if (part) {
                            *v++='.';
                            for (u32 unit=100; unit && part; unit/=10) {
                                *v++=char('0'+part/unit);
                                part%=unit;
                            }
                            *v=0;
                        }
                    }
                } else continue;
                fields[used++].key=key;
            }
        }
    }
};
