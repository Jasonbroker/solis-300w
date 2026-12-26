#include "wall_clock.h"
#if BMS_LINK
#include "solis.h"
#include "ertc.h"
#include "FreeRTOS.h"
#include "task.h"
#ifdef SOLIS_SIM
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#endif

// The SDK initializes a default date when the backup domain loses power.
// DT19 is separate from the SDK markers, shutdown and the DT20 loader request.
#define SYNCED 0x53434c31u
static unsigned month_days(unsigned year,unsigned month){
    static const uint8_t lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return lengths[month-1]+(month==2 && year%4==0);
}
static uint32_t civil(const uint8_t *p){
    if(!calendar_valid(p))return 0;
    unsigned days=p[0]*365u+(p[0]+3u)/4u+p[2]-1;
    for(unsigned m=1;m<p[1];m++)days+=month_days(p[0],m);
    return ((days*24u+p[3])*60u+p[4])*60u+p[5];
}
void wall_split(uint32_t stamp,uint8_t p[6]){
    unsigned days=stamp/86400u,y=0,m=1;
    while(days>=365u+(y%4==0)){days-=365u+(y%4==0);y++;}
    while(days>=month_days(y,m)){days-=month_days(y,m);m++;}
    p[0]=y;p[1]=m;p[2]=days+1;p[3]=stamp/3600%24;p[4]=stamp/60%60;p[5]=stamp%60;
}
static uint32_t read_calendar(void){
    ertc_update_time();
    ertc_datetime_t d=g_ertc_datetime;
    return civil((uint8_t[]){d.year,d.month,d.day,d.hour,d.min,d.sec});
}
uint32_t wall_now(void){
    return ertc_bpr_data_read(ERTC_DT19)==SYNCED?read_calendar():0;
}
typedef struct { uint32_t stamp,tick; } offer;
static offer inbox;
// I2C owner validates the mobile packet. Only the GUI task touches the RTC.
void wall_offer(const uint8_t *packet,uint8_t sequence){
    if(!phone_time_valid(packet,PHONE_TIME_SIZE,sequence))return;
    offer v={civil(packet+4),xTaskGetTickCount()};
    taskENTER_CRITICAL();
    inbox=v;
    taskEXIT_CRITICAL();
}
static uint32_t adjusted(offer v){
    uint32_t elapsed=xTaskGetTickCount()-v.tick;
    if(!v.stamp || elapsed>pdMS_TO_TICKS(120000))return 0;
    return v.stamp+elapsed/pdMS_TO_TICKS(1000);
}
// Caller is the GUI task. Setting the calendar never backdates a session
// and writes no energy data to the RTC or the CPU's program flash.
static bool set_local(const uint8_t p[6]){
    uint32_t stamp=civil(p);
    if(!stamp)return false;
    ertc_datetime_setting_t set={p[0],p[1],p[2],ERTC_24HOUR_MODE,ERTC_AM,p[3],p[4],p[5]};
    bool ok=ertc_set_datetime(&set) && read_calendar()-stamp<=1;
    pwc_battery_powered_domain_access(TRUE);
    ertc_bpr_data_write(ERTC_DT19,ok?SYNCED:0);
    pwc_battery_powered_domain_access(FALSE);
    return ok;
}
bool wall_manual(const uint8_t p[6]){
    if(!p || !calendar_valid(p))return false;
    taskENTER_CRITICAL();
    inbox.stamp=0; // a queued phone update older than the user's explicit edit
    taskEXIT_CRITICAL();
    return set_local(p);
}
void wall_service(void){
    // Consume once on the GUI task even when display rendering is suspended.
    taskENTER_CRITICAL();
    offer v=inbox;
    inbox.stamp=0;
    taskEXIT_CRITICAL();
    if(!v.stamp || !bt_sharing())return;
    uint32_t stamp=adjusted(v);
    if(!stamp)return;
    uint32_t current=wall_now();
    unsigned diff=current>stamp?current-stamp:stamp-current;
    if(diff<=2)return;
    uint8_t p[6];wall_split(stamp,p);
    set_local(p);
}
#endif
