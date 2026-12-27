// EP0 direct transfer and MSC disk are mutually exclusive. Only the main loop writes flash.
#include "loader.h"
#include "signer.h"
#include "monitor.h"
#include "at32f435_437_board.h"
#include "at32f435_437_clock.h"
#include "usb_conf.h"
#include "usb_core.h"
#include "usbd_int.h"
extern usbd_desc_handler cdc_msc_desc_handler;

static otg_core_type otg_core_struct;
#include "../platform/usb_board.inc"

static volatile uint32_t ms;
void SysTick_Handler(void){ms++;}
uint32_t boot_ms(void){return ms;}
static uint8_t device[20] __attribute__((aligned(4)))={
    18,1,0,2,0,0,0,USB_MAX_EP0_SIZE,0x3c,0x2e,0x60,0x57,2,3,1,2,3,1
};
static uint8_t config[20] __attribute__((aligned(4)))={
    9,2,18,0,1,1,0,0xc0,1, 9,4,0,0,0,0xff,0x53,3,0
};
static uint8_t product[24] __attribute__((aligned(4)))={
    20,3,'S',0,'o',0,'l',0,'i',0,'s',0,' ',0,'B',0,'L',0,'2',0
};
static usbd_desc_t *dev_desc(void){static usbd_desc_t d={18,device};return &d;}
static usbd_desc_t *cfg_desc(void){static usbd_desc_t d={18,config};return &d;}
static usbd_desc_t *name_desc(void){static usbd_desc_t d={20,product};return &d;}
static usbd_desc_t *none(void){return NULL;}
static usbd_desc_handler desc;

enum { FREE, FILLING, READY, PROCESSING };
static volatile unsigned mailbox;
static volatile unsigned index_rx, next, state;
static volatile unsigned target;
static volatile bool selected, reported;
static unsigned original;
static bool provisioning,physical;

static uint8_t frame[FRAME] __attribute__((aligned(4)));
static volatile bool connected;
#include <string.h>
#include "spi_flash.h"
/* USB IRQ-side dispatch. Only queue a mode, never touch a slot from IRQ.
 * APP requests use the established direct transfer protocol. Recovery stays local. */
#include "route.h"
#include "unified.h"

static struct {
    volatile uint16_t ticket,issued;
    volatile uint8_t view,why,scope,requested;
    volatile bool inhibit,ready,switching;
    volatile uint32_t requested_at,selected_at;
} nav={.ticket=1,.view=V_LINK,.ready=true,.requested=REMOTE_NONE};
static volatile bool local_only;
static receiver manual_rx;
static uint32_t last_frame,first_frame,painted_at;
static bool journal_started;
static volatile unsigned finished;
static volatile bool rx_lost;

static void k2_invalidate(void){
    nav.issued=0;
    nav.ticket=(uint16_t)(nav.ticket+1u);
    if(!nav.ticket)nav.ticket=1;
}
static void k2_disconnected(void){
    nav.requested=REMOTE_NONE;
    k2_invalidate();
    /* Never accept an unfinished USB block from the previous connection. */
    if(nav.scope && selected && state<COMMITTED){
        rx_lost=true;
        if(mailbox!=PROCESSING){
            state=REJECTED;
            mailbox=FREE;
        }
    }
}
static bool k2_can_select(void){
    return (nav.view!=V_DISK || u_can_leave()) &&
           !nav.switching && !nav.inhibit && nav.view<=V_LINK &&
           nav.requested==REMOTE_NONE && !selected && !next && state==WAITING &&
           mailbox==FREE && !finished;
}
static bool k2_frame_gate(void){
    return !nav.switching && !rx_lost && nav.requested==REMOTE_NONE && nav.ready &&
           (!nav.scope || (nav.view==V_LINK && (selected || (!nav.inhibit &&
             gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)!=RESET))));
}

