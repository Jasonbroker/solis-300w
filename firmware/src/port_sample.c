// Scheduled Beta. All calls are made from the existing I2C owner tasks.
#include "port_sample.h"
#ifdef SOLIS_SERVICES
#include "acquisition.h"
#endif
#include "startup_stats.h"
#include "at32f435_437_board.h"
#include "i2c_application.h"
#include "SW6306.h"
#include "i2c.h"
#include "FreeRTOS.h"
#include "task.h"
#ifdef SOLIS_SERVICES
#include "sleep_ctrl.h"
#include "usb_upgrade.h"
#endif

_Static_assert(configTICK_RATE_HZ==1000 && sizeof(TickType_t)==4,"50 ms clock requires 32-bit ms ticks");
// Grouped ADC v1. Bits 0..2 request electrical, die and external temperature.
// Even mask zero runs the V7 binding check. No conversion on an empty mask.
extern uint8_t solis_sw6306_sample(SW6306_DeviceTypeDef *,uint8_t);

enum { ROUNDS, SKIPS, PORT_ERR, SYS_ERR, POWER, POWER_OK, IC, IC_OK, IC_LAST,
       IC_MAX, NTC, NTC_OK, PROTO, PROTO_OK, NOW, IC_FIRST };
static volatile uint32_t stats[4][16];
_Static_assert(PROBE_PAGES==4+BUS_PROFILE_PAGES && STARTUP_BYTES==sizeof stats[0],"schedule pages");
const volatile uint32_t *sw1_probe_page(unsigned i)
{
#ifdef SOLIS_BUS_PROFILE
    if(i>=4)return bus_profile_page(i-4);
#endif
    return stats[i];
}

// Per-owner state survives a task switch between DMA setup and STOP.
typedef struct {
    bool suspend_clock, complete;
    uint8_t *pending;
    uint8_t expected;
#ifdef SOLIS_SW1_COMPLETION
    uint8_t *active_buf;
    uint8_t active_len;
    bool early_stop;
#endif
} sample_read;
static sample_read reads[2];

#ifdef SOLIS_SW1_COMPLETION
// SDK STOP clears SADDR. Only recover the identity of a matching live read.
// Both DMA and software counters must still agree before publishing an ADC.
bool sw_completed_read(i2c_handle_type *h)
{
    if(h->i2cx!=I2C2 && h->i2cx!=I2C3)return false;
    sample_read *r=&reads[h->i2cx==I2C3];
    if(h->mode!=I2C_DMA_MA_RX || h->status!=1 || (h->i2cx->ctrl2&0x3ffu) ||
       !r->active_buf || h->pbuff!=r->active_buf || h->psize!=r->active_len)return false;
    r->early_stop=true;
    if(h->i2cx==I2C2)stats[3][12]++;
    return true;
}
#endif

void sw_sample_rx(i2c_handle_type *h,i2c_status_type result)
{
    sample_read *r=&reads[h->i2cx==I2C3];
    if(r->pending && h->pbuff==r->pending && h->psize==r->expected && result==I2C_OK &&
       !h->pcount && !h->dma_rx_channel->dtcnt)r->complete=true;
#ifdef SOLIS_SW1_COMPLETION
    if(h->i2cx==I2C2 && r->early_stop && r->pending && r->expected==2)stats[3][r->complete?13:14]++;
#endif
}

static void set_clock(i2c_type *port,uint32_t clk)
{
    i2c_enable(port,FALSE);
    port->clkctrl=clk;
    i2c_enable(port,TRUE);
}

