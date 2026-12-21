// Next BL +51 observation and +52 bounded task deferral. One producer per
// counter. Never initiate a transfer, mask peripheral IRQs or retry a sample.
#include "bus_profile.h"
#include <stdbool.h>
#include "at32f435_437_board.h"
#include "i2c_application.h"
#include "FreeRTOS.h"
#include "task.h"

static volatile uint32_t pages[BUS_PROFILE_PAGES][16];
_Static_assert(P_COUNT==8 && BASE_PROFILE_PAGES==10,"USB diagnostic layout");
const volatile uint32_t *bus_profile_page(unsigned i){return pages[i];}

extern TaskHandle_t task_i2c_sw_handle, task_i2c_hw2_handle, task_i2c_hw3_handle;
typedef struct {volatile uint32_t cycles, start, epoch;} trace_clock;
#ifdef SOLIS_SERVICES
extern TaskHandle_t task_lvgl_gui_handle,task_breath_led_handle;
static trace_clock owners[6];
static volatile uint32_t pixels;
// Lifetime high water marks. Each group has one writer. As for other USB
// pages a read can be one in-flight operation behind another group.
void detail_profile(unsigned cycles,int status){
    volatile uint32_t *p=pages[LIMITS_PAGE];
    if(status<0)return; // Deferred by the configuration owner, no request sent.
    p[6]++;
    if(status)p[7]++;
    uint32_t us=cycles/288u+!!(cycles%288u);
    if(us>p[8])p[8]=us;
    if(us>30000)p[9]++;
}
void port_profile(unsigned bus,uint32_t mask,uint32_t success){
    volatile uint32_t *p=pages[LIMITS_PAGE]+2*bus;
    p[0]+=__builtin_popcount(mask);
    p[1]+=__builtin_popcount(mask & ~success);
}
// GUI is the only writer. Publish a completed window so USB reads do not
// mix a partially painted frame with a previous window. Units: ms and us.
static uint32_t window[15], previous_end, render_start, render_cycles;
static uint32_t paint_cycles;
uint32_t gui_clock(void){return DWT->CYCCNT;}
void boot_cost(bool scan,uint32_t cycles){
    volatile uint32_t *p=pages[SW_ADC_PAGE];
    unsigned i=scan?13:14;
    uint32_t us=cycles/288u+!!(cycles%288u);
    if(us>p[i])p[i]=us;
    if(!scan)p[15]++;
}
static void phase_cost(enum gui_phase phase,uint32_t cycles){
    volatile uint32_t *p=pages[PHASE_PAGE]+2*phase;
    uint32_t us=cycles/288u+!!(cycles%288u);
    if(us>p[0])p[0]=us;
    if(us>50000)p[1]++;
}
void gui_cost(enum gui_phase phase,uint32_t start){
    uint32_t cycles=gui_clock()-start;
    if(phase==GUI_LAYOUT || phase==GUI_PAINT)paint_cycles+=cycles;
    phase_cost(phase,cycles);
}
// Yield one turn after a costly input callback or layout. Always paint
// on the following opportunity so rapid input cannot starve the display.
bool gui_slice_due(void){
    static bool owed;
    if(!owed && gui_clock()-render_start>=18u*288000u){
        owed=true;
        pages[PHASE_PAGE][14]++;
        return false;
    }
    owed=false;
    return true;
}
void task_profile_flush(uint32_t count){
    pixels+=count;
    window[10]+=count;
    window[11]++;
}
void gui_profile_render(bool begin){
    if(begin){paint_cycles=0;render_start=gui_clock();}
    else{
        render_cycles=gui_clock()-render_start;
        if(render_cycles>=paint_cycles)phase_cost(GUI_OTHER,render_cycles-paint_cycles);
    }
}
void gui_profile_end(uint32_t now,uint32_t cycles){
    uint32_t elapsed=cycles/288, render=render_cycles/288;
    uint32_t gap=now-previous_end;
    volatile uint32_t *limits=pages[LIMITS_PAGE];
    if(render_cycles){
        uint32_t us=render_cycles/288u+!!(render_cycles%288u);
        limits[10]++;
        if(us>limits[11])limits[11]=us;
        if(us>50000)limits[12]++;
    }
    if(cycles>=render_cycles)phase_cost(GUI_BEFORE_RENDER,cycles-render_cycles);
    if(previous_end && gap>pages[PHASE_PAGE][15])pages[PHASE_PAGE][15]=gap;
    if(cycles>50000u*288u)limits[13]++;
    if(previous_end && gap>50)limits[14]++;
    limits[15]=0x36334c4d;
    if(window[2] || previous_end){
        if(gap>window[7])window[7]=gap;
        if(gap>=50)window[8]++;
    }
    previous_end=now;
    window[1]=now;
    window[2]++;
    window[3]+=elapsed;
    if(elapsed>window[4])window[4]=elapsed;
    window[5]+=render;
    if(render>window[6])window[6]=render;
    if(elapsed>=50000)window[9]++;
    if(render_cycles)window[12]++;
    if(elapsed>render && elapsed-render>window[13])window[13]=elapsed-render;
    render_cycles=0;
    if(now-window[0]<10000)return;
    volatile uint32_t *p=pages[GUI_PAGE];
    p[15]++;
    for(unsigned i=0;i<15;i++){p[i]=window[i];window[i]=0;}
    p[15]++;
    window[0]=now;
}
#else
static trace_clock owners[3];
#endif
static trace_clock *volatile running;