static bool k2_request(void *ctx,usb_setup_type *q){
    usbd_core_type *dev=ctx;
    static uint8_t row[24] __attribute__((aligned(4)));
    if(dev->conn_state!=USB_CONN_STATE_CONFIGURED)return false;
    if(q->bmRequestType==0xc0 && q->bRequest==0x67 && q->wValue==0x3244 &&
       !q->wIndex && q->wLength==sizeof row){
        bool allow=k2_can_select();
        nav.issued=allow?nav.ticket:0;
        memcpy(row,"SMU2",4);
        row[4]=nav.ticket;row[5]=nav.ticket>>8;
        row[6]=nav.view;row[7]=nav.scope;
        row[8]=allow | ((unsigned)nav.ready<<1) | ((unsigned)selected<<2) |
               ((unsigned)(mailbox!=FREE)<<3) | ((unsigned)nav.inhibit<<4) |
               ((unsigned)reported<<5) | ((unsigned)nav.switching<<6);
        row[9]=nav.ready?original:255;
        row[10]=state;
        row[11]=selected?target:255;
        row[12]=finished;
        row[13]=nav.why;
        row[14]=nav.requested;
        row[15]=u_primary | (local_only<<1);
        uint32_t fr=next,t=ms;
        memcpy(row+16,&fr,4);
        memcpy(row+20,&t,4);
        usbd_ctrl_send(dev,row,sizeof row);
        return true;
    }
    if(q->bmRequestType==0x40 && q->bRequest==0x68 && !q->wLength &&
       q->wIndex>=0x4b00 && q->wIndex<=0x4b02 &&
       nav.issued && q->wValue==nav.issued && q->wValue==nav.ticket &&
       k2_can_select() && (q->wIndex&255u)!=nav.view &&
       gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)!=RESET){
        nav.requested_at=ms;
        nav.requested=q->wIndex&255u;
        k2_invalidate();
        usbd_ctrl_send_status(dev);
        return true;
    }
    return false;
}
void k2_key_gate(bool deny){
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    nav.inhibit=deny;
    if(deny){ nav.issued=0; nav.requested=REMOTE_NONE; }
    __set_PRIMASK(mask);
}
unsigned k2_take(bool physical_input){
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    unsigned result=REMOTE_NONE;
    if(physical_input){
        nav.requested=REMOTE_NONE;
        nav.issued=0;
    }else if(nav.requested!=REMOTE_NONE && ms-nav.requested_at>=80){
        if(!nav.inhibit && !selected && mailbox==FREE && !state && !next &&
           !finished && !nav.switching && menu_usb_ready()){
            nav.switching=true;
            result=nav.requested;
        }
        nav.requested=REMOTE_NONE;
    }
    __set_PRIMASK(mask);
    return result;
}
void k2_set_page(unsigned view,bool can_arm){
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    nav.view=view;
    nav.ready=can_arm;
    nav.switching=false;
    nav.inhibit=true;
    nav.requested=REMOTE_NONE;
    k2_invalidate();
    __set_PRIMASK(mask);
}
static void clean_rx(void){
    target=1;
    original=0;
    selected=reported=false;
    physical=true;
    provisioning=false;
    index_rx=next=state=0;
    mailbox=FREE;
    journal_started=false;
    rx_lost=false;
    slot_guard(2);
}
void k2_enter_menu(unsigned why){
    clean_rx();
    nav.scope=1;
    nav.why=why;
    nav.ticket=(uint16_t)(ms|1u);
    finished=0;
    k2_set_page(why==FROM_APP_DISK?V_DISK:V_HOME,false);
}

/* Normal APP-directed update can be redirected only before target selection.
 * Undo only the TRANSFER record owned by this session. No APP data was sent. */
