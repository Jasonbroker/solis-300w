#pragma once
#include "VirtualPack.h"
#ifdef BQ_LIVE
#include "LivePack.h"
#endif

namespace sim {
constexpr const char *name="LBDZ-BQ40Z80";
constexpr size_t maxFrame=265;
inline uint16_t crc(const uint8_t *p, size_t n) {
    uint16_t c=0xffff;
    while(n--) {
        c^=*p++;
        for(int i=0;i<8;i++) c=(c>>1)^((c&1)?0xa001:0);
    }
    return c;
}

struct Reply {
    uint8_t data[maxFrame]={};
    size_t size=0;
    void finish(uint8_t cmd, uint16_t addr, uint8_t n) {
        data[0]=0x7e; data[1]=0xa1; data[2]=cmd; put16(data+3,addr); data[5]=n;
        put16(data+6+n,crc(data+1,5+n));
        data[8+n]=0xaa; data[9+n]=0x55; size=10+n;
    }
};

// Persistence is optional. Called only for an explicit simulated SAVE.
using SaveFn=bool (*)(const VirtualPack &);
struct Protocol {
#ifdef BQ_LIVE
    LivePack pack;
    uint32_t now=0;
#else
    VirtualPack pack;
    SaveFn save=nullptr;
#endif
    uint8_t rx[maxFrame];
    size_t used=0;
    uint32_t last=0, bad=0, unsupported=0;
    void resetLink() { used=0; }

    void handle(const uint8_t *q, uint32_t seconds, Reply &r) {
        uint16_t a=u16(q+3);
        uint8_t n=q[5], *p=r.data+6;
#ifdef BQ_LIVE
        (void)seconds;
        if(q[2]==0x23) { put16(p,1); r.finish(0x43,a,2); return; }
        if(!pack.fresh(now)) { ++unsupported;return; }
        switch(q[2]) {
        case 1: {
            size_t len=pack.sample.status(p);
            if(len) r.finish(0x11,a,len);
            return;
        }
        case 2: pack.settings(a,n,p); r.finish(0x12,a,n); return;
        case 4: case 5:
            memcpy(p,"LBDZ-BQ40Z80",n<12?n:12); r.finish(q[2]+16,a,n); return;
        case 7: if(a==0x90 && n==16) {r.finish(0x17,a,n); return;} break;
        }
        // No writable backend and no acknowledgement of changes.
        ++unsupported;
#else
        switch(q[2]) {
        case 0x01: r.finish(0x11,a,pack.status(p,seconds)); return;
        case 0x02:
            memset(p,0xff,n);
            if(a<sizeof pack.reg) {
                size_t count=sizeof pack.reg-a;
                memcpy(p,pack.reg+a,n<count?n:count);
            }
            r.finish(0x12,a,n); return;
        case 0x03: // No simulated event history.
            r.finish(0x13,a,0); return;
        case 0x04: case 0x05: {
            const char *s=q[2]==5?"SOLIS SIMULATOR":(a==4096?"SIM-SYS-0001":"SIM-BMS-0001");
            memcpy(p,s,n<strlen(s)?n:strlen(s));
            r.finish(q[2]+0x10,a,n); return;
        }
        case 0x07:
            // Observed on V2 at 0x0090. Experimental empty info block, semantics unknown.
            if(a!=0x90 || n!=16) { ++unsupported; return; }
            r.finish(0x17,a,n); return;
        case 0x23: // Synthetic pack has no access control. Never log or save incoming contents.
            put16(p,5); r.finish(0x43,a,2); return;
        case 0x22:
            if(!pack.write(a,q+6,n)) { ++unsupported; return; }
            memcpy(p,pack.reg+a,n); r.finish(0x42,a,n); return;
        case 0x51: {
            uint16_t result=1;
            switch(a) {
            case 1: case 3: pack.discharge=a==3; break;
            case 4: case 6: pack.charge=a==6; break;
            case 7: if(save && !save(pack)) result=0; break;
            case 15: result=3; break;
            default: ++unsupported; result=0;
            }
            put16(p,result); r.finish(0x61,a,2); return;
        }
        default: ++unsupported;
        }
#endif
    }

    // Consume one byte at a time. Short reads use the length byte as requested size.
    bool push(uint8_t b,uint32_t ms,Reply &out) {
        if(used && ms-last>1200) { ++bad; resetLink(); }
        last=ms;
        if(!used && b!=0x7e) return false;
        if(used==1 && b!=0xa1) { used=b==0x7e?1:0; return false; }
        rx[used++]=b;
        if(used<10) return false;
        size_t need=10+((rx[2]==0x22 || rx[2]==0x23)?rx[5]:0);
        if(used<need) return false;
        used=0;
        if(rx[need-2]!=0xaa || rx[need-1]!=0x55 || u16(rx+need-4)!=crc(rx+1,need-5)) {
            ++bad; return false;
        }
        out=Reply{};
#ifdef BQ_LIVE
        now=ms;
#endif
        handle(rx,ms/1000,out);
        return true;
    }
};
}
