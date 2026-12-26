#pragma once
#include "bms_link.h"
#if BMS_LINK
#include "../ch582/phone_time.h"
// Local civil seconds from 2000-01-01. Zero denotes an uncalibrated RTC.
uint32_t wall_now(void);
bool wall_manual(const uint8_t fields[6]);
void wall_split(uint32_t stamp,uint8_t fields[6]);
void wall_offer(const uint8_t *packet,uint8_t sequence);
void wall_service(void);
#endif
