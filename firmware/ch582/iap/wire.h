#pragma once
#include <stdint.h>
#include <string.h>

namespace update {
constexpr uint32_t base[]={0xc000,0x3d000}, bank=196*1024, cap=bank-256;
constexpr uint32_t record[]={0x6e000,0x6f000};
constexpr uint8_t enterFlag=0xe1,confirmFlag=0xc1;
enum { App, Loader, Receiving, Trial };
enum { Enter=1, Open, Header, Data, Try, Confirm, Cancel };
struct Packet {
    uint8_t tag[2],protocol,op;
    uint32_t session,index;
    uint8_t data[32];
    uint32_t crc;
};
struct Status {
    uint8_t tag[2],protocol,mode,active,target;
    uint16_t flags;
    uint32_t session,next,version;
    uint8_t uid[8];
    uint32_t error,running,abi,reserved;
    uint32_t crc;
};
static_assert(sizeof(Status)==48 && sizeof(Packet)==48);
inline uint32_t crc(const void *data,unsigned n) {
    auto p=static_cast<const uint8_t*>(data);
    uint32_t c=~0u;
    while(n--){
        c^=*p++;
        for(int i=0;i<8;i++) c=(c>>1)^((c&1)?0xedb88320:0);
    }
    return ~c;
}
inline bool valid(const Packet &p){
    return p.tag[0]=='S' && p.tag[1]=='U' && p.protocol==1 && p.session && p.crc==crc(&p,44);
}
inline bool zero(const uint8_t *p,unsigned n){
    while(n--) if(*p++)return false;
    return true;
}
inline bool addressed(const Packet &p,const Status &s){
    return !p.index && !memcmp(p.data,s.uid,8) && zero(p.data+8,24);
}
#ifndef IAP_NATIVE
// The last 128 bytes are excluded from both linker scripts, including the stack.
inline Status *handoff(){return reinterpret_cast<Status*>(0x20007f80u);}
static Packet inbox;
static volatile bool pendingPacket;
static Status output;
inline void receive(const uint8_t *src){
    if(pendingPacket)return;
    memcpy(&inbox,src,sizeof inbox);
    asm volatile("" ::: "memory");
    pendingPacket=true;
}
inline bool take(Packet &p){
    if(!pendingPacket)return false;
    asm volatile("" ::: "memory");
    p=inbox;
    asm volatile("" ::: "memory");
    pendingPacket=false;
    return true;
}
inline void publishStatus(Status &s){
    s.crc=crc(&s,44);
    PFIC_DisableIRQ(I2C_IRQn);
#if defined(SOLIS_RX_APP) || defined(SOLIS_USB_IAP)
    PFIC_DisableIRQ(USB_IRQn);
#endif
    asm volatile("" ::: "memory");
    output=s;
    asm volatile("" ::: "memory");
#if defined(SOLIS_RX_APP) || defined(SOLIS_USB_IAP)
    PFIC_EnableIRQ(USB_IRQn);
#endif
    PFIC_EnableIRQ(I2C_IRQn);
}
[[noreturn]] inline void reset(uint8_t reason){
    uint32_t ignored;
    SYS_DisableAllIrq(&ignored);
    WWDG_ResetCfg(DISABLE);
    SYS_ResetKeepBuf(reason);
    SYS_ResetExecute();
    for(;;){}
}
#endif
}
