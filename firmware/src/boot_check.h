#pragma once
#include <stdatomic.h>
#include "loader.h"
#include "bus_profile.h"

// One producer (GUI), one consumer (USB task). Only the GUI may initiate
// a manual reboot. While a job is posted it must leave the journal alone.
enum boot_job { BOOT_IDLE, BOOT_SCAN, BOOT_SCANNED, BOOT_CONFIRM, BOOT_OK, BOOT_FAILED };
typedef _Atomic unsigned boot_job;
_Static_assert(ATOMIC_INT_LOCK_FREE==2,"boot mailbox must not block the GUI");

static inline bool boot_busy(const boot_job *job)
{
    unsigned state=atomic_load(job);
    return state==BOOT_SCAN || state==BOOT_CONFIRM;
}

static inline bool boot_poll(boot_job *job,uint32_t now,uint32_t heartbeat)
{
    switch(atomic_load(job)){
    case BOOT_IDLE: atomic_store(job,BOOT_SCAN); break;
    case BOOT_SCANNED:
        if(now>=5000 && heartbeat && now-heartbeat<1000)
            atomic_store(job,BOOT_CONFIRM);
        break;
    case BOOT_OK: return true;
    }
    return false;
}

static inline void boot_run(boot_job *job)
{
    unsigned state=atomic_load(job);
    if(state!=BOOT_SCAN && state!=BOOT_CONFIRM)return;
    uint32_t start=gui_clock();
    bool scan=state==BOOT_SCAN;
    bool done=scan?developer_storage_ready():developer_confirm();
    boot_cost(scan,gui_clock()-start);
    atomic_store(job,scan?(done?BOOT_SCANNED:BOOT_IDLE):(done?BOOT_OK:BOOT_FAILED));
}
