#include "loader.h"
#ifdef BL2_PROBE
#include "probe.h"
#endif
#include "at32f435_437_board.h"
#include "at32f435_437_clock.h"
#include "spi_flash.h"
#include <string.h>

static int writable=-1;
const uint8_t *slot_data(unsigned slot){
    return (const uint8_t *)(uintptr_t)slot_base(slot);
}
#ifndef BL2_PROBE
bool slot_write(unsigned slot,uint32_t offset,const uint8_t *frame){
    if(slot>1 || (int)slot!=writable || offset%FRAME || offset>SLOT_LEN-FRAME)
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

static void start(unsigned slot){
    const uint32_t *v=(const uint32_t *)(slot_data(slot)+HEADER);
    __disable_irq();
    SysTick->CTRL=0;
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
#endif
int main(void){
    SCB->VTOR=BL2_BASE;
    wk_system_clock_config();
#ifdef BL2_PROBE
    probe_run();
#else
    if(app_uid_verify_check())for(;;)__WFI();
    spi_flash_init();
    boot_state s;
    if(!state_load(&s)){
        // An unreadable journal cannot authorise an update.
        if(image_valid(0))start(0);
        for(;;)__WFI();
    }
    // Consume the request before enumerating. On a power cut the next boot
    // sees TRANSFER and returns to the previous image without a second session.
    if(s.phase==REQUEST && image_valid(s.slot) && state_save(&s,TRANSFER,s.slot)){
        writable=(int)(s.slot^1);
        usb_receive(s);
        NVIC_SystemReset();
    }
    int slot=choose_image(&s);
    if(slot>=0){
        if(s.phase==TRIAL && (unsigned)slot!=s.slot){
            // Arm before the jump so a crash before main() can roll back.
            wdt_register_write_enable(TRUE);
            wdt_divider_set(WDT_CLK_DIV_256);
            wdt_reload_value_set(1250);
            wdt_counter_reload();
            wdt_enable();
        }
        start((unsigned)slot);
    }
    for(;;)__WFI();
#endif
}
