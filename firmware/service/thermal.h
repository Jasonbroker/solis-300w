#pragma once
#include "acquisition.h"

// One filtered BOARD_ADC feed, independent delivery clocks. Each task owns
// its subscription and runs its callback locally, never on the ADC task.
enum { THERMAL_FAN_MS=500, THERMAL_DISPLAY_MS=2000, THERMAL_STALE_MS=3000 };
typedef struct {
    uint32_t interval, delivered, sample;
    bool started, available;
    void (*receive)(const board_value *);
} thermal_subscription;

static inline thermal_subscription thermal_subscribe(uint32_t ms,void (*receive)(const board_value *))
{
    return (thermal_subscription){.interval=ms,.receive=receive};
}

static inline void thermal_dispatch(thermal_subscription *s,uint32_t now)
{
    // Recheck at expiry even when an old sample arrived just before the deadline.
    if(s->started && now-s->delivered<s->interval &&
       (!s->available || now-s->sample<THERMAL_STALE_MS))return;
    acq_snapshot latest;
    acquisition_copy(BOARD_ADC,&latest);
    uint32_t stamp=latest.last_ms[__builtin_ctz(ADC_TEMPS)];
    // A conversion may finish between the caller reading time and our copy.
    uint32_t age=now-stamp;
    bool fresh=(latest.valid&ADC_TEMPS) && !(latest.failed&ADC_TEMPS) &&
               (age<THERMAL_STALE_MS || stamp-now<=THERMAL_FAN_MS);
    if(!fresh){
        s->available=false;
        return;
    }
    if(s->started && stamp==s->sample)return;
    if(s->started && now-s->delivered<s->interval)return;
    s->available=true;
    s->started=true;
    s->delivered=now;
    s->sample=stamp;
    s->receive(&latest.value.board);
}

static inline int16_t thermal_max_mos(const board_value *v)
{
    int16_t peak=v->ntc[0];
    for(unsigned i=1;i<6;i++)if(v->ntc[i]>peak)peak=v->ntc[i];
    return peak;
}
