#include "xt30_counter.h"
#include "energy_log.h"
#include "recording.h"

#include <string.h>
#ifdef SOLIS_SIM
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#else
#include "FreeRTOS.h"
#include "task.h"
#endif
#include "../src/xt30.h"
#include "../src/wall_clock.h"
#ifdef SOLIS_DEV_SLOT
#include "spi_flash.h"
#include "../loader/loader.h"

// The storage task owns this bus after Next BL confirmation. Keep both loader sectors
// and the volume header untouched. Each 64-byte checkpoint fits a NOR page.
typedef struct {
    uint32_t magic,seq;
    xt_totals value;
    uint32_t saved,reserved,crc,seal;
} checkpoint;
enum { SECTOR_BYTES=4096, COUNT=2*SECTOR_BYTES/sizeof(checkpoint),
       TAG=0x31504358, XT_SEAL=0x21444e45 };
_Static_assert(sizeof(checkpoint)==64 && SPI_FLASH_SECTOR_SIZE==SECTOR_BYTES,"XT30 layout");
static uint32_t base,sequence;
static int latest=-1;
#endif
static uint32_t last_save;
static xt_counter_state state;
static xt_totals total;
static bool previous,pending;
static uint32_t tick;
static int32_t current, voltage;

static void add(bool charging,uint64_t charge,uint64_t energy){
    if(charging){
        total.in_ua_ms+=charge;
        total.in_uw_ms+=energy;
    }else{
        total.out_ua_ms+=charge;
        total.out_uw_ms+=energy;
    }
}

// Integrate linearly interpolated I(t) and V(t)*I(t). Split at the
// estimated zero crossing to preserve both directional totals.
static void integrate(uint32_t dt,int32_t uv,int32_t ua){
    uint32_t a=current<0?-current:current,b=ua<0?-ua:ua;
    if(!dt || !(a+b))return;
    if((current<0 && ua>0) || (current>0 && ua<0)){
        uint64_t sum=a+b;
        uint64_t first=(uint64_t)a*a*dt/(2*sum);
        uint64_t second=(uint64_t)b*b*dt/(2*sum);
        uint32_t zero_uv=((uint64_t)voltage*b+(uint64_t)uv*a)/sum;
        add(current>0,first,first*(2*voltage+zero_uv)/3000000);
        add(ua>0,second,second*(2*uv+zero_uv)/3000000);
    }else{
        // At most 36 V, 20.5 A and 2000 ms. Products fit in uint64_t.
        uint64_t work=(uint64_t)a*(2*voltage+uv)+(uint64_t)b*(voltage+2*uv);
        add(current>0 || ua>0,(uint64_t)(a+b)*dt/2,work*dt/6000000);
    }
}

