// +49, Next BL only. The SW1 task owns the device callback for the four
// normal telemetry calls. Restore the peripheral before every write or BQ
// transaction, including the ADC channel selects between successive reads.
#include "startup_stats.h"
#include "at32f435_437_board.h"
#include "i2c_application.h"
#include "SW6306.h"
#include "i2c.h"
#include "FreeRTOS.h"
#include "task.h"

enum { GROUPS=6, ROUNDS=384, STOCK=0x80504c4eU };
// Keep the same divider. Vary one field at a time relative to 27/5.
static const uint32_t timing[GROUPS]={
    0xf0302bef, 0xf0302bff, 0xf03027ef, 0xf03035ef, 0xf0352bef, 0xf0c02bef
};
enum { CLOCK, ROUNDS_SEEN, BYPASS, PORT_OK, SYS_OK, STATUS_OK, ADC_OK,
       IC_TRIED, IC_VALID, STEP_FAIL, ADC_COMPLETE=STEP_FAIL+6 };
_Static_assert(PROBE_PAGES==GROUPS+2 && ADC_COMPLETE==15,"SW1 sample layout");
static volatile uint32_t pages[PROBE_PAGES][STARTUP_BYTES/4];
static volatile uint32_t *row;
static unsigned step, good;
static uint8_t *pending;
static bool complete;

const volatile uint32_t *sw1_probe_page(unsigned index)
{
    return pages[index];
}

// Observe the actual buffer, before any bus recovery. A stale value in the
// device struct, a failed wait or an incomplete DMA cannot count as fresh.
void sw_sample_rx(i2c_handle_type *h, i2c_status_type result)
{
    if(pending && h->pbuff==pending && result==I2C_OK && !h->pcount &&
       !h->dma_rx_channel->dtcnt && h->psize==2)complete=true;
}

static void set_clock(uint32_t clk)
{
    i2c_enable(I2C2,FALSE);
    I2C2->clkctrl=clk;
    i2c_enable(I2C2,TRUE);
}

static uint8_t sample_read(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    bool adc=reg==0x31 && len==2 && step<6;
    bool telemetry=adc || ((reg==0x1c || reg==0x18) && len==2) ||
                   (reg==0x0e && len==8) || ((reg==0x1a || reg==0x99) && len==1);
    if(!row || addr!=0x78 || !telemetry)return I2C2_ReadBytes(addr,reg,buf,len);
    if(adc)step++;
    volatile uint32_t *s=pages[0];
    if(s[2] || I2C2->clkctrl!=STOCK || !(I2C2->ctrl1&1) ||
       (I2C2->sts&I2C_BUSYF_FLAG) || (GPIOA->idt&3)!=3){
        row[BYPASS]++;
        return I2C2_ReadBytes(addr,reg,buf,len);
    }

    set_clock(row[CLOCK]);
    complete=false;
    pending=adc?buf:NULL;
    uint8_t r=I2C2_ReadBytes(addr,reg,buf,len);
    pending=NULL;
    // Driver recovery may already have restored the stock timing.
    if(I2C2->clkctrl!=STOCK){
        for(unsigned i=0;i<2048 && (I2C2->sts&I2C_BUSYF_FLAG);i++){}
        if(I2C2->sts&I2C_BUSYF_FLAG)s[2]++; // suspend all further changes
        set_clock(STOCK);
    }
    if(adc){
        bool ok=r==I2C_OK && complete;
        if(ok){row[ADC_OK]++;good++;}
        else row[STEP_FAIL+step-1]++;
        if(good==6)row[ADC_COMPLETE]++;
        if(step==5){
            row[IC_TRIED]++;
            s[4]++;
            if(ok){
                unsigned raw=buf[0]|((unsigned)buf[1]<<8);
                if(raw>0x72f && raw<0x72f+1364){
                    uint32_t now=xTaskGetTickCount();
                    if(!s[5])s[11]=now;
                    else if(now-s[6]>s[8])s[8]=now-s[6];
                    s[6]=now;
                    s[5]++;
                    row[IC_VALID]++;
                }
            }
        }
    }else if(r==I2C_OK){
        if(reg==0x1c)row[PORT_OK]++;
        if(reg==0x18)row[SYS_OK]++;
        if(reg==0x0e)row[STATUS_OK]++;
    }
    return r;
}

void sw_sample_begin(void)
{
    volatile uint32_t *s=pages[0];
    s[9]=0x39344153; // SA49
    if(s[2] || SW6306_Dev1.dev_addr!=0x78 || SW6306_Dev1.i2c_read!=I2C2_ReadBytes){
        s[10]++;
        return;
    }
    unsigned k=(s[0]/8)%(2*GROUPS);
    unsigned group=s[0]<ROUNDS ? (k<GROUPS?k:2*GROUPS-1-k) : GROUPS;
    row=pages[1+group];
    row[CLOCK]=timing[group==GROUPS?0:group];
    step=good=0;
    SW6306_Dev1.i2c_read=sample_read;
}

void sw_sample_end(void)
{
    volatile uint32_t *s=pages[0];
    s[7]=xTaskGetTickCount();
    if(!row)return;
    SW6306_Dev1.i2c_read=I2C2_ReadBytes;
    row[ROUNDS_SEEN]++;
    row=NULL;
    if(s[0]<ROUNDS)s[0]++;
    s[3]++;
}
