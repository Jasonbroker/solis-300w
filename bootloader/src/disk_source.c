/* Fixed FAT12 geometry for a private staging volume, never the factory disk.
 * No flash calls, no raw physical addresses and no execution of host data. */
#include "disk_source.h"
#include <string.h>

_Static_assert(CLUSTER%FRAME==0 && DATA_START+1022*CLUSTER==DISK_BYTES,"disk geometry");
_Static_assert(MAX_CHAIN==412 && FRAME==1024 && HEADER==1024,"receiver format");

static unsigned u16(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t u32(const uint8_t *p){return u16(p)|((uint32_t)u16(p+2)<<16);}

/* Only the first 4 MiB of SPI NOR belong to the new stand-alone loader.
 * Geometry cannot prove exclusive ownership on a factory-booted board. */
bool staging_bounds(unsigned capacity, unsigned start, unsigned size){
    return (capacity==(8u<<20) || capacity==(16u<<20)) &&
           start==0 && size==DISK_BYTES &&
           start<=capacity-30u*4096u-size;
}

bool disk_frame(const disk_source *src, unsigned index, uint8_t out[FRAME]){
    if(!src || !out || !src->read || !src->length || src->length>SLOT_LEN ||
       index>=(src->length+FRAME-1)/FRAME)return false;
    unsigned off=index*FRAME;
    unsigned c=src->chain[off/CLUSTER];
    if(c<2 || c>1023)return false;
    unsigned pos=DATA_START+(c-2)*CLUSTER+off%CLUSTER;
    unsigned n=src->length-off;
    if(n>FRAME)n=FRAME;
    if(pos>DISK_BYTES-n || !src->read(src->ctx,pos,out,n))return false;
    memset(out+n,0xff,FRAME-n);
    return true;
}

static bool scan(disk_source *s){
    uint8_t fat[1536],tmp[FRAME],seen[128]={0};
    if(!s->read(s->ctx,0,tmp,DISK_BLOCK) || tmp[510]!=0x55 || tmp[511]!=0xaa ||
       u16(tmp+11)!=DISK_BLOCK || tmp[13]!=8 || u16(tmp+14)!=2 ||
       tmp[16]!=2 || u16(tmp+17)!=128 || u16(tmp+19)!=8192 ||
       tmp[21]!=0xf8 || u16(tmp+22)!=3 || u32(tmp+28) || u32(tmp+32))return false;
    for(unsigned i=0;i<sizeof fat;i+=DISK_BLOCK){
        if(!s->read(s->ctx,1024+i,fat+i,DISK_BLOCK) ||
           !s->read(s->ctx,2560+i,tmp,DISK_BLOCK) || memcmp(fat+i,tmp,DISK_BLOCK))return false;
    }
    if(memcmp(fat,"\xf8\xff\xff",3))return false;
    unsigned cluster=0;
    bool end=false;
    for(unsigned i=0;!end && i<8;i++){
        if(!s->read(s->ctx,4096+i*DISK_BLOCK,tmp,DISK_BLOCK))return false;
        for(unsigned j=0;j<DISK_BLOCK;j+=32){
            const uint8_t *e=tmp+j;
            if(!e[0]){end=true;break;}
            if(e[0]==0xe5 || e[11]==0x0f || e[11]==8)continue;
            /* A single ordinary root file. Ignore LFN text. Never trust names,
             * extensions, timestamps, labels or a "complete" marker. */
            if((e[11]&~0x21) || s->length || u16(e+20))return false;
            s->length=u32(e+28);
            if(s->length<HEADER+524 || s->length>SLOT_LEN || s->length%4)return false;
            cluster=u16(e+26);
        }
    }
    if(!s->length)return false;
    unsigned count=(s->length+CLUSTER-1)/CLUSTER;
    for(unsigned i=0;i<count;i++){
        if(cluster<2 || cluster>1023 || (seen[cluster/8] & (1u<<(cluster%8))))return false;
        seen[cluster/8]|=1u<<(cluster%8);
        s->chain[i]=cluster;
        cluster=(u16(fat+cluster*3/2)>>(4*(cluster%2)))&0xfff;
    }
    if(cluster<0xff8)return false;
    for(unsigned c=2;c<=1023;c++){
        unsigned next=(u16(fat+c*3/2)>>(4*(c%2)))&0xfff;
        if(next && !(seen[c/8] & (1u<<(c%8))))return false;
    }
    if(!disk_frame(s,0,tmp) || memcmp(tmp+64,"SLV7BL2\1",8) ||
       u32(tmp+72)!=SLOT_B || u32(tmp+76)!=s->length)return false;
    /* This is only structural validation. receiver.c still checks vectors,
     * full Ed25519 signature and readback before it can commit PENDING. */
    return true;
}

bool disk_open_b(disk_source *src, disk_read_fn read, void *ctx){
    if(!src)return false;
    *src=(disk_source){.read=read,.ctx=ctx};
    if(read && scan(src))return true;
    *src=(disk_source){0};
    return false;
}
