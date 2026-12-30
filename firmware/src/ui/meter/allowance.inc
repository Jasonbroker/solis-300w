/* 480 x 320. One user-initiated reminder, independent of the energy journal.
 * The port is the measurement boundary. No phone SOC and no power commands. */
#include "allowance_session.h"

enum { QA_PORT=10, QA_SMALL=13, QA_LARGE, QA_CUSTOM, QA_BACK, QA_CLEAR, QA_ERASE,
       QA_MAH, QA_MWH, QA_SAVE, QA_START, QA_CANCEL, QA_AGAIN };
static struct {
    lv_obj_t *sheet,*used,*left,*other,*fill;
    lv_event_cb_t leave;
    uint32_t target,digits;
    unsigned port,unit,edit_unit,state;
    bool editing,sampled;
} quota;

static void qa_draw(void);
static uint32_t qa_limit(void){return quota.edit_unit==ALLOW_MAH?9999u:99999u;}
static void qa_click(lv_event_t *e){
    unsigned cmd=(uintptr_t)lv_event_get_user_data(e);
    if(cmd<10){
        // Show the first out-of-range digit and block Save until corrected.
        if(quota.digits<=qa_limit())quota.digits=quota.digits*10+cmd;
    }else if(cmd>=QA_PORT && cmd<QA_SMALL)quota.port=cmd-QA_PORT;
    else switch(cmd){
    case QA_SMALL:case QA_LARGE:
        quota.target=cmd==QA_SMALL?300:500;quota.unit=ALLOW_MAH;break;
    case QA_CUSTOM:
        quota.editing=true;quota.digits=0;quota.edit_unit=quota.unit;break;
    case QA_BACK:
        if(quota.editing){quota.editing=false;break;}
        energy_allowance_dismiss();
        if(quota.leave){quota.leave(e);return;}
        break;
    case QA_MAH:case QA_MWH:
        if(quota.edit_unit!=cmd-QA_MAH){quota.digits=0;quota.edit_unit=cmd-QA_MAH;}
        break;
    case QA_CLEAR:quota.digits=0;break;
    case QA_ERASE:quota.digits/=10;break;
    case QA_SAVE:
        if(!quota.digits || quota.digits>qa_limit())return;
        quota.target=quota.digits;quota.unit=quota.edit_unit;quota.editing=false;break;
    case QA_START:
        energy_allowance_begin(quota.port,quota.unit,quota.target,view_ticks());break;
    case QA_CANCEL:energy_allowance_cancel();break;
    case QA_AGAIN:energy_allowance_dismiss();break;
    default:return;
    }
    qa_draw();
}

