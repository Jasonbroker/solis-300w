#pragma once
#include <stdbool.h>
#include <stdint.h>

// One independent counter for the internal battery. Positive current charges it.
typedef struct {
    uint64_t in_ua_ms, out_ua_ms, in_uw_ms, out_uw_ms;
    uint32_t started;
    uint32_t enabled;
} xt_totals;
typedef enum { XT_WAIT, XT_READY, XT_STORAGE_ERROR } xt_counter_state;
void xt_counter_sample(uint32_t now, bool valid, int32_t uv, int32_t ua);
// Storage task only. No calls from LVGL callbacks.
void xt_counter_poll(uint32_t now);
void xt_counter_storage_failed(void);
xt_counter_state xt_counter_read(xt_totals *snapshot);
bool xt_counter_change(bool enable, bool reset);
