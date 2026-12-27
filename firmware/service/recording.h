#pragma once
#include <stdbool.h>
#include <stdint.h>

// Only for charge history. Never extend the control or display freshness gates.
// +57 valid meter samples were up to 1746 ms apart. Reject longer stalls,
// explicit failures and discontinuities instead of extrapolating across them.
enum { RECORD_GAP_MS=2000, UA_MS_PER_UAH=3600000 };
typedef enum { REC_NONE, REC_BQ, REC_XT30, REC_ESTIMATE } record_source;
typedef struct {
    uint64_t ua_ms, covered_ms, missing_ms;
    uint32_t last_ms, magnitude_ua;
    record_source source;
    bool active;
    uint8_t sources; // OR of sources that contributed covered intervals
} record_integral;

static inline void record_step(record_integral *r, uint32_t now,
                               record_source source, int32_t ua)
{
    if(!r->active)return;
    uint32_t dt=now-r->last_ms;
    if(source!=REC_NONE && r->source==source && dt<=RECORD_GAP_MS){
        // Hold the preceding sample only between consecutive valid endpoints.
        r->ua_ms+=(uint64_t)r->magnitude_ua*dt;
        r->covered_ms+=dt;
        if(dt)r->sources|=(uint8_t)(1u<<source);
    }else r->missing_ms+=dt;
    r->last_ms=now;
    r->source=source;
    r->magnitude_ua=ua<0?0u-(uint32_t)ua:(uint32_t)ua;
}

static inline int32_t record_uah(uint64_t ua_ms)
{
    uint64_t value=ua_ms/UA_MS_PER_UAH;
    return value>INT32_MAX?INT32_MAX:(int32_t)value;
}
