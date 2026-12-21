// Compile the *actual* state machine + receiver against in-memory devices.
#include <assert.h>
#include <string.h>
#include "loader.h"
#include "spi_flash.h"

uint8_t g_spi_flash_ready;
uint32_t g_spi_flash_size;
static uint8_t ext[16<<20], internal[2][SLOT_LEN];
static int cut, writes, authorised;
static uint32_t part;
static receiver r;
static int running, blocks;
extern void reset_scan(void);
extern bool request_b(void),confirm_b(void);
unsigned app_uid_verify_check(void){return !authorised;}
uint8_t spi_flash_wait_busy(void){return 0;}
uint32_t spi_flash_read_id(void){return part;}
void spi_flash_read(uint32_t addr,uint8_t *data,uint32_t n){
    assert(addr>=SPI_FLASH_MSC_START_ADDR && addr+n<=g_spi_flash_size);
    memcpy(data,ext+addr,n);
}
void spi_flash_sector_erase(uint32_t addr){
    assert(addr>=g_spi_flash_size-8192 && addr%4096==0 && addr+4096<=g_spi_flash_size);
    if(cut==0)return;
    ++writes;
    memset(ext+addr,255,4096);
}
void spi_flash_write(uint32_t addr,uint8_t *data,uint32_t n){
    assert(addr>=g_spi_flash_size-8192 && addr+n<=g_spi_flash_size && (addr%256)+n<=256);
    ++writes;
    for(unsigned i=0;i<n;i++){
        if(!cut)return;
        if(cut>0)--cut;
        assert((ext[addr+i]&data[i])==data[i]);
        ext[addr+i]&=data[i];
    }
}
const uint8_t *slot_data(unsigned slot){assert(slot<2);return internal[slot];}
void slot_guard(unsigned target){
    boot_state s;
    assert(state_load(&s) && s.phase==TRANSFER && s.slot==(target^1));
    assert(image_valid(s.slot));
    running=(int)s.slot;
}
int select_test(unsigned target){
    if(r.first || r.status!=WAITING || r.offset || target>1)return 0;
    r.rewrite=target==r.state.slot;
    return 1;
}
bool slot_write(unsigned slot,uint32_t offset,const uint8_t *frame){
    assert(slot<2 && slot!=(unsigned)running && offset%FRAME==0 && offset+FRAME<=SLOT_LEN);
    blocks++;
    if(offset%PAGE==0)memset(internal[slot]+offset,255,PAGE);
    memcpy(internal[slot]+offset,frame,FRAME);
    return true;
}
void reset_test(const uint8_t *image,int n,int mb){
    assert(n>0 && (unsigned)n<=SLOT_LEN && (mb==8||mb==16));
    memset(ext,255,sizeof ext);
    memset(internal,255,sizeof internal);
    memcpy(internal[0],image,n);
    part=mb==8?0xef4017:0xef4018;
    g_spi_flash_size=mb<<20;
    g_spi_flash_ready=authorised=1;
    running=blocks=writes=0;cut=-1;
    reset_scan();
    assert(image_valid(0) && !image_valid(1));
}
int request_test(void){
    if(!running)for(int i=0;i<210 && !developer_storage_ready();i++){}
    int ok=running?request_b():developer_request();
    r=(receiver){0};
    return ok && state_load(&r.state) && r.state.phase==REQUEST &&
           state_save(&r.state,TRANSFER,r.state.slot);
}
int confirm_test(void){return running?confirm_b():developer_confirm();}
int frame_test(unsigned index,const uint8_t *p){return receive_frame(&r,index,p);}
int status_test(void){return r.status;}
int reboot_test(void){
    boot_state s;
    assert(state_load(&s));
    running=choose_image(&s);
    return running;
}
int phase_test(void){boot_state s;return state_load(&s)?(int)s.phase:-1;}
int mutations(void){return writes;}
void cut_test(int bytes){cut=bytes;}
void disturb(int type){
    if(type==1)g_spi_flash_ready=0;
    if(type==2)part=0xffffff;
    if(type==3)authorised=0;
    if(type==4)ext[0x400002]=1;
    if(type==5)ext[0x541180]=1;
    if(type==6)ext[g_spi_flash_size-5]=1;
    if(type==7)internal[running^1][1030]^=1;
    if(type==8)memset(internal[running^1],255,HEADER);
    if(type==9)internal[running^1][72]^=1;
}

int first_test(void){
    r=(receiver){.first=true};
    if(!state_load(&r.state) || !first_available(&r.state))return 0;
    running=-1;
    return 1;
}
int blocks_test(void){return blocks;}
