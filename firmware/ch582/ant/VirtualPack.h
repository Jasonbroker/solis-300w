#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace sim {
inline uint16_t u16(const uint8_t *p) { return p[0] | (uint16_t(p[1]) << 8); }
inline uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t(u16(p+2)) << 16); }
inline void put16(uint8_t *p, uint16_t x) { p[0]=x; p[1]=x>>8; }
inline void put32(uint8_t *p, uint32_t x) { put16(p,x); put16(p+2,x>>16); }

// Synthetic parameter image, in RAM only. This type has no transport or hardware I/O.
struct VirtualPack {
    uint8_t reg[768];
    bool discharge=true, charge=true;

    VirtualPack() {
        memset(reg,0xff,sizeof reg);
        const int16_t voltage[]={4200,4100,4250,4150,252,246,3000,3200,2800,3100,180,192,300,150,
                                 -1,-1,4150,4050,249,243,3100,3300,186,198,200,100};
        const int16_t temp[]={45,40,60,55,80,70,0,5,-10,-5,42,38,55,50,75,65,3,8,-5,0,0,0};
        const int16_t current[]={100,3,250,3,300,100,80,250,-1,-1,90,80,220,200,20,10};
        const int16_t balance[]={4100,4000,30,10,100,5};
        const int16_t curve[]={4200,4100,3900,3790,3750,3700,3650,3600,3500,3350,3000};
        words(0,voltage); words(56,temp); words(104,current); words(140,balance); words(174,curve);
        put16(reg+152,0xfaf1); put16(reg+154,6); put16(reg+156,0);
        put16(reg+158,2800); put16(reg+160,100);
        put32(reg+162,10000000); put32(reg+166,7200000); put32(reg+170,24000000);
        memset(reg+262,0,32); memcpy(reg+262,"SOLIS-SIM-0001",14);
        memset(reg+298,0,32);
        // Synthetic identifiers in the additional ranges requested by the WeChat client.
        memcpy(reg+528,"BT16ZMUB-260101S",16);
        memset(reg+576,0,16); memcpy(reg+576,"SIM-BMS-0001",12);
        memset(reg+652,0,16); memcpy(reg+652,"SIM-BLE-1.0",11);
        memset(reg+736,0,32); memcpy(reg+736,"SOLIS-SIM-0001",14);
        memset(reg+620,0,32); memcpy(reg+620,"16ZM",4); memcpy(reg+636,"16ZMUB00-260101S",16);
    }
    template<size_t N> void words(size_t addr,const int16_t (&data)[N]) {
        for(size_t i=0;i<N;++i) put16(reg+addr+2*i,data[i]);
    }

    bool write(uint16_t addr, const uint8_t *data, size_t len) {
        // Do not accept credentials, firmware, partial 32-bit fields or unknown commands.
        if (addr==262 && len==32) { memcpy(reg+addr,data,len); return true; }
        if (addr==162 || addr==166 || addr==170) {
            if(len!=4) return false;
            uint32_t x=u32(data), full=u32(reg+162);
            if (addr==162) {
                if(x<100000 || x>1000000000) return false;
                put32(reg+166,uint64_t(u32(reg+166))*x/full);
            }
            if(addr==166 && x>full) return false;
        } else {
            if(len!=2 || (addr&1)) return false;
            if(!(addr<52 || (addr>=56 && addr<100) || (addr>=104 && addr<136)
                 || (addr>=140 && addr<=160) || (addr>=174 && addr<196)
                 || (addr>=298 && addr<330))) return false;
            uint16_t x=u16(data);
            if(addr==154 && (x<3 || x>16)) return false;
            if(addr==152 && (x<0xfaf1 || x>0xfaf6)) return false;
            if((addr==132 || addr==134) && x>100) return false;
        }
        memcpy(reg+addr,data,len);
        return true;
    }

    // The variable-length section starts at payload byte 28, after four bit masks.
    size_t status(uint8_t *p, uint32_t seconds) const {
        const uint16_t cells=u16(reg+154);
        const int8_t delta[]={-4,2,0,4,-2,0};
        const uint32_t full=u32(reg+162), left=u32(reg+166);
        memset(p,0,160);
        p[0]=5; p[1]=1; p[2]=2; p[3]=cells; // simulated permission, idle, 2 probes
        size_t at=28;
        auto append16=[&](uint16_t v){ put16(p+at,v); at+=2; };
        auto append32=[&](uint32_t v){ put32(p+at,v); at+=4; };
        unsigned total=0, hi=0, lo=65535, hiIndex=0, loIndex=0;
        for(unsigned i=0;i<cells;i++) {
            unsigned v=3800+delta[i%6];
            if(v>hi) { hi=v; hiIndex=i+1; }
            if(v<lo) { lo=v; loIndex=i+1; }
            append16(v); total+=v;
        }
        append16(25); append16(26); append16(27); append16(26);
        append16((total+5)/10); append16(0); append16((uint64_t(left)*100+full/2)/full); append16(100);
        p[at++]=discharge?1:15; p[at++]=charge?1:15; append16(0);
        append32(full); append32(left); append32(u32(reg+170)/1000); append32(0); append32(seconds); append32(0);
        append16(hi); append16(hiIndex); append16(lo); append16(loIndex); append16(hi-lo); append16(total/cells);
        append16(0); append16(0); append16(0); append16(0); append16(u16(reg+152));
        append32(12000); append32(12000); append32(3600); append32(3600);
        return at;
    }
};
}
