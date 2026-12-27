// Only subscribe to non-resident groups while the corresponding tab is open.
#ifndef SOLIS_SIM
#include "FreeRTOS.h"
#include "task.h"
static acq_handle inspect_handle;
#else
static uint32_t sim_drop;
#endif
static unsigned replay,confirmed_replay;
static lv_obj_t *diag_value[6],*fault_box,*status_tag;
static uint32_t drawn_faults;
static void inspect_stop(void){
#ifndef SOLIS_SIM
    if(inspect_handle)request_close(current,inspect_handle);
    inspect_handle=0;
#endif
    replay=confirmed_replay=0;
}
#include "../fault_labels.h"
static void events_update(const port_value *p,unsigned good){
    bool known=good&PORT_DIRECTION;
    unsigned trip=p->system>>6;
    const char *flags[]={LT("未见关断","未見關斷","No trip"),LT("输出关断","輸出關斷","OUT trip"),
        LT("输入关断","輸入關斷","IN trip"),LT("双向关断","雙向關斷","IN + OUT trip")};
    home_text(status_tag,known?flags[trip]:"--");
    lv_color_t ink=sol(known?(trip?DANGER:GREEN):SUB);
    if(lv_obj_get_style_text_color(status_tag,0).full!=ink.full)
        lv_obj_set_style_text_color(status_tag,ink,0);
    uint32_t mask=0;
    if(!(good&PORT_FAULTS))mask=1u<<31;
    else for(unsigned i=0;i<20;i++)if(i!=12 && p->exceptions[i])mask|=1u<<i;
    if(drawn_faults==mask)return;
    drawn_faults=mask;
    lv_obj_clean(fault_box);
    unsigned n=0;
    for(unsigned i=0;i<20;i++){
        if(!(mask&(1u<<i)))continue;
        lv_obj_t *tile=panel(fault_box,(n%2)*221,4+44*(n/2),215,39);
        lv_obj_set_style_bg_color(tile,sol(INSET),0);
        lv_obj_align(limit_label(tile,event_label(i),0,0,AMBER),LV_ALIGN_LEFT_MID,10,0);
        n++;
    }
    if(!n)lv_obj_align(limit_label(fault_box,mask?LT("暂未读到记录","暫未讀到記錄","Record unavailable"):
        LT("无保护记录","無保護記錄","No recorded faults"),0,0,SUB),LV_ALIGN_CENTER,0,0);
    lv_obj_scroll_to_y(fault_box,0,LV_ANIM_OFF);
}
static void diag_number(int i,bool valid,float a,const char *suffix){
    char s[36];
    int x=(int)(a*100+(a>=0?.5f:-.5f));
    unsigned magnitude=x>=0?x:-x;
    snprintf(s,sizeof s,"%s%u.%02u%s",x<0?"-":"",magnitude/100,magnitude%100,suffix);
    home_text(diag_value[i],valid?s:"--");
}
static void diag_code(int i,bool valid,unsigned value,const char *suffix){
    char s[36];
    snprintf(s,sizeof s,"%u%s",value,suffix);
    home_text(diag_value[i],valid?s:"--");
}
static void inspect_update(void){
    unsigned good=PORT_FIELDS;
#ifdef SOLIS_SIM
    port_value v={.link=0x82,.typec=0x88,.system=0x18,.fast=3,.protocol=7,.revision=3,
        .in_w=100,.out_w=100,.inputs=0x17,.request_mv=20000,.input_ma=3000,.battery_limit_ma=5000,
        .soc=78,.usable=76,.learning=1,.max_wh=266.3f,.remaining_wh=207.68f,.battery_volts=23.64f,
        .battery_amps=2.84f,.exceptions={[3]=1,[5]=1,[12]=1,[20]=2}};
    if(current==1){
        v.link=0x42;v.system=0x28;v.typec=0x44;v.protocol=6;
    }else if(current==2)v.protocol=3;
    good&=~sim_drop;
    port_value *p=&v;
#else
    acq_snapshot snap;
    acquisition_copy(current,&snap);
    port_value *p=&snap.value.port;
    uint32_t now=xTaskGetTickCount();
    good=snap.valid&~snap.failed&PORT_FIELDS;
    const uint32_t *period=power_strategy(current);
    for(unsigned m=good;m;m&=m-1){
        unsigned b=__builtin_ctz(m);
        if(now-snap.last_ms[b]>period[b]*2+250)good&=~(1u<<b);
    }
#endif
    bool live=(good&(PORT_DIRECTION|PORT_LINK))==(PORT_DIRECTION|PORT_LINK);
    bool online=live && (p->link&2);
    bool sink=online && (p->typec>>6)==1 && (p->system&32) && (p->link&64);
    bool src=online && (p->typec>>6)==2 && (p->system&0xf8)==0x18 && p->link==0x82;
    bool protocol=online && (good&PORT_PROTOCOL);
    if(port_tab==0){
        const char *cc[]={"--","CC2","CC1","CC1 + CC2"};
        const char *role[]={"--","IN","OUT","--"};
        const char *fc[]={"--","QC2","QC3","QC3+","FCP","SCP","PD FIX","PD PPS",
            "PE 1.1","PE 2.0","--","--","--","SFCP","AFC","UFCS"};
        home_text(diag_value[0],!live?"--":online?role[p->typec>>6]:"IDLE");
        home_text(diag_value[1],protocol?fc[p->protocol&15]:"--");
        home_text(diag_value[2],online?cc[p->typec>>2&3]:"--");
        home_text(diag_value[3],(good&PORT_DIRECTION)?(p->system&8?"ON":"OFF"):"--");
        diag_code(4,good&PORT_RATING,p->in_w," W");
        diag_code(5,good&PORT_RATING,p->out_w," W");
        unsigned cmd=0;
        if(src && protocol && (p->fast&1)){
            if(p->protocol==6 || p->protocol==7)cmd=POLICY_PD_REPLAY;
            else if(p->protocol==15)cmd=POLICY_UFCS_REPLAY;
        }
        if(cmd!=replay){
            replay=cmd;
            port_primary_text(!cmd?LT("不可重发","不可重發","Unavailable"):
                cmd==POLICY_PD_REPLAY?LT("重发 PD 能力","重發 PD 能力","Resend PD"):
                LT("重发 UFCS 能力","重發 UFCS 能力","Resend UFCS"),cmd!=0);
        }
    }else if(port_tab==1){
        bool input=protocol && sink;
        diag_code(0,input && p->request_mv,p->request_mv/1000," V");
        char s[28]={0};
        static const char *volts[]={"20","15","12","10","9"};
        if(sink)for(int i=4;i>=0;i--)if(p->inputs&(1u<<i)){
            if(*s)strcat(s,"/");
            strcat(s,volts[i]);
        }
        home_text(diag_value[1],s[0]?s:"--");
        diag_number(2,input && p->input_ma,p->input_ma/1000.f," A");
        diag_number(3,input && p->battery_limit_ma,p->battery_limit_ma/1000.f," A");
        diag_number(4,(good&PORT_VI) && p->battery_volts>0,p->battery_volts," V");
        diag_number(5,(good&PORT_VI) && online,p->battery_amps," A");
    }else if(port_tab==2)events_update(p,good);
    else{
        diag_code(0,good&PORT_GAUGE,p->soc,"%");
        diag_code(1,good&PORT_GAUGE,p->usable,"%");
        diag_number(2,good&PORT_COULOMB,p->remaining_wh," Wh");
        diag_number(3,good&PORT_COULOMB,p->max_wh," Wh");
        home_text(diag_value[4],!(good&PORT_LEARNING)?"--":(p->learning&2)?LT("学习中","學習中","Learning"):
            (p->learning&1)?LT("已完成","已完成","Done"):LT("未完成","未完成","Not yet"));
        diag_code(5,good&PORT_CHIP,p->revision,"");
    }
}
static void inspect_tab(unsigned tab){
    inspect_stop();
    port_select(tab);
    const char *hints[]={LT("仅 PD 或 UFCS 输出时可重发","僅 PD 或 UFCS 輸出時可重發","Only PD / UFCS sources can resend"),
        LT("申请与限流仅在输入时有效，支路电流不等于整包电流","申請與限流僅在輸入時有效，支路電流不等於整包電流","Request and limits require IN. Branch current only."),
        LT("本口芯片事件，与电池保护板独立","本埠晶片事件，與電池保護板獨立","Local SW6306 events, independent of the BMS"),
        LT("本路芯片估计值，电池包信息请看电池详情","本路晶片估計值，電池組資訊請看電池詳情","Local estimate. See battery details for pack data.")};
    port_status(hints[tab],SUB);
    if(tab==0){
        lv_obj_clear_flag(port_primary,LV_OBJ_FLAG_HIDDEN);
        replay=~0u;
    }else lv_obj_add_flag(port_primary,LV_OBJ_FLAG_HIDDEN);
    if(tab==2){
        lv_obj_set_style_bg_opa(port_body,LV_OPA_COVER,0);
        lv_obj_set_style_radius(port_body,12,0);
        limit_label(port_body,LT("异常关断","異常關斷","Protection"),14,12,SUB);
        status_tag=limit_label(port_body,"--",0,0,SUB);
        lv_obj_align(status_tag,LV_ALIGN_TOP_RIGHT,-17,12);
        fault_box=panel(port_body,12,42,446,114);
        lv_obj_add_flag(fault_box,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(fault_box,LV_DIR_VER);
        drawn_faults=~0u;
    }else{
        lv_obj_set_style_bg_opa(port_body,LV_OPA_TRANSP,0);
        lv_obj_set_style_radius(port_body,0,0);
        const char *labels[][6]={
            {LT("方向","方向","Role"),LT("协议","協議","Protocol"),"Type-C",LT("通路","通路","Path"),
              LT("输入上限","輸入上限","IN max"),LT("输出上限","輸出上限","OUT max")},
            {LT("请求参考","請求參考","Request"),LT("支持 V","支援 V","IN V"),
              LT("端口限流","連接埠限流","Port limit"),LT("支路限流","支路限流","Branch limit"),
              LT("电池电压","電池電壓","Battery"),LT("支路电流","支路電流","Branch")},
            {NULL},
            {LT("当前电量","目前電量","SOC"),LT("可用电量","可用電量","Usable"),
              LT("剩余能量","剩餘能量","Left"),LT("最大能量","最大能量","Max"),
              LT("容量学习","容量學習","Learning"),LT("芯片版本","晶片版本","Chip rev")}};
        for(unsigned i=0;i<6;i++){
            lv_obj_t *box=panel(port_body,i%2*235,i/2*56,229,50);
            lv_obj_t *n=limit_label(box,labels[tab][i],0,0,SUB);
            lv_obj_set_style_text_font(n,&meter_14,0);
            lv_obj_align(n,LV_ALIGN_LEFT_MID,11,0);
            diag_value[i]=limit_label(box,"--",0,0,INK);
            lv_obj_set_style_text_font(diag_value[i],(tab==1 && i==1)?&meter_14:&meter_16,0);
            lv_obj_align(diag_value[i],LV_ALIGN_RIGHT_MID,-12,0);
        }
    }
#ifndef SOLIS_SIM
    uint32_t extra=(uint32_t[]){PORT_RATING,0,PORT_FAULTS,PORT_COULOMB|PORT_GAUGE|PORT_LEARNING|PORT_CHIP}[tab];
    if(extra){
        inspect_handle=request_open(current,extra,0,NULL,NULL,NULL);
        if(!inspect_handle)port_status(LT("读取任务已满","讀取工作已滿","No free reader"),AMBER);
    }
#endif
    inspect_update();
}
