#include "platform.h"
#include "lian_settings.h"
#include "receiver_scan.h"
#ifdef SOLIS_RX_APP
#include "iap/app.h"
#define SOLIS_RX_PHONE
#endif
#ifdef SOLIS_RX_PHONE
#include "phone.h"
#endif
#include "host_usb.h"

namespace {
#ifdef SOLIS_RX_PHONE
uint8_t target[10],pending[12],control[76],frame[la::report],tx[CONTROL_SIZE],reg;
#else
uint8_t target[10],pending[12],control[LA_CMD],frame[la::report],tx[la::list],reg;
#endif
uint8_t scan[la::list],results[la::list];
volatile bool requested,configPending;
uint8_t configCommand[LA_CMD],configResult[LA_REPLY];
la::Settings config;
void configPublish(){
    PFIC_DisableIRQ(I2C_IRQn);
    asm volatile("" ::: "memory");
    memcpy(configResult,config.reply,LA_REPLY);
    asm volatile("" ::: "memory");
    PFIC_EnableIRQ(I2C_IRQn);
}

volatile uint16_t controls,reads;
uint16_t rounds,reports,extended,responses,names,nations,matches,leases,notifies,links;
uint8_t lastError,lastPhase,nameType,nameLen;
uint32_t monitorStart;
bool surveying;
bool sending;
unsigned pos,rx;
uint8_t seq,status,phoneStatus;
void publish(uint8_t state,const uint8_t *sample=nullptr) {
    uint8_t pkt[la::report];
    la::packet(pkt,target,state,seq,sample);
    phoneStatus=state==3 && target[0]==3?sample[0]:0;
    PFIC_DisableIRQ(I2C_IRQn);
    asm volatile("" ::: "memory");
    memcpy(frame,pkt,sizeof pkt);
    asm volatile("" ::: "memory");
    PFIC_EnableIRQ(I2C_IRQn);
    status=state;
}
[[maybe_unused]] void slaveInit() {
    GPIOB_ModeCfg(GPIO_Pin_12|GPIO_Pin_13,GPIO_ModeIN_Floating);
    I2C_Init(I2C_Mode_I2C,100000,I2C_DutyCycle_2,I2C_Ack_Enable,I2C_AckAddr_7bit,la::address<<1);
    publish(1);
    R16_I2C_CTRL2|=RB_I2C_ITERREN|RB_I2C_ITEVTEN|RB_I2C_ITBUFEN;
}
}
extern "C" __INTERRUPT __HIGH_CODE void I2C_IRQHandler() {
    uint16_t f=R16_I2C_STAR1;
    if(f&(RB_I2C_AF|RB_I2C_BERR|RB_I2C_ARLO|RB_I2C_OVR|RB_I2C_TIMEOUT)) {
        R16_I2C_STAR1=uint16_t(~(f&0xff00));
        sending=false;rx=0;reg=0;
        return;
    }
    if(f&RB_I2C_RxNE) {
        uint8_t v=R16_I2C_DATAR;
        if(!rx) reg=v;
        else if(rx<=sizeof control) control[rx-1]=v;
        if(rx<255) ++rx;
    }
    if(f&RB_I2C_STOPF) {
        R16_I2C_CTRL1|=RB_I2C_PE;
        sending=false;
#ifdef SOLIS_RX_PHONE
        if(reg==CONTROL_RESPONSE && rx==1+CONTROL_REPLY)phone::answer(control);
        if(reg==0xa6 && (rx==41 || rx==77)) phone::receive(control,rx-1);
#endif
#ifdef SOLIS_RX_APP
        if(reg==0xa4 && rx==49) update::receive(control);
#endif
        if(reg==0xa7 && rx==1+(control[15]==LA_READ?LA_SHORT:LA_CMD) && !configPending && status==3 && control[0]==3 && target[0]==3){
            memcpy(configCommand,control,LA_CMD);
            asm volatile("" ::: "memory");
            configPending=true;
        }
        if(reg==0xa7)memset(control,0,LA_CMD);
        if(reg==0xa3 && rx==13) {
            ++controls;
            memcpy(pending,control,12);
            asm volatile("" ::: "memory");
            requested=true;
        }
    }
    if(f&RB_I2C_ADDR) {
        sending=R16_I2C_STAR2&RB_I2C_TRA;
        if(!sending) { rx=0;reg=0; }
        else {
            ++reads;pos=0;
            memset(tx,0xff,sizeof tx);
#ifdef SOLIS_RX_PHONE
            if(reg==CONTROL_REQUEST && rx==1 && phone::commands.ready)memcpy(tx,phone::commands.request,CONTROL_SIZE);
            if(reg==PHONE_TIME_REG && rx==1)memcpy(tx,phone::calendar,PHONE_TIME_SIZE);
#endif
#ifdef SOLIS_RX_APP
            if(reg==0xa5 && rx==1) memcpy(tx,&update::output,sizeof update::output);
#endif
            if(reg==0xa8 && rx==1)memcpy(tx,configResult,LA_REPLY);
            if(reg==la::command && rx==1) memcpy(tx,frame,sizeof frame);
            if(reg==0xa2 && rx==1) memcpy(tx,results,sizeof results);
        }
    }
    if(sending && (R16_I2C_STAR1&RB_I2C_TxE))
        R16_I2C_DATAR=pos<sizeof tx?tx[pos++]:0xff;
}

