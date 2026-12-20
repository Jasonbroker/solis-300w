// +46, opt-in Next BL build only. Observe existing SW6306 reads in the
// owning task. No extra bus transaction, no pin drive, no interrupt masking.
#include "startup_stats.h"
#include "at32f435_437_board.h"
#include "i2c_application.h"
#include "SW6306.h"
#include "i2c.h"
#include "FreeRTOS.h"
#include "task.h"

enum { ROUNDS=384, GROUPS=6, EDGES=12, WORDS=STARTUP_BYTES/4 };
// The first four settings only vary SCLL or SCLH. In the last pair the
// prescaler also changes, with SCLD adjusted for similar setup time.
static const uint32_t clocks[GROUPS]={
#ifdef SOLIS_SW1_GAP
    0x80504c4e, 0x80504c4e, 0x80504c4e, 0xf0302bef, 0xf0302bef, 0xf0302bef
#else
    0x80504c4e, 0x80504cef, 0x8050ef4e, 0x8050efef, 0xf0302bef, 0xf030efef
#endif
};
// Page 15: progress and ADC counts. Pages 16..17: per-group counts.
// Remaining pages: one success and one failure per timing, including USB2.
static volatile uint32_t stats[PROBE_PAGES][WORDS];
_Static_assert(PROBE_PAGES==3+2*(GROUPS+1) && EDGES+4==WORDS,"SW trace layout");
typedef struct {
    uint32_t edges[EDGES], gaps[EDGES], count, end, state;
    unsigned armed;
} capture;
static capture work[2]; // separate DMA owners can preempt one another
static unsigned adc_next;

#ifdef SOLIS_SW1_GAP
// Only the I2C2 SW6306 receiver. The SDK has already sent the register,
// waited for TDC, and prepared DMA. Keep the same repeated START and STOP.
extern void __real_i2c_transmit_set(i2c_type *,uint16_t,uint8_t,
                                    i2c_reload_stop_mode_type,i2c_start_mode_type);
void __wrap_i2c_transmit_set(i2c_type *port,uint16_t addr,uint8_t bytes,
                             i2c_reload_stop_mode_type mode,i2c_start_mode_type start)
{
    if(port==I2C2 && addr==0x78 && start==I2C_GEN_START_READ && bytes &&
       mode==I2C_AUTO_STOP_MODE && (port->sts & I2C_TDC_FLAG)){
        static const uint16_t us[GROUPS]={0,50,240,0,50,240};
        unsigned armed=work[0].armed;
        unsigned gap=armed ? us[armed-1] : 240;
        stats[0][9]=0x38344753; // SG48
        stats[0][10]++;
        if(armed)stats[2][12+(armed-1)/2]+=1u<<(((armed-1)&1)*16);
        if(gap){
            uint32_t begin=DWT->CYCCNT, cycles=gap*288u;
            // Interrupts stay enabled. A second bound covers a stopped DWT.
            for(unsigned i=0;i<12000 && DWT->CYCCNT-begin<cycles;i++){}
            uint32_t elapsed=DWT->CYCCNT-begin;
            if(elapsed<cycles || elapsed>cycles+288*20)stats[0][11]++;
            stats[0][12]++;
        }
    }
    __real_i2c_transmit_set(port,addr,bytes,mode,start);
}
#endif

const volatile uint32_t *sw1_probe_page(unsigned index)
{
    return stats[index];
}

static void clock_set(uint32_t clk)
{
    i2c_enable(I2C2,FALSE);
    I2C2->clkctrl=clk;
    i2c_enable(I2C2,TRUE);
}

uint8_t sw_trace_port(unsigned bus)
{
    SW6306_DeviceTypeDef *dev=bus ? &SW6306_Dev2 : &SW6306_Dev1;
    unsigned n=stats[0][bus];
    if(n>=ROUNDS || (!bus && stats[0][2]))return sw6306_read_port_status(dev);
#ifdef SOLIS_V022_CONTROL
    // Baseline for v0.2.2. Never reconfigure or re-enable either peripheral.
    stats[0][9]=0x32323056; // V022
    unsigned g=bus?GROUPS:0;
#else
    // Reversed blocks of eight, 64 samples per SW1 group. SW2 is passive.
    unsigned k=(n/8)%(2*GROUPS);
    unsigned g=bus?GROUPS:(k<GROUPS?k:2*GROUPS-1-k);
#endif
    volatile uint32_t *p=stats[1+g/4]+(g%4)*4;
    bool ok=dev->dev_addr==0x78 && (bus ? dev->i2c_read==I2C3_ReadBytes :
        dev->i2c_read==I2C2_ReadBytes && I2C2->clkctrl==clocks[0] &&
        (I2C2->ctrl1&1) && !(I2C2->sts&I2C_BUSYF_FLAG) && (GPIOA->idt&3)==3);
#ifdef SOLIS_SW1_GAP
    bool adjust=ok && !bus && clocks[g]!=clocks[0];
#else
    bool adjust=ok && g!=0 && g!=GROUPS;
#endif
    if(adjust)clock_set(clocks[g]);
    work[bus].armed=ok?g+1:0;
    uint8_t r=sw6306_read_port_status(dev);
    work[bus].armed=0;
    if(adjust && I2C2->clkctrl!=clocks[0]){
        // The driver returns after STOP or its own recovery. If either
        // fails, restore the idle configuration and suspend further trials.
        for(unsigned i=0;i<2048 && (I2C2->sts&I2C_BUSYF_FLAG);i++){}
        if(I2C2->sts&I2C_BUSYF_FLAG)stats[0][2]++;
        clock_set(clocks[0]);
    }
    p[!ok?3:r==I2C_OK?0:r==I2C_ERR_TIMEOUT?1:2]++;
    stats[0][bus]=n+1;
    return r;
}

