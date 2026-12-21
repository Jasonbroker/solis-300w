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

/* One bidirectional converter. Values are W, 50 mA and 100 mA respectively.
 * Both IBUS codes zero select protocol control. Never raise V7 current ceilings. */
typedef struct { uint8_t in_w,out_w,in_bus,out_bus,in_bat,out_bat; } port_limits;
#define PORT_DEFAULTS {100,100,0,0,90,90}
static inline int port_limits_valid(port_limits p){
    return p.in_w && p.in_w<=100 && p.out_w && p.out_w<=100 &&
        ((!p.in_bus && !p.out_bus) ||
         (p.in_bus>=4 && p.in_bus<=100 && p.out_bus>=4 && p.out_bus<=140)) &&
        p.in_bat && p.in_bat<=90 && p.out_bat && p.out_bat<=90;
}
// Round down to a hardware step. Zero means the minimum 200 mA would exceed the cap.
static inline unsigned port_dc_ma(port_limits p,unsigned mv,unsigned requested){
    if(mv<5000 || mv>27300)return 0;
    unsigned ceiling=p.out_w*1000000u/mv;
    if(p.out_bus && ceiling>p.out_bus*50u)ceiling=p.out_bus*50u;
    if(ceiling>requested)ceiling=requested;
    return ceiling<200?0:ceiling/50*50;
}
enum { LIMIT_STAGE, LIMIT_WRITE, LIMIT_STATUS };
int power_limits(unsigned device,unsigned action,const port_limits *settings);
