#pragma once
#include "gauge.h"
// External pull-ups. Output latch always zero, high means input (released).
namespace master {
constexpr uint32_t SDA=GPIO_Pin_12,SCL=GPIO_Pin_13;
inline void release(uint32_t pins) { R32_PB_DIR&=~pins; }
inline void low(uint32_t pins) { R32_PB_DIR|=pins; }
inline void init() {
    GPIOB_ModeCfg(SDA|SCL,GPIO_ModeIN_Floating);
    R32_PB_CLR=SDA|SCL;
}
inline bool highClock() {
    release(SCL);
    for(unsigned i=0;i<2500;i++) {
        if(R32_PB_PIN&SCL) { DelayUs(10); return true; }
        DelayUs(10);
    }
    return false;
}
inline bool start() {
    release(SDA); DelayUs(10);
    if(!highClock() || !(R32_PB_PIN&SDA)) return false;
    low(SDA); DelayUs(10);low(SCL);
    return true;
}
inline bool bit(bool high,bool &level) {
    if(high) release(SDA); else low(SDA);
    DelayUs(10);
    if(!highClock()) return false;
    level=R32_PB_PIN&SDA; low(SCL); DelayUs(2);
    return true;
}
inline bool send(uint8_t v) {
    bool b;
    for(unsigned m=128;m;m>>=1) if(!bit(v&m,b)) return false;
    return bit(true,b) && !b;
}
inline bool transfer(const uint8_t *ptr,unsigned count,uint8_t *rx,unsigned n) {
    if(!start()) { release(SDA|SCL);return false; }
    bool ok=send(0x16);
    while(ok && count--) ok=send(*ptr++);
    if(ok && n) ok=start() && send(0x17);
    for(unsigned i=0;ok && i<n;i++) {
        bool b=false;
        uint8_t v=0;
        for(int j=0;ok && j<8;j++) { ok=bit(true,b); v=(v<<1)|b; }
        if(ok) ok=bit(i+1==n,b);
        rx[i]=v;
    }
    low(SCL|SDA); DelayUs(10);
    bool stopped=highClock();
    release(SDA); DelayUs(10);
    return ok && stopped;
}
inline bool step(gauge::Reader &r) {
    auto q=gauge::plan[r.index];
    if(q.bytes && !r.selected) {
        uint8_t p[]={0x44,2,uint8_t(q.reg),uint8_t(q.reg>>8),0};
        uint8_t c=bridge::pec(0,0x16);
        for(int i=0;i<4;i++) c=bridge::pec(c,p[i]);
        p[4]=c;
        return r.selected=transfer(p,5,nullptr,0);
    }
    uint8_t cmd=q.bytes?0x44:q.reg,rx[36];
    unsigned n=q.bytes?q.bytes+4:3;
    return transfer(&cmd,1,rx,n) && r.consume(rx,n);
}
}
