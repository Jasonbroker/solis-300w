// No internal flash API here. Flash above the factory scratch range is
// potentially occupied by a FAT volume. Reserve the final two sectors only
// on a blank device. A foreign volume, uncertain capacity or a busy part
// fails closed. Never initialise or reformat the SDK virtual disk.
#include "loader.h"
#include "spi_flash.h"
#include <string.h>

#define SECTOR SPI_FLASH_SECTOR_SIZE
#define FIRST SPI_FLASH_MSC_START_ADDR
#define MAGIC 0x324c4253u
#define SEAL  0x214b4f53u
typedef struct {
    uint32_t magic, format;
    boot_state state;
    uint32_t crc, seal;
} record;
_Static_assert(sizeof(record)==28 && SECTOR==4096 && FIRST==0x400000,"journal layout");

static uint32_t checksum(const record *r){
    uint32_t c=~0u;
    const uint8_t *p=(const uint8_t*)r;
    for(unsigned i=0;i<sizeof(*r)-8;i++){
        c^=p[i];
        for(unsigned k=0;k<8;k++)c=(c>>1)^((c&1)?0xedb88320u:0);
    }
    return ~c;
}
static bool valid(const record *r){
    return r->seal==SEAL && r->magic==MAGIC && r->format==1 &&
        r->state.slot<2 && r->state.phase<=TRANSFER &&
        r->crc==checksum(r);
}
static bool geometry(void){
    if(!g_spi_flash_ready || spi_flash_wait_busy())return false;
    uint32_t id=spi_flash_read_id(), n=id&255u;
    return (n==23 || n==24) && g_spi_flash_size==(1u<<n) &&
        (id>>16)==0xef && ((id>>8&255)==0x40 || (id>>8&255)==0x60);
}
static uint32_t sector(unsigned index){
    return g_spi_flash_size-(2-index)*SECTOR;
}
static bool blank(uint32_t start,uint32_t end){
    uint8_t buf[256];
    for(;start<end;start+=sizeof buf){
        memset(buf,0,sizeof buf);
        spi_flash_read(start,buf,sizeof buf);
        for(unsigned i=0;i<sizeof buf;i++)if(buf[i]!=255)return false;
    }
    return true;
}
static bool read_record(unsigned i, record *r){
    record check;
    memset(r,0,sizeof *r);
    memset(&check,255,sizeof check);
    spi_flash_read(sector(i),(uint8_t*)r,sizeof *r);
    spi_flash_read(sector(i),(uint8_t*)&check,sizeof check);
    return !memcmp(&check,r,sizeof check);
}
bool state_load(boot_state *s){
    if(!geometry() || !blank(FIRST,FIRST+SECTOR))return false;
    record a,b;
    if(!read_record(0,&a)||!read_record(1,&b))return false;
    bool va=valid(&a),vb=valid(&b);
    if(!va&&!vb){
        if(!blank(sector(0),g_spi_flash_size)||!geometry())return false;
        *s=(boot_state){0,0,STABLE};
        return true;
    }
    // Even sequences belong in sector 0, odd sequences in sector 1.
    if((va && (a.state.sequence&1)) || (vb && !(b.state.sequence&1)))return false;
    if(va&&vb && a.state.sequence+1!=b.state.sequence && b.state.sequence+1!=a.state.sequence)
        return false;
    *s=(!va || (vb && a.state.sequence+1==b.state.sequence))?b.state:a.state;
    return true;
}
#ifdef SOLIS_DEV_SLOT
// Scan a virgin volume incrementally from the UI task. At 50 ms intervals
// this costs 3-10 seconds of boot time without one multi-MB blocking read.
static uint32_t checked, capacity;
#ifdef NOR_TEST
void reset_scan(void){checked=capacity=0;}
#endif
bool developer_storage_ready(void){
    if(!checked){
        boot_state s;
        if(!state_load(&s))return false;
        if(s.sequence)return true;
        capacity=g_spi_flash_size;
        checked=FIRST;
    }
    if(!capacity || !geometry() || capacity!=g_spi_flash_size)return false;
    uint32_t end=checked+65536;
    if(end>capacity)end=capacity;
    if(!blank(checked,end)){
        capacity=0; // Occupied. Do not scan the same data again every tick.
        return false;
    }
    checked=end;
    return end==capacity;
}
#endif

