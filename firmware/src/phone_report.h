#pragma once
#include "acquisition.h"
#include <string.h>

// One 40-byte, big-endian snapshot. Only the I2C2 owner sends it to 0xA6.
static inline void phone_u16(uint8_t *p,unsigned v){p[0]=v>>8;p[1]=v;}
static inline unsigned phone_magnitude(float v,float scale){
    float n=(v<0?-v:v)*scale;
    return n>=0 && n<65535?(unsigned)(n+0.5f):65535;
}
static inline void phone_port(uint8_t *p,unsigned i,const acq_snapshot *s,uint32_t now){
    const port_value *v=&s->value.port;
    float volts,amps,watts;
    unsigned dir,proto=0;
    if(i==3){
        if(!(s->valid&METER_VI) || now-s->last_ms[0]>1200)return;
        volts=s->value.meter.uv/1e6f; amps=s->value.meter.ua/1e6f; watts=s->value.meter.uw/1e6f;
        dir=amps>0.3f?0:amps< -0.3f?1:2;
        if(amps<0.01f && amps> -0.01f)amps=watts=0;
    }else{
        if((s->valid&(PORT_VI|PORT_DIRECTION))!=(PORT_VI|PORT_DIRECTION) ||
           now-s->last_ms[1]>1200 || now-s->last_ms[2]>1200)return;
        volts=v->volts;amps=v->amps;watts=v->watts;dir=v->direction;
        if(dir>2)return;
        if((s->valid&PORT_PROTOCOL) && now-s->last_ms[5]<=2500 && v->protocol<16)
            proto=v->protocol;
        if(dir==2 && amps>=-0.05f && amps<=0.05f)volts=amps=watts=proto=0;
    }
    p[5]|=1u<<i;
    uint8_t *q=p+8+i*7;
    q[0]=(dir<<4)|proto;
    phone_u16(q+1,phone_magnitude(volts,1000));
    phone_u16(q+3,phone_magnitude(amps,1000));
    phone_u16(q+5,phone_magnitude(watts,100));
}
static inline void phone_seal(uint8_t *p){
    uint16_t c=0;
    for(unsigned i=0;i<38;i++){
        c^=(uint16_t)p[i]<<8;
        for(int b=0;b<8;b++)c=(c<<1)^((c&0x8000)?0x1021:0);
    }
    phone_u16(p+38,c);
}
