#ifndef SOLIS_SIM
#include "usb_conf.h"
#include "usb_core.h"
#include "cdc_msc_desc.h"
#include "usb_upgrade.h"
#include "../storage/worker.h"
#include "FreeRTOS.h"
#include "task.h"
#ifdef SOLIS_DEV_SLOT
#include "loader.h"
#include "startup_stats.h"
#endif
#include "sys_config.h"
#include "bg_selector.h"
#include "solis.h"
#include "sleep_ctrl.h"

extern otg_core_type otg_core_struct;
static upgrade_link_t link;
static volatile bool attached;
static volatile uint32_t sample_time;
#ifdef SOLIS_DEV_SLOT
static volatile uint32_t request_tick;
#endif
static volatile uint8_t awake_minutes;
// Single-writer mailbox. A new command supersedes a pending one.
static volatile uint32_t awake_command;
static awake_lease_t lease;
static usbd_desc_handler descriptors;

// Only one vendor interface and EP0. Never advertise a disk in the app.
// The SDK's FIFO copies complete words, so round all buffers up to 4 bytes.
static uint8_t device[20] __attribute__((aligned(4)))={
    18,1,0,2,0,0,0,USB_MAX_EP0_SIZE,0x3c,0x2e,0x60,0x57,0,3,1,2,3,1
};
static uint8_t config[20] __attribute__((aligned(4)))={
    9,2,18,0,1,1,0,0xc0,1, 9,4,0,0,0,0xff,0x53,1,0
};
static uint8_t product[32] __attribute__((aligned(4)))={
    24,3,'S',0,'o',0,'l',0,'i',0,'s',0,' ',0,'3',0,' ',0,'U',0,'S',0,'B',0
};
static usbd_desc_t *dev_desc(void){static usbd_desc_t d={18,device};return &d;}
static usbd_desc_t *cfg_desc(void){static usbd_desc_t d={18,config};return &d;}
static usbd_desc_t *name_desc(void){static usbd_desc_t d={24,product};return &d;}
static usbd_desc_t *none(void){return NULL;}

