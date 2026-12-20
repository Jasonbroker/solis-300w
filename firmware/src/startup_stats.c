#if defined(SOLIS_DEV_SLOT) && !defined(SOLIS_SIM)
#include "startup_stats.h"
#include "at32f435_437_board.h"
#include "i2c_application.h"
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

// Pages 9..11 contain the first timeout *before* the library resets the bus.
// Single writer per controller. No transaction data, pointers or register writes.
// A wait can be preempted, so durations are wall cycles, not exclusive CPU time.
enum { WINDOW_MS=10000, WORDS=STARTUP_BYTES/4 };
static volatile uint32_t buses[3][WORDS], gui[WORDS];
static uint32_t gui_start;

static unsigned irq_state(unsigned n)
{
    unsigned bit=1u<<(n%32);
    return !!(NVIC->ISER[n/32]&bit) | (!!(NVIC->ISPR[n/32]&bit)<<1);
}

extern i2c_status_type __real_i2c_wait_end(i2c_handle_type *,uint32_t);
i2c_status_type __wrap_i2c_wait_end(i2c_handle_type *h,uint32_t timeout)
{
    uint32_t start=DWT->CYCCNT;
    i2c_status_type result=__real_i2c_wait_end(h,timeout);
    uint32_t elapsed=DWT->CYCCNT-start;
    uint32_t now=xTaskGetTickCount();
    if(now>=pdMS_TO_TICKS(WINDOW_MS))return result;
    i2c_type *port=h->i2cx;
    unsigned i=port==I2C1?0:port==I2C2?1:2;
    volatile uint32_t *p=buses[i];
    p[0]++;
    p[3]+=elapsed;
    if(elapsed>p[4])p[4]=elapsed;
    if(result==I2C_ERR_TIMEOUT){
        p[1]++;
        if(!p[5]){
            bool rx=h->mode==I2C_DMA_MA_RX;
            dma_channel_type *ch=rx?h->dma_rx_channel:h->dma_tx_channel;
            p[6]=port->sts;
            p[7]=port->ctrl1;
            p[8]=port->ctrl2;
            p[9]=((uint32_t)h->pcount<<16)|(h->mode<<8)|h->error_code;
            p[10]=ch->ctrl;
            p[11]=ch->dtcnt;
            p[12]=(i==2?DMA2:DMA1)->sts;
            unsigned evt=i==0?I2C1_EVT_IRQn:i==1?I2C2_EVT_IRQn:I2C3_EVT_IRQn;
            unsigned dma=i==0?DMA1_Channel6_IRQn:i==1?DMA1_Channel4_IRQn:DMA2_Channel1_IRQn;
            p[13]=irq_state(evt)|(irq_state(evt+1)<<2)|(irq_state(dma+rx)<<4)
                 |(__get_PRIMASK()<<8)|(__get_BASEPRI()<<16);
            uint32_t pins=i==1?GPIOA->idt:GPIOB->idt;
            p[14]=i==0?(pins>>6)&3:i==1?pins&3:((pins>>13)&1)|((pins>>3)&2);
            p[15]=elapsed;
            p[5]=now+1;
        }
    }else if(result!=I2C_OK)p[2]++;
    return result;
}

void startup_gui_begin(void){gui_start=DWT->CYCCNT;}
// Spare words on page 12. Unlike GUI timing, these counters cover the
// entire run. INA owns 5..10 and 13, the display task owns 11..12.
void startup_ina_sample(uint32_t now,bool valid)
{
    if(!valid){gui[10]++;return;}
    if(gui[5]){
        uint32_t dt=now-gui[6];
        if(dt>gui[7])gui[7]=dt;
        if(dt>pdMS_TO_TICKS(500))gui[8]++;
        if(dt>pdMS_TO_TICKS(3000))gui[13]++;
    }
    gui[6]=now;
    gui[5]++;
}
void startup_ina_error(void){gui[9]++;}
void startup_ina_display(bool held){gui[held?11:12]++;}

void startup_gui_end(void)
{
    uint32_t delta=DWT->CYCCNT-gui_start;
    uint32_t now=xTaskGetTickCount();
    if(now>=pdMS_TO_TICKS(WINDOW_MS))return;
    gui[0]++;
    gui[1]+=delta;
    if(delta>gui[2])gui[2]=delta;
    gui[3]=now;
    gui[4]=WINDOW_MS;
}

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
    }else if(page>=STAMP_PAGES){
        unsigned i=page-STAMP_PAGES;
        volatile uint32_t *src=i==3?gui:buses[i];
        for(unsigned j=0;j<WORDS;j++)reply[j]=src[j];
        if(i==3)reply[15]=0x31414e49; // INA1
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
