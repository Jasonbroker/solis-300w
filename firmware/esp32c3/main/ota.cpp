#include "host/ble_hs.h"
// Solis C3 only. All callbacks run on the NimBLE host queue. Never accept an
// address, partition name or unauthenticated length from the phone.
#include <cstring>
#include <cstdio>
#include "ota.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "mbedtls/sha256.h"
#include "optional/monocypher-ed25519.h"
#include "ota_public.h"

#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error Enable rollback before installing this layout
#endif

namespace ota {
namespace {
const ble_uuid128_t uuid=BLE_UUID128_INIT(0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,
    0x91,0x45,0xf7,0xcd,0x43,0x30,0x15,0x50);
enum State:uint8_t {Idle,Receiving,Reboot,Error,Trial};
State state;
uint8_t reason,header[112];
uint32_t offset,activity,opened;
bool online;
esp_ota_handle_t writer;
const esp_partition_t *slot;
uint32_t now(){return uint32_t(esp_timer_get_time()/1000);}
uint32_t u32(const uint8_t *p){
    uint32_t x;memcpy(&x,p,4);return x;
}
void put(uint8_t *p,uint32_t x){memcpy(p,&x,4);}
bool armed(){return online && now()-opened<180000;}
void reset(uint8_t error=0){
    if(writer)esp_ota_abort(writer);
    writer=0;slot=nullptr;offset=0;reason=error;
    state=error?Error:Idle;
}
void begin(){
    if(memcmp(header,"SC3OTA01",8) || crypto_ed25519_check(header+48,ota_public,header,48)){
        reset(1);return;
    }
    if(u32(header+8)<=SOLIS_C3_VERSION){reset(2);return;}
    slot=esp_ota_get_next_update_partition(nullptr);
    if(!slot || slot==esp_ota_get_running_partition() || !u32(header+12) ||
       u32(header+12)>slot->size || u32(header+12)>0xa0000){reset(3);return;}
    if(esp_ota_begin(slot,OTA_WITH_SEQUENTIAL_WRITES,&writer)!=ESP_OK)reset(4);
}
bool checkImage(){
    // Hash the actual inactive partition, including the ESP image digest.
    const void *data=nullptr;
    esp_partition_mmap_handle_t mapping;
    if(esp_partition_mmap(slot,0,u32(header+12),ESP_PARTITION_MMAP_DATA,&data,&mapping)!=ESP_OK)return false;
    uint8_t digest[32];
    int rc=mbedtls_sha256(static_cast<const uint8_t*>(data),u32(header+12),digest,0);
    esp_partition_munmap(mapping);
    if(rc || memcmp(header+16,digest,32))return false;
    esp_app_desc_t desc{};
    char ver[32]={};
    snprintf(ver,sizeof ver,"%lu",static_cast<unsigned long>(u32(header+8)));
    return esp_ota_get_partition_description(slot,&desc)==ESP_OK &&
           !strncmp(desc.project_name,"solis_c3",sizeof desc.project_name) &&
           !strncmp(desc.version,ver,sizeof desc.version);
}
void finish(){
    if(!writer || offset!=sizeof header+u32(header+12)){reset(5);return;}
    const esp_err_t rc=esp_ota_end(writer);
    writer=0;
    if(rc!=ESP_OK || !checkImage()){reset(6);return;}
    if(esp_ota_set_boot_partition(slot)!=ESP_OK){reset(7);return;}
    state=Reboot;activity=now();
}
void packet(const uint8_t *p,unsigned n){
    if(state==Trial || state==Reboot || n<4)return;
    uint32_t pos=u32(p);p+=4;n-=4;
    if(!n && pos==0xffffffff){reset();return;}
    if(!n && pos==0xfffffffe){
        if(state==Receiving)finish();
        return;
    }
    if(!n || !online)return;
    if(!pos && state!=Receiving){
        if(!armed()){reset(8);return;}
        reset();state=Receiving;
    }
    // Ignore a duplicate or a gap. The client reads the next exact offset
    // at each window boundary and retransmits only the missing suffix.
    if(state!=Receiving || pos!=offset)return;
    activity=now();
    if(offset<sizeof header){
        unsigned take=sizeof header-offset;
        if(take>n)take=n;
        memcpy(header+offset,p,take);
        offset+=take;p+=take;n-=take;
        if(offset==sizeof header)begin();
    }
    if(!n || state!=Receiving)return;
    if(!writer || offset+n>sizeof header+u32(header+12)){reset(5);return;}
    if(esp_ota_write(writer,p,n)!=ESP_OK){reset(4);return;}
    offset+=n;
}
int access(uint16_t conn,uint16_t,ble_gatt_access_ctxt *ctx,void*){
    if(!permitted(conn))return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    if(ctx->op==BLE_GATT_ACCESS_OP_READ_CHR){
        uint8_t out[16]={'C','3',1,state,reason,uint8_t(armed()),esp_ota_get_running_partition()->subtype};
        put(out+8,SOLIS_C3_VERSION);put(out+12,offset);
        return os_mbuf_append(ctx->om,out,sizeof out)?BLE_ATT_ERR_INSUFFICIENT_RES:0;
    }
    uint8_t buf[244];
    unsigned n=OS_MBUF_PKTLEN(ctx->om);
    if(n<4 || n>sizeof buf || os_mbuf_copydata(ctx->om,0,n,buf))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    packet(buf,n);
    return 0;
}
}
void init(ble_gatt_chr_def &chr){
    chr.uuid=&uuid.u;
    chr.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_NO_RSP;
    chr.access_cb=access;
}
void synced(){
    esp_ota_img_states_t img;
    auto part=esp_ota_get_running_partition();
    ESP_ERROR_CHECK(esp_ota_get_state_partition(part,&img));
    if(img==ESP_OTA_IMG_PENDING_VERIFY){
        state=Trial;activity=now();
    }
    printf("C3 OTA v%d %s trial=%d\n",SOLIS_C3_VERSION,part->label,state==Trial);
    fflush(stdout);
}
bool busy(){return state==Receiving || state==Reboot;}
void stop(){
    if(state==Receiving || state==Error)reset();
}
void tick(bool sharing){
    if(sharing && !online)opened=now();
    online=sharing;
    if(!online)stop();
    if(state==Receiving && now()-activity>20000)reset(9);
    if(state==Reboot && now()-activity>1800)esp_restart();
    // Reaching this timer means NVS, I2C, GATT and the BLE host have all
    // initialized and the event loop kept running through the trial.
    if(state==Trial && now()-activity>12000){
        ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
        state=Idle;puts("C3 OTA confirmed");fflush(stdout);
    }
}
}
