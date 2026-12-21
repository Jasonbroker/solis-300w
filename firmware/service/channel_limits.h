#pragma once
#include "power_api.h"
#include <stdbool.h>

enum limit_state { LIMIT_IDLE, LIMIT_WAIT, LIMIT_OK, LIMIT_FAILED, LIMIT_UNKNOWN, LIMIT_DC_ON };
void limits_load(void);
void limits_store(void);
void limits_poll(unsigned channel);
enum limit_state limits_state(unsigned channel);
port_limits limits_get(unsigned channel);
void limits_request(unsigned channel,port_limits draft);