// Called under the acquisition lock. No storage, RTC reads or UI work here.
void xt_counter_sample(uint32_t now,bool valid,int32_t uv,int32_t ua){
    if(!total.enabled || !xt30_internal() || !valid || uv<5000000 || uv>36000000 ||
       ua< -20500000 || ua>20500000){
        previous=false;
        return;
    }
    uint32_t dt=now-tick;
    if(ua>-10000 && ua<10000)ua=0;
    if(previous && dt<=RECORD_GAP_MS)integrate(dt,uv,ua);
    tick=now;
    current=ua;
    voltage=uv;
    previous=true;
}
xt_counter_state xt_counter_read(xt_totals *snapshot){
    taskENTER_CRITICAL();
    *snapshot=total;
    xt_counter_state result=state;
    taskEXIT_CRITICAL();
    return result;
}
#ifdef SOLIS_DEV_SLOT
static uint32_t crc(const checkpoint *p){
    const uint8_t *s=(const uint8_t *)p;
    uint32_t c=~0u;
    for(unsigned i=0;i<sizeof(*p)-8;i++){
        c^=s[i];
        for(unsigned j=0;j<8;j++)c=(c>>1)^((c&1)?0xedb88320u:0);
    }
    return ~c;
}
static uint32_t address(unsigned n){return base+n*sizeof(checkpoint);}
static bool read_slot(unsigned n,checkpoint *p){
    checkpoint other;
    memset(p,0,sizeof *p);
    memset(&other,255,sizeof other);
    spi_flash_read(address(n),(uint8_t*)p,sizeof *p);
    spi_flash_read(address(n),(uint8_t*)&other,sizeof other);
    return !memcmp(p,&other,sizeof other);
}
static bool empty(const checkpoint *p){
    const uint8_t *s=(const uint8_t *)p;
    for(unsigned i=0;i<sizeof *p;i++)if(s[i]!=255)return false;
    return true;
}
static bool valid_slot(const checkpoint *p){
    return p->magic==TAG && p->seal==XT_SEAL && p->value.enabled<=1 && p->crc==crc(p);
}
static bool stable(void){
    boot_state s;
    return state_load(&s) && s.sequence && s.phase==STABLE && s.slot==SOLIS_DEV_SLOT &&
           (g_spi_flash_size==(8u<<20) || g_spi_flash_size==(16u<<20));
}
static bool restore(void){
    if(!stable())return false;
    base=g_spi_flash_size-4*SECTOR_BYTES;
    xt_totals v={0};
    for(unsigned i=0;i<COUNT;i++){
        checkpoint p;
        if(!read_slot(i,&p))return false;
        if(empty(&p))continue;
        if(!valid_slot(&p)){
            // Interrupted append. A foreign sector is never ours to erase.
            if(p.magic!=TAG || p.seal==XT_SEAL)return false;
            continue;
        }
        if(latest<0 || (int32_t)(p.seq-sequence)>0){
            sequence=p.seq;
            latest=i;
            v=p.value;
        }
    }
    taskENTER_CRITICAL();
    total=v;
    previous=false;
    taskEXIT_CRITICAL();
    return true;
}
static bool save(xt_totals v,uint32_t saved){
    if(!stable() || base!=g_spi_flash_size-4*SECTOR_BYTES)return false;
    unsigned i=(latest+1)%COUNT;
    checkpoint p;
    // Skip a torn page. Reclaim only the other sector with verified ownership.
    for(;;){
        if(!read_slot(i,&p))return false;
        if(empty(&p))break;
        if(i%(COUNT/2)==0){
            if(latest<0){
                if(i==0){i++;continue;}
                return false;
            }
            if((unsigned)latest/(COUNT/2)==i/(COUNT/2))return false;
            for(unsigned j=i;j<i+COUNT/2;j++){
                if(!read_slot(j,&p))return false;
                if(!empty(&p) && !valid_slot(&p) && !(p.magic==TAG && p.seal!=XT_SEAL))return false;
            }
            spi_flash_sector_erase(address(i));
            if(spi_flash_wait_busy())return false;
            for(unsigned j=i;j<i+COUNT/2;j++)if(!read_slot(j,&p) || !empty(&p))return false;
            break;
        }
        i=(i+1)%COUNT;
    }
    checkpoint next={.magic=TAG,.seq=sequence+1,.value=v,.saved=saved,.seal=UINT32_MAX};
    next.crc=crc(&next);
    spi_flash_write(address(i),(uint8_t*)&next,sizeof next-4);
    if(spi_flash_wait_busy() || !read_slot(i,&p) || memcmp(&p,&next,sizeof p))return false;
    next.seal=XT_SEAL;
    spi_flash_write(address(i)+sizeof next-4,(uint8_t*)&next.seal,4);
    if(spi_flash_wait_busy() || !read_slot(i,&p) || memcmp(&p,&next,sizeof p))return false;
    latest=i;
    sequence=next.seq;
    return true;
}
#else
// The factory loader has no reserved checkpoint sectors. Keep session totals in RAM.
static bool restore(void){return true;}
static bool save(xt_totals v,uint32_t saved){(void)v;(void)saved;return true;}
#endif
// The settings screen only changes the RAM snapshot. Keep accepting valid
// samples during slow NOR operations, including a sector rollover.
bool xt_counter_change(bool enable,bool reset){
    uint32_t started=enable?wall_now():0;
    taskENTER_CRITICAL();
    bool allowed=state==XT_READY && (!enable || xt30_internal());
    if(allowed){
        if(reset)total=(xt_totals){0};
        if(enable && !total.started && !total.in_ua_ms && !total.out_ua_ms)
            total.started=started;
        total.enabled=enable;
        previous=false;
        pending=true;
    }
    taskEXIT_CRITICAL();
    return allowed;
}
void xt_counter_storage_failed(void){
    taskENTER_CRITICAL();
    state=XT_STORAGE_ERROR;
    total.enabled=0;
    pending=previous=false;
    taskEXIT_CRITICAL();
}
void xt_counter_poll(uint32_t now){
    if(state==XT_WAIT){
        if(!restore()){xt_counter_storage_failed();return;}
        taskENTER_CRITICAL();
        state=XT_READY;
        last_save=now;
        taskEXIT_CRITICAL();
    }
    taskENTER_CRITICAL();
    if(total.enabled && !xt30_internal()){
        total.enabled=0;
        previous=false;
        pending=true;
    }
    bool due=state==XT_READY && (pending || (total.enabled && now-last_save>=60000));
    xt_totals v={0};
    uint32_t saved=0;
    if(due){
        v=total;
        // Clear before the write. A reset or pause preempting save() must
        // survive and be written by the very next storage pass.
        pending=false;
        last_save=now;
        bool dated;
        saved=energy_stamp(now,&dated);
        if(!dated)saved=0;
    }
    taskEXIT_CRITICAL();
    if(due && !save(v,saved))xt_counter_storage_failed();
}
#ifdef SOLIS_SIM
void xt_counter_reboot(void){
    state=XT_WAIT;
    pending=false;
    #ifdef SOLIS_DEV_SLOT
    latest=-1;
    sequence=0;
    #endif
    total=(xt_totals){0};
    previous=false;
    xt_counter_poll(0);
}
#endif
