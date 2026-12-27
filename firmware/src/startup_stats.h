#pragma once

#if defined(SOLIS_DEV_SLOT) && defined(SOLIS_SERVICES) && !defined(SOLIS_SIM)
enum fan_sample { FAN_INHERITED, FAN_ON, FAN_HELD, FAN_OFF };
void startup_fan_sample(enum fan_sample phase);
#else
#define startup_fan_sample(phase) ((void)0)
#endif

// Both service targets use DWT timing and bounded DMA waits. Only Next BL
// exposes the diagnostic pages over USB.
#if defined(SOLIS_DEV_SLOT) || defined(SOLIS_SERVICES)
#include <stdint.h>
#include <stdbool.h>
enum startup_event {
    START_SCHED, GUI_BEGIN, GUI_BUILT, GUI_FLUSHED,
    SW1_BEGIN, SW1_END, BQ_DETECT_END, SW1_ADC_BEGIN,
    SW1_ADC_END, SW1_IC_VALID, SBS_BEGIN, SBS_END,
    SBS_CAPACITY, SW2_BEGIN, SW2_END, INA_BEGIN,
    INA_END, SW3_BEGIN, SW3_END, INA_VOLTAGE,
    AUX_BEGIN, AUX_SAMPLE, AUX_VOLTAGE, AUX_WAIT_END,
    SOC_INIT_END, FAN_TEST_END, AUX_LOOP_END, GUI_CELLS,
    GUI_VOLTAGE, GUI_CAPACITY, GUI_NONZERO_SOC, GUI_NONZERO_FLOW,
    STARTUP_COUNT
};
#if defined(SOLIS_SCHEDULED)
#include "bus_profile.h"
enum { PROBE_PAGES=4+BUS_PROFILE_PAGES };
const volatile uint32_t *sw1_probe_page(unsigned index);
#elif defined(SOLIS_SW1_SAMPLE)
enum { PROBE_PAGES=8 };
void sw_sample_begin(void);
void sw_sample_end(void);
const volatile uint32_t *sw1_probe_page(unsigned index);
#elif defined(SOLIS_SW1_TRACE)
enum { PROBE_PAGES=17 };
uint8_t sw_trace_port(unsigned bus);
void sw_trace_adc(bool begin);
const volatile uint32_t *sw1_probe_page(unsigned index);
#elif defined(SOLIS_SW1_PROBE)
enum { PROBE_PAGES=3 };
uint8_t sw1_probe_port(void);
void sw1_probe_timeout(unsigned bus, unsigned pins);
const volatile uint32_t *sw1_probe_page(unsigned index);
#else
enum { PROBE_PAGES=0 };
#endif
enum { STARTUP_BYTES=64, STAMP_PAGES=1+STARTUP_COUNT/4, STARTUP_PAGES=STAMP_PAGES+6+PROBE_PAGES };
enum sw1_step { SW1_INIT, SW1_PORT, SW1_SYSTEM, SW1_ADC, SW1_STATUS };
void startup_sw1(enum sw1_step step, uint8_t result);
void startup_begin(void);
#ifdef SOLIS_SERVICES
void startup_restart_status(unsigned state,unsigned flags);
#endif
void startup_gui_begin(void);
void startup_gui_end(void);
#ifndef SOLIS_SIM
void startup_ina_sample(uint32_t now,bool valid);
void startup_ina_error(void);
void startup_ina_display(bool held);
#endif
bool startup_pending(enum startup_event event);
void startup_mark(enum startup_event event);
uint8_t *startup_page(unsigned page);
#else
// Keep the driver call and all timing/side effects in the regular firmware.
#define startup_sw1(step, result) ((void)(result))
#define startup_begin() ((void)0)
#define startup_gui_begin() ((void)0)
#define startup_gui_end() ((void)0)
#define startup_mark(event) ((void)0)
#endif
#if (!defined(SOLIS_DEV_SLOT) && !defined(SOLIS_SERVICES)) || defined(SOLIS_SIM)
#define startup_ina_sample(now,valid) ((void)0)
#define startup_ina_error() ((void)0)
#define startup_ina_display(held) ((void)0)
#endif
