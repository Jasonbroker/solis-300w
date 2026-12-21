#include "subscriptions.h"
#include <assert.h>
static void callback(unsigned d,uint32_t mask,void *ctx){(void)d;(void)mask;(void)ctx;}
int main(void)
{
    static const uint32_t strategy[ACQ_FIELDS]={500,500,50,300000};
    acq_registry r={.defaults=strategy};
    acq_handle home=acq_subscribe(&r,3,0,callback,0);
    acq_handle detail=acq_subscribe(&r,2,200,callback,0);
    assert(home && detail && acq_due(&r,0)==3);
    acq_completed(&r,(power_result){3,0},0,10);
    assert(acq_due(&r,200)==2 && r.subscriber[1].pending==2);
    assert(acq_unsubscribe(&r,detail) && acq_due(&r,200)==0);
    acq_handle next=acq_subscribe(&r,4,50,callback,0);
    assert(next && next!=detail && !acq_unsubscribe(&r,detail));
    assert(!r.subscriber[1].pending && acq_due(&r,200)==4);
    acq_completed(&r,(power_result){4,0},0xfffffff0u,0xfffffff1u);
    assert(!(acq_due(&r,20)&4) && (acq_due(&r,35)&4));
    assert(acq_unsubscribe(&r,home) && (acq_due(&r,500)&3)==0);
    assert(acq_subscribe(&r,8,0,callback,0));
    acq_completed(&r,(power_result){8,0},500,501);
    acq_completed(&r,(power_result){0,8},300500,300511);
    assert((r.cache.valid&8) && (r.cache.failed&8) && r.cache.last_ms[3]==501);
    assert(!(acq_due(&r,301499)&8) && (acq_due(&r,301500)&8));
    acq_invalidate(&r,8);
    assert(!(r.cache.valid&8) && (acq_due(&r,301501)&8));
    assert(!acq_subscribe(&r,16,0,callback,0));
    assert(!acq_subscribe(&r,0,0,callback,0));
    for(int i=0;i<70000;i++){
        acq_handle h=acq_subscribe(&r,1,0,callback,0);
        assert(h && !acq_unsubscribe(&r,home) && acq_unsubscribe(&r,h));
    }
    for(int i=2;i<ACQ_SUBSCRIBERS;i++)assert(acq_subscribe(&r,3,0,0,0));
    assert(!acq_subscribe(&r,3,0,0,0));
}
