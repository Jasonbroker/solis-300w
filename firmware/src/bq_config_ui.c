/* Settings owns the entry pane. Only one full-screen BQ view exists at a
 * time. The editor owns its draft, never the I2C task's readback cache. */
#include "solis.h"
#include "bms_link.h"
#include "bq_config_ui.h"
#include "bq_config.h"
#include "bq40z80.h"
#include "sys_config.h"
#include "language.h"
#include "bq_settings_font.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef SOLIS_PANEL
#include "power_api.h"
#endif
#ifdef SOLIS_SERVICES
#define CONFIG_COMMAND(action,legacy) power_execute(GAUGE,CONFIG_##action,0,0)
#define CONFIG_WRITE(id,value) power_config_write(id,value)
#else
#define CONFIG_COMMAND(action,legacy) bq_config_##legacy()
#define CONFIG_WRITE(id,value) bq_config_request_write(id,value)
#endif
#define TR solis_tr
#define LEN(a) (sizeof(a)/sizeof((a)[0]))
#define P(id) BQCFG_P_##id
#define NONE BQCFG_P_NUM

typedef struct {
    const char *unit;
    uint8_t decimals;
    float step, min, max;
    bool scaled;
    const char *zh,*tw,*en;
} field_t;

#define FIELD(id,get,...) [P(id)]={__VA_ARGS__},
static const field_t fields[BQCFG_P_NUM]={
#include "bq_fields.inc"
};
#undef FIELD

static float cached(int p){
    switch(p){
#define FIELD(id,get,...) case P(id):return bq_config_get_##get;
#include "bq_fields.inc"
#undef FIELD
    default:return NAN;
    }
}

typedef enum { PACK, REQUEST, PROTECTION, BALANCE, CAL, MAINT, GROUPS } group_t;
typedef enum { MENU, LIST, EDIT, REVIEW, WRITING, RESULT, PASSWORD, RESET_BQ, LIAN } bq_ui_view_t;
typedef enum { VOLT, CURRENT, TEMP, SHORT_CIRCUIT } protection_t;
typedef enum { NO_RESULT, VERIFIED, REJECTED, FAILED, MISMATCH, LOST, STALE, TIMEOUT } result_t;
static struct {
    lv_obj_t *settings,*pane,*screen;
    lv_timer_t *timer;
    bq_ui_view_t view;
    group_t group;
    int tab,sub,p;
    bool online,loaded,live,resetting,replace,busy,detecting,refresh_menu;
    bqcfg_status_t status;
    uint8_t opened,written,live_seq,scale;
    uint32_t start;
    result_t result;
    float before,target,actual;
    char text[16],password[9];
    lv_obj_t *number,*hint,*next;
} ui;

static void render(bq_ui_view_t view);
static void back(lv_event_t *e);
static void open_field(lv_event_t *e);
static void unlock(lv_event_t *e);
static void refresh_live(void);
static void poll(lv_timer_t *t);

