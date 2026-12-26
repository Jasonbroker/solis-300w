// The gauge task transports bytes, the GUI verifies signatures, and only
// the existing per-port owner can touch the converter.
#include "phone_settings.h"
#include "channel_limits.h"
#include "../src/port_sample.h"
#include "../src/bms_link.h"
#include "at32f435_437_board.h"
#include "SW6306.h"
#include "FreeRTOS.h"
#include "task.h"
#include "sys_config.h"
#include "dc_ctrl.h"
#include "input_ctrl.h"
#include "optional/monocypher-ed25519.h"

enum { OK, LOCKED, STALE, BUSY, DC, INVALID, VERIFY, EXPIRED, SAVE_FAILED, LOCAL };
enum { EMPTY, NEW, PAIRING, PORT, WORKING, DONE, REPLIED };
static volatile unsigned phase;
static uint8_t req[76],reply[20],last[18],approved[32];
static uint32_t started,serial,issued;
static volatile uint32_t seen;
static bool epoch_ready,authorized;
static struct {uint32_t tag,epoch; uint8_t key[32]; uint32_t crc;} binding;
_Static_assert(sizeof binding==PHONE_RECORD && sizeof(port_limits)==6,"control record");
static const void *stored;

void phone_load(const void *record){
    stored=record;
    memcpy(&binding,record,sizeof binding);
    if(binding.crc!=control_crc(record,40))memset(&binding,0,sizeof binding);
    epoch_ready=authorized=false;
}
void phone_store(void *record){memcpy(record,&binding,sizeof binding);}
bool phone_bound(void){return binding.tag==0x31435053;}
static bool persist(void){
    authorized=epoch_ready=false;
    binding.crc=control_crc((uint8_t*)&binding,40);
    sys_config_save();
    sys_config_flush_now();
    return stored && !memcmp(stored,&binding,sizeof binding);
}
static bool fresh(void){
    uint32_t now=xTaskGetTickCount();
    return bt_sharing() && now-seen<1800 && now-started<(req[0]==CONTROL_PAIR?30000u:6000u);
}
bool phone_pending(unsigned *code){
    if(phase!=PAIRING || !fresh())return false;
    uint8_t hash[64];
    memcpy(approved,req+10,32);
    crypto_sha512(hash,approved,32);
    *code=(((uint32_t)hash[0]<<24)|(hash[1]<<16)|(hash[2]<<8)|hash[3])%100000000;
    return true;
}
void phone_revoke(void){
    binding.tag=0;
    memset(binding.key,0,32);
    persist();
}
// Only consume a new mailbox when the previous operation is complete.
// A lost I2C reply is retransmitted without running the write again.
bool phone_offer(const uint8_t *p,uint8_t *out){
    if(!control_valid(p,76) || p[2]>2 || p[0]<1 || p[0]>3)return false;
    bool send=false;
    uint32_t now=xTaskGetTickCount();
    taskENTER_CRITICAL();
    if(phase!=EMPTY && !memcmp(req,p,76) && (phase!=REPLIED || now-seen<1600)){
        seen=now;
        if(phase==REPLIED){memcpy(out,reply,20);send=true;}
    }else if(phase==EMPTY || phase==REPLIED){
        memcpy(req,p,76);
        started=seen=now;
        phase=NEW;
    }
    taskEXIT_CRITICAL();
    return send;
}
static void finish(unsigned status){
    reply[0]='S';reply[1]='C';reply[2]=req[1];
    reply[3]=(req[2]<<6)|(phone_bound()?32:0)|status;
    authorized=false;
    if(!status && phone_bound() && req[0]!=CONTROL_PAIR){
        memcpy(reply+11,&binding.epoch,4);
        serial++;
        memcpy(reply+15,&serial,3);
        memcpy(last,reply,18);
        issued=xTaskGetTickCount();
        authorized=true;
    }
    uint16_t crc=control_crc(reply,18);
    reply[18]=crc>>8;reply[19]=crc;
    taskENTER_CRITICAL();
    phase=REPLIED;
    taskEXIT_CRITICAL();
}
void phone_accept(void){
    if(phase!=PAIRING || !fresh() || phone_bound() || memcmp(approved,req+10,32))return;
    memcpy(binding.key,approved,32);
    binding.tag=0x31435053;
    if(!persist()){binding.tag=0;finish(SAVE_FAILED);return;}
    finish(OK);
}
void phone_settings_gui(void){
    if(!bt_sharing())authorized=false;
    if(phase==DONE){finish(reply[3]);return;}
    if(phase==PAIRING && !fresh()){finish(EXPIRED);return;}
    if(phase!=NEW)return;
    memset(reply,0,sizeof reply);
    if(!fresh()){finish(EXPIRED);return;}
    if(req[0]==CONTROL_PAIR){
        if(phone_bound()){finish(LOCKED);return;}
        phase=PAIRING;return;
    }
    if(req[0]==CONTROL_SET){
        if(!authorized || !phone_bound() || req[2]!=(last[3]>>6) ||
           xTaskGetTickCount()-issued>120000){finish(STALE);return;}
        authorized=false;
        uint8_t msg[28];
        memcpy(msg,req,10);memcpy(msg+10,last,18);
        if(crypto_ed25519_check(req+10,binding.key,msg,sizeof msg)){finish(LOCKED);return;}
        if(phone_editing(req[2])){finish(LOCAL);return;}
    }
    // Reserve one persistent epoch per boot with a bound control session.
    if(phone_bound() && (!epoch_ready || serial>=0xffffff)){
        if(binding.epoch==UINT32_MAX){finish(SAVE_FAILED);return;}
        binding.epoch++;
        if(!persist()){finish(SAVE_FAILED);return;}
        epoch_ready=true;serial=0;
    }
    taskENTER_CRITICAL();
    phase=PORT;
    taskEXIT_CRITICAL();
}

