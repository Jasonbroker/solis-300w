// Scheduled Beta. All calls are made from the existing I2C owner tasks.
#include "port_sample.h"
#ifdef SOLIS_SERVICES
#include "acquisition.h"
#include "incidents.h"
#include "port_settings.h"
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
#include "sys_config.h"
#ifdef SOLIS_DEV_SLOT
#include "bms_link.h"
#endif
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
#ifdef SOLIS_SERVICES
static bool policy_io[2];
static bool starting;
static uint8_t pending_profile;
static uint32_t profile_written_at;
#ifdef SOLIS_DEV_SLOT
// Page 0 startup, 1..4 USB1/2 transitions, 5..7 USB1 fault/ADC, 8..10 USB2 fault/ADC.
static volatile uint32_t diag[SW_DIAG_PAGES][16];
// Pages 11..13: capture the bytes before Power Core masks reserved bits.
// Single owner per bus. No reads from USB, no extra I2C transactions.
static struct { uint8_t bytes[8]; bool valid; } protocol_rx[3];
static uint8_t observe_read(unsigned bus,uint8_t reg,uint8_t *buf,uint8_t len,uint8_t rc)
{
    if(!rc && reg==0x0e && len==8){
        __builtin_memcpy(protocol_rx[bus].bytes,buf,8);
        protocol_rx[bus].valid=true;
    }
    return rc;
}

static void protocol_snapshot(unsigned bus,SW6306_DeviceTypeDef *d,uint32_t now,uint32_t ok)
{
    volatile uint32_t *p=diag[SW_PROTOCOL_PAGE+bus];
    bool valid=(ok&PORT_PROTOCOL) && protocol_rx[bus].valid;
    p[0]=0; // USB may interrupt the owner. A zero header means no complete sample.
    p[1]++;
    p[2]=now;
    p[3]=valid?ok:ok&~PORT_PROTOCOL;
    p[4]=(ok&PORT_DIRECTION)?*(const uint8_t *)&d->data.sys_state |
          ((uint32_t)*(const uint8_t *)&d->data.typec_state<<8):0;
    if(ok&PORT_LINK)p[4]|=(uint32_t)*(const uint8_t *)&d->data.port_state<<16;
    for(unsigned i=0;i<2;i++){
        uint32_t value=0;
        if(valid)__builtin_memcpy(&value,protocol_rx[bus].bytes+4*i,4);
        p[5+i]=value;
        value=0;
        if(ok&PORT_VI)__builtin_memcpy(&value,&d->data.adc_data[i],4);
        p[7+i]=value;
    }
    p[9]=bus;
    p[0]=0x31525053; // SPR1, snapshot format only, not a protocol verdict
}
static void init_result(uint8_t reg,uint8_t len,uint8_t rc,bool write)
{
    volatile uint32_t *p=diag[0];
    p[write?2:1]++;
    if(rc){
        if(!p[3])p[3]=((write?2u:1u)<<24)|((uint32_t)reg<<16)|((uint32_t)len<<8)|rc;
        p[4]++;
    }
}
uint8_t *sw1_snapshot(unsigned page)
{
    static uint32_t copy[16];
    if(page>=SW_DIAG_PAGES)return NULL;
    for(unsigned i=0;i<16;i++)copy[i]=diag[page][i];
    return (uint8_t *)copy;
}
// Only completed regular status reads. The USB IRQ reads the header sequence
// before/after a dump. No extra bus traffic, flash writes or status clears.
static void track_status(unsigned bus,SW6306_DeviceTypeDef *d,uint32_t now)
{
    static uint32_t previous[2];
    unsigned n=diag[0][12+bus];
    uint32_t sample=*(const uint8_t *)&d->data.sys_state |
                    ((uint32_t)*(const uint8_t *)&d->data.typec_state<<8) |
                    ((uint32_t)*(const uint8_t *)&d->data.port_state<<16);
    if(n && sample==previous[bus])return;
    previous[bus]=sample;
    volatile uint32_t *p=diag[1+bus*2+(n/8)%2]+2*(n%8);
    p[0]=now;p[1]=sample|((n&255)<<24);
    diag[0][12+bus]=n+1;
}
#endif
#endif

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

