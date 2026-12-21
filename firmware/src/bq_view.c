// BQ40Z80 SLUUBT5C, section 18. Query only, no data-flash writes.
#include "bq_view.h"
#include <string.h>
#include "BQ40Z80.h"
#include "sys_config.h"
#ifndef SOLIS_SIM
#include "FreeRTOS.h"
#include "task.h"
#include "i2c.h"
#else
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
extern uint8_t I2C2_WriteBytes(uint8_t,uint8_t,uint8_t*,uint8_t);
extern uint8_t I2C2_ReadBytes(uint8_t,uint8_t,uint8_t*,uint8_t);
#endif

static volatile enum bq_view_page requested;
static bq_view_data data;
static uint32_t epoch, generation, stamp[FIELD_COUNT], tried[FIELD_COUNT], attempted;
static enum bq_view_page active;

#ifdef SOLIS_BQ_PACED
bool solis_bq_detail_open(void)
{
    return requested!=BQ_CLOSED;
}
#endif

// Reset on exit so data from one pack cannot leak to the next session.
void bq_view_select(enum bq_view_page page)
{
    taskENTER_CRITICAL();
    if (page==BQ_CLOSED || requested==BQ_CLOSED) {
        epoch++;
        data.valid=0;
    }
    requested=page;
    taskEXIT_CRITICAL();
}
void bq_view_copy(bq_view_data *dst)
{
    taskENTER_CRITICAL();
    *dst=data;
    taskEXIT_CRITICAL();
}
static uint32_t tick;
void bq_view_operation(uint32_t status)
{
    if (requested==BQ_CLOSED) return;
    taskENTER_CRITICAL();
    data.op=status;
    data.valid |= BQ_BIT(OP);
    stamp[OP]=tick;
    taskEXIT_CRITICAL();
}

static uint16_t read_le16(const uint8_t *p){return p[0]|((uint16_t)p[1]<<8);}
static uint32_t read_le32(const uint8_t *p){return read_le16(p)|((uint32_t)read_le16(p+2)<<16);}

// Only request the prefix we consume. Each response must cover all of it.
// Static buffers: RX DMA may still be draining its final byte at STOP.
static uint8_t rx[34],tx[2];
static bool read_bytes(uint8_t cmd, unsigned count)
{
    memset(rx,0,sizeof rx);
    if(I2C2_ReadBytes(BQ40Z80_ADDR_8BIT,cmd,rx,count))return false;
#ifndef SOLIS_SIM
    // V7 I2C2 RX mapping, observe only. Never consume a partial frame.
    if(DMA1_CHANNEL5->dtcnt_bit.cnt)return false;
#endif
    return true;
}
static bool word(uint8_t cmd)
{
    if(!read_bytes(cmd,3))return false;
    uint8_t bytes[]={BQ40Z80_ADDR_8BIT,cmd,BQ40Z80_ADDR_8BIT|1,rx[0],rx[1]},crc=0;
    for(unsigned i=0;i<sizeof bytes;i++){
        crc ^= bytes[i];
        for(int k=0;k<8;k++)crc=(uint8_t)((crc<<1)^((crc&128)?7:0));
    }
    return crc==rx[2];
}

