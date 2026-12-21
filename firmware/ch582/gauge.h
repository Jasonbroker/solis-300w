#pragma once
#include "bridge.h"

namespace gauge {
// Optional, only for a separately verified SEALED pack.
#ifndef SEALED_SCALE
#define SEALED_SCALE 0
#endif
#ifndef SEALED_CELLS
#define SEALED_CELLS 0
#endif
static_assert((SEALED_SCALE==0 && SEALED_CELLS==0) ||
              (SEALED_SCALE>0 && SEALED_SCALE<=100 && SEALED_CELLS>=2 && SEALED_CELLS<=6));
// One transaction per scheduler step. No incoming BLE bytes reach this list.
struct Request { uint16_t reg; uint8_t bytes; };
constexpr Request plan[]={
    {1,2},{3,0},{8,0},{9,0},{10,0},{13,0},{15,0},{16,0},{18,0},{19,0},
    {23,0},{24,0},{25,0},{0x4f,0},{0x54,4},{0x51,4},{0x53,4},
    {0x71,32},{0x7b,18},{0x72,16},{0x4ae8,32},{0x4d05,32},
    {0x4bc2,32},{0x4be4,32},{0x4c05,32}
};
struct Reader {
    bridge::Data next;
    unsigned index=0;
    bool selected=false;
    void reset() { next=bridge::Data{}; index=0; selected=false; }
    bool consume(const uint8_t *p,unsigned n) {
        auto q=plan[index];
        auto &s=next.s;
        uint8_t cmd=q.bytes?0x44:q.reg;
        if(n!=(q.bytes?q.bytes+4u:3u) || bridge::readPec(cmd,p,n-1)!=p[n-1]) return false;
        if(q.bytes) {
            if(p[0]!=q.bytes+2 || sim::u16(p+1)!=q.reg) return false;
            p+=3;
        }
        uint16_t v=sim::u16(p);
        switch(q.reg) {
        case 1:if(v!=0x4800) return false;break;
        case 3:s.mode=v;break;
        case 8:s.temp=v;break;
        case 9:s.mv=v;break;
        case 10:s.rawMa=int16_t(v);break;
        case 13:s.soc=v;break;
        case 15:s.left=v;break;
        case 16:s.full=v;break;
        case 18:next.empty=v;break;
        case 19:next.charge=v;break;
        case 23:s.cycles=v;break;
        case 24:s.design=v;break;
        case 25:s.designMv=v;break;
        case 0x4f:s.soh=v;if(v>100) return false;break;
        case 0x54:s.op=sim::u32(p);break;
        case 0x51:s.safety=sim::u32(p);break;
        case 0x53:s.pf=sim::u32(p);break;
        case 0x71:for(int i=0;i<4;i++) s.cell[i]=sim::u16(p+i*2);break;
        case 0x7b:for(int i=0;i<3;i++) s.cell[4+i]=sim::u16(p+i*6);break;
        case 0x72:
            memcpy(next.temperatures,p,16);s.fet=sim::u16(p+12);
            // No access changes or guessed scale on a sealed pack.
            if(((s.op>>8)&3)==3) {
                if(!SEALED_SCALE) return false;
                s.scale=SEALED_SCALE; s.configured=SEALED_CELLS;
                index=sizeof(plan)/sizeof(plan[0])-1;
            } else if(!((s.op>>8)&3)) return false;
            break;
        case 0x4ae8:s.scale=p[0]?p[0]:1;break;
        case 0x4d05:s.configured=p[0]&7;break;
        case 0x4bc2:memcpy(s.voltage,p,32);break;
        case 0x4be4:memcpy(s.current,p,32);break;
        case 0x4c05:memcpy(s.thermal,p,32);s.df=true;break;
        default:return false;
        }
        selected=false; ++index;
        return !done() || (s.validate() && s.configured==s.cells);
    }
    bool done() const { return index==sizeof(plan)/sizeof(plan[0]); }
};
}
