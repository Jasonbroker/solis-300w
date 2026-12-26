#include "channel_limits.h"
#include "../src/bms_link.h"
#include "sys_config.h"
#include "dc_ctrl.h"
#include "input_ctrl.h"
#include <string.h>
#ifndef SOLIS_SIM
#include "at32f435_437_board.h"
#include "FreeRTOS.h"
#include "task.h"
#include "phone_settings.h"
#endif

// One producer (GUI), one consumer per port. Never pass an LVGL pointer to I2C.
static port_limits saved[3]={PORT_DEFAULTS,PORT_DEFAULTS,PORT_DEFAULTS},pending[3];
static volatile enum limit_state result[3];
#ifndef SOLIS_SIM
// V7's first 68 bytes are unchanged. Extend the existing sector write, without
// allocating another sector or reusing bytes owned by DC/XT30/theme/BQ.
typedef struct { uint32_t tag; port_limits port[3]; uint16_t crc; } limit_record;
_Static_assert(sizeof(sys_config_t)==68 && sizeof(limit_record)==24,"V7 layout");
#define LIMIT_ADDRESS (SYS_CONFIG_FLASH_ADDR+sizeof(sys_config_t))
#define BINDING_ADDRESS (LIMIT_ADDRESS+sizeof(limit_record))
_Static_assert(sizeof(sys_config_t)+sizeof(limit_record)+LA_RECORD+PHONE_RECORD<=2048,"settings sector");
#define LIMIT_TAG 0x314d4c53u
static uint16_t checksum(const limit_record *record){
    const uint8_t *s=(const uint8_t *)record;
    uint16_t crc=0xffff;
    for(unsigned i=0;i<sizeof(*record)-2;i++){
        crc^=s[i]<<8;
        for(int k=0;k<8;k++)crc=(crc<<1)^((crc&0x8000)?0x1021:0);
    }
    return crc;
}
void limits_load(void){
    phone_load((const void *)(BINDING_ADDRESS+LA_RECORD));
    bt_la_load((const void *)BINDING_ADDRESS);
    limit_record rec;
    memcpy(&rec,(const void *)LIMIT_ADDRESS,sizeof rec);
    if(rec.tag==LIMIT_TAG && rec.crc==checksum(&rec)){
        for(unsigned i=0;i<3;i++)
            if(port_limits_valid(rec.port[i]))saved[i]=rec.port[i];
    }
    for(unsigned i=0;i<3;i++)power_limits(i,LIMIT_STAGE,&saved[i]);
}
void limits_store(void){
    limit_record rec={.tag=LIMIT_TAG};
    // The I2C owner publishes saved[] under a critical section.
    memcpy(rec.port,saved,sizeof saved);
    rec.crc=checksum(&rec);
    for(unsigned i=0;i<sizeof rec;i+=4){
        uint32_t word;
        memcpy(&word,(uint8_t *)&rec+i,4);
        flash_word_program(LIMIT_ADDRESS+i,word);
    }
    // Same erase cycle, separate validity check. A cleared binding is an
    // explicit empty record, not an unprovisioned (erased) sector.
    uint32_t record[LA_RECORD/4];
    bt_la_store(record);
    for(unsigned i=0;i<LA_RECORD/4;i++)
        flash_word_program(BINDING_ADDRESS+4*i,record[i]);
    memset(record,0,sizeof record);
    uint32_t phone[PHONE_RECORD/4];
    phone_store(phone);
    for(unsigned i=0;i<PHONE_RECORD/4;i++)
        flash_word_program(BINDING_ADDRESS+LA_RECORD+4*i,phone[i]);
}
#endif

port_limits limits_get(unsigned i){return saved[i];}
enum limit_state limits_state(unsigned i){
#ifndef SOLIS_SIM
    if(result[i]!=LIMIT_WAIT && power_limits(i,LIMIT_STATUS,NULL))return LIMIT_UNKNOWN;
#endif
    return result[i];
}
void limits_request(unsigned i,port_limits p){
    if(i>=3 || result[i]==LIMIT_WAIT || !port_limits_valid(p))return;
#ifndef SOLIS_SIM
    taskENTER_CRITICAL();
#endif
    pending[i]=p;
    result[i]=LIMIT_WAIT;
#ifndef SOLIS_SIM
    taskEXIT_CRITICAL();
#else
    limits_poll(i);
#endif
}
void limits_poll(unsigned i){
    if(result[i]!=LIMIT_WAIT)return;
    if(i==USB_3 && (g_dc_output_on || g_mppt_in_on || g_dc_in_on)){
        result[i]=LIMIT_DC_ON;
        return;
    }
#ifndef SOLIS_SIM
    int rc=power_limits(i,LIMIT_WRITE,&pending[i]);
    if(rc){result[i]=rc==2?LIMIT_UNKNOWN:LIMIT_FAILED;return;}
    taskENTER_CRITICAL();
#endif
    saved[i]=pending[i];
    sys_config_save();
    result[i]=LIMIT_OK;
#ifndef SOLIS_SIM
    taskEXIT_CRITICAL();
#endif
}

bool limits_dc_apply(bool was_on,unsigned mv,unsigned ma){
    if(mv<DC_VOLT_MIN_MV || mv>DC_VOLT_MAX_MV || mv%10 ||
       ma<DC_CURR_MIN_MA || ma>DC_CURR_MAX_MA || ma%50)return false;
    bool accepted=false;
#ifndef SOLIS_SIM
    taskENTER_CRITICAL();
#endif
    // Recheck the state at confirmation. If hardware shut down while editing,
    // an edit must never turn the output back on. Publish both values together.
    enum limit_state state=limits_state(USB_3);
    if(state!=LIMIT_UNKNOWN && state!=LIMIT_WAIT &&
       !g_dc_in_on && !g_mppt_in_on && !g_input_apply_req && !g_dc_apply_req &&
       g_dc_output_on==was_on && port_dc_ma(saved[USB_3],mv,ma)==ma){
        if(!was_on)dc_ctrl_set_output(1); // Driver arbitrates USB3 occupancy.
        if(g_dc_output_on){
            dc_ctrl_set_volt(mv);
            dc_ctrl_set_curr(ma);
            accepted=true;
        }
    }
#ifndef SOLIS_SIM
    taskEXIT_CRITICAL();
#endif
    return accepted;
}
