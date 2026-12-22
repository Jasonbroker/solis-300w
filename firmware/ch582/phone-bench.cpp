// USB-only fixture. No I2C, no BMS discovery or connection requests.
// Exercise the same phone service and stack callbacks as the standalone build.
#include "platform.h"
#include "phone.h"
#include "host_usb.h"

namespace {
uint8_t frame[la::report],seq;
uint32_t lastRead,lastSample;
bool active;
void sample(bool on){
    uint8_t report[40]={'S','P',1,++seq,uint8_t(on?3:0),15};
    la::put(report+6,83);
    for(int i=0;i<4;i++)report[8+7*i]=0x20;
    report[8]=0x16; // Simulated USB1 PD input
    la::put(report+9,12000);
    la::put(report+11,1000+10*(seq%10));
    la::put(report+13,1200+12*(seq%10));
    la::put(report+38,la::crc(report,38));
    uint8_t id[10]={3},data[la::size]={};
    data[10]=4;data[11]=80;
    la::put(data+12,15800+seq%10);
    la::put(data+22,1000);la::put(data+24,2981);
    for(int i=0;i<4;i++)la::put(data+26+i*2,3950+(i?0:seq%10));
    la::packet(frame,id,3,seq,data);
    phone::receive(report,sizeof report);
}
void status(uint32_t now){
    unsigned next=monitor::active^1;
    auto &p=monitor::pages[next][0];
    memcpy(p,"SIM1",4);
    p[4]=phone::started;p[5]=phone::sharing;p[6]=phone::advertising;p[7]=seq;
    la::put(p+8,phone::link);p[10]=phone::part;
    p[11]=phone::link!=INVALID_CONNHANDLE && (GATTServApp_ReadCharCfg(phone::link,phone::ccc)&GATT_CLIENT_CFG_NOTIFY);
    uint32_t state=255,enabled=255;
    if(phone::started){
        GAPRole_GetParameter(GAPROLE_STATE,&state);
        GAPRole_GetParameter(GAPROLE_ADVERT_ENABLED,&enabled);
    }
    p[12]=state;p[13]=enabled;
    la::put(p+14,now/1000);
    la::put(p+62,la::crc(p,62));
    monitor::active=next;
}
void central(gapRoleEvent_t*){}
gapCentralRoleCB_t role={nullptr,central,nullptr};
uint16_t events(uint8_t id,uint16_t ev){
    if(ev&SYS_EVENT_MSG){
        auto msg=tmos_msg_receive(id);
        if(msg)tmos_msg_deallocate(msg);
        return ev^SYS_EVENT_MSG;
    }
    if(ev&START){
        GAPRole_CentralStartDevice(id,&bond,&role);
        tmos_set_event(id,TICK);
    }
    if(ev&TICK){
        uint32_t now=millisNow();
        if(monitor::observed){
            monitor::observed=false;lastRead=now;
            if(!active){active=true;lastSample=now-1000;}
        }
        // A USB reader supplies the simulated sharing lease. Unattended = off.
        if(active && now-lastRead>=5000){active=false;sample(false);}
        if(active && now-lastSample>=1000){lastSample=now;sample(true);}
        phone::tick(now,frame);
        status(now);
        tmos_start_task(id,TICK,MS1_TO_SYSTEM_TIME(30));
    }
    return 0;
}
}
int main(){
    constructors();
    SetSysClock(CLK_SOURCE_PLL_60MHz);
    CH58X_BLEInit();HAL_Init();
    GAPRole_PeripheralInit();GAPRole_CentralInit();
    if(!phone::init())return 1;
    alignas(4) uint8_t uid[8]={};
    if(GET_UNIQUE_ID(uid)!=0)return 1;
    uint8_t name[]={11,9,'B','e','n','c','h','-','0','0','0','0'};
    for(int i=0;i<4;i++)name[8+i]="0123456789ABCDEF"[(uid[6+i/2]>>(i%2?0:4))&15];
    if(GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA,sizeof name,name)!=SUCCESS ||
       GGS_SetParameter(GGS_DEVICE_NAME_ATT,10,name+2)!=SUCCESS)return 1;
    GATT_InitClient();monitor::init();
    run(events);
}
