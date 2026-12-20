#pragma once
#include "loader.h"
#include "screen.h"

#define USB_TIMEOUT_MS 30000u
// A missing host is normal until the first complete frame is accepted.
static inline bool transfer_expired(const receiver *r, uint32_t idle_ms){
    return r->offset != 0 && idle_ms >= USB_TIMEOUT_MS;
}
screen_view monitor(const receiver *r, bool connected, uint32_t idle_ms, uint32_t elapsed_ms);
