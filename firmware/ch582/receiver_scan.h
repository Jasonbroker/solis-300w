#pragma once
#include "ant_receiver.h"

namespace receiver {
inline bool identify(const uint8_t *ad,unsigned n,const uint8_t *addr,uint8_t *id){
    if(bridge::matches(ad,n)){
        id[0]=1;memcpy(id+1,addr,6);id[7]=0;la::put(id+8,addr[0]+256*addr[1]);
        return true;
    }
    return la::identify(ad,n,addr,id) || ant_rx::identify(ad,n,addr,id);
}
}
