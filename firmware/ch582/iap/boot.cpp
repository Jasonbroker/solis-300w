#include "CH58x_common.h"
#include "engine.h"
#define SOLIS_RX_BOOT
#include "../host_usb.h"

namespace update {
static Engine engine;
const uint8_t *readAt(uint32_t address){return reinterpret_cast<const uint8_t*>(address);}
bool erase(uint32_t address,unsigned n){
    if(address<base[0] || address>=0x70000 || n>0x70000-address || ((address|n)&4095))return false;
    // CH58x code flash reads through a scrambler. A blank block repeats a
    // device-dependent word, not necessarily FF. The record is erased first.
    unsigned slot=engine.s.target;
    if(slot>1 || slot==engine.s.active ||
       !((address==record[slot] && n==4096) || (address==base[slot] && n==bank)))return false;
    auto reference=reinterpret_cast<const volatile uint32_t*>(record[slot]);
    for(;n;n-=4096,address+=4096){
        if(FLASH_ROM_ERASE(address,4096))return false;
        auto words=reinterpret_cast<const volatile uint32_t*>(address);
        uint32_t blank=*reference;
        for(unsigned i=0;i<1024;i++)if(words[i]!=blank)return false;
    }
    return true;
}
bool program(uint32_t address,const void *data,unsigned n){
    if(address<base[0] || address>=0x70000 || n>0x70000-address || ((address|n)&3))return false;
    return !FLASH_ROM_WRITE(address,const_cast<void*>(data),n) && !memcmp(readAt(address),data,n);
}
static uint8_t reg,rx[48],tx[48];
static unsigned count,pos;
static bool sending;
// CTRL1.ACK can be cleared by hardware when PE changes. Follow I2C_Init's
// ordering and re-arm address acknowledgement after every flash operation.
extern "C" __attribute__((noinline)) void resumeSlave(){
    R16_I2C_CTRL1|=RB_I2C_PE;
    R16_I2C_CTRL1|=RB_I2C_ACK;
}
static void listen(){
    GPIOB_ModeCfg(GPIO_Pin_12|GPIO_Pin_13,GPIO_ModeIN_Floating);
    I2C_Init(I2C_Mode_I2C,100000,I2C_DutyCycle_2,I2C_Ack_Enable,I2C_AckAddr_7bit,0x58);
    R16_I2C_CTRL2|=RB_I2C_ITERREN|RB_I2C_ITEVTEN|RB_I2C_ITBUFEN;
    publishStatus(engine.s);
}
[[noreturn]] static void launch(bool trial){
    Status s=engine.s;
    if(!trial){s.mode=App;s.running=s.version;s.session=0;s.next=0;s.error=0;s.flags=0;}
    unsigned entry=base[trial?s.target:s.active];
    uint32_t ignored;
    SYS_DisableAllIrq(&ignored);
    R16_I2C_CTRL2=0;R16_I2C_CTRL1=0;
    R16_PIN_ANALOG_IE &= ~(RB_PIN_USB_IE|RB_PIN_USB_DP_PU);
    R8_USB_INT_EN=0;R8_USB_CTRL=RB_UC_RESET_SIE|RB_UC_CLR_ALL;
    DelayMs(100);
    R8_USB_CTRL=0;
    s.crc=crc(&s,44);
    *handoff()=s;
    if(trial){WWDG_SetCounter(0);WWDG_ResetCfg(ENABLE);}
    asm volatile("jr %0"::"r"(entry):"memory");
    __builtin_unreachable();
}
}
extern "C" __INTERRUPT __HIGH_CODE void I2C_IRQHandler(){
    using namespace update;
    uint16_t f=R16_I2C_STAR1;
    if(f&(RB_I2C_AF|RB_I2C_BERR|RB_I2C_ARLO|RB_I2C_OVR|RB_I2C_TIMEOUT)){
        R16_I2C_STAR1=uint16_t(~(f&0xff00));sending=false;count=0;return;
    }
    if(f&RB_I2C_RxNE){
        uint8_t v=R16_I2C_DATAR;
        if(!count)reg=v;
        else if(count<=48)rx[count-1]=v;
        if(count<255)++count;
    }
    if(f&RB_I2C_STOPF){
        R16_I2C_CTRL1|=RB_I2C_PE;sending=false;
        if(reg==0xa4 && count==49)receive(rx);
    }
    if(f&RB_I2C_ADDR){
        sending=R16_I2C_STAR2&RB_I2C_TRA;
        if(!sending){count=0;reg=0;}
        else{
            pos=0;
            if(reg==0xa5 && count==1)memcpy(tx,&output,48);
            else memset(tx,0xff,48);
        }
    }
    if(sending && (R16_I2C_STAR1&RB_I2C_TxE))R16_I2C_DATAR=pos<48?tx[pos++]:0xff;
}

int main(){
    using namespace update;
    uint8_t reason=SYS_GetLastResetSta()==0?R8_GLOB_RESET_KEEP:0;
    SYS_ResetKeepBuf(0);
    WWDG_ResetCfg(DISABLE);
    SetSysClock(CLK_SOURCE_PLL_60MHz);
    output.tag[0]='S';output.tag[1]='R';output.protocol=1;output.mode=Loader;
    output.active=255;output.abi=1;output.flags=2;
    memcpy(output.uid,uid,8);output.crc=crc(&output,44);
    monitor::init();
    engine.boot(int(reason)-confirmFlag);
    listen();
    unsigned wait=reason==enterFlag?20000:1500;
    for(;;){
        Packet p;
        if(take(p)){
            // Disable address recognition for flash operations. Never stall the shared bus.
            bool slow=valid(p) && ((p.op==Header && p.index==4) || p.op==Try ||
                (p.op==Data && ((p.index&7)==7 || p.index+1==(engine.image.length+31)/32)));
            if(slow){
                PFIC_DisableIRQ(I2C_IRQn);
                R16_I2C_CTRL1 &= ~RB_I2C_PE;
            }
            Action action=engine.process(p);
            if(action==Restart)reset(0);
            if(action==Jump)launch(true);
            if(slow)resumeSlave();
            publishStatus(engine.s);
            if(engine.s.session && !engine.s.error)wait=20000;
        }
        DelayMs(1);
        if(wait && !--wait){
            if(engine.s.active<2)launch(false);
            engine.boot();publishStatus(engine.s);
        }
    }
}
