// Vendor EP0, no MSC or host block device. Only the main loop writes flash.
#include "loader.h"
#include "signer.h"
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
static volatile unsigned mailbox, index_rx, next, state;
static unsigned target;
static uint8_t frame[FRAME] __attribute__((aligned(4)));
static usb_sts_type clear(void *ctx){
    (void)ctx;
    if(mailbox==FILLING)mailbox=FREE;
    return USB_OK;
}
static usb_sts_type event(void *ctx,usbd_event_type e){
    if(e==USBD_RESET_EVENT || e==USBD_DISCONNECT_EVNET || e==USBD_SUSPEND_EVENT)
        clear(ctx);
    return USB_OK;
}
static usb_sts_type setup(void *ctx,usb_setup_type *q){
    usbd_core_type *dev=ctx;
    static uint32_t zero;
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
            usbd_ctrl_send(dev,answer,sizeof answer);
            return USB_OK;
        }
        if(q->bmRequestType==0xc0 && q->bRequest==0x62 && q->wValue==0x3244 &&
           !q->wIndex && q->wLength==sizeof signer){
            usbd_ctrl_send(dev,(uint8_t*)signer,sizeof signer);
            return USB_OK;
        }
        if(q->bmRequestType==0x40 && q->bRequest==0x61 && q->wValue==0x3244 &&
           mailbox==FREE && state<COMMITTED && q->wIndex==next && q->wLength==FRAME){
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
    .init_handler=clear,.clear_handler=clear,.setup_handler=setup,
    .ept0_rx_handler=received,.event_handler=event
};
void usb_receive(boot_state s){
    receiver r={.state=s};
    target=s.slot^1;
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
    uint32_t last=ms;
    while(ms-last<(state>=COMMITTED?1500u:30000u)){
        if(mailbox!=READY)continue;
        mailbox=PROCESSING;
        __DMB();
        receive_frame(&r,index_rx,frame);
        __disable_irq();
        next=r.offset/FRAME;
        state=r.status;
        last=ms;
        mailbox=FREE;
        __enable_irq();
    }
    usb_disconnect(otg_core_struct.usb_reg);
    if(state!=COMMITTED)state_save(&r.state,STABLE,s.slot);
}