static lv_obj_t *qa_key(int x,int y,int w,int h,unsigned cmd,int bg,int fg,const char *label){
    lv_obj_t *k=report_key(quota.sheet,x,y,w,h,bg,qa_click,(void*)(uintptr_t)cmd);
    et(k,2,(h-meter_16.line_height)/2,w-4,&meter_16,fg,label,1);
    return k;
}
static void qa_option(int x,int y,int w,int h,unsigned cmd,bool selected,const char *label){
    lv_obj_t *key=qa_key(x,y,w,h,cmd,selected?ACTION:PANEL,selected?WHITE:INK,label);
    if(selected)lv_obj_add_state(key,LV_STATE_CHECKED);
}
static void qa_amount(char *b,size_t len,uint32_t target,unsigned unit){
    if(unit==ALLOW_MAH)snprintf(b,len,"%u mAh",(unsigned)target);
    else snprintf(b,len,"%u.%03u Wh",(unsigned)target/1000,(unsigned)target%1000);
}
static void qa_editor(void){
    char b[28];
    qa_key(8,6,78,44,QA_BACK,PANEL,SUB,ET("返回","返回","Back"));
    if(quota.digits)snprintf(b,sizeof b,"%u",(unsigned)quota.digits);
    else snprintf(b,sizeof b,"-");
    bool overflow=quota.digits>qa_limit();
    et(quota.sheet,92,13,170,&meter_24,overflow?DANGER:INK,b,1);
    qa_option(270,6,98,44,QA_MAH,quota.edit_unit==ALLOW_MAH,"mAh");
    qa_option(374,6,98,44,QA_MWH,quota.edit_unit==ALLOW_MWH,"mWh");
    for(unsigned i=0;i<9;i++){
        b[0]=(char)('1'+i);b[1]=0;
        qa_key(8+118*(i%3),60+50*(i/3),110,44,i+1,PANEL,INK,b);
    }
    qa_key(362,60,110,44,QA_ERASE,SOFT,ACCENT,ET("退格","退格","Erase"));
    qa_key(362,110,110,44,QA_CLEAR,SOFT,ACCENT,ET("清空","清空","Clear"));
    qa_key(362,160,110,44,0,PANEL,INK,"0");
    const char *hint=quota.edit_unit==ALLOW_MAH?"1 - 9999 mAh":"1 - 99999 mWh  ·  1000 mWh = 1 Wh";
    et(quota.sheet,8,220,464,&meter_16,SUB,hint,1);
    if(overflow)et(quota.sheet,8,274,464,&meter_16,DANGER,ET("超出范围，请退格","超出範圍，請退格",
                    "Out of range. Erase a digit."),1);
    else if(quota.digits)qa_key(8,258,464,54,QA_SAVE,ACTION,WHITE,ET("确认目标","確認目標","Set target"));
    else et(quota.sheet,8,274,464,&meter_16,SUB,ET("请输入目标","請輸入目標","Enter a target"),1);
}
static void qa_setup(void){
    lv_obj_t *p=quota.sheet;
    if(quota.leave)qa_key(8,6,78,44,QA_BACK,PANEL,SUB,ET("返回","返回","Back"));
    et(p,quota.leave?96:14,14,276,&meter_20,INK,ET("定量补电","定量補電","USB top-up"),quota.leave?1:0);
    et(p,374,17,93,&meter_14,AMBER,ET("仅提示","僅提示","Alert only"),2);
    const char *ports[]={"USB1","USB2","USB3"};
    for(unsigned i=0;i<3;i++)qa_option(8+157*i,64,150,46,QA_PORT+i,i==quota.port,ports[i]);
    bool small=quota.unit==ALLOW_MAH && quota.target==300;
    bool large=quota.unit==ALLOW_MAH && quota.target==500;
    qa_option(8,120,150,54,QA_SMALL,small,"300 mAh");
    qa_option(165,120,150,54,QA_LARGE,large,"500 mAh");
    char b[32];qa_amount(b,sizeof b,quota.target,quota.unit);
    qa_option(322,120,150,54,QA_CUSTOM,!small && !large,
              small || large?ET("自定义","自定義","Custom"):b);
    et(p,8,190,464,&meter_16,INK,ET("只计本口输出，手机电量未知","只計本埠輸出，手機電量未知",
                                     "Port output only. Phone charge is unknown."),1);
    et(p,8,220,464,&meter_16,AMBER,ET("到量后请手动断开，不会自动断电","到量後請手動斷開，不會自動斷電",
                                        "Unplug at target. Power may continue."),1);
    qa_key(8,258,464,54,QA_START,ACTION,WHITE,ET("开始计量","開始計量","Start measuring"));
}