#ifdef SOLIS_SERVICES
// Extra DMA checks are scoped to the phone request in the owning task.
static bool control_read[2];
void port_control_read(unsigned i,bool active){
    if(i<2)control_read[i]=active;
}
#endif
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
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
    if(!bus && starting && port->clkctrl==0xf0302bef)diag[0][5]++;
#endif
    r->complete=false;
    bool verify=reg==0x31;
#ifdef SOLIS_SERVICES
    if(policy_io[bus] || control_read[bus] || (!bus && (starting || reg==8)) || reg==0x40 || reg==0x48 ||
       reg==0x2a || reg==0x51 || reg==0x01 || reg==0x8b || reg==0xa2 || reg==0x86)verify=true;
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

#ifdef SOLIS_SERVICES
static uint8_t read_sw1_limits(uint8_t,uint8_t,uint8_t *,uint8_t);
static uint8_t policy_rx1(uint8_t a,uint8_t r,uint8_t *p,uint8_t n){return read_sample(0,a,r,p,n);}
static uint8_t policy_rx2(uint8_t a,uint8_t r,uint8_t *p,uint8_t n){return read_sample(1,a,r,p,n);}
int port_policy_transfer(unsigned i,unsigned op,const port_policy *edit,port_policy *actual,
                         port_profiles *profile,port_registers *regs)
{
    if(i>1)return op>=POLICY_GROUP?power_registers(i,op-POLICY_GROUP,regs):
        op==POLICY_PROFILES?power_profiles(i,profile):power_policy(i,op,edit,actual);
    SW6306_DeviceTypeDef *d=i?&SW6306_Dev2:&SW6306_Dev1;
    sw6306_i2c_read_t old=d->i2c_read;
    if(d->dev_addr!=0x78 || (i ? old!=I2C3_ReadBytes :
       (old!=I2C2_ReadBytes && old!=read_sw1_limits)))return POLICY_IO;
    policy_io[i]=true;
    d->i2c_read=i?policy_rx2:policy_rx1;
    int rc=op>=POLICY_GROUP?power_registers(i,op-POLICY_GROUP,regs):
        op==POLICY_PROFILES?power_profiles(i,profile):power_policy(i,op,edit,actual);
    d->i2c_read=old;
    policy_io[i]=false;
    return rc;
}
static bool diagnostic_reg(uint8_t reg)
{
    return reg==0x2a || reg==0x51 || reg==0x01 || reg==0x8b || reg==0xa2 || reg==0x86;
}
#endif

static uint8_t read_sw1(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    bool telemetry=((reg==0x1c || reg==0x18 || reg==0x31) && len==2) ||
                   (reg==0x0e && len==8) || ((reg==0x1a || reg==0x99) && len==1);
#ifdef SOLIS_SERVICES
    telemetry|=diagnostic_reg(reg);
#endif
    if(addr!=0x78 || !telemetry)return I2C2_ReadBytes(addr,reg,buf,len);
    uint8_t rc=read_sample(0,addr,reg,buf,len);
#if defined(SOLIS_SERVICES) && defined(SOLIS_DEV_SLOT)
    return observe_read(0,reg,buf,len,rc);
#else
    return rc;
#endif
}

