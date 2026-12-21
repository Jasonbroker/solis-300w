#include "acquisition.h"
#include "FreeRTOS.h"
#include "task.h"
#include "../src/startup_stats.h"
#include "../src/bus_profile.h"
#include "../src/xt30.h"
#include "soc.h"
#include <string.h>

static acq_registry devices[DEVICE_COUNT];
static uint32_t single[DEVICE_COUNT];
bool request_once(unsigned d,uint32_t fields)
{
    if(d>=DEVICE_COUNT || !fields || fields>>ACQ_FIELDS)return false;
    // BQ view blocks have their own visit-scoped command queue.
    if(d==GAUGE && (fields&0x7ffe))return false;
    for(uint32_t m=fields;m;m&=m-1)if(!devices[d].defaults[__builtin_ctz(m)])return false;
    taskENTER_CRITICAL();
    single[d]|=fields;
    taskEXIT_CRITICAL();
    return true;
}
acq_handle request_open(unsigned d,uint32_t mask,uint32_t ms,acq_callback cb,void *ctx,acq_snapshot *initial)
{
    if(d>=DEVICE_COUNT)return 0;
    taskENTER_CRITICAL();
    acq_handle h=acq_subscribe(&devices[d],mask,ms,cb,ctx);
    if(h && initial)*initial=devices[d].cache;
    taskEXIT_CRITICAL();
    return h;
}
bool request_close(unsigned d,acq_handle h)
{
    if(d>=DEVICE_COUNT)return false;
    taskENTER_CRITICAL();
    bool ok=acq_unsubscribe(&devices[d],h);
    taskEXIT_CRITICAL();
    return ok;
}
void acquisition_init(acq_callback home)
{
    for(unsigned d=0;d<DEVICE_COUNT;d++)devices[d].defaults=power_strategy(d);
    for(unsigned i=0;i<3;i++){
        devices[i].cache.value.port.direction=2;
        request_open(i,PORT_LINK|PORT_DIRECTION|PORT_VI|PORT_PROTOCOL|PORT_IC,0,home,NULL,NULL);
        request_open(i,PORT_LINK|PORT_DIRECTION|PORT_VI|PORT_NTC,0,NULL,NULL,NULL);
    }
    request_open(METER,METER_VI,0,home,NULL,NULL);
    request_open(METER,METER_VI,0,NULL,NULL,NULL);
    // Feed the thermal service at the ADC filter cadence, without GUI notifications.
    request_open(BOARD_ADC,ADC_TEMPS,0,NULL,NULL,NULL);
    request_open(GAUGE,BQ_AMPS|BQ_VOLTS|BQ_CELLS_MV|BQ_OPER|BQ_SOC|BQ_LEFT|
                 BQ_EMPTY_MIN|BQ_FULL_MIN,0,home,NULL,NULL);
    request_open(GAUGE,BQ_AMPS|BQ_VOLTS|BQ_SOC|BQ_LEFT|BQ_FULL|BQ_CYCLES|BQ_SOH,0,NULL,NULL,NULL);
}

void acquisition_dispatch(void)
{
    // Pending bits live in the subscription itself. Closing a handle drops
    // queued deliveries. Only this task can close a UI handle or free its ctx.
    for(unsigned d=0;d<DEVICE_COUNT;d++){
        for(unsigned i=0;i<ACQ_SUBSCRIBERS;i++){
            acq_subscription *s=&devices[d].subscriber[i];
            if(!s->callback)continue;
            taskENTER_CRITICAL();
            uint32_t changed=s->pending;
            s->pending=0;
            acq_callback cb=s->callback;
            void *ctx=s->context;
            taskEXIT_CRITICAL();
            if(changed && cb)cb(d,changed,ctx);
        }
    }
}
void acquisition_copy(unsigned d,acq_snapshot *out)
{
    taskENTER_CRITICAL();
    *out=devices[d].cache;
    taskEXIT_CRITICAL();
}
void acquisition_invalidate(unsigned d,uint32_t mask)
{
    taskENTER_CRITICAL();
    acq_invalidate(&devices[d],mask);
    single[d]&=~mask;
    if(mask==UINT32_MAX)memset(&devices[d].cache,0,sizeof(acq_snapshot));
    taskEXIT_CRITICAL();
}
uint32_t acquisition_due(unsigned d,uint32_t now)
{
    taskENTER_CRITICAL();
    uint32_t result=single[d]|acq_due(&devices[d],now);
    taskEXIT_CRITICAL();
    return result;
}
void acquisition_publish(unsigned d,const power_value *v,power_result r,uint32_t start)
{
    // Each device has exactly one writer. The writer stages the previous
    // snapshot and only mutates successful fields outside the critical section.
    taskENTER_CRITICAL();
    single[d]&=~(r.ok|r.failed);
    if(v)devices[d].cache.value=*v;
    acq_completed(&devices[d],r,start,xTaskGetTickCount());
    taskEXIT_CRITICAL();
}