namespace {
// Discover the actual service, characteristic declarations and CCCD.
// Parameter writes are restricted to an authenticated local transaction.
uint8_t service[]={1,0x10,0x2e,0xc7,0x8a,0x0e,0x73,0x90,0xe1,0x11,0xc2,8,0x60,0x27,0,0};
enum Phase { Boot,Idle,Scan,Link,Exchange,BqRead,Service,Chars,Desc,Subscribe,Send,Await,Closing };
Phase phase=Boot;
uint16_t conn=INVALID_CONNHANDLE,first,last,writeId,notifyId,cccd;
uint8_t peer[6],kind;
bool found,issued,enabled;
uint32_t due,deadline,lease,captured;
la::Pair pair;
ant_rx::Parser ant;
bool antAck;
uint8_t antService[]={0xe0,0xff};
void enter(Phase next,unsigned wait=0) {
    phase=next;issued=false;due=millisNow()+wait;deadline=due+3500;
}
void reset() {
    conn=INVALID_CONNHANDLE;
    first=last=writeId=notifyId=cccd=0;
    if(config.active){config.finish(LA_FAILED);configPublish();}
    publish(1);
    memset(configCommand,0,LA_CMD);configPending=false;
    ant.reset();antAck=false;pair={};captured=0;enter(Idle,300);
}
void drop() {
    lastPhase=phase;
    publish(1);
    if(phase==Scan) GAPRole_CentralCancelDiscovery();
    else if(conn!=INVALID_CONNHANDLE || phase==Link) {
        if(GAPRole_TerminateLink(conn)==SUCCESS) { enter(Closing);return; }
    }
    reset();
}
#ifdef SOLIS_RX_DUAL_BENCH
#include "dual_bench.h"
#endif
template<class Report> void advert(const Report &d) {
    if(phase!=Scan || !d.pEvtData || !d.dataLen)return;
    ++reports;
    if(d.eventType==GAP_ADRPT_SCAN_RSP || d.eventType==GAP_ADRPT_EXT_SCAN_RESPONSE)++responses;
    const uint8_t *p=d.pEvtData;
    for(unsigned n=d.dataLen;n && *p && *p<n;){
        unsigned len=*p+1;
        if(p[1]==8 || p[1]==9){
            ++names;
            if(len>=7 && !memcmp(p+2,"LABMS",5)){nameType=p[1];nameLen=len-2;}
        }
        if(p[1]==0xff && len==11 && !memcmp(p+4,"Nations",7))++nations;
        n-=len;p+=len;
    }
    uint8_t id[10]={};
    if(!receiver::identify(d.pEvtData,d.dataLen,d.addr,id))return;
#ifdef SOLIS_RX_DUAL_BENCH
    if(!enabled || id[0]!=3 || !bench::matches(d.pEvtData,d.dataLen))return;
    memcpy(target,id,10);
#endif
    ++matches;
    if(!memcmp(id,target,10)) {
        kind=d.addrType;memcpy(peer,d.addr,6);found=true;
    }
    unsigned i=0;
    while(i<scan[3] && memcmp(scan+4+11*i,id,10)) ++i;
    if(i<4) {
        memcpy(scan+4+11*i,id,10);scan[14+11*i]=d.rssi;
        if(i==scan[3]) ++scan[3];
    }
}
void gap(gapRoleEvent_t *e) {
    switch(e->gap.opcode) {
    case GAP_DEVICE_INIT_DONE_EVENT:reset();break;
    case GAP_DEVICE_INFO_EVENT:advert(e->deviceInfo);break;
    case GAP_EXT_ADV_DEVICE_INFO_EVENT:
        if((e->deviceExtAdvInfo.eventType&GAP_ADRPT_EXT_DATA_MASK)==GAP_ADRPT_EXT_DATA_COMPLETE){
            ++extended;advert(e->deviceExtAdvInfo);
        }
        break;
    case GAP_DEVICE_DISCOVERY_EVENT:
        if(phase!=Scan) break;
        ++rounds;
        la::put(scan+48,la::crc(scan,48));
        PFIC_DisableIRQ(I2C_IRQn);
        asm volatile("" ::: "memory");
        memcpy(results,scan,sizeof scan);
        asm volatile("" ::: "memory");
        PFIC_EnableIRQ(I2C_IRQn);
        if(!enabled || !found || GAPRole_CentralEstablishLink(TRUE,FALSE,kind,peer)!=SUCCESS) reset();
        else enter(Link);
        break;
    case GAP_LINK_ESTABLISHED_EVENT:
        if(e->gap.hdr.status!=SUCCESS) { reset();break; }
        conn=e->linkCmpl.connectionHandle;
        if(phase!=Link || !enabled) { drop();break; }
        ++links;publish(2);enter(Exchange,150);break;
    case GAP_LINK_TERMINATED_EVENT:reset();break;
    }
}
gapCentralRoleCB_t role={nullptr,gap,nullptr};
bool write(bool subscribe) {
    attWriteReq_t r{};
    r.handle=subscribe?cccd:writeId;
    r.cmd=!subscribe && !antAck;
    r.len=subscribe?2:target[0]==ant_rx::brand?sizeof ant_rx::query:config.active?config.length():8;
    r.pValue=(uint8_t*)GATT_bm_alloc(conn,ATT_WRITE_REQ,r.len,nullptr,0);
    if(!r.pValue) return false;
    if(subscribe) { r.pValue[0]=1;r.pValue[1]=0; }
    else if(target[0]==ant_rx::brand){ant.reset();memcpy(r.pValue,ant_rx::query,r.len);}
    else if(config.active)config.request(r.pValue);
    else la::query(r.pValue,pair.cells);
    auto result=subscribe?GATT_WriteCharDesc(conn,&r,taskId):antAck?GATT_WriteCharValue(conn,&r,taskId):GATT_WriteNoRsp(conn,&r);
    if(result==SUCCESS) return true;
    GATT_bm_free((gattMsg_t*)&r,ATT_WRITE_REQ);return false;
}
void message(gattMsgEvent_t *m) {
    if(m->connHandle!=conn || phase==Closing) return;
    if(m->hdr.status==bleTimeout) { drop();return; }
    if(m->method==ATT_ERROR_RSP)lastError=m->msg.errorRsp.errCode;
    bool end=m->hdr.status==bleProcedureComplete || m->method==ATT_ERROR_RSP;
    if(phase==BqRead && m->method==ATT_READ_BY_TYPE_RSP && m->hdr.status==SUCCESS) {
        auto &r=m->msg.readByTypeRsp;
        bridge::Data d;
        if(r.numPairs!=1 || r.len!=bridge::size+2 || !r.pDataList ||
           !bridge::decode(r.pDataList+2,bridge::size,d)) { drop();return; }
        auto &s=d.s;
        uint8_t data[la::size]={};
        data[10]=s.cells;data[11]=s.soc;la::put(data+12,s.mv);
        uint32_t ma=int(s.rawMa)*s.scale, remaining=uint32_t(s.left)*s.scale;
        la::put(data+14,ma>>16);la::put(data+16,ma);
        la::put(data+18,remaining>>16);la::put(data+20,remaining);
        unsigned full=uint32_t(s.full)*s.scale/10;
        la::put(data+22,full>65535?0:full);la::put(data+24,s.temp);
        la::put(data+38,s.soh);la::put(data+40,s.cycles);
        for(unsigned i=0;i<s.cells;i++) la::put(data+26+i*2,s.cell[i]);
        if(seq!=uint8_t(d.seq) || !captured) {
            seq=d.seq;captured=millisNow();publish(3,data);
            deadline=millisNow()+3500;
        }
    } else if(phase==Service) {
        auto &r=m->msg.findByTypeValueRsp;
        if(m->method==ATT_FIND_BY_TYPE_VALUE_RSP && r.numInfo && r.pHandlesInfo) {
            first=ATT_ATTR_HANDLE(r.pHandlesInfo,0);
            last=ATT_GRP_END_HANDLE(r.pHandlesInfo,0);
        }
        if(end) { if(first && first<last) enter(Chars); else drop(); }
    } else if(phase==Chars) {
        auto &r=m->msg.readByTypeRsp;
        if(target[0]==ant_rx::brand && m->method==ATT_READ_BY_TYPE_RSP && r.len==7 && r.pDataList){
            for(unsigned i=0;i<r.numPairs;i++){
                auto p=r.pDataList+7*i;
                uint16_t id=sim::u16(p+3);
                if(id<=first || id>last || sim::u16(p+5)!=ant_rx::characteristic ||
                   !(p[2]&GATT_PROP_NOTIFY) || !(p[2]&(GATT_PROP_WRITE_NO_RSP|GATT_PROP_WRITE)))continue;
                notifyId=writeId=id;antAck=!(p[2]&GATT_PROP_WRITE_NO_RSP);
            }
        }
        if(target[0]==3 && m->method==ATT_READ_BY_TYPE_RSP && r.len==21 && r.pDataList) {
            for(unsigned i=0;i<r.numPairs;i++) {
                auto p=r.pDataList+21*i;
                uint16_t id=p[3]|(p[4]<<8);
                if(id<=first || id>last || p[6] || memcmp(p+7,service+2,14)) continue;
                if(p[5]==1 && (p[2]&GATT_PROP_WRITE_NO_RSP)) writeId=id;
                if(p[5]==2 && (p[2]&GATT_PROP_NOTIFY)) notifyId=id;
            }
        }
        if(end) { if(writeId && notifyId && notifyId<last) enter(Desc); else drop(); }
    } else if(phase==Desc) {
        auto &r=m->msg.findInfoRsp;
        if(m->method==ATT_FIND_INFO_RSP && r.format==1 && r.numInfo && r.pInfo &&
           r.pInfo[2]==2 && r.pInfo[3]==0x29) cccd=r.pInfo[0]|(r.pInfo[1]<<8);
        if(end) { if(cccd==notifyId+1) enter(Subscribe); else drop(); }
    } else if(phase==Subscribe) {
        if(m->method==ATT_WRITE_RSP && m->hdr.status==SUCCESS) enter(Send,150);
        else if(end) drop();
    } else if(phase==Await && m->method==ATT_HANDLE_VALUE_NOTI) {
        auto &r=m->msg.handleValueNoti;
        if(r.handle!=notifyId) return;
        ++notifies;
        if(target[0]==ant_rx::brand){
            uint8_t data[la::size];
            if(ant.append(r.pValue,r.len,data)){
                ++seq;captured=millisNow();publish(3,data);enter(Send,900);
            }
            return;
        }
        if(config.active){
            bool good=config.append(r.pValue,r.len);
            if(!config.active){
                configPublish();
                if(good)enter(Send,100);else drop();
            }else if(!config.used)enter(Send,config.delay());
            return;
        }
        switch(pair.append(r.pValue,r.len)) {
        case la::Pair::Error:drop();break;
        case la::Pair::More:break;
        case la::Pair::Summary:enter(Send,100);break;
        case la::Pair::Complete:
            ++seq;captured=millisNow();publish(3,pair.data);enter(Send,600);break;
        }
    }
}
void tick() {
    uint32_t now=millisNow();
    if(requested) {
        uint8_t cmd[12];
        PFIC_DisableIRQ(I2C_IRQn);
        asm volatile("" ::: "memory");
        memcpy(cmd,pending,sizeof cmd);requested=false;
        asm volatile("" ::: "memory");
        PFIC_EnableIRQ(I2C_IRQn);
        if(la::be(cmd+10)==la::crc(cmd,10) && (cmd[0]==0 || cmd[0]==1 || cmd[0]==3 || cmd[0]==ant_rx::brand)) {
            if(memcmp(cmd,target,10)) {
                memcpy(target,cmd,10);
                if(phase!=Boot && phase!=Closing) drop();
            }
            ++leases;lease=now;enabled=true;
        }
    }
    if(enabled && now-lease>2400) enabled=false;
    // Reading the monitor permits a scan without CDG, never a connection.
    if(monitor::observed){monitor::observed=false;monitorStart=now;surveying=true;}
    if(now-monitorStart>10000)surveying=false;
    if(phase==Boot) return;
    if(phase==Closing) { if(int32_t(now-deadline)>=0) reset();return; }
    if(!enabled && (!surveying || (phase!=Idle && phase!=Scan))) {
        if(phase!=Idle) drop();
        return;
    }
    if(status==3 && now-captured>1800) publish(2);
    if(phase==Await && int32_t(now-deadline)>=0 && config.readAfterSilence())enter(Send);
    if(phase!=Idle && int32_t(now-deadline)>=0) { drop();return; }
    if(configPending && (status!=3 || target[0]!=3)){memset(configCommand,0,LA_CMD);configPending=false;}
    if(configPending && phase==Send && !pair.cells && !config.active && status==3 && enabled){
        asm volatile("" ::: "memory");
        // Charging, discharging and PD300's own consumption do not gate settings.
        if(la::Settings::refreshFirst(configCommand,now-captured)){
            due=now;
        }else{
            bool accepted=config.begin(configCommand,target,now,pair.data[10],now-captured);
            memset(configCommand,0,LA_CMD);
            configPending=false;
            if(accepted){
                if(config.active)due=now+60;
                else configPublish();
            }
        }
    }
    if(issued || int32_t(now-due)<0) return;
    switch(phase) {
    case Idle:
        found=false;memset(scan,0,sizeof scan);
        scan[0]='L';scan[1]='S';scan[2]=1;
        if(GAPRole_CentralStartDiscovery(DEVDISC_MODE_ALL,TRUE,FALSE)==SUCCESS) enter(Scan);
        else due=now+400;
        break;
    case Exchange: {
        if(ATT_GetMTU(conn)>=bridge::size+4) enter(target[0]==1?BqRead:Service);
        else if(target[0]!=1 && int32_t(deadline-now)<2300) enter(Service);
        else {
            attExchangeMTUReq_t req={BLE_BUFF_MAX_LEN-4};
            GATT_ExchangeMTU(conn,&req,taskId);due=now+900;
        }
        break;
    }
    case BqRead: {
        attReadByTypeReq_t req{};
        req.startHandle=1;req.endHandle=0xffff;req.type.len=16;
        memcpy(req.type.uuid,bridge::uuid,16);
        GATT_ReadUsingCharUUID(conn,&req,taskId);due=now+350;
        break;
    }
    case Service:
        issued=target[0]==ant_rx::brand?
            GATT_DiscPrimaryServiceByUUID(conn,antService,2,taskId)==SUCCESS:
            GATT_DiscPrimaryServiceByUUID(conn,service,16,taskId)==SUCCESS;
        break;
    case Chars:issued=GATT_DiscAllChars(conn,first,last,taskId)==SUCCESS;break;
    case Desc:issued=GATT_DiscAllCharDescs(conn,notifyId+1,notifyId+1,taskId)==SUCCESS;break;
    case Subscribe:issued=write(true);break;
    case Send:
        if(config.active && config.writing() && (now-captured>1450 || !enabled || now-lease>1800)){
            config.finish(LA_FAILED);configPublish();drop();break;
        }
        if(write(false)){enter(Await);deadline=now+config.timeout();}
        else if(config.active && config.writing()){config.finish(LA_FAILED);configPublish();drop();}
        break;
    default:break;
    }
}
void snapshot(){
    unsigned next=monitor::active^1;
    auto &p=monitor::pages[next][0];
    memcpy(p,"LSB1",4);
    p[4]=phase;p[5]=enabled;p[6]=status;p[7]=seq;
    uint16_t counters[]={controls,reads,leases,rounds,reports,extended,responses,names,nations,matches,links,notifies};
    for(unsigned i=0;i<12;i++)la::put(p+8+2*i,counters[i]);
    p[32]=lastPhase;p[33]=lastError;p[34]=nameType;p[35]=nameLen;
    p[36]=results[3];
    for(int i=0;i<4;i++){
        const uint8_t *row=results+4+11*i;
        p[37+5*i]=row[0];memcpy(p+38+5*i,row+7,4);
    }
    p[57]=target[0];memcpy(p+58,target+7,3);
    // Mask BLE addresses in the USB report. I2C retains the exact identity.
    auto &r=monitor::pages[next][1];
    memcpy(r,frame,sizeof frame);memset(r+5,0,6);la::put(r+47,la::crc(r,47));
#ifdef SOLIS_RX_DUAL_BENCH
    bench::snapshot(r);
#endif
    asm volatile("" ::: "memory");
    monitor::active=next;
}
uint16_t events(uint8_t id,uint16_t ev) {
    if(ev&SYS_EVENT_MSG) {
        auto p=tmos_msg_receive(id);
        if(p) {
            if(*p==GATT_MSG_EVENT) { auto m=(gattMsgEvent_t*)p; message(m); GATT_bm_free(&m->msg,m->method); }
            tmos_msg_deallocate(p);
        }
        return ev^SYS_EVENT_MSG;
    }
    if(ev&START) {
        phase=Boot;
        GATT_RegisterForInd(id);
        GAPRole_CentralStartDevice(id,&bond,&role);
        tmos_set_event(id,TICK);
    }
    if(ev&TICK) {
#ifdef SOLIS_RX_APP
#ifdef SOLIS_BLE_OTA
        update::service(phase!=Boot && phone::started,millisNow(),
            !update::air::busy() && update::app.reserved!=update::air::ticket);
        if(update::app.mode==update::Trial && update::app.reserved==update::air::ticket &&
           update::app.session==update::air::ticket && update::app.flags==1 &&
           update::app.active<2 && update::app.target==1-update::app.active &&
           millisNow()-update::started>=6000 && phone::sharing && phone::started && phase!=Boot)
            update::reset(update::confirmFlag+update::app.target);
#else
        update::service(phase!=Boot && phone::started,millisNow());
#endif
#endif
#ifdef SOLIS_RX_DUAL_BENCH
        bench::drive(millisNow());
#endif
        tick();snapshot();
#ifdef SOLIS_RX_PHONE
        phone::tick(millisNow(),frame,phoneStatus);
#endif
#ifdef SOLIS_RX_APP
        phone::diagnose(millisNow(),frame);
#endif
        tmos_start_task(id,TICK,MS1_TO_SYSTEM_TIME(30));
    }
    return 0;
}
}
int main() {
#ifdef SOLIS_RX_APP
    update::init();
#endif
    constructors();
    SetSysClock(CLK_SOURCE_PLL_60MHz);
#ifdef SOLIS_BLE_OTA
    update::air::init();
#endif
    CH58X_BLEInit(); HAL_Init();
#ifdef SOLIS_RX_PHONE
    GAPRole_PeripheralInit();
#endif
    GAPRole_CentralInit();
#ifdef SOLIS_RX_PHONE
#ifdef SOLIS_RX_DUAL_BENCH
    if(!phone::init() || !bench::rename())return 1;
#else
    phone::init();
#endif
#endif
    GATT_InitClient();
    GAP_SetParamValue(TGAP_FILTER_ADV_REPORTS,FALSE);
    GAP_SetParamValue(TGAP_DISC_SCAN,MS1_TO_SYSTEM_TIME(1800));
    GAP_SetParamValue(TGAP_CONN_EST_INT_MIN,24);
    GAP_SetParamValue(TGAP_CONN_EST_INT_MAX,40);
#ifdef SOLIS_RX_DUAL_BENCH
    publish(1);
#else
    slaveInit();
#endif
    snapshot();monitor::init();
    run(events);
}
