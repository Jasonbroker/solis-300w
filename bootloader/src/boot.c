#include "unified.h"
#include "input.h"
#include "loader.h"
#include "screen.h"
#include "at32f435_437_board.h"
#include "at32f435_437_clock.h"
#include "spi_flash.h"
#include <string.h>

static int writable=-1;
const uint8_t *slot_data(unsigned slot){
    return (const uint8_t *)(uintptr_t)slot_base(slot);
}
void slot_guard(unsigned target){
    writable=target<2?(int)target:-1;
}
bool slot_write(unsigned slot,uint32_t offset,const uint8_t *frame){
    if(slot!=1 || (int)slot!=writable || offset%FRAME || offset>SLOT_LEN-FRAME)
        return false;
    // Same device ID field used by the SDK. Do not assume the sector size
    // from a comment in the old application.
    uint32_t code=(*(volatile const uint32_t *)DEBUG_BASE>>12)&7u;
    if(code<2 || code>4)return false;
    uint32_t sector=1024u<<(code-2);
    uint32_t addr=slot_base(slot)+offset;
    bool ok=true;
    flash_unlock();
    if(offset%sector==0)ok=flash_sector_erase(addr)==FLASH_OPERATE_DONE;
    for(unsigned i=0;ok && i<FRAME;i+=4){
        uint32_t w;
        memcpy(&w,frame+i,sizeof w);
        if(w!=UINT32_MAX)ok=flash_word_program(addr+i,w)==FLASH_OPERATE_DONE;
    }
    flash_lock();
    return ok && !memcmp(slot_data(slot)+offset,frame,FRAME);
}

__attribute__((noinline,noreturn)) static void start(unsigned slot){
    const uint32_t *v=(const uint32_t *)(slot_data(slot)+HEADER);
    __disable_irq();
    SysTick->CTRL=0;
    SysTick->LOAD=SysTick->VAL=0;
    __set_BASEPRI(0);
    __set_FAULTMASK(0);
    for(unsigned i=0;i<8;i++){
        NVIC->ICER[i]=~0u;
        NVIC->ICPR[i]=~0u;
    }
    SCB->ICSR=SCB_ICSR_PENDSTCLR_Msk|SCB_ICSR_PENDSVCLR_Msk;
    SCB->VTOR=(uint32_t)v;
    __DSB();
    __ISB();
    // Never let a compiler-generated epilogue touch the new stack.
    __asm volatile("msr msp,%0\nmsr control,%2\nisb\ncpsie i\nbx %1"
                   : : "r"(v[0]),"r"(v[1]),"r"(0u) : "memory");
    __builtin_unreachable();
}

_Noreturn static void stop(enum boot_message why){
    splash_status(why);
    menu_run(why==AUTH_ERROR?AUTH_DENIED:why==MEDIA_ERROR?STORAGE_FAULT:NO_BOOT);
}
_Noreturn static void receive(boot_state s,bool manual,bool first){
    slot_guard(first?0:s.slot^1);
    usb_receive(s,manual,first);
    NVIC_SystemReset();
    for(;;){}
}
int main(void){
    SCB->VTOR=0x08002000u;
    u_capture();
    observed_reset=CRM->ctrlsts;
    bool forced=cold_hold();
    wk_system_clock_config();
    if(forced){
        SysTick_Config(system_core_clock/1000u);
        __enable_irq();
        panel_begin();
        menu_run(EARLY_HOLD);
    }
    bool manual=boot_animation();
    if(manual)menu_run(SPLASH_HOLD);
    splash_status(manual?OPEN_USB:VALIDATING);
    if(app_uid_verify_check())stop(AUTH_ERROR);
    spi_flash_init();
    boot_state s={0};
    int slot=-1;
    if(!state_load(&s)){
        // Unknown storage may boot a signed A but cannot grant write access.
        if(manual)stop(MEDIA_ERROR);
        if(image_valid(0))slot=0;
    }else{
        // A transfer in progress is never silently resumed after a reset.
        if(s.phase==REQUEST || (manual && s.phase==STABLE)){
            if(!image_valid(s.slot))stop(NO_IMAGE);
            if(!state_save(&s,TRANSFER,s.slot))stop(MEDIA_ERROR);
            receive(s,manual,false);
        }
        slot=choose_image(&s);
    }
    if(slot>=0){
        splash_status(slot?START_B:START_A);
        delay_ms(180);
        panel_release();
        if(s.phase==TRIAL && (unsigned)slot!=s.slot){
            // Arm before the jump so a crash before main() can roll back.
            wdt_register_write_enable(TRUE);
            wdt_divider_set(WDT_CLK_DIV_256);
            wdt_reload_value_set(1250);
            wdt_counter_reload();
            wdt_enable();
        }
        u_handoff();
        start((unsigned)slot);
    }
    stop(NO_IMAGE);
}