#define CONFIG(s) (g_sys_config.proto_ufcs##s | (g_sys_config.proto_scp_l##s<<1) | \
    (g_sys_config.proto_scp_h##s<<2) | (g_sys_config.proto_pd##s?(16|(g_sys_config.proto_pps##s<<3)):0))
#define SAVE(s) do { g_sys_config.proto_ufcs##s=f&1;g_sys_config.proto_scp_l##s=(f>>1)&1; \
    g_sys_config.proto_scp_h##s=(f>>2)&1;g_sys_config.proto_pps##s=(f>>3)&1; \
    g_sys_config.proto_pd##s=(f>>4)&1; } while(0)
static bool protocols(unsigned i,unsigned diff,unsigned flags){
    static const uint8_t bits[][4]={{1,9,0x2b,2},{1,16,0x2c,7},{2,6,0x2a,0},
        {2,17,0x2c,5},{4,5,0x2a,1},{16,10,0x33,7},{8,12,0x34,5}};
    SW6306_DeviceTypeDef *d=i?&SW6306_Dev2:&SW6306_Dev1;
    for(unsigned k=0;k<sizeof bits/4;k++)
        if((diff&bits[k][0]) && power_execute(i,PORT_SWITCH,bits[k][1],!!(flags&bits[k][0])))return false;
    bool ok=!sw6306_i2c_unlock(d) && !sw6306_enter_high_reg(d);
    for(unsigned k=0;ok && k<sizeof bits/4;k++){
        const uint8_t *b=bits[k];
        if(!(diff&b[0]))continue;
        uint8_t v=flags&b[0]?255:0;
        ok=!d->i2c_read(d->dev_addr,b[2],&v,1) && !(v&(1<<b[3]))==!!(flags&b[0]);
    }
    return !sw6306_exit_high_reg(d) && ok;
}
static unsigned apply(unsigned i){
    if(!fresh())return EXPIRED;
    bool write=req[0]==CONTROL_SET;
    if(limits_state(i)==LIMIT_WAIT || (g_sw6306_config_dirty&(1<<i)) ||
       (i==0?g_proto_update_req:i==1?g_proto_update_req2:0) ||
       (i==0?g_small_current_req:i==1?g_small_current_req2:g_small_current_req3)!=0xff)return BUSY;
    if(write && i==2 && (g_dc_output_on||g_dc_in_on||g_mppt_in_on||g_input_apply_req||g_dc_apply_req))return DC;
    power_value v;
    if(!(power_read(i,PORT_PROTOCOL,&v).ok&PORT_PROTOCOL))return VERIFY;
    port_limits old=limits_get(i),p;
    memcpy(reply+4,&old,6);
    unsigned before=(i==0?CONFIG():i==1?CONFIG(_ch2):0)|(v.port.small_current?32:0);
    reply[10]=before;
    if(!write)return limits_state(i)==LIMIT_UNKNOWN?VERIFY:OK;
    if(!phone_bound() || !fresh() || memcmp(last+4,reply+4,7))return STALE;
    memcpy(&p,req+3,6);
    unsigned f=req[9],diff=f^before;
    if(!port_limits_valid(p) || f>63 || (i==2 && (f&31)) || (f&24)==8)return INVALID;
    if(memcmp(&p,&old,6)){
        if(diff)return INVALID;
        limits_request(i,p);
        limits_poll(i);
        if(limits_state(i)!=LIMIT_OK)return VERIFY;
        p=limits_get(i);
        memcpy(reply+4,&p,6);
    }else if(diff==32){
        if(power_execute(i,PORT_SMALL,0,f>>5) || !(power_read(i,PORT_PROTOCOL,&v).ok&PORT_PROTOCOL)
           || !!v.port.small_current!=(f>>5))return VERIFY;
    }else if(diff){
        if(diff&32)return INVALID;
        if(!protocols(i,diff,f)){
            protocols(i,diff,before);
            return VERIFY;
        }
        taskENTER_CRITICAL();
        if(i==0)SAVE();else SAVE(_ch2);
        sys_config_save();
        taskEXIT_CRITICAL();
    }
    reply[10]=f;
    return memcmp(req+3,reply+4,7)?VERIFY:OK;
}
void phone_port_poll(unsigned i){
    if(phase!=PORT || req[2]!=i)return;
    phase=WORKING;
    sw6306_i2c_read_t previous=NULL;
    if(i==1){
        previous=SW6306_Dev2.i2c_read;
        SW6306_Dev2.i2c_read=sw2_control_read;
    }
    port_control_read(i,true);
    reply[3]=apply(i);
    port_control_read(i,false);
    if(i==1)SW6306_Dev2.i2c_read=previous;
    taskENTER_CRITICAL();
    phase=DONE;
    taskEXIT_CRITICAL();
}