#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
#include "port_sample.h"
#include "receiver_relay.inc"
#endif
static usb_sts_type usb_clear(void *ctx){
    (void)ctx;
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
    rx_stop(RX_USB);
#endif
    upgrade_clear(&link);
    return USB_OK;
}
static usb_sts_type usb_event(void *ctx,usbd_event_type e){
    if(e==USBD_RESET_EVENT || e==USBD_DISCONNECT_EVNET || e==USBD_SUSPEND_EVENT)
        usb_clear(ctx);
    return USB_OK;
}
static usb_sts_type usb_setup(void *ctx,usb_setup_type *q){
    usbd_core_type *dev=ctx;
    static uint8_t reply[12] __attribute__((aligned(4)))={'S','O','L','I','S','3',1,0};
    static uint32_t zero;
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
    if(rx_box==RX_FILL)rx_box=RX_FREE;
#endif
    if(dev->conn_state==USB_CONN_STATE_CONFIGURED && attached){
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
        if(q->bmRequestType==0xc0 && q->bRequest==0x5a && q->wValue==0x3244 &&
           q->wIndex<=LA_PAGES && q->wLength==36 && solis_dev_ready && !rx_state){
            usbd_ctrl_send(dev,bt_la_debug(q->wIndex),36);return USB_OK;
        }
        if(q->wValue==0x4253 && !q->wIndex && q->wLength==48){
            if(q->bmRequestType==0xc0 && q->bRequest==0x58){
                rx_query(dev);return USB_OK;
            }
            if(q->bmRequestType==0x40 && q->bRequest==0x59 && rx_box==RX_FREE &&
               rx_allow && !link.requested && rx_fresh){
                rx_box=RX_FILL;
                usbd_ctrl_recv(dev,rx_input.b,48);return USB_OK;
            }
        }
#endif
        if(q->bmRequestType==0x81 && !q->wIndex && !q->wValue &&
           ((q->bRequest==10 && q->wLength==1) || (q->bRequest==0 && q->wLength==2))){
            usbd_ctrl_send(dev,(uint8_t*)&zero,q->wLength);
            return USB_OK;
        }
        if(q->bmRequestType==1 && q->bRequest==11 && !q->wIndex && !q->wValue && !q->wLength)
            return USB_OK; // SDK interface dispatcher sends status
        if(q->bmRequestType==0xc0 && q->bRequest==0x51 && q->wValue==0x534c &&
           !q->wIndex && q->wLength==sizeof reply){
            uint16_t t=upgrade_probe(&link,sample_time);
#ifdef SOLIS_DEV_SLOT
            reply[6]=2+SOLIS_DEV_SLOT;
#endif
            reply[7]=t!=0;
            reply[8]=t;
            reply[9]=t>>8;
            reply[10]=1; // temporary awake command supported
            reply[11]=awake_minutes;
            usbd_ctrl_send(dev,reply,sizeof reply);
            return USB_OK;
        }
        if(q->bmRequestType==0x40 && q->bRequest==0x53 && q->wValue==0x4157 &&
           !q->wLength && q->wIndex<=AWAKE_MAX_MINUTES && !link.requested){
            awake_command=((awake_command+256u)&~255u) | q->wIndex;
            usbd_ctrl_send_status(dev);
            return USB_OK;
        }
#ifdef SOLIS_DEV_SLOT
        if(q->bmRequestType==0xc0 && q->bRequest==0x56 && q->wValue==0x3244 &&
           q->wIndex<STARTUP_PAGES && q->wLength==STARTUP_BYTES){
            usbd_ctrl_send(dev,startup_page(q->wIndex),STARTUP_BYTES);
            return USB_OK;
        }
#ifdef SOLIS_SERVICES
        // Read-only snapshots. Never access the I2C bus from EP0.
        if(q->bmRequestType==0xc0 && q->bRequest==0x57 && q->wValue==0x3244 &&
           q->wIndex<SW_DIAG_PAGES && q->wLength==64 && solis_dev_ready){
            usbd_ctrl_send(dev,sw1_snapshot(q->wIndex),64);
            return USB_OK;
        }
#endif
        // Read-only identifier of the signed image currently executing.
        if(q->bmRequestType==0xc0 && q->bRequest==0x55 && q->wValue==0x3244 &&
           !q->wIndex && q->wLength==32 && solis_dev_ready){
            usbd_ctrl_send(dev,(uint8_t*)slot_base(SOLIS_DEV_SLOT),32);
            return USB_OK;
        }
        if(q->bmRequestType==0x40 && q->bRequest==0x54 && q->wValue==0x3244 &&
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
           !rx_state &&
#endif
#else
        if(q->bmRequestType==0x40 && q->bRequest==0x52 && q->wValue==0x4950 &&
#endif
           !q->wLength && upgrade_accept(&link,q->wIndex,sample_time)){
#ifdef SOLIS_DEV_SLOT
            request_tick=sample_time;
#endif
            usbd_ctrl_send_status(dev);
            return USB_OK;
        }
    }
    usbd_ctrl_unsupport(dev);
    return USB_FAIL;
}
static usbd_class_handler control={
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
    .ept0_rx_handler=rx_received,
#endif
    .init_handler=usb_clear,.clear_handler=usb_clear,.setup_handler=usb_setup,.event_handler=usb_event
};
void solis_usb_init(void){
    // Retain the board's language, manufacturer and silicon serial callbacks.
#ifdef SOLIS_DEV_SLOT
    // Distinguish BL2 apps from the legacy pd300 tool (bcdDevice 0300).
    device[12]=1;
    config[16]=2;
#endif
    descriptors=cdc_msc_desc_handler;
    descriptors.get_device_descriptor=dev_desc;
    descriptors.get_device_configuration=cfg_desc;
    descriptors.get_device_product_string=name_desc;
    descriptors.get_device_config_string=name_desc;
    descriptors.get_device_interface_string=name_desc;
    descriptors.get_device_qualifier=none;
    descriptors.get_device_other_speed=none;
    usbd_init(&otg_core_struct,USB_FULL_SPEED_CORE_ID,USB_ID,&control,&descriptors);
    usb_disconnect(otg_core_struct.usb_reg);
}

#ifndef SOLIS_DEV_SLOT
static lv_obj_t *notice;
static uint32_t started;
static bool cancelled;
static void stop_countdown(lv_event_t *e){(void)e;cancelled=true;}

#endif
// Called by the GUI task every 50 ms, including while the display is off.
void solis_usb_poll(bool can_attach,bool idle){
    // USB leases, request expiry and the cancel window are in real milliseconds.
    _Static_assert(configTICK_RATE_HZ == 1000, "USB timing requires millisecond ticks");
    sample_time=xTaskGetTickCount();
    bool enabled=usb_upgrade_enabled(g_sys_config.reserved_bri[0]);
#ifndef SOLIS_DEV_SLOT
    enabled=enabled && can_attach;
#else
    (void)can_attach;
#endif
    if(enabled!=attached){
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
        rx_abort(RX_USB);
#endif
        attached=enabled;
        link.ready=false;
        upgrade_clear(&link);
        if(enabled)usb_connect(otg_core_struct.usb_reg);
        else usb_disconnect(otg_core_struct.usb_reg);
    }
    static uint32_t handled,last_activity;
    uint32_t command=awake_command;
    if(!attached || handled!=command){
        handled=command;
        awake_set(&lease,attached ? command&255u : 0,sample_time);
        last_activity=sample_time-1000u;
    }
    awake_minutes=awake_left(&lease,sample_time);
    if(awake_minutes && sample_time-last_activity>=1000u){
        sleep_ctrl_on_activity();
        last_activity=sample_time;
    }
#ifdef SOLIS_DEV_SLOT
    // Only ownership of the journal/USB transaction can exclude a second writer.
    bool ready=attached && solis_dev_ready;
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
    if(rx_gui(ready))ready=false;
    startup_restart_status(solis_restart_state, (!idle?1u:0u) |
        (sleep_ctrl_get_state()!=SLEEP_STATE_AWAKE?2u:0u) | (!solis_dev_ready?4u:0u) |
        (!attached?8u:0u) | (link.requested?16u:0u));
#else
    (void)idle;
#endif
    link.ready=ready && !link.requested;
    if(!ready){upgrade_clear(&link);return;}
    if(!link.requested)return;
    // Let EP0 complete its status stage before disconnecting.
    if(sample_time-request_tick<60 || log_device_busy())return;
#else
    bool ready=attached && idle && sleep_ctrl_get_state()==SLEEP_STATE_AWAKE;
    if(!ready || cancelled || !link.requested){
        if(notice){
            lv_obj_del(notice);
            notice=NULL;
        }
        if(!ready || cancelled)upgrade_clear(&link);
        cancelled=false;
        link.ready=ready;
        if(!ready)link.token=0;
        return;
    }
    link.ready=false;
    if(!notice){
        sleep_ctrl_on_activity();
        started=sample_time;
        notice=lv_btn_create(lv_layer_top());
        lv_obj_set_size(notice,454,70);
        lv_obj_center(notice);
        lv_obj_set_style_bg_color(notice,sol(WARN),0);
        lv_obj_add_event_cb(notice,stop_countdown,LV_EVENT_PRESSED,NULL);
        lv_obj_t *label=lv_label_create(notice);
        lv_obj_set_style_text_font(label,&lv_font_montserrat_16,0);
        lv_obj_set_style_text_color(label,sol(WHITE),0);
        lv_obj_center(label);
    }
    uint32_t ms=sample_time-started;
    if(ms<3000){
        lv_label_set_text_fmt(lv_obj_get_child(notice,0),"USB IAP   %d s    /    Tap to cancel",3-(int)(ms/1000));
        return;
    }
#endif
    attached=false;
    usb_disconnect(otg_core_struct.usb_reg);
    sys_config_flush_now();
    firmware_upgrade_trigger();
#ifdef SOLIS_DEV_SLOT
    // Only reached if the journal request failed.
    upgrade_clear(&link);
#endif
}
#endif
