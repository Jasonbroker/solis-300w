#pragma once
/* Solis acquisition extension v1. The bus owner is the sole caller of read
 * and execute. Cached SDK values remain available to legacy control code. */
#include <stdint.h>
enum power_device { USB_1, USB_2, USB_3, GAUGE, METER, BOARD_ADC, DEVICE_COUNT };
enum { PORT_LINK=1, PORT_DIRECTION=2, PORT_VI=4, PORT_IC=8, PORT_NTC=16, PORT_PROTOCOL=32,
       PORT_FAULTS=64, PORT_COULOMB=128 };
enum { METER_VI=1, ADC_TEMPS=1 };
/* Bits 0..14 match bq_view.h. Only 0..7 are periodically requested. */
enum { BQ_OPER=1, BQ_AMPS=1u<<15, BQ_VOLTS=1u<<16, BQ_CELLS_MV=1u<<17,
       BQ_SOC=1u<<18, BQ_LEFT=1u<<19, BQ_FULL=1u<<20, BQ_CYCLES=1u<<21,
       BQ_EMPTY_MIN=1u<<22, BQ_FULL_MIN=1u<<23, BQ_SOH=1u<<24 };
typedef struct {
    float volts, amps, watts, battery_amps, ic, ntc;
    float max_wh, remaining_wh;
    uint8_t link, direction, protocol, small_current;
    uint8_t exceptions[21]; /* SW6306 SysExceptionStatus_t, including key event */
} port_value;
typedef struct {
    int32_t uv, ua, uw;
} meter_value;
typedef struct {
    int16_t ntc[6], core;
} board_value;
typedef struct {
    uint16_t mv;
    int16_t ma, cells[6];
    uint16_t percent, remaining, full, cycles, empty_min, full_min, health;
    uint32_t operation;
} gauge_value;
typedef union { port_value port; meter_value meter; board_value board; gauge_value gauge; } power_value;
typedef struct { uint32_t ok, failed; } power_result;
enum power_action { PORT_START, PORT_APPLY, PORT_SWITCH, PORT_SMALL, METER_START,
    GAUGE_DETECT, GAUGE_OFF, CONFIG_STEP, CONFIG_OPEN, CONFIG_PROBE, CONFIG_CLOSE,
    CONFIG_RESET, CONFIG_LIVE, CONFIG_PREFLIGHT };
const uint32_t *power_strategy(unsigned device);
power_result power_read(unsigned device,uint32_t fields,power_value *value);
int power_execute(unsigned device,unsigned action,unsigned arg,unsigned enable);
int power_config_write(unsigned id,float value);
int power_detail_read(unsigned field,uint8_t *out);
