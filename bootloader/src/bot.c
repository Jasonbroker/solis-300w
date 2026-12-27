/* One fixed USB mass-storage LUN. Commands are decoded on EP1. The only
 * calls down to the backing store are made by u_pump() outside the IRQ.
 * Never re-arm an OUT buffer while the foreground owns it. */
#include "unified.h"
#include "board_serial.h"
#include "msc_class.h"
#include "msc_diskio.h"
#include <string.h>
#define IN  USBD_MSC_BULK_IN_EPT
#define OUT USBD_MSC_BULK_OUT_EPT
enum phase_bot {
    OFF, COMMAND, PAYLOAD, WRITE_JOB, READ_JOB, FLUSH_JOB, EJECT_JOB,
    DATA, ANSWER, STATUS, EJECT_ACK, HALTED, RESETTING
};
static volatile enum phase_bot stage;
static volatile enum medium_state medium;
static volatile bool dirty, prevented;
static volatile unsigned epoch,addr,residue,chunk;
static uint8_t cbw[64] __attribute__((aligned(4)));
static uint8_t csw[16] __attribute__((aligned(4)));
static uint8_t io[CLUSTER+64] __attribute__((aligned(4)));
static uint8_t ans[68] __attribute__((aligned(4)));
static uint8_t sense,asc,cleared;
static usbd_core_type *port;
static unsigned be16(const uint8_t *p){return (unsigned)p[0]*256+p[1];}
static uint32_t be32(const uint8_t *p){return (uint32_t)be16(p)<<16|be16(p+2);}
static uint32_t le32(const uint8_t *p){uint32_t x;memcpy(&x,p,4);return x;}
static void prepare_cbw(void){
    stage=COMMAND;
    usbd_ept_recv(port,OUT,cbw,31);
}
static void csw_send(unsigned result){
    uint32_t len=residue;
    memcpy(csw,"USBS",4);
    memcpy(csw+4,cbw+4,4);
    memcpy(csw+8,&len,4);
    csw[12]=result;
    stage=medium==U_EJECT && !result ? EJECT_ACK : STATUS;
    usbd_ept_send(port,IN,csw,13);
}
static unsigned result_after;
static void respond(unsigned count,unsigned code){
    if(count>residue)count=residue;
    if(!residue){csw_send(code);return;}
    residue-=count;
    stage=ANSWER;
    result_after=code;
    usbd_ept_send(port,IN,ans,count);
}
static void halt_bot(void){
    stage=HALTED;
    usbd_set_stall(port,OUT);
    usbd_set_stall(port,IN);
}
static void fail(unsigned key,unsigned detail){
    sense=key;asc=detail;
    if(residue && !(cbw[12]&128)){
        /* No OUT data will be accepted following a rejected write. */
        usbd_set_stall(port,OUT);
        csw_send(1);
    }else respond(0,1);
}
static void advance(void){
    chunk=CLUSTER-addr%CLUSTER;
    if(chunk>residue)chunk=residue;
    if(cbw[15]==0x28)stage=READ_JOB;
    else{
        stage=PAYLOAD;
        usbd_ept_recv(port,OUT,io,chunk);
    }
}
static void decode(void){
    static const uint8_t inquiry[36]={0,128,4,2,31,0,0,0,
        'S','O','L','I','S',' ',' ',' ','N','e','x','t',' ','B','L',' ','U','p','d','a','t','e',' ',' ',
        'U','0',U_DIGIT,' '};
    uint8_t *c=cbw+15;
    memset(ans,0,sizeof ans);
    if(usbd_get_recv_len(port,OUT)!=31 || memcmp(cbw,"USBC",4) ||
       (cbw[12]&127) || cbw[13] || !cbw[14] || cbw[14]>16){halt_bot();return;}
    residue=le32(cbw+8);
    unsigned op=c[0];
    if(cbw[14]<((op>>5)==0?6u:10u) ||
       (residue && ((op==0x2a)==!!(cbw[12]&128)))){halt_bot();return;}
    if(op==0x12){ /* INQUIRY */
        unsigned n=sizeof inquiry;
        if(c[1]&1){
            ans[1]=c[2];
            if(!c[2]){ans[3]=2;ans[5]=0x80;n=6;}
            else if(c[2]==0x80){ans[3]=12;memcpy(ans+4,BL_SCSI_SERIAL,12);n=16;}
            else{fail(5,0x24);return;}
        }else memcpy(ans,inquiry,n);
        respond(n<c[4]?n:c[4],0);return;
    }
    if(op==0x03){ /* REQUEST SENSE */
        ans[0]=0x70;ans[2]=sense;ans[7]=10;ans[12]=asc;
        sense=asc=0;respond(c[4]<18?c[4]:18,0);return;
    }
    if(medium!=U_OPEN){fail(2,0x3a);return;}
    switch(op){
    case 0x00: /* TEST UNIT READY */
        if(residue){fail(5,0x24);return;}
        csw_send(0);return;
    case 0x1a: /* MODE SENSE, no write protection or volatile disk cache */
        ans[0]=3;respond(c[4]<4?c[4]:4,0);return;
    case 0x5a:
        ans[1]=6;respond(be16(c+7)<8?be16(c+7):8,0);return;
    case 0x23:
        ans[3]=8;ans[6]=0x20;ans[8]=2;ans[10]=2;
        respond(be16(c+7)<12?be16(c+7):12,0);return;
    case 0x25:
        ans[2]=0x1f;ans[3]=0xff;ans[6]=2;respond(8,0);return;
    case 0x1e:
        if(residue || c[4]>1){fail(5,0x24);return;}
        prevented=c[4]!=0;csw_send(0);return;
    case 0x1b: /* Eject is the only SCSI operation that can seal an image. */
        if(residue || c[4]>3){fail(5,0x24);return;}
        if(c[4]!=2){csw_send(0);return;}
        if(prevented){fail(5,0x53);return;}
        stage=EJECT_JOB;return;
    case 0x35:
        if(residue){fail(5,0x24);return;}
        stage=FLUSH_JOB;return;
    case 0x28: case 0x2a: {
        unsigned lba=be32(c+2), blocks=be16(c+7);
        if(lba>=8192 || blocks>8192-lba){fail(5,0x21);return;}
        if(blocks*DISK_BLOCK!=residue){halt_bot();return;}
        if(!blocks){csw_send(0);return;}
        addr=lba*DISK_BLOCK;
        advance();return;
    }
    default:fail(5,0x20);return;
    }
}
static usb_sts_type bot_out(void *d,uint8_t ep){
    if(d!=port || ep!=OUT)return USB_FAIL;
    if(stage==COMMAND)decode();
    else if(stage==PAYLOAD && usbd_get_recv_len(port,OUT)==chunk){
        __DMB();stage=WRITE_JOB;
    }else{
        if(stage==PAYLOAD)medium=U_FAULT;
        halt_bot();
    }
    return USB_OK;
}
static usb_sts_type bot_in(void *d,uint8_t ep){
    if(d!=port || (ep&127)!=(IN&127))return USB_FAIL;
    switch(stage){
    case ANSWER:csw_send(result_after);break;
    case DATA:if(residue)advance();else csw_send(0);break;
    case EJECT_ACK:medium=U_SEALED;prepare_cbw();break;
    case STATUS:prepare_cbw();break;
    default:break;
    }
    return USB_OK;
}
void u_bus_reset(void){
    if(stage==PAYLOAD || stage==WRITE_JOB || stage==EJECT_JOB || stage==EJECT_ACK ||
       (dirty && medium==U_OPEN))medium=U_FAULT;
    ++epoch;
    stage=OFF;
    prevented=false;
}
void u_bus_open(void){
    u_bus_reset();
    medium=U_OPEN;
    dirty=false;
    sense=asc=0;
}
bool u_bus_busy(void){return stage!=COMMAND && stage!=OFF;}
bool u_can_leave(void){return medium==U_OPEN && !u_bus_busy() && !prevented;}
bool u_media_failed(void){return medium==U_FAULT;}
bool u_media_ejected(void){return medium==U_SEALED;}
bool u_touched(void){return dirty;}
bool u_seal(void){
    if(!u_can_leave() || stage!=COMMAND || !dirty)return false;
    medium=U_SEALED;
    return true;
}
static usb_sts_type bot_init(void *ctx){
    port=ctx;
    usbd_ept_open(port,IN,EPT_BULK_TYPE,64);
    usbd_ept_open(port,OUT,EPT_BULK_TYPE,64);
    prepare_cbw();return USB_OK;
}
static usb_sts_type bot_clear(void *ctx){
    u_bus_reset();
    usbd_ept_close(ctx,IN);usbd_ept_close(ctx,OUT);return USB_OK;
}
static usb_sts_type bot_event(void *ctx,usbd_event_type e){
    (void)ctx;
    if(e==USBD_RESET_EVENT || e==USBD_DISCONNECT_EVNET)u_bus_reset();
    return USB_OK;
}
static usb_sts_type bot_setup(void *ctx,usb_setup_type *q){
    static uint32_t zero;
    if(q->bmRequestType==0xa1 && q->bRequest==0xfe && !q->wValue &&
       !q->wIndex && q->wLength==1){usbd_ctrl_send(ctx,(uint8_t *)&zero,1);return USB_OK;}
    if(q->bmRequestType==0x21 && q->bRequest==0xff && !q->wValue && !q->wIndex && !q->wLength){
        u_bus_reset();stage=RESETTING;cleared=0;
        usbd_ctrl_send_status(ctx);return USB_OK;
    }
    if(q->bmRequestType==0x81 && !q->wIndex && !q->wValue &&
       ((q->bRequest==10 && q->wLength==1)||(q->bRequest==0 && q->wLength==2))){
        usbd_ctrl_send(ctx,(uint8_t*)&zero,q->wLength);return USB_OK;
    }
    if(q->bmRequestType==1 && q->bRequest==11 && !q->wValue &&
       !q->wIndex && !q->wLength)return USB_OK;
    if(q->bmRequestType==2 && q->bRequest==1 && !q->wValue && !q->wLength &&
       (q->wIndex==IN || q->wIndex==OUT)){
        if(stage==HALTED)usbd_set_stall(ctx,q->wIndex);
        else if(stage==RESETTING){
            cleared|=q->wIndex==IN?1:2;
            if(cleared==3)prepare_cbw();
        }
        return USB_OK;
    }
    usbd_ctrl_unsupport(ctx);return USB_FAIL;
}
usbd_class_handler msc_class_handler={.init_handler=bot_init,.clear_handler=bot_clear,.setup_handler=bot_setup,
    .in_handler=bot_in,.out_handler=bot_out,.event_handler=bot_event};

