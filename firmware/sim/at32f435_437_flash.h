#pragma once
#include <stdint.h>
enum { FLASH_OPERATE_DONE=3 };
int flash_sector_erase(uint32_t address);
