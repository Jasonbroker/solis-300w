#pragma once
#define BQ_LIVE
#include "ant/AntProtocol.h"
#include "profile.h"

namespace bridge {
using sim::put16;
using sim::put32;
using sim::u16;
using sim::u32;

// A project-specific service-data tag, not a credential. Change together on both ends.
constexpr uint8_t tag[]={0xe0,0xff,'S','B',1,0x62,0xb9,0x3a,0x71};
constexpr uint8_t uuid[]={0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,
                          0x91,0x45,0xf7,0xcd,0x40,0x30,0x15,0x50};
inline bool matches(const uint8_t *p,unsigned n) {
    while(n && *p && *p<n) {
        unsigned len=1+*p;
        if(len==sizeof(tag)+2 && p[1]==0x16 && !memcmp(p+2,tag,sizeof(tag))) return true;
        n-=len; p+=len;
    }
    return false;
}
inline uint8_t pec(uint8_t c,uint8_t b) {
    c^=b;
    for(int i=0;i<8;i++) c=(c<<1)^((c&128)?7:0);
    return c;
}
inline uint8_t readPec(uint8_t reg,const uint8_t *p,unsigned n) {
    uint8_t c=pec(pec(pec(0,0x16),reg),0x17);
    while(n--) c=pec(c,*p++);
    return c;
}

struct Data {
    sim::Sample s;
    uint16_t empty=65535,charge=65535;
    uint8_t temperatures[16]={};
    uint16_t seq=0;
};
// Little endian wire format. Keep gauge units until each consumer converts them.
constexpr unsigned size=76;
inline void encode(const Data &d,uint8_t *p) {
    auto &s=d.s;
    p[0]='S'; p[1]=1; put16(p+2,d.seq); p[4]=s.cells; p[5]=s.scale;
    put16(p+6,s.mv); put16(p+8,s.rawMa); put16(p+10,s.temp);
    put16(p+12,s.soc); put16(p+14,s.soh); put16(p+16,s.cycles);
    put16(p+18,s.left); put16(p+20,s.full); put16(p+22,s.design);
    put16(p+24,s.designMv); put16(p+26,d.empty); put16(p+28,d.charge);
    for(unsigned i=0;i<6;i++) put16(p+30+2*i,s.cell[i]);
    put32(p+42,s.op); put32(p+46,s.safety); put32(p+50,s.pf);
    memcpy(p+54,d.temperatures,16);
    memcpy(p+70,tag+5,4);
    put16(p+74,sim::crc(p,74));
}
inline bool decode(const uint8_t *p,unsigned n,Data &d) {
    if(n!=size || p[0]!='S' || p[1]!=1 || memcmp(p+70,tag+5,4) ||
       u16(p+74)!=sim::crc(p,74)) return false;
    auto &s=d.s;
    d.seq=u16(p+2); s.scale=p[5]; s.mv=u16(p+6);
    s.rawMa=int16_t(u16(p+8)); s.temp=u16(p+10);
    s.soc=u16(p+12); s.soh=u16(p+14); s.cycles=u16(p+16);
    s.left=u16(p+18); s.full=u16(p+20); s.design=u16(p+22);
    s.designMv=u16(p+24); d.empty=u16(p+26); d.charge=u16(p+28);
    for(unsigned i=0;i<6;i++) s.cell[i]=u16(p+30+2*i);
    s.op=u32(p+42); s.safety=u32(p+46); s.pf=u32(p+50);
    memcpy(d.temperatures,p+54,16); s.fet=u16(p+66);
    return s.validate() && s.cells==p[4] && s.soh<=100;
}

// Only the subset read by Solis. Unknown writes can only invalidate a selector.
// Capacities stay raw for PD's bq_scale. Its signed current input already expects mA.
struct Proxy {
    Data data;
    bool valid=false,seen=false;
    uint32_t last=0;
    uint16_t mac=0xffff,session=0;
    bms_profile profile() const {
        // Only the Solis V1 BQ adapter passes decode() in this firmware.
        return {BMS_BQ40Z80,BMS_LINK_SOLIS_V1,1,data.s.cells,data.s.scale,
                BMS_PACK|BMS_CELLS|BMS_CURRENT|BMS_SOC|BMS_HEALTH|BMS_CAPACITY|
                BMS_CYCLES|BMS_TEMPERATURE|BMS_STATUS,session};
    }
    void clear() { valid=seen=false; mac=0xffff; }
    bool accept(const uint8_t *p,unsigned n,uint32_t now) {
        Data next;
        if(!decode(p,n,next)) { valid=false; return false; }
        // Int16 mA is the limit of the PD driver. Do not let an overflow keep
        // a previous current alive while other fields still report online.
        const int ma=int(next.s.rawMa)*next.s.scale;
        if(ma<INT16_MIN || ma>INT16_MAX) { valid=false; return false; }
        const uint16_t advance=next.seq-data.seq;
        if(seen && (!advance || advance>=0x8000)) return false;
        if(!fresh(now) || next.s.cells!=data.s.cells || next.s.scale!=data.s.scale) {
            ++session;
            mac=0xffff;
        }
        data=next; last=now; valid=seen=true;
        return true;
    }
    bool fresh(uint32_t now) const { return valid && now-last<1800; }
    void select(const uint8_t *p,unsigned n) {
        if(n==1 && p[0]==0x44) return;
        mac=n==3 && p[0]==0 ? u16(p+1) : 0xffff;
    }
    unsigned reply(uint8_t cmd,uint8_t *p,uint32_t now) const {
        if(!fresh(now)) return 0;
        auto &s=data.s;
        uint16_t word;
        switch(cmd) {
        case BMS_PROFILE_CMD:
            bms_profile_encode(p,profile());
            return BMS_PROFILE_SIZE;
        case 0x08: word=s.temp;break;
        case 0x09: word=s.mv;break;
        case 0x0a: {
            int ma=int(s.rawMa)*s.scale;
            if(ma<INT16_MIN || ma>INT16_MAX) return 0;
            word=uint16_t(ma);break;
        }
        case 0x0d: word=s.soc;break;
        case 0x0f: word=s.left;break;
        case 0x10: word=s.full;break;
        case 0x12: word=data.empty;break;
        case 0x13: word=data.charge;break;
        case 0x17: word=s.cycles;break;
        case 0x18: word=s.design;break;
        case 0x19: word=s.designMv;break;
        case 0x4f: word=s.soh;break;
        case 0x44:
            put16(p+1,mac);
            switch(mac) {
            case 0x54: p[0]=6; put32(p+3,s.op|0x300u);break; // proxy is always sealed
            case 0x51: p[0]=6; put32(p+3,s.safety);break;
            case 0x53: p[0]=6; put32(p+3,s.pf);break;
            case 0x71:
                p[0]=10;
                for(unsigned i=0;i<4;i++) put16(p+3+2*i,s.cell[i]);
                break;
            case 0x7b:
                p[0]=10; put16(p+3,s.cell[4]); memset(p+5,0xff,4); put16(p+9,s.cell[5]);break;
            case 0x72: p[0]=18; memcpy(p+3,data.temperatures,16);break;
            default: return 0;
            }
            p[p[0]+1]=readPec(cmd,p,p[0]+1);
            return p[0]+2;
        default:return 0;
        }
        put16(p,word); p[2]=readPec(cmd,p,2);
        return 3;
    }
};
}
