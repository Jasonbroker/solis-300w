#if defined(SOLIS_DEV_SLOT) && !defined(SOLIS_SIM)
#include "startup_stats.h"
#include "at32f435_437_board.h"
#include "FreeRTOS.h"
#include "task.h"
#include "lvgl.h"

// DWT and SysTick share HCLK. Compare both with the independent 32.768 kHz
// LEXT counter, including intervals where FreeRTOS scheduling is suspended.
typedef struct {
    uint32_t cycles, lv, rtc, tick_plus_one;
} stamp;
static volatile stamp logbook[STARTUP_COUNT];
static uint32_t reference;
// The first four passes share I2C2 with the pack before its first SBS poll.
// Preserve the return codes without an extra transaction or any retries.
static volatile uint32_t sw1_init, passes, codes[4];
void startup_sw1(enum sw1_step step, uint8_t result)
{
    if(step==SW1_INIT){sw1_init=result;return;}
    unsigned i=passes;
    if(i>=4)return;
    codes[i]|=(uint32_t)result << (8*(step-SW1_PORT));
    if(step==SW1_STATUS)passes=i+1;
}

_Static_assert(4*sizeof(stamp)==STARTUP_BYTES && STARTUP_COUNT%4==0,"startup pages");

bool startup_pending(enum startup_event event)
{
    return !logbook[event].tick_plus_one;
}

void startup_mark(enum startup_event event)
{
    volatile stamp *s=&logbook[event];
    if(s->tick_plus_one)return;

    // Only a handful of register reads. Never wait for the RTC or write it.
    taskENTER_CRITICAL();
    uint32_t cycles=DWT->CYCCNT;
    uint32_t sub=ERTC->sbs;
    uint32_t sec=ERTC->time & 0x7f;
    (void)ERTC->date; // release the calendar shadow latch
    uint32_t tick=xTaskGetTickCount();
    uint32_t lv=lv_tick_get();
    taskEXIT_CRITICAL();

    s->cycles=cycles;
    s->lv=lv;
    s->rtc=(sec<<16)|sub;
    s->tick_plus_one=tick+1; // commit last, tick 0 is valid
}

void startup_begin(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk; // do not reset the shared counter
    reference=CRM->bpdc_bit.ertcen && CRM->bpdc_bit.lextstbl &&
              CRM->bpdc_bit.ertcsel==CRM_ERTC_CLOCK_LEXT &&
              ERTC->div_bit.diva==127 && ERTC->div_bit.divb==255;
    startup_mark(START_SCHED);
}

// USB IRQ. Only fixed-size, aligned snapshots. No RTOS or bus calls here.
uint8_t *startup_page(unsigned page)
{
    static uint32_t reply[STARTUP_BYTES/4];
    if(page>=STARTUP_PAGES)return NULL;
    if(page==0){
        reply[0]=0x31545353; // SST1
        reply[1]=SOLIS_DEV_SLOT;
        reply[2]=system_core_clock;
        reply[3]=SysTick->LOAD;
        reply[4]=TMR2->div;
        reply[5]=TMR2->pr;
        reply[6]=reference;
        reply[7]=DWT->CYCCNT;
        reply[8]=STARTUP_PAGES;
        reply[9]=sw1_init;
        reply[10]=passes;
        for(unsigned i=0;i<4;i++)reply[11+i]=i<passes?codes[i]:0;
        reply[15]=0;
    }else{
        for(unsigned i=0;i<4;i++){
            const volatile stamp *s=&logbook[4*(page-1)+i];
            uint32_t *out=reply+4*i;
            out[3]=s->tick_plus_one;
            out[0]=out[3]?s->cycles:0;
            out[1]=out[3]?s->lv:0;
            out[2]=out[3]?s->rtc:0;
        }
    }
    return (uint8_t *)reply;
}
#endif
