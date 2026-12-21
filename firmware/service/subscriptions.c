#include "subscriptions.h"
#include <limits.h>

static void recompute(acq_registry *r)
{
    r->active=0;
    for(unsigned i=0;i<ACQ_SUBSCRIBERS;i++){
        const acq_subscription *s=&r->subscriber[i];
        for(uint32_t m=s->mask;m;m&=m-1){
            unsigned bit=__builtin_ctz(m);
            uint32_t p=s->interval?s->interval:r->defaults[bit];
            if(!(r->active&(1u<<bit)) || p<r->period[bit])r->period[bit]=p;
        }
        r->active|=s->mask;
    }
}

acq_handle acq_subscribe(acq_registry *r,uint32_t mask,uint32_t interval,acq_callback cb,void *ctx)
{
    if(!r || !r->defaults || !mask || mask>>ACQ_FIELDS || interval>INT32_MAX)return 0;
    for(uint32_t m=mask;m;m&=m-1)if(!r->defaults[__builtin_ctz(m)])return 0;
    for(unsigned i=0;i<ACQ_SUBSCRIBERS;i++){
        acq_subscription *s=&r->subscriber[i];
        if(s->mask || s->generation==0xffffffu)continue; // never recycle an old handle
        *s=(acq_subscription){mask,interval,mask&(r->cache.valid|r->cache.failed),
                              s->generation+1,cb,ctx};
        recompute(r);
        return (s->generation<<8)|(i+1);
    }
    return 0;
}
bool acq_unsubscribe(acq_registry *r,acq_handle handle)
{
    unsigned slot=handle&255u;
    if(!r || !slot || slot>ACQ_SUBSCRIBERS)return false;
    acq_subscription *s=&r->subscriber[slot-1];
    if(!s->mask || s->generation!=(handle>>8))return false;
    s->mask=s->pending=0;
    s->callback=0;
    s->context=0;
    recompute(r);
    return true;
}
uint32_t acq_due(const acq_registry *r,uint32_t now)
{
    uint32_t due=0;
    for(uint32_t m=r->active;m;m&=m-1){
        unsigned i=__builtin_ctz(m);
        uint32_t p=r->period[i],bit=1u<<i;
        if((r->cache.failed&bit) && p>1000)p=1000;
        if(!(r->tried&bit) || now-r->attempted[i]>=p)due|=bit;
    }
    return due;
}
static void notify(acq_registry *r,uint32_t fields)
{
    for(unsigned i=0;i<ACQ_SUBSCRIBERS;i++){
        acq_subscription *s=&r->subscriber[i];
        if(s->callback)s->pending|=fields&s->mask;
    }
}
void acq_completed(acq_registry *r,power_result result,uint32_t start,uint32_t end)
{
    uint32_t done=(result.ok|result.failed)&((1u<<ACQ_FIELDS)-1);
    for(uint32_t m=done;m;m&=m-1){
        unsigned i=__builtin_ctz(m);
        r->attempted[i]=start;
        if(result.ok&(1u<<i))r->cache.last_ms[i]=end;
    }
    r->tried|=done;
    r->cache.valid|=result.ok;
    r->cache.failed=(r->cache.failed&~result.ok)|result.failed;
    notify(r,done);
}
void acq_invalidate(acq_registry *r,uint32_t mask)
{
    r->tried&=~mask;
    r->cache.valid&=~mask;
    r->cache.failed&=~mask;
    notify(r,mask);
}
