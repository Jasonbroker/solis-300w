#include "platform.h"
#include "bridge.h"

namespace {
bridge::Proxy proxy;
uint8_t rx[4],tx[36],reg=0xff;
unsigned used,pos;
bool sending;
volatile uint32_t busTime;
void finishWrite() {
    if(!used) return;
    proxy.select(rx,used);
    reg=used==1?rx[0]:0xff;
    used=0;
}
void slaveInit() {
    GPIOB_ModeCfg(GPIO_Pin_12|GPIO_Pin_13,GPIO_ModeIN_Floating);
    I2C_Init(I2C_Mode_I2C,100000,I2C_DutyCycle_2,I2C_Ack_Disable,I2C_AckAddr_7bit,0x16);
    R16_I2C_CTRL2|=RB_I2C_ITERREN|RB_I2C_ITEVTEN|RB_I2C_ITBUFEN;
    PFIC_EnableIRQ(I2C_IRQn);
}
// Swap a whole validated sample between interrupts. An active read owns its tx copy.
void publish(uint32_t now,const uint8_t *p=nullptr,unsigned n=0,bool reset=false) {
    bridge::Proxy update;
    if(p) {
        // The I2C interrupt owns the MAC selector. Copy just the telemetry state.
        update.data=proxy.data;
        update.seen=proxy.seen;
        update.valid=proxy.valid;
        update.last=proxy.last;
        update.session=proxy.session;
        update.accept(p,n,now);
    }
    PFIC_DisableIRQ(I2C_IRQn);
    asm volatile("" ::: "memory");
    busTime=now;
    if(reset) proxy.clear();
    else if(p) {
        if(update.session==proxy.session) update.mac=proxy.mac;
        else reg=0xff;
        proxy=update;
    }
    if(proxy.fresh(now)) R16_I2C_CTRL1|=RB_I2C_ACK;
    else {
        proxy.valid=false;
        R16_I2C_CTRL1&=~RB_I2C_ACK;
        reg=0xff; proxy.mac=0xffff;
    }
    asm volatile("" ::: "memory");
    PFIC_EnableIRQ(I2C_IRQn);
}
}
extern "C" __INTERRUPT __HIGH_CODE void I2C_IRQHandler() {
    uint16_t f=R16_I2C_STAR1;
    if(f&(RB_I2C_AF|RB_I2C_BERR|RB_I2C_ARLO|RB_I2C_OVR|RB_I2C_TIMEOUT)) {
        R16_I2C_STAR1=uint16_t(~(f&0xff00));
        sending=false; used=0; reg=0xff;
        if(f&~RB_I2C_AF&0xff00) proxy.mac=0xffff;
        return;
    }
    if(f&RB_I2C_RxNE) {
        uint8_t v=R16_I2C_DATAR;
        if(used<sizeof rx) rx[used++]=v;
    }
    if(f&RB_I2C_STOPF) {
        R16_I2C_CTRL1|=RB_I2C_PE;
        finishWrite(); sending=false;
    }
    if(f&RB_I2C_ADDR) {
        sending=R16_I2C_STAR2&RB_I2C_TRA;
        finishWrite();
        if(sending) {
            memset(tx,0xff,sizeof tx);
            if(!proxy.reply(reg,tx,busTime)) {
                // Never return a valid PEC or MAC header for a missing value.
                tx[0]=tx[1]=0; tx[2]=bridge::readPec(reg,tx,2)^0xff;
            }
            pos=0;
        }
    }
    if(sending && (R16_I2C_STAR1&RB_I2C_TxE))
        R16_I2C_DATAR=pos<sizeof tx?tx[pos++]:0xff;
}

