#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Port polarity is relative to the module. Battery polarity is relative to the
 * cells. They must never be added together. Each session has its own time base. */
enum energy_port { E_USB1, E_USB2, E_USB3, E_XT30, E_DC, E_MPPT, E_INTERNAL };
enum flow_kind { FLOW_IDLE, FLOW_IN, FLOW_OUT };
enum flow_end { END_LIVE, END_IDLE, END_FLIP, END_PATH, END_LOST, END_REBOOT, END_WORK };
enum pack_source { PACK_NONE, PACK_BQ, PACK_BT, PACK_XT, PACK_CALC };
enum { ENERGY_HISTORY=32, PACK_HISTORY=8, UNKNOWN_SOC=255,
       E_CLOCK=1, E_GAP=2, E_OLD=4, E_SETTLED=8, E_RESTART=16 };
typedef struct {
    uint64_t ma_ms,mw_ms;
    uint32_t start,seconds,peak_mw;
    uint8_t port,kind,end,flags;
} energy_event;
typedef struct {
    uint64_t in_ma_ms,out_ma_ms,in_mw_ms,out_mw_ms;
    uint32_t start,seconds,covered;
    uint8_t source,first,last,flags;
    uint32_t sample_mah,reference_mah;
    uint8_t from,to,scale,series;
    uint32_t missing_ms;
} energy_round;
typedef struct {
    energy_event open[4],closed;
    energy_round pack;
    uint32_t round,generation;
} energy_frame;
_Static_assert(sizeof(energy_event)==32 && sizeof(energy_round)==64 && sizeof(energy_frame)==232,
               "Energy journal wire format");
typedef struct {
    energy_round value;
    uint32_t live_mv;
    int32_t live_ma;
    uint8_t learning_from;
    bool live,learning;
} energy_view;
/* Read-only display snapshot. Not part of the journal. A single conversion
 * lane can represent USB3, DC or MPPT, and an internal XT30 is not a load. */
typedef struct {
    uint16_t mv,ma;
    uint8_t port,kind;
    bool valid;
} energy_lane;
typedef struct {
    energy_lane lane[4];
    uint32_t in_mw,out_mw,pack_mw;
    int32_t pack_ma;
    uint16_t pack_mv;
    uint8_t source,soc,in_count,out_count,unknown;
    bool pack_valid;
} energy_bus;
void energy_bus_read(uint32_t now,energy_bus *out);
/* The measurement callbacks run under the publisher lock. No RTC or storage IO. */
void energy_clock(uint32_t now,uint32_t local_seconds);
uint32_t energy_stamp(uint32_t now,bool *dated);
void energy_port_sample(unsigned channel,unsigned port,unsigned kind,bool valid,
                        uint32_t mv,uint32_t ma,uint32_t now);
void energy_pack_sample(unsigned source,unsigned profile,unsigned scale,unsigned series,
                        int soc,bool valid,int32_t ma,uint32_t mv,uint32_t now);
void energy_wireless(uint32_t session,bool selected,bool valid,uint8_t sequence,
                     unsigned series,int soc,int32_t ma,uint32_t mv,uint32_t now);
void energy_new_round(void);
bool energy_pack_at(unsigned index,uint32_t now,energy_view *view);
unsigned energy_events(int channel,energy_event *rows,unsigned capacity);
bool energy_packet(energy_frame *dest,uint32_t now);
void energy_committed(const energy_frame *sent,uint32_t now);
void energy_restore(const energy_frame *entry,bool newest,bool another_round);
#if defined(SOLIS_SIM) || defined(ENERGY_TEST)
void energy_wipe_sim(void);
#endif
