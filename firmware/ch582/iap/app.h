#pragma once
#include "wire.h"
namespace update {
static Status app;
static uint32_t started;
static bool initDone;
inline void init(){
    app=*handoff();
    if(app.crc!=crc(&app,44) || app.mode>Trial || (app.mode!=App && app.mode!=Trial))
        reset(0);
    output=app;
}
inline void service(bool bleReady,uint32_t now,bool relay=true){
    if(!initDone){started=now;initDone=true;}
    if(app.mode==Trial){
        WWDG_SetCounter(0);
        if(now-started>20000)reset(0);
    }
    if(!app.flags && bleReady && now-started>=1200){
        app.flags=1;
        publishStatus(app);
    }
    Packet p;
    if(!take(p) || !relay || !valid(p) || p.index)return;
    if(app.mode==App){
        if(p.op==Enter && addressed(p,app))reset(enterFlag);
    }else if(p.session==app.session && zero(p.data,32)){
        if(p.op==Cancel)reset(0);
        if(p.op==Confirm && app.flags==1 && app.target<2)reset(confirmFlag+app.target);
    }
}
}
