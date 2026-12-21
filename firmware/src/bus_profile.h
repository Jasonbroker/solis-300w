#pragma once
#ifdef SOLIS_BUS_PROFILE
#include <stdint.h>
#include <stdbool.h>
enum { P_INIT_INA, P_INIT_SW3, P_ROUND, P_INA, P_STATUS, P_ADC, P_PROTOCOL, P_SBS, P_COUNT };
enum { BASE_PROFILE_PAGES=10 };
#ifdef SOLIS_BQ_PROFILE
#ifdef SOLIS_SERVICES
enum { BQ_STEPS=17 };
#else
enum { BQ_STEPS=14 };
#endif
enum { BQ_PAGES=BASE_PROFILE_PAGES+BQ_STEPS+1 };
#ifdef SOLIS_BQ_DEADLINE
#ifdef SOLIS_SERVICES
enum { TASK_PAGE=BQ_PAGES+1, GUI_PAGE=TASK_PAGE+1, LIMITS_PAGE=GUI_PAGE+1, PHASE_PAGE=LIMITS_PAGE+1, SW_ADC_PAGE=PHASE_PAGE+1, BUS_PROFILE_PAGES=SW_ADC_PAGE+1 };
enum gui_phase { GUI_LAYOUT, GUI_PAINT, GUI_BQ_BUILD, GUI_BQ_DELETE, GUI_BQ_UPDATE, GUI_OTHER, GUI_BEFORE_RENDER };
uint32_t gui_clock(void);
void boot_cost(bool scan,uint32_t cycles);
void gui_cost(enum gui_phase phase,uint32_t start);
bool gui_slice_due(void);
void detail_profile(unsigned cycles,int status);
void port_profile(unsigned bus,uint32_t mask,uint32_t success);
void gui_profile_render(bool begin);
void gui_profile_end(uint32_t now,uint32_t cycles);
void task_profile_flush(uint32_t pixels);
#else
enum { BUS_PROFILE_PAGES=BQ_PAGES+1 };
#endif
#else
enum { BUS_PROFILE_PAGES=BQ_PAGES };
#endif
void solis_bq_trace(unsigned event, unsigned value);
#else
enum { BUS_PROFILE_PAGES=BASE_PROFILE_PAGES };
#endif
void bus_begin(unsigned phase);
void bus_end(unsigned phase);
const volatile uint32_t *bus_profile_page(unsigned page);
#ifdef SOLIS_SW1_GUARD
void sw1_guard_report(volatile uint32_t *out);
#endif
#else
enum { BUS_PROFILE_PAGES=0 };
#define bus_begin(phase) ((void)0)
#define bus_end(phase) ((void)0)
#endif
