#pragma once
#include "lian.h"
namespace phone {
inline bool valid(const uint8_t *p){
    return p[0]=='S' && p[1]=='P' && p[2]==1 && la::be(p+38)==la::crc(p,38);
}
// No MAC addresses or raw control traffic are exported. Five MTU-23 notifications.
inline void compose(uint8_t *out,const uint8_t *pd,const uint8_t *bms,uint32_t version){
    memcpy(out,pd,38);
    memset(out+38,0,36);
    if(bms[3]==3){
        out[38]=bms[4];
        memcpy(out+39,bms+11,3);
        memcpy(out+42,bms+15,32);
    }
    la::put(out+74,version>>16);la::put(out+76,version);
    la::put(out+78,la::crc(out,78));
}
inline void fragment(uint8_t *out,const uint8_t *data,unsigned i){
    out[0]='S';out[1]=1;out[2]=data[3];out[3]=i;
    memcpy(out+4,data+i*16,16);
}
}
