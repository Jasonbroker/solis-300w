#include "bms_link.h"
#if BMS_LINK
#include "sys_config.h"
#include "incidents.h"
#include "energy_log.h"
#include <string.h>
#include <stddef.h>
#ifdef SOLIS_SIM
#include "lvgl.h"
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define xTaskGetTickCount() lv_tick_get()
#else
#include "FreeRTOS.h"
#include "task.h"
#include "i2c.h"
#endif

// DC occupies 0..3, XT30 14..15 and theme 16. Keep the V7 record size.
_Static_assert(sizeof(bms_id)==10 && sizeof(bms_peer)==11,"bridge layout");
static uint8_t *slot(void){return g_sys_config.reserved_future+4;}
static bool known(uint8_t b){return b==1 || b==3 || b==BMS_ANT;}
bool bt_mode(void){
    return !g_sys_config.bq_connected && (slot()[0]==0xb0 || ((slot()[0]&0xf0)==0xb0 && known(slot()[0]&15)));
}
bms_id bt_saved(void){
    bms_id id;
    memcpy(&id,slot(),sizeof id);
    if((id.brand&0xe0)==0xa0 && known(id.brand&15)){
        id.brand&=15;return id;
    }
    return (bms_id){0};
}
#include "../ch582/lian_auth.h"
typedef struct {
    uint32_t tag;
    bms_id id;
    uint8_t token[LA_TOKEN];
    uint16_t crc;
} la_binding;
_Static_assert(sizeof(la_binding)==LA_RECORD && offsetof(la_binding,crc)==LA_RECORD-2,"LiAn record");
static la_binding binding;
static bms_info latest;
static uint32_t received,changed,epoch;
static bool browsing,choosing;
static bms_id choice;
static void la_reset(void);
static void invalidate(void){
    la_reset();
    ++epoch;memset(&latest,0,sizeof latest);
}
// Exact opt-in tag in the three unused V7 alignment bytes (offset 13).
// Keep the BMS selection, theme and port limits in their original locations.
_Static_assert(offsetof(sys_config_t,reserved_lang)==13,"V7 phone preference");
static const uint8_t phone_tag[3]={'S','P',1};
void bt_share(bool on){
    taskENTER_CRITICAL();
    if(on)memcpy(g_sys_config.reserved_lang,phone_tag,sizeof phone_tag);
    else memset(g_sys_config.reserved_lang,0,sizeof phone_tag);
    taskEXIT_CRITICAL();
}
bool bt_sharing(void){
    taskENTER_CRITICAL();
    bool active=!memcmp(g_sys_config.reserved_lang,phone_tag,sizeof phone_tag);
    taskEXIT_CRITICAL();
    return active;
}
void bt_set_mode(bool wireless){
    taskENTER_CRITICAL();
    bms_id id=bt_saved();
    slot()[0]=(wireless?0xb0:0xa0)|id.brand;
    g_sys_config.bq_connected=!wireless;
    choosing=false;browsing=wireless && !id.brand;
    invalidate();
    taskEXIT_CRITICAL();
}
void bt_browse(bool search){
    taskENTER_CRITICAL();
    browsing=search;choosing=false;invalidate();
    taskEXIT_CRITICAL();
}
void bt_select(bms_id id){
    if(!known(id.brand))return;
    taskENTER_CRITICAL();
    choice=id;choosing=true;browsing=false;invalidate();
    taskEXIT_CRITICAL();
}
void bt_forget(void){
    taskENTER_CRITICAL();
    crypto_wipe(&binding,sizeof binding);
    memset(slot(),0,sizeof(bms_id));slot()[0]=0xb0;
    choosing=false;browsing=true;invalidate();
    taskEXIT_CRITICAL();
    sys_config_save();
}
void bt_leave(void){
    if(browsing || choosing)bt_browse(false);
}
void bt_copy(bms_info *out){
    taskENTER_CRITICAL();
    *out=latest;
    uint32_t now=xTaskGetTickCount();
    if(!bt_mode() || now-received>1600 || (out->state==BMS_LIVE && now-changed>2200))
        memset(out,0,sizeof *out);
    taskEXIT_CRITICAL();
}
// GUI owns config writes. An advertisement or a BLE connection alone is insufficient.
void bt_remember(void){
    if(!choosing)return;
    bms_info s;
    bt_copy(&s);
    if(s.state!=BMS_LIVE || memcmp(&s.id,&choice,sizeof choice))return;
    taskENTER_CRITICAL();
    choosing=false;
    bms_id old=bt_saved();
    bool save=memcmp(&old,&choice,sizeof old)!=0;
    if(save){
        crypto_wipe(&binding,sizeof binding);
        bms_id rec=choice;rec.brand|=0xb0;
        memcpy(slot(),&rec,sizeof rec);
    }
    taskEXIT_CRITICAL();
    if(save)sys_config_save();
}
static void publish(const bms_info *s,uint32_t version){
    taskENTER_CRITICAL();
    if(epoch==version){
        received=xTaskGetTickCount();
        if(latest.state!=BMS_LIVE || latest.seq!=s->seq)changed=received;
        latest=*s;
    }
    taskEXIT_CRITICAL();
}
// Only the I2C2 owner accesses the receiver. A rolling lease also releases the
// BLE connection if the PD300 switches to wired mode or loses power.
static uint16_t be(const uint8_t *p){return ((uint16_t)p[0]<<8)|p[1];}
static uint32_t wide(const uint8_t *p){return ((uint32_t)be(p)<<16)|be(p+2);}
static uint16_t crc(const uint8_t *p,unsigned n){
    uint16_t c=0;
    while(n--){
        c^=*p++<<8;
        for(int i=0;i<8;i++)c=(c<<1)^((c&0x8000)?0x1021:0);
    }
    return c;
}
#include "lian_link.inc"
static bool parse(bms_info *s,const bms_id *id,const uint8_t *p,unsigned n){
    if(n!=(id->brand?49u:50u) || crc(p,n-2)!=be(p+n-2))return false;
    if(p[0]!='L' || p[2]!=1)return false;
    if(!id->brand){
        if(p[1]!='S'||p[3]>4)return false;
        s->count=p[3];s->state=s->count?BMS_LIST:BMS_EMPTY;
        memcpy(s->peer,p+4,sizeof s->peer);
        for(int i=0;i<s->count;i++)if(!known(s->peer[i].id.brand))return false;
        return true;
    }
    if(p[1]!='A' || !p[3] || p[3]>3 || memcmp(p+4,id,10))return false;
    s->id=*id;s->state=p[3];s->seq=p[14];
    if(s->state!=BMS_LIVE)return true;
    s->cells=p[15];s->soc=p[16];s->mv=be(p+17);s->ma=(int32_t)wide(p+19);
    s->left=wide(p+23);s->full=be(p+27);s->temperature=be(p+29);
    s->aux[0]=be(p+43);s->aux[1]=be(p+45);
    if(s->cells<2||s->cells>6||s->soc>100||!s->mv||s->ma< -500000||s->ma>500000)return false;
    int sum=0;
    for(unsigned i=0;i<s->cells;i++){
        unsigned mv=be(p+31+i*2);
        if(!mv||mv>5500)return false;
        s->cell[i]=mv;sum+=mv;
    }
    return sum-s->mv>=-300 && sum-s->mv<=300;
}
#ifdef SOLIS_SIM
bool bt_la_mock(unsigned page,const uint16_t *values,unsigned result){
    if(job.state!=LA_PENDING || job.command[14]!=page)return false;
    for(unsigned i=0;i<la_blocks[page].words;i++){
        job.data[2*i]=values[i]>>8;job.data[2*i+1]=values[i];
    }
    job.state=result;
    return true;
}
void bt_fake(const bms_info *s){publish(s,epoch);}
bool bt_replay(bms_id id,const uint8_t *p,unsigned n){
    bms_info s={0};
    if(!parse(&s,&id,p,n))return false;
    publish(&s,epoch);return true;
}
#else
static void monitor_receiver(void)
{
    bms_info s;
    bt_copy(&s);
    taskENTER_CRITICAL();
    bool active=bt_mode() && !browsing && !choosing && bt_saved().brand;
    uint32_t session=epoch;
    taskEXIT_CRITICAL();
    bool live=s.state==BMS_LIVE && s.cells<=6;
    unsigned count=0;
    if(live){
        int16_t cells[6]={0};
        for(unsigned i=0;i<s.cells;i++)cells[i]=s.cell[i];
        count=incident_series(cells,s.mv);
    }
    energy_wireless(session,active && g_sys_config.power_type_idx!=2,live && count==s.cells && count,
                    s.seq,s.cells,s.soc,s.ma,s.mv,xTaskGetTickCount());
    incident_wireless(session,active,live,s.seq,
            g_sys_config.power_type_idx==2?0:g_sys_config.cell_count,count,xTaskGetTickCount());
}
void bt_poll(void){
    monitor_receiver();
    static uint8_t tx[12],rx[50];
    static uint32_t previous,at;
    taskENTER_CRITICAL();
    bms_id id=browsing?(bms_id){0}:choosing?choice:bt_saved();
    bool active=bt_mode() && (browsing || id.brand);
    uint32_t version=epoch;
    taskEXIT_CRITICAL();
    if(!active)return;
    uint32_t now=xTaskGetTickCount();
    if(previous!=version || now-at>=900){
        memcpy(tx,&id,10);
        uint16_t c=crc(tx,10);tx[10]=c>>8;tx[11]=c;
        if(I2C2_WriteBytes(0x58,0xa3,tx,12))return;
        previous=version;at=now;
    }
    unsigned n=id.brand?49:50;
    memset(rx,0,sizeof rx);
    if(I2C2_ReadBytes(0x58,id.brand?0xa1:0xa2,rx,n) || DMA1_CHANNEL5->dtcnt_bit.cnt)return;
    bms_info s={0};
    if(parse(&s,&id,rx,n)){
        publish(&s,version);
        // DMA may span several ticks. Compare freshness after publication.
        la_service();
    }
}
#endif
#endif
