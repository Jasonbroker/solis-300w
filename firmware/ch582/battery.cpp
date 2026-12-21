#include "platform.h"
#include "master.h"

namespace {
uint8_t ad[]={2,1,6,3,3,0xe0,0xff,13,9,'L','B','D','Z','-','B','Q','4','0','Z','8','0'};
uint8_t scan[sizeof(bridge::tag)+2]={sizeof(bridge::tag)+1,0x16};
const uint8_t serviceID[]={0xe0,0xff},ioID[]={0xe1,0xff},inID[]={0xe2,0xff};
gattAttrType_t service={2,serviceID};
uint8_t inProps=GATT_PROP_WRITE|GATT_PROP_WRITE_NO_RSP,ioProps=GATT_PROP_WRITE|GATT_PROP_WRITE_NO_RSP|GATT_PROP_NOTIFY;
uint8_t readProps=GATT_PROP_READ,dummy;
gattCharCfg_t cccd[GATT_MAX_NUM_CONN];
gattAttribute_t attrs[]={
    {{2,primaryServiceUUID},GATT_PERMIT_READ,0,(uint8_t*)&service},
    {{2,characterUUID},GATT_PERMIT_READ,0,&ioProps},
    {{2,ioID},GATT_PERMIT_WRITE,0,&dummy},
    {{2,clientCharCfgUUID},GATT_PERMIT_READ|GATT_PERMIT_WRITE,0,(uint8_t*)cccd},
    {{2,characterUUID},GATT_PERMIT_READ,0,&inProps},
    {{2,inID},GATT_PERMIT_WRITE,0,&dummy},
    {{2,characterUUID},GATT_PERMIT_READ,0,&readProps},
    {{16,bridge::uuid},GATT_PERMIT_READ,0,&dummy}
};
gauge::Reader reader;
uint8_t frame[bridge::size];
uint16_t sequence;
uint32_t nextRead;
struct Link {
    uint16_t id=INVALID_CONNHANDLE;
    sim::Protocol ant;
    uint8_t fifo[512];
    unsigned start=0,used=0,sent=0;
    sim::Reply reply;
    void pump(uint32_t now) {
        if(id==INVALID_CONNHANDLE) return;
        if(ant.pack.valid && !ant.pack.fresh(now)) {
            ant.pack.valid=false;
            start=used=sent=reply.size=0;
            ant.resetLink();
        }
        if(!ant.pack.valid || !(GATTServApp_ReadCharCfg(id,cccd)&GATT_CLIENT_CFG_NOTIFY)) return;
        while(used && !reply.size) {
            ant.push(fifo[start++%sizeof fifo],now,reply);
            --used;
        }
        if(!reply.size) return;
        unsigned n=ATT_GetMTU(id)-3;
        if(n>reply.size-sent) n=reply.size-sent;
        attHandleValueNoti_t msg{};
        msg.handle=attrs[2].handle; msg.len=n;
        msg.pValue=(uint8_t*)GATT_bm_alloc(id,ATT_HANDLE_VALUE_NOTI,n,nullptr,0);
        if(!msg.pValue) return;
        memcpy(msg.pValue,reply.data+sent,n);
        if(GATT_Notification(id,&msg,FALSE)!=SUCCESS) {
            GATT_bm_free((gattMsg_t*)&msg,ATT_HANDLE_VALUE_NOTI);
            return;
        }
        sent+=n;
        if(sent==reply.size) sent=reply.size=0;
    }
} links[2]{};

uint8_t readAttr(uint16_t,gattAttribute_t *attr,uint8_t *out,uint16_t *n,
                 uint16_t offset,uint16_t maxLen,uint8_t) {
    *n=0;
    if(attr!=&attrs[7]) return ATT_ERR_ATTR_NOT_FOUND;
    if(offset || maxLen<sizeof frame) return ATT_ERR_INVALID_OFFSET;
    if(!links[0].ant.pack.fresh(millisNow())) return ATT_ERR_UNLIKELY;
    memcpy(out,frame,sizeof frame); *n=sizeof frame;
    return SUCCESS;
}
uint8_t writeAttr(uint16_t id,gattAttribute_t *attr,uint8_t *v,uint16_t n,
                  uint16_t offset,uint8_t) {
    if(attr==&attrs[3])
        return GATTServApp_ProcessCCCWriteReq(id,attr,v,n,offset,GATT_CLIENT_CFG_NOTIFY);
    if(offset || (attr!=&attrs[2] && attr!=&attrs[5])) return ATT_ERR_INVALID_OFFSET;
    for(auto &l:links) if(l.id==id && n<=sizeof l.fifo-l.used) {
        for(unsigned i=0;i<n;i++) l.fifo[(l.start+l.used++)%sizeof l.fifo]=v[i];
        return SUCCESS;
    }
    return ATT_ERR_INSUFFICIENT_RESOURCES;
}
gattServiceCBs_t callbacks={readAttr,writeAttr,nullptr};
void state(gapRole_States_t,gapRoleEvent_t *e) {
    if(!e) return;
    if(e->gap.opcode==GAP_LINK_ESTABLISHED_EVENT && e->gap.hdr.status==SUCCESS) {
        for(auto &l:links) if(l.id==INVALID_CONNHANDLE) {
            l.id=e->linkCmpl.connectionHandle;
            break;
        }
    } else if(e->gap.opcode==GAP_LINK_TERMINATED_EVENT) {
        for(auto &l:links) if(l.id==e->linkTerminate.connectionHandle) {
            GATTServApp_InitCharCfg(l.id,cccd);
            l.id=INVALID_CONNHANDLE;
            l.ant.resetLink(); l.start=l.used=l.sent=l.reply.size=0;
        }
    } else return;
    unsigned active=0;
    for(auto &l:links) active+=l.id!=INVALID_CONNHANDLE;
    if(!active) {
        reader.reset();
        for(auto &l:links) l.ant.pack.valid=false;
    }
    if(active<2) {
        uint8_t on=TRUE;
        GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED,1,&on);
    }
}
gapRolesCBs_t role={state,nullptr,nullptr};
void tick() {
    uint32_t now=millisNow();
    if(links[0].id==INVALID_CONNHANDLE && links[1].id==INVALID_CONNHANDLE) {
        nextRead=now;return;
    }
    if(int32_t(now-nextRead)>=0) {
        if(!master::step(reader)) {
            reader.reset(); nextRead=millisNow()+160;
        } else if(reader.done()) {
            reader.next.seq=++sequence;
            bridge::encode(reader.next,frame);
            for(auto &l:links) {
                l.ant.pack.sample=reader.next.s;
                l.ant.pack.captured=millisNow(); l.ant.pack.valid=true;
            }
            reader.reset(); nextRead=millisNow()+240;
        } else nextRead=millisNow()+(reader.selected?24:3);
    }
    for(auto &l:links) l.pump(millisNow());
}
uint16_t events(uint8_t id,uint16_t ev) {
    if(ev&SYS_EVENT_MSG) {
        auto p=tmos_msg_receive(id);
        if(p) tmos_msg_deallocate(p);
        return ev^SYS_EVENT_MSG;
    }
    if(ev&START) {
        GAPRole_PeripheralStartDevice(id,&bond,&role);
        tmos_set_event(id,TICK);
    }
    if(ev&TICK) {
        tick(); tmos_start_task(id,TICK,MS1_TO_SYSTEM_TIME(5));
    }
    return 0;
}
}
int main() {
    constructors();
    SetSysClock(CLK_SOURCE_PLL_60MHz);
    master::init();
    CH58X_BLEInit(); HAL_Init(); GAPRole_PeripheralInit();
    memcpy(scan+2,bridge::tag,sizeof bridge::tag);
    uint8_t on=TRUE;
    GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED,1,&on);
    GAPRole_SetParameter(GAPROLE_ADVERT_DATA,sizeof ad,ad);
    GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA,sizeof scan,scan);
    GGS_AddService(GATT_ALL_SERVICES); GATTServApp_AddService(GATT_ALL_SERVICES);
    GGS_SetParameter(GGS_DEVICE_NAME_ATT,12,ad+9);
    GATTServApp_InitCharCfg(INVALID_CONNHANDLE,cccd);
    if(GATTServApp_RegisterService(attrs,GATT_NUM_ATTRS(attrs),GATT_MAX_ENCRYPT_KEY_SIZE,&callbacks)!=SUCCESS)
        while(true) {}
    run(events);
}
