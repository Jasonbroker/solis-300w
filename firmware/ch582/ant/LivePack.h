#pragma once
#include "VirtualPack.h"

namespace sim {
// Telemetry only. The only writes on SMBus select a read register or read-only MAC query.
// BLE requests never supply an SMBus address, register, subcommand or argument.
struct Sample {
    uint16_t mv=0, cell[7]={}, temp=0, fet=0, soc=0, soh=0, cycles=0;
    uint16_t mode=0, design=0, designMv=0, full=0, left=0;
    int16_t rawMa=0;
    uint32_t op=0, safety=0, pf=0;
    uint8_t cells=0, scale=0, configured=0;
    bool df=false;
    uint8_t voltage[32]={}, current[32]={}, thermal[32]={};
    bool validate() {
        cells=0;
        unsigned sum=0;
        for(unsigned i=0;i<7;i++) {
            if(!cell[i]) continue;
            if(i!=cells || cell[i]>5500 || i>=6) return false;
            ++cells;
            sum+=cell[i];
        }
        if(cells<2 || sum>mv+300u || mv>sum+300u || soc>100 ||
           (mode&0x8000) || !full || full==65535 || left==65535 ||
           temp<1800 || temp>4200 || !scale || scale>100 || !design || design==65535) return false;
        return uint64_t(design)*scale*1000<=UINT32_MAX && uint64_t(full)*scale*1000<=UINT32_MAX && uint64_t(left)*scale*1000<=UINT32_MAX;
    }
    static int celsius(uint16_t dk) {
        int diff=dk*10-27315;
        return (diff+(diff<0?-50:50))/100;
    }
    uint32_t faults() const {
        uint32_t flags=0;
        const uint8_t map[]={4,1,13,13,14,15,14,14,16,16,16,16,8,9};
        for(unsigned i=0;i<sizeof map;i++) if(safety&(1u<<i)) flags|=1u<<map[i];
        if(safety&(1u<<16)) flags|=1u<<10;
        if(safety&(1u<<26)) flags|=1u<<11;
        if(safety&(1u<<27)) flags|=1u<<12;
        return flags;
    }
    size_t status(uint8_t *p) const {
        const int ma=int(rawMa)*scale;
        if(ma>3276700 || ma< -3276700) return 0;
        memset(p,0,160);
        p[0]=1; // read-only
        p[1]=(pf || safety)?5:(ma>=50?2:(ma<=-50?4:1));
        p[2]=1; p[3]=cells;
        put32(p+4,faults());
        size_t at=28;
        auto w=[&](uint16_t v){ put16(p+at,v); at+=2; };
        auto d=[&](uint32_t v){ put32(p+at,v); at+=4; };
        unsigned hi=0,lo=0,sum=0;
        for(unsigned i=0;i<cells;i++) {
            w(cell[i]); sum+=cell[i];
            if(cell[i]>cell[hi]) hi=i;
            if(cell[i]<cell[lo]) lo=i;
        }
        w(celsius(temp)); w(fet>=1800 && fet<=4200?celsius(fet):0); w(0);
        w((mv+5)/10); w((ma+(ma<0?-50:50))/100); w(soc); w(soh<=100?soh:0);
        p[at++]=(op>>1)&1; p[at++]=(op>>2)&1; w((op&(1u<<28))?4:0);
        d(uint32_t(full)*scale*1000); d(uint32_t(left)*scale*1000);
        d(0); d(int64_t(mv)*ma/1000000); d(0); d(0);
        w(cell[hi]); w(hi+1); w(cell[lo]); w(lo+1); w(cell[hi]-cell[lo]); w(sum/cells);
        w(0); w(0); w(0); w(0); w(0xfaf5);
        d(0); d(0); d(0); d(0);
        return at;
    }
};

struct LivePack {
    Sample sample;
    uint32_t captured=0;
    bool valid=false;
    bool fresh(uint32_t now) const { return valid && now-captured<1500; }
    // Reserved values in the read-only parameter view deliberately stay unconfigured.
    void settings(uint16_t a,uint8_t n,uint8_t *out) const {
        uint8_t view[768];
        memset(view,0xff,sizeof view);
        if(sample.df) {
            const auto *v=sample.voltage, *c=sample.current, *t=sample.thermal;
            // A single ANT threshold cannot represent distinct TI temperature zones.
            for(unsigned i=0;i<2;i++) {
                const uint8_t *group=v+(i?21:10);
                bool same=true;
                for(unsigned k=1;k<5;k++) if(u16(group+k*2)!=u16(group)) same=false;
                if(same) put16(view+2*i,u16(group));
            }
            put16(view+12,u16(v)); put16(view+14,u16(v+3));
            for(unsigned i=0;i<5;i++) {
                put16(view+56+4*i,Sample::celsius(u16(t+5*i)));
                put16(view+58+4*i,Sample::celsius(u16(t+5*i+3)));
            }
            int occ=int16_t(u16(c))*sample.scale, ocd=-int16_t(u16(c+9))*sample.scale;
            if(occ>0) { put16(view+104,(occ+50)/100); put16(view+106,c[2]); }
            if(ocd>0) { put16(view+108,(ocd+50)/100); put16(view+110,c[11]); }
        }
        put16(view+154,sample.cells);
        put32(view+162,uint32_t(sample.design)*sample.scale*1000);
        put32(view+166,uint32_t(sample.left)*sample.scale*1000);
        memset(view+262,0,32); memcpy(view+262,"LBDZ-BQ40Z80",12);
        memset(view+620,0,48); memcpy(view+620,"BQ40Z80",7);
        memcpy(view+636,"LBDZ-READONLY",13); memcpy(view+652,"LBDZ-BLE-RO",11);
        memset(view+736,0,32); memcpy(view+736,"LBDZ-BQ40Z80",12);
        memset(out,0xff,n);
        if(a<sizeof view) memcpy(out,view+a,n<sizeof view-a?n:sizeof view-a);
    }
};
}
