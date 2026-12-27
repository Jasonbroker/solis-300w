/* Test-only USB controller and NOR. No file/device IO. */
#include <assert.h>
#include <string.h>
#include "unified.h"
#include "spi_flash.h"
typedef int usb_sts_type;
typedef void usbd_core_type;
typedef unsigned usbd_event_type;
typedef struct {unsigned bmRequestType,bRequest,wValue,wIndex,wLength;} usb_setup_type;
typedef struct {
    int (*init_handler)(void *),(*clear_handler)(void *),(*setup_handler)(void *,usb_setup_type *),
        (*in_handler)(void *,uint8_t),(*out_handler)(void *,uint8_t),
        (*event_handler)(void *,usbd_event_type);
} usbd_class_handler;
enum {USB_OK=0,USB_FAIL=1,USBD_MSC_BULK_IN_EPT=129,USBD_MSC_BULK_OUT_EPT=1,EPT_BULK_TYPE=2,
    USBD_RESET_EVENT=10,USBD_DISCONNECT_EVNET=11};
static unsigned got,sent,expected,stalls,lock,ops,corrupt;
static uint8_t *incoming,*outgoing;
static uint8_t nor[DISK_BYTES];
static uint32_t id=0xef4017;
bool u_primary;
uint8_t g_spi_flash_ready=1;
uint32_t g_spi_flash_size=1u<<23;

void wdt_counter_reload(void){}
uint32_t spi_flash_read_id(void){return id;}
uint8_t spi_flash_wait_busy(void){return corrupt==1;}
void spi_flash_read(uint32_t a,uint8_t *p,uint32_t n){
    assert(a>=U_RAM_END && a+n<=DISK_BYTES && !lock);
    if(corrupt!=2)memcpy(p,nor+a,n);
}
void spi_flash_sector_erase(uint32_t a){
    assert(a>=U_RAM_END && a<=DISK_BYTES-CLUSTER && !(a%CLUSTER) && !lock);
    if(corrupt!=3)memset(nor+a,255,CLUSTER);
    ops++;
}
void spi_flash_write(uint32_t a,uint8_t *p,uint32_t n){
    assert(a>=U_RAM_END && a+n<=DISK_BYTES && !(a%256) && n==256 && !lock);
    if(corrupt!=4)for(unsigned i=0;i<n;++i)nor[a+i]&=p[i];
    ops++;
}
#define __DMB() ((void)0)
#define __get_PRIMASK() lock
#define __disable_irq() (lock=1)
#define __set_PRIMASK(x) (lock=(x))
static unsigned usbd_get_recv_len(void *d,unsigned ep){(void)d;assert(ep==1);return got;}
static void usbd_ept_recv(void *d,unsigned ep,uint8_t *p,unsigned n){
    (void)d;assert(ep==1 && !incoming);incoming=p;expected=n;
}
static void usbd_ept_send(void *d,unsigned ep,uint8_t *p,unsigned n){
    (void)d;assert(ep==129 && !outgoing);outgoing=p;sent=n;
}
static void usbd_set_stall(void *d,unsigned ep){(void)d;stalls|=ep==1?1:2;}
#define usbd_ept_open(d,e,t,n) ((void)(d))
#define usbd_ept_close(d,e) ((void)(d))
#define usbd_ctrl_send(d,p,n) ((void)(d),(void)(p),(void)(n))
#define usbd_ctrl_send_status(d) ((void)(d))
#define usbd_ctrl_unsupport(d) ((void)(d))
#include "bot.c"