#ifdef BL2_FIRST_A
bool first_storage_empty(void){
    if(!geometry())return false;
    uint32_t n=g_spi_flash_size;
    return blank(FIRST,n) && geometry() && n==g_spi_flash_size;
}
#endif

bool state_save(boot_state *s,enum phase phase,unsigned slot){
    boot_state latest;
    if(slot>1 || phase>TRANSFER || !state_load(&latest) || memcmp(s,&latest,sizeof latest))
        return false;
    // Ordinary BL2 cannot create a reservation. Standalone first install
    // may seal slot A only after a full scan and successful signature check.
#ifdef SOLIS_DEV_SLOT
    if(!s->sequence && (phase!=REQUEST || checked!=g_spi_flash_size ||
                        capacity!=g_spi_flash_size))return false;
#elif defined(BL2_FIRST_A)
    if(!s->sequence && (phase!=STABLE || slot || !first_storage_empty()))return false;
#else
    if(!s->sequence)return false;
#endif
    if(!geometry())return false;
    record next={MAGIC,1,{s->sequence+1,slot,phase},0,SEAL},readback;
    next.crc=checksum(&next);
    unsigned index=next.state.sequence&1;
    uint32_t base=sector(index);
    // A sector from the other journal generation is safe to reclaim.
    if(!read_record(index,&readback))return false;
    if(!blank(base,base+SECTOR)){
        // Only erase sectors belonging to this journal, never unknown contents.
        // A torn first word can still have erased (1) bits. The other
        // sector must have passed state_load before we may reclaim this one.
        if(!s->sequence || (readback.magic & MAGIC)!=MAGIC)return false;
        if(!blank(base+256,base+SECTOR))return false;
        spi_flash_sector_erase(base);
        if(spi_flash_wait_busy()||!blank(base,base+SECTOR))return false;
    }
    spi_flash_write(base,(uint8_t*)&next,sizeof next-4);
    if(spi_flash_wait_busy() || !read_record(index,&readback) ||
       memcmp(&readback,&next,sizeof next-4) || readback.seal!=UINT32_MAX)return false;
    spi_flash_write(base+sizeof next-4,(uint8_t*)&next.seal,4);
    if(spi_flash_wait_busy()||!read_record(index,&readback)||
       memcmp(&next,&readback,sizeof next))return false;
    *s=next.state;
    return true;
}

#ifdef SOLIS_DEV_SLOT
_Static_assert(SOLIS_DEV_SLOT==0 || SOLIS_DEV_SLOT==1,"bad slot");
bool developer_request(void){
    boot_state s;
    return !app_uid_verify_check() && state_load(&s) && s.phase==STABLE &&
           s.slot==SOLIS_DEV_SLOT && state_save(&s,REQUEST,s.slot);
}
bool developer_switch(void){
    boot_state s;
    if(app_uid_verify_check() || !state_load(&s) || !s.sequence ||
       s.phase!=STABLE || s.slot!=SOLIS_DEV_SLOT)return false;
    // Reject an empty / wrong-slot header before reboot. Only the installed
    // Next BL verifies the complete signature and vectors before a trial.
    const unsigned other=SOLIS_DEV_SLOT^1;
#ifdef NOR_TEST
    const uint8_t *image=slot_data(other);
#else
    const uint8_t *image=(const uint8_t *)(uintptr_t)slot_base(other);
#endif
    uint32_t base, length;
    memcpy(&base,image+72,sizeof base);
    memcpy(&length,image+76,sizeof length);
    if(memcmp(image+64,"SLV7BL2\1",8) || base!=slot_base(other) ||
       length<HEADER+524 || length>SLOT_LEN || length%4)return false;
    // Retain the last confirmed slot through PENDING and TRIAL, exactly
    // like a completed USB transfer. No erase or write to either APP.
    return state_save(&s,PENDING,s.slot);
}
bool developer_confirm(void){
    boot_state s;
    if(app_uid_verify_check() || !state_load(&s))return false;
    if(s.phase==TRIAL && s.slot!=SOLIS_DEV_SLOT)
        return state_save(&s,STABLE,SOLIS_DEV_SLOT);
    return s.phase==STABLE && s.slot==SOLIS_DEV_SLOT;
}
#endif
