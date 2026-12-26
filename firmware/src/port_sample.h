#pragma once
#include <stdbool.h>
#include <stdint.h>

// Each existing bus owner keeps its own clock. Deadlines count 50 ms
// slots, including missed slots. No transaction is queued for a missed tick.
enum {
    POLL_MS=50, POWER_SLOTS=200/POLL_MS, PROTOCOL_SLOTS=1000/POLL_MS,
    TEMP_SLOTS=5000/POLL_MS, REPROBE_SLOTS=5000/POLL_MS,
    SBS_SLOTS=200/POLL_MS, BALANCE_SLOTS=500/POLL_MS, VIEW_SLOTS=100/POLL_MS
};
enum { POWER_DUE=1, IC_DUE=2, NTC_DUE=4 };
typedef struct {
    uint32_t start, slot, power, ic, ntc, protocol, sbs, detect, balance, view, ina, ina_retry;
    bool retried, have_port;
#ifdef SOLIS_SERVICES
    bool ic_deferred;
#endif
    uint8_t port;
} port_clock_t;

static inline port_clock_t port_clock_init(uint32_t now)
{
    // Power and IC on the first tick. Stagger the other first reads.
    return (port_clock_t){.start=now,.protocol=1,.ntc=2,.sbs=3,.detect=REPROBE_SLOTS,
                          .balance=BALANCE_SLOTS,.ina_retry=REPROBE_SLOTS};
}

static inline bool poll_due(uint32_t slot,uint32_t *deadline,unsigned period)
{
    if((int32_t)(slot-*deadline)<0)return false;
    *deadline=slot+period;
    return true;
}

// An overrun advances to the next slot on the original clock grid.
static inline uint32_t poll_advance(port_clock_t *c,uint32_t now)
{
    uint32_t elapsed=now-c->start;
    uint32_t slots=elapsed/POLL_MS+(elapsed%POLL_MS!=0);
    if(!slots)slots=1;
    c->slot+=slots;
    c->start+=slots*POLL_MS;
    return c->start-now;
}

#ifdef SOLIS_SERVICES
void sw1_bind_limit_reads(void);
void port_control_read(unsigned i,bool active);
uint8_t sw2_control_read(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len);
uint8_t sw1_start(void);
#ifdef SOLIS_DEV_SLOT
enum { SW_PROTOCOL_PAGE=11, SW_DIAG_PAGES=SW_PROTOCOL_PAGE+3 };
uint8_t *sw1_snapshot(unsigned page);
#endif
#endif
void port_sample(port_clock_t *clock,unsigned bus,bool control_active);
void port_wait(port_clock_t *clock,unsigned bus);
