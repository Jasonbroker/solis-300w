#pragma once
#include "incidents.h"

// This is a read-only explanation of one captured state. No historical
// fault (including a latched SW exception) is promoted to a live cause.
typedef enum {
    CHECK_BMS, CHECK_INCOMPLETE, CHECK_SHARED, CHECK_EMPTY, CHECK_HANDSHAKE,
    CHECK_FULL, CHECK_NET_OUT, CHECK_WATTS, CHECK_AMPS, CHECK_SLOW,
    CHECK_NO_POWER, CHECK_OUT_IDLE, CHECK_IN, CHECK_OUT, CHECK_UNCERTAIN
} check_reason;
typedef struct {
    charge_check pack;
    port_value port;
    port_limits limits;
    uint32_t valid;
    unsigned channel;
    bool shared,limits_unknown;
} check_input;

static inline check_reason charge_reason(const check_input *s,incident *fault)
{
    const charge_check *b=&s->pack;
    const port_value *p=&s->port;
    *fault=(incident){.channel=GAUGE};
    unsigned op=b->op_ok?b->op:0;
    if(op&OP_PF){
        fault->kind=REPORT_PF;
        return CHECK_BMS;
    }
    if((b->safety_ok && b->safety) || (op&OP_SS)){
        fault->kind=REPORT_SAFETY;
        fault->flags=b->safety_ok?b->safety:0;
        return CHECK_BMS;
    }
    if(b->seen && b->configured && b->seen!=b->configured){
        fault->kind=REPORT_SERIES;
        fault->seen_cells=b->seen;
        fault->before_cells=b->configured;
        return CHECK_BMS;
    }
    if((s->valid&PORT_DIRECTION) && (p->system&0xc0)){
        fault->kind=REPORT_SW;
        fault->trips=p->system>>6;
        fault->channel=s->channel;
        return CHECK_BMS;
    }
    if(s->shared)return CHECK_SHARED;
    if((s->valid&(PORT_LINK|PORT_DIRECTION))!=(PORT_LINK|PORT_DIRECTION))return CHECK_INCOMPLETE;
    if(!(p->link&2))return CHECK_EMPTY;
    bool in=(p->link&0xc0)==0x40;
    if((!in && (p->link&0xc0)!=0x80) || p->typec>>6!=(in?1:2))return CHECK_HANDSHAKE;
    if(in && b->soc_ok && b->percent>=99 && (!b->ma_ok || b->ma<200))return CHECK_FULL;
    if(in && (op&OP_XCHG)){
        fault->kind=REPORT_LIMITED;
        return CHECK_BMS;
    }
    if(!(s->valid&PORT_VI))return CHECK_INCOMPLETE;
    if(in && b->ma_ok && b->ma<-100 && p->watts>=1)return CHECK_NET_OUT;
    if(p->watts<1)return in?CHECK_NO_POWER:CHECK_OUT_IDLE;
    if(s->limits_unknown)return CHECK_UNCERTAIN;
    unsigned watts=in?s->limits.in_w:s->limits.out_w;
    unsigned ibus=in?s->limits.in_bus:s->limits.out_bus;
    if(ibus && p->amps>=ibus*.0475f && p->amps<=ibus*.0525f)return CHECK_AMPS;
    if(watts && p->watts>=watts*.95f && p->watts<=watts*1.05f)return CHECK_WATTS;
    if(p->volts>=4 && p->volts<6.3f)return CHECK_SLOW;
    return in?CHECK_IN:CHECK_OUT;
}
