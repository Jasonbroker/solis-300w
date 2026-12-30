#pragma once
#include "port_allowance.h"

/* One reminder per device. UI commands and snapshots use the publisher lock.
 * No journal fields, settings writes, direction changes or power commands. */
bool energy_allowance_begin(unsigned port,unsigned unit,uint32_t target,uint32_t now);
void energy_allowance_read(port_allowance *out,uint32_t now);
void energy_allowance_cancel(void);
void energy_allowance_dismiss(void);