// The SDK has already launched the repeated START and RX DMA. Sample
// inside its polling interval and keep the tail only. One word per edge:
// cycles from entry, DMA complete, SDA, SCL. Save sampling gaps as well:
// e.g. a preempted task can miss an entire bit. Do not clear any flags.
void sw_trace_capture(i2c_handle_type *h)
{
    unsigned bus=h->i2cx==I2C3;
    capture *w=&work[bus];
    if(!w->armed)return;
    w->count=0;
    if(h->psize!=2 || h->pcount!=2)return;
    volatile uint32_t *pins=bus?&GPIOB->idt:&GPIOA->idt;
    uint32_t start=DWT->CYCCNT, prev=0, gap=0, last=8;
    for(unsigned i=0;i<40000;i++){
        uint32_t raw=*pins;
        uint32_t level=bus?((raw>>13)&1)|((raw>>3)&2):raw&3;
        if(!h->dma_rx_channel->dtcnt)level|=4;
        uint32_t dt=DWT->CYCCNT-start;
        if(dt-prev>gap)gap=dt-prev;
        prev=dt;
        if(level!=last){
            unsigned at=w->count++%EDGES;
            w->edges[at]=(dt<<3)|level;
            w->gaps[at]=gap;
            gap=0;
            last=level;
        }
        // Both SDK fields are volatile. A handled STOP sets status to 1.
        if(h->status || h->error_code!=I2C_OK){
            w->end=dt;
            w->state=(h->status<<8)|h->error_code;
            if(gap>w->gaps[(w->count-1)%EDGES])w->gaps[(w->count-1)%EDGES]=gap;
            return;
        }
        if(dt>288*2200)break;
    }
    w->count=0; // fall through to the unchanged SDK wait even on DWT failure
}

void sw_trace_adc(bool begin)
{
    adc_next=begin?1:0;
    if(begin)stats[0][3]++;
    else stats[0][7]=xTaskGetTickCount();
}

void sw_trace_result(i2c_handle_type *h,i2c_status_type r)
{
    unsigned bus=h->i2cx==I2C3;
    // In the V7 ADC sequence (0,1,2,3,9,10) a failed read exits the
    // sequence. Channel 9 can be fresh even when the following read fails.
    if(!bus && adc_next && h->psize==2 && adc_next++==5){
        volatile uint32_t *s=stats[0];
        s[4]++;
        if(r==I2C_OK && !h->pcount && !h->dma_rx_channel->dtcnt && h->pbuff){
            unsigned raw=h->pbuff[0]|((unsigned)h->pbuff[1]<<8);
            if(raw>0x72f && raw<0x72f+1364){
                uint32_t now=xTaskGetTickCount();
                if(s[5] && now-s[6]>s[8])s[8]=now-s[6];
                s[6]=now;
                s[5]++;
            }
        }
    }
    capture *w=&work[bus];
#ifdef SOLIS_SW1_GAP
    if(!bus && w->armed && h->psize==2 && !h->pcount && !h->dma_rx_channel->dtcnt && h->pbuff){
        bool ones=h->pbuff[0]==0xff && h->pbuff[1]==0xff;
        if(r!=I2C_OK)stats[0][13+ones]++;
        else if(ones)stats[0][15]++;
    }
#endif
#ifdef SOLIS_V022_CONTROL
    // Content is diagnostic only. Count complete two-byte port buffers
    // before the driver's bus recovery. Do not consume failed reads.
    if(w->armed && h->psize==2 && !h->pcount && !h->dma_rx_channel->dtcnt && h->pbuff){
        bool ones=h->pbuff[0]==0xff && h->pbuff[1]==0xff;
        unsigned at=10+3*bus;
        if(r!=I2C_OK)stats[0][at+ones]++;
        else if(ones)stats[0][at+2]++;
    }
#endif
    if(!w->armed || w->count<EDGES || !(w->edges[(w->count-1)%EDGES]&4))return;
    volatile uint32_t *p=stats[3+2*(w->armed-1)+(r!=I2C_OK)];
    unsigned gap=0;
    for(unsigned i=0;i<EDGES;i++)if(w->gaps[i]>gap)gap=w->gaps[i];
    // Keep the example least affected by preemption. Word 0 is the commit
    // marker so a USB IRQ cannot publish a mixture of two captures.
    if(p[0] && gap>=p[1])return;
    p[0]=0;
    p[1]=gap;
    p[2]=w->end;
    p[3]=(w->state<<8)|r;
    for(unsigned i=0;i<EDGES;i++)p[4+i]=w->edges[(w->count+i)%EDGES];
    p[0]=w->count;
}