static unsigned dummy,number;
static void packet(const uint8_t *p,unsigned n){
    assert(n==expected && incoming && !outgoing && !lock);
    memcpy(incoming,p,n);incoming=NULL;got=n;
    lock=1;assert(!bot_out(&dummy,1));lock=0;
}
static void ack(void){
    assert(outgoing && !lock);
    outgoing=NULL;
    lock=1;assert(!bot_in(&dummy,1));lock=0;
}
static void request(unsigned op,unsigned start,unsigned count,unsigned bytes,bool read){
    unsigned tag=++number;
    uint8_t q[31]={'U','S','B','C',[12]=read?128:0,0,op<32?6:10,op};
    memcpy(q+4,&tag,4);memcpy(q+8,&bytes,4);
    for(unsigned i=0;i<4;i++)q[17+i]=start>>(24-8*i);
    q[22]=count>>8;q[23]=count;
    if(op==0x1b || op==0x12 || op==0x03 || op==0x1e || op==0x1a)q[19]=count;
    packet(q,31);
}
static void finish(unsigned error){
    assert(outgoing && sent==13 && !memcmp(outgoing,"USBS",4) &&
        le32(outgoing+4)==number && outgoing[12]==error);
    if(!error)assert(!le32(outgoing+8));
    ack();
    assert(stage==COMMAND && incoming && !outgoing);
}
int start_drive(void){
    u_primary=true;corrupt=0;id=0xef4017;ops=0;stalls=0;
    incoming=outgoing=NULL;
    assert(u_open());u_bus_open();assert(!bot_init(&dummy));
    return 1;
}
int blocks_io(unsigned write,unsigned base,uint8_t *data,unsigned n){
    assert(n && n<=8192 && base<=8192-n);
    request(write?0x2a:0x28,base,n,n*512,!write);
    for(unsigned done=0;done<n*512;){
        if(write){
            unsigned len=expected;
            assert(stage==PAYLOAD && len && len<=4096);
            packet(data+done,len);
            assert(stage==WRITE_JOB);
            u_pump();done+=len;
        }else{
            assert(stage==READ_JOB);
            u_pump();
            assert(sent && sent<=4096 && outgoing && stage==DATA);
            memcpy(data+done,outgoing,sent);done+=sent;
            ack();
        }
    }
    finish(0);assert(!stalls);
    return ops;
}
int inspect_file(uint8_t *output){
    disk_source f;
    request(0x35,0,0,0,false);
    u_pump();finish(0);assert(!u_media_ejected());
    request(0x1b,0,2,0,false);
    u_pump();assert(!u_media_ejected());
    finish(0);assert(u_media_ejected());
    int result=u_check(&f);
    if(result!=U_SIGNED){assert(!f.read && !f.length);return -result;}
    for(unsigned i=0;i<(f.length+FRAME-1)/FRAME;i++)
        assert(disk_frame(&f,i,output+i*FRAME));
    return f.length;
}
void unit(void){
    uint8_t data[4096]={0};
    u_primary=false;assert(!u_open());
    u_primary=true;id=0xef4018;assert(!u_open());
    id=0x014017;assert(!u_open());
    id=0xef6018;g_spi_flash_size=1u<<24;assert(u_open());
    g_spi_flash_size=1u<<23;
    start_drive();
    assert(!u_seal() && !u_touched() && u_can_leave());
    assert(msc_disk_write(1,1024,data,512) && msc_disk_write(0,0x100000000ull,data,512) &&
        msc_disk_write(0,DISK_BYTES-512,data,1024) && msc_disk_write(0,0,NULL,512) &&
        msc_disk_write(0,1,data,512) && msc_disk_write(0,0,data,511) &&
        msc_disk_read(0,0,data,0) && msc_disk_read(0,0,data,4097) &&
        msc_disk_read(0,UINT64_MAX-511,data,512));
    request(0x12,0,36,36,true);
    assert(sent==36 && !memcmp(outgoing+8,"SOLIS   Next BL Update  U0",26));
    assert(outgoing[34]==U_DIGIT && outgoing[35]==' ');
    ack();finish(0);
    request(0x25,0,0,8,true);assert(be32(outgoing)==8191 && be32(outgoing+4)==512);
    ack();finish(0);
    request(0x1a,0,4,4,true);assert(!outgoing[2]);ack();finish(0);
    request(0x2a,0xffffffff,2,1024,false);assert(stalls==1 && !ops);finish(1);stalls=0;
    request(0x28,8191,2,1024,true);assert(sent==0);ack();finish(1);
    request(0x03,0,18,18,true);assert(outgoing[2]==5 && outgoing[12]==0x21);ack();finish(0);
    request(0x1e,0,1,0,false);finish(0);
    request(0x1b,0,2,0,false);finish(1);assert(!u_media_ejected());
    request(0x1e,0,0,0,false);finish(0);
    request(0x2a,10,8,4095,false);assert(stage==HALTED && stalls==3);
    assert(!bot_setup(&dummy,&(usb_setup_type){0x21,255,0,0,0}));
    for(int ep=1;ep<=129;ep+=128)assert(!bot_setup(&dummy,&(usb_setup_type){2,1,0,ep,0}));
    assert(stage==COMMAND && !ops);
    request(0x2a,16,1,512,false);
    packet(data,512);u_bus_reset();u_pump();assert(!ops && u_media_failed() && !u_media_ejected());
    for(unsigned i=1;i<=4;i++){
        start_drive();corrupt=i;
        memset(nor+U_RAM_END,0,4096);
        assert(!u_write(U_RAM_END,data,512));
        corrupt=0;assert(!u_flush());
    }
    start_drive();blocks_io(1,8191,data,1);
    assert(u_touched() && u_blocks()==1 && u_seal() && !u_seal() && u_media_ejected());
    request(0x2a,42,1,512,false);finish(1);assert(u_blocks()==1);
    start_drive();blocks_io(1,16,data,1);u_bus_reset();
    assert(u_media_failed() && !u_media_ejected());
    start_drive();request(0x1b,0,2,0,false);u_pump();u_bus_reset();
    assert(u_media_failed() && !u_media_ejected());
    start_drive();request(0x2a,16,2,1024,false);
    got=512;incoming=NULL;assert(!bot_out(&dummy,1));
    assert(u_media_failed() && !u_media_ejected() && !ops);
    u_close();
}
