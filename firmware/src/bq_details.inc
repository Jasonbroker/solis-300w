// Mounted by screen_C_ui.c to reuse its RGB565 palette and home fonts.
// No I2C transaction is issued from an LVGL callback.
#include "bq_view.h"
#ifdef SOLIS_SERVICES
#include "bus_profile.h"
#endif
#include "bq_font.h"
#include <stdlib.h>
#include <stdarg.h>

static struct {
    lv_obj_t *root, *label[36], *bar[6], *progress, *segment, *dot;
    lv_timer_t *timer;
    enum bq_view_page page, parent;
    int count;
    bq_view_data d;
} bv;

static struct {
    int direction, next;
    unsigned samples, initial;
    uint32_t since;
    bool tracking, started;
} session;
static unsigned eta_minutes;
static lv_obj_t *home_current, *direction_badge, *flow_text, *bal_text;
static lv_obj_t *note;

static bool bq_online(void){return g_sys_config.bq_connected && bq40z80_is_online();}
static int bq_count(void){
#ifdef SOLIS_SERVICES
    sync_cells();
#endif
    // BQ has six exported slots. The module's configured series count may
    // differ from the connected pack. The last populated tap sets the span.
    // A transient missing top tap must not make a 6S pack appear to be 5S.
    // Keep the observed span for this visit, but reset it on disconnect.
    int seen=bv.root?bv.count:0;
    for(int i=5;i>=1;i--)if(cell_snapshot[i]>0)return LV_MAX(seen,i+1);
    return seen?seen:LV_CLAMP(2,g_sys_config.cell_count,6);
}
static void observe_session(int32_t ma){
    if(!bq_online() || charge>100){
        memset(&session,0,sizeof session);
        return;
    }
    int dir=ma>50?1:ma< -50?-1:0;
    if(session.next!=dir || !session.samples){
        session.samples=1;
        session.next=dir;
    }else if(session.samples<3)session.samples++;
    if(session.samples<3)return;
    if(!session.tracking || session.direction!=dir){
        // Never invent the start of a charge already underway at boot.
        session.started=session.tracking && dir!=0;
        session.tracking=true;
        session.direction=dir;
        session.since=lv_tick_get();
        session.initial=charge;
    }
}
static void bq_text(lv_obj_t *o, int role, const char *s){
    if(strcmp(lv_label_get_text(o),s))lv_label_set_text(o,s);
    if(lv_obj_get_style_text_color(o,0).full!=sol(role).full)
        lv_obj_set_style_text_color(o,sol(role),0);
}
static lv_obj_t *caption(lv_obj_t *p,int x,int y,int w,int size,int role,const char*s,int align){
    const lv_font_t *f=size==-16?&home_montserrat_16:size==-14?&home_montserrat_14:
                       size==20?&bq20_font:size==16?&bq16_font:&bq14_font;
#ifdef SOLIS_PANEL
    if(size>=0)f=size==20?&meter_20:size==16?&meter_16:&meter_14;
#endif
    return text_leaf(p,x,y,w,f,role,s,align,true);
}
static void field(unsigned i,lv_obj_t*p,int x,int y,int w,int size,int align){
    bv.label[i]=caption(p,x,y,w,size,INK,"",align);
}
static void val(unsigned i,int role,const char *fmt,...){
    char s[80];
    va_list ap;va_start(ap,fmt);vsnprintf(s,sizeof s,fmt,ap);va_end(ap);
    bq_text(bv.label[i],role,s);
}
static bool have(enum bq_field f){return (bv.d.valid&BQ_BIT(f))!=0;}
static bool lifetime(void){return have(MFG)&&(bv.d.mfg&BQ_BIT(5));}
static void visibility(lv_obj_t*o,bool show){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)==!show)return;
    if(show)lv_obj_clear_flag(o,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
static void block(lv_obj_t*o,int x,int w,int color){
    visibility(o,w>0);
    if(w<=0)return;
    lv_obj_set_x(o,x);
    lv_obj_set_width(o,w);
    if(lv_obj_get_style_bg_color(o,0).full!=sol(color).full)
        lv_obj_set_style_bg_color(o,sol(color),0);
}
static void bq_go(lv_event_t *e);
static void link_to(lv_obj_t*p,int x,int y,enum bq_view_page target){
    static const lv_point_t path[]={{0,0},{5,5},{0,10}};
    lv_obj_t *o=lv_line_create(p);
    lv_line_set_points(o,path,3);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_style_line_width(o,2,0);
    lv_obj_set_style_line_rounded(o,true,0);
    lv_obj_set_style_line_color(o,sol(SUB),0);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(p,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p,bq_go,LV_EVENT_CLICKED,(void*)(uintptr_t)target);
}
static void hint_deleted(lv_event_t *e){if(lv_event_get_target(e)==note)note=NULL;}
static void hint(const char *s){
    if(note)lv_obj_del(note);
    note=box(home,43,133,394,54,12,INK);
    caption(note,3,16,388,16,PANEL,s,1);
    lv_obj_add_event_cb(note,hint_deleted,LV_EVENT_DELETE,NULL);
    lv_obj_del_delayed(note,2200);
}
static void offline_hint(void){
#ifdef SOLIS_PANEL
    if(meter_style()){
#if BMS_LINK
        if(bt_mode()){
            hint(solis_tr("蓝牙离线，请检查保护板连接","藍牙離線，請檢查保護板連線","Check the Bluetooth BMS connection"));
            return;
        }
#endif
        hint(g_sys_config.bq_connected?
            solis_tr("BQ 离线，请检查通信线","BQ 離線，請檢查通訊線","BQ offline. Check the data cable"):
            solis_tr("未配置，请在设置中选择保护板","未設定，請在設定中選擇保護板","Select a BMS in Settings"));
        return;
    }
#endif
    hint(solis_tr("未连接保护板","未連接保護板","No BMS connected"));
}
#if BMS_LINK
static bms_id boot_choice;
static uint32_t boot_tick;
void bt_boot_init(void){
    boot_choice=bt_mode() && g_sys_config.power_type_idx==0?bt_saved():(bms_id){0};
    boot_tick=lv_tick_get();
}
static void boot_selection_hint(void){
    if(!boot_choice.brand)return;
    bms_id id=bt_saved();
    if(lv_tick_elaps(boot_tick)>15000 || !bt_mode() || g_sys_config.power_type_idx!=0 ||
       memcmp(&boot_choice,&id,sizeof id)){
        boot_choice.brand=0;return;
    }
    if(!xt30_sample().valid || note)return;
    boot_choice.brand=0;
    char msg[96];
    snprintf(msg,sizeof msg,"%s  %s %05u",
             solis_tr("已自动选择上次的保护板","已自動選擇上次的保護板","Last BMS selected"),
             id.brand==BMS_ANT?solis_tr("蚂蚁","螞蟻","ANT"):id.brand==3?solis_tr("锂安","鋰安","LiAn"):"BQ",bt_suffix(id));
    hint(msg);
}
#endif

#ifdef SOLIS_PANEL
#define BQ_TX solis_tr
#else
#define BQ_TX(zh,tw,en) (zh)
#endif
static void build_now(void){
    lv_obj_t*p=bv.root;
    caption(p,47,11,88,16,INK,"BQ40Z80",0);
    field(0,p,133,12,37,-14,1);
    box(p,179,13,1,16,0,LINE);
    field(1,p,194,11,126,-16,0);
    lv_obj_t *a=box(p,350,0,125,42,0,PAPER);
    caption(a,0,10,94,16,ACCENT,BQ_TX("电池档案","電池檔案","History"),2);
    link_to(a,105,15,BQ_ARCHIVE);
    a=box(p,8,42,464,105,13,PANEL);
    link_to(a,443,80,BQ_PROTECTION);
    bv.dot=box(a,16,14,10,10,5,GREEN);
    field(2,a,34,6,68,20,0);
    field(3,a,109,10,118,14,0);
    field(4,a,230,7,217,16,2);
    box(a,17,34,430,8,4,INSET);
    bv.progress=box(a,17,34,1,8,4,WATER);
    bv.segment=box(a,17,34,1,8,4,GREEN);
    field(5,a,17,46,144,14,0);
    field(6,a,17,75,184,16,0);
    field(7,a,314,45,133,16,2);
    field(8,a,205,76,226,14,2);
    field(9,a,162,46,140,-14,1);
    box(a,17,68,430,1,0,LINE);
    p=box(bv.root,8,154,271,159,13,PANEL);
    link_to(p,251,15,BQ_CELLS);
    caption(p,13,10,74,16,INK,BQ_TX("电芯电压","電芯電壓","Cells"),0);
    caption(p,89,11,31,14,SUB,BQ_TX("压差","壓差","Gap"),0);
    field(10,p,124,10,69,-16,0);
    field(11,p,192,11,48,14,2);
    box(p,12,37,247,1,0,LINE);
    bool small=bv.count>3;
    int pitch=small?114/bv.count:108/bv.count;
    for(int i=0;i<bv.count;i++){
        int y=39+i*pitch+(pitch-18)/2;
        char id[5];snprintf(id,sizeof id,meter_style()?"#%d":"C%d",i+1);
        caption(p,13,y,29,small?14:16,SUB,id,0);
        field(12+i,p,43,y,77,small?-14:-16,2);
        box(p,132,y+7,54,5,3,INSET);
        bv.bar[i]=box(p,132,y+7,1,5,3,WATER);
        field(18+i,p,185,y,72,14,2);
    }
    p=box(bv.root,286,154,186,159,13,PANEL);
    link_to(p,165,15,BQ_ARCHIVE);
    caption(p,13,10,136,16,INK,BQ_TX("电池温度","電池溫度","Temperatures"),0);
    box(p,13,37,160,1,0,LINE);
    for(int i=0;i<3;i++){
        caption(p,13,52+i*36,62,14,SUB,((const char*[]){BQ_TX("电芯","電芯","Cell"),BQ_TX("保护管","保護管","FET"),BQ_TX("芯片","晶片","IC")})[i],0);
        field(24+i,p,75,51+i*36,97,-16,2);
    }
}
static void build_cells(void){
    caption(bv.root,58,9,364,20,INK,BQ_TX("电芯均衡","電芯均衡","Cell balancing"),1);
    lv_obj_t*p=box(bv.root,8,42,464,48,10,PANEL);
    field(11,p,14,14,100,16,0);
    caption(p,113,15,68,14,SUB,BQ_TX("当前压差","目前壓差","Spread"),0);
    field(10,p,178,14,85,-16,0);
    caption(p,289,15,69,14,SUB,BQ_TX("历史最大","歷史最大","Max"),0);
    field(0,p,354,14,95,-16,2);
    p=box(bv.root,8,96,464,179,11,PANEL);
    caption(p,10,6,40,14,SUB,BQ_TX("电芯","電芯","Cell"),0);
    caption(p,48,6,74,14,SUB,BQ_TX("当前电压","目前電壓","Voltage"),1);
    caption(p,133,6,145,14,SUB,BQ_TX("计算均衡时长","計算均衡時長","Calc. balance"),1);
    caption(p,278,6,67,14,SUB,BQ_TX("累计时长","累計時長","Total"),1);
    caption(p,345,6,116,14,SUB,BQ_TX("历史电压范围","歷史電壓範圍","Range"),1);
    box(p,12,28,440,1,0,LINE);
    int pitch=144/bv.count,fs=bv.count>3?14:16;
    for(int i=0;i<bv.count;i++){
        int y=31+pitch*i+(pitch-fs-4)/2;
        char id[5];snprintf(id,sizeof id,meter_style()?"#%d":"C%d",i+1);
        caption(p,13,y,32,fs,SUB,id,0);
        field(12+i,p,44,y,77,-fs,2);
        box(p,136,y+6,67,7,4,INSET);
        bv.bar[i]=box(p,136,y+6,1,7,4,GREEN);
        field(18+i,p,204,y,72,-14,2);
        field(24+i,p,278,y,67,-14,1);
        field(30+i,p,345,y,116,-14,1);
        if(bv.count<=3&&i+1<bv.count)box(p,12,30+pitch*(i+1),440,1,0,LINE);
    }
    field(1,bv.root,8,286,464,14,1);
}
static void build_archive(void){
    caption(bv.root,58,9,364,20,INK,BQ_TX("电池档案","電池檔案","History"),1);
    lv_obj_t*p=box(bv.root,8,42,464,78,11,PANEL);
    caption(p,14,10,76,14,SUB,BQ_TX("健康度","健康度","SOH"),0);field(0,p,70,9,64,-16,0);
    caption(p,143,10,63,14,SUB,BQ_TX("循环次数","循環次數","Cycles"),0);field(1,p,208,9,66,-16,0);
    caption(p,288,10,95,14,SUB,BQ_TX("电量估算误差","電量估算誤差","Max error"),0);field(2,p,383,9,66,-16,2);
    box(p,13,38,438,1,0,LINE);
    caption(p,14,48,64,14,SUB,BQ_TX("充满容量","充滿容量","Full"),0);field(3,p,80,48,134,-16,0);
    caption(p,239,48,64,14,SUB,BQ_TX("设计容量","設計容量","Design"),0);field(4,p,305,48,144,-16,2);
    p=box(bv.root,8,126,464,100,11,PANEL);
    caption(p,14,7,80,14,SUB,BQ_TX("温度","溫度","Temp."),0);
    caption(p,14,39,80,14,SUB,BQ_TX("当前","目前","Now"),0);
    caption(p,14,69,86,14,SUB,BQ_TX("历史最高","歷史最高","Peak"),0);
    box(p,13,30,438,1,0,LINE);
    for(int i=0;i<3;i++){
        int x=107+117*i;
        caption(p,x,7,117,14,SUB,((const char*[]){BQ_TX("电芯","電芯","Cell"),BQ_TX("保护管","保護管","FET"),BQ_TX("芯片","晶片","IC")})[i],1);
        field(24+i,p,x,38,117,-16,1);
        field(27+i,p,x,69,117,-14,1);
    }
    p=box(bv.root,8,232,464,81,11,PANEL);
    link_to(p,442,12,BQ_PROTECTION);
    caption(p,14,9,110,14,INK,BQ_TX("保护记录","保護記錄","Protection"),0);
    field(5,p,120,9,307,14,2);
    box(p,13,37,438,1,0,LINE);
    for(int i=0;i<3;i++){
        caption(p,13+i*155,51,64,14,SUB,((const char*[]){BQ_TX("充电峰值","充電峰值","Max IN"),BQ_TX("放电峰值","放電峰值","Max OUT"),BQ_TX("最低芯温","最低芯溫","Min cell")})[i],0);
        field(6+i,p,73+i*155,51,78,-14,2);
    }
}
static void build_protection(void){
#ifdef SOLIS_PANEL
    text_leaf(bv.root,54,9,230,&meter_16,INK,solis_tr("保护与记录","保護與記錄","Protection"),0,true);
    lv_obj_t *log_link=box(bv.root,306,1,167,39,10,SOFT);
    lv_obj_add_flag(log_link,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(log_link,solis_incident_log,LV_EVENT_CLICKED,NULL);
    text_leaf(log_link,2,8,135,&meter_16,ACCENT,
              solis_tr("查看异常","查看異常","View alerts"),1,true);
    text_leaf(log_link,133,11,26,&lv_font_montserrat_16,ACCENT,LV_SYMBOL_RIGHT,1,true);
#else
    caption(bv.root,58,9,364,20,INK,BQ_TX("保护与记录","保護與記錄","Protection & log"),1);
#endif
    lv_obj_t*p=box(bv.root,7,42,467,53,10,PANEL);
    field(0,p,12,16,241,16,0);
    field(1,p,245,17,209,14,2);
    p=box(bv.root,6,100,467,73,10,PANEL);
    const char *k[]={BQ_TX("保护预警","保護預警","Warning"),BQ_TX("永久故障","永久故障","Permanent"),BQ_TX("暂停充电","暫停充電","Suspended"),BQ_TX("禁止充电","禁止充電","Inhibited"),BQ_TX("预充电开关","預充電開關","Precharge"),BQ_TX("预放电开关","預放電開關","Predischarge")};
    for(int i=0;i<6;i++){
        int x=i%2*233,y=3+(i/2)*24;
        caption(p,x+13,y,105,14,SUB,k[i],0);
        field(2+i,p,x+111,y,107,14,2);
        if(i<4)box(p,x+13,y+21,205,1,0,LINE);
    }
    box(p,233,10,1,54,0,LINE);
    p=box(bv.root,6,178,467,133,10,PANEL);
#ifdef SOLIS_PANEL
    text_leaf(p,12,7,220,&meter_14,INK,solis_tr("保护板累计次数","保護板累計次數","Lifetime counts"),0,true);
#else
    caption(p,12,7,220,14,INK,"保护触发次数",0);
#endif
    field(8,p,242,7,211,14,2);
    box(p,10,30,447,1,0,LINE);
    const char *key[]={BQ_TX("电芯过压","電芯過壓","High cell"),BQ_TX("电芯欠压","電芯欠壓","Low cell"),BQ_TX("充电过流一级","充電過流一級","Charge OC 1"),BQ_TX("放电过流一级","放電過流一級","Discharge OC 1"),BQ_TX("充电过流二级","充電過流二級","Charge OC 2"),BQ_TX("放电过流二级","放電過流二級","Discharge OC 2"),BQ_TX("充电过温","充電過溫","Charge hot"),BQ_TX("放电过温","放電過溫","Discharge hot")};
    for(int i=0;i<8;i++){
        int x=i%2*233,y=35+i/2*24;
        caption(p,x+13,y,141,14,SUB,key[i],0);
        field(9+i,p,x+155,y,63,-14,2);
    }
    box(p,233,40,1,83,0,LINE);
}

static const char *safety_reason(uint32_t s,const char **code){
    *code="";
    static const struct {int bit;const char *code,*zh,*tw,*en;} flags[]={
        {11,"ASCDL","放电短路锁定","放電短路鎖定","Short lock"},{10,"ASCD","放电短路","放電短路","OUT short"},
        {9,"ASCCL","充电短路锁定","充電短路鎖定","Short lock"},{8,"ASCC","充电短路","充電短路","IN short"},
        {28,"COVL","过压锁定","過壓鎖定","OV lock"},{1,"COV","电芯过压","電芯過壓","High cell"},{0,"CUV","电芯欠压","電芯欠壓","Low cell"},
        {14,"CUVC","电芯欠压","電芯欠壓","Low cell"},{16,"OTF","保护管过温","保護管過溫","Hot FET"},
        {12,"OTC","充电过温","充電過溫","Charge hot"},{13,"OTD","放电过温","放電過溫","Discharge hot"},
        {26,"UTC","充电低温","充電低溫","Cold IN"},{27,"UTD","放电低温","放電低溫","Cold OUT"},
        {29,"OCDL","放电过流锁定","放電過流鎖定","OC lock"},{5,"OCD2","放电过流保护","放電過流保護","OC OUT"},{4,"OCD1","放电过流保护","放電過流保護","OC OUT"},
        {3,"OCC2","充电过流保护","充電過流保護","OC IN"},{2,"OCC1","充电过流保护","充電過流保護","OC IN"},
        {7,"AOLDL","放电过载锁定","放電過載鎖定","Load lock"},{6,"AOLD","放电过载","放電過載","Overload"},
        {25,"PCHGC","预充电流超差","預充電流超差","Precharge"},{24,"CHGV","充电电压过高","充電電壓過高","High V"},{23,"CHGC","充电电流超差","充電電流超差","Excess I"},
        {22,"OC","过充保护","過充保護","Overcharge"},{20,"CTO","充电超时","充電超時","Timeout"},{18,"PTO","预充超时","預充超時","Pre timeout"}
    };
    for(unsigned i=0;i<sizeof flags/sizeof flags[0];i++)
        if(s&BQ_BIT(flags[i].bit)){*code=flags[i].code;return BQ_TX(flags[i].zh,flags[i].tw,flags[i].en);}
    return s?BQ_TX("已触发保护","已觸發保護","Protection active"):NULL;
}
static const char *protection(const char **code){
    uint32_t op=have(OP)?bv.d.op:0;
    if((have(PF)&&bv.d.pf)||(op&BQ_BIT(12))){*code="PF";return BQ_TX("永久故障","永久故障","Permanent");}
    const char *cause=safety_reason(have(SAFETY)?bv.d.safety:0,code);
    if(cause)return cause;
    if(op&BQ_BIT(11))return BQ_TX("已触发保护","已觸發保護","Protection active");
    if(have(CHARGING)&&(bv.d.charging&BQ_BIT(13)))return BQ_TX("暂停充电","暫停充電","Suspended");
    if(have(CHARGING)&&(bv.d.charging&BQ_BIT(12)))return BQ_TX("禁止启动充电","禁止啟動充電","Charge blocked");
    if(op&(BQ_BIT(13)|BQ_BIT(14)))return BQ_TX("充放电受限","充放電受限","Restricted");
    return NULL;
}
static bool status_known(void){return have(SAFETY)&&have(OP)&&have(PF)&&have(CHARGING);}
static void temperature(int i){
    int t=bv.d.temperature[i];
    if(!have(TEMP)||t<1932||t>4232)val(24+i,SUB,"--");
    else{
        t-=2731;
        int a=t<0?-t:t;
        val(24+i,INK,"%s%d.%d°C",t<0?"-":"",a/10,a%10);
    }
}
static void update_now(void){
    const char *code,*why=protection(&code);
    val(0,SUB,"%dS",bv.count);
    val(1,INK,"%s",lv_label_get_text(g_scui.cap_val[5]));
    bool valid=charge<=100;
    // A charge restriction never changes the direction of measured current.
    int dir=pack_missing?0:pack_ma>50?1:pack_ma< -50?-1:0;
    int color=dir>0?GREEN:dir<0?AMBER:SUB;
    bool tracked=dir&&session.started&&session.direction==dir&&valid;
    block(bv.dot,16,10,color);
    val(2,color,"%s",pack_missing?BQ_TX("待更新","待更新","Wait"):dir>0?BQ_TX("充电中","充電中","IN"):dir<0?BQ_TX("放电中","放電中","OUT"):BQ_TX("静置","靜置","Idle"));
    if(tracked)val(3,SUB,BQ_TX("%s %u 分钟","%s %u 分鐘","%s %u min"),dir>0?BQ_TX("已充","已充","In"):BQ_TX("已放","已放","Out"),(unsigned)lv_tick_elaps(session.since)/60000u);
    else val(3,SUB,"");
    if(dir&&eta_minutes&&eta_minutes<65535){
        if(eta_minutes>=60)val(4,INK,BQ_TX("%s %u 小时 %u 分","%s %u 小時 %u 分","%s %u h %u m"),dir>0?BQ_TX("预计还需","預計還需","To full"):BQ_TX("预计可用","預計可用","Left"),eta_minutes/60,eta_minutes%60);
        else val(4,INK,BQ_TX("%s %u 分钟","%s %u 分鐘","%s %u min"),dir>0?BQ_TX("预计还需","預計還需","To full"):BQ_TX("预计可用","預計可用","Left"),eta_minutes);
    }else val(4,SUB,"%s",dir?BQ_TX("时间待估算","時間待估算","Estimating"):"");
    int now=valid?430*charge/100:0,start=tracked?430*session.initial/100:now;
    block(bv.progress,17,LV_MIN(now,start),WATER);
    block(bv.segment,17+LV_MIN(now,start),abs(now-start),color);
    if(tracked)val(5,SUB,BQ_TX("起始  %u%%","起始  %u%%","Start  %u%%"),session.initial);
    else if(valid)val(5,SUB,"%s",lv_label_get_text(g_scui.cap_val[1]));
    else val(5,SUB,"--");
    if(valid)val(7,INK,BQ_TX("当前  %u%%","目前  %u%%","Now  %u%%"),charge);else val(7,SUB,"--");
    if(pack_missing)val(9,SUB,"--");
    else{
        unsigned a=((unsigned)abs(pack_ma)+5)/10;
        val(9,INK,"%u.%02uA",a/100,a%100);
    }

    // Keep protection and FET status visible independently of the session.
    bool alert=(have(ALERT)&&bv.d.alert)||(have(PF_ALERT)&&bv.d.pf_alert);
    if(why)val(6,DANGER,"%s%s%s",why,*code?"  ":"",code);
    else if(alert)val(6,AMBER,BQ_TX("保护预警","保護預警","Warning"));
    else if(status_known() && bv.d.last_safety){
        safety_reason(bv.d.last_safety,&code);
        val(6,AMBER,BQ_TX("上次保护  %s","上次保護  %s","Last  %s"),*code?code:BQ_TX("查看记录","查看記錄","Events"));
    }
    else val(6,SUB,"%s",status_known()?BQ_TX("保护与记录","保護與記錄","Protection & log"):BQ_TX("保护状态待更新","保護狀態待更新","Checking BMS"));
    if(have(OP))val(8,INK,BQ_TX("充电开关 %s    放电开关 %s","充電開關 %s    放電開關 %s","IN %s    OUT %s"),
                    (bv.d.op&BQ_BIT(2))?BQ_TX("导通","導通","On"):BQ_TX("关闭","關閉","Off"),(bv.d.op&BQ_BIT(1))?BQ_TX("导通","導通","On"):BQ_TX("关闭","關閉","Off"));
    else val(8,SUB,BQ_TX("开关状态待更新","開關狀態待更新","FET data pending"));
    for(int i=0;i<3;i++)temperature(i);
}
static void update_cells(void){
    int mv[6],low=6000,high=0,longest=0;
    bool complete=true,detail=bv.page==BQ_CELLS;
    for(int i=0;i<bv.count;i++){
        mv[i]=cell_snapshot[i];
        if(mv[i]<=0||mv[i]>6000)complete=false;
        low=LV_MIN(low,mv[i]);high=LV_MAX(high,mv[i]);
        longest=LV_MAX(longest,bv.d.balance_s[i]);
    }
    if(complete)val(10,INK,"%d mV",high-low);else val(10,SUB,"--");
    bool cb=have(OP)&&(bv.d.op&BQ_BIT(28));
    val(11,cb?GREEN:SUB,"%s",!have(OP)?"--":cb?BQ_TX("均衡中","均衡中","Bal."):BQ_TX("未均衡","未均衡","Off"));
    bool ext=lifetime()&&have(EXTREMA),peaks=lifetime()&&have(PEAKS);
    if(detail){
        if(ext&&bv.d.spread<=6000)val(0,INK,"%u mV",bv.d.spread);else val(0,SUB,"--");
        val(1,SUB,"%s",have(MFG)&&!lifetime()?BQ_TX("寿命记录未开启","壽命記錄未開啟","Lifetime log off"):BQ_TX("计算时长仅供比较，累计时长每两小时记一次","計算時長僅供比較，累計時長每兩小時記一次","Estimates only. Totals update every two hours."));
    }
    for(int i=0;i<bv.count;i++){
        int v=mv[i],color=!complete||high==low?INK:v==high?GREEN:v==low&&!meter_style()?DANGER:INK;
        if(v>0&&v<=6000)val(12+i,color,"%d.%03d V",v/1000,v%1000);
        else val(12+i,SUB,"--");
        if(!detail){
            int d=complete?v-low:0;
            block(bv.bar[i],132,d?LV_MAX(3,54*d/LV_MAX(20,high-low)):0,v==high?GREEN:WATER);
            if(!complete)val(18+i,SUB,"--");
            else if(d)val(18+i,SUB,"+%d mV",d);
            else val(18+i,SUB,"%s",high==low?BQ_TX("相同","相同","Even"):BQ_TX("最低","最低","Low"));
        }else{
            int seconds=bv.d.balance_s[i];
            block(bv.bar[i],136,have(BALANCE)&&longest?67*seconds/longest:0,GREEN);
            if(have(BALANCE))val(18+i,INK,"%d s",seconds);else val(18+i,SUB,"--");
            if(peaks)val(24+i,INK,"%u h",2u*bv.d.hours2[i]);else val(24+i,SUB,"--");
            unsigned l=bv.d.lo[i],h=bv.d.hi[i];
            if(ext&&l&&l<=h&&h<6000)val(30+i,SUB,"%u.%02u-%u.%02u V",l/1000,l/10%100,h/1000,h/10%100);
            else val(30+i,SUB,"--");
        }
    }
}
static void update_archive(void){
    const char *code,*why=protection(&code);
    val(0,INK,"%s",lv_label_get_text(g_scui.cap_val[3]));
    val(1,INK,"%s",lv_label_get_text(g_scui.cap_val[2]));
    if(have(ERROR_PCT))val(2,INK,"%u%%",bv.d.error_pct);else val(2,SUB,"--");
#ifdef SOLIS_SERVICES
    acq_snapshot gauge;
    acquisition_copy(GAUGE,&gauge);
    unsigned full=gauge.valid&BQ_FULL?gauge.value.gauge.full:0;
#else
    unsigned full=soc_get_full_capacity_mah();
#endif
    if(full&&full<65535)val(3,INK,"%u mAh",full);else val(3,SUB,"--");
    if(have(DESIGN))val(4,INK,"%u mAh",(unsigned)bv.d.design_mah);else val(4,SUB,"--");
    bool valid=lifetime()&&have(PEAKS);
    val(5,why?DANGER:SUB,"%s",why?why:have(MFG)&&!lifetime()?BQ_TX("寿命记录未开启","壽命記錄未開啟","Lifetime log off"):BQ_TX("查看各项触发次数","查看各項觸發次數","View lifetime counts"));
    for(int i=0;i<3;i++){
        temperature(i);
        if(valid&&bv.d.hot[i]!=INT8_MIN)val(27+i,SUB,"%d°C",bv.d.hot[i]);
        else val(27+i,SUB,"--");
    }
    for(int i=0;i<2;i++){
        unsigned a=bv.d.peak_ma[i];
        if(valid&&a!=UINT32_MAX)val(6+i,INK,"%u.%u A",a/1000,(a/100)%10);
        else val(6+i,SUB,"--");
    }
    if(valid&&bv.d.cold!=INT8_MAX)val(8,INK,"%d°C",bv.d.cold);else val(8,SUB,"--");
}
static void update_protection(void){
    const char *code,*why=protection(&code);
    if(why)val(0,DANGER,"%s %s",why,code);
    else if(status_known() && bv.d.last_safety){
        const char *last=safety_reason(bv.d.last_safety,&code);
        if(*code)val(0,AMBER,BQ_TX("上次 %s %s","上次 %s %s","Last %s %s"),last,code);
        else val(0,AMBER,BQ_TX("上次保护 %08X","上次保護 %08X","Last %08X"),(unsigned)bv.d.last_safety);
    }else val(0,status_known()?GREEN:SUB,"%s",status_known()?BQ_TX("未触发保护","未觸發保護","No protection active"):BQ_TX("保护状态待更新","保護狀態待更新","Checking BMS"));
    uint32_t op=bv.d.op;
    if(have(OP))val(1,INK,BQ_TX("充电%s   放电%s","充電%s   放電%s","IN %s   OUT %s"),op&4?BQ_TX("导通","導通","On"):BQ_TX("关闭","關閉","Off"),op&2?BQ_TX("导通","導通","On"):BQ_TX("关闭","關閉","Off"));
    else val(1,SUB,"--");
    if(have(ALERT)&&have(PF_ALERT)){
        bool alert=bv.d.alert||bv.d.pf_alert;
        val(2,alert?AMBER:INK,"%s",alert?BQ_TX("有","有","Yes"):BQ_TX("无","無","No"));
    }else val(2,SUB,"--");
    if(have(PF)&&bv.d.pf)val(3,DANGER,"%08X",(unsigned)bv.d.pf);
    else if(have(OP)&&(op&BQ_BIT(12)))val(3,DANGER,BQ_TX("有","有","Yes"));
    else val(3,INK,"%s",have(PF)?BQ_TX("无","無","No"):"--");
    for(int i=0;i<2;i++){
        val(4+i,INK,"%s",!have(CHARGING)?"--":(bv.d.charging&BQ_BIT(13-i))?BQ_TX("是","是","Yes"):BQ_TX("否","否","No"));
        val(6+i,INK,"%s",!have(OP)?"--":(op&BQ_BIT(3+i))?BQ_TX("导通","導通","On"):BQ_TX("关闭","關閉","Off"));
    }
    val(8,SUB,"%s",!have(MFG)?BQ_TX("寿命记录待更新","壽命記錄待更新","Checking lifetime"):lifetime()?BQ_TX("寿命记录已开启","壽命記錄已開啟","Lifetime log on"):BQ_TX("寿命记录未开启","壽命記錄未開啟","Lifetime log off"));
    for(int i=0;i<8;i++){
        if(lifetime()&&have(i<6?COUNTS:HEAT_COUNTS))val(9+i,INK,"%u",bv.d.events[i]);
        else val(9+i,SUB,"--");
    }
}
#undef BQ_TX
#ifdef SOLIS_SERVICES
void bq_view_dispatch(void){
    // I2C2 and cache callbacks only mark changes. Never pass a timer pointer
    // to a producer: a click can close or replace the view in this same turn.
    if(bv.timer && bq_view_changed())lv_timer_ready(bv.timer);
}
#endif
static void bq_refresh(lv_timer_t *timer);
static void bq_render(enum bq_view_page page){
    bq_view_select(page);
    bv.page=page;
#ifdef SOLIS_SERVICES
    uint32_t start=gui_clock();
#endif
    lv_obj_clean(bv.root);
#ifdef SOLIS_SERVICES
    gui_cost(GUI_BQ_DELETE,start);
    start=gui_clock();
#endif
    solis_back(bv.root,bq_go,0,0,48,42);
    bv.count=bq_count();
    if(page==BQ_NOW)build_now();
    else if(page==BQ_CELLS)build_cells();
    else if(page==BQ_ARCHIVE)build_archive();
    else build_protection();
#ifdef SOLIS_SERVICES
    gui_cost(GUI_BQ_BUILD,start);
#endif
    bq_refresh(NULL);
}
static void close_bq(void){
    bq_view_select(BQ_CLOSED);
    if(bv.timer)lv_timer_del(bv.timer);
    lv_scr_load(home);
#ifdef SOLIS_SERVICES
    uint32_t start=gui_clock();
#endif
    lv_obj_del(bv.root);
#ifdef SOLIS_SERVICES
    gui_cost(GUI_BQ_DELETE,start);
#endif
    memset(&bv,0,sizeof bv);
    lv_obj_invalidate(home);
}
static void bq_refresh(lv_timer_t *timer){
    if(timer&&!bq_online()){
        close_bq();offline_hint();return;
    }
    if(timer&&bv.count!=bq_count()&&(bv.page==BQ_NOW||bv.page==BQ_CELLS)){
        bq_render(bv.page);return;
    }
#ifdef SOLIS_SERVICES
    // The ordinary timer still catches disconnects and expired values
    // while writes or configuration suspend telemetry.
    uint32_t start=gui_clock();
#endif
    bq_view_copy(&bv.d);
    if(bv.page==BQ_NOW)update_now();
    if(bv.page==BQ_NOW||bv.page==BQ_CELLS)update_cells();
    else if(bv.page==BQ_ARCHIVE)update_archive();
    else update_protection();
#ifdef SOLIS_SERVICES
    gui_cost(GUI_BQ_UPDATE,start);
#endif
}
static void bq_go(lv_event_t *e){
    enum bq_view_page target=(uintptr_t)lv_event_get_user_data(e);
    if(!target){
        if(bv.page==BQ_NOW || (bv.page==BQ_PROTECTION && bv.parent==BQ_CLOSED)){close_bq();return;}
        target=bv.page==BQ_PROTECTION?bv.parent:BQ_NOW;
    }
    if(target==BQ_PROTECTION)bv.parent=bv.page;
    bq_render(target);
}
#if BMS_LINK
static bms_id detail_id;
// Home and battery details share one status read. Release the settings queue
// before leaving these screens, and never carry a result across packs.
static struct {
    bms_id id;
    uint8_t cells,flags;
    bool pending;
    uint32_t request,updated;
} la_detail;
static void la_clear_status(void){
    if(!la_detail.cells)return;
    if(la_detail.pending)bt_la_cancel();
    memset(&la_detail,0,sizeof la_detail);
}
static void la_leave_home(lv_event_t *e){
    (void)e;
    if(!bv.root)la_clear_status();
}
static void bt_close_detail(void){
    la_clear_status();
    close_bq();
}
static void bt_back(lv_event_t *e){(void)e;bt_close_detail();}
static unsigned la_display_status(const bms_info *s){
    uint32_t now=lv_tick_get();
    if(la_detail.cells!=s->cells || memcmp(&la_detail.id,&s->id,sizeof s->id)){
        la_clear_status();
        la_detail.id=s->id;la_detail.cells=s->cells;
        la_detail.request=now-1500;
    }
    if(la_detail.pending){
        uint8_t data[32];
        unsigned result=bt_la_result(data);
        if(result!=LA_PENDING){
            la_detail.pending=false;
            la_detail.flags=result==LA_OK?la_status(data,s->cells):0;
            la_detail.updated=now;
        }
    }else if(now-la_detail.request>=1500){
        la_detail.pending=bt_la_start(&s->id,LA_STATE,LA_READ,0,0,NULL);
        la_detail.request=now;
    }
    return now-la_detail.updated<=3000?la_detail.flags:0;
}
static bool la_balancing(unsigned flags){
    return (flags&LA_STATUS_VALID) && !(flags&LA_BALANCE_OFF);
}
static void bt_activity(const bms_info *s){
    val(27,s->ma?ACCENT:SUB,"%s",s->ma>0?solis_tr("充电中","充電中","Charging"):
        s->ma<0?solis_tr("放电中","放電中","Discharging"):solis_tr("静置中","靜置中","Idle"));
    val(28,INK,"%.2f W",s->mv*(double)abs(s->ma)/1000000.);
}
static void bt_operating(const bms_info *s){
    bt_activity(s);
    unsigned flags=la_display_status(s);
    for(int i=0;i<4;i++){
        bool on=flags&(1u<<i);
        val(21+i,on?GREEN:SUB,"%s",!flags?"--":on?solis_tr("开启","開啟","On"):solis_tr("关闭","關閉","Off"));
    }
    bool balancing=la_balancing(flags);
    val(25,balancing?GREEN:SUB,"%s",!flags?"--":balancing?solis_tr("均衡中","均衡中","Balancing"):solis_tr("关闭","關閉","Off"));
    const char *chem[]={solis_tr("磷酸铁锂","磷酸鐵鋰","LiFePO4"),solis_tr("三元锂","三元鋰","NMC"),
                        solis_tr("钛酸锂","鈦酸鋰","LTO"),solis_tr("钠离子","鈉離子","Na-ion")};
    val(26,SUB,"%s",flags?chem[(flags>>5)&3]:"--");
}
static void ant_operating(const bms_info *s){
    bt_activity(s);
    unsigned soh=s->aux[0]>>8,mode=(s->aux[0]>>4)&15;
    for(int i=0;i<2;i++){
        unsigned state=(s->aux[0]>>(i*2))&3;
        val(21+i,state==1?GREEN:SUB,"%s",state==1?solis_tr("开启","開啟","On"):
            state==0?solis_tr("关闭","關閉","Off"):"--");
        int t=(int8_t)(s->aux[1]>>(8-i*8));
        if(t==-128)val(19+i,SUB,"--");else val(19+i,INK,"%d°C",t);
    }
    if(soh<=100)val(23,INK,"%u%%",soh);else val(23,SUB,"--");
    unsigned sum=0;
    for(unsigned i=0;i<s->cells;i++)sum+=s->cell[i];
    val(24,INK,"%u mV",(sum+s->cells/2)/s->cells);
    val(25,mode==4?GREEN:SUB,"%s",mode==4?solis_tr("自动","自動","Auto"):
        mode==2?solis_tr("充电均衡","充電均衡","Charge"):
        mode==3?solis_tr("过温","過溫","Hot"):!mode?solis_tr("关闭","關閉","Off"):"--");
}
static void bt_temperature(int i,unsigned raw){
    if(raw>=1800 && raw<=4200)val(i,INK,"%.1f°C",(raw-2731)/10.);
    else val(i,SUB,"--");
}
static void bt_update(const bms_info *s){
    val(0,INK,"%u%%",s->soc);
    val(1,INK,"%u.%03u V",s->mv/1000,s->mv%1000);
    val(2,INK,"%.2f A",s->ma/1000.);
    val(3,INK,"%u mAh",(unsigned)s->left);
    if(s->full && s->full!=UINT16_MAX)val(4,INK,"%u mAh",10u*s->full);
    else val(4,SUB,"--");
    block(bv.progress,15,434*s->soc/100,WATER);
    int lo=65535,hi=0;
    for(int i=0;i<s->cells;i++){
        lo=LV_MIN(lo,s->cell[i]);hi=LV_MAX(hi,s->cell[i]);
    }
    val(5,INK,"%d mV",hi-lo);
    for(int i=0;i<s->cells;i++){
        int v=s->cell[i],role=lo==hi?INK:v==hi?GREEN:v==lo&&!meter_style()?DANGER:INK;
        val(6+i,role,"%d mV",v);
        val(12+i,SUB,"+%d mV",v-lo);
    }
    bt_temperature(18,s->temperature);
    if(s->id.brand==BMS_ANT)ant_operating(s);
    else if(s->id.brand==3){
        bt_operating(s);bt_temperature(19,s->aux[1]);bt_temperature(20,s->aux[0]);
    }else{
        if(s->aux[0]<=100)val(19,INK,"%u%%",s->aux[0]);else val(19,SUB,"--");
        if(s->aux[1]!=UINT16_MAX)val(20,INK,"%u",s->aux[1]);else val(20,SUB,"--");
    }
}
static void bt_refresh(lv_timer_t *timer){
    (void)timer;
    bms_info s;bt_copy(&s);
    if(s.state!=BMS_LIVE || memcmp(&s.id,&detail_id,sizeof detail_id) || s.cells!=bv.count){
        bt_close_detail();offline_hint();return;
    }
    bt_update(&s);
}
static void bt_details(const bms_info *s){
    detail_id=s->id;
    bv.count=s->cells;
    bool ant=s->id.brand==BMS_ANT,extended=ant || s->id.brand==3;
    lv_obj_t *p=bv.root=box(NULL,0,0,480,320,0,PAPER);
    solis_back(p,bt_back,0,0,48,42);
    caption(p,48,10,160,16,INK,solis_tr("电池详情","電池詳情","Battery details"),0);
    char name[48];
    snprintf(name,sizeof name,"%s  %05u   %uS",ant?solis_tr("蚂蚁","螞蟻","ANT"):s->id.brand==3?solis_tr("锂安","鋰安","LiAn"):"BQ40Z80",bt_suffix(s->id),s->cells);
    caption(p,209,10,250,16,ACCENT,name,2);
    p=box(bv.root,8,42,464,extended?77:99,13,PANEL);
    if(extended){
        if(!ant)field(26,bv.root,197,11,106,14,1);
        field(0,p,15,7,68,20,0);field(1,p,87,7,125,20,1);
        field(2,p,214,7,117,20,1);field(28,p,331,7,118,20,2);
        box(p,15,35,434,4,2,INSET);bv.progress=box(p,15,35,1,4,2,WATER);
    }else{
        field(0,p,15,9,100,20,0);field(1,p,120,9,190,20,1);field(2,p,310,9,139,20,2);
        box(p,15,43,434,7,4,INSET);bv.progress=box(p,15,43,1,7,4,WATER);
    }
    int cy=extended?49:66;
    caption(p,15,cy,80,14,SUB,solis_tr("剩余容量","剩餘容量","Remaining"),0);
    field(3,p,93,cy-2,119,-16,2);
    box(p,231,cy-4,1,23,0,LINE);
    caption(p,250,cy,76,14,SUB,solis_tr("满充容量","滿充容量","Full"),0);
    field(4,p,326,cy-2,123,-16,2);
    if(extended){
        p=box(bv.root,8,124,464,54,12,PANEL);
        const char *labels[]={ant?solis_tr("充电回路","充電迴路","Charge MOS"):solis_tr("充电开关","充電開關","Charge SW"),ant?solis_tr("放电回路","放電迴路","Disch. MOS"):solis_tr("放电开关","放電開關","Disch. SW"),
                              ant?solis_tr("均衡模式","均衡模式","Balance"):solis_tr("均衡状态","均衡狀態","Balance"),solis_tr("运行状态","運行狀態","Activity")};
        for(int i=0;i<4;i++){
            if(i)box(p,116*i,10,1,34,0,LINE);
            caption(p,116*i+2,5,112,14,SUB,labels[i],1);
            field(i<2?21+i:i==2?25:27,p,116*i+2,27,112,16,1);
        }
    }
    int top=extended?183:148;
    p=box(bv.root,8,top,264,313-top,13,PANEL);
    caption(p,13,extended?5:10,90,16,INK,solis_tr("电芯电压","電芯電壓","Cells"),0);
    caption(p,106,extended?6:12,60,14,SUB,solis_tr("压差","壓差","Spread"),2);
    field(5,p,168,extended?5:11,82,-16,2);
    box(p,13,extended?28:37,238,1,0,LINE);
    int pitch=(extended?100:120)/bv.count;
    for(int i=0;i<bv.count;i++){
        int y=(extended?29:40)+i*pitch+(pitch-18)/2;
        snprintf(name,sizeof name,meter_style()?"#%d":"C%d",i+1);
        caption(p,13,y,34,14,SUB,name,0);
        field(6+i,p,48,y,94,-16,2);field(12+i,p,150,y,100,-14,2);
    }
    if(extended){
        p=box(bv.root,279,top,193,130,13,PANEL);
        const char *rows[]={solis_tr("充电回路","充電迴路","Charge"),solis_tr("放电回路","放電迴路","Discharge"),
                            "MOS", "T1", "T2"};
        if(ant){
            rows[0]=solis_tr("健康度","健康度","Health");
            rows[1]=solis_tr("平均电压","平均電壓","Cell avg");
            rows[2]=solis_tr("均衡温度","均衡溫度","Balancer");
            rows[4]="MOS";
        }
        const int idx[]={23,24,20,18,19};
        for(int i=0;i<5;i++){
            int y=6+i*24+(i>=2?4:0);
            caption(p,13,y,87,14,SUB,rows[i],0);
            field(idx[i],p,100,y-1,80,!ant && i<2?16:-16,2);
        }
        box(p,13,52,167,1,0,LINE);
    }else{
        p=box(bv.root,279,148,193,165,13,PANEL);
        caption(p,13,10,170,16,INK,solis_tr("电池状态","電池狀態","Battery status"),0);
        box(p,13,37,167,1,0,LINE);
        const char *labs[]={solis_tr("温度","溫度","Temp"),
                            solis_tr("健康度","健康度","Health"),
                            solis_tr("循环次数","循環次數","Cycles")};
        for(int i=0;i<3;i++){
            caption(p,13,54+i*37,80,14,SUB,labs[i],0);
            field(18+i,p,92,53+i*37,88,-16,2);
        }
    }
    bt_update(s);lv_scr_load(bv.root);
    bv.timer=lv_timer_create(bt_refresh,300,NULL);
}
#endif
static void open_bq_page(enum bq_view_page first){
    if(bv.root)return;
#if BMS_LINK
    if(bt_mode()){
        bms_info s;bt_copy(&s);
        if(s.state!=BMS_LIVE){offline_hint();return;}
        if(note)lv_obj_del(note);
        bt_details(&s);return;
    }
#endif
    if(!bq_online()){offline_hint();return;}
    if(note)lv_obj_del(note);
    bv.root=lv_obj_create(NULL);
    lv_obj_remove_style_all(bv.root);
    lv_obj_set_style_bg_color(bv.root,sol(PAPER),0);
    lv_obj_set_style_bg_opa(bv.root,255,0);
    lv_obj_clear_flag(bv.root,LV_OBJ_FLAG_SCROLLABLE);
#ifndef SOLIS_SERVICES
    bq40z80_request_cells();
#endif
    bv.parent=BQ_CLOSED;
    bq_render(first);
    lv_scr_load(bv.root);
    bv.timer=lv_timer_create(bq_refresh,300,NULL);
}

static void open_bq(lv_event_t *e){(void)e;open_bq_page(BQ_NOW);}