static void k2_redirect(boot_state *s,uint32_t idle){
    bool key=gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)==RESET;
    unsigned mode=k2_take(key);
    if(mode==REMOTE_NONE && ((key && idle>=25u) || (u_primary && idle>=6000u))){
        __disable_irq();
        if(k2_can_select()){
            nav.switching=true;
            mode=key?V_HOME:V_DISK;
        }
        __enable_irq();
    }
    if(mode==REMOTE_NONE)return;
    slot_guard(2);
    bool restored=s->phase==TRANSFER && state_save(s,STABLE,s->slot);
    menu_usb_stop();
    menu_run(!restored?STORAGE_FAULT:key?SPLASH_HOLD:
             mode==V_DISK?FROM_APP_DISK:FROM_APP_HOME);
}

static usb_sts_type configured(void *ctx){
    (void)ctx;
    connected=true;
    return USB_OK;
}
static usb_sts_type clear(void *ctx){
    k2_disconnected();
    connected=false;
    (void)ctx;
    if(mailbox==FILLING)mailbox=FREE;
    return USB_OK;
}
static usb_sts_type event(void *ctx,usbd_event_type e){
    if(e==USBD_RESET_EVENT || e==USBD_DISCONNECT_EVNET || e==USBD_SUSPEND_EVENT)
        clear(ctx);
    if(e==USBD_WAKEUP_EVENT)
        connected=((usbd_core_type *)ctx)->conn_state==USB_CONN_STATE_CONFIGURED;
    return USB_OK;
}
static usb_sts_type setup(void *ctx,usb_setup_type *q){
    usbd_core_type *dev=ctx;
    static uint32_t zero;
    if(k2_request(ctx,q))return USB_OK;
    static uint8_t answer[12] __attribute__((aligned(4)))={'S','L','B','2',1};
    if(mailbox==FILLING)mailbox=FREE; // superseded SETUP
    if(dev->conn_state==USB_CONN_STATE_CONFIGURED){
        if(q->bmRequestType==0x81 && !q->wIndex && !q->wValue &&
           ((q->bRequest==10 && q->wLength==1)||(q->bRequest==0 && q->wLength==2))){
            usbd_ctrl_send(dev,(uint8_t*)&zero,q->wLength);
            return USB_OK;
        }
        if(q->bmRequestType==1 && q->bRequest==11 && !q->wIndex && !q->wValue && !q->wLength)
            return USB_OK;
        if(q->bmRequestType==0xc0 && q->bRequest==0x60 && q->wValue==0x3244 &&
           !q->wIndex && q->wLength==sizeof answer){
            answer[5]=target;
            answer[6]=state;
            answer[7]=mailbox!=FREE;
            answer[8]=next;
            answer[9]=next>>8;
            answer[10]=provisioning;
            answer[11]=physical;
            if(!provisioning)answer[11]|=0x80 | (selected?0x40:0) | (original<<5);
            usbd_ctrl_send(dev,answer,sizeof answer);
            reported=selected && target==1;
            return USB_OK;
        }
        if(q->bmRequestType==0xc0 && q->bRequest==0x62 && q->wValue==0x3244 &&
           !q->wIndex && q->wLength==sizeof signer){
            usbd_ctrl_send(dev,(uint8_t*)signer,sizeof signer);
            return USB_OK;
        }
        // One explicit target per normal session. No flash work in EP0.
        if(q->bmRequestType==0x40 && q->bRequest==0x65 && q->wValue==0x3244 &&
           q->wIndex==0x5301 && !q->wLength &&
           k2_frame_gate() && !provisioning && !selected && mailbox==FREE && state==WAITING && !next){
            target=q->wIndex&1;
            nav.selected_at=ms;
            k2_invalidate();
            selected=true; reported=false;
            usbd_ctrl_send_status(dev);
            return USB_OK;
        }
        if(q->bmRequestType==0x40 && q->bRequest==0x61 && q->wValue==0x3244 &&
           k2_frame_gate() && selected && reported && target==1 && mailbox==FREE && state<COMMITTED && q->wIndex==next && q->wLength==FRAME){
            index_rx=q->wIndex;
            mailbox=FILLING;
            usbd_ctrl_recv(dev,frame,FRAME);
            return USB_OK;
        }
    }
    usbd_ctrl_unsupport(dev);
    return USB_FAIL;
}
static usb_sts_type received(void *ctx){
    usbd_core_type *dev=ctx;
    if(mailbox==FILLING){
        // The SDK restarts trans_len for each 64-byte continuation.
        if(dev->ept_out[0].trans_buf==frame+FRAME){
            __DMB();
            mailbox=READY;
        }else{
            state=REJECTED;
            mailbox=FREE;
        }
    }
    return USB_OK;
}
static usbd_class_handler control={
    .init_handler=configured,.clear_handler=clear,.setup_handler=setup,
    .ept0_rx_handler=received,
    .event_handler=event
};
static void connect_usb(void){
    desc=cdc_msc_desc_handler;
    desc.get_device_descriptor=dev_desc;
    desc.get_device_configuration=cfg_desc;
    desc.get_device_product_string=name_desc;
    desc.get_device_config_string=name_desc;
    desc.get_device_interface_string=name_desc;
    desc.get_device_qualifier=none;
    desc.get_device_other_speed=none;
    usb_gpio_config();
    crm_periph_clock_enable(OTG_CLOCK,TRUE);
    usb_clock48m_select(USB_CLK_HICK);
    nvic_irq_enable(OTG_IRQ,0,0);
    SysTick_Config(system_core_clock/1000);
    __enable_irq();
    usbd_init(&otg_core_struct,USB_FULL_SPEED_CORE_ID,USB_ID,&control,&desc);
    usb_connect(otg_core_struct.usb_reg);
}