namespace {
enum State { Booting,Idle,Scanning,Connecting,Exchange,Reading,Closing };
State state=Idle;
uint16_t handle=INVALID_CONNHANDLE;
uint32_t due,deadline;
uint8_t addr[6],type;
bool found,ambiguous;

void restart() {
    handle=INVALID_CONNHANDLE;
    publish(millisNow(),nullptr,0,true);
    state=Idle; due=millisNow()+350;
}
void gap(gapRoleEvent_t *ev) {
    switch(ev->gap.opcode) {
    case GAP_DEVICE_INIT_DONE_EVENT:restart();break;
    case GAP_DEVICE_INFO_EVENT: {
        auto &dev=ev->deviceInfo;
        if(state!=Scanning || !bridge::matches(dev.pEvtData,dev.dataLen)) break;
        if(found && (type!=dev.addrType || memcmp(addr,dev.addr,6))) ambiguous=true;
        memcpy(addr,dev.addr,6); type=dev.addrType; found=true;
        break;
    }
    case GAP_DEVICE_DISCOVERY_EVENT:
        if(state!=Scanning) break;
        if(!found || ambiguous || GAPRole_CentralEstablishLink(TRUE,FALSE,type,addr)!=SUCCESS) restart();
        else { state=Connecting; deadline=millisNow()+5000; }
        break;
    case GAP_LINK_ESTABLISHED_EVENT:
        if(ev->gap.hdr.status!=SUCCESS) { restart();break; }
        handle=ev->linkCmpl.connectionHandle;
        state=Exchange; due=millisNow()+150; deadline=due+4000;
        break;
    case GAP_LINK_TERMINATED_EVENT:restart();break;
    }
}
gapCentralRoleCB_t role={nullptr,gap,nullptr};
void message(gattMsgEvent_t *m) {
    if(m->connHandle==handle && state==Reading && m->method==ATT_READ_BY_TYPE_RSP &&
       m->hdr.status==SUCCESS) {
        auto &r=m->msg.readByTypeRsp;
        if(r.numPairs==1 && r.len==bridge::size+2 && r.pDataList) {
            publish(millisNow(),r.pDataList+2,r.len-2);
            if(proxy.fresh(millisNow())) deadline=millisNow()+5000;
        }
    }
    GATT_bm_free(&m->msg,m->method);
}
void tick() {
    uint32_t now=millisNow();
    publish(now);
    if(state==Closing && int32_t(now-deadline)>=0) restart();
    if(state==Idle && int32_t(now-due)>=0) {
        found=ambiguous=false;
        if(GAPRole_CentralStartDiscovery(DEVDISC_MODE_ALL,TRUE,FALSE)==SUCCESS) state=Scanning;
        else due=now+500;
    } else if(state==Connecting || state==Exchange || state==Reading) {
        if(int32_t(now-deadline)>=0) {
            if(GAPRole_TerminateLink(handle)==SUCCESS) {
                state=Closing; deadline=now+2000;
            } else restart();
        } else if(state==Exchange && int32_t(now-due)>=0) {
            if(ATT_GetMTU(handle)>=bridge::size+4) {
                state=Reading; due=now;
            } else {
                attExchangeMTUReq_t req={BLE_BUFF_MAX_LEN-4};
                GATT_ExchangeMTU(handle,&req,taskId); due=now+1000;
            }
        } else if(state==Reading && int32_t(now-due)>=0) {
            attReadByTypeReq_t req{};
            req.startHandle=1; req.endHandle=0xffff;
            req.type.len=sizeof bridge::uuid;
            memcpy(req.type.uuid,bridge::uuid,sizeof bridge::uuid);
            GATT_ReadUsingCharUUID(handle,&req,taskId);
            due=now+300;
        }
    }
}
uint16_t events(uint8_t id,uint16_t ev) {
    if(ev&SYS_EVENT_MSG) {
        auto p=tmos_msg_receive(id);
        if(p) {
            if(*p==GATT_MSG_EVENT) message((gattMsgEvent_t*)p);
            tmos_msg_deallocate(p);
        }
        return ev^SYS_EVENT_MSG;
    }
    if(ev&START) {
        state=Booting;
        GAPRole_CentralStartDevice(id,&bond,&role);
        tmos_set_event(id,TICK);
    }
    if(ev&TICK) {
        tick(); tmos_start_task(id,TICK,MS1_TO_SYSTEM_TIME(30));
    }
    return 0;
}
}
int main() {
    constructors();
    SetSysClock(CLK_SOURCE_PLL_60MHz);
    CH58X_BLEInit(); HAL_Init(); GAPRole_CentralInit(); GATT_InitClient();
    GAP_SetParamValue(TGAP_DISC_SCAN,MS1_TO_SYSTEM_TIME(1800));
    GAP_SetParamValue(TGAP_CONN_EST_INT_MIN,24);
    GAP_SetParamValue(TGAP_CONN_EST_INT_MAX,40);
    slaveInit();
    run(events);
}
