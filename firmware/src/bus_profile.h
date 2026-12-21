#pragma once
#ifdef SOLIS_BUS_PROFILE
#include <stdint.h>
enum { P_INIT_INA, P_INIT_SW3, P_ROUND, P_INA, P_STATUS, P_ADC, P_PROTOCOL, P_SBS, P_COUNT };
enum { BUS_PROFILE_PAGES=10 };
void bus_begin(unsigned phase);
void bus_end(unsigned phase);
const volatile uint32_t *bus_profile_page(unsigned page);
#else
enum { BUS_PROFILE_PAGES=0 };
#define bus_begin(phase) ((void)0)
#define bus_end(phase) ((void)0)
#endif
