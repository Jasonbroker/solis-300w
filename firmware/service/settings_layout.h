#pragma once
// One erase unit shared with the existing device settings. No logs here.
#include "sys_config.h"
#include "../src/bms_link.h"
#include "phone_settings.h"

enum { LIMIT_RECORD=24, POLICY_RECORD=44 };
#define LIMIT_ADDRESS   (SYS_CONFIG_FLASH_ADDR+sizeof(sys_config_t))
#define BINDING_ADDRESS (LIMIT_ADDRESS+LIMIT_RECORD)
#define PHONE_ADDRESS   (BINDING_ADDRESS+LA_RECORD)
#define POLICY_ADDRESS  (PHONE_ADDRESS+PHONE_RECORD)
_Static_assert(sizeof(sys_config_t)==68 && LA_RECORD==32 && PHONE_RECORD==44,
               "published device, limit and binding offsets must not move");
_Static_assert(PHONE_ADDRESS==SYS_CONFIG_FLASH_ADDR+124 &&
               POLICY_ADDRESS==SYS_CONFIG_FLASH_ADDR+168 &&
               POLICY_ADDRESS+POLICY_RECORD<=SYS_CONFIG_FLASH_ADDR+2048,
               "settings area exceeds its layout");
