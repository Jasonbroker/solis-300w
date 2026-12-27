#if (defined(SOLIS_DEV_SLOT) || defined(SOLIS_SERVICES)) && !defined(SOLIS_SIM)
#include "startup_stats.h"
#include "at32f435_437_board.h"
#include "i2c_application.h"
#ifdef SOLIS_BQ_DEADLINE
#include "bq_deadline.h"
#endif
#include "FreeRTOS.h"
#include "task.h"
#include "lvgl.h"
#ifdef SOLIS_BUS_PROFILE
void bus_capture(i2c_handle_type *h);
void bus_received(i2c_handle_type *h,i2c_status_type result);
#endif
#ifdef SOLIS_SW1_TRACE
void sw_trace_capture(i2c_handle_type *h);
void sw_trace_result(i2c_handle_type *h,i2c_status_type result);
#endif

// DWT and SysTick share HCLK. Compare both with the independent 32.768 kHz
// LEXT counter, including intervals where FreeRTOS scheduling is suspended.
typedef struct {
    uint32_t cycles, lv, rtc, tick_plus_one;
} stamp;
static volatile stamp logbook[STARTUP_COUNT];
static uint32_t reference;
#if defined(SOLIS_DEV_SLOT) && defined(SOLIS_SERVICES)
// SST1 word 15, formerly zero. One writer, IRQ reads a single aligned word.
// Each nibble holds PH2 mode[1:0], output latch and input level. No RPM.
static volatile uint32_t fan_trace;
void startup_fan_sample(enum fan_sample phase)
{
    __DSB();
    uint32_t bits=((GPIOH->cfgr>>4)&3u) | (GPIOH->odt&4u) | ((GPIOH->idt&4u)<<1);
    fan_trace=0xfa200000u | ((phase+1u)<<16) |
              (fan_trace & 0xffffu) | (bits<<(4*phase));
}
#endif
// The first four passes share I2C2 with the pack before its first SBS poll.
// Preserve the return codes without an extra transaction or any retries.
static volatile uint32_t sw1_init, passes, codes[4];
#if defined(SOLIS_SW1_SAMPLE) || defined(SOLIS_SCHEDULED)
void sw_sample_rx(i2c_handle_type *h, i2c_status_type result);
#endif
#ifdef SOLIS_SW1_COMPLETION
bool sw_completed_read(i2c_handle_type *h);
#endif

// Pages 9..11 contain the first timeout *before* the library resets the bus.
// Single writer per controller. No transaction data, pointers or register writes.
// A wait can be preempted, so durations are wall cycles, not exclusive CPU time.
enum { WINDOW_MS=10000, WORDS=STARTUP_BYTES/4 };
static volatile uint32_t buses[3][WORDS], gui[WORDS];
// Pages 13,14: only SW6306 master reads. IRQ owns 0..11, task owns 12..15.
static volatile uint32_t sw_rx[2][WORDS];
static uint32_t gui_start;

static volatile uint32_t *sw_report(i2c_handle_type *h)
{
    if(h->mode!=I2C_DMA_MA_RX || (h->i2cx->ctrl2 & 0x3ffu)!=0x78u)return NULL;
    return h->i2cx==I2C2?sw_rx[0]:h->i2cx==I2C3?sw_rx[1]:NULL;
}

// Capture the cause before the SDK acknowledges it and collapses it to 19.
// No bus access, flag clearing, RTOS calls or transfer completion in this hook.
extern void __real_i2c_err_irq_handler(i2c_handle_type *);
void __wrap_i2c_err_irq_handler(i2c_handle_type *h)
{
    uint32_t sts=h->i2cx->sts;
    volatile uint32_t *p=sw_report(h);
    if(p){
        if(!p[0]){
            p[1]=sts;
            p[2]=h->i2cx->ctrl2;
            p[3]=h->i2cx->clkctrl;
            p[4]=((uint32_t)h->pcount<<16)|h->dma_rx_channel->dtcnt;
            p[5]=h->i2cx==I2C2?GPIOA->idt&3:((GPIOB->idt>>13)&1)|((GPIOB->idt>>3)&2);
        }
        for(unsigned i=0;i<6;i++)if(sts & (I2C_BUSERR_FLAG<<i))p[6+i]++;
        p[0]++;
    }
    __real_i2c_err_irq_handler(h);
}

static unsigned irq_state(unsigned n)
{
    unsigned bit=1u<<(n%32);
    return !!(NVIC->ISER[n/32]&bit) | (!!(NVIC->ISPR[n/32]&bit)<<1);
}

