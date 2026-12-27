#ifdef SOLIS_DEV_SLOT
#include "loader.h"
#include "xt30_counter.h"
#include "spi_flash.h"
#include <assert.h>
#include <string.h>
uint32_t g_spi_flash_size=8u<<20;
static uint8_t nor[8192];
static bool initialized;
static bool interrupt_commit,pause_during_write;
static unsigned writes;
bool state_load(boot_state *s){
    if(!initialized){memset(nor,255,sizeof nor);initialized=true;}
    *s=(boot_state){1,SOLIS_DEV_SLOT,STABLE};
    return true;
}
uint8_t spi_flash_wait_busy(void){return 0;}
static uint8_t *at(uint32_t addr,uint32_t n){
    uint32_t offset=addr-(g_spi_flash_size-16384);
    assert(offset<sizeof nor && n<=sizeof nor-offset);
    return nor+offset;
}
void spi_flash_read(uint32_t a,uint8_t *p,uint32_t n){memcpy(p,at(a,n),n);}
void spi_flash_write(uint32_t a,uint8_t *p,uint32_t n){
    writes++;
    if(pause_during_write){
        pause_during_write=false;
        assert(xt_counter_change(false,false));
    }
    if(interrupt_commit && n==4){interrupt_commit=false;return;}
    assert(a%256+n<=256);
    uint8_t *q=at(a,n);
    for(unsigned i=0;i<n;i++){assert(q[i]==255);q[i]&=p[i];}
}
void spi_flash_sector_erase(uint32_t a){assert(a%4096==0);memset(at(a,4096),255,4096);}

#include "xt30.h"
void xt_counter_reboot(void);
void check_xt30_storage(void){
    xt_totals t;
    xt_counter_poll(0);
    assert(xt_counter_read(&t)==XT_READY && !t.enabled);
    assert(!xt_counter_change(true,false));
    xt30_set_internal(true);
    assert(xt_counter_change(true,false));
    assert(writes==0);
    // Linear reversal +3 A to -1 A over 1 s: 750 ms in, 250 ms out.
    xt_counter_sample(0,true,15000000,3000000);
    xt_counter_sample(1000,true,15000000,-1000000);
    xt_counter_read(&t);
    assert(t.in_ua_ms==1125000000 && t.out_ua_ms==125000000);
    assert(t.in_uw_ms==16875000000ull && t.out_uw_ms==1875000000);
    xt_counter_sample(2000,true,15000000,1000000);
    xt_counter_read(&t);
    assert(t.in_ua_ms==1375000000 && t.out_ua_ms==375000000);
    assert(xt_counter_change(true,true));
    xt_counter_sample(0,true,14000000,-1000000);
    xt_counter_sample(1000,true,16000000,-1000000);
    xt_counter_read(&t);
    assert(!t.in_ua_ms && t.out_ua_ms==1000000000 && t.out_uw_ms==15000000000ull);
    assert(xt_counter_change(true,true));
    xt_counter_sample(UINT32_MAX-499,true,15000000,40000);
    xt_counter_sample(500,true,15000000,40000);
    xt_counter_sample(500,true,15000000,9999);
    xt_counter_sample(1500,true,15000000,-9999);
    xt_counter_sample(1700,false,0,0);
    xt_counter_sample(2000,true,15000000,1000000);
    xt_counter_sample(5000,true,15000000,-40000);
    xt_counter_sample(6000,true,15000000,-40000);
    xt_counter_poll(60000);
    xt_counter_reboot();
    assert(xt_counter_read(&t)==XT_READY && t.enabled);
    assert(t.in_ua_ms==40000000 && t.out_ua_ms==40000000);
    for(unsigned i=1;i<=260;i++){
        xt_counter_sample(i*60000-1000,true,15000000,10000);
        xt_counter_sample(i*60000,true,15000000,10000);
        xt_counter_poll(i*60000);
    }
    interrupt_commit=true;
    unsigned before=writes;
    assert(xt_counter_change(false,true));
    assert(writes==before);
    xt_counter_poll(261*60000);
    assert(xt_counter_read(&t)==XT_STORAGE_ERROR && !t.enabled);
    xt_counter_reboot();
    assert(xt_counter_read(&t)==XT_READY && t.enabled);
    assert(t.in_ua_ms==2640000000ull && t.out_ua_ms==40000000);
    assert(xt_counter_change(true,false));
    pause_during_write=true;
    xt_counter_poll(100);
    assert(!pause_during_write && xt_counter_read(&t)==XT_READY && !t.enabled);
    xt_counter_poll(200);
    xt_counter_reboot();
    assert(xt_counter_read(&t)==XT_READY && !t.enabled && t.in_ua_ms==2640000000ull);
    assert(xt_counter_change(false,true));
    xt_counter_poll(100);
    xt_counter_reboot();
    assert(xt_counter_read(&t)==XT_READY && !t.enabled && !t.in_ua_ms && !t.out_ua_ms);
    xt30_set_internal(false);
    memset(nor,255,sizeof nor);
    nor[0]=0x77;
    xt_counter_reboot();
    assert(xt_counter_read(&t)==XT_STORAGE_ERROR && nor[0]==0x77);
    memset(nor,255,sizeof nor);
    xt_counter_reboot();
}
#endif
