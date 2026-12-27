#include "journal.h"
#include "spi_flash.h"
#include <string.h>

// Top-down layout in 4 KiB sectors counted from the end of external NOR.
// 1..2 Next BL, 3..4 XT30 counter (never touched), 5..12 four dual
// curve slots, 13..14 incidents, 15..20 live
// snapshots, 21..30 completed transfers / closed rounds.
typedef struct {
    uint32_t tag,sequence;
    uint16_t size;
    uint8_t stream,version;
    uint32_t inverse;
} header;
enum { TAG=0x31474c53u, COMMIT=0x54494d43u, FIRST=4u<<20 };
typedef struct {
    uint32_t origin,latest;
    unsigned count,stride,index;
} lane;
static struct {
    lane banks[STREAMS];
    enum store_state state;
    uint32_t capacity,id,scan,max_seq;
    unsigned bank,position;
} disk;
static union { header head; uint8_t bytes[SEGMENT]; } work;
static uint8_t verify[PAGE];
_Static_assert(sizeof(header)==16 && SPI_FLASH_SECTOR_SIZE==SEGMENT && SPI_FLASH_PAGE_SIZE==PAGE,"log geometry");
_Static_assert(SEGMENT-TRACE_PAYLOAD==sizeof(header)+8 && PAGE-SMALL_PAYLOAD==sizeof(header)+8,"log slot");
_Static_assert(4+8+(TRIP_SLOTS+LIVE_SLOTS+FLOW_SLOTS)*PAGE/SEGMENT==RESERVED_SECTORS,"log bounds");