static void render_status(const receiver *r,bool link,uint32_t idle,uint32_t elapsed){
    screen_view v=monitor(r,link,idle,elapsed);
    if(!provisioning && original==1){
        v.current=original;
        v.rewrite=true;
    }
    screen_render(v);
}
static void verifying(uint32_t length){
    unsigned kib=(length+1023)/1024;
    screen_render((screen_view){CHECKING,connected,original,100,kib,kib,0,0,provisioning,!provisioning && target==original});
}
void usb_receive(boot_state s,bool manual,bool first){
    receiver r={.state=s,.before_verify=verifying,.first=first};
    original=s.slot;
    target=first?0:s.slot^1;
    provisioning=first;
    physical=manual;
    render_status(&r,false,0,0);
    connect_usb();
    uint32_t last=ms, start=ms, painted=ms;
    bool was_connected=false;
    for(;;){
        uint32_t now=ms;
        k2_redirect(&r.state,now-start);
        if(selected && !r.offset && ms-nav.selected_at>=USB_TIMEOUT_MS)break;
        // Preserve the physical-entry flag for provisioning, not for idle policy.
        if(state==REJECTED || transfer_expired(&r,now-last))break;
        if(boot_exit_key(selected || state!=WAITING || mailbox!=FREE || r.offset)){
            __disable_irq();
            bool exit=state==WAITING && mailbox==FREE && !r.offset;
            if(exit)state=REJECTED;
            __enable_irq();
            if(exit){
                usb_disconnect(otg_core_struct.usb_reg);
                // Reset consumes TRANSFER and boots the last confirmed slot.
                return;
            }
        }
        if(mailbox==READY){
            mailbox=PROCESSING;
            __DMB();
            if(!r.offset){
                start=now;
                r.rewrite=!first && selected && target==original;
            }
            receive_frame(&r,index_rx,frame);
            __disable_irq();
            next=r.offset/FRAME;
            state=r.status;
            last=ms;
            mailbox=FREE;
            __enable_irq();
            if(r.status>=COMMITTED)break;
        }
        // The LCD never runs in an IRQ. USB transfers and status requests
        // remain enabled while DMA sends changed strips at most six times/s.
        now=ms;
        if(now-painted>=170 || connected!=was_connected){
            was_connected=connected;
            painted=now;
            render_status(&r,was_connected,now-last,now-start);
        }
    }
    // Stop accepting frames before drawing the final view. Leave EP0
    // responsive so the host can read the last acknowledgement.
    if(state!=COMMITTED){
        bool timeout=state!=REJECTED;
        state=REJECTED;
        if(timeout && !first)r.status=WAITING;
        else r.status=REJECTED;
        if(!first && !state_save(&r.state,STABLE,r.state.slot)){
            r.error=RX_JOURNAL;
            r.status=REJECTED;
        }
    }
    uint32_t shown=ms;
    bool ok=state==COMMITTED;
    do{
        uint32_t now=ms;
        render_status(&r,connected,ok?0:USB_TIMEOUT_MS,now-start);
        __WFI();
    }while(ms-shown<(ok?1800u:3500u));
    if(first && !ok)for(;;)__WFI(); // No confirmed rollback slot on first install.
    usb_disconnect(otg_core_struct.usb_reg);
}

