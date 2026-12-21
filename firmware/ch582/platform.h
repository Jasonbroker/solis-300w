#pragma once
#include <stdint.h>
#include <string.h>
extern "C" {
#include "CONFIG.h"
#include "HAL.h"
alignas(4) uint32_t MEM_BUF[BLE_MEMHEAP_SIZE/4];
}

static uint8_t taskId;
static gapBondCBs_t bond{};
constexpr uint16_t START=1,TICK=2;
inline uint32_t millisNow() {
    // Convert elapsed ticks incrementally so TMOS rollover is harmless.
    static uint32_t prev,ms,rem;
    uint32_t now=TMOS_GetSystemClock(),delta=now-prev;
    prev=now;
    rem+=delta*5;
    ms+=rem/8; rem%=8;
    return ms;
}
inline void run(uint16_t (*events)(uint8_t,uint16_t)) {
    taskId=TMOS_ProcessEventRegister(events);
    tmos_set_event(taskId,START);
    while(true) TMOS_SystemProcess();
}

// WCH startup initializes RAM and jumps directly to main.
extern "C" {
extern void (*__init_array_start[])();
extern void (*__init_array_end[])();
}
inline void constructors() {
    for(auto p=__init_array_start;p!=__init_array_end;++p) (*p)();
}
