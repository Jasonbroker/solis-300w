#include "port_allowance.h"

enum { MAX_GAP_MS=2000, MS_PER_HOUR=3600000 };

bool allowance_start(port_allowance *a,unsigned port,unsigned unit,uint32_t target,uint32_t now){
    if(!a || a->state==ALLOW_RUNNING || port>E_USB3 || unit>ALLOW_MWH ||
       !target || target>(unit==ALLOW_MAH?9999u:99999u))return false;
    *a=(port_allowance){.state=ALLOW_RUNNING,.port=(uint8_t)port,.unit=(uint8_t)unit,
                        .target=target,.last_ms=now};
    return true;
}

void allowance_cancel(port_allowance *a){
    if(a && a->state==ALLOW_RUNNING)a->state=ALLOW_CANCELLED;
}

static void interrupt_session(port_allowance *a,uint8_t reason){
    a->state=ALLOW_INTERRUPTED;
    a->reason=reason;
}

/* Like the energy log, treat the older half of the tick range as stale.
 * The deadline runs from start until the first sample, then from each sample. */
static bool in_window(port_allowance *a,uint32_t dt){
    if(dt>INT32_MAX)return false;
    if(dt<=MAX_GAP_MS)return true;
    interrupt_session(a,ALLOW_TIMEOUT);
    return false;
}

void allowance_tick(port_allowance *a,uint32_t now){
    if(a && a->state==ALLOW_RUNNING)in_window(a,now-a->last_ms);
}

static void integrate(port_allowance *a,uint32_t mv,uint32_t ma,uint32_t dt){
    /* Trapezoids on current and instantaneous power. Keep fractional areas
     * across frames, including sub-mW power at either endpoint. The sum of
     * the two uW readings can exceed UINT32_MAX at 60 V and 40 A. */
    uint32_t charge=(a->prev_ma+ma)*dt+a->ma_rem;
    uint64_t power=(uint64_t)a->prev_mv*a->prev_ma+(uint64_t)mv*ma;
    uint64_t energy=power*dt+a->mw_rem;
    a->ma_ms+=charge/2;
    a->ma_rem=(uint8_t)(charge%2);
    a->mw_ms+=energy/2000;
    a->mw_rem=(uint16_t)(energy%2000);

    uint64_t used=a->unit==ALLOW_MAH?a->ma_ms:a->mw_ms;
    if(used>=(uint64_t)a->target*MS_PER_HOUR)a->state=ALLOW_REACHED;
}

void allowance_sample(port_allowance *a,unsigned channel,unsigned port,unsigned kind,bool valid,
                      uint32_t mv,uint32_t ma,uint32_t now){
    if(!a || a->state!=ALLOW_RUNNING || channel!=a->port)return;
    uint32_t dt=now-a->last_ms;
    if(!in_window(a,dt) || (!dt && a->have_sample))return;

    /* USB3 shares its channel with DC and MPPT. Check the path even on
     * failed reads. An idle link with VBUS present is distinct from unplug. */
    if(port!=a->port)interrupt_session(a,ALLOW_PATH_CHANGED);
    else if(!valid || kind>FLOW_OUT || mv>60000 || ma>40000 ||
            (kind!=FLOW_IDLE && mv<1000))interrupt_session(a,ALLOW_INVALID);
    else if(kind==FLOW_IN)interrupt_session(a,ALLOW_REVERSED);
    else if(kind==FLOW_IDLE && !mv)interrupt_session(a,ALLOW_UNPLUGGED);
    else if(kind!=FLOW_OUT || ma<10)interrupt_session(a,ALLOW_NO_OUTPUT);
    else {
        if(a->have_sample)integrate(a,mv,ma,dt);
        a->last_ms=now;
        a->prev_mv=mv;
        a->prev_ma=ma;
        a->have_sample=true;
    }
}