// Called after task selection. Ignore an anonymous start and rescheduling
// the same task. Scheduled time includes interrupts while that task owns CPU.
void bus_switch(void *task)
{
    trace_clock *next=task==task_i2c_hw2_handle?&owners[0]:
                      task==task_i2c_hw3_handle?&owners[1]:
                      task==task_i2c_sw_handle?&owners[2]:NULL;
#ifdef SOLIS_SERVICES
    if(!next)next=task==task_lvgl_gui_handle?&owners[3]:
                  task==task_breath_led_handle?&owners[4]:&owners[5];
#endif
    if(next==running)return;
    uint32_t now=DWT->CYCCNT;
    if(running)running->cycles+=now-running->start;
    if(next){next->start=now;next->epoch++;}
    running=next;
}

typedef struct {uint32_t wall, run;} stamp;
static stamp starts[P_COUNT];
#ifdef SOLIS_SERVICES
// Only the software I2C task measures P_ROUND. The five other clocks
// are stopped while it runs. Read inside the same epoch as wall and run.
static uint32_t mark[6], prior[6];
static void attribute(uint32_t off_cycles)
{
    volatile uint32_t *p=pages[TASK_PAGE];
    if(p[0]>=2048)return;
    uint32_t share[5],sum=0;
    for(unsigned i=0;i<5;i++){
        share[i]=mark[i]-prior[i];
        sum+=share[i];
    }
    if(sum!=off_cycles){p[13]++;return;}
    // USB reads one page in interrupt context. Odd generation means in progress.
    p[15]++;
    for(unsigned i=0;i<5;i++){
        uint32_t us=share[i]/288;
        p[1+i]+=us;
        if(us>p[6+i])p[6+i]=us;
    }
    p[11]+=off_cycles/288;
    p[12]+=mark[5]-prior[5];
    p[0]++;
    p[15]++;
}
#endif
static stamp sample(unsigned phase)
{
    trace_clock *c=&owners[phase==P_SBS?0:2];
    uint32_t epoch,now,run;
    do{
        epoch=c->epoch;
#ifdef SOLIS_SERVICES
        if(phase==P_ROUND){
            mark[0]=owners[3].cycles;
            mark[1]=owners[0].cycles;
            mark[2]=owners[1].cycles;
            mark[3]=owners[4].cycles;
            mark[4]=owners[5].cycles;
            mark[5]=pixels;
        }
#endif
        now=DWT->CYCCNT;
        run=c->cycles+(now-c->start);
    }while(epoch!=c->epoch);
    return (stamp){now,run};
}

#ifdef SOLIS_BQ_PROFILE
#include "bq_profile.inc"
#ifdef SOLIS_BQ_DEADLINE
#include "bq_deadline.inc"
#endif
#endif

