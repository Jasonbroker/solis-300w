// Opt-in P02 child only. P02 configures the V7 PLL before starting the child.
// Do not reset CRM or switch away from the running PLL on this path.
#include "at32f435_437_board.h"
#include "loader.h"

#if defined(BL2_ENTRY_B)
#define CHILD_VECTOR (SLOT_B+HEADER)
#elif defined(SOLIS_DEV_SLOT)
#define CHILD_VECTOR (slot_base(SOLIS_DEV_SLOT)+HEADER)
#else
#error Clock inheritance is only for an application entered through Solis BL2
#endif

void __wrap_SystemInit(void){
    SCB->CPACR|=0x00f00000u;
    SCB->VTOR=CHILD_VECTOR;
    __DSB();
    __ISB();
}

void __wrap_wk_system_clock_config(void){
    crm_clocks_freq_type c;
    if(crm_sysclk_switch_status_get()!=CRM_SCLK_PLL ||
       crm_flag_get(CRM_PLL_STABLE_FLAG)!=SET || !CRM->pllcfg_bit.pllms ||
       CRM->pllcfg_bit.pllfr>=6)goto fail;
    system_core_clock_update();
    crm_clocks_freq_get(&c);
    if(system_core_clock==288000000 && c.ahb_freq==288000000 &&
       c.apb1_freq==144000000 && c.apb2_freq==144000000)return;
fail:
    // Fail closed on a different clock tree. A trial has the BL2 watchdog.
    for(;;)__WFI();
}
