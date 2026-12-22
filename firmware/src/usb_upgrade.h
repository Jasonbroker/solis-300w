#pragma once
#include <stdbool.h>
#include <stdint.h>

// Preserve the six calibration bits. Erased bytes and invalid ranges are OFF.
static inline bool usb_upgrade_enabled(uint8_t slot){
    return (slot & 0xc0)==0xc0 && ((slot>>3)&7)<7 && (slot&7)<7;
}
static inline uint8_t display_slot(unsigned blue,unsigned green,bool usb){
    return (usb ? 0xc0 : 0x80) | (blue<<3) | green;
}

// EP0 interrupt -> UI task. No flash, power or LVGL calls inside the IRQ.
typedef struct {
    volatile bool ready,requested;
    volatile uint16_t token;
    uint16_t sequence;
    uint32_t issued;
} upgrade_link_t;

static inline void upgrade_clear(upgrade_link_t *s){
    s->token=0;
    s->requested=false;
}
static inline uint16_t upgrade_probe(upgrade_link_t *s,uint32_t now){
    if(!s->ready || s->requested)return 0;
    s->issued=now;
    if(++s->sequence==0)++s->sequence;
    s->token=s->sequence;
    return s->token;
}
static inline bool upgrade_accept(upgrade_link_t *s,uint16_t token,uint32_t now){
    bool ok=s->ready && token && token==s->token && now-s->issued<=2000;
    s->token=0;
    if(ok)s->requested=true;
    return ok;
}

// Volatile lease only. Never change screen/sleep settings in flash.
enum { AWAKE_MAX_MINUTES=60 };
typedef struct { uint32_t since,duration; } awake_lease_t;
static inline bool awake_set(awake_lease_t *lease,unsigned minutes,uint32_t now){
    if(minutes>AWAKE_MAX_MINUTES)return false;
    lease->since=now;
    lease->duration=minutes*60000u;
    return true;
}
static inline unsigned awake_left(awake_lease_t *lease,uint32_t now){
    uint32_t elapsed=now-lease->since;
    if(elapsed>=lease->duration){lease->duration=0;return 0;}
    return (lease->duration-elapsed+59999u)/60000u;
}
void solis_usb_init(void);
void solis_usb_poll(bool can_attach,bool idle);

typedef enum {
    REBOOT_PENDING, REBOOT_IDLE, REBOOT_DC, REBOOT_MPPT, REBOOT_POWER_OFF,
    REBOOT_USB1, REBOOT_USB2, REBOOT_USB3, REBOOT_XT30
} restart_state_t;

// Keep the XT30 reason for telemetry, even when it powers the board.
static inline restart_state_t restart_state(bool dc,bool mppt,bool poweroff,
                                            const uint8_t plug[4],uint8_t usb3_dir){
    if(poweroff)return REBOOT_POWER_OFF;
    if(dc)return REBOOT_DC;
    if(mppt)return REBOOT_MPPT;
    if(plug[0])return REBOOT_USB1;
    if(plug[1])return REBOOT_USB2;
    if(usb3_dir==0 || (plug[2] && usb3_dir!=1))return REBOOT_USB3;
    if(plug[3])return REBOOT_XT30;
    return REBOOT_IDLE;
}
// XT30 is a possible supply in either metering mode. Other interlocks
// take precedence in restart_state. The factory upgrade path is unchanged.
static inline bool upgrade_idle(restart_state_t state,bool internal){
    (void)internal; // retained for the archived v0.2.2 control build
#ifdef SOLIS_DEV_SLOT
    if(state==REBOOT_XT30)return true;
#endif
    return state==REBOOT_IDLE;
}
extern restart_state_t solis_restart_state;
#ifdef SOLIS_DEV_SLOT
extern bool solis_dev_ready;
#ifdef SOLIS_SERVICES
bool boot_storage_busy(void);
bool receiver_active(void);
void receiver_service(void);
#endif
#elif defined(SOLIS_SERVICES)
// Factory USB IAP has no signed receiver relay. Keep the I2C owner polling.
static inline bool receiver_active(void){return false;}
static inline void receiver_service(void){}
#endif
