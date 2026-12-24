#pragma once
#include "lian.h"
namespace phone {
inline bool valid(const uint8_t *p,unsigned len=40){
    if((len!=40 && len!=76) || p[36]!=(len==76))return false;
    return p[0]=='S' && p[1]=='P' && p[2]==1 && la::be(p+len-2)==la::crc(p,len-2);
}
// No MAC addresses or raw control traffic are exported. Five MTU-23 notifications.
inline void compose(uint8_t *out,const uint8_t *pd,const uint8_t *bms,uint32_t version,uint8_t status=0){
    memcpy(out,pd,38);
    out[4]&=~0x20; // Only this receiver can assert active balancing.
    out[37]=0; // Reserved in v1. Bit 7 marks a LiAn status snapshot.
    memset(out+38,0,36);
    if(pd[36]==1){
        memcpy(out+38,pd+38,36);
    }else if(bms[3]==3){
        if(bms[4]==3){
            out[37]=status;
            // Old receivers used a clear bit 4 for unknown. Explicitly mark ON.
            if((status&(LA_STATUS_VALID|LA_BALANCE_OFF))==LA_STATUS_VALID)out[4]|=0x20;
        }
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
