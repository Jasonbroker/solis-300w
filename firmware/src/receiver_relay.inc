// USB EP0 handles only a fixed mailbox. All bus calls stay in the I2C2 task.
#include "bms_link.h"
#include "i2c.h"
enum { RX_FREE, RX_FILL, RX_QUEUED, RX_WRITING };
enum { RX_WAIT=16, RX_ARMED=32, RX_LOCKED=64 };
typedef struct { uint8_t b[48]; } rx_frame;
static rx_frame rx_input __attribute__((aligned(4))),rx_status __attribute__((aligned(4)));
static volatile unsigned rx_box,rx_state,rx_generation;
static volatile bool rx_allow,rx_fresh,rx_wanted;
static volatile uint32_t rx_stamp,rx_activity,rx_begin;
static uint32_t rx_session,rx_version,rx_size;
static uint8_t rx_uid[8],rx_target;
// Persist the last termination cause across status polls. Never write it to flash.
enum { RX_DONE, RX_USB, RX_IDLE, RX_EXPIRED, RX_CANCEL, RX_PEER, RX_ID,
       RX_SAFETY, RX_STALE, RX_ORDER, RX_BUS };
static volatile uint32_t rx_result;
static uint32_t rx_word(const uint8_t *p){
    uint32_t x;memcpy(&x,p,4);return x;
}
static uint32_t rx_crc(const uint8_t *p){
    uint32_t c=~0u;
    for(unsigned i=0;i<44;i++){
        c^=p[i];
        for(unsigned j=0;j<8;j++)c=(c>>1)^((c&1)?0xedb88320u:0);
    }
    return ~c;
}
static bool rx_valid(const uint8_t *s){
    return !memcmp(s,"SR\1",3) && s[3]<=3 && (s[4]<2 || s[4]==255) &&
        s[5]<2 && s[4]!=s[5] && rx_word(s+36)==1 && rx_word(s+44)==rx_crc(s);
}
static void rx_stop(unsigned reason){
    if(rx_state)rx_result=reason;
    rx_allow=false;rx_state=0;rx_box=RX_FREE;rx_fresh=false;rx_wanted=false;
    ++rx_generation;
}
// Called in USB IRQ. Return zeroes while waiting for an actual CRC-checked status.
static void rx_query(usbd_core_type *dev){
    static rx_frame reply __attribute__((aligned(4)));
    // During transfer, a write schedules its own readback. Avoid launching a
    // speculative second bus read as the host starts its next USB OUT.
    if(rx_state!=2 || !rx_fresh || (int32_t)(sample_time-rx_stamp)>=100)rx_wanted=true;
    reply=rx_status;
    if(!rx_fresh || (int32_t)(sample_time-rx_stamp)>300)memset(&reply,0,sizeof reply);
    else{
        if(rx_box!=RX_FREE)reply.b[6]|=2;
        if(!rx_allow || link.requested)reply.b[6]|=RX_LOCKED;
        if(rx_state)reply.b[6]|=rx_state==1?RX_WAIT:RX_ARMED;
        uint32_t result=rx_result;
        memcpy(reply.b+40,&result,4);
        uint32_t crc=rx_crc(reply.b);memcpy(reply.b+44,&crc,4);
    }
    usbd_ctrl_send(dev,reply.b,48);
}
static usb_sts_type rx_received(void *ctx){
    usbd_core_type *dev=ctx;
    if(rx_box!=RX_FILL)return USB_OK;
    __DMB();
    const uint8_t *p=rx_input.b,*s=rx_status.b;
    uint32_t sid=rx_word(p+4),index=rx_word(p+8);
    if(dev->ept_out[0].trans_buf!=rx_input.b+48 || !rx_allow || link.requested ||
       !rx_fresh || !sid || memcmp(p,"SU\1",3) || rx_word(p+44)!=rx_crc(p) ||
       (int32_t)(sample_time-rx_stamp)>300 || (s[6]&8)){
        rx_box=RX_FREE;
    }else if(p[3]==8 && !rx_state && !memcmp(s+20,p+12,8) &&
             ((s[3]==0 && (s[6]&1)) || (s[3]==1 && !rx_word(s+8))) &&
             index>rx_word(s+16)){
        // Local authorization only. Never forward ARM to the receiver.
        rx_result=0;rx_session=sid;rx_version=index;rx_target=s[5];rx_size=0;
        memcpy(rx_uid,s+20,8);
        rx_begin=rx_activity=sample_time;
        link.ready=false;link.token=0;rx_box=RX_FREE;rx_state=1;
    }else if(rx_state==2 && sid==rx_session && p[3]>=1 && p[3]<=7){
        rx_box=RX_QUEUED;
    }else rx_box=RX_FREE;
    return USB_OK;
}
static bool rx_matches(const uint8_t *p,const uint8_t *s){
    uint32_t i=rx_word(p+8),next=rx_word(s+12),sid=rx_word(s+8);
    if(rx_word(p+4)!=rx_session || memcmp(rx_uid,s+20,8) || s[5]!=rx_target || (s[6]&8))
        return false;
    switch(p[3]){
    case 1:case 2:
        return s[3]==p[3]-1 && !sid && !i && !memcmp(rx_uid,p+12,8);
    case 3:
        if(s[3]!=1 || sid!=rx_session || i!=next || i>=5)return false;
        if(!i){
            uint32_t n=rx_word(p+32);
            if(memcmp(p+12,"S582RX01",8) || memcmp(p+20,rx_uid,8) ||
               rx_word(p+28)!=(rx_target?0x3d000u:0xc000u) || rx_word(p+36)!=rx_version ||
               !n || n>200448 || n%4 || rx_word(p+40)!=1)return false;
            rx_size=(n+31)/32;
        }
        return rx_size!=0;
    case 4:return s[3]==2 && sid==rx_session && i==next && i<rx_size;
    case 5:return s[3]==2 && sid==rx_session && !i && next==rx_size && rx_size;
    case 6:return s[3]==3 && sid==rx_session && !i && (s[6]&1) && rx_word(s+32)==rx_version;
    case 7:return sid==rx_session && !i;
    default:return false;
    }
}
bool receiver_active(void){return rx_state==2;}
static void rx_abort(unsigned reason){
    uint32_t mask=__get_PRIMASK();__disable_irq();
    rx_stop(reason);
    __set_PRIMASK(mask);
}
void receiver_service(void){
    static uint32_t due,seen;
    static rx_frame transfer __attribute__((aligned(4)));
    uint32_t gen=rx_generation,now=xTaskGetTickCount();
    if(!bt_mode() || !attached)return;
    if(seen!=gen){due=now;seen=gen;}
    if(rx_state==2 && rx_box==RX_QUEUED){
        rx_box=RX_WRITING;
        __DMB();
        transfer=rx_input;
        const uint8_t *p=transfer.b;
        if(gen!=rx_generation || rx_state!=2)return;
        if(!rx_allow){rx_abort(RX_SAFETY);return;}
        if(!rx_fresh || (int32_t)(now-sample_time)>250 || now-rx_stamp>400){
            rx_abort(RX_STALE);return;
        }
        if(!rx_matches(p,rx_status.b)){rx_abort(RX_ORDER);return;}
        if(gen!=rx_generation || rx_state!=2)return;
        uint8_t error=I2C2_WriteBytes(0x58,0xa4,transfer.b,48);
        if(error){rx_abort(RX_BUS|((unsigned)error<<8));return;}
        now=xTaskGetTickCount();
        // No probes while the loader is erasing or changing execution contexts.
        unsigned wait=p[3]==1 || p[3]==6?1300:p[3]==5?800:
            p[3]==3 && rx_word(p+8)==4?1000:p[3]==4 && (rx_word(p+8)&7)==7?5:2;
        due=now+wait;
        uint32_t mask=__get_PRIMASK();__disable_irq();
        if(gen==rx_generation){
            rx_activity=now;rx_fresh=false;rx_wanted=true;rx_box=RX_FREE;
        }
        __set_PRIMASK(mask);
        return;
    }
    if(!rx_wanted || (int32_t)(now-due)<0 || rx_box!=RX_FREE)return;
    rx_wanted=false;
    memset(&transfer,0,sizeof transfer);
    bool good=!I2C2_ReadBytes(0x58,0xa5,transfer.b,48) && !DMA1_CHANNEL5->dtcnt_bit.cnt &&
              rx_valid(transfer.b);
    now=xTaskGetTickCount();
    due=now+(good?60:100);
    uint32_t mask=__get_PRIMASK();__disable_irq();
    if(gen==rx_generation){
        rx_fresh=good;
        if(good){
            rx_status=transfer;rx_stamp=now;
            if(rx_state && memcmp(rx_uid,transfer.b+20,8))rx_stop(RX_ID);
        }
    }
    __set_PRIMASK(mask);
}
static bool rx_gui(bool ready){
    static unsigned shown_gen;
    uint32_t now=sample_time;
    bool allow=ready && bt_mode() && !link.requested && !boot_storage_busy();
    if(rx_state && !allow)rx_abort(RX_IDLE|((unsigned)solis_restart_state<<8));
    if(rx_state && (now-rx_begin>300000 || (rx_state==1?now-rx_begin>60000:
          (int32_t)(now-rx_activity)>10000)))rx_abort(RX_EXPIRED);
    rx_allow=allow;
    if(shown_gen!=rx_generation){
        receiver_dialog(0,0,0,0,0);shown_gen=rx_generation;
    }
    if(!rx_state)return false;
    sleep_ctrl_on_activity();
    uint32_t mask=__get_PRIMASK();__disable_irq();
    rx_frame snapshot=rx_status;
    bool fresh=rx_fresh;
    unsigned state=rx_state,gen=rx_generation;
    __set_PRIMASK(mask);
    uint8_t *s=snapshot.b;
    unsigned progress=0;
    if(s[3]==2 && rx_size)progress=rx_word(s+12)*98/rx_size;
    if(s[3]==3)progress=99;
    bool finished=fresh && s[3]==0 && s[4]==rx_target && rx_word(s+16)==rx_version && (s[6]&1);
    int answer=receiver_dialog(state,rx_uid[6]*256+rx_uid[7],rx_version,rx_target,progress);
    if(answer<0 || finished || (fresh && (s[6]&8)))
        rx_abort(finished?RX_DONE:answer<0?RX_CANCEL:RX_PEER);
    else if(state==1 && answer>0){
        mask=__get_PRIMASK();__disable_irq();
        if(gen==rx_generation && rx_state==1){rx_activity=now;rx_state=2;}
        __set_PRIMASK(mask);
    }
    return true;
}