/* Recovery USB descriptors. */
#include "input.h"
#include "msc_class.h"
#include "msc_desc.h"
#include "msc_bot_scsi.h"
#include <string.h>
extern uint8_t mode_sense6_data[8],mode_sense10_data[8];
static uint32_t telemetry[12] __attribute__((aligned(4)));
static uint32_t reply_k[12] __attribute__((aligned(4)));
static uint8_t test_name[32] __attribute__((aligned(4)))={
    24,3,'N',0,'e',0,'x',0,'t',0,' ',0,'B',0,'L',0,' ',0,'U',0,'0',0,'2',0
};
static usbd_desc_t *test_product(void){static usbd_desc_t d={24,test_name};return &d;}

void menu_snapshot(const inputs *s,uint32_t now,uint32_t reset_flags,bool down){
    uint32_t fields[12]={0x32554b53u,now-s->started,s->view,s->key.selected,s->shorts,
        s->holds,s->taps,s->bad_reads,s->reason,reset_flags&0xfc000000u,s->pb2_edges,
        (uint32_t)down | ((uint32_t)s->key.armed<<1) | ((uint32_t)s->pb2<<2)};
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    memcpy(telemetry,fields,sizeof fields);
    __DMB();
    __set_PRIMASK(mask);
}
static usbd_class_handler *k2_disk_handler(void);
static usb_sts_type menu_setup(void *ctx,usb_setup_type *q){
    if(k2_request(ctx,q))return USB_OK;
    if((q->bRequest==0x60 || q->bRequest==0x65 || q->bRequest==0x61) &&
       ((nav.view==V_LINK && nav.ready) || (q->bRequest==0x60 && finished)))
        return setup(ctx,q);
    usbd_core_type *dev=ctx;
    if(dev->conn_state==USB_CONN_STATE_CONFIGURED){
        if(q->bmRequestType==0xc0 && q->wValue==0x3244 && !q->wIndex){
            if(q->bRequest==0x66 && q->wLength==sizeof reply_k){
                memcpy(reply_k,telemetry,sizeof reply_k);
                usbd_ctrl_send(dev,(uint8_t*)reply_k,sizeof reply_k);
                return USB_OK;
            }
            if(q->bRequest==0x62 && q->wLength==32){
                usbd_ctrl_send(dev,(uint8_t*)signer,32);
                return USB_OK;
            }
        }
        if((q->bmRequestType==0x81 && (q->bRequest==10 || q->bRequest==0)) ||
           (q->bmRequestType==1 && q->bRequest==11))return setup(ctx,q);
    }
    usbd_ctrl_unsupport(dev);
    return USB_FAIL;
}
static usbd_class_handler diagnostic={
    .init_handler=configured,.clear_handler=clear,.setup_handler=menu_setup,.event_handler=event,.ept0_rx_handler=received
};

