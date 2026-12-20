#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sys_config.h"
#include "battery_monitor.h"

/* Opt in only on an exact tag. V7 DC uses bytes 0..3 and themes use 16. */
static inline bool xt30_internal(void){
    return g_sys_config.reserved_future[14]=='X' && g_sys_config.reserved_future[15]==0x30;
}
static inline void xt30_set_internal(bool on){
    g_sys_config.reserved_future[14]=on?'X':0;
    g_sys_config.reserved_future[15]=on?0x30:0;
}

/* Positive INA current flows from the module to XT30. With a battery
 * attached there, positive means charging the battery. */
typedef struct {
    int32_t ma;
    uint16_t mv;
    bool valid;
} xt30_sample_t;
void xt30_publish(int32_t uv,int32_t ua);
xt30_sample_t xt30_sample(void);
// Display only. Never feed a held reading into integration or power control.
xt30_sample_t xt30_display_sample(void);
xt30_sample_t solis_xt30_card(void);

static inline int32_t xt30_pack_ma(xt30_sample_t s,bool bq,int32_t bq_ma){
    return bq?bq_ma:s.ma;
}

static inline void xt30_pack_monitor(battery_monitor_t *m,xt30_sample_t s){
    // The SDK's sum estimates the current at the rear terminals. When the
    // battery is on XT30 the shunt already measures the entire net flow.
    m->total_current_ma=s.ma;
    m->state=s.ma>50?BATT_STATE_CHARGING:s.ma< -50?BATT_STATE_DISCHARGING:BATT_STATE_RELAX;
}

static inline void port_totals(const float watts[4],const uint8_t dir[4],const uint8_t plug[4],
                               float *in,float *out){
    *in=*out=0;
    int count=xt30_internal()?3:4;
    for(int i=0;i<count;i++){
        if(!plug[i])continue;
        float w=watts[i]<0?-watts[i]:watts[i];
        if(dir[i]==0)*out+=w;
        if(dir[i]==1)*in+=w;
    }
}
