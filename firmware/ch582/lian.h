#pragma once
#include <stdint.h>
#include "lian_pages.h"
#include <string.h>

namespace la {
constexpr unsigned size=42, report=49, list=50;
constexpr uint8_t address=0x2c,command=0xa1;
inline uint16_t crc(const uint8_t *p,unsigned n) {
    uint16_t c=0;
    while(n--) {
        c^=uint16_t(*p++)<<8;
        for(int i=0;i<8;i++) c=(c<<1)^((c&0x8000)?0x1021:0);
    }
    return c;
}
inline uint16_t be(const uint8_t *p) { return (p[0]<<8)|p[1]; }
inline uint32_t wide(const uint8_t *p) { return (uint32_t(be(p))<<16)|be(p+2); }
inline void put(uint8_t *p,uint16_t x) { p[0]=x>>8; p[1]=x; }
inline void query(uint8_t *p,unsigned cells) {
    p[0]=0x16;p[1]=3;put(p+2,cells?32:0);put(p+4,cells?cells:31);
    uint16_t c=crc(p,6);p[6]=c;p[7]=c>>8;
}
// id = brand, six address bytes in controller order, 24-bit display suffix.
inline bool identify(const uint8_t *ad,unsigned n,const uint8_t *addr,uint8_t *id) {
    unsigned number=0;
    uint8_t brand=0;
    while(n && *ad && *ad<n) {
        unsigned len=*ad+1;
        // Some boards label a full name as shortened or include a NUL.
        // Still require the full serial. Never connect by vendor data alone.
        unsigned end=len;
        while(end>19 && ad[end-1]==0) --end;
        if((ad[1]==8 || ad[1]==9) && end==19 && !memcmp(ad+2,"LABMS-",6)) {
            for(int i=8;i<14;i++) if(!((ad[i]>='0' && ad[i]<='9') ||
                                        (ad[i]>='A' && ad[i]<='Z'))) return false;
            for(int i=14;i<19;i++) {
                if(ad[i]<'0' || ad[i]>'9') return false;
                number=10*number+ad[i]-'0';
            }
            brand=3;break;
        }
        ad+=len;n-=len;
    }
    if(!brand) return false;
    id[0]=brand;memcpy(id+1,addr,6);
    id[7]=number>>16; put(id+8,number);
    return true;
}
// A transaction is a 31-register summary followed by that pack's cell block.
// Only the complete pair is exported. A bad or missing reply ends the transaction.
struct Pair {
    uint8_t buf[69]{},data[size]{};
    unsigned used=0,cells=0;
    enum Result { Error,More,Summary,Complete };
    Result append(const uint8_t *p,unsigned n) {
        const unsigned bytes=cells?cells*2:62;
        if(!n || used+n>bytes+7) return Error;
        memcpy(buf+used,p,n); used+=n;
        if(used<bytes+7) return More;
        used=0;
        if(buf[0]!=22 || buf[1]!=3 || be(buf+2)!=(cells?32:0) || buf[4]!=bytes ||
           crc(buf,bytes+5)!=(buf[bytes+5]|(buf[bytes+6]<<8))) return Error;
        const uint8_t *v=buf+5;
        if(!cells) {
            uint32_t mv=wide(v+8);
            int32_t ma=int32_t(wide(v+12));
            if(v[48]<2 || v[48]>6 || v[41]>100 || !mv || mv>33000 ||
               ma< -500000 || ma>500000 || wide(v+16)>1000000) return Error;
            // Local metadata. The legacy A1 report starts at data[10].
            data[0]=la_status(v+20,v[48]);
            data[10]=cells=v[48];data[11]=v[41];put(data+12,mv);
            memcpy(data+14,v+12,8); // mA, remaining mAh
            memcpy(data+22,v+54,2); // full, units of 10 mAh
            memcpy(data+38,v,2);memcpy(data+40,v+4,2);
            memcpy(data+24,v+2,2); // first pack temperature in 0.1 K
            return Summary;
        }
        int sum=0;
        for(unsigned i=0;i<cells;i++) {
            unsigned mv=be(v+2*i);
            if(!mv || mv>5500) return Error;
            sum+=mv;
        }
        int delta=sum-be(data+12);
        if(delta< -300 || delta>300) return Error;
        memset(data+26,0,12);memcpy(data+26,v,bytes);
        cells=0;
        return Complete;
    }
};
inline void packet(uint8_t *out,const uint8_t *id,uint8_t state,uint8_t seq,const uint8_t *sample) {
    out[0]='L';out[1]='A';out[2]=1;out[3]=state;
    memcpy(out+4,id,10);out[14]=seq;
    if(state==3) memcpy(out+15,sample+10,32); else memset(out+15,0,32);
    put(out+47,crc(out,47));
}
}
