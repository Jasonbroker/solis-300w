// Opt-in Next BL diagnostic. No new I2C transaction, retry or data substitution.
#include "startup_stats.h"
#include "at32f435_437_board.h"
#include "SW6306.h"
#include "i2c.h"

enum { STOCK=0x80504c4eu, LONG_LOW=0x80504cefu, ROUNDS=384 };
static volatile uint32_t ports[16], lines[2][16];
static volatile bool pending[2];
_Static_assert(sizeof ports==STARTUP_BYTES && PROBE_PAGES==3,"probe report");

const volatile uint32_t *sw1_probe_page(unsigned i)
{
    return i ? lines[i-1] : ports;
}

// Only the I2C2 owner calls this, at the boundary of the existing two-byte
// 0x1C read. The SDK requires I2CEN clear when programming CLKCTRL.
static void set_clock(uint32_t value)
{
    i2c_enable(I2C2,FALSE);
    I2C2->clkctrl=value;
    i2c_enable(I2C2,TRUE);
}

uint8_t sw1_probe_port(void)
{
    unsigned n=ports[0];
    if(n>=ROUNDS || ports[3])return sw6306_read_port_status(&SW6306_Dev1);
    // Interleave 8-poll blocks, reversing each triplet to balance drift.
    // 0 untouched, 1 re-enable at stock timing, 2 re-enable with longer SCL low.
    unsigned group=(n/8)%6;
    if(group>2)group=5-group;
    bool eligible=SW6306_Dev1.dev_addr==0x78 && SW6306_Dev1.i2c_read==I2C2_ReadBytes &&
        I2C2->clkctrl==STOCK && (I2C2->ctrl1&1) && !(I2C2->sts&I2C_BUSYF_FLAG) &&
        (GPIOA->idt&3)==3;
    if(eligible && group)set_clock(group==2?LONG_LOW:STOCK);
    uint8_t result=sw6306_read_port_status(&SW6306_Dev1);
    // A normal error recovery already restored stock timing. Otherwise the
    // blocking driver has completed and disabled DMA. Restore before leaving
    // this call, including on NACK, before ADC selection or any BQ operation.
    if(eligible && group && I2C2->clkctrl!=STOCK){
        for(unsigned i=0;i<2048 && (I2C2->sts&I2C_BUSYF_FLAG);i++){}
        if(I2C2->sts&I2C_BUSYF_FLAG)ports[3]++;
        set_clock(STOCK);
    }
    if(eligible){
        volatile uint32_t *p=ports+4+4*group;
        p[result==0?0:result==18?1:2]++;
    }else{
        ports[1]++;
        ports[4+4*group+3]++;
    }
    ports[0]=n+1;
    return result;
}

// The existing SDK cleanup sequence sometimes releases SDA as an open-drain
// GPIO after clocking out a stuck slave. Time that release once, only after
// a failed SW receive. Never drive either pin for the sake of the measurement.
void sw1_probe_timeout(unsigned bus,unsigned pins)
{
    lines[bus][pins&3]++;
    pending[bus]=true;
}

extern void __real_gpio_bits_set(gpio_type *,uint16_t);
void __wrap_gpio_bits_set(gpio_type *gpio,uint16_t mask)
{
    unsigned bus;
    if(gpio==GPIOA && mask==GPIO_PINS_1)bus=0;
    else if(gpio==GPIOB && mask==GPIO_PINS_4)bus=1;
    else goto normal;
    if(!pending[bus])goto normal;
    pending[bus]=false;
    volatile uint32_t *p=lines[bus];
    if(((gpio->cfgr>>(bus?8:2))&3)!=1 || !(gpio->omode&mask) || (gpio->idt&mask)){
        p[4]++;
        goto normal;
    }
    uint32_t start=DWT->CYCCNT;
    __real_gpio_bits_set(gpio,mask);
    // Both limits are bounded, even when DWT stops. Interrupts remain enabled.
    // Time includes call and input synchronizer overhead, not an analog tr.
    for(unsigned i=0;i<128;i++){
        bool high=(gpio->idt&mask)!=0;
        uint32_t dt=DWT->CYCCNT-start;
        if(dt>288*10){p[5]++;return;} // preemption or other timing outlier
        if(high){
            if(!p[6] || dt<p[7])p[7]=dt;
            p[dt<=144?8:dt<=288?9:dt<=576?10:dt<=1152?11:12]++;
            p[6]++;
            return;
        }
        if(dt>=288*8)break;
    }
    p[13]++;
    return;
normal:
    __real_gpio_bits_set(gpio,mask);
}
