#pragma once

// In-memory evidence, never a source of control decisions. All inputs are
// successfully sampled values unless a failure is explicitly indicated.
#include <stdbool.h>
#include "power_api.h"
#include "../src/bq_view.h"

enum incident_kind {
    REPORT_NONE, REPORT_SAFETY, REPORT_PF, REPORT_SW, REPORT_LIMITED,
    REPORT_STOP, REPORT_DROP, REPORT_LOW_V, REPORT_BQ_LOST, REPORT_PORT_DATA,
    REPORT_SERIES, REPORT_RESTORE, REPORT_BT_LOST
};
enum { INCIDENT_HISTORY=8, OP_SS=1u<<11, OP_PF=1u<<12, OP_XCHG=1u<<14 };
typedef struct {
    uint32_t serial, when, flags, local;
    int32_t charging_ma;             // last good BQ reading before a drop
    uint16_t port_dw[3], before_dw, after_dw;    // tenths of watts, valid only with source mask
    uint8_t kind, channel, sources, before_cells, seen_cells, trips;
    bool unread, has_ma, has_request, archived;
    uint16_t request_ma;             // SBS word read AFTER protection, never a threshold
    uint16_t cell_mv[6],pack_mv;     // only a coherent sampled cell frame
    uint8_t cell_count, request_scale;
} incident;

// Port owners request a single status block on a rising shutdown edge.
bool incident_port(unsigned channel,const port_value *port,power_result result,uint32_t now);
void incident_restore(unsigned channel,unsigned error,uint32_t now);
// One service task owns all the BQ callbacks. The periodic link tick also runs
// without a BQ. No I2C calls, sleeping, allocation or LVGL calls in this layer.
void incident_gauge(uint32_t ok,int ma,uint32_t operation,uint32_t now);
void incident_cells(const int16_t *mv,unsigned n,unsigned total,uint32_t now);
void incident_pack(int percent,unsigned configured,unsigned seen,uint32_t now);
void incident_link(bool enabled,bool online,uint32_t now);
void incident_detach(void);
void incident_wireless(uint32_t session,bool active,bool live,uint8_t seq,
                       unsigned configured,unsigned seen,uint32_t now);
unsigned incident_due(uint32_t now);
void incident_result(unsigned field,bool ok,uint32_t bits,bool probe,uint32_t now);

// A single, user-initiated check shares the existing gauge owner and the
// same status transaction as an automatic check. Reading this cache is free.
typedef struct {
    uint32_t op, safety;
    int ma, percent;
    uint8_t seen,configured;
    bool enabled,online,op_ok,ma_ok,soc_ok,pending,safety_ok;
} charge_check;
void incident_check(charge_check *out,bool request,uint32_t now);

// Ranked unread head for the banner. History index 0 = most recent.
bool incident_head(incident *out);
bool incident_get(unsigned index,incident *out);
void incident_read(uint32_t serial);
unsigned incident_count(void);
void incident_archive(const incident *s);
unsigned incident_series(const int16_t *cells,unsigned total);
