#pragma once
#include <stdint.h>
enum { ERTC_DT19=18, ERTC_DT20=19 };
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
void pwc_battery_powered_domain_access(int enable);
uint32_t ertc_bpr_data_read(int reg);
void ertc_bpr_data_write(int reg,uint32_t data);
