#pragma once
#include <stdint.h>
#include <stdbool.h>

// TI SLUUBT5C 6.7. Only the wired Current() word is signed and scaled.
// Do not apply this to CurrentLong(), BLE or already expanded capacities.
static inline bool pack_current_ma(int16_t raw,unsigned factor,int32_t *out)
{
    *out=0;
    if(factor>100)return false;
    int32_t ma=(int32_t)raw*(factor?(int32_t)factor:1);
    if(ma< -300000 || ma>300000)return false; // common recording validity bound
    *out=ma;
    return true;
}
