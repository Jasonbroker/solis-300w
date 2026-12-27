/* Virtual FAT12. Never expose old NOR contents, factory metadata, the blank
 * guard at 4 MiB or either end-of-chip journal sector to USB. A reset loses
 * the map, so stale payload bytes cannot constitute a future update. */
#include "unified.h"
#include "spi_flash.h"
#include <string.h>

_Static_assert(SPI_FLASH_SECTOR_SIZE==CLUSTER && SPI_FLASH_MSC_START_ADDR==DISK_BYTES,
               "ED90 staging geometry");
_Static_assert(U_RAM_END%CLUSTER==0 && U_RAM_END>=(1+16+4)*2048+131072,"factory staging guard");
static uint8_t meta[U_RAM_END], media_present[DISK_BYTES/CLUSTER];
static uint8_t page[CLUSTER] __attribute__((aligned(4)));
static uint8_t check[CLUSTER] __attribute__((aligned(4)));
static unsigned media_device, blocks;
static bool live;
static const uint8_t boot[512]={
    0xeb,0x3c,0x90,'S','O','L','I','S','B','L',' ',
    0,2,8,2,0,2,128,0,0,32,0xf8,3,0,32,0,4,0,
    [36]=0x80,0,0x29,0x55,0x30,U_DIGIT,0x53,
    'S','O','L','I','S',' ','U','0',U_DIGIT,' ',' ',
    'F','A','T','1','2',' ',' ',' ',
    [510]=0x55,0xaa
};
static bool same_nor(void){
    return g_spi_flash_ready && !spi_flash_wait_busy() &&
           staging_bounds(g_spi_flash_size,0,DISK_BYTES) &&
           spi_flash_read_id()==media_device && (1u<<(media_device&31))==g_spi_flash_size;
}
bool u_open(void){
    live=false;
    if(!u_primary || !g_spi_flash_ready || spi_flash_wait_busy())return false;
    media_device=spi_flash_read_id();
    if((media_device>>16)!=0xef || ((media_device>>8&255)!=0x40 && (media_device>>8&255)!=0x60) ||
       ((media_device&255)!=23 && (media_device&255)!=24) || !same_nor())return false;
    memset(meta,0,sizeof meta);
    memset(media_present,0,sizeof media_present);
    memcpy(meta,boot,sizeof boot);
    memcpy(meta+1024,"\xf8\xff\xff",3);
    memcpy(meta+2560,meta+1024,3);
    memcpy(meta+4096,boot+43,11);
    meta[4107]=8;
    blocks=0;
    return live=true;
}
void u_close(void){ live=false; }
bool u_flush(void){ return live && same_nor(); }
uint32_t u_blocks(void){return blocks;}
static bool valid(uint32_t off,const uint8_t *p,uint32_t n){
    return live && p && n && n<=CLUSTER && off<=DISK_BYTES-n;
}
static bool twice(unsigned off,uint8_t *p,unsigned n){
    if(off<U_RAM_END || !n || n>CLUSTER || off>DISK_BYTES-n || spi_flash_wait_busy())return false;
    memset(p,0,n);
    memset(check,255,n);
    spi_flash_read(off,p,n);
    spi_flash_read(off,check,n);
    return !memcmp(p,check,n);
}
bool u_read(void *strict,uint32_t off,uint8_t *p,uint32_t n){
    if(!valid(off,p,n))return false;
    while(n){
        unsigned len=DISK_BLOCK-off%DISK_BLOCK;
        if(len>n)len=n;
        if(off<DATA_START)memcpy(p,meta+off,len);
        else if(!(media_present[off/CLUSTER]&(1u<<(off%CLUSTER/DISK_BLOCK)))){
            if(strict)return false; /* Unwritten bytes of a file are never accepted. */
            memset(p,0,len);
        }else if(off<U_RAM_END)memcpy(p,meta+off,len);
        else if(!twice(off,p,len))return live=false;
        off+=len;p+=len;n-=len;
    }
    return true;
}
static bool blank(const uint8_t *buf,unsigned n){
    for(unsigned i=0;i<n;i++)if(buf[i]!=255)return false;
    return true;
}
static bool commit(unsigned off,const uint8_t *p,unsigned len){
    const unsigned base=off&~(CLUSTER-1u), ix=base/CLUSTER, pos=off-base;
    if(base<DATA_START || base>DISK_BYTES-CLUSTER || pos+len>CLUSTER)return false;
    if(base<U_RAM_END){
        memcpy(meta+off,p,len);
        return true;
    }
    if(!same_nor())return false;
    /* On first touch discard the entire old physical sector. On a partial
     * rewrite preserve only data that has been written in this session. */
    if(!twice(base,page,CLUSTER))return false;
    bool virgin=media_present[ix]==0,erase=virgin && !blank(page,CLUSTER);
    if(virgin)memset(page,255,CLUSTER);
    for(unsigned i=0;i<len;i++)if((page[pos+i]&p[i])!=p[i])erase=true;
    if(erase){
        spi_flash_sector_erase(base);
        if(spi_flash_wait_busy())return false;
        memset(check,0,CLUSTER);
        spi_flash_read(base,check,CLUSTER);
        if(!blank(check,CLUSTER))return false;
    }
    memcpy(page+pos,p,len);
    for(unsigned i=0;i<CLUSTER;i+=256){
        if(!erase && (i<pos || i>=pos+len))continue;
        if(blank(page+i,256))continue;
        spi_flash_write(base+i,page+i,256);
        if(spi_flash_wait_busy())return false;
    }
    if(!same_nor())return false;
    for(unsigned i=0;i<CLUSTER;++i)check[i]=~page[i];
    spi_flash_read(base,check,CLUSTER);
    if(memcmp(check,page,CLUSTER))return false;
    return true;
}
bool u_write(uint32_t off,const uint8_t *p,uint32_t n){
    if(!valid(off,p,n) || off%DISK_BLOCK || n%DISK_BLOCK)return false;
    while(n){
        unsigned len=CLUSTER-off%CLUSTER;
        if(len>n)len=n;
        if(off<DATA_START)memcpy(meta+off,p,len);
        else{
            if(!commit(off,p,len))return live=false;
            unsigned ix=off/CLUSTER;
            for(unsigned i=0;i<len;i+=DISK_BLOCK){
                uint8_t bit=1u<<((off+i)%CLUSTER/DISK_BLOCK);
                if(!(media_present[ix]&bit))++blocks;
                media_present[ix]|=bit;
            }
        }
        off+=len;p+=len;n-=len;
    }
    return true;
}
