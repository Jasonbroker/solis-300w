#pragma once
#include "power_api.h"
#include <stdbool.h>

enum { PORT_SAVING=32, PORT_UNREAD, PORT_SHARED };
typedef struct {
    port_policy chip;
    uint16_t revision;
    uint8_t action, status, restore_error;
} protocol_view;
protocol_view protocols_view(unsigned channel);
bool protocols_group(unsigned i,unsigned group,port_registers *out);
bool protocols_profiles(unsigned channel,port_profiles *copy);
bool protocols_request(unsigned channel,unsigned action,port_policy patch);
void protocols_poll(unsigned channel);
void protocols_load(void);
void protocols_store(void);
#ifdef SOLIS_SIM
void protocols_sim_result(unsigned channel,int next_rc);
#else
// Use only inside the port's bus task. The phone represents some IN and
// OUT controls by one switch. Keep local per-direction overrides intact.
port_policy protocols_saved(unsigned i);
void protocols_sync_saved(unsigned i,port_policy patch);
int port_policy_transfer(unsigned i,unsigned op,const port_policy *edit,port_policy *actual,port_profiles *profile,port_registers *regs);
#endif
