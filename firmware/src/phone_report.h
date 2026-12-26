#pragma once
#include "acquisition.h"
#include "pack_units.h"
#include "sys_config.h"
#include <string.h>

// Register 0xA6. The extended form carries the wired gauge with the same
// sequence and checksum as the port values, never a second asynchronous cache.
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
static inline void phone_wired(uint8_t *p,const acq_snapshot *s,uint32_t now){
    const gauge_value *g=&s->value.gauge;
    const uint32_t required=BQ_AMPS|BQ_VOLTS|BQ_CELLS_MV|BQ_SOC|BQ_LEFT;
    if((s->valid & ~s->failed & required)!=required || g->percent>100 || !g->mv)return;
    for(unsigned i=15;i<=19;i++)
        if(now-s->last_ms[i]>(i<=17?3000u:12000u))return;
    unsigned n=0,sum=0;
    for(unsigned i=0;i<6;i++){
        int v=g->cells[i];
        if(v<=0)continue;
        if(v>5500)return;
        sum+=v;++n;
    }
    if(n<2 || sum+300u<g->mv || sum>g->mv+300u)return;
    int32_t ma;
    if(!pack_current_ma(g->ma,g_sys_config.bq_scale,&ma))return;
    p[38]=1; // BQ40Z80. No BLE device number on the wired path.
    p[42]=n;p[43]=g->percent;phone_u16(p+44,g->mv);
    phone_u16(p+46,(uint32_t)ma>>16);phone_u16(p+48,(uint16_t)ma);
    phone_u16(p+52,g->remaining);
    if((s->valid & ~s->failed & BQ_FULL) && now-s->last_ms[20]<=310000)
        phone_u16(p+54,(g->full+5u)/10u);
    unsigned at=58;
    for(unsigned i=0;i<6;i++)if(g->cells[i]>0){phone_u16(p+at,g->cells[i]);at+=2;}
}
static inline void phone_seal(uint8_t *p){
    unsigned end=p[36]==1?74:38;
    uint16_t c=0;
    for(unsigned i=0;i<end;i++){
        c^=(uint16_t)p[i]<<8;
        for(int b=0;b<8;b++)c=(c<<1)^((c&0x8000)?0x1021:0);
    }
    phone_u16(p+end,c);
}