usb_sts_type msc_disk_read(uint8_t lun,uint64_t off,uint8_t *p,uint32_t n){
    return !lun && off<DISK_BYTES && !(off%512 || n%512) && u_read(NULL,off,p,n)?USB_OK:USB_FAIL;
}
usb_sts_type msc_disk_write(uint8_t lun,uint64_t off,uint8_t *p,uint32_t n){
    return !lun && off<DISK_BYTES && u_write(off,p,n)?USB_OK:USB_FAIL;
}
void u_pump(void){
    unsigned gen=epoch;
    enum phase_bot job=stage;
    if(job!=READ_JOB && job!=WRITE_JOB && job!=FLUSH_JOB && job!=EJECT_JOB)return;
    __DMB();
    unsigned off=addr,n=chunk;
    if(gen!=epoch || medium!=U_OPEN || stage!=job)return;
    bool ok=job==READ_JOB ? msc_disk_read(0,off,io,n)==USB_OK :
            job==WRITE_JOB ? msc_disk_write(0,off,io,n)==USB_OK : u_flush();
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    if(gen==epoch && stage==job){
        if(!ok){
            medium=U_FAULT;
            fail(3,job==READ_JOB?0x11:0x0c);
        }else if(job==FLUSH_JOB || job==EJECT_JOB){
            if(job==EJECT_JOB)medium=U_EJECT;
            csw_send(0);
        }else{
            addr+=n;residue-=n;
            if(job==READ_JOB){
                stage=DATA;
                usbd_ept_send(port,IN,io,n);
            }else{
                dirty=true;
                if(residue)advance();else csw_send(0);
            }
        }
    }else if(job==WRITE_JOB)medium=U_FAULT;
    __set_PRIMASK(mask);
}