bool menu_usb_ready(void){
    return ((volatile usbd_core_type*)&otg_core_struct.dev)->conn_state==USB_CONN_STATE_CONFIGURED;
}
void menu_usb_stop(void){
    NVIC_DisableIRQ(OTG_IRQ);
    usb_disconnect(otg_core_struct.usb_reg);
    for(unsigned i=0;i<6;i++){delay_ms(30);wdt_counter_reload();}
    crm_periph_reset(CRM_OTGFS1_PERIPH_RESET,TRUE);
    crm_periph_reset(CRM_OTGFS1_PERIPH_RESET,FALSE);
    NVIC_ClearPendingIRQ(OTG_IRQ);
    memset(&otg_core_struct,0,sizeof otg_core_struct);
    connected=false;
}
void menu_usb_start(bool disk){
    /* Same verified serial source. Never advertise LBDZ Storage / :5720.
     * This session can only exit by MCU reset, so descriptor changes cannot
     * bleed into a later genuine application-initiated transfer. */
    device[12]=disk?0x13:0x12;
    config[16]=11;
    desc=disk?msc_desc_handler:cdc_msc_desc_handler;
    desc.get_device_descriptor=dev_desc;
    if(!disk)desc.get_device_configuration=cfg_desc;
    desc.get_device_serial_string=cdc_msc_desc_handler.get_device_serial_string;
    desc.get_device_manufacturer_string=cdc_msc_desc_handler.get_device_manufacturer_string;
    desc.get_device_product_string=test_product;
    desc.get_device_config_string=test_product;
    desc.get_device_interface_string=test_product;
    desc.get_device_qualifier=none;
    desc.get_device_other_speed=none;
    usb_gpio_config();
    crm_periph_clock_enable(OTG_CLOCK,TRUE);
    usb_clock48m_select(USB_CLK_HICK);
    NVIC_ClearPendingIRQ(OTG_IRQ);
    nvic_irq_enable(OTG_IRQ,0,0);
    usbd_init(&otg_core_struct,USB_FULL_SPEED_CORE_ID,USB_ID,disk?k2_disk_handler():&diagnostic,&desc);
    usb_connect(otg_core_struct.usb_reg);
}

/* Recovery transport. Same setup handler, frame storage, signed receiver and
 * slot guard as APP-directed transfer. Only the foreground calls this code. No automatic reboot. */
static bool drive_control(void *,usb_setup_type *);
static usbd_class_handler disk_driver;
static usb_sts_type disk_setup(void *ctx,usb_setup_type *q){
    if((q->bmRequestType&0x60)==0x40){
        if(drive_control(ctx,q))return USB_OK;
        if(k2_request(ctx,q))return USB_OK;
        if(q->bmRequestType==0xc0 && q->bRequest==0x62 && q->wValue==0x3244 &&
           !q->wIndex && q->wLength==32 &&
           ((usbd_core_type *)ctx)->conn_state==USB_CONN_STATE_CONFIGURED){
            usbd_ctrl_send(ctx,(uint8_t*)signer,32);return USB_OK;
        }
        usbd_ctrl_unsupport(ctx);
        return USB_FAIL;
    }
    return msc_class_handler.setup_handler(ctx,q);
}
static usb_sts_type disk_clear(void *ctx){
    k2_disconnected();
    return msc_class_handler.clear_handler(ctx);
}
static usb_sts_type disk_event(void *ctx,usbd_event_type e){
    if(e==USBD_RESET_EVENT || e==USBD_DISCONNECT_EVNET || e==USBD_SUSPEND_EVENT)
        k2_disconnected();
    return msc_class_handler.event_handler(ctx,e);
}
static usbd_class_handler *k2_disk_handler(void){
    disk_driver=msc_class_handler;
    disk_driver.setup_handler=disk_setup;
    disk_driver.clear_handler=disk_clear;
    disk_driver.event_handler=disk_event;
    return &disk_driver;
}

