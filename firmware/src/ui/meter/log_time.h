#pragma once
#include <stdbool.h>
#include <stdint.h>

// A separate trailer leaves all old offsets intact. Elapsed time is sampled
// from ticks, never extrapolated from the currently selected interval. Each
// delta encodes the difference between two rounded cumulative minutes.
#define LOG_TIME_V1 0x31474f4cu
typedef struct {
    uint32_t tag, missing_sec;
    uint8_t sources, cell_count, limited, reserved;
    uint8_t delta[VC_MAX_POINTS];
    uint32_t checksum;
} log_timing;

static log_timing timing[VC_MAX_GROUPS];
static int32_t residual_ms;
static uint32_t minute_at[VC_MAX_POINTS];
static bool timed_axis;
static bool log_save_failed;

static void log_begin(unsigned group){
    log_timing *t=&timing[group];
    memset(t,0,sizeof *t);
    t->tag=LOG_TIME_V1;
    t->cell_count=g_sys_config.cell_count;
    residual_ms=0;
    log_save_failed=false;
}
static void log_stamp(unsigned group,unsigned index,uint32_t dt_ms){
    log_timing *t=&timing[group];
    if(t->tag!=LOG_TIME_V1 || index>=VC_MAX_POINTS)return;
    if(dt_ms>=256u*60000u || dt_ms<60000u){
        t->tag=0;
        return;
    }
    int32_t total=(int32_t)dt_ms+residual_ms;
    unsigned minutes=(total+30000)/60000;
    if(!minutes || minutes>255){t->tag=0;return;}
    residual_ms=total-(int32_t)minutes*60000;
    t->delta[index]=(uint8_t)minutes;
    if(t->cell_count!=g_sys_config.cell_count)t->cell_count=0;
    t->limited|=g_vc_state.cap_accum_uah==INT32_MAX;
}
static bool log_axis(unsigned group,unsigned n){
    const log_timing *t=&timing[group];
    if(!n || t->tag!=LOG_TIME_V1 || n>VC_MAX_POINTS)return false;
    unsigned sum=0;
    for(unsigned i=0;i<n;i++){
        if(!t->delta[i])return false;
        sum+=t->delta[i];
        minute_at[i]=sum;
    }
    return true;
}
// Include the old record as well as the trailer in the consistency check.
static uint32_t log_checksum(const void *record,unsigned bytes){
    const uint8_t *p=record;
    uint32_t h=2166136261u;
    for(unsigned i=0;i<bytes;i++)h=(h^p[i])*16777619u;
    return h;
}
