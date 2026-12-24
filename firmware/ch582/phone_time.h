#pragma once
#include <stdint.h>
// Local civil time, YY since 2000. The only phone-to-mainboard message.
enum { PHONE_TIME_SIZE=12, PHONE_TIME_CAP=64, PHONE_TIME_REG=0xa9 };
static inline int calendar_valid(const uint8_t *p){
    static const uint8_t days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return p[0]>=26 && p[0]<=99 && p[1]>=1 && p[1]<=12 && p[2]>=1 &&
        p[2]<=days[p[1]-1]+(p[1]==2 && p[0]%4==0) && p[3]<24 && p[4]<60 && p[5]<60;
}
static inline int phone_time_valid(const uint8_t *p,unsigned n,uint8_t sequence){
    if(n!=PHONE_TIME_SIZE || p[0]!='S' || p[1]!='T' || p[2]!=1 ||
       (uint8_t)(sequence-p[3])>1 || !calendar_valid(p+4))return 0;
    uint16_t crc=0;
    for(unsigned i=0;i<10;i++){
        crc^=(uint16_t)p[i]<<8;
        for(unsigned b=0;b<8;b++)crc=(crc<<1)^((crc&0x8000)?0x1021:0);
    }
    return crc==(p[10]<<8|p[11]);
}
