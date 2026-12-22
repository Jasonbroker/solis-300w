#pragma once
// Bench-only USB1 (PB10/11). EP0 only, with the WCH vendor example VID/PID.
// Normal releases provide snapshots only. Signed USB-IAP builds also
// accept one exact update packet. There is no I2C or BLE pass-through.
#if defined(SOLIS_USB_IAP) && !defined(SOLIS_RX_APP) && !defined(SOLIS_RX_BOOT)
#error USB IAP requires a signed slot or loader
#endif
namespace monitor {
#ifdef SOLIS_RX_BOOT
constexpr uint8_t device[]={18,1,0,2,0,0,0,64,0x48,0x43,0x37,0x55,2,2,0,1,0,1};
#else
constexpr uint8_t device[]={18,1,0,2,0,0,0,64,0x48,0x43,0x37,0x55,1,2,0,1,0,1};
#endif
constexpr uint8_t config[]={9,2,18,0,1,1,0,0x80,50,9,4,0,0,0,0xff,0x53,0x42,0};
constexpr uint8_t lang[]={4,3,9,4};
constexpr uint8_t product[]={20,3,'S',0,'o',0,'l',0,'i',0,'s',0,' ',0,'B',0,'M',0,'S',0};
alignas(4) static uint8_t buf[64];
static uint8_t address,configured;
static uint8_t pages[2][2][64];
static volatile unsigned active;
static volatile bool observed;
#ifdef SOLIS_RX_DUAL_BENCH
static volatile uint8_t benchRequest;
#endif

#ifdef SOLIS_USB_IAP
static uint8_t stage,packet[48];
#endif
static void setup(){
#ifdef SOLIS_USB_IAP
    stage=0;
#endif
    uint8_t type=buf[0],cmd=buf[1];
    unsigned val=buf[2]+256u*buf[3],idx=buf[4]+256u*buf[5],len=buf[6]+256u*buf[7];
    address=0;
    unsigned n=0;
    if(type==0x80 && cmd==6){
        auto p=val==0x100?device:val==0x200?config:val==0x300?lang:val==0x301?product:nullptr;
        if(!p)goto bad;
        n=val==0x200?sizeof config:p[0];
        memcpy(buf,p,n);
    }else if(type==0 && cmd==5 && !idx && !len && val<128){
        address=0x80|val;
    }else if(type==0 && cmd==9 && !idx && !len && val<2){
        configured=val;
    }else if(type==0x80 && cmd==8){
        buf[0]=configured;n=1;
    }else if(type==0x81 && cmd==10 && !idx){
        buf[0]=0;n=1;
    }else if(type==1 && cmd==11 && !idx && !val && !len){
        // The only interface has no alternate settings.
    }else if(type>=0x80 && type<=0x82 && !cmd){
        buf[0]=buf[1]=0;n=2;
#ifdef SOLIS_RX_DUAL_BENCH
    }else if(type==0xc0 && cmd==0x56 && val==0x4c53 && (idx==3 || idx==4) && len==64 && configured){
        memcpy(buf,pages[active][1],64);n=64;benchRequest=idx;
#endif
#if defined(SOLIS_RX_APP) || defined(SOLIS_RX_BOOT)
#ifdef SOLIS_USB_IAP
    }else if(type==0x40 && cmd==0x57 && val==0x4c53 && idx==2 && len==48 && configured && !update::pendingPacket){
        stage=1;
#endif
    }else if(type==0xc0 && cmd==0x56 && val==0x4c53 && idx==2 && len==48 && configured){
        memcpy(buf,&update::output,48);n=48;
#endif
    }else if(type==0xc0 && cmd==0x56 && val==0x4c53 && idx<2 && len==64 && configured){
        memcpy(buf,pages[active][idx],64);n=64;observed=true;
    }else goto bad;
    R8_UEP0_T_LEN=n<len?n:len;
    R8_UEP0_CTRL=RB_UEP_R_TOG|RB_UEP_T_TOG|UEP_R_RES_ACK|UEP_T_RES_ACK;
    return;
bad:
    R8_UEP0_CTRL=UEP_R_RES_STALL|UEP_T_RES_STALL;
}
static void init(){
    R8_USB_CTRL=0;
    R8_UEP4_1_MOD=0;R8_UEP2_3_MOD=0;
    R16_UEP0_DMA=uint16_t(uintptr_t(buf));
    R8_UEP0_CTRL=UEP_R_RES_ACK|UEP_T_RES_NAK;
    R8_USB_DEV_AD=0;
    R8_USB_CTRL=RB_UC_DEV_PU_EN|RB_UC_INT_BUSY|RB_UC_DMA_EN;
    R16_PIN_ANALOG_IE|=RB_PIN_USB_IE|RB_PIN_USB_DP_PU;
    R8_USB_INT_FG=0xff;
    R8_UDEV_CTRL=RB_UD_PD_DIS|RB_UD_PORT_EN;
    R8_USB_INT_EN=RB_UIE_BUS_RST|RB_UIE_TRANSFER;
    PFIC_EnableIRQ(USB_IRQn);
}
}
extern "C" __INTERRUPT __HIGH_CODE void USB_IRQHandler(){
    using namespace monitor;
    uint8_t f=R8_USB_INT_FG;
    if(f&RB_UIF_BUS_RST){
#ifdef SOLIS_USB_IAP
        stage=0;
#endif
        configured=address=0;R8_USB_DEV_AD=0;
        R8_UEP0_CTRL=UEP_R_RES_ACK|UEP_T_RES_NAK;
        R8_USB_INT_FG=f;
    }else if(f&RB_UIF_TRANSFER){
        uint8_t st=R8_USB_INT_ST;
        if(st&RB_UIS_SETUP_ACT)setup();
        else {
#ifdef SOLIS_USB_IAP
            if(stage==1 && (st&MASK_UIS_TOKEN)==UIS_TOKEN_OUT){
                if(R8_USB_RX_LEN!=48 || !(st&RB_UIS_TOG_OK)){
                    stage=0;R8_UEP0_CTRL=UEP_R_RES_STALL|UEP_T_RES_STALL;
                    R8_USB_INT_FG=RB_UIF_TRANSFER;return;
                }
                memcpy(packet,buf,48);stage=2;
                R8_UEP0_T_LEN=0;R8_UEP0_CTRL=RB_UEP_T_TOG|UEP_R_RES_NAK|UEP_T_RES_ACK;
                R8_USB_INT_FG=RB_UIF_TRANSFER;return;
            }
            if(stage==2 && (st&MASK_UIS_TOKEN)==UIS_TOKEN_IN){
                stage=0;update::receive(packet);
            }
#endif
            if((st&MASK_UIS_TOKEN)==UIS_TOKEN_IN && address){
                R8_USB_DEV_AD=address&127;address=0;
            }
            R8_UEP0_T_LEN=0;R8_UEP0_CTRL=UEP_R_RES_ACK|UEP_T_RES_NAK;
        }
        R8_USB_INT_FG=RB_UIF_TRANSFER;
    }else R8_USB_INT_FG=f;
}
