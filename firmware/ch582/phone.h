#pragma once
#include "phone_packet.h"
#include "phone_time.h"
#include "phone_control.h"
#ifdef SOLIS_BLE_OTA
#include "iap/ble_ota.h"
#endif

// The calendar mailbox is independent of telemetry and BMS commands.
namespace phone {
static uint8_t calendar[PHONE_TIME_SIZE];
static bool timeSent;
static Control commands;
static uint8_t incoming[CONTROL_REPLY];
static volatile bool answered;
inline void answer(const uint8_t *p){
    memcpy(incoming,p,sizeof incoming);
    asm volatile("" ::: "memory");
    answered=true;
}
static void clearCommands(){
    PFIC_DisableIRQ(I2C_IRQn);
    asm volatile("" ::: "memory");
    commands={};answered=false;
    asm volatile("" ::: "memory");
    PFIC_EnableIRQ(I2C_IRQn);
}
static void setCalendar(const uint8_t *p){
    PFIC_DisableIRQ(I2C_IRQn);
    asm volatile("" ::: "memory");
    if(p)memcpy(calendar,p,sizeof calendar);
    else memset(calendar,0,sizeof calendar);
    asm volatile("" ::: "memory");
    PFIC_EnableIRQ(I2C_IRQn);
}
static uint8_t inbox[76],pd[76],body[80];
static volatile uint8_t pending;
static uint32_t received;
static bool sharing,advertising,dirty,started;
static unsigned part=5;
static uint16_t link=INVALID_CONNHANDLE;
static gattCharCfg_t ccc[GATT_MAX_NUM_CONN];
#ifdef SOLIS_RX_APP
static volatile uint8_t advEvents;
static uint8_t lastDisconnect;
static void __HIGH_CODE onAdvertised(uint32_t){++advEvents;}
#endif
static const uint8_t svc[]={0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,0x91,0x45,0xf7,0xcd,0x41,0x30,0x15,0x50};
static const uint8_t stream[]={0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,0x91,0x45,0xf7,0xcd,0x42,0x30,0x15,0x50};
static gattAttrType_t type={16,svc};
static const uint8_t clockUUID[]={0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,0x91,0x45,0xf7,0xcd,0x44,0x30,0x15,0x50};
static const uint8_t controlUUID[]={0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,0x91,0x45,0xf7,0xcd,0x45,0x30,0x15,0x50};
static uint8_t timeProps=GATT_PROP_WRITE;
static uint8_t props=GATT_PROP_NOTIFY,dummy;
#ifdef SOLIS_BLE_OTA
static const uint8_t rxUUID[]={0x12,0x92,0xf8,0x32,0x3a,0xf8,0x45,0xa2,0x91,0x45,0xf7,0xcd,0x46,0x30,0x15,0x50};
static uint8_t rxProps=GATT_PROP_READ|GATT_PROP_WRITE|GATT_PROP_WRITE_NO_RSP;
#endif
static gattAttribute_t attrs[]={
    {{2,primaryServiceUUID},GATT_PERMIT_READ,0,(uint8_t*)&type},
    {{2,characterUUID},GATT_PERMIT_READ,0,&props},
    {{16,stream},0,0,&dummy},
    {{2,clientCharCfgUUID},GATT_PERMIT_READ|GATT_PERMIT_WRITE,0,(uint8_t*)ccc},
    {{2,characterUUID},GATT_PERMIT_READ,0,&timeProps},
    {{16,clockUUID},GATT_PERMIT_WRITE,0,&dummy},
    {{2,characterUUID},GATT_PERMIT_READ,0,&timeProps},
    {{16,controlUUID},GATT_PERMIT_WRITE,0,&dummy},
#ifdef SOLIS_BLE_OTA
    {{2,characterUUID},GATT_PERMIT_READ,0,&rxProps},
    {{16,rxUUID},GATT_PERMIT_READ|GATT_PERMIT_WRITE,0,&dummy},
#endif
};
inline void receive(const uint8_t *p,unsigned len){
    memcpy(inbox,p,len);
    asm volatile("" ::: "memory");
    pending=len;
}
static uint8_t write(uint16_t id,gattAttribute_t *a,uint8_t *v,uint16_t n,uint16_t offset,uint8_t){
    if(id!=link || !sharing)return ATT_ERR_WRITE_NOT_PERMITTED;
#ifdef SOLIS_BLE_OTA
    if(a==attrs+9){
        if(offset || commands.ready || commands.next || !(GATTServApp_ReadCharCfg(id,ccc)&GATT_CLIENT_CFG_NOTIFY))
            return ATT_ERR_WRITE_NOT_PERMITTED;
        update::air::packet(v,n,millisNow());
        return SUCCESS;
    }
    if(update::air::busy() && a!=attrs+3)return ATT_ERR_WRITE_NOT_PERMITTED;
#endif
    if(a==attrs+7){
        if(offset || !(pd[4]&CONTROL_CAP) || !(GATTServApp_ReadCharCfg(id,ccc)&GATT_CLIENT_CFG_NOTIFY))
            return ATT_ERR_WRITE_NOT_PERMITTED;
        PFIC_DisableIRQ(I2C_IRQn);
        asm volatile("" ::: "memory");
        bool ok=commands.input(v,n,millisNow());
        asm volatile("" ::: "memory");
        PFIC_EnableIRQ(I2C_IRQn);
        return ok?SUCCESS:ATT_ERR_WRITE_NOT_PERMITTED;
    }
    if(a==attrs+5){
        if(offset || timeSent || !(pd[4]&PHONE_TIME_CAP) ||
           !(GATTServApp_ReadCharCfg(id,ccc)&GATT_CLIENT_CFG_NOTIFY) ||
           !phone_time_valid(v,n,pd[3]))return ATT_ERR_WRITE_NOT_PERMITTED;
        setCalendar(v);timeSent=true;return SUCCESS;
    }
    if(a!=attrs+3)return ATT_ERR_WRITE_NOT_PERMITTED;
    uint8_t r=GATTServApp_ProcessCCCWriteReq(id,a,v,n,offset,GATT_CLIENT_CFG_NOTIFY);
    if(!r){clearCommands();part=5;dirty=true;}
    return r;
}
#ifdef SOLIS_BLE_OTA
static uint8_t readOta(uint16_t id,gattAttribute_t *a,uint8_t *v,uint16_t *len,uint16_t off,uint16_t max,uint8_t){
    if(id!=link || !sharing || a!=attrs+9 || !(GATTServApp_ReadCharCfg(id,ccc)&GATT_CLIENT_CFG_NOTIFY))
        return ATT_ERR_READ_NOT_PERMITTED;
    auto r=update::air::status(millisNow());
    if(off>sizeof r)return ATT_ERR_INVALID_OFFSET;
    *len=sizeof r-off;
    if(*len>max)*len=max;
    memcpy(v,reinterpret_cast<const uint8_t*>(&r)+off,*len);
    return SUCCESS;
}
static gattServiceCBs_t callbacks={readOta,write,nullptr};
#else
static gattServiceCBs_t callbacks={nullptr,write,nullptr};
#endif
static void state(gapRole_States_t s,gapRoleEvent_t *e){
    advertising=(s&GAPROLE_STATE_ADV_MASK)==GAPROLE_ADVERTISING;
    if(!e)return;
    if(e->gap.opcode==GAP_LINK_ESTABLISHED_EVENT && e->gap.hdr.status==SUCCESS){
        uint16_t h=e->linkCmpl.connectionHandle;
        if(!sharing || link!=INVALID_CONNHANDLE){GAPRole_TerminateLink(h);return;}
        clearCommands();link=h;part=5;dirty=true;timeSent=false;setCalendar(nullptr);
    }else if(e->gap.opcode==GAP_LINK_TERMINATED_EVENT && e->linkTerminate.connectionHandle==link){
#ifdef SOLIS_RX_APP
        lastDisconnect=e->linkTerminate.reason;
#ifdef SOLIS_BLE_OTA
        update::air::stop();
#endif
#endif
        GATTServApp_InitCharCfg(link,ccc);
        link=INVALID_CONNHANDLE;part=5;
    }
}
static gapRolesCBs_t cb={state,nullptr,nullptr};
static gapBondCBs_t bonds{};
static uint16_t events(uint8_t id,uint16_t ev){
    if(ev&SYS_EVENT_MSG){
        auto msg=tmos_msg_receive(id);
        if(msg)tmos_msg_deallocate(msg);
        return ev^SYS_EVENT_MSG;
    }
    if(ev&START)started=GAPRole_PeripheralStartDevice(id,&bonds,&cb)==SUCCESS;
    return 0;
}
static bool init(){
    uint8_t off=FALSE,ad[21]={2,1,6,17,7};
    memcpy(ad+5,svc,16);
    uint8_t name[]={11,9,'S','o','l','i','s','-','0','0','0','0'};
#ifdef SOLIS_RX_APP
    const uint8_t *uid=update::app.uid;
    LL_AdvertiseEventRegister(onAdvertised);
    GAP_SetParamValue(TGAP_DISC_ADV_INT_MIN,80);
    GAP_SetParamValue(TGAP_DISC_ADV_INT_MAX,112);
#else
    alignas(4) uint8_t uid[8]={};
    if(GET_UNIQUE_ID(uid)!=0)return false;
#endif
    for(int i=0;i<4;i++)name[8+i]="0123456789ABCDEF"[(uid[6+i/2]>>(i%2?0:4))&15];
    if(GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED,1,&off)!=SUCCESS ||
       GAPRole_SetParameter(GAPROLE_ADVERT_DATA,sizeof ad,ad)!=SUCCESS ||
       GAPRole_SetParameter(GAPROLE_SCAN_RSP_DATA,sizeof name,name)!=SUCCESS)return false;
    GGS_AddService(GATT_ALL_SERVICES);
    GATTServApp_AddService(GATT_ALL_SERVICES);
    GGS_SetParameter(GGS_DEVICE_NAME_ATT,10,name+2);
    GATTServApp_InitCharCfg(INVALID_CONNHANDLE,ccc);
    if(GATTServApp_RegisterService(attrs,GATT_NUM_ATTRS(attrs),GATT_MAX_ENCRYPT_KEY_SIZE,&callbacks)!=SUCCESS)
        return false;
    tmos_set_event(TMOS_ProcessEventRegister(events),START);
    return true;
}
static __attribute__((noinline)) void tick(uint32_t now,const uint8_t *frame,uint8_t status=0){
    if(!started)return;
    if(pending){
        uint8_t copy[76];
        PFIC_DisableIRQ(I2C_IRQn);
        asm volatile("" ::: "memory");
        unsigned len=pending;memcpy(copy,inbox,len);pending=0;
        asm volatile("" ::: "memory");
        PFIC_EnableIRQ(I2C_IRQn);
        if(valid(copy,len) && (!sharing || !(copy[4]&1) || copy[3]!=pd[3])){
            sharing=copy[4]&1;received=now;dirty=true;part=5;
            memcpy(pd,copy,len);
        }
    }
    if(now-received>2600)sharing=false;
#ifdef SOLIS_BLE_OTA
    update::air::tick(now,sharing,link!=INVALID_CONNHANDLE &&
        (GATTServApp_ReadCharCfg(link,ccc)&GATT_CLIENT_CFG_NOTIFY));
#endif
    if(calendar[0] && (!sharing || link==INVALID_CONNHANDLE ||
       uint8_t(pd[3]-calendar[3])>1))setCalendar(nullptr);
    if(commands.next || commands.ready){
        if(!sharing || link==INVALID_CONNHANDLE || commands.expired(now))clearCommands();
        else if(answered){
            PFIC_DisableIRQ(I2C_IRQn);
            asm volatile("" ::: "memory");
            uint8_t reply[CONTROL_REPLY];memcpy(reply,incoming,sizeof reply);
            answered=false;
            asm volatile("" ::: "memory");
            PFIC_EnableIRQ(I2C_IRQn);
            commands.response(reply);
        }
    }
    bool want=sharing && link==INVALID_CONNHANDLE;
    if(want!=advertising){
        uint8_t on=want;
        if(GAPRole_SetParameter(GAPROLE_ADVERT_ENABLED,1,&on)==SUCCESS)advertising=want;
    }
    if(link==INVALID_CONNHANDLE)return;
    if(!sharing){GAPRole_TerminateLink(link);return;}
    if(!(GATTServApp_ReadCharCfg(link,ccc)&GATT_CLIENT_CFG_NOTIFY))return;
    if(part==5 && dirty){
#ifdef SOLIS_RX_APP
        compose(body,pd,frame,update::app.running,status);
#else
        compose(body,pd,frame,14,status); // Standalone USB receiver v14, no IAP handoff.
#endif
        part=0;dirty=false;
    }
    if(part==5 && !commands.notify)return;
    attHandleValueNoti_t n{};
    n.handle=attrs[2].handle;n.len=20;
    n.pValue=(uint8_t*)GATT_bm_alloc(link,ATT_HANDLE_VALUE_NOTI,n.len,nullptr,0);
    if(!n.pValue)return;
    if(commands.notify)memcpy(n.pValue,commands.reply,CONTROL_REPLY);
    else fragment(n.pValue,body,part);
    if(GATT_Notification(link,&n,FALSE)==SUCCESS){
        if(commands.notify)clearCommands();
        else ++part;
    }
    else GATT_bm_free((gattMsg_t*)&n,ATT_HANDLE_VALUE_NOTI);
}
#ifdef SOLIS_RX_APP
// Only a confirmed, idle APP has an unused transfer index. Preserve the
// actual handoff, all protocol fields used by the relay and trial status.
static __attribute__((noinline)) void diagnose(uint32_t now,const uint8_t *frame){
    static uint32_t checked;
    static bool raised;
    static uint8_t missed;
    if(!started || update::app.mode!=update::App || update::app.flags!=1 ||
       update::app.session || now-checked<300)return;
    checked=now;
    uint32_t raw=0;
    if(GAPRole_GetParameter(GAPROLE_STATE,&raw)!=SUCCESS)return;
    unsigned role=raw&GAPROLE_STATE_ADV_MASK;
    if(raised!=sharing && LL_SetTxPowerLevel(sharing?LL_TX_POWEER_4_DBM:BLE_TX_POWER)==SUCCESS)
        raised=sharing;
    // A successful command is not confirmation that advertising restarted.
    // Reconcile a missed disconnect only after the controller and link DB agree.
    bool idle=role==GAPROLE_WAITING || role==GAPROLE_STARTED;
    if(idle && (link==INVALID_CONNHANDLE || !linkDB_Up(link))){
        if(++missed>=3){
            missed=0;
            if(link!=INVALID_CONNHANDLE){
                GATTServApp_InitCharCfg(link,ccc);
                link=INVALID_CONNHANDLE;part=5;lastDisconnect=0xfe;
            }
            advertising=false;
        }
    }else missed=0;
    if(role==GAPROLE_ADVERTISING || role==GAPROLE_CONNECTED_ADV)advertising=true;
    bool subscribed=link!=INVALID_CONNHANDLE &&
        (GATTServApp_ReadCharCfg(link,ccc)&GATT_CLIENT_CFG_NOTIFY);
    update::Status s=update::app;
    s.flags|=0x8000 | (raised<<14) | ((role&7)<<11) | ((frame[3]==3)<<10) |
             (subscribed<<9) | (sharing<<8);
    s.next=pd[3] | (uint32_t(frame[14])<<8) | (uint32_t(advEvents)<<16) |
           (uint32_t(lastDisconnect)<<24);
    update::publishStatus(s);
}
#endif
}
