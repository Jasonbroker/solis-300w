// PD300 C/D/G receiver. All radio and protocol state runs on the NimBLE
// event queue. The I2C interrupt only snapshots frames and enqueues commands.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include "esp_timer.h"
#include "esp_pm.h"
#include "esp_mac.h"
#include "esp_bt.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "bus.h"
#include "ota.h"
#include "receiver_scan.h"
#include "lian_settings.h"
#include "cdg.h"
#include "phone_time.h"
#include "phone_control.h"

namespace {
constexpr uint16_t none=BLE_HS_CONN_HANDLE_NONE;
constexpr uint32_t version=SOLIS_C3_VERSION;
uint32_t now(){return uint32_t(esp_timer_get_time()/1000);}
bool reached(uint32_t when){return int32_t(now()-when)>=0;}
uint8_t addrType;
char name[11];
ble_npl_callout timer;
uint8_t target[10],frame[49],seq,phoneStatus;
uint32_t lease,captured;
cdg::Stats hostBus;
bool enabled,live;
void publish(uint8_t state,const uint8_t *data=nullptr){
    live=state==3;
    if(live)captured=now();
    la::packet(frame,target,state,seq,data);
    phoneStatus=live && target[0]==3?data[0]:0;
    bus_publish(0xa1,frame);
}

// Telemetry, calendar and the signed C3 updater have separate attributes.
namespace mobile {
const ble_uuid128_t service=BLE_UUID128_INIT(0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,
    0x91,0x45,0xf7,0xcd,0x41,0x30,0x15,0x50);
const ble_uuid128_t stream=BLE_UUID128_INIT(0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,
    0x91,0x45,0xf7,0xcd,0x42,0x30,0x15,0x50);
uint16_t link=none,handle;
bool sharing,subscribed,dirty;
uint8_t pd[76],body[80];
unsigned part=5,sent;
uint32_t last,retryAt;
int deny(uint16_t,uint16_t,ble_gatt_access_ctxt*,void*){return BLE_ATT_ERR_READ_NOT_PERMITTED;}
const ble_uuid128_t clockUUID=BLE_UUID128_INIT(0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,
    0x91,0x45,0xf7,0xcd,0x44,0x30,0x15,0x50);
bool timeSent;
uint8_t calendar[PHONE_TIME_SIZE];
void clearCalendar(){
    memset(calendar,0,sizeof calendar);
    bus_publish(PHONE_TIME_REG,calendar);
}
int syncTime(uint16_t conn,uint16_t,ble_gatt_access_ctxt *ctx,void*){
    uint8_t value[PHONE_TIME_SIZE];
    if(conn!=link || !sharing || !subscribed || timeSent || !(pd[4]&PHONE_TIME_CAP) ||
       ctx->op!=BLE_GATT_ACCESS_OP_WRITE_CHR)return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    if(OS_MBUF_PKTLEN(ctx->om)!=sizeof value || os_mbuf_copydata(ctx->om,0,sizeof value,value)
       || !phone_time_valid(value,sizeof value,pd[3]))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    memcpy(calendar,value,sizeof value);timeSent=true;
    bus_publish(PHONE_TIME_REG,calendar);
    return 0;
}
const ble_uuid128_t controlUUID=BLE_UUID128_INIT(0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,
    0x91,0x45,0xf7,0xcd,0x45,0x30,0x15,0x50);
phone::Control commands;
void resetControl(){
    commands={};
    bus_publish(CONTROL_REQUEST,commands.request);
}
int control(uint16_t conn,uint16_t,ble_gatt_access_ctxt *ctx,void*){
    uint8_t v[20];
    if(conn!=link || !sharing || !subscribed || !(pd[4]&CONTROL_CAP) || ota::busy() ||
       ctx->op!=BLE_GATT_ACCESS_OP_WRITE_CHR)return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    if(OS_MBUF_PKTLEN(ctx->om)!=sizeof v || os_mbuf_copydata(ctx->om,0,sizeof v,v) ||
       !commands.input(v,sizeof v,now()))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if(commands.ready)bus_publish(CONTROL_REQUEST,commands.request);
    return 0;
}
ble_gatt_chr_def chars[5]{};
ble_gatt_svc_def services[2]{};
void init(){
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set(name));
    chars[0].uuid=&stream.u;
    chars[0].access_cb=deny;
    chars[0].flags=BLE_GATT_CHR_F_NOTIFY;
    chars[0].val_handle=&handle;
    ota::init(chars[1]);
    chars[2].uuid=&clockUUID.u;
    chars[2].flags=BLE_GATT_CHR_F_WRITE;
    chars[2].access_cb=syncTime;
    chars[3].uuid=&controlUUID.u;
    chars[3].flags=BLE_GATT_CHR_F_WRITE;
    chars[3].access_cb=control;
    services[0].type=BLE_GATT_SVC_TYPE_PRIMARY;
    services[0].uuid=&service.u;
    services[0].characteristics=chars;
    ESP_ERROR_CHECK(ble_gatts_count_cfg(services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(services));
}
void receive(const uint8_t *p,unsigned len){
    if(!phone::valid(p,len) || (sharing && (p[4]&1) && p[3]==pd[3]))return;
    memcpy(pd,p,len);
    sharing=p[4]&1;dirty=true;last=now();
}
int event(ble_gap_event *e,void*){
    switch(e->type){
    case BLE_GAP_EVENT_CONNECT:
        if(!e->connect.status){
            if(link==none && sharing){link=e->connect.conn_handle;timeSent=false;clearCalendar();}
            else ble_gap_terminate(e->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if(link==e->disconnect.conn.conn_handle){
            resetControl();ota::stop();link=none;subscribed=false;part=5;
        }
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if(link==e->subscribe.conn_handle && handle==e->subscribe.attr_handle){
            resetControl();subscribed=e->subscribe.cur_notify;part=5;dirty=true;
        }
        break;
    }
    return 0;
}
int advertise(){
    uint8_t ad[21]={2,1,6,17,7},rsp[12]={11,9};
    memcpy(ad+5,service.value,16);
    memcpy(rsp+2,name,10);
    int rc=ble_gap_adv_set_data(ad,sizeof ad);
    if(!rc)rc=ble_gap_adv_rsp_set_data(rsp,sizeof rsp);
    ble_gap_adv_params p{};
    p.conn_mode=BLE_GAP_CONN_MODE_UND;
    p.disc_mode=BLE_GAP_DISC_MODE_GEN;
    p.itvl_min=400;p.itvl_max=480;
    if(!rc)rc=ble_gap_adv_start(addrType,nullptr,BLE_HS_FOREVER,&p,event,nullptr);
    return rc;
}
void tick(){
    if(now()-last>2600)sharing=false;
    if(calendar[0] && (!sharing || link==none || uint8_t(pd[3]-calendar[3])>1))clearCalendar();
    if(commands.expired(now()) || (!sharing && (commands.ready || commands.next)))resetControl();
    if(!sharing){
        if(ble_gap_adv_active())ble_gap_adv_stop();
        if(link!=none)ble_gap_terminate(link,BLE_ERR_REM_USER_CONN_TERM);
        part=5;return;
    }
    if(link==none){
        if(!ble_gap_adv_active() && reached(retryAt)){
            if(advertise())retryAt=now()+500;
        }
        return;
    }
    if(!subscribed)return;
    if(commands.notify){
        auto *msg=ble_hs_mbuf_from_flat(commands.reply,CONTROL_REPLY);
        if(msg && !ble_gatts_notify_custom(link,handle,msg))resetControl();
        return;
    }
    if(part==5 && dirty){
        phone::compose(body,pd,frame,version,phoneStatus);
        dirty=false;part=0;
    }
    if(part==5)return;
    uint8_t chunk[20];
    phone::fragment(chunk,body,part);
    auto *om=ble_hs_mbuf_from_flat(chunk,sizeof chunk);
    if(om && !ble_gatts_notify_custom(link,handle,om) && ++part==5)++sent;
}
}

namespace central {
enum Phase { Idle,Scanning,Connecting,Discover,Ready,Waiting,Closing };
Phase phase=Idle;
uint16_t link=none,first,last,writeId,notifyId,cccd,bqId;
uint32_t due,deadline;
uint8_t list[50],scan[50];
unsigned rounds,connections,errors;
int lastError;
la::Pair pair;
ant_rx::Parser ant;
bool antAck;
la::Settings config;
uint8_t pending[LA_CMD];
bool queued,bqFresh;
uint16_t bqSeq;
const ble_uuid128_t laService=BLE_UUID128_INIT(1,0x10,0x2e,0xc7,0x8a,0x0e,0x73,0x90,
    0xe1,0x11,0xc2,8,0x60,0x27,0,0);
const ble_uuid16_t bqService=BLE_UUID16_INIT(0xffe0);
void clear(){
    if(config.active){
        config.finish(LA_FAILED);
        bus_publish(0xa8,config.reply);
    }
    queued=false;crypto_wipe(pending,sizeof pending);
    ant.reset();antAck=false;pair={};first=last=writeId=notifyId=cccd=bqId=0;bqFresh=false;
    publish(1);
}
void idle(unsigned wait){
    link=none;phase=Idle;due=now()+wait;
    clear();
}
void drop(int error=0){
    if(error){++errors;lastError=error;}
    if(phase==Closing)return;
    clear();
    phase=Closing;deadline=now()+4000;
    if(ble_gap_disc_active())ble_gap_disc_cancel();
    if(link!=none){
        if(ble_gap_terminate(link,BLE_ERR_REM_USER_CONN_TERM)!=BLE_HS_ENOTCONN)return;
    }else if(ble_gap_conn_active()){
        ble_gap_conn_cancel();return;
    }
    idle(200);
}
void select(const uint8_t *id){
    if(memcmp(target,id,10)){
        memcpy(target,id,10);
        drop();
    }
    lease=now();enabled=true;
}
void ready(unsigned delay){
    phase=Ready;due=now()+delay;
}
void settings(const Message &m){
    if(ota::busy() || !live || target[0]!=3 || queued || config.active ||
       memcmp(m.data,target,10))return;
    memcpy(pending,m.data,m.len);queued=true;
}
bool valid(uint16_t h){return h==link && phase==Discover;}
int subscribed(uint16_t h,const ble_gatt_error *err,ble_gatt_attr*,void*){
    if(valid(h)){
        if(err->status)drop(err->status);
        else ready(150);
    }
    return 0;
}
int descriptor(uint16_t h,const ble_gatt_error *err,uint16_t chr,const ble_gatt_dsc *d,void*){
    if(!valid(h))return 0;
    if(!err->status){
        if(chr==notifyId && ble_uuid_u16(&d->uuid.u)==0x2902)cccd=d->handle;
    }else if(err->status==BLE_HS_EDONE && cccd){
        const uint8_t on[]={1,0};
        if(int rc=ble_gattc_write_flat(h,cccd,on,2,subscribed,nullptr))drop(rc);
    }else drop(err->status);
    return 0;
}
int characteristic(uint16_t h,const ble_gatt_error *err,const ble_gatt_chr *c,void*){
    if(!valid(h))return 0;
    if(!err->status){
        if(target[0]==ant_rx::brand){
            if(ble_uuid_u16(&c->uuid.u)==ant_rx::characteristic &&
               (c->properties & BLE_GATT_CHR_PROP_NOTIFY) &&
               (c->properties & (BLE_GATT_CHR_PROP_WRITE_NO_RSP|BLE_GATT_CHR_PROP_WRITE))){
                notifyId=writeId=c->val_handle;
                antAck=!(c->properties & BLE_GATT_CHR_PROP_WRITE_NO_RSP);
            }
            return 0;
        }
        if(c->uuid.u.type!=BLE_UUID_TYPE_128)return 0;
        auto u=c->uuid.u128.value;
        if(target[0]==1 && !memcmp(u,bridge::uuid,16) && (c->properties & BLE_GATT_CHR_PROP_READ))
            bqId=c->val_handle;
        if(target[0]==3 && u[1]==0 && !memcmp(u+2,laService.value+2,14)){
            if(u[0]==1 && (c->properties & BLE_GATT_CHR_PROP_WRITE_NO_RSP))writeId=c->val_handle;
            if(u[0]==2 && (c->properties & BLE_GATT_CHR_PROP_NOTIFY))notifyId=c->val_handle;
        }
    }else if(err->status!=BLE_HS_EDONE)drop(err->status);
    else if(bqId)ready(0);
    else if(writeId && notifyId && notifyId<last){
        if(int rc=ble_gattc_disc_all_dscs(h,notifyId,notifyId+1,descriptor,nullptr))drop(rc);
    }else drop(-2);
    return 0;
}
int service(uint16_t h,const ble_gatt_error *err,const ble_gatt_svc *svc,void*){
    if(!valid(h))return 0;
    if(!err->status){first=svc->start_handle;last=svc->end_handle;}
    else if(err->status==BLE_HS_EDONE && first && first<last){
        if(int rc=ble_gattc_disc_all_chrs(h,first,last,characteristic,nullptr))drop(rc);
    }else drop(err->status);
    return 0;
}
int discover(uint16_t h,const ble_gatt_error*,uint16_t,void*){
    if(valid(h)){
        const auto *uuid=target[0]==3?&laService.u:&bqService.u;
        if(int rc=ble_gattc_disc_svc_by_uuid(h,uuid,service,nullptr))drop(rc);
    }
    return 0;
}
int bqRead(uint16_t h,const ble_gatt_error *err,ble_gatt_attr *attr,void*){
    if(h!=link || phase!=Waiting)return 0;
    uint8_t buf[bridge::size],data[la::size]={};
    bridge::Data d;
    if(err->status || !attr || OS_MBUF_PKTLEN(attr->om)!=bridge::size ||
       os_mbuf_copydata(attr->om,0,sizeof buf,buf) || !bridge::decode(buf,sizeof buf,d)){
        drop(-3);return 0;
    }
    if(!bqFresh || d.seq!=bqSeq){
        auto &s=d.s;
        data[10]=s.cells;data[11]=s.soc;la::put(data+12,s.mv);
        uint32_t ma=int(s.rawMa)*s.scale,remaining=uint32_t(s.left)*s.scale;
        la::put(data+14,ma>>16);la::put(data+16,ma);
        la::put(data+18,remaining>>16);la::put(data+20,remaining);
        unsigned full=uint32_t(s.full)*s.scale/10;
        la::put(data+22,full>65535?65535:full);la::put(data+24,s.temp);
        for(unsigned i=0;i<s.cells;i++)la::put(data+26+2*i,s.cell[i]);
        la::put(data+38,s.soh);la::put(data+40,s.cycles);
        bqSeq=d.seq;bqFresh=true;seq=d.seq;publish(3,data);
    }else if(now()-captured>3500){drop(-4);return 0;}
    ready(600);return 0;
}
void notification(os_mbuf *om){
    if(target[0]==ant_rx::brand){
        uint8_t data[la::size];
        for(;om;om=SLIST_NEXT(om,om_next)){
            if(ant.append(om->om_data,om->om_len,data)){
                ++seq;publish(3,data);ready(900);break;
            }
        }
        return;
    }
    uint8_t data[69];
    unsigned n=OS_MBUF_PKTLEN(om);
    if(!n || n>sizeof data || os_mbuf_copydata(om,0,n,data)){drop(-5);return;}
    if(config.active){
        bool good=config.append(data,n);
        crypto_wipe(data,sizeof data);
        if(!config.active){
            bus_publish(0xa8,config.reply);
            if(good)ready(100);else drop(-6);
        }else if(!config.used)ready(config.delay());
        return;
    }
    switch(pair.append(data,n)){
    case la::Pair::Error:drop(-7);break;
    case la::Pair::More:break;
    case la::Pair::Summary:ready(100);break;
    case la::Pair::Complete:++seq;publish(3,pair.data);ready(600);break;
    }
}
int event(ble_gap_event*,void*);
void advertiseReport(const ble_gap_disc_desc &d){
    if(phase!=Scanning || !enabled || !d.data)return;
    uint8_t id[10]{};
    if(!receiver::identify(d.data,d.length_data,d.addr.val,id))return;
    unsigned i=0;
    while(i<scan[3] && memcmp(scan+4+i*11,id,10))++i;
    if(i<4){
        memcpy(scan+4+i*11,id,10);scan[14+i*11]=uint8_t(d.rssi);
        if(i==scan[3])++scan[3];
    }
    if(memcmp(id,target,10))return;
    ble_addr_t addr=d.addr;
    phase=Connecting;deadline=now()+5000;
    ble_gap_disc_cancel();
    ble_gap_conn_params p{};
    p.scan_itvl=96;p.scan_window=64;
    p.itvl_min=32;p.itvl_max=48;p.supervision_timeout=400;
    if(int rc=ble_gap_connect(addrType,&addr,4000,&p,event,nullptr))drop(rc);
}
int event(ble_gap_event *e,void*){
    switch(e->type){
    case BLE_GAP_EVENT_DISC:advertiseReport(e->disc);break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if(phase==Scanning){
            ++rounds;
            la::put(scan+48,la::crc(scan,48));
            memcpy(list,scan,sizeof list);
            bus_publish(0xa2,list);
            idle(target[0]?750:200);
        }
        break;
    case BLE_GAP_EVENT_CONNECT:
        if(e->connect.status){
            lastError=e->connect.status;idle(400);
        }else if(!enabled || phase!=Connecting){
            ble_gap_terminate(e->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        }else{
            ++connections;link=e->connect.conn_handle;
            publish(2);phase=Discover;deadline=now()+5500;
            if(ble_gattc_exchange_mtu(link,discover,nullptr))discover(link,nullptr,0,nullptr);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if(link==e->disconnect.conn.conn_handle)idle(350);
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if(link==e->notify_rx.conn_handle && phase==Waiting && (target[0]==3 || target[0]==ant_rx::brand) &&
           notifyId==e->notify_rx.attr_handle)notification(e->notify_rx.om);
        break;
    }
    return 0;
}
void tick(){
    if(enabled && now()-lease>2400){enabled=false;drop();}
    if(phase==Closing){
        if(reached(deadline)){
            if(link!=none && ble_gap_conn_find(link,nullptr)==0){
                ble_gap_terminate(link,BLE_ERR_REM_USER_CONN_TERM);
                deadline=now()+2000;return;
            }
            idle(300);
        }
        return;
    }
    if(!enabled)return;
    if(live && now()-captured>1800){
        // As on CH582, a pending edit must not outlive its telemetry.
        queued=false;crypto_wipe(pending,sizeof pending);
        publish(2);
    }
    if(phase==Waiting && reached(deadline) && config.readAfterSilence())ready(0);
    if(phase!=Idle && phase!=Ready && reached(deadline)){drop(-8);return;}
    if(phase==Idle && reached(due)){
        memset(scan,0,sizeof scan);
        memcpy(scan,"LS\1",3);
        ble_gap_disc_params p{};
        p.itvl=160;p.window=48;p.filter_duplicates=0;
        phase=Scanning;deadline=now()+3000;
        if(int rc=ble_gap_disc(addrType,1800,&p,event,nullptr))drop(rc);
    }
    if(phase!=Ready)return;
    if(queued && !pair.cells && !config.active){
        if(la::Settings::refreshFirst(pending,now()-captured)){
            due=now();
        }else{
            bool ok=config.begin(pending,target,now(),pair.data[10],now()-captured);
            crypto_wipe(pending,sizeof pending);queued=false;
            if(ok && !config.active)bus_publish(0xa8,config.reply);
            else if(config.active)due=now()+60;
        }
    }
    if(!reached(due))return;
    phase=Waiting;deadline=now()+config.timeout();
    if(bqId){
        if(int rc=ble_gattc_read(link,bqId,bqRead,nullptr))drop(rc);
        return;
    }
    if(target[0]==ant_rx::brand){
        ant.reset();
        int rc=antAck?ble_gattc_write_flat(link,writeId,ant_rx::query,sizeof ant_rx::query,nullptr,nullptr):
                      ble_gattc_write_no_rsp_flat(link,writeId,ant_rx::query,sizeof ant_rx::query);
        if(rc)drop(rc);
        return;
    }
    uint8_t request[16]={};
    if(config.active){
        if(config.writing() && (now()-captured>1450 || now()-lease>1800)){drop(-9);return;}
        config.request(request);
    }else la::query(request,pair.cells);
    if(int rc=ble_gattc_write_no_rsp_flat(link,writeId,request,config.active?config.length():8))drop(rc);
}
}

// USB-only power tests. No arbitrary commands to the BMS, no access to
// credentials. A valid host command preempts the test until the next boot.
namespace bench {
bool testing,radio,share;
uint32_t start,sentAt;
uint8_t selected[10],counter;
void stop(){
    if(testing){
        enabled=false;central::drop();mobile::sharing=false;
        memset(target,0,10);publish(1);
    }
    testing=radio=share=false;
}
void status(){
    auto c=bus_counts();
    int len=printf("C3 %s %s phase=%d live=%d seq=%u mV=%u adv=%d phone=%d notify=%u "
           "I2C=%u/%u/%u links=%u errors=%u last=%d scan=%u",
           name,hostBus.owned?"PD300":testing?"TEST":"IDLE",int(central::phase),live,seq,
           la::be(frame+17),ble_gap_adv_active(),mobile::link!=none,mobile::sent,
           c.writes,c.reads,c.drops,central::connections,central::errors,
           central::lastError,central::rounds);
    len+=printf(" fw=%u cdg_ms=%ld a3=%u a6=%u a7=%u invalid=%u share=%d sub=%d",
                unsigned(version),hostBus.owned?long(now()-hostBus.received):-1L,
                hostBus.select,hostBus.phone,hostBus.settings,hostBus.invalid,
                mobile::sharing,mobile::subscribed);
    for(unsigned i=0;i<central::list[3];i++){
        auto p=central::list+4+11*i;
        len+=printf(" %s-%05u(%d)",p[0]==BMS_ANT?"ANT":p[0]==3?"LA":"BQ",unsigned(la::wide(p+6)&0xffffff),int(int8_t(p[10])));
    }
    // macOS CDC can hold a full last USB packet until another short packet.
    // Include CRLF in the byte count so a 128-byte line is flushed too.
    if((len+2)%64==0)putchar(' ');
    putchar('\n');fflush(stdout);
}
void command(const char *s){
    if(!strcmp(s,"status"))return status();
    if(hostBus.owned){puts("PD300 active");return;}
    if(!strcmp(s,"off")){stop();return status();}
    bool scan=!strcmp(s,"scan"),only=!strcmp(s,"phone"),dual=!strncmp(s,"dual ",5);
    uint8_t id[10]{};
    if(!scan && !only){
        if((!dual && strncmp(s,"link ",5)) || strlen(s)!=10 || strspn(s+5,"0123456789")!=5)return;
        unsigned suffix=atoi(s+5),matches=0;
        for(unsigned i=0;i<central::list[3];i++){
            auto p=central::list+4+11*i;
            if((la::wide(p+6)&0xffffff)==suffix){memcpy(id,p,10);++matches;}
        }
        if(matches!=1){puts("scan first: no unique match");return;}
    }
    // Measure the incremental phone cost without reconnecting the pack.
    if(testing && radio && id[0] && !memcmp(selected,id,10)){
        share=dual;if(!share)mobile::sharing=false;
        start=now();sentAt=start-1000;status();return;
    }
    stop();testing=true;radio=!only;share=dual||only;
    memcpy(selected,id,sizeof selected);
    start=now();sentAt=start-1000;
    status();
}
void tick(){
    static char line[24];
    static unsigned used;
    static uint32_t at;
    if(now()-at>=200){
        at=now();
        char buf[32];
        int n=read(STDIN_FILENO,buf,sizeof buf);
        for(int i=0;i<n;i++){
            char c=buf[i];
            if(c=='\r'||c=='\n'){
                if(used && used<sizeof line){line[used]=0;command(line);}
                used=0;
            }else if(used<sizeof line)line[used++]=c;
        }
    }
    if(!testing)return;
    if(now()-start>=600000){stop();return;}
    if(now()-sentAt<1000)return;
    sentAt=now();
    if(radio)central::select(selected);
    if(share){
        uint8_t p[40]={'S','P',1,++counter,1};
        // No host, no port data. Build 0 identifies a USB bench session.
        la::put(p+38,la::crc(p,38));mobile::receive(p,sizeof p);
    }
}
}
void tick(ble_npl_event*){
    Message m{};
    for(unsigned i=0;i<8 && bus_pop(&m);i++){
        if(m.reg==CONTROL_RESPONSE && m.len==CONTROL_REPLY){
            mobile::commands.response(m.data);
            continue;
        }
        const auto op=hostBus.accept(m,now());
        if(op==cdg::Command::Select || op==cdg::Command::Phone){
            bench::stop();
            if(op==cdg::Command::Select)central::select(m.data);
            else mobile::receive(m.data,m.len);
        }else if(op==cdg::Command::Settings)central::settings(m);
        crypto_wipe(&m,sizeof m);
    }
    bench::tick();
    central::tick();
    mobile::tick();
    ota::tick(mobile::sharing);
    unsigned period=mobile::part<5 || central::config.active?20:enabled?40:100;
    ble_npl_callout_reset(&timer,ble_npl_time_ms_to_ticks32(period));
}
void onSync(){
    ESP_ERROR_CHECK(ble_hs_id_infer_auto(0,&addrType));
    ota::synced();
    ble_npl_callout_reset(&timer,1);
}
void reset(int){
    ota::stop();
    ble_npl_callout_stop(&timer);
    mobile::link=none;mobile::sharing=mobile::subscribed=false;
    enabled=false;central::idle(200);
}
void host(void*){
    nimble_port_run();
    nimble_port_freertos_deinit();
}
}
bool ota::permitted(uint16_t conn){
    return conn==mobile::link && mobile::sharing && mobile::subscribed &&
           !central::config.active && !central::queued;
}
#ifdef SOLIS_C3_LOOPBACK
extern "C" void loopback(void);
#endif
extern "C" void app_main(){
    ESP_ERROR_CHECK(nvs_flash_init());
    esp_pm_config_t pm{};
    pm.min_freq_mhz=10;pm.max_freq_mhz=80;
    // The CDG master can issue a repeated START at any time.
    pm.light_sleep_enable=false;
    ESP_ERROR_CHECK(esp_pm_configure(&pm));
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac,ESP_MAC_BASE));
    snprintf(name,sizeof name,"Solis-%02X%02X",mac[4],mac[5]);
    publish(1);
    bus_init();
#ifdef SOLIS_C3_LOOPBACK
    loopback();return;
#endif
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb=onSync;
    ble_hs_cfg.reset_cb=reset;
    mobile::init();
    ble_npl_callout_init(&timer,nimble_port_get_dflt_eventq(),tick,nullptr);
    printf("Solis C3 %s v%d SDA=6 SCL=7\n",name,SOLIS_C3_VERSION);
    nimble_port_freertos_init(host);
}
