#pragma once
#include <stdint.h>
#include <string.h>
enum { CONTROL_CAP=128, CONTROL_REQUEST=0xaa, CONTROL_RESPONSE=0xab,
       CONTROL_SIZE=76, CONTROL_REPLY=20, CONTROL_READ=1, CONTROL_PAIR=2, CONTROL_SET=3 };
static inline uint16_t control_crc(const uint8_t *p,unsigned n){
    uint16_t c=0;
    while(n--){
        c^=(uint16_t)*p++<<8;
        for(int i=0;i<8;i++)c=(c<<1)^((c&0x8000)?0x1021:0);
    }
    return c;
}
static inline int control_valid(const uint8_t *p,unsigned n){
    return control_crc(p,n-2)==(p[n-2]*256u+p[n-1]);
}
#ifdef __cplusplus
namespace phone {
// One in-flight message per subscribed link. The module never interprets a signature.
struct Control {
    uint8_t request[CONTROL_SIZE]{},reply[CONTROL_REPLY]{};
    unsigned next=0;
    bool ready=false,notify=false;
    uint32_t since=0;
    bool input(const uint8_t *v,unsigned n,uint32_t now){
        if(n!=20 || ready)return false;
        if(v[0]==0){next=0;since=now;}
        if(v[0]!=next || next>=4 || now-since>5000)return false;
        memcpy(request+19*next,v+1,19);
        if(++next<4)return true;
        next=0;
        if(request[0]<CONTROL_READ || request[0]>CONTROL_SET || request[2]>2 ||
           !control_valid(request,sizeof request))return false;
        ready=true;since=now;return true;
    }
    bool response(const uint8_t *p){
        if(!ready || p[0]!='S' || p[1]!='C' || p[2]!=request[1] ||
           (p[3]>>6)!=request[2] || !control_valid(p,CONTROL_REPLY))return false;
        memcpy(reply,p,CONTROL_REPLY);notify=true;
        return true;
    }
    bool expired(uint32_t now)const{return ready && now-since>(request[0]==CONTROL_PAIR?35000u:8500u);}
};
}
#endif