static uint8_t read_sample(unsigned bus,uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    const uint32_t stock=0x80504c4e;
    i2c_type *port=bus?I2C3:I2C2;
    sample_read *r=&reads[bus];
    const uint32_t pins=GPIO_PINS_13|GPIO_PINS_4;
    bool idle=bus?(GPIOB->idt&pins)==pins:(GPIOA->idt&3)==3;
    bool change=!r->suspend_clock && port->clkctrl==stock && (port->ctrl1&1) &&
                !(port->sts&I2C_BUSYF_FLAG) && idle;
    if(change)set_clock(port,0xf0302bef);
    r->complete=false;
    bool verify=reg==0x31;
#ifdef SOLIS_SERVICES
    if(!bus && (reg==0x40 || reg==0x48))verify=true;
#endif
    r->pending=verify?buf:NULL;
    r->expected=len;
#ifdef SOLIS_SW1_COMPLETION
    if(!bus)stats[3][11]=0x33354353; // SC53
    r->active_buf=buf;
    r->active_len=len;
    r->early_stop=false;
#endif
    uint8_t result=bus?I2C3_ReadBytes(addr,reg,buf,len):I2C2_ReadBytes(addr,reg,buf,len);
#ifdef SOLIS_SW1_COMPLETION
    r->active_buf=NULL;
    r->early_stop=false;
#endif
    if(r->pending && result==I2C_OK && !r->complete){
        if(!bus && reg==0x31)stats[3][4]++;
        result=I2C_ERR_INTERRUPT;
    }
    r->pending=NULL;
    if(change && port->clkctrl!=stock){
        for(unsigned i=0;i<2048 && (port->sts&I2C_BUSYF_FLAG);i++){}
        if(port->sts&I2C_BUSYF_FLAG)r->suspend_clock=true;
        set_clock(port,stock);
    }
    return result;
}

static uint8_t read_sw1(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    bool telemetry=((reg==0x1c || reg==0x18 || reg==0x31) && len==2) ||
                   (reg==0x0e && len==8) || ((reg==0x1a || reg==0x99) && len==1);
    if(addr!=0x78 || !telemetry)return I2C2_ReadBytes(addr,reg,buf,len);
    return read_sample(0,addr,reg,buf,len);
}

#ifdef SOLIS_SERVICES
// Power Core reads CTRL before writing and 0x40..0x4f for verification,
// including rollback and non-default profiles at boot. Use SW1's guarded
// repeated START and keep each DMA within the eight-byte preparation bound.
// Preserve the whole register image for the existing comparison in Power Core.
static uint8_t read_sw1_limits(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    if(addr!=0x78 || reg!=0x40 || (len!=1 && len!=16))
        return I2C2_ReadBytes(addr,reg,buf,len);
    for(unsigned offset=0;offset<len;offset+=8){
        uint8_t rc=read_sample(0,addr,reg+offset,buf+offset,len==1?1:8);
        if(rc){
            stats[3][15]=0x78000000u | (unsigned)(reg+offset)<<16 | (unsigned)len<<8 | rc;
            return rc;
        }
    }
    if(len==16)stats[3][15]=0x77000000u | (unsigned)buf[0]<<16 |
                            (unsigned)buf[5]<<8 | buf[15];
    else stats[3][15]=0x79000000u | buf[0];
    return 0;
}

void sw1_bind_limit_reads(void)
{
    if(SW6306_Dev1.dev_addr==0x78 && SW6306_Dev1.i2c_read==I2C2_ReadBytes)
        SW6306_Dev1.i2c_read=read_sw1_limits;
}

// USB2 only changes timing for the ADC result, never the channel selector.
static uint8_t read_sw2(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    if(addr!=0x78 || reg!=0x31 || len!=2)return I2C3_ReadBytes(addr,reg,buf,len);
    return read_sample(1,addr,reg,buf,len);
}
#endif

