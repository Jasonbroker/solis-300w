#pragma once
#include <stdbool.h>
#include <stdint.h>

// PA8 is TMR1_CH1. P02 and the slot application use the same PWM settings.
enum { PANEL_PWM_HZ = 10000, SPLASH_BRIGHTNESS = 65 };

void slot_panel_begin(void);
bool slot_panel_first_frame(uint32_t now_ms, uint8_t target);
