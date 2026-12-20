#pragma once
#include "loader.h"
#include "screen.h"

#define USB_TIMEOUT_MS 30000u
screen_view monitor(const receiver *r, bool connected, uint32_t idle_ms, uint32_t elapsed_ms);