void bus_begin(unsigned phase)
{
    starts[phase]=sample(phase);
#ifdef SOLIS_SERVICES
    if(phase==P_ROUND)for(unsigned i=0;i<6;i++)prior[i]=mark[i];
#endif
#ifdef SOLIS_BQ_PROFILE
    if(phase==P_SBS)bq_begin();
#endif
}
void bus_end(unsigned phase)
{
    stamp a=starts[phase], b=sample(phase);
    volatile uint32_t *p=pages[phase/2]+(phase%2)*8;
    uint32_t wall=(b.wall-a.wall)/288, run=(b.run-a.run)/288;
#ifdef SOLIS_BQ_PROFILE
    if(phase==P_SBS && !bq_finish(wall,run)){p[7]++;return;}
#endif
    if(p[1]>0xffffffffu-wall || p[2]>0xffffffffu-run || run>wall){p[7]++;return;}
#ifdef SOLIS_SERVICES
    if(phase==P_ROUND)attribute((b.wall-a.wall)-(b.run-a.run));
#endif
    p[1]+=wall;
    p[2]+=run;
    if(wall>p[3])p[3]=wall;
    if(run>p[4])p[4]=run;
    if(wall>=50000)p[5]++;
    if(wall>=200000)p[6]++;
    p[0]++;
}

// Timestamp the SDK's actual register, repeated START and receive calls.
// State belongs to the master task for this bus. BQ is excluded by address.
typedef struct {
    unsigned stage, reg, epoch, switched, rounds;
    uint32_t start, data, restart, rises, bits, gap;
} observation;
static observation reads[2];

#ifdef SOLIS_SW1_GUARD
// +51 showed a narrow interval between transmitting the register and the
// repeated START on SW1. Keep the original SDK transaction and poll budget.
// Services also protect the address phase, with a separate TDIS deadline.
// DMA receive and recovery always run with scheduling enabled.
// An owner may be preempted before START or after the deadline releases
// scheduling. Keep both the armed state and the deadline local to its bus.
typedef struct {
    bool armed, held;
    uint32_t start, polls, count, released, expired, failed, peak;
} read_guard;
static read_guard guards[2];

static read_guard *owner_guard(i2c_type *port)
{
    if(__get_IPSR() || port->clkctrl!=0xf0302bef)return NULL;
    if(port==I2C2 && running==&owners[0])return &guards[0];
#ifdef SOLIS_SERVICES
    if(port==I2C3 && running==&owners[1])return &guards[1];
#endif
    return NULL;
}

#ifdef SOLIS_SERVICES
// While the controller shifts the register byte, set up the same buffer as
// the SDK. Keep the channel, its completion interrupt and RX requests off
// until the SDK observes TDC. A timeout leaves no live DMA to a stack buffer.
bool solis_sw1_prepare_dma(i2c_handle_type *h,uint16_t addr)
{
    read_guard *g=owner_guard(h->i2cx);
    if(!g || addr!=0x78 || !g->held ||
       !h->pcount || h->pcount>8 || h->error_code!=I2C_OK)return false;
    dma_channel_type *rx=h->dma_rx_channel;
    i2c_dma_enable(h->i2cx,I2C_DMA_REQUEST_RX,FALSE);
    dma_channel_enable(rx,FALSE);
    dma_interrupt_enable(rx,DMA_FDT_INT,FALSE);
    h->dma_init_struct.memory_base_addr=(uint32_t)h->pbuff;
    h->dma_init_struct.direction=DMA_DIR_PERIPHERAL_TO_MEMORY;
    h->dma_init_struct.peripheral_base_addr=(uint32_t)&h->i2cx->rxdt;
    h->dma_init_struct.buffer_size=h->pcount;
    dma_init(rx,&h->dma_init_struct);
    if(h->i2cx==I2C2)pages[SW_ADC_PAGE][12]++;
    return true;
}
#endif

