#include "acquisition.h"
#include "incidents.h"
#include "pack_units.h"
#include "sys_config.h"
#include "xt30_counter.h"
#include "FreeRTOS.h"
#include "task.h"
#include "../src/startup_stats.h"
#include "../src/bus_profile.h"
#include "../src/xt30.h"
#include "../src/bq_view.h"
#include "soc.h"
#include "BQ40Z80.h"
#include <string.h>

static acq_registry devices[DEVICE_COUNT];
static uint32_t single[DEVICE_COUNT];

// Serialize the recorder with cache publication. No extra I2C, callbacks,
// flash writes or 64-bit division inside this critical section.
static record_integral recording;
static record_source selected_source(void)
{
    if(bq40z80_is_online())return REC_BQ;
    return xt30_internal()?REC_XT30:REC_ESTIMATE;
}

static bool fresh(unsigned d,uint32_t field,uint32_t now,uint32_t limit)
{
    const acq_snapshot *s=&devices[d].cache;
    return (s->valid&field) && !(s->failed&field) &&
           now-s->last_ms[__builtin_ctz(field)]<=limit;
}

static bool meter_ok(void)
{
    const meter_value *m=&devices[METER].cache.value.meter;
    return m->uv>=5000000 && m->uv<=36000000 && m->ua>=-20500000 && m->ua<=20500000;
}

static void record_sample(record_source src,uint32_t now,uint32_t limit)
{
    if(src==REC_BQ){
        if(!fresh(GAUGE,BQ_AMPS,now,limit))goto missing;
        int32_t ma;
        if(!pack_current_ma(devices[GAUGE].cache.value.gauge.ma,g_sys_config.bq_scale,&ma))goto missing;
        record_step(&recording,now,src,ma*1000);
        return;
    }
    if(!fresh(METER,METER_VI,now,limit) || !meter_ok())goto missing;
    int32_t ua=devices[METER].cache.value.meter.ua;
    if(src==REC_XT30){
        if(ua>-10000 && ua<10000)ua=0;
    }else{
        // Same terminal estimate as before, aligned to each INA226 completion.
        float sum=0;
        for(unsigned i=0;i<3;i++){
            if(!fresh(i,PORT_DIRECTION,now,limit) || !fresh(i,PORT_VI,now,limit))goto missing;
            const port_value *p=&devices[i].cache.value.port;
            if(p->direction<2)sum+=p->direction?p->battery_amps:-p->battery_amps;
        }
        if(!(sum>=-1000 && sum<=1000))goto missing;
        ua=(int32_t)(sum*1000000.0f)-ua;
    }
    record_step(&recording,now,src,ua);
    return;
missing:
    record_step(&recording,now,REC_NONE,0);
}

#include "energy_capture.inc"

static void record_event(unsigned d,power_result result,uint32_t now)
{
    if(d==METER && ((result.ok|result.failed)&METER_VI)){
        const meter_value *m=&devices[METER].cache.value.meter;
        xt_counter_sample(now,(result.ok&METER_VI) && !(result.failed&METER_VI),m->uv,m->ua);
    }
    observe_energy(d,result,now);
    if(!recording.active || d==BOARD_ADC)return;
    record_source src=selected_source();
    unsigned owner=src==REC_BQ?GAUGE:METER;
    uint32_t field=src==REC_BQ?BQ_AMPS:METER_VI;
    if((recording.source!=REC_NONE && recording.source!=src) ||
       (src==REC_ESTIMATE && d<=USB_3 && (result.failed&(PORT_DIRECTION|PORT_VI))) ||
       (d==owner && (result.failed&field)))
        record_step(&recording,now,REC_NONE,0);
    if(d==owner && (result.ok&field))record_sample(src,now,RECORD_GAP_MS);
}

void acquisition_record_start(void)
{
    taskENTER_CRITICAL();
    uint32_t now=xTaskGetTickCount();
    recording=(record_integral){.active=true,.last_ms=now};
    record_sample(selected_source(),now,500);
    taskEXIT_CRITICAL();
}

record_integral acquisition_record_snapshot(bool stop,uint16_t *mv)
{
    taskENTER_CRITICAL();
    uint32_t now=xTaskGetTickCount();
    if(stop)recording.active=false;
    record_integral copy=recording;
    *mv=0;
    if(copy.source==selected_source() && now-copy.last_ms<=RECORD_GAP_MS){
        if(copy.source==REC_BQ){
            if(fresh(GAUGE,BQ_VOLTS,now,1000))*mv=devices[GAUGE].cache.value.gauge.mv;
        }else if(meter_ok())*mv=devices[METER].cache.value.meter.uv/1000;
    }
    taskEXIT_CRITICAL();
    return copy;
}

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
    record_event(d,(power_result){.failed=mask},xTaskGetTickCount());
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
    uint32_t end=xTaskGetTickCount();
    acq_completed(&devices[d],r,start,end);
    record_event(d,r,end);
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
    bq_watch_sample(r.ok,v.gauge.ma,v.gauge.operation,now);
    if(r.ok&BQ_SOC)incident_pack(v.gauge.percent,0,0,now);
    if(r.ok&BQ_CELLS_MV){
        bool voltage=(r.ok&BQ_VOLTS) || (!(r.failed&BQ_VOLTS) && fresh(GAUGE,BQ_VOLTS,now,800));
        unsigned n=voltage?incident_series(v.gauge.cells,v.gauge.mv):0;
        incident_cells(v.gauge.cells,n,v.gauge.mv,now);
        incident_pack(-1,g_sys_config.power_type_idx==2?0:g_sys_config.cell_count,n,now);
    }
    acquisition_publish(GAUGE,&v,r,now);
}

bool acquisition_pack(int32_t *ma,uint16_t *mv,bool display)
{
    acq_snapshot s;
    acquisition_copy(GAUGE,&s);
    uint32_t now=xTaskGetTickCount();
    bool current=(s.valid&BQ_AMPS) && now-s.last_ms[__builtin_ctz(BQ_AMPS)]<=(display?3000:500);
    bool voltage=(s.valid&BQ_VOLTS) && now-s.last_ms[__builtin_ctz(BQ_VOLTS)]<=(display?3000:1000);
    *ma=0;
    if(current)current=pack_current_ma(s.value.gauge.ma,g_sys_config.bq_scale,ma);
    *mv=voltage?s.value.gauge.mv:0;
    return current && voltage;
}