static const struct { uint8_t cmd, size; } query[FIELD_COUNT]={
    [SAFETY]={0x51,4},[PF]={0x53,4},[TEMP]={0x72,14},[CHARGING]={0x55,3},
    [ALERT]={0x50,4},[PF_ALERT]={0x52,4},[BALANCE]={0x76,12},
    [DESIGN]={0x18,2},[ERROR_PCT]={0x0c,2},[MFG]={0x57,2},
    [EXTREMA]={0x60,30},[PEAKS]={0x61,24},[COUNTS]={0x63,22},[HEAT_COUNTS]={0x64,10}
};
static const uint8_t *fetch(enum bq_field field)
{
    uint8_t cmd=query[field].cmd, size=query[field].size;
    if(field==DESIGN||field==ERROR_PCT)return word(cmd)?rx:NULL;
    tx[0]=cmd;tx[1]=0;
    if(I2C2_WriteBytes(BQ40Z80_ADDR_8BIT,BQ_CMD_MANUACCESS,tx,2))return NULL;
    if(!read_bytes(BQ_CMD_MANUBLOCK,size+3))return NULL;
    if(rx[0]<size+2 || rx[0]>34 || rx[1]!=cmd || rx[2]!=0)return NULL;
    return rx+3;
}
static bool decode(enum bq_field f,const uint8_t *v)
{
    unsigned scale=g_sys_config.bq_scale;
    if(!scale||scale>100)scale=1;
    switch(f){
    case SAFETY:data.safety=read_le32(v);break;
    case PF:data.pf=read_le32(v);break;
    case ALERT:data.alert=read_le32(v);break;
    case PF_ALERT:data.pf_alert=read_le32(v);break;
    case CHARGING:data.charging=read_le16(v)|((uint32_t)v[2]<<16);break;
    case MFG:data.mfg=read_le16(v);break;
    case TEMP:
        data.temperature[0]=read_le16(v+10);
        data.temperature[1]=read_le16(v+12);
        data.temperature[2]=read_le16(v);
        break;
    case DESIGN:
        if(read_le16(v)<100||read_le16(v)==0xffff)return false;
        data.design_mah=read_le16(v)*scale; break;
    case ERROR_PCT:
        if(read_le16(v)>100)return false;
        data.error_pct=read_le16(v); break;
    case BALANCE:
        for(int i=0;i<6;i++)data.balance_s[i]=read_le16(v+i*2);
        break;
    case EXTREMA:
        for(int i=0;i<6;i++){
            data.hi[i]=read_le16(v+i*2);
            data.lo[i]=read_le16(v+14+i*2);
        }
        data.spread=read_le16(v+28);break;
    case PEAKS:
        data.peak_ma[0]=(int16_t)read_le16(v)>=0?read_le16(v)*scale:UINT32_MAX;
        data.peak_ma[1]=(int16_t)read_le16(v+2)<=0?-(int16_t)read_le16(v+2)*scale:UINT32_MAX;
        data.hot[0]=v[8];data.hot[1]=v[13];data.hot[2]=v[11];data.cold=v[9];
        memcpy(data.hours2,v+18,6);
        break;
    case COUNTS:{
        static const uint8_t off[]={0,4,16,8,20,12};
        for(int i=0;i<6;i++)data.events[i]=read_le16(v+off[i]);
        break;
    }
    case HEAT_COUNTS:data.events[6]=read_le16(v+4);data.events[7]=read_le16(v+8);break;
    default:return false;
    }
    return true;
}

static bool needed(enum bq_field f)
{
    if(f==SAFETY||f==PF||f==CHARGING)return true;
    if(f==TEMP)return active==BQ_NOW || active==BQ_ARCHIVE;
    if(f==ALERT||f==PF_ALERT)return active==BQ_PROTECTION||active==BQ_NOW;
    if(f==BALANCE)return active==BQ_CELLS;
    if(f==DESIGN||f==ERROR_PCT)return active==BQ_ARCHIVE;
    if(f==MFG)return active!=BQ_NOW;
    if(!(data.valid&BQ_BIT(MFG))||!(data.mfg&BQ_BIT(5)))return false;
    if(f==EXTREMA)return active==BQ_CELLS;
    if(f==PEAKS)return active==BQ_CELLS||active==BQ_ARCHIVE;
    return active==BQ_PROTECTION;
}
void bq_view_poll(bool online,bool slot)
{
    tick++;
    if(!online || requested==BQ_CLOSED){
        data.valid=0;attempted=0;active=BQ_CLOSED;return;
    }
    if(generation!=epoch){generation=epoch;attempted=0;}
    active=requested;
    for(unsigned i=0;i<=BALANCE;i++)
        if(tick-stamp[i]>70)data.valid&=~BQ_BIT(i);
    if(!slot)return;
    // At most one query per spare slot. Stagger the first pass, then refresh
    // live status roughly once per second. Read lifetime blocks once per visit.
    for(enum bq_field f=SAFETY;f<FIELD_COUNT;f++){
        if(!needed(f))continue;
        if(attempted&BQ_BIT(f)){
            if(f>BALANCE && (data.valid&BQ_BIT(f)))continue;
            if(tick-tried[f]<(f>BALANCE?100:20))continue;
        }
        tried[f]=tick;attempted|=BQ_BIT(f);
        const uint8_t *v=fetch(f);
        if(v){
            taskENTER_CRITICAL();
            if(epoch==generation && requested!=BQ_CLOSED && decode(f,v)){
                stamp[f]=tick;data.valid|=BQ_BIT(f);
            }
            taskEXIT_CRITICAL();
        }
        break;
    }
}