static void guard_release(read_guard *g,bool expired)
{
    uint32_t elapsed=DWT->CYCCNT-g->start;
    if(elapsed>g->peak)g->peak=elapsed;
    g->held=false;
    g->released++;
    g->expired+=expired;
    xTaskResumeAll();
}

static void guard_enter(read_guard *g)
{
    vTaskSuspendAll();
    g->armed=false;
    g->held=true;
    g->count++;
    g->polls=0;
    g->start=DWT->CYCCNT;
}

// Only the SDK application layer is compiled against this flag getter.
// A stuck bus must not suspend scheduling through its entire timeout.
flag_status solis_guard_flag_get(i2c_type *port,uint32_t flag)
{
    flag_status value=i2c_flag_get(port,flag);
    read_guard *g=&guards[port==I2C3];
#ifdef SOLIS_SERVICES
    if((port==I2C2 || port==I2C3) && (flag==I2C_TDIS_FLAG || flag==I2C_TDC_FLAG) && g->held &&
       (DWT->CYCCNT-g->start>=780u*288u || ++g->polls>=16384u))
#else
    if(port==I2C2 && flag==I2C_TDC_FLAG && g->held &&
       (DWT->CYCCNT-g->start>=450u*288u || ++g->polls>=16384u))
#endif
        guard_release(g,true);
    return value;
}

extern i2c_status_type __real_i2c_memory_read_dma(i2c_handle_type *,
    i2c_mem_address_width_type,uint16_t,uint16_t,uint8_t *,uint16_t,uint32_t);

i2c_status_type __wrap_i2c_memory_read_dma(i2c_handle_type *h,
    i2c_mem_address_width_type width,uint16_t addr,uint16_t reg,uint8_t *buf,
    uint16_t len,uint32_t timeout)
{
    read_guard *g=owner_guard(h->i2cx);
    bool scoped=g && addr==0x78 && width==I2C_MEM_ADDR_WIDTH_8 &&
                (h->i2cx==I2C2 || (reg==0x31 && len==2));
    if(scoped)g->armed=true;
    i2c_status_type result=__real_i2c_memory_read_dma(h,width,addr,reg,buf,len,timeout);
    if(scoped){
        g->armed=false;
        g->failed+=result!=I2C_OK;
        // Includes the early SDK exits. On success the repeated START,
        // RX DMA request and error interrupt are all enabled at this point.
        if(g->held)guard_release(g,false);
    }
    return result;
}

void sw1_guard_report(volatile uint32_t *out)
{
    const read_guard *g=&guards[0];
    out[0]=0x32354753; // SG52
    out[1]=g->count;
    out[2]=g->released;
    out[3]=g->expired;
    out[4]=g->failed;
    out[5]=g->peak;
}
#endif

extern void __real_i2c_transmit_set(i2c_type *,uint16_t,uint8_t,
                                    i2c_reload_stop_mode_type,i2c_start_mode_type);
void __wrap_i2c_transmit_set(i2c_type *port,uint16_t addr,uint8_t n,
                             i2c_reload_stop_mode_type mode,i2c_start_mode_type start)
{
    if(port==I2C2 || port==I2C3){
        unsigned i=port==I2C3;
        observation *o=&reads[i];
        if(addr==0x78 && n==1 && mode==I2C_SOFT_STOP_MODE && start==I2C_GEN_START_WRITE){
#if defined(SOLIS_SERVICES) && defined(SOLIS_SW1_GUARD)
            if(guards[i].armed && owner_guard(port))guard_enter(&guards[i]);
#endif
            o->stage=1;
            o->epoch=owners[i].epoch;
            o->start=DWT->CYCCNT;
        }else if(addr==0x78 && start==I2C_GEN_START_READ &&
                 mode==I2C_AUTO_STOP_MODE && o->stage==2){
            o->stage=3;
            unsigned epoch=owners[i].epoch;
            if(epoch!=o->epoch)o->switched|=2;
            o->epoch=epoch;
            o->restart=DWT->CYCCNT;
        }else o->stage=0;
    }
    __real_i2c_transmit_set(port,addr,n,mode,start);
}

