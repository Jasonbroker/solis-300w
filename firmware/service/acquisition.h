#pragma once
#include "subscriptions.h"
/* Open/close callbacks on the GUI task. No LVGL calls in a bus task. */
void acquisition_init(acq_callback home);
acq_handle request_open(unsigned device,uint32_t fields,uint32_t period_ms,
                        acq_callback callback,void *ctx,acq_snapshot *initial);
// Coalescing one-shot requests have no listener or page lifetime. Call
// acquisition_copy for the result, or use an existing listener.
bool request_once(unsigned device,uint32_t fields);
bool request_close(unsigned device,acq_handle handle);
void acquisition_dispatch(void);
void acquisition_copy(unsigned device,acq_snapshot *out);
void acquisition_invalidate(unsigned device,uint32_t mask);
uint32_t acquisition_due(unsigned device,uint32_t now);
void acquisition_publish(unsigned device,const power_value *value,power_result result,uint32_t start);
void acquisition_gauge_tick(void);
void acquisition_adc(void);
bool acquisition_meter(void);
bool acquisition_pack(int32_t *ma,uint16_t *mv,bool display);
bool acquisition_terminal(float *amps,float *volts);