bool k2_link_open(void){
    if(finished)return false;
    /* Prevent an EP0 selection until the journal and confirmed A are known. */
    nav.switching=true;
    nav.ready=false;
    clean_rx();
    if(app_uid_verify_check())return false;
    wdt_counter_reload();
    spi_flash_init();
    boot_state s;
    if(!state_load(&s) || !s.sequence || s.slot>1 || !image_valid(0))return false;
    if(s.phase!=STABLE && (s.phase==PENDING || !image_valid(s.slot) ||
                            !state_save(&s,STABLE,s.slot)))
        return false;
    wdt_counter_reload();
    manual_rx=(receiver){.state=s,.before_verify=verifying};
    original=s.slot;
    target=s.slot^1;
    return true;
}

void k2_link_close(void){
    if(finished || selected)return;
    nav.switching=true;
    nav.ready=false;
    clean_rx();
}
bool k2_waiting(void){return selected && !finished;}

/* Reject the wrong frame BEFORE reserving the B transaction. The receiver
 * independently parses length, target and signature again. */
static bool valid_first(void){
    uint32_t base,len;
    memcpy(&base,frame+72,4);
    memcpy(&len,frame+76,4);
    return !index_rx && !memcmp(frame+64,"SLV7BL2\1",8) && base==SLOT_B &&
           len>=HEADER+524u && len<=SLOT_LEN && !(len&3u);
}
static bool first_b_frame(void){
    boot_state s;
    if(!selected || !reported || target!=1 || !valid_first() ||
       app_uid_verify_check() || !state_load(&s) || !s.sequence || s.phase!=STABLE ||
       s.slot!=original || s.sequence!=manual_rx.state.sequence || !image_valid(0))
        return false;
    wdt_counter_reload();
    /* Persist A as rollback before permitting the receiver to program B. */
    if(rx_lost || !state_save(&s,TRANSFER,0))return false;
    manual_rx.state=s;
    journal_started=true;
    slot_guard(1);
    return true;
}
static unsigned finish_recovery(bool ok){
    slot_guard(2);
    finished=ok?ROUTE_OK:ROUTE_FAIL;
    nav.ready=false;
    state=ok?COMMITTED:REJECTED;
    mailbox=FREE;
    /* Keep the real final 0x60 available for acknowledgement. A failed
     * transfer does not retry or abandon recovery. The next explicit reset
     * resolves a partial TRANSFER to the verified A fallback. */
    return finished;
}
unsigned k2_step(uint32_t now){
    if(!k2_waiting())return ROUTE_IDLE;
    if(rx_lost || state==REJECTED)return finish_recovery(false);
    if(ms-(manual_rx.offset?last_frame:nav.selected_at)>=USB_TIMEOUT_MS)
        return finish_recovery(false);
    if(mailbox==READY){
        mailbox=PROCESSING;
        __DMB();
        if(!manual_rx.offset){
            if(!first_b_frame())return finish_recovery(false);
            first_frame=now;
            painted_at=now-170;
        }
        if(rx_lost)return finish_recovery(false);
        bool ok=receive_frame(&manual_rx,index_rx,frame);
        __disable_irq();
        next=manual_rx.offset/FRAME;
        state=manual_rx.status;
        last_frame=ms;
        mailbox=FREE;
        __enable_irq();
        if(!ok || state==REJECTED)return finish_recovery(false);
        if(state==COMMITTED)
            return finish_recovery(manual_rx.state.phase==PENDING && !manual_rx.state.slot);
    }
    if(manual_rx.offset && ms-painted_at>=170){
        painted_at=ms;
        render_status(&manual_rx,menu_usb_ready(),ms-last_frame,ms-first_frame);
    }
    return ROUTE_BUSY;
}
bool k2_can_exit(const boot_state *s){
    if(!s->sequence || s->slot>1)return false;
    if(finished==ROUTE_OK)
        return journal_started && s->phase==PENDING && !s->slot &&
            s->sequence==manual_rx.state.sequence && image_valid(0) && image_valid(1);
    if(finished==ROUTE_FAIL && journal_started)
        return s->phase==TRANSFER && !s->slot && image_valid(0);
    if(s->phase==PENDING)return image_valid(s->slot) && image_valid(s->slot^1);
    return s->phase<=TRANSFER && image_valid(s->slot);
}

