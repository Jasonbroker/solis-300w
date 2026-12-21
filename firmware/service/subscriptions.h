#pragma once
#include <stdbool.h>
#include "power_api.h"
enum { ACQ_FIELDS=25, ACQ_SUBSCRIBERS=8 };
typedef uint32_t acq_handle;
typedef void (*acq_callback)(unsigned device,uint32_t changed,void *context);
typedef struct {
    uint32_t mask, interval, pending, generation;
    acq_callback callback;
    void *context;
} acq_subscription;
typedef struct {
    power_value value;
    uint32_t valid, failed, last_ms[ACQ_FIELDS];
} acq_snapshot;
typedef struct {
    acq_subscription subscriber[ACQ_SUBSCRIBERS];
    acq_snapshot cache;
    uint32_t period[ACQ_FIELDS], attempted[ACQ_FIELDS], tried, active;
    const uint32_t *defaults;
} acq_registry;
/* Caller serializes access. An override applies to the selected mask only.
 * Use another handle to override a subset. Zero selects field defaults. */
acq_handle acq_subscribe(acq_registry *,uint32_t mask,uint32_t override_ms,acq_callback,void *);
bool acq_unsubscribe(acq_registry *,acq_handle);
uint32_t acq_due(const acq_registry *,uint32_t now);
void acq_completed(acq_registry *,power_result,uint32_t started,uint32_t finished);
void acq_invalidate(acq_registry *,uint32_t mask);
