#pragma once
#include "journal.h"
// All log IO runs in the low priority storage task. The GUI and the bus
// owners only publish snapshots. There is no internal-flash fallback.
#ifdef SOLIS_SIM
static inline bool log_device_busy(void){return false;}
static inline enum store_state log_device_state(void){return STORE_READY;}
#else
void log_worker(uint32_t now);
bool log_device_busy(void);
enum store_state log_device_state(void);
void log_checkpoint(void);
#endif
bool chart_read_slot(unsigned slot,bool choose);
bool chart_write_pending(void);