static bool fail(enum store_state reason){disk.state=reason;return false;}
static uint32_t checksum(const uint8_t *b,unsigned n){
    uint32_t v=~0u;
    while(n--){
        v^=*b++;
        for(unsigned i=0;i<8;i++)v=(v>>1)^((0u-(v&1))&0xedb88320u);
    }
    return ~v;
}
static bool geometry(void){
    return g_spi_flash_ready && !spi_flash_wait_busy() &&
           disk.capacity==g_spi_flash_size && spi_flash_read_id()==disk.id;
}
static bool blank(const uint8_t *p,unsigned n){
    while(n--)if(*p++!=0xff)return false;
    return true;
}
static bool read_exact(uint32_t addr,uint8_t *buf,unsigned n){
    memset(buf,0,n);
    spi_flash_read(addr,buf,n);
    for(unsigned i=0;i<n;i+=PAGE){
        unsigned size=n-i<PAGE?n-i:PAGE;
        memset(verify,0xff,size);
        spi_flash_read(addr+i,verify,size);
        if(memcmp(verify,buf+i,size))return fail(STORE_IO);
    }
    return true;
}
static uint32_t at(const lane *p,unsigned pos){return p->origin+p->stride*pos;}
static unsigned payload_size(enum stream_id id){
    return id>=TRACE0?CURVE_TIMED:id==TRIPS?TRIP_BYTES:FLOW_BYTES;
}
static bool compatible(enum stream_id id,unsigned n){
    return n==payload_size(id) || (id>=TRACE0 && (n==CURVE_V1 || n==CURVE_DATED));
}
static bool valid(enum stream_id id){
    const header *h=&work.head;
    unsigned n=disk.banks[id].stride;
    uint32_t footer[2];
    memcpy(footer,work.bytes+n-sizeof footer,sizeof footer);
    return h->tag==TAG && h->version==1 && h->stream==id && h->sequence &&
           h->inverse==~h->sequence && compatible(id,h->size) &&
           footer[1]==COMMIT && footer[0]==checksum(work.bytes,n-8);
}
// A partially programmed page has no commit word. Only recognize our
// self-identifying prefix, never infer ownership from a bad checksum alone.
static bool owned(enum stream_id id){
    const header *h=&work.head;
    if(blank(work.bytes,disk.banks[id].stride))return true;
    if(h->tag==TAG && h->stream==id && h->version==1 && h->sequence &&
       h->inverse==~h->sequence && compatible(id,h->size))return true;
    return fail(STORE_OCCUPIED);
}
void journal_start(bool next_bl){
    memset(&disk,0,sizeof disk);
    disk.capacity=g_spi_flash_size;
    if(!g_spi_flash_ready || (disk.capacity!=8u<<20 && disk.capacity!=16u<<20) ||
       spi_flash_wait_busy()){fail(STORE_IO);return;}
    disk.id=spi_flash_read_id();
    unsigned kind=(disk.id>>8)&255,n=disk.id&255;
    if((disk.id>>16)!=0xef || (kind!=0x40 && kind!=0x60) || (n!=23 && n!=24) ||
       disk.capacity!=(1u<<n) || !geometry()){fail(STORE_IO);return;}
    uint32_t base=disk.capacity-RESERVED_SECTORS*SEGMENT;
    disk.banks[FLOWS]=(lane){.origin=base,.count=FLOW_SLOTS,.stride=PAGE};
    base+=FLOW_SLOTS*PAGE;
    disk.banks[LIVE_SAMPLES]=(lane){.origin=base,.count=LIVE_SLOTS,.stride=PAGE};
    base+=LIVE_SLOTS*PAGE;
    disk.banks[TRIPS]=(lane){.origin=base,.count=TRIP_SLOTS,.stride=PAGE};
    base+=TRIP_SLOTS*PAGE;
    for(unsigned i=TRACE0;i<STREAMS;i++){
        disk.banks[i]=(lane){.origin=base,.count=2,.stride=SEGMENT};
        base+=2*SEGMENT;
    }
    // Next BL checked the unused MSC space before installing its own state.
    // A factory app must positively establish that the rest of the volume is
    // unused too. Neither path reformats storage or claims an existing disk.
    disk.scan=next_bl?disk.banks[FLOWS].origin:FIRST;
    if(!next_bl){
        for(uint32_t a=base;a<disk.capacity;a+=SEGMENT){
            if(!read_exact(a,work.bytes,SEGMENT))return;
            if(!blank(work.bytes,SEGMENT)){fail(STORE_OCCUPIED);return;}
        }
    }else{
        // Reject a newly mounted/formatted volume even with a valid loader.
        if(!read_exact(FIRST,work.bytes,SEGMENT))return;
        if(!blank(work.bytes,SEGMENT))fail(STORE_OCCUPIED);
    }
}
enum store_state journal_state(void){return disk.state;}
uint32_t journal_latest(enum stream_id id){return (unsigned)id<STREAMS?disk.banks[id].latest:0;}

enum store_state journal_scan(void){
    if(disk.state!=STORE_SCAN)return disk.state;
    if(!disk.id || !geometry()){fail(STORE_IO);return disk.state;}
    // Bounded low-priority work. The GUI can preempt between any two bytes.
    for(unsigned budget=16384;budget && disk.scan<disk.banks[FLOWS].origin;budget-=SEGMENT){
        if(!read_exact(disk.scan,work.bytes,SEGMENT))return disk.state;
        if(!blank(work.bytes,SEGMENT)){fail(STORE_OCCUPIED);return disk.state;}
        disk.scan+=SEGMENT;
    }
    if(disk.scan<disk.banks[FLOWS].origin)return disk.state;
    for(unsigned budget=0;disk.bank<STREAMS && budget<SEGMENT;){
        lane *b=&disk.banks[disk.bank];
        if(!read_exact(at(b,disk.position),work.bytes,b->stride) || !owned(disk.bank))return disk.state;
        if(valid(disk.bank)){
            uint32_t seq=work.head.sequence;
            if(seq>disk.max_seq)disk.max_seq=seq;
            if(seq>b->latest){b->latest=seq;b->index=disk.position;}
        }
        budget+=b->stride;
        if(++disk.position==b->count){disk.position=0;disk.bank++;}
    }
    if(disk.bank==STREAMS)disk.state=STORE_READY;
    return disk.state;
}

