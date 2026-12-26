#pragma once
#include <stdint.h>
#include <stdbool.h>

// A single owner (I2C2) publishes a snapshot. LVGL only requests pages.
enum bq_view_page { BQ_CLOSED, BQ_NOW, BQ_CELLS, BQ_ARCHIVE, BQ_PROTECTION };
enum bq_field { OP, SAFETY, PF, TEMP, CHARGING, ALERT, PF_ALERT, BALANCE,
                DESIGN, ERROR_PCT, MFG, EXTREMA, PEAKS, COUNTS, HEAT_COUNTS, FIELD_COUNT };
#define BQ_BIT(i) (1u << (i))
typedef struct {
    uint32_t valid, op, safety, pf, charging, alert, pf_alert;
    uint16_t temperature[3], balance_s[6], lo[6], hi[6], spread, events[8];
    uint16_t error_pct, mfg;
    uint32_t design_mah, peak_ma[2];
    int8_t hot[3], cold;
    uint8_t hours2[6];
    uint32_t last_safety; // last nonzero SafetyStatus during this wired connection
} bq_view_data;

void bq_view_select(enum bq_view_page page);
void bq_view_copy(bq_view_data *dst);
void bq_view_poll(bool online, bool slot);
void bq_view_operation(uint32_t status);

#ifdef SOLIS_SERVICES
void bq_watch_sample(uint32_t ok, int ma, uint32_t operation, uint32_t now);
bool bq_view_changed(void);
// GUI owner only, after cache callbacks and before lv_timer_handler.
void bq_view_dispatch(void);
#endif
