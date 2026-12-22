#pragma once
// Opt-in USB-only fixture. Use the normal host radio and BMS parser, but
// accept exactly one test pack and generate a PD300 heartbeat with no ports.
#if !defined(SOLIS_RX_DUAL_BENCH) || defined(SOLIS_RX_APP)
#error Standalone bench target only
#endif
namespace bench {
inline bool matches(const uint8_t *p,unsigned n){
    constexpr char name[]=SOLIS_BENCH_NAME;
    while(n && *p && *p<n){
        const unsigned size=*p+1;
        if((p[1]==8 || p[1]==9) && size>=sizeof name+1){
            if(memcmp(p+2,name,sizeof name-1))return false;
            for(unsigned i=sizeof name+1;i<size;i++)if(p[i])return false;
            return true;
        }
        p+=size;n-=size;
    }
    return false;
}
inline bool rename(){
    alignas(4) uint8_t uid[8]={};
    if(GET_UNIQUE_ID(uid)!=0)return false;
    uint8_t name[]={11,9,'B','e','n','c','h','-','0','0','0','0'};
    for(int i=0;i<4;i++)name[8+i]="0123456789ABCDEF"[(uid[6+i/2]>>(i%2?0:4))&15];
    return GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA,sizeof name,name)==SUCCESS &&
           GGS_SetParameter(GGS_DEVICE_NAME_ATT,10,name+2)==SUCCESS;
}
static uint8_t counter;
inline void drive(uint32_t now){
    static uint32_t sent;
    static bool shared;
    uint8_t request=monitor::benchRequest;
    if(!request)return;
    monitor::benchRequest=0;
    // The normal 2.4 s host lease and 2.6 s phone watchdog release both
    // links if USB polling stops. Page 3 = BMS only, 4 = BMS and phone.
    lease=now;enabled=true;
    bool share=request==4;
    if(shared==share && now-sent<1000)return;
    sent=now;shared=share;
    uint8_t report[40]={'S','P',1,++counter,uint8_t(share?3:0)};
    la::put(report+6,83);
    la::put(report+38,la::crc(report,38));
    phone::receive(report,sizeof report);
}
inline void snapshot(uint8_t *p){
    memcpy(p+49,"DB1",3);
    p[52]=phase;p[53]=enabled;p[54]=phone::sharing;p[55]=phone::advertising;
    la::put(p+56,phone::link);
    p[58]=phone::link!=INVALID_CONNHANDLE && (GATTServApp_ReadCharCfg(phone::link,phone::ccc)&GATT_CLIENT_CFG_NOTIFY);
    uint32_t state=255;
    if(phone::started)GAPRole_GetParameter(GAPROLE_STATE,&state);
    p[59]=state;p[60]=counter;p[61]=links;
    la::put(p+62,la::crc(p,62));
}
}