static const char *qa_reason(const port_allowance *a){
    if(a->state==ALLOW_REACHED)return ET("已到量 · 请手动断开","已到量 · 請手動斷開","Target reached · Unplug manually");
    if(a->state==ALLOW_CANCELLED)return ET("已取消计量","已取消計量","Measurement cancelled");
    switch(a->reason){
    case ALLOW_INVALID:return ET("计量中断 · 读数无效","計量中斷 · 讀數無效","Interrupted · Invalid sample");
    case ALLOW_UNPLUGGED:return ET("计量中断 · 已断开","計量中斷 · 已斷開","Interrupted · Disconnected");
    case ALLOW_REVERSED:return ET("计量中断 · 方向改变","計量中斷 · 方向改變","Interrupted · Direction changed");
    case ALLOW_PATH_CHANGED:return ET("计量中断 · 通道改变","計量中斷 · 通道改變","Interrupted · Path changed");
    case ALLOW_TIMEOUT:return ET("计量中断 · 采样超时","計量中斷 · 取樣逾時","Interrupted · Sample timeout");
    case ALLOW_NO_OUTPUT:return ET("计量中断 · 未确认输出","計量中斷 · 未確認輸出","Interrupted · No output detected");
    default:return a->have_sample?ET("计量中","計量中","Measuring"):ET("等待输出","等待輸出","Waiting for output");
    }
}
static void qa_value(lv_obj_t *label,unsigned unit,uint64_t v,bool round_up){
    char b[32];
    // Never round the delivered value up to the target before the real crossing.
    uint32_t scale=unit==ALLOW_MAH?360000u:3600000u;
    unsigned n=(unsigned)((v+(round_up?scale-1:0))/scale);
    if(unit==ALLOW_MAH)snprintf(b,sizeof b,"%u.%u mAh",n/10,n%10);
    else snprintf(b,sizeof b,"%u.%03u Wh",n/1000,n%1000);
    if(strcmp(lv_label_get_text(label),b))lv_label_set_text(label,b);
}
static void qa_progress(const port_allowance *a){
    uint64_t goal=(uint64_t)a->target*3600000u;
    uint64_t v=a->unit==ALLOW_MAH?a->ma_ms:a->mw_ms;
    uint64_t other=a->unit==ALLOW_MAH?a->mw_ms:a->ma_ms;
    qa_value(quota.used,a->unit,v,false);
    qa_value(quota.left,a->unit,goal>v?goal-v:0,true);
    qa_value(quota.other,!a->unit,other,false);
    lv_obj_set_width(quota.fill,v>=goal?432:(int)(v*432/goal));
}
static void qa_draw(void){
    port_allowance a;energy_allowance_read(&a,view_ticks());
    lv_obj_t *p=quota.sheet;
    lv_obj_clean(p);
    quota.state=a.state;quota.sampled=a.have_sample;
    if(a.state==ALLOW_IDLE){
        if(quota.editing)qa_editor();else qa_setup();
        return;
    }
    quota.editing=false;quota.port=a.port;quota.target=a.target;quota.unit=a.unit;
    char title[54],amount[32];
    qa_amount(amount,sizeof amount,a.target,a.unit);
    snprintf(title,sizeof title,"USB%u  /  %s",1u+a.port,amount);
    et(p,14,13,303,&meter_20,INK,title,0);
    et(p,318,16,148,&meter_14,AMBER,ET("仅提示","僅提示","Alert only"),2);
    lv_obj_t *card=box(p,8,48,464,129,14,PANEL);
    et(card,16,11,207,&meter_14,SUB,ET("本口已输出","本埠已輸出","Delivered at port"),0);
    et(card,238,11,210,&meter_14,SUB,ET("距目标还差","距目標還差","To target"),2);
    quota.used=et(card,16,36,213,&meter_24,ACCENT,"",0);
    quota.left=et(card,233,36,215,&meter_24,INK,"",2);
    lv_obj_t *track=box(card,16,76,432,8,4,LINE);
    quota.fill=box(track,0,0,432,8,4,WATER);
    et(card,16,96,229,&meter_16,SUB,a.unit==ALLOW_MAH?ET("输出能量","輸出能量","Energy"):
       ET("输出电量","輸出電量","Port charge"),0);
    quota.other=et(card,253,96,195,&meter_16,INK,"",2);
    int role=a.state==ALLOW_INTERRUPTED?DANGER:a.state==ALLOW_REACHED?AMBER:ACCENT;
    et(p,8,187,464,&meter_20,role,qa_reason(&a),1);
    et(p,8,221,464,&meter_16,AMBER,ET("不会自动断电，仍可能供电","不會自動斷電，仍可能供電",
                                        "No automatic shutoff. Power may continue."),1);
    if(a.state==ALLOW_RUNNING)
        qa_key(8,258,464,54,QA_CANCEL,PANEL,INK,ET("取消计量","取消計量","Cancel measurement"));
    else{
        if(quota.leave)qa_key(8,258,150,54,QA_BACK,PANEL,SUB,ET("返回","返回","Back"));
        qa_key(quota.leave?166:8,258,quota.leave?306:464,54,QA_AGAIN,ACTION,WHITE,
               ET("重新设置","重新設定","Set another target"));
    }
    qa_progress(&a);
}
static void qa_poll(void){
    if(quota.state!=ALLOW_RUNNING)return;
    port_allowance a;energy_allowance_read(&a,view_ticks());
    if(a.state!=quota.state || (a.have_sample && !quota.sampled)){
        qa_draw();return;
    }
    qa_progress(&a);
}
static void qa_open(lv_obj_t *sheet,unsigned port,lv_event_cb_t leave){
    quota.sheet=sheet;quota.port=port<=E_USB3?port:0;quota.leave=leave;
    quota.unit=ALLOW_MAH;quota.target=300;quota.editing=false;
    qa_draw();
}
