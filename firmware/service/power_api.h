#pragma once
/* Solis acquisition extension v2. The bus owner is the sole caller of read
 * and execute. Cached SDK values remain available to legacy control code. */
#include <stdint.h>
enum power_device { USB_1, USB_2, USB_3, GAUGE, METER, BOARD_ADC, DEVICE_COUNT };
enum { PORT_LINK=1, PORT_DIRECTION=2, PORT_VI=4, PORT_IC=8, PORT_NTC=16, PORT_PROTOCOL=32,
       PORT_FAULTS=64, PORT_COULOMB=128, PORT_RATING=256, PORT_CHIP=512,
       PORT_GAUGE=1024, PORT_LEARNING=2048, PORT_FIELDS=4095 };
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
    /* Same transactions as link, direction, VI and protocol. These are per
     * converter. None of the values here is the external pack BMS. */
    float battery_volts;
    uint16_t request_mv, input_ma, battery_limit_ma;
    uint8_t inputs, system, typec, fast, idle, mppt, events;
    /* Optional views only. Never add to the resident home subscription. */
    uint8_t out_w, in_w, revision, soc, usable, learning;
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
// A one-shot SBS word, outside the periodic field bitmap. 0xffff = maximum.
enum { POWER_SBS_REQUEST=0x80 };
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

/* Optional per-converter protocol policy. Stable IDs for stored overrides.
 * One bit = one enabled feature, never a raw register byte. The caller owns
 * exactly "mask". ceiling_v is meaningful when RULE_CEILING is selected.
 * PPS slots can only be edited when the chip already controls them manually. */
enum port_rule {
    RULE_FAST_IN, RULE_FAST_OUT, RULE_CEILING, RULE_HIGH_LOW_W,
    RULE_QC2, RULE_QC3, RULE_QC3_PLUS, RULE_FCP, RULE_AFC, RULE_SCP_H, RULE_SCP_L,
    RULE_PE, RULE_SFCP, RULE_UFCS, RULE_UFCS_IN, RULE_AFC_IN, RULE_SCP_IN,
    RULE_HVDCP_IN, RULE_PD, RULE_PD_IN, RULE_20, RULE_15, RULE_12, RULE_9,
    RULE_PPS0, RULE_PPS1, RULE_PPS2, RULE_PPS3,
    RULE_UFCS_5, RULE_UFCS_10, RULE_UFCS_20, RULE_COUNT
};
#define RULE_BIT(n) (1u<<(n))
#define RULE_ALL (RULE_BIT(RULE_COUNT)-1u)
#define RULE_PPS (15u<<RULE_PPS0)
#define RULE_UFCS_LEVELS (7u<<RULE_UFCS_5)
typedef struct {
    uint32_t mask, enabled;
    uint8_t ceiling_v;
} port_policy;
enum policy_action { POLICY_READ, POLICY_APPLY, POLICY_PD_REPLAY, POLICY_UFCS_REPLAY,
                     POLICY_STAGE, POLICY_BOOT_STATUS, POLICY_PROFILES, POLICY_GROUP };
enum policy_result { POLICY_OK, POLICY_BUSY, POLICY_IO, POLICY_UNCERTAIN,
                     POLICY_INVALID, POLICY_AUTOMATIC, POLICY_MISMATCH, POLICY_NO_UFCS };
static inline int policy_valid(port_policy p){
    return !(p.mask&~RULE_ALL) && !(p.enabled&~p.mask) &&
        !(p.enabled&RULE_BIT(RULE_CEILING)) && (!(p.mask&RULE_BIT(RULE_CEILING)) ||
        p.ceiling_v==20 || p.ceiling_v==15 || p.ceiling_v==12 || p.ceiling_v==9);
}
/* Owner task only. READ returns an editable mask, not a list of advertised PDOs.
 * APPLY merges edits with a fresh chip read and checks the result. */
int power_policy(unsigned device,unsigned action,const port_policy *edit,port_policy *actual);

/* One explicit, read-only snapshot. Manual current entries are meaningful
 * only with the corresponding MANUAL flag. Not a decoded source PDO list. */
enum { MANUAL_FIXED=1, MANUAL_PPS=2, MANUAL_UFCS=4 };
typedef struct {
    port_policy rules;
    uint16_t fixed_ma[5],pps_ma[4],ufcs_ma[3],cell_mv;
    uint8_t manual,series,role,guards,pps_min_dv,pps_offset_da;
    uint8_t qc2_v,qc3_v,qc3plus_w,afc_v,fcp_v,pe_v,sfcp_v,dpdm_w;
    uint8_t pd_flags,auto_pps_cp;
} port_profiles;
int power_profiles(unsigned device,port_profiles *out);

/* SW6306 V1.0.0 read-only windows. Never expose arbitrary addresses.
 * WC commands, page selector and shared ADC mux remain with their owners. */
enum { REGISTER_GROUPS=19, REGISTER_WIDTH=8 };
typedef struct { uint8_t bytes[REGISTER_WIDTH]; } port_registers;
static inline const uint16_t *power_addresses(unsigned group){
    static const uint16_t list[REGISTER_GROUPS][REGISTER_WIDTH]={
        {0x001,0x00e,0x00f,0x010,0x011,0x012,0x013,0x014},
        {0x015,0x018,0x019,0x01a,0x01c,0x01d,0x023,0x025},
        {0x028,0x029,0x02a,0x02b,0x02c,0x04b,0x04c,0x050},
        {0x040,0x041,0x042,0x043,0x044,0x045,0x046,0x047},
        {0x048,0x049,0x04a,0x04f,0x051,0x052},
        {0x086,0x087,0x088,0x089,0x08a,0x08b,0x08c},
        {0x094,0x099,0x0a2},
        {0x0a4,0x0a5,0x0a6,0x0a9,0x0aa,0x0ab,0x0ac},
        {0x100,0x101,0x102,0x103,0x104,0x106,0x107,0x108},
        {0x109,0x10a,0x10b,0x10c,0x10d,0x10e,0x10f},
        {0x110,0x111,0x112,0x113,0x114,0x115,0x116},
        {0x117,0x118,0x119,0x11a,0x11b,0x11d,0x11e},
        {0x11f,0x120,0x122,0x123,0x124,0x12a,0x12b,0x12c},
        {0x12d,0x12e,0x12f,0x130},
        {0x132,0x133,0x134,0x135,0x136,0x137},
        {0x138,0x139,0x13a,0x13b,0x13c,0x13d,0x13e},
        {0x13f,0x140,0x141,0x142,0x14b,0x153},
        {0x143,0x144,0x145,0x146,0x147,0x148,0x149,0x14a},
        {0x14d,0x14e,0x14f,0x150,0x151,0x154,0x155,0x156},
    };
    return group<REGISTER_GROUPS?list[group]:0;
}
int power_registers(unsigned device,unsigned group,port_registers *out);

/* Cached, no bus I/O. Rows are Standard Temp Low, Standard Temp High,
 * Recommended Temp. Columns are the three Low/Med/High requests, in mA.
 * Returns 1 only for a complete table from the current config session.
 * With NULL the same check is made without copying the values. */
int power_charge_table(int32_t levels[9]);