#ifdef SOLIS_SERVICES
// Power Core reads CTRL before writing and 0x40..0x4f for verification,
// including rollback and non-default profiles at boot. Use SW1's guarded
// repeated START and keep each DMA within the eight-byte preparation bound.
// Preserve the whole register image for the existing comparison in Power Core.
static uint8_t read_sw1_limits(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    if(starting && addr==0x78 && len && len<=8){
        // The first 0x08 access, Type-C role and protocol RMW reads used to
        // run outside the protected sample timing. No retry of any transfer.
        uint8_t rc=read_sample(0,addr,reg,buf,len);
#ifdef SOLIS_DEV_SLOT
        init_result(reg,len,rc,false);
        if(!rc && reg==8)diag[0][6]=0x100u|buf[0];
#endif
        return rc;
    }
    if(control_read[0] && addr==0x78 && len<=8 && reg!=0x40)
        return read_sample(0,addr,reg,buf,len);
    if(addr!=0x78 || reg!=0x40 || (len!=1 && len!=16))
        return I2C2_ReadBytes(addr,reg,buf,len);
    for(unsigned offset=0;offset<len;offset+=8){
        uint8_t rc=read_sample(0,addr,reg+offset,buf+offset,len==1?1:8);
#ifdef SOLIS_DEV_SLOT
        if(starting)init_result(reg+offset,8,rc,false);
#endif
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

static uint8_t start_write(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    uint8_t rc=I2C2_WriteBytes(addr,reg,buf,len);
    if(!rc && addr==0x78 && reg==8 && len==1)pending_profile=buf[0];
#ifdef SOLIS_DEV_SLOT
    init_result(reg,len,rc,true);
    if(!rc && len){
        if(reg==8)diag[0][6]|=(0x100u|buf[0])<<10;
        if(reg==0x32)diag[0][7]=0x100|buf[0];
        if(reg==0x28)diag[0][8]=0x100|buf[0];
        if(reg==0x40)diag[0][9]=0x100|buf[0];
        if(reg==0x43 && len==8)diag[0][10]=0x100|buf[2];
        if(reg==0x4f)diag[0][11]=0x100|buf[0];
        if(reg==0x33)diag[0][14]=0x100|buf[0];
    }
#endif
    return rc;
}

uint8_t sw1_start(void)
{
    SW6306_DeviceTypeDef *d=&SW6306_Dev1;
    if(d->i2c_read!=read_sw1_limits || d->i2c_write!=I2C2_WriteBytes)
        return power_execute(USB_1,PORT_START,0,0);
    starting=true;
    pending_profile=0;
#ifdef SOLIS_DEV_SLOT
    diag[7][10]=g_sys_config.cell_count | ((uint32_t)g_sys_config.batt_type_idx<<8) |
                ((uint32_t)g_sys_config.power_type_idx<<16) | ((uint32_t)bt_mode()<<24);
#endif
    d->i2c_write=start_write;
    uint8_t rc=power_execute(USB_1,PORT_START,0,0);
    starting=false;
    d->i2c_write=I2C2_WriteBytes;
    if(rc)pending_profile=0;
    profile_written_at=xTaskGetTickCount();
#ifdef SOLIS_DEV_SLOT
    diag[0][15]=rc;
    diag[0][0]=0x32385753;
    // An exit-high-register success must not hide a previous bus failure.
    if(diag[0][3])return (uint8_t)diag[0][3];
#endif
    return rc;
}

// Read only in a fresh high register window. Never consume data when either
// the transfer or bank exit failed. No sleep or busy wait in the owner task.
static uint32_t profile_readback(SW6306_DeviceTypeDef *d)
{
    uint8_t actual=0,rc=sw6306_i2c_unlock(d),exit_rc=0;
    if(!rc){
        rc=sw6306_enter_high_reg(d);
        if(!rc)rc=read_sample(0,d->dev_addr,8,&actual,1);
        exit_rc=sw6306_exit_high_reg(d);
    }
    return actual | ((uint32_t)rc<<8) | ((uint32_t)exit_rc<<16);
}

// A cold write can return the OLD byte if read before leaving that bank.
// Let the rest of startup finish. Verify once on a later, idle poll and
// never replay charge settings or reset the port in response to BLE.
static void verify_profile(SW6306_DeviceTypeDef *d,uint32_t now)
{
    if(!pending_profile || now-profile_written_at<500u)return;
    uint8_t expected=pending_profile;
    pending_profile=0;
    uint32_t value=profile_readback(d);
    uint8_t result=(uint8_t)(value>>8);
    if(!result)result=(uint8_t)(value>>16);
    if(!result && value!=expected)result=1;
    if(result)startup_sw1(SW1_INIT,result);
#ifdef SOLIS_DEV_SLOT
    diag[5][15]=now;
    if(!(value>>8))diag[0][6]|=(0x100u|value)<<20;
    diag[0][15]|=(uint32_t)result<<8;
#endif
}

#ifdef SOLIS_DEV_SLOT
// One independent readback after the saved BMS delivers live telemetry.
// Do not infer charge settings from a nearby pack. No profile write, no
// restart on reconnect. All I2C transactions stay on the USB1 owner task.
static void check_bms_profile(SW6306_DeviceTypeDef *d,uint32_t now)
{
    volatile uint32_t *p=diag[7];
    if(p[15] || !bt_mode() || g_sw6306_config_dirty)return;
    bms_info s;
    bt_copy(&s);
    if(s.state!=BMS_LIVE)return;
    bms_id saved=bt_saved();
    if(__builtin_memcmp(&saved,&s.id,sizeof saved))return;
    p[11]=g_sys_config.cell_count | ((uint32_t)g_sys_config.batt_type_idx<<8) |
          ((uint32_t)g_sys_config.power_type_idx<<16) | ((uint32_t)s.cells<<24);
    p[12]=now;
    p[13]=s.mv;
    p[14]=profile_readback(d);
    p[15]=1;
}

// Preserve independent USB1 and USB2 faults across unplug. Read the normal register bank once
// per rising edge, on the owning task, before any further ADC conversions.
// Never acknowledge a fault, retry a write or change a protection threshold.
static uint8_t fault_active[2];
static bool capture_cause(unsigned bus,SW6306_DeviceTypeDef *d,uint32_t now,port_value *out)
{
    volatile uint32_t *p=diag[5+3*bus];
    p[0]=0;
    p[1]=now;
    p[2]++;
    uint8_t raw[3]={0};
    uint8_t rc=read_sample(bus,d->dev_addr,0x2a,raw,3);
    p[3]=(uint32_t)rc<<24 | (uint32_t)raw[2]<<16 | (uint32_t)raw[1]<<8 | raw[0];
    p[4]=*(uint8_t *)&d->data.sys_state | ((uint32_t)*(uint8_t *)&d->data.typec_state<<8) |
         ((uint32_t)*(uint8_t *)&d->data.port_state<<16);
    // Last normal samples, with separate capture times for each group.
    for(unsigned i=0;i<10;i++)p[5+i]=diag[7+3*bus][i];
    if(rc)return false;
    // Share the existing trace transaction with diagnostics and the journal.
    // The last two bits of REG2C form a single key-event field.
    uint32_t flags=(raw[0]&127u) | ((uint32_t)raw[1]<<7) | ((uint32_t)raw[2]<<15);
    for(unsigned j=0;j<20;j++)out->exceptions[j]=(flags>>j)&1u;
    out->exceptions[20]=raw[2]>>6;
    return true;
}
static void sample_context(unsigned bus,SW6306_DeviceTypeDef *d,uint32_t now,uint32_t ok,bool capture)
{
    volatile uint32_t *live=diag[7+3*bus];
    for(unsigned i=0;i<6;i++){
        unsigned group=i<4?0:i-3;
        if(ok&(PORT_VI<<group)){
            uint32_t value;
            __builtin_memcpy(&value,&d->data.adc_data[i],sizeof value);
            live[group]=now;
            live[3+i]=value;
            live[9]|=PORT_VI<<group;
        }
    }
    if(!capture)return;
    volatile uint32_t *p=diag[6+3*bus];
    for(unsigned i=0;i<9;i++)p[i]=live[i];
    p[9]=ok;
    uint8_t cfg[16]={0};
    uint8_t first=read_sample(bus,d->dev_addr,0x40,cfg,8);
    uint8_t second=first?255:read_sample(bus,d->dev_addr,0x48,cfg+8,8);
    p[10]=first | ((uint32_t)second<<8);
    for(unsigned i=0;i<4;i++){
        uint32_t value;
        __builtin_memcpy(&value,cfg+4*i,sizeof value);
        p[11+i]=value;
    }
    p[15]=diag[5+3*bus][2];
    diag[5+3*bus][0]=0x38305753;
}
#endif

#ifdef SOLIS_SERVICES
uint8_t sw2_control_read(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len){
    if(addr==0x78 && len<=8)return read_sample(1,addr,reg,buf,len);
    return I2C3_ReadBytes(addr,reg,buf,len);
}
#endif

// USB2 only changes timing for the ADC result, never the channel selector.
static uint8_t read_sw2(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
#ifdef SOLIS_DEV_SLOT
    if(addr==0x78 && reg==0x0e && len==8)
        return observe_read(1,reg,buf,len,I2C3_ReadBytes(addr,reg,buf,len));
#endif
    if(addr!=0x78 || ((reg!=0x31 || len!=2) && !diagnostic_reg(reg)))return I2C3_ReadBytes(addr,reg,buf,len);
    return read_sample(1,addr,reg,buf,len);
}
#ifdef SOLIS_DEV_SLOT
static uint8_t read_sw3_status(uint8_t addr,uint8_t reg,uint8_t *buf,uint8_t len)
{
    uint8_t rc=I2C4_SW_ReadBytes(addr,reg,buf,len);
    return addr==0x78?observe_read(2,reg,buf,len,rc):rc;
}
#endif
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
        v->port.battery_volts=0;
        mask|=PORT_VI|PORT_PROTOCOL;
        acquisition_invalidate(bus,PORT_VI|PORT_PROTOCOL|PORT_RATING|PORT_DIRECTION);
    }
    power_result direction={0};
    if(mask&PORT_DIRECTION)direction=power_read(bus,PORT_DIRECTION,v);
    bool capture=false,captured_faults=false;
#ifdef SOLIS_DEV_SLOT
    if(bus<2 && (direction.ok&PORT_DIRECTION) && (link.ok&PORT_LINK))
        track_status(bus,dev,c->start);
    if((swap || swap2) && (direction.ok&PORT_DIRECTION)){
        unsigned fault=*(const uint8_t *)&dev->data.sys_state & 0xc0;
        capture=(fault & ~fault_active[bus])!=0;
        fault_active[bus]=fault;
        if(capture){
            captured_faults=capture_cause(bus,dev,c->start,&v->port);
            mask|=PORT_VI|PORT_IC|PORT_NTC;
        }
    }
#endif
    uint8_t system=!!direction.failed;
    if(bus==2)bus_end(P_STATUS);
    if(control_active)mask|=PORT_VI;
    // Only the home view subscribes to die temperature. In deep sleep
    // idle converters are locked. Leave the request pending until wake
    // or a link change, without publishing a sample or touching the fan.
    bool idle=!control_active && c->have_port && !v->port.link && v->port.direction==2;
    if(!bus && (g_sw6306_config_dirty&1))pending_profile=0;
    if(!bus && swap && idle && (link.ok&PORT_LINK) && (direction.ok&PORT_DIRECTION) &&
       !*(const uint8_t *)&dev->data.sys_state && !*(const uint8_t *)&dev->data.typec_state &&
       !receiver_active() && sleep_ctrl_get_state()==SLEEP_STATE_AWAKE){
        if(pending_profile)verify_profile(dev,c->start);
#ifdef SOLIS_DEV_SLOT
        else check_bms_profile(dev,c->start);
#endif
    }
    if(idle && !capture && sleep_ctrl_get_state()==SLEEP_STATE_SLEEP){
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
#ifdef SOLIS_DEV_SLOT
    if(bus<2)sample_context(bus,dev,c->start,adc.ok,capture);
#endif
    uint8_t failed=adc.failed>>2;
    c->retried=(failed&IC_DUE) && !c->retried;
    bool protocol=mask&PORT_PROTOCOL;
    if(bus==2 && protocol)bus_begin(P_PROTOCOL);
    power_result proto={0};
    uint32_t extra=mask&(PORT_FIELDS&~(PORT_LINK|PORT_DIRECTION|PORT_VI|PORT_IC|PORT_NTC));
#ifdef SOLIS_DEV_SLOT
    bool tap3=protocol && bus==2 && original==I2C4_SW_ReadBytes;
    if(protocol)protocol_rx[bus].valid=false;
    if(tap3)dev->i2c_read=read_sw3_status;
#endif
    if(captured_faults)extra&=~PORT_FAULTS;
    if(extra)proto=power_read(bus,extra,v);
    if(captured_faults)proto.ok|=PORT_FAULTS;
#ifdef SOLIS_DEV_SLOT
    if(tap3)dev->i2c_read=original;
#endif
    uint8_t status=!!(proto.failed&PORT_PROTOCOL);
    if(bus==2 && protocol)bus_end(P_PROTOCOL);
    power_result result={link.ok|direction.ok|adc.ok|proto.ok,
                         link.failed|direction.failed|adc.failed|proto.failed};
#ifdef SOLIS_DEV_SLOT
    if(protocol)protocol_snapshot(bus,dev,c->start,result.ok);
#endif
    port_profile(bus,mask,result.ok);
    acquisition_publish(bus,v,result,c->start);
    if(incident_port(bus,&v->port,result,xTaskGetTickCount()))
        request_once(bus,PORT_FAULTS);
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
