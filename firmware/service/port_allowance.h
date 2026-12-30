#pragma once
#include "energy_log.h"

enum allowance_state {
    ALLOW_IDLE=0, ALLOW_RUNNING=1, ALLOW_REACHED=2,
    ALLOW_INTERRUPTED=3, ALLOW_CANCELLED=4
};
enum allowance_unit { ALLOW_MAH=0, ALLOW_MWH=1 };
enum allowance_reason {
    ALLOW_NONE=0, ALLOW_INVALID=1, ALLOW_UNPLUGGED=2, ALLOW_REVERSED=3,
    ALLOW_PATH_CHANGED=4, ALLOW_TIMEOUT=5, ALLOW_NO_OUTPUT=6
};

/* RAM only. Zero-initialize on boot and serialize calls with the publisher.
 * REACHED is a reminder only. Totals include the full crossing interval. */
typedef struct {
    uint64_t ma_ms,mw_ms;
    uint32_t target;
    uint8_t state,reason,port,unit;

    /* Integrator state. Remainders are in halves of mA ms and 1/2000 mW ms. */
    uint32_t last_ms,prev_mv,prev_ma;
    uint16_t mw_rem;
    uint8_t ma_rem;
    bool have_sample;
} port_allowance;

/* E_USB1..E_USB3, 1..9999 mAh or 1..99999 mWh. Failure leaves a unchanged. */
bool allowance_start(port_allowance *a,unsigned port,unsigned unit,uint32_t target,uint32_t now);
void allowance_cancel(port_allowance *a);
/* Use acquisition timestamps, in ms. The first fresh output sets the baseline.
 * Feed ticks even without samples. A gap over 2000 ms ends the session. */
void allowance_sample(port_allowance *a,unsigned channel,unsigned port,unsigned kind,bool valid,
                      uint32_t mv,uint32_t ma,uint32_t now);
void allowance_tick(port_allowance *a,uint32_t now);