static int arg(lv_event_t *e){return (int)(intptr_t)lv_event_get_user_data(e)-1;}
static bool online(void){
    return g_sys_config.bq_connected && !g_bq_detect_req && bq40z80_is_online();
}
static bool available(void){
    return online() && ui.loaded && bq_config_get_status()==BQCFG_ST_READY &&
           bq_config_get_open_seq()==ui.opened;
}
static bool calibration(int p){return p>=P(CAL_CURRENT) && p<=P(CAL_PACKV);}
static const char *field_name(int p){
    const field_t *f=&fields[p];
    return TR(f->zh,f->tw,f->en);
}
static const char *title(int g){
    switch(g){
    case PACK:return TR("电池参数","電池參數","Battery");
    case REQUEST:return TR("充电请求","充電請求","Charge");
    case PROTECTION:return TR("保护设置","保護設定","Protection");
    case BALANCE:return TR("电芯均衡","電芯均衡","Balance");
    case CAL:return TR("校准与增益","校準與增益","Calibration");
    default:return TR("维护","維護","Service");
    }
}
static const lv_font_t *font(int n){
    switch(n){
    case 14:return &cfg14_font;
    case 16:return &cfg16_font;
    case 20:return &cfg20_font;
    case 24:return &lv_font_montserrat_24;
    case 36:return &lv_font_montserrat_36;
    default:return &lv_font_montserrat_16;
    }
}
static lv_obj_t *box(lv_obj_t *parent,int x,int y,int w,int h,int bg){
    lv_obj_t *o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_radius(o,h>16?solis_controls()->config_radius:0,0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(o,sol(bg),0);
    return o;
}
static lv_obj_t *button(lv_obj_t *parent,int x,int y,int w,int h,int bg,lv_event_cb_t cb,int id){
    lv_obj_t *o=box(parent,x,y,w,h,bg);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(o,sol(LINE),LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(o,sol(SOFT),LV_STATE_DISABLED);
    // Keep parameter 0 distinguishable from a missing event binding.
    lv_obj_add_event_cb(o,cb,LV_EVENT_CLICKED,(void*)(intptr_t)(id+1));
    return o;
}
static lv_obj_t *label(lv_obj_t *parent,const char *s,int size,int role,lv_align_t align,int x,int y){
    lv_obj_t *o=lv_label_create(parent);
    lv_obj_set_style_text_font(o,font(size),0);
    lv_obj_set_style_text_color(o,sol(role),0);
    lv_label_set_text(o,s);
    lv_obj_align(o,align,x,y);
    return o;
}
static lv_obj_t *key(lv_obj_t *parent,int x,int y,int w,int h,const char *s,int size,
                     int bg,int fg,lv_event_cb_t cb,int id){
    lv_obj_t *b=button(parent,x,y,w,h,bg,cb,id);
    label(b,s,size,fg,LV_ALIGN_CENTER,0,0);
    return b;
}
static void enable(lv_obj_t *o,bool yes){
    if(yes)lv_obj_clear_state(o,LV_STATE_DISABLED);
    else lv_obj_add_state(o,LV_STATE_DISABLED);
    lv_obj_set_style_text_color(lv_obj_get_child(o,0),sol(yes?WHITE:SUB),0);
}
#ifdef SOLIS_PANEL
#include "ui/bq_guide.inc"
#endif
static void header(const char *name,bool with_back){
    if(with_back)solis_back(ui.screen,back,0,0,50,48);
    label(ui.screen,name,language_get()==LANG_EN?16:20,INK,LV_ALIGN_LEFT_MID,with_back?53:14,-136);
    if(!ui.online || ui.view==PASSWORD || ui.view==WRITING || ui.view==RESULT)return;
#ifdef SOLIS_PANEL
    if(ui.view==LIST || ui.view==EDIT)
        key(ui.screen,301,3,76,42,TR("说明","說明","Guide"),16,SOFT,ACCENT,guide_open,0);
#endif
    bool ready=available();
#ifdef SOLIS_PANEL
    if(ui.view==LIST && !ready){
        bool busy=ui.busy || ui.status==BQCFG_ST_UNLOCKING;
        lv_obj_t *get=key(ui.screen,383,3,90,42,busy?TR("读取中","讀取中","Reading"):
            ui.status==BQCFG_ST_WR_FAIL?TR("重读","重讀","Refresh"):TR("解锁","解鎖","Unlock"),
            16,ACTION,WHITE,unlock,0);
        enable(get,!busy);
        return;
    }
#endif
    label(ui.screen,ready?TR("已解锁","已解鎖","Unlocked"):TR("只读","唯讀","Read only"),
          16,ready?GREEN:SUB,LV_ALIGN_RIGHT_MID,-12,-136);
}
static void number_text(char *buf,size_t len,int p,float v){
    if(!isfinite(v)){snprintf(buf,len,"--");return;}
    if(p==P(BAL_CFG))snprintf(buf,len,"0x%02X",(unsigned)v&255);
    else if(p==P(TS2_MODE))snprintf(buf,len,"%s",v?"FET":TR("内部","內部","Internal"));
    else snprintf(buf,len,"%.*f",fields[p].decimals,(double)v);
}
static void value_text(char *buf,size_t len,int p,float v){
    char value[24];
    number_text(value,sizeof value,p,v);
    snprintf(buf,len,"%s%s%s",value,*fields[p].unit?" ":"",fields[p].unit);
}
static void show_value(lv_obj_t *o,int p,float v,int w,int y,bool center,int role){
#ifdef SOLIS_PANEL
    if(w>=200 && !isfinite(v) && ui.view==LIST && !available() && !calibration(p) && p!=P(BAL_SLPT)){
        const char *hint=ui.busy || ui.status==BQCFG_ST_UNLOCKING?TR("读取中","讀取中","Reading"):
            ui.status==BQCFG_ST_WR_FAIL?TR("重新读取","重新讀取","Refresh"):TR("解锁查看","解鎖查看","Unlock to view");
        label(o,hint,16,ACCENT,LV_ALIGN_LEFT_MID,13,y);
        return;
    }
#endif
    char text[24];
    number_text(text,sizeof text,p,v);
    const char *unit=fields[p].unit;
    int uw=*unit?lv_txt_get_width(unit,strlen(unit),font(14),0,LV_TEXT_FLAG_NONE)+5:0;
    int n=p==P(TS2_MODE)?20:24;
    while(n>14 && lv_txt_get_width(text,strlen(text),font(n),0,LV_TEXT_FLAG_NONE)+uw>w-10)
        n=n==24?20:n==20?16:14;
    int nw=lv_txt_get_width(text,strlen(text),font(n),0,LV_TEXT_FLAG_NONE);
    int x=center?(w-uw-nw)/2:13;
    label(o,text,n,role,LV_ALIGN_LEFT_MID,x,y);
    if(uw)label(o,unit,14,role==INK?SUB:role,LV_ALIGN_LEFT_MID,x+nw+5,y+2);
}

static void connect_cb(lv_event_t *e){
    bool on=lv_obj_has_state(lv_event_get_target(e),LV_STATE_CHECKED);
    if(on==!!g_sys_config.bq_connected)return;
    if(!on)CONFIG_COMMAND(CLOSE,request_close);
    g_sys_config.bq_connected=on;
    sys_config_save();
    g_bq_detect_req=on?1:2;
    ui.loaded=ui.online=ui.live=false;
    // Let the switch finish dispatching VALUE_CHANGED before rebuilding its parent.
    ui.refresh_menu=true;
}
static void category(lv_event_t *e){
    if(!online())return;
    ui.group=arg(e);
    ui.tab=ui.sub=0;
    if(ui.group==CAL)refresh_live();
    render(LIST);
}
#if BMS_LINK
#include "bms_menu.inc"
#endif
static void menu(void){
    lv_obj_t *p=ui.pane;
    bool connected=g_sys_config.bq_connected,ready=available();
    ui.detecting=g_bq_detect_req!=0;
    ui.busy=bq_config_df_busy();
    ui.refresh_menu=false;
#if BMS_LINK
    if(bt_mode()){mode_bar(p);wireless_menu(p);return;}
#endif
    const char *state=!connected?TR("未启用","未啟用","Off"):
        g_bq_detect_req?TR("检测中","檢測中","Checking"):
        !ui.online?TR("离线","離線","Offline"):TR("在线","在線","Online");
    lv_obj_t *bar=box(p,0,BMS_LINK?45:0,334,BMS_LINK?44:53,PANEL);
#if BMS_LINK
    mode_bar(p);
#endif
    label(bar,TR("BQ 自动连接","BQ 自動連線","Auto BQ"),20,INK,LV_ALIGN_LEFT_MID,12,0);
    label(bar,state,16,ui.online?GREEN:SUB,LV_ALIGN_RIGHT_MID,-82,0);
    lv_obj_t *sw=solis_switch(bar);
    lv_obj_set_size(sw,54,31);
    lv_obj_set_ext_click_area(sw,7);
    lv_obj_align(sw,LV_ALIGN_RIGHT_MID,-11,0);
    if(connected)lv_obj_add_state(sw,LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw,connect_cb,LV_EVENT_VALUE_CHANGED,NULL);

    const char *s=TR("只读","唯讀","Read only");
    if(!ui.online)s=TR("未连接","未連線","Not connected");
    else if(ui.status==BQCFG_ST_UNLOCK_FAIL)s=TR("解锁失败","解鎖失敗","Unlock failed");
    else if(ui.status==BQCFG_ST_UNLOCKING)s=TR("正在解锁","正在解鎖","Unlocking");
    else if(ready)s=TR("已解锁","已解鎖","Unlocked");
    else if(ui.busy)s=TR("正在读取","正在讀取","Reading");
    label(p,s,16,ready?GREEN:SUB,LV_ALIGN_TOP_LEFT,11,BMS_LINK?100:68);
    bool reload=ready || ui.status==BQCFG_ST_WR_FAIL;
    lv_obj_t *access=key(p,208,BMS_LINK?92:59,126,BMS_LINK?36:40,reload?TR("重新读取","重新讀取","Refresh"):TR("解锁","解鎖","Unlock"),
                        16,ACTION,WHITE,unlock,0);
    enable(access,ui.online && !ui.busy && ui.status!=BQCFG_ST_UNLOCKING);
    const char *icons[]={LV_SYMBOL_BATTERY_FULL,LV_SYMBOL_CHARGE,LV_SYMBOL_WARNING,
                         LV_SYMBOL_LIST,LV_SYMBOL_SETTINGS,LV_SYMBOL_REFRESH};
    for(int i=0;i<GROUPS;i++){
        lv_obj_t *b=button(p,(i%2)*170,BMS_LINK?133+(i/2)*58:105+(i/2)*68,164,BMS_LINK?53:62,PANEL,category,i);
        label(b,icons[i],16,ui.online?ACCENT:SUB,LV_ALIGN_LEFT_MID,11,0);
        label(b,title(i),16,ui.online?INK:SUB,LV_ALIGN_LEFT_MID,39,0);
        label(b,LV_SYMBOL_RIGHT,14,SUB,LV_ALIGN_RIGHT_MID,-10,0);
        if(!ui.online)lv_obj_add_state(b,LV_STATE_DISABLED);
    }
}

static void refresh_live(void){
    ui.live=false;
    ui.live_seq=bq_config_get_live_seq();
    if(online())CONFIG_COMMAND(LIVE,request_live_read);
}
static void tab_cb(lv_event_t *e){
    int id=arg(e);
    if(id>=10)ui.sub=id-10;
    else{ui.tab=id;ui.sub=0;}
    if(ui.group==CAL && ui.tab==0)refresh_live();
    render(LIST);
}
static void tabs(const char **names,int count,bool sub){
    int width=464/count;
    for(int i=0;i<count;i++){
        bool active=i==(sub?ui.sub:ui.tab);
        key(ui.screen,10+i*width,sub?96:50,width-4,42,names[i],16,
            active?(sub?PANEL:ACTION):SOFT,active?(sub?ACCENT:WHITE):INK,tab_cb,i+(sub?10:0));
    }
}
static float current(int id){
#ifdef SOLIS_PANEL
    if(profile_field(id) && !power_charge_table(NULL))return NAN;
#endif
    if(calibration(id)){
        if(!ui.live)return NAN;
        float v=cached(id);
        return v==0 && id!=P(CAL_CURRENT)?NAN:v;
    }
    return available()?cached(id):NAN;
}
static void tiles(const uint8_t *ids,int count,int top){
    int h=(316-top)/((count+1)/2);
    for(int i=0;i<count;i++){
        int id=ids[i];
        lv_obj_t *o=button(ui.screen,10+(i%2)*233,top+(i/2)*h,227,h-6,PANEL,open_field,id);
        label(o,field_name(id),16,SUB,LV_ALIGN_LEFT_MID,13,-17);
        label(o,id==P(BAL_SLPT)?TR("只读","唯讀","Read only"):LV_SYMBOL_RIGHT,14,SUB,LV_ALIGN_RIGHT_MID,-13,-17);
        if(id==P(BAL_SLPT))lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);
        show_value(o,id,current(id),227,13,false,INK);
    }
}
static void matrix(const char **names,const char **rows,const uint8_t *ids,int n,int cols,int tail){
    int top=ui.tab==CURRENT?142:94;
    int h=(315-top-32-(tail==NONE?0:49))/n;
    int w=369/cols;
    for(int j=0;j<=cols;j++){
        int x=j?105+(j-1)*w+(w-5)/2:54;
        label(ui.screen,names[j],14,SUB,LV_ALIGN_CENTER,x-240,top+14-160);
    }
    for(int i=0;i<n;i++){
        int y=top+32+h*i;
        label(ui.screen,rows[i],16,INK,LV_ALIGN_CENTER,54-240,y+(h-5)/2-160);
        for(int j=0;j<cols;j++){
            int id=ids[i*cols+j];
            lv_obj_t *o=button(ui.screen,105+w*j,y,w-5,h-5,PANEL,open_field,id);
            show_value(o,id,current(id),w-5,0,true,INK);
        }
    }
    if(tail!=NONE){
        lv_obj_t *o=button(ui.screen,10,266,460,44,PANEL,open_field,tail);
        label(o,field_name(tail),16,SUB,LV_ALIGN_LEFT_MID,14,0);
        char buf[28];value_text(buf,sizeof buf,tail,current(tail));
        label(o,buf,20,INK,LV_ALIGN_RIGHT_MID,-14,0);
    }
}
static void protections(void){
    const char *top[]={TR("电压","電壓","Voltage"),TR("电流","電流","Current"),
                       TR("温度","溫度","Temp"),TR("短路","短路","Short")};
    tabs(top,4,false);
    const char *trip=TR("触发阈值","觸發閾值","Threshold"),*delay=TR("延时","延時","Delay");
    const char *charge=TR("充电","充電","Charge"),*discharge=TR("放电","放電","Discharge");
    if(ui.tab==VOLT){
        const char *cols[]={TR("保护项","保護項","Event"),trip,delay,TR("恢复电压","恢復電壓","Recovery")};
        const char *rows[]={TR("过压","過壓","Over"),TR("欠压","欠壓","Under")};
        const uint8_t ids[]={P(COV),P(COV_DLY),P(COV_REC),P(CUV),P(CUV_DLY),P(CUV_REC)};
        matrix(cols,rows,ids,2,3,P(OC_THR));
    }else if(ui.tab==TEMP){
        const char *cols[]={TR("过温保护","過溫保護","Overtemp"),trip,delay,TR("恢复温度","恢復溫度","Recovery")};
        const char *rows[]={charge,discharge,"MOS"};
        const uint8_t ids[]={P(OTC),P(OTC_DLY),P(OTC_REC),P(OTD),P(OTD_DLY),P(OTD_REC),
                             P(OTF),P(OTF_DLY),P(OTF_REC)};
        matrix(cols,rows,ids,3,3,NONE);
    }else if(ui.tab==SHORT_CIRCUIT){
        const char *cols[]={TR("短路保护","短路保護","Short"),trip,delay};
        const char *rows[]={charge,TR("放电 1","放電 1","Disch. 1"),TR("放电 2","放電 2","Disch. 2")};
        const uint8_t ids[]={P(SCC_MV),P(SCC_US),P(SCD1_MV),P(SCD1_US),P(SCD2_MV),P(SCD2_US)};
        matrix(cols,rows,ids,3,2,P(SCD_REC));
    }else{
        const char *modes[]={TR("充电过流","充電過流","Charge"),TR("放电过流","放電過流","Discharge"),
            TR("充电差值","充電差值","Chg diff"),TR("预充差值","預充差值","Pre diff")};
        tabs(modes,4,true);
        const char *cols[]={ui.sub<2?TR("保护项","保護項","Level"):TR("请求差值","請求差值","Request"),top[1],delay};
        const char *rows[]={ui.sub<2?TR("一级","一級","Level 1"):TR("触发","觸發","Trigger"),
                            ui.sub<2?TR("二级","二級","Level 2"):TR("恢复","恢復","Recovery")};
        static const uint8_t ids[][4]={
            {P(OCC1),P(OCC1_DLY),P(OCC2),P(OCC2_DLY)},
            {P(OCD1),P(OCD1_DLY),P(OCD2),P(OCD2_DLY)},
            {P(CHGC_THR),P(CHGC_DLY),P(CHGC_REC),P(CHGC_RD)},
            {P(PCHGC_THR),P(PCHGC_DLY),P(PCHGC_REC),P(PCHGC_RD)}};
#ifdef SOLIS_PANEL
        cols[0]=((const char*[]){"OCC","OCD","CHGC","PCHGC"})[ui.sub];
#endif
        matrix(cols,rows,ids[ui.sub],2,2,NONE);
    }
}
static void reset_prompt(lv_event_t *e){
    (void)e;
    if(available() && !bq_config_df_busy())render(RESET_BQ);
}
static void reset_do(lv_event_t *e){
    (void)e;
    if(ui.view!=RESET_BQ || !available() || bq_config_df_busy())return;
    ui.resetting=true;
    CONFIG_COMMAND(RESET,request_reset);
    bq_config_ui_close();
}
static void list(void){
    header(title(ui.group),true);
    static const uint8_t battery[]={P(DESIGN_CAP),P(CELL_CNT),P(DESIGN_VOLT),P(DESIGN_CWH),P(TERM_VOLT),P(QMAX)};
    static const uint8_t request[]={P(REQ_ALL),P(REQ_PRE),P(CHG_VOLT),P(T3_TEMP)};
    static const uint8_t balance[][4]={{P(BAL_CFG),P(BAL_DELTA),P(BAL_INTV),P(BAL_RSOC)},
        {P(BAL_T1),P(BAL_T26),P(BAL_T7),P(BAL_SLPT)}};
    static const uint8_t measure[]={P(CAL_CURRENT),P(CAL_CELLV),P(CAL_PACKV),P(TS2_MODE)};
    static const uint8_t gains[]={P(CC_GAIN),P(CAP_GAIN),P(CELL_GAIN),P(PACK_GAIN),P(CC_OFFSET),P(BOARD_OFFSET)};
    switch(ui.group){
    case PACK:tiles(battery,LEN(battery),50);break;
    case REQUEST:
#ifdef SOLIS_PANEL
        if(available() && !power_charge_table(NULL)){
            guide_note(box(ui.screen,10,50,460,71,PANEL),profile_reason(),AMBER);
            key(ui.screen,10,128,460,55,TR("请求表缺失，重新读取","請求表缺失，重新讀取","Read missing table again"),
                16,ACTION,WHITE,unlock,0);
            // The T3 setting is in a different (valid) block.
            tiles(request+3,1,191);
        }else{
            for(unsigned i=0;i<4;i++){
                int id=request[i];
                lv_obj_t *k=button(ui.screen,10+(i%2)*233,50+(i/2)*103,227,97,PANEL,open_field,id);
                const char *name=i?field_name(id):TR("九档最低正值","九檔最低正值","Min of nine");
                label(k,name,16,SUB,LV_ALIGN_LEFT_MID,13,-16);
                label(k,LV_SYMBOL_RIGHT,14,SUB,LV_ALIGN_RIGHT_MID,-13,-17);
                show_value(k,id,current(id),227,14,false,INK);
            }
            lv_obj_t *k=key(ui.screen,10,256,460,54,available()?TR("查看九档请求电流","查看九檔請求電流","View all nine requests"):
                TR("解锁查看九档请求电流","解鎖查看九檔請求電流","Unlock to view all nine requests"),
                16,SOFT,ACCENT,available()?profile_page:unlock,0);
            label(k,LV_SYMBOL_RIGHT,14,ACCENT,LV_ALIGN_RIGHT_MID,-13,0);
        }
#else
        tiles(request,LEN(request),50);
#endif
        break;
    case PROTECTION:protections();break;
    case BALANCE:{
        const char *names[]={TR("均衡条件","均衡條件","Conditions"),TR("时间参数","時間參數","Timing")};
        tabs(names,2,false);tiles(balance[ui.tab],4,98);break;
    }
    case CAL:{
        const char *names[]={TR("实测校准","實測校準","Calibration"),TR("增益与偏移","增益與偏移","Gains & offsets")};
        tabs(names,2,false);
        if(ui.tab)tiles(gains,LEN(gains),98);
        else tiles(measure,LEN(measure),98);
        break;
    }
    case MAINT:{
        lv_obj_t *o=button(ui.screen,10,50,460,82,PANEL,open_field,P(SCALE));
        label(o,TR("容量与电流倍率","容量與電流倍率","Capacity / current scale"),16,INK,LV_ALIGN_LEFT_MID,15,0);
        char text[24];value_text(text,sizeof text,P(SCALE),current(P(SCALE)));
        label(o,text,20,ACCENT,LV_ALIGN_RIGHT_MID,-16,0);
        key(ui.screen,10,139,460,82,available()?TR("重新读取参数","重新讀取參數","Refresh settings"):
            TR("解锁写入","解鎖寫入","Unlock"),20,PANEL,INK,unlock,0);
        o=key(ui.screen,10,228,460,82,TR("复位保护板","復位保護板","Reset BQ"),20,PANEL,DANGER,reset_prompt,0);
        if(!available())lv_obj_add_state(o,LV_STATE_DISABLED);
        break;
    }
    default:break;
    }
}
#include "bq_editor.inc"

static void password_key(lv_event_t *e){
    int k=arg(e);
    size_t n=strlen(ui.password);
    if(k==CLEAR)n=0;
    else if(k==ERASE){if(n)n--;}
    else if(n<8 && k<=9)ui.password[n++]=(char)('0'+k);
    ui.password[n]=0;
    char mask[9]="********";
    if(n)mask[n]=0;
    lv_label_set_text(ui.number,mask);
}
static void password_ok(lv_event_t *e){
    (void)e;
    if(ui.view!=PASSWORD || !online() || bq_config_df_busy())return;
    if(*ui.password && !bq_config_set_password(ui.password,(uint8_t)strlen(ui.password)))return;
    memset(ui.password,0,sizeof ui.password);
    ui.loaded=false;
    ui.opened=bq_config_get_open_seq();
    CONFIG_COMMAND(OPEN,request_open);
    render(MENU);
}
static void password(void){
    header(TR("解锁 BQ","解鎖 BQ","Unlock BQ"),true);
    lv_obj_t *o=box(ui.screen,10,50,201,198,PANEL);
    label(o,TR("输入密码","輸入密碼","Password"),20,INK,LV_ALIGN_CENTER,0,-60);
    ui.number=label(o,"********",24,INK,LV_ALIGN_CENTER,0,-9);
    label(o,TR("留空使用已存密码","留空使用已存密碼","Blank uses saved key"),14,SUB,LV_ALIGN_CENTER,0,52);
    key(ui.screen,10,256,201,54,TR("解锁","解鎖","Unlock"),20,ACTION,WHITE,password_ok,0);
    keypad(password_key,CLEAR);
}
static void unlock(lv_event_t *e){
    (void)e;
    if(!online() || bq_config_df_busy())return;
    if(available() || bq_config_get_status()==BQCFG_ST_WR_FAIL){
        ui.loaded=false;
        ui.opened=bq_config_get_open_seq();
        CONFIG_COMMAND(PROBE,request_probe);
        render(MENU);
    }else{
        memset(ui.password,0,sizeof ui.password);
        render(PASSWORD);
    }
}
static void open_field(lv_event_t *e){
    int p=arg(e);
    if(ui.view!=LIST || !online() || p<0 || p>=NONE || !fields[p].unit || p==P(BAL_SLPT))return;
    if(!available()){unlock(NULL);return;}
    float v=current(p);
    if(!isfinite(v)){
        if(calibration(p))refresh_live();
        return;
    }
    ui.p=p;
    ui.before=ui.target=v;
    ui.replace=true;
    ui.scale=LV_MAX(1,bq_config_get_scale());
    make_choices(p);
    number_text(ui.text,sizeof ui.text,p,v);
    render(EDIT);
}
static void finish(result_t outcome){
    ui.result=outcome;
    render(RESULT);
}
static bool fresh(void){
    return available() && ui.scale==LV_MAX(1,bq_config_get_scale()) &&
        (!calibration(ui.p)||ui.live_seq==bq_config_get_live_seq()) &&
        same(ui.before,current(ui.p));
}
static void review_cb(lv_event_t *e){
    (void)e;
    if(ui.view!=EDIT || !modified())return;
    if(!fresh()){finish(STALE);return;}
    render(REVIEW);
}
static void submit(lv_event_t *e){
    (void)e;
    if(ui.view!=REVIEW || !modified())return;
    if(!fresh() || bq_config_df_busy()){finish(STALE);return;}
    ui.written=bq_config_get_wr_seq();
    ui.start=lv_tick_get();
    // The V7 ABI returns zero for an accepted request on both backends.
    if(CONFIG_WRITE(ui.p,ui.target)!=0){finish(REJECTED);return;}
    ui.loaded=false;
    render(WRITING);
}
static bool matches_readback(void){
    int p=ui.p;
#ifdef SOLIS_PANEL
    if(profile_field(p) && !power_charge_table(NULL))return false;
#endif
    if(p==P(REQ_ALL)){
        const int32_t all[]={bq_config_get_req_low(),bq_config_get_req_med(),bq_config_get_req_high(),
            bq_config_get_std_l_low(),bq_config_get_std_l_med(),bq_config_get_std_l_high(),
            bq_config_get_std_h_low(),bq_config_get_std_h_med(),bq_config_get_std_h_high()};
        for(unsigned i=0;i<LEN(all);i++)if(!same(all[i],ui.target))return false;
    }
    if(p==P(COV))for(int i=0;i<5;i++)if(!same(bq_config_get_cov_mv(i),ui.target))return false;
    // A calibration request contains a measurement, not the programmed gain.
    if(calibration(p))return true;
    return same(ui.actual,ui.target);
}
static void result_screen(void){
    bool pending=ui.view==WRITING,ok=ui.result==VERIFIED;
    const char *msg;
    if(pending)msg=ui.written==bq_config_get_wr_seq()?TR("正在写入","正在寫入","Writing"):
        TR("正在回读核对","正在讀回核對","Checking readback");
    else switch(ui.result){
    case VERIFIED:msg=calibration(ui.p)?TR("校准完成","校準完成","Calibration complete"):
                                  TR("回读一致","讀回一致","Readback matched");break;
    case REJECTED:msg=TR("请求未受理","請求未受理","Request rejected");break;
    case MISMATCH:msg=TR("回读不一致","讀回不一致","Readback mismatch");break;
    case STALE:msg=TR("数据已变更","資料已變更","Data changed");break;
    case LOST:msg=TR("连接已断开","連線已中斷","Disconnected");break;
    case TIMEOUT:msg=TR("结果未确认","結果未確認","Result unknown");break;
    default:msg=TR("写入未核实","寫入未核實","Write unverified");break;
    }
    header("BQ",!pending);
    lv_obj_t *o=box(ui.screen,10,50,460,pending?260:198,PANEL);
    label(o,msg,20,pending?INK:ok?GREEN:DANGER,LV_ALIGN_CENTER,0,-49);
    label(o,field_name(ui.p),16,SUB,LV_ALIGN_CENTER,0,-11);
    if(pending||ok)show_value(o,ui.p,ui.target,460,33,true,INK);
    else if(ui.result==MISMATCH && ui.p==P(REQ_ALL)){
        label(o,TR("未能核实全部 9 档","未能核實全部 9 檔","Not all nine levels matched"),16,INK,LV_ALIGN_CENTER,0,33);
    }else if(ui.result==MISMATCH){
        char a[28],b[28],s[112];
        value_text(a,sizeof a,ui.p,ui.target);value_text(b,sizeof b,ui.p,ui.actual);
        snprintf(s,sizeof s,"%s %s    %s %s",TR("目标","目標","Target"),a,TR("回读","讀回","Read"),b);
        label(o,s,14,INK,LV_ALIGN_CENTER,0,33);
    }else label(o,TR("请重新读取后核对","請重新讀取後核對","Refresh before making changes"),16,INK,LV_ALIGN_CENTER,0,33);
    if(!pending)key(ui.screen,10,256,460,54,TR("返回","返回","Back"),20,ACTION,WHITE,back,0);
}
static void reset_dialog(void){
    header(title(MAINT),true);
    lv_obj_t *o=box(ui.screen,10,50,460,198,PANEL);
    label(o,TR("复位 BQ 保护板","復位 BQ 保護板","Reset BQ"),20,DANGER,LV_ALIGN_CENTER,0,-24);
    label(o,TR("复位将中断连接并退出设置","復位將中斷連線並退出設定",
        "Reset disconnects BQ and closes settings"),16,INK,LV_ALIGN_CENTER,0,22);
    key(ui.screen,10,256,200,54,TR("取消","取消","Cancel"),20,PANEL,INK,back,0);
    key(ui.screen,217,256,253,54,TR("确认复位","確認復位","Reset"),20,WARN,WHITE,reset_do,0);
}
static void render(bq_ui_view_t v){
    ui.view=v;
    if(v==MENU){
        lv_obj_clean(ui.pane);
        menu();
        if(lv_scr_act()!=ui.settings)lv_scr_load(ui.settings);
        lv_obj_clean(ui.screen);
        return;
    }
    lv_obj_clean(ui.screen);
    switch(v){
    case LIST:list();break;
    case EDIT:editor();break;
    case REVIEW:render_review();break;
    case PASSWORD:password();break;
    case WRITING:case RESULT:result_screen();break;
    case RESET_BQ:reset_dialog();break;
    default:break;
    }
    if(lv_scr_act()!=ui.screen)lv_scr_load(ui.screen);
    lv_obj_invalidate(ui.screen);
}
static void back(lv_event_t *e){
    (void)e;
    switch(ui.view){
    case REVIEW:render(EDIT);return;
    case RESULT:
        if(!available()){render(MENU);return;}
        if(ui.group==CAL&&!ui.tab)refresh_live();
        render(LIST);return;
    case RESET_BQ:case EDIT:render(LIST);return;
    case PASSWORD:memset(ui.password,0,sizeof ui.password);break;
    case WRITING:return;
    default:break;
    }
    render(MENU);
}
static void poll(lv_timer_t *t){
    (void)t;
#if BMS_LINK
    if(ui.view==LIAN){la_poll();return;}
    if(ui.view==MENU && bt_mode()){
        bt_remember();
        bms_info info;
        bt_copy(&info);
        // Telemetry updates the home detail view only. Keep touch targets stable.
        if(ui.refresh_menu || info.state!=displayed.state || info.count!=displayed.count ||
           (searching && memcmp(info.peer,displayed.peer,sizeof info.peer)))render(MENU);
        return;
    }
#endif
    bool on=online();
    bqcfg_status_t st=bq_config_get_status();
    uint8_t opened=bq_config_get_open_seq();
    bool changed=st!=ui.status || ui.online!=on;
    bqcfg_status_t previous=ui.status;
    ui.status=st;
    if(ui.online!=on){
        ui.online=on;
        ui.loaded=ui.live=false;
        ui.opened=opened;
        if(on)CONFIG_COMMAND(PROBE,request_probe);
        else{
            memset(ui.password,0,sizeof ui.password);
            CONFIG_COMMAND(CLOSE,request_close);
            if(ui.view==WRITING || ui.view==EDIT || ui.view==REVIEW)finish(LOST);
            else render(MENU);
            return;
        }
    }
    if(ui.view==WRITING){
        // Sequence advances on failure too. WR_OK precedes the full re-read.
        bool done=bq_config_get_wr_seq()!=ui.written;
        if(st==BQCFG_ST_WR_FAIL || st==BQCFG_ST_UNLOCK_FAIL ||
           st==BQCFG_ST_OFFLINE || st==BQCFG_ST_IDLE){finish(FAILED);return;}
        if(done && st==BQCFG_ST_READY && opened!=ui.opened){
            ui.opened=opened;
            ui.loaded=true;
            ui.actual=cached(ui.p);
#ifdef SOLIS_PANEL
            if(profile_field(ui.p) && !power_charge_table(NULL)){finish(FAILED);return;}
#endif
            finish(matches_readback()?VERIFIED:MISMATCH);
        }else if(lv_tick_elaps(ui.start)>30000)finish(TIMEOUT);
        else if(st!=previous && st==BQCFG_ST_WR_OK)render(WRITING);
        return;
    }
    if(ui.view==MENU && (ui.refresh_menu || ui.detecting!=(g_bq_detect_req!=0) ||
                         ui.busy!=!!bq_config_df_busy()))changed=true;
    if(!on){if(changed && ui.view==MENU)render(MENU);return;}
    if(st!=BQCFG_ST_READY)ui.loaded=false;
    // A preflight READY may only be the SEC mirror. Wait for a full read.
    if(st==BQCFG_ST_READY && opened!=ui.opened){
        ui.opened=opened;
        ui.loaded=true;
        changed=true;
    }
    if(ui.live_seq!=bq_config_get_live_seq() && ui.view==LIST && ui.group==CAL && !ui.tab){
        ui.live_seq=bq_config_get_live_seq();
        ui.live=true;
        changed=true;
    }
    if(changed && (ui.view==MENU || ui.view==LIST))render(ui.view);
    else if(changed && (ui.view==EDIT || ui.view==REVIEW || ui.view==RESET_BQ))render(MENU);
}
void bq_config_ui_open(void){solis_bq_page();}
void bq_config_ui_cat_reload(void){
    if(!ui.settings)bq_config_ui_open();
    else if(ui.view!=WRITING)render(MENU);
}
void bq_config_ui_close(void){
    extern void bg_selector_back_to_settings(void);
    bg_selector_back_to_settings();
}
void solis_bq_mount(lv_obj_t *pane){
#if BMS_LINK
    confirm_forget=false;
    connecting=bt_saved();
    searching=bt_mode() && !connecting.brand;
    if(searching)bt_browse(true);
#endif
    ui.settings=lv_scr_act();
    ui.pane=pane;
    ui.screen=box(NULL,0,0,480,320,PAPER);
    lv_obj_set_style_radius(ui.screen,0,0);
    ui.online=online();
    ui.opened=bq_config_get_open_seq();
    if(ui.online){
        CONFIG_COMMAND(PREFLIGHT,preflight);
        CONFIG_COMMAND(PROBE,request_probe);
    }
    ui.status=bq_config_get_status();
    render(MENU);
    ui.timer=lv_timer_create(poll,150,NULL);
}
void solis_bq_leave(void){
    if(!ui.settings)return;
#if BMS_LINK
    bt_la_cancel();memset(&laui,0,sizeof laui);
    if(bt_mode())bt_leave();
#endif
    if(!ui.resetting && g_sys_config.bq_connected)CONFIG_COMMAND(CLOSE,request_close);
    lv_timer_del(ui.timer);
    if(lv_scr_act()==ui.screen)lv_scr_load(ui.settings);
    lv_obj_del(ui.screen);
    memset(&ui,0,sizeof ui);
}
#ifdef SOLIS_SIM
#include "bq_settings_test.inc"
#endif