void port_sample(port_clock_t *c,unsigned bus,bool control_active)
{
    SW6306_DeviceTypeDef *dev=bus==0?&SW6306_Dev1:bus==1?&SW6306_Dev2:&SW6306_Dev3;
    sw6306_i2c_read_t original=dev->i2c_read;
    bool swap=bus==0 && dev->dev_addr==0x78 && original==I2C2_ReadBytes;
#ifdef SOLIS_SERVICES
    if(bus==0 && original==read_sw1_limits)swap=true;
#endif
    if(swap)dev->i2c_read=read_sw1;
#ifdef SOLIS_SERVICES
    bool swap2=bus==1 && dev->dev_addr==0x78 && dev->i2c_read==I2C3_ReadBytes;
    if(swap2)dev->i2c_read=read_sw2;
#endif
    if(bus==2)bus_begin(P_STATUS);
#ifdef SOLIS_SERVICES
    uint32_t mask=acquisition_due(bus,c->start);
    acq_snapshot snapshot;
    acquisition_copy(bus,&snapshot);
    // Re-sample failed input fields on the next regular 50 ms tick during
    // relay use. Never repeat control writes.
    if(receiver_active())mask|=snapshot.failed&(PORT_LINK|PORT_DIRECTION|PORT_VI);
    power_value *v=&snapshot.value;
    power_result link={0};
    if(mask&PORT_LINK)link=power_read(bus,PORT_LINK,v);
    uint8_t port=!!(link.failed&PORT_LINK);
    if((link.ok&PORT_LINK) && (!c->have_port || c->port!=v->port.link)){
        c->port=v->port.link;
        c->have_port=true;
        // Never carry a previous attachment's readings into this one.
        dev->data.adc_data[0]=dev->data.adc_data[1]=dev->data.adc_data[3]=0;
        dev->data.fc_info.fast_charge_ind=0;
        v->port.volts=v->port.amps=v->port.watts=v->port.battery_amps=0;
        v->port.protocol=0;
        mask|=PORT_VI|PORT_PROTOCOL;
        acquisition_invalidate(bus,PORT_VI|PORT_PROTOCOL);
    }
    power_result direction={0};
    if(mask&PORT_DIRECTION)direction=power_read(bus,PORT_DIRECTION,v);
    uint8_t system=!!direction.failed;
    if(bus==2)bus_end(P_STATUS);
    if(control_active)mask|=PORT_VI;
    // Only the home view subscribes to die temperature. In deep sleep
    // idle converters are locked. Leave the request pending until wake
    // or a link change, without publishing a sample or touching the fan.
    bool idle=!control_active && c->have_port && !v->port.link && v->port.direction==2;
    if(idle && sleep_ctrl_get_state()==SLEEP_STATE_SLEEP){
        c->ic_deferred=true;
        mask&=~PORT_IC;
    }else{
        if(c->retried || c->ic_deferred)mask|=PORT_IC;
        c->ic_deferred=false;
    }
    uint8_t due=(mask>>2)&7;
    if(!bus && due)startup_mark(SW1_ADC_BEGIN);
    if(bus==2)bus_begin(P_ADC);
    power_result adc=power_read(bus,due<<2,v);
    if(bus==2)bus_end(P_ADC);
    if(!bus && due)startup_mark(SW1_ADC_END);
    uint8_t failed=adc.failed>>2;
    c->retried=(failed&IC_DUE) && !c->retried;
    bool protocol=mask&PORT_PROTOCOL;
    if(bus==2 && protocol)bus_begin(P_PROTOCOL);
    power_result proto={0};
    uint32_t extra=mask&(PORT_PROTOCOL|PORT_FAULTS|PORT_COULOMB);
    if(extra)proto=power_read(bus,extra,v);
    uint8_t status=!!(proto.failed&PORT_PROTOCOL);
    if(bus==2 && protocol)bus_end(P_PROTOCOL);
    power_result result={link.ok|direction.ok|adc.ok|proto.ok,
                         link.failed|direction.failed|adc.failed|proto.failed};
    port_profile(bus,mask,result.ok);
    acquisition_publish(bus,v,result,c->start);
#else
    uint8_t port=sw6306_read_port_status(dev);
    if(!port){
        uint8_t state=*(const unsigned char *)&dev->data.port_state;
        if(!c->have_port || c->port!=state){
            dev->data.adc_data[0]=dev->data.adc_data[1]=dev->data.adc_data[3]=0.0f;
            dev->data.fc_info.fast_charge_ind=0;
            if(c->have_port || c->slot)c->power=c->protocol=c->slot;
            c->port=state;
            c->have_port=true;
        }
    }
    uint8_t system=sw6306_read_system_status(dev);
    if(bus==2)bus_end(P_STATUS);
    uint8_t due=0;
    if(poll_due(c->slot,&c->power,POWER_SLOTS) || control_active)due|=POWER_DUE;
    if(poll_due(c->slot,&c->ic,TEMP_SLOTS))due|=IC_DUE;
    if(poll_due(c->slot,&c->ntc,TEMP_SLOTS))due|=NTC_DUE;
    if(!bus && due)startup_mark(SW1_ADC_BEGIN);
    if(bus==2)bus_begin(P_ADC);
    uint8_t failed=solis_sw6306_sample(dev,due);
    if(bus==2)bus_end(P_ADC);
    if(!bus && due)startup_mark(SW1_ADC_END);
    if(due&IC_DUE){
        if((failed&IC_DUE) && !c->retried){
            c->retried=true;
            c->ic=c->slot+1;
        }else c->retried=false;
    }
    bool protocol=poll_due(c->slot,&c->protocol,PROTOCOL_SLOTS);
    if(bus==2 && protocol)bus_begin(P_PROTOCOL);
    uint8_t status=protocol?sw6306_read_status_all(dev):0;
    if(bus==2 && protocol)bus_end(P_PROTOCOL);
#endif
    if(swap)dev->i2c_read=original;
#ifdef SOLIS_SERVICES
    if(swap2)dev->i2c_read=I2C3_ReadBytes;
#endif
    if(!bus){
        startup_sw1(SW1_PORT,port);
        startup_sw1(SW1_SYSTEM,system);
        startup_sw1(SW1_ADC,due?failed:0xff);
        startup_sw1(SW1_STATUS,protocol?status:0xff);
        if((due&IC_DUE) && !(failed&IC_DUE))startup_mark(SW1_IC_VALID);
    }
    volatile uint32_t *s=stats[bus];
    uint32_t now=xTaskGetTickCount();
    s[PORT_ERR]+=!!port;
    s[SYS_ERR]+=!!system;
    if(due&POWER_DUE){s[POWER]++;s[POWER_OK]+=!(failed&POWER_DUE);}
    if(due&IC_DUE){
        s[IC]++;
        if(!(failed&IC_DUE)){
            if(!s[IC_OK])s[IC_FIRST]=now;
            else if(now-s[IC_LAST]>s[IC_MAX])s[IC_MAX]=now-s[IC_LAST];
            s[IC_OK]++;
            s[IC_LAST]=now;
        }
    }
    if(due&NTC_DUE){s[NTC]++;s[NTC_OK]+=!(failed&NTC_DUE);}
    if(protocol){s[PROTO]++;s[PROTO_OK]+=!status;}
    s[NOW]=now;
    s[ROUNDS]++;
    stats[3][bus]=c->slot;
    if(!bus)stats[3][3]=reads[0].suspend_clock;
#ifdef SOLIS_SW1_GUARD
    if(!bus)sw1_guard_report(stats[3]+5);
#endif
}

void port_wait(port_clock_t *c,unsigned bus)
{
    uint32_t last=c->slot;

    uint32_t wait=poll_advance(c,xTaskGetTickCount());
    while(wait){
#ifdef SOLIS_SERVICES
        // Reserve the end of each slot for bus idle and the next port poll.
        // A 48-byte transfer alone needs about 5 ms at 100 kHz.
        if(!bus && receiver_active() && wait>12){
            vTaskDelay(2);
            if((int32_t)(c->start-xTaskGetTickCount())>10)receiver_service();
        }else
#endif
        vTaskDelay(wait);
        int32_t left=(int32_t)(c->start-xTaskGetTickCount());
        wait=left>0?(uint32_t)left:0;
    }
    // Another ready task may have occupied whole slots while we slept.
    uint32_t late=(xTaskGetTickCount()-c->start)/POLL_MS;
    c->start+=late*POLL_MS;
    c->slot+=late;
    stats[bus][SKIPS]+=c->slot-last-1;
}
