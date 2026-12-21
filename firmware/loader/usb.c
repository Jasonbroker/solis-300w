// Vendor EP0, no MSC or host block device. Only the main loop writes flash.
#include "loader.h"
#ifdef BL2_PROBE
#include "probe.h"
static const probe_status *probe;
#else
#include "signer.h"
#endif
#include "monitor.h"
#include "at32f435_437_board.h"
#include "at32f435_437_clock.h"
#include "usb_conf.h"
#include "usb_core.h"
#include "usbd_int.h"
#include "cdc_msc_desc.h"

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
#ifndef BL2_PROBE
static volatile unsigned index_rx, next, state;
static volatile unsigned target;
static volatile bool selected;
static unsigned original;
static bool provisioning,physical;

static uint8_t frame[FRAME] __attribute__((aligned(4)));
#endif
static volatile bool connected;
static usb_sts_type configured(void *ctx){
    (void)ctx;
    connected=true;
    return USB_OK;
}
static usb_sts_type clear(void *ctx){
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
#ifndef BL2_PROBE
    static uint8_t answer[12] __attribute__((aligned(4)))={'S','L','B','2',1};
    if(mailbox==FILLING)mailbox=FREE; // superseded SETUP
#endif
    if(dev->conn_state==USB_CONN_STATE_CONFIGURED){
        if(q->bmRequestType==0x81 && !q->wIndex && !q->wValue &&
           ((q->bRequest==10 && q->wLength==1)||(q->bRequest==0 && q->wLength==2))){
            usbd_ctrl_send(dev,(uint8_t*)&zero,q->wLength);
            return USB_OK;
        }
        if(q->bmRequestType==1 && q->bRequest==11 && !q->wIndex && !q->wValue && !q->wLength)
            return USB_OK;
#ifdef BL2_PROBE
        if(q->bmRequestType==0xc0 && q->bRequest==0x63 && q->wValue==0x3244 &&
           !q->wIndex && q->wLength==sizeof *probe){
            static probe_status snapshot __attribute__((aligned(4)));
            snapshot=*probe;
            usbd_ctrl_send(dev,(uint8_t *)&snapshot,sizeof snapshot);
            return USB_OK;
        }
#else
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
            return USB_OK;
        }
#ifdef BL2_FIRST_A
        if(provisioning && q->bmRequestType==0xc0 && q->bRequest==0x64 &&
           q->wValue==0x3244 && !q->wIndex && q->wLength==32){
            usbd_ctrl_send(dev,(uint8_t*)first_image_id(),32);
            return USB_OK;
        }
#endif
        if(q->bmRequestType==0xc0 && q->bRequest==0x62 && q->wValue==0x3244 &&
           !q->wIndex && q->wLength==sizeof signer){
            usbd_ctrl_send(dev,(uint8_t*)signer,sizeof signer);
            return USB_OK;
        }
        // One explicit target per normal session. No flash work in EP0.
        if(q->bmRequestType==0x40 && q->bRequest==0x65 && q->wValue==0x3244 &&
           (q->wIndex==0x5300 || q->wIndex==0x5301) && !q->wLength &&
           !provisioning && !selected && mailbox==FREE && state==WAITING && !next){
            target=q->wIndex&1;
            selected=true;
            usbd_ctrl_send_status(dev);
            return USB_OK;
        }
        if(q->bmRequestType==0x40 && q->bRequest==0x61 && q->wValue==0x3244 &&
           mailbox==FREE && state<COMMITTED && q->wIndex==next && q->wLength==FRAME){
            index_rx=q->wIndex;
            mailbox=FILLING;
            usbd_ctrl_recv(dev,frame,FRAME);
            return USB_OK;
        }
#endif
    }
    usbd_ctrl_unsupport(dev);
    return USB_FAIL;
}
#ifndef BL2_PROBE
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
#endif
static usbd_class_handler control={
    .init_handler=configured,.clear_handler=clear,.setup_handler=setup,
#ifndef BL2_PROBE
    .ept0_rx_handler=received,
#endif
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

#ifdef BL2_PROBE
void probe_connect(const probe_status *status){
    probe=status;
#ifdef BL2_ENTRY_B
    device[12]=4;
    config[16]=5;
#else
    device[12]=3;
    config[16]=4;
#endif
    connect_usb();
}
bool probe_connected(void){return connected;}
#else
static void render_status(const receiver *r,bool link,uint32_t idle,uint32_t elapsed){
    screen_view v=monitor(r,link,idle,elapsed);
    if(!provisioning && target==original){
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
    screen_render(monitor(&r,false,0,0));
    connect_usb();
    uint32_t last=ms, start=ms, painted=ms;
    bool was_connected=false;
    for(;;){
        uint32_t now=ms;
        // Preserve the physical-entry flag for provisioning, not for idle policy.
        if(state==REJECTED || transfer_expired(&r,now-last))break;
        if(boot_exit_key(state!=WAITING || mailbox!=FREE || r.offset)){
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
#endif