/* Same EP0 transport, one slot guard and one receiver for both inputs. */
/* local_only is also reported over the read-only mode endpoint. */
static uint32_t seal_time;
static volatile bool by_host;
void u_lock(void){local_only=true;}
bool u_auto_exit(void){
    return !local_only && (nav.why==FROM_APP_HOME || nav.why==FROM_APP_DISK) &&
           finished==ROUTE_OK && gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)!=RESET;
}
static bool drive_control(void *ctx,usb_setup_type *q){
    static uint32_t report[8] __attribute__((aligned(4)));
    if(((usbd_core_type*)ctx)->conn_state!=USB_CONN_STATE_CONFIGURED ||
       nav.view!=V_DISK || !u_primary)return false;
    if(q->bmRequestType==0xc0 && q->bRequest==0x6b && q->wValue==0x3244 &&
       !q->wIndex && q->wLength==sizeof report){
        report[0]=0x32304455u; /* UD02 */
        report[1]=original;
        report[2]=1; /* Fixed target B. No writable slot is armed yet. */
        report[3]=u_blocks();
        report[4]=u_can_leave() | (u_touched()<<1) | (u_media_failed()<<2) |
            (u_media_ejected()<<3) | (local_only<<4);
        report[5]=manual_rx.state.sequence;
        report[6]=DISK_BYTES;
        report[7]=DISK_BLOCK;
        usbd_ctrl_send(ctx,(uint8_t*)report,sizeof report);
        return true;
    }
    /* Only for an already unmounted drive, after a full host readback. */
    if(q->bmRequestType==0x40 && q->bRequest==0x69 && q->wIndex==0x5501 && !q->wLength &&
       q->wValue && q->wValue==nav.issued && q->wValue==nav.ticket && k2_can_select() &&
       gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)!=RESET && u_seal()){
        k2_invalidate();
        seal_time=ms;
        by_host=true;
        usbd_ctrl_send_status(ctx);
        return true;
    }
    return false;
}
bool u_disk_enter(void){
    if(!u_primary || !k2_link_open() || !u_open())return false;
    by_host=false;
    u_bus_open();
    return true;
}
void u_disk_leave(void){
    u_close();
    k2_link_close();
}
static bool u_begin(boot_state *s){
    if(app_uid_verify_check() || !state_load(s) || !s->sequence || s->phase!=STABLE ||
       s->slot!=original || s->sequence!=manual_rx.state.sequence || !image_valid(0) ||
       !u_flush() || !state_save(s,TRANSFER,0))return false;
    manual_rx.state=*s;
    journal_started=true;
    slot_guard(1);
    return true;
}
unsigned u_disk_finish(void){
    uint32_t start=ms,last=start;
    disk_source f;
    /* USB is disconnected and all IRQ access to the LUN has ended. */
    if(!u_primary || !u_media_ejected() || u_media_failed())return finish_recovery(false);
    enum pack_state result=u_check(&f);
    if(result==U_EMPTY && !by_host)return ROUTE_IDLE;
    boot_state s;
    if(result!=U_SIGNED || !u_begin(&s))return finish_recovery(false);
    start=ms;
    for(unsigned i=0; i<(f.length+FRAME-1)/FRAME; i++){
        wdt_counter_reload();
        if(gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)==RESET)u_lock();
        if(!disk_frame(&f,i,frame) || !receive_frame(&manual_rx,i,frame))
            return finish_recovery(false);
        next=manual_rx.offset/FRAME;
        if(ms-last>=165 && manual_rx.status<COMMITTED){
            last=ms;
            render_status(&manual_rx,true,0,ms-start);
        }
    }
    return finish_recovery(manual_rx.status==COMMITTED && manual_rx.state.phase==PENDING &&
        !manual_rx.state.slot && manual_rx.length==f.length);
}
bool u_settled(void){
    return u_media_failed() || (u_media_ejected() && (!by_host || ms-seal_time>=250));
}