extern i2c_status_type __real_i2c_wait_end(i2c_handle_type *,uint32_t);
// A failed SW6306 receive can have no STOP after the final DMA byte. The
// SDK then spins through 0x100000 polls although the IRQ already failed it.
// Keep the full poll budget for healthy, partial, NACK and non-SW transfers.
// On two consecutive failed checks, return the same timeout to the stock
// cleanup path. Never consume the bytes or retry a command here.
static i2c_status_type wait_sw_rx(i2c_handle_type *h,uint32_t timeout,volatile uint32_t *p)
{
    bool failed=false;
    for(;;){
        uint32_t slice=timeout<0x3fffu?timeout:0x3fffu;
        i2c_status_type r=__real_i2c_wait_end(h,slice);
        if(r!=I2C_ERR_TIMEOUT || timeout==slice)return r;
        timeout-=slice+1;
        uint32_t sts=h->i2cx->sts;
        bool stuck=h->error_code==I2C_ERR_INTERRUPT && !h->pcount &&
            !h->dma_rx_channel->dtcnt &&
            (sts & (I2C_BUSYF_FLAG|I2C_STOPF_FLAG|I2C_ACKFAIL_FLAG))==I2C_BUSYF_FLAG;
        if(stuck && failed){
#ifdef SOLIS_SW1_PROBE
            if(h->i2cx==I2C2)sw1_probe_timeout(0,GPIOA->idt&3);
            else sw1_probe_timeout(1,((GPIOB->idt>>13)&1)|((GPIOB->idt>>3)&2));
#endif
            p[15]++;
            return I2C_ERR_TIMEOUT;
        }
        failed=stuck;
    }
}

i2c_status_type __wrap_i2c_wait_end(i2c_handle_type *h,uint32_t timeout)
{
    uint32_t start=DWT->CYCCNT;
    volatile uint32_t *rx_log=sw_report(h);
#ifdef SOLIS_SW1_COMPLETION
    if(!rx_log && sw_completed_read(h))rx_log=sw_rx[h->i2cx==I2C3];
#endif
#ifdef SOLIS_SW1_TRACE
    if(rx_log)sw_trace_capture(h);
#elif defined(SOLIS_BUS_PROFILE)
    if(rx_log)bus_capture(h);
#endif
#ifdef SOLIS_V022_CONTROL
    // A control measurement must keep the full SDK wait, including ARLOST.
    i2c_status_type result=__real_i2c_wait_end(h,timeout);
#else
    i2c_status_type result;
#ifdef SOLIS_BQ_DEADLINE
    if(!solis_bq_wait_end(h,timeout,&result))
#endif
        result=rx_log?wait_sw_rx(h,timeout,rx_log):__real_i2c_wait_end(h,timeout);
#endif
#ifdef SOLIS_SW1_TRACE
    if(rx_log)sw_trace_result(h,result);
#elif defined(SOLIS_SW1_SAMPLE) || defined(SOLIS_SCHEDULED)
#ifdef SOLIS_SERVICES
    if(rx_log)sw_sample_rx(h,result);
#else
    if(rx_log==sw_rx[0])sw_sample_rx(h,result);
#endif
#ifdef SOLIS_BUS_PROFILE
    if(rx_log)bus_received(h,result);
#endif
#endif
    uint32_t elapsed=DWT->CYCCNT-start;
    if(rx_log)rx_log[result==I2C_OK?12:result==I2C_ERR_TIMEOUT?13:14]++;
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

#ifdef SOLIS_SERVICES
// Page 12 word 14, last GUI poll only. Not an upgrade token.
void startup_restart_status(unsigned state,unsigned flags){
    gui[14]=0x66000000u | (flags<<8) | state;
}
#endif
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
#ifdef SOLIS_SERVICES
    gui_profile_end(now,delta);
#endif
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
#ifdef SOLIS_SW1_TRACE
    if(event==SW1_ADC_BEGIN || event==SW1_ADC_END)sw_trace_adc(event==SW1_ADC_BEGIN);
#endif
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

#ifdef SOLIS_DEV_SLOT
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
#ifdef SOLIS_SERVICES
        reply[15]=fan_trace;
#else
        reply[15]=0;
#endif
    }else if(page>=STAMP_PAGES){
        unsigned i=page-STAMP_PAGES;
        const volatile uint32_t *src;
#if defined(SOLIS_SW1_PROBE) || defined(SOLIS_SW1_TRACE) || defined(SOLIS_SW1_SAMPLE) || defined(SOLIS_SCHEDULED)
        if(i>=6)src=sw1_probe_page(i-6);
        else
#endif
        src=i<3?buses[i]:i==3?gui:sw_rx[i-4];
        for(unsigned j=0;j<WORDS;j++)reply[j]=src[j];
#ifndef SOLIS_V022_CONTROL
        if(i==3)reply[15]=0x31414e49; // INA1
#endif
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
#endif