void acquisition_adc(void)
{
    uint32_t now=xTaskGetTickCount();
    if(!acquisition_due(BOARD_ADC,now))return;
    power_value v={0};
    power_result r=power_read(BOARD_ADC,ADC_TEMPS,&v);
    if(r.ok)acquisition_publish(BOARD_ADC,&v,r,now);
}
bool acquisition_meter(void)
{
    uint32_t now=xTaskGetTickCount();
    if(!acquisition_due(METER,now))return false;
    bus_begin(P_INA);
    power_value v={0};
    power_result r=power_read(METER,METER_VI,&v);
    if(r.ok){
        xt30_publish(v.meter.uv,v.meter.ua);
        if(v.meter.uv>=5000000 && v.meter.uv<=36000000)startup_mark(INA_VOLTAGE);
    }else startup_ina_error();
    acquisition_publish(METER,r.ok?&v:NULL,r,now);
    bus_end(P_INA);
    return true;
}

void acquisition_gauge_tick(void)
{
    uint32_t now=xTaskGetTickCount();
    uint32_t due=acquisition_due(GAUGE,now);
    // One slow word per opportunity, sharing the fast group. Do not let
    // overlapping five-minute deadlines monopolize the USB1 bus at startup.
    uint32_t slow=due&~((1u<<18)-1);
    uint32_t mask=(due&(BQ_AMPS|BQ_VOLTS|BQ_CELLS_MV|BQ_OPER))|(slow&-slow);
    if(!mask)return;
    power_value v=devices[GAUGE].cache.value;
    startup_mark(SBS_BEGIN);
    bus_begin(P_SBS);
    power_result r=power_read(GAUGE,mask,&v);
    bus_end(P_SBS);
    startup_mark(SBS_END);
    if(r.ok&BQ_FULL)startup_mark(SBS_CAPACITY);
    acquisition_publish(GAUGE,&v,r,now);
}

bool acquisition_pack(int32_t *ma,uint16_t *mv,bool display)
{
    acq_snapshot s;
    acquisition_copy(GAUGE,&s);
    uint32_t now=xTaskGetTickCount();
    bool current=(s.valid&BQ_AMPS) && now-s.last_ms[__builtin_ctz(BQ_AMPS)]<=(display?3000:500);
    bool voltage=(s.valid&BQ_VOLTS) && now-s.last_ms[__builtin_ctz(BQ_VOLTS)]<=(display?3000:1000);
    *ma=current?s.value.gauge.ma:0;
    *mv=voltage?s.value.gauge.mv:0;
    return current && voltage;
}

bool acquisition_terminal(float *amps,float *volts)
{
    acq_snapshot s;
    float sum=0;
    for(unsigned i=0;i<3;i++){
        acquisition_copy(i,&s);
        if((s.valid&(PORT_DIRECTION|PORT_VI))!=(PORT_DIRECTION|PORT_VI) ||
           xTaskGetTickCount()-s.last_ms[__builtin_ctz(PORT_VI)]>500 ||
           xTaskGetTickCount()-s.last_ms[__builtin_ctz(PORT_DIRECTION)]>500)return false;
        port_value *p=&s.value.port;
        if(p->direction<2)sum+=p->direction?p->battery_amps:-p->battery_amps;
    }
    acquisition_copy(METER,&s);
    if(!(s.valid&METER_VI) || xTaskGetTickCount()-s.last_ms[0]>500 || s.value.meter.uv<=0)return false;
    *amps=sum-s.value.meter.ua/1000000.0f;
    *volts=s.value.meter.uv/1000000.0f;
    return true;
}
