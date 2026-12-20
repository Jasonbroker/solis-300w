#pragma once
#ifndef SOLIS_DEV_SLOT
#include "at32f435_437.h"

// A standalone application has no reserved SPI journal. Keep its one-shot
// request in a spare backup word and never arm the factory IAP flag.
#define SOLIS_NEXT_MARK 0x4e58424cu
static inline void mark_next_request(void){
    if(ertc_bpr_data_read(ERTC_DT20)==0){
        pwc_battery_powered_domain_access(TRUE);
        ertc_bpr_data_write(ERTC_DT20,SOLIS_NEXT_MARK);
    }
}
static inline void consume_next_request(void){
    if(ertc_bpr_data_read(ERTC_DT20)==SOLIS_NEXT_MARK){
        pwc_battery_powered_domain_access(TRUE);
        ertc_bpr_data_write(ERTC_DT20,0);
    }
}
#endif