extern void __real_i2c_data_send(i2c_type *,uint8_t);
void __wrap_i2c_data_send(i2c_type *port,uint8_t data)
{
    if(port==I2C2 || port==I2C3){
        unsigned i=port==I2C3;
        observation *o=&reads[i];
        if(o->stage==1){
#ifdef SOLIS_SW1_GUARD
            if(guards[i].armed && owner_guard(port))guard_enter(&guards[i]);
#endif
            unsigned epoch=owners[i].epoch;
            o->switched=epoch!=o->epoch;
            o->epoch=epoch;
            o->stage=2;
            o->reg=data;
            o->data=DWT->CYCCNT;
        }
    }
    __real_i2c_data_send(port,data);
}

// Observe the first 64 existing 0x1C reads per bus inside the SDK wait.
// Keep the low 27 SCL rises (read address, ACK, two bytes and ACK/NACK).
// A partial or preempted trace is never decoded as an intact frame.
void bus_capture(i2c_handle_type *h)
{
    unsigned i=h->i2cx==I2C3;
    observation *o=&reads[i];
    o->rises=0;
    if(o->stage!=3 || o->reg!=0x1c || h->psize!=2 || o->rounds>=64)return;
    o->rounds++;
    volatile uint32_t *pins=i?&GPIOB->idt:&GPIOA->idt;
    uint32_t last=1,bits=0,n=0,begin=DWT->CYCCNT,prev=begin,gap=0;
    for(unsigned k=0;k<40000;k++){
        uint32_t level=*pins,now=DWT->CYCCNT;
        if(now-prev>gap)gap=now-prev;
        prev=now;
        unsigned scl=i?((level>>13)&1):level&1;
        if(scl && !last){
            bits=(bits<<1)|((level>>(i?4:1))&1);
            n++;
        }
        last=scl;
        if(h->status || h->error_code!=I2C_OK){
            o->rises=n;
            o->bits=bits;
            o->gap=gap;
            break;
        }
        if(now-begin>288*2200u)break;
    }
}

void bus_received(i2c_handle_type *h,i2c_status_type result)
{
    unsigned i=h->i2cx==I2C3;
    observation *o=&reads[i];
    if(o->stage!=3)return;
    o->stage=0;
    unsigned phase=o->switched;
    bool bad=result!=I2C_OK;
    volatile uint32_t *p=pages[4+i];
    p[2*phase]++;
    p[2*phase+1]+=bad;
    if(o->epoch!=owners[i].epoch){p[8]++;p[9]+=bad;}
    bool full=!h->pcount && !h->dma_rx_channel->dtcnt && h->psize==2;
    unsigned raw=0;
    if(full){
        const volatile uint8_t *buf=h->pbuff;
        raw=((unsigned)buf[0]<<8)|buf[1];
        p[10+bad]++;
        if(raw==0xffff)p[12+bad]++;
    }
    if(o->reg==0x1c)p[14+bad]++;

    // Two phases, split by success/failure. Durations include time on the
    // wire and preemption. Distribution of register-write to read request.
    uint32_t dt=o->restart-o->data;
    unsigned us=dt/288;
    unsigned bin=us<150?0:us<300?1:us<320?2:us<350?3:us<400?4:us<500?5:us<1000?6:7;
    pages[6+i][2*bin+bad]++;
#ifdef SOLIS_SERVICES
    // Separate ADC traffic from port state. Count at the receive wait,
    // including errors, even if the subsequent group does not complete.
    if(o->reg==0x31){
        volatile uint32_t *q=pages[SW_ADC_PAGE]+6*i;
        unsigned group=us<150?0:us<300?1:2;
        q[2*group]++;
        q[2*group+1]+=bad;
    }
#endif
    if(full && (o->rises==27 || o->rises==28) && o->gap<288*4){
        volatile uint32_t *edge=pages[8+i]+8*bad;
        if(!edge[0] || edge[1]>o->gap){
            edge[1]=o->gap;
            edge[2]=o->bits;
            edge[3]=raw;
            edge[4]=o->data-o->start;
            edge[5]=dt;
            edge[6]=phase;
            edge[7]=result;
            edge[0]=o->rises;
        }
    }
}
