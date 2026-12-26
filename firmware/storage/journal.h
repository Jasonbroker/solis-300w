#pragma once
#include <stdbool.h>
#include <stdint.h>

// Only the low priority worker may use this driver. NOR reads/writes are
// intentionally not performed in the GUI, a sampler, or an interrupt.
enum stream_id { FLOWS, LIVE_SAMPLES, TRIPS, TRACE0, TRACE1, TRACE2, TRACE3, STREAMS };
enum store_state { STORE_SCAN, STORE_READY, STORE_OCCUPIED, STORE_IO };
enum { SEGMENT=4096, PAGE=256, SMALL_PAYLOAD=232, TRACE_PAYLOAD=4072,
       FLOW_SLOTS=160, LIVE_SLOTS=96, TRIP_SLOTS=32, RESERVED_SECTORS=30 };
void journal_start(bool next_bl);
enum store_state journal_scan(void);
enum store_state journal_state(void);
uint32_t journal_latest(enum stream_id id);
bool journal_append(enum stream_id id,const void *payload,unsigned size);
bool journal_back(enum stream_id id,unsigned back,void *payload,unsigned size);