static bool reclaim(enum stream_id id,unsigned pos){
    const lane *b=&disk.banks[id];
    uint32_t a=at(b,pos);
    if(a%SEGMENT || (b->latest && at(b,b->index)/SEGMENT==a/SEGMENT))return fail(STORE_IO);
    bool empty=true;
    for(unsigned k=0;k<SEGMENT;k+=b->stride){
        if(!read_exact(a+k,work.bytes,b->stride) || !owned(id))return false;
        if(!blank(work.bytes,b->stride))empty=false;
    }
    if(empty)return true;
    if(!geometry())return fail(STORE_IO);
    spi_flash_sector_erase(a);
    if(spi_flash_wait_busy() || !geometry() || !read_exact(a,work.bytes,SEGMENT) ||
       !blank(work.bytes,SEGMENT))return fail(STORE_IO);
    return true;
}
bool journal_append(enum stream_id id,const void *payload,unsigned size){
    if(disk.state!=STORE_READY || (unsigned)id>=STREAMS || !payload || !size)return false;
    lane *b=&disk.banks[id];
    if(size!=payload_size(id) || size>b->stride-24)return false;
    if(!geometry() || disk.max_seq==UINT32_MAX)return fail(STORE_IO);
    unsigned next=b->latest?(b->index+1)%b->count:0;
    // A torn append in the current sector consumes a page, never the entire bank.
    while(at(b,next)%SEGMENT){
        if(!read_exact(at(b,next),work.bytes,b->stride) || !owned(id))return false;
        if(blank(work.bytes,b->stride))break;
        next=(next+1)%b->count;
    }
    if(!(at(b,next)%SEGMENT) && !reclaim(id,next))return false;
    memset(work.bytes,0xff,b->stride);
    work.head=(header){TAG,disk.max_seq+1,size,id,1,~(disk.max_seq+1)};
    memcpy(work.bytes+sizeof(header),payload,size);
    uint32_t crc=checksum(work.bytes,b->stride-8),seal=COMMIT;
    memcpy(work.bytes+b->stride-8,&crc,4);
    const uint32_t a=at(b,next);
    for(unsigned k=0;k<b->stride;k+=PAGE){
        unsigned len=k+PAGE==b->stride?PAGE-4:PAGE;
        spi_flash_write(a+k,work.bytes+k,len);
        if(spi_flash_wait_busy())return fail(STORE_IO);
        memset(verify,0,PAGE);
        spi_flash_read(a+k,verify,PAGE);
        if(memcmp(work.bytes+k,verify,PAGE))return fail(STORE_IO);
    }
    if(!geometry())return fail(STORE_IO);
    spi_flash_write(a+b->stride-4,(uint8_t*)&seal,4);
    if(spi_flash_wait_busy() || !read_exact(a,work.bytes,b->stride) ||
       !valid(id) || work.head.sequence!=disk.max_seq+1 ||
       memcmp(payload,work.bytes+sizeof(header),size))return fail(STORE_IO);
    b->index=next;b->latest=++disk.max_seq;
    return true;
}
bool journal_back(enum stream_id id,unsigned back,void *payload,unsigned size){
    if(disk.state!=STORE_READY || (unsigned)id>=STREAMS || !payload)return false;
    const lane *b=&disk.banks[id];
    if(!b->latest || back>=b->count || size!=payload_size(id) || size>b->stride-24)return false;
    unsigned i=(b->index+b->count-back)%b->count;
    if(!read_exact(at(b,i),work.bytes,b->stride) || !valid(id) || work.head.size>size)return false;
    memcpy(payload,work.bytes+sizeof(header),work.head.size);
    // A missing date or time axis stays unknown, even when reusing a buffer.
    if(work.head.size<size)memset((uint8_t*)payload+work.head.size,0,size-work.head.size);
    return true;
}
