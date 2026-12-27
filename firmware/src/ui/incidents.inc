// Visible in the same position in every home style. Never create a modal,
// write to a controller or force a sleeping display awake from a fault.
#include "incidents.h"
#include "language.h"
#include "../../storage/worker.h"
#include "fault_labels.h"
#define MSG solis_tr
static struct {
    lv_obj_t *bar,*sheet;
    incident banner, selected, list[INCIDENT_HISTORY];
    uint32_t checked;
    uint16_t bar_color;
    language_t language;
    bool history;
} reports;

static int severity(unsigned kind){
    return kind==REPORT_SAFETY || kind==REPORT_PF || kind==REPORT_SW ||
           kind==REPORT_SERIES?DANGER:AMBER;
}
const char *incident_name(const incident *s,const char **code){
    *code="";
    switch(s->kind){
    case REPORT_SAFETY:{
        uint32_t mask=s->flags;
        const char *name=safety_reason(mask,code);
        if(!name || !**code)return MSG("保护板触发保护","保護板觸發保護","BMS protection");
        if(!strcmp(*code,"CHGC"))return MSG("充电电流超差","充電電流超差","Excess charge");
        if(!strcmp(*code,"PCHGC"))return MSG("预充电流超差","預充電流超差","Precharge");
        if(!strcmp(*code,"CHGV"))return MSG("充电电压超差","充電電壓超差","Excess voltage");
        if(!strncmp(*code,"OCC",3))return MSG("充电过流","充電過流","Charge OC");
        if(!strncmp(*code,"OCD",3))return MSG("放电过流","放電過流","Discharge OC");
        if(mask&0xf00)return MSG("短路保护","短路保護","Short circuit");
        if(mask&0x10000002)return MSG("电芯过压","電芯過壓","Cell high");
        if(mask&0x4001)return MSG("电芯欠压","電芯欠壓","Cell low");
        if(mask&0x13000)return MSG("过温保护","過溫保護","Too hot");
        if(mask&0xc000000)return MSG("低温保护","低溫保護","Too cold");
        if(mask&0xc0)return MSG("放电过载","放電過載","Overload");
        if(mask&0x400000)return MSG("过充保护","過充保護","Overcharge");
        return MSG("充电超时","充電超時","Timeout");
    }
    case REPORT_PF:*code="PF";return MSG("保护板永久故障","保護板永久故障","Permanent fault");
    case REPORT_SW:return s->trips==2?MSG("输入保护关断","輸入保護關斷","Input trip"):
        s->trips==1?MSG("输出保护关断","輸出保護關斷","Output trip"):
        MSG("双向保护关断","雙向保護關斷","Port shutdown");
    case REPORT_LIMITED:return MSG("保护板暂停充电","保護板暫停充電","Charging blocked");
    case REPORT_STOP:return MSG("输入功率接近零","輸入功率接近零","Input near zero");
    case REPORT_DROP:return MSG("输入功率骤降","輸入功率驟降","Input power drop");
    case REPORT_LOW_V:return MSG("输入回落至低压","輸入回落至低壓","Voltage fell");
    case REPORT_PORT_DATA:return MSG("端口数据中断","連接埠資料中斷","Data unavailable");
    case REPORT_BT_LOST:return MSG("蓝牙数据中断","藍牙資料中斷","Bluetooth data lost");
    case REPORT_BQ_LOST:return MSG("保护板数据中断","保護板資料中斷","BMS data lost");
    case REPORT_SERIES:return MSG("电池串数不符","電池串數不符","Cell count differs");
    case REPORT_RESTORE:return MSG("协议设置未核实","協議設定未核實","Check settings");
    default:return "--";
    }
}
const char *incident_help(const incident *s){
    switch(s->kind){
    case REPORT_SAFETY:
        if(s->flags&0xf00)return MSG("断开外部设备，检查接口与线材是否短路。排除故障前请勿重试。",
           "斷開外部裝置，檢查介面與線材是否短路。排除故障前請勿重試。",
           "Disconnect external devices. Check cables and ports for a short before any retry.");
        if(s->flags&0x11004003)return MSG("停止使用，核对每节电压、串数和电池类型。不要强制充放电。",
           "停止使用，核對每節電壓、串數和電池類型。不要強制充放電。",
           "Stop use. Check each cell, series count and chemistry. Do not force charging.");
        if(s->flags&0xc013000)return MSG("停止充放电，检查温度和风扇。待电池和设备恢复到允许温度。",
           "停止充放電，檢查溫度和風扇。待電池和裝置恢復到允許溫度。",
           "Stop use. Check cell and module temperatures and fan. Wait for safe conditions.");
        if(s->flags&0x02000000)return MSG("预充电流超出保护板允许范围。先停充，检查低压电芯和预充设置，勿提高预充电流。",
           "預充電流超出保護板允許範圍。先停充，檢查低壓電芯和預充設定，勿提高預充電流。",
           "Stop charging. Check low cells and precharge settings. Do not raise precharge current.");
        if(s->flags&0x00800000)return MSG("先停充，核对多路总输入和电池允许的充电电流。\n电流持续达到请求值与允许差值之和。勿调高保护值。",
           "先停充，核對多路總輸入和電池允許的充電電流。\n電流持續達到請求值與允許差值之和。勿調高保護值。",
           "Stop charging. Check total input and pack rating.\nCurrent reached the request plus margin.\nKeep protection limits.");
        if(s->flags&12)return MSG("先停止充电，核对电池允许的充电电流。多路输入会叠加，勿放宽保护。",
           "先停止充電，核對電池允許的充電電流。多路輸入會疊加，勿放寬保護。",
           "Stop charging. Check the pack charge rating and combined input. Keep protections.");
        if(s->flags&0x200000f0)return MSG("断开负载，检查输出设备和总负载是否超出电池允许范围。",
           "斷開負載，檢查輸出裝置和總負載是否超出電池允許範圍。",
           "Disconnect loads. Check each device and total load against the pack rating.");
        return MSG("暂停使用，查看保护页的当前状态并核对电池设置。请勿绕过保护。",
           "暫停使用，查看保護頁的目前狀態並核對電池設定。請勿繞過保護。",
           "Stop use. Check current BMS status and pack settings. Do not bypass protection.");
    case REPORT_PF:return MSG("停止使用，请联系电池供应方检查。不要清除故障或强制启动。",
           "停止使用，請聯絡電池供應方檢查。不要清除故障或強制啟動。",
           "Stop use. Contact the battery supplier. Do not clear the fault or force a restart.");
    case REPORT_SW:return MSG("先断开本口设备，检查线材、温度与负载。端口历史记录不一定对应本次关断。",
           "先斷開本口裝置，檢查線材、溫度與負載。連接埠歷史記錄不一定對應本次關斷。",
           "Disconnect this port. Check cable, temperature and load. Earlier faults may be unrelated.");
    case REPORT_BT_LOST:return MSG("检查保护板供电、距离和其他蓝牙连接。数据中断不能证明电池已停充。",
           "檢查保護板供電、距離和其他藍牙連線。資料中斷不能證明電池已停充。",
           "Check BMS power, range and other connections. Data loss alone does not mean charging stopped.");
    case REPORT_BQ_LOST:return MSG("电池数据已中断。请在断电后检查保护板通信线和接头。",
           "電池資料已中斷。請在斷電後檢查保護板通訊線和接頭。",
           "Battery data is unavailable. Power off before checking BMS wiring and connectors.");
    case REPORT_LIMITED:return MSG("保护板报告禁止充电，未确认具体原因。先停充，查看温度、电芯和保护状态。",
           "保護板報告禁止充電，未確認具體原因。先停充，查看溫度、電芯和保護狀態。",
           "The BMS disabled charging. Stop charging and check temperatures, cells and protection.");
    case REPORT_SERIES:return MSG("先停止充放电，核对真实串数和电池类型。系统没有自动切换串数。",
           "先停止充放電，核對真實串數和電池類型。系統沒有自動切換串數。",
           "Stop use. Verify actual cell count and chemistry. The saved profile was not changed.");
    case REPORT_LOW_V:return MSG("可能发生重新协商。先看端口诊断中的协议，再核对充电器、线材和本口限额。",
           "可能發生重新協商。先看連接埠診斷中的協議，再核對充電器、線材和本口限額。",
           "Possible renegotiation. Check the protocol, charger, cable and input limits.");
    case REPORT_PORT_DATA:return MSG("读数中断不代表电流为零。请查看端口诊断，通信恢复前不要调整功率。",
           "讀數中斷不代表電流為零。請查看連接埠診斷，通訊恢復前不要調整功率。",
           "Missing data does not mean zero power. Check diagnostics before changing limits.");
    case REPORT_RESTORE:return MSG("本口启动配置未完全恢复。请打开快充协议重新读取，不要按旧设置判断。",
           "本口啟動設定未完全恢復。請開啟快充協議重新讀取，不要按舊設定判斷。",
           "Not all settings were restored. Read Fast charging again before relying on saved values.");
    default:return MSG("原因未确认。先查看电量和保护状态，再核对充电器、线材和本口限额。",
           "原因未確認。先查看電量和保護狀態，再核對充電器、線材和本口限額。",
           "Cause unknown. Check charge level and BMS first, then charger, cable and limits.");
    }
}
static lv_obj_t *report_text(lv_obj_t *parent,int x,int y,int w,const lv_font_t *f,
                             int role,const char *s,int align){
    return text_leaf(parent,x,y,w,f,role,s,align,true);
}
static lv_obj_t *report_key(lv_obj_t *p,int x,int y,int w,int h,int role,lv_event_cb_t cb,void *ctx){
    lv_obj_t *o=box(p,x,y,w,h,10,role);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_style_bg_color(o,sol(LINE),LV_STATE_PRESSED);
    lv_obj_add_event_cb(o,cb,LV_EVENT_CLICKED,ctx);
    return o;
}
static void report_time(char *out,size_t n,uint32_t when){
    unsigned sec=when/1000;
    snprintf(out,n,"%02u:%02u:%02u",sec/3600,sec/60%60,sec%60);
}
static void report_date(char *out,size_t n,const incident *s,bool brief){
    if(s->local>=820540800u && s->local<3155760000u){
        uint8_t p[6];wall_split(s->local,p);
        if(brief)snprintf(out,n,"%02u/%02u %02u:%02u",p[1],p[2],p[3],p[4]);
        else snprintf(out,n,"20%02u-%02u-%02u  %02u:%02u:%02u",p[0],p[1],p[2],p[3],p[4],p[5]);
    }else{
        char stamp[28];
        report_time(stamp,sizeof stamp,s->when);
        const char *prefix=brief?(s->archived?"* +":"+"):
            s->archived?MSG("往次开机后","往次開機後","Past boot +"):MSG("开机后","開機後","Uptime");
        snprintf(out,n,"%s %s",prefix,stamp);
    }
}
static const char *source_names(const incident *s){
    static const char *const ids[]={"","C1","C2","C1 + C2","C3","C1 + C3","C2 + C3","C1+C2+C3"};
    return ids[s->sources&7];
}
// The gauge reports a deviation from its request separately from OCC.
// Keep the exact code in the detail header and all bits in the snapshot.
static const char *report_heading(const incident *s,const char **code){
    const char *name=incident_name(s,code);
    if(s->kind==REPORT_SAFETY && !strcmp(*code,"CHGC"))
        return MSG("充电电流超出请求范围","充電電流超出請求範圍","Above charge request");
    return name;
}
static void report_title(char *out,size_t len,const incident *s){
    const char *code,*title=report_heading(s,&code);
    if(s->channel<3)snprintf(out,len,"C%u   %s",s->channel+1,title);
    else if(*code)snprintf(out,len,"%s   %s",title,code);
    else snprintf(out,len,"%s",title);
}
static void report_sheet_done(lv_event_t *e){
    if(lv_event_get_target(e)==reports.sheet)reports.sheet=NULL;
}
static void report_open(void){
    if(reports.sheet)lv_obj_clean(reports.sheet);
    else{
        reports.sheet=box(lv_scr_act(),0,0,480,320,0,PAPER);
        lv_obj_add_flag(reports.sheet,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(reports.sheet,report_sheet_done,LV_EVENT_DELETE,NULL);
    }
}
static void report_back(lv_event_t *e){
    (void)e;
    if(reports.history){reports.history=false;solis_incident_log(NULL);return;}
    if(reports.sheet)lv_obj_del(reports.sheet);
    reports.checked=0;
    solis_incident_tick();
}
static void report_live(lv_event_t *e){
    reports.history=false;
    report_back(e);
    if(lv_scr_act()!=home)return;
    if(reports.selected.channel<3){
        lv_event_send(lv_obj_get_parent(g_scui.ch_p[reports.selected.channel]),LV_EVENT_CLICKED,NULL);
    }else if(bq_online() && !bt_mode()){
        open_bq_page(BQ_PROTECTION);
    }else offline_hint();
}
#include "evidence.inc"
static void report_metric(lv_obj_t *card,int x,const char *label,const char *value){
    report_text(card,x,39,152,&meter_14,SUB,label,0);
    report_text(card,x,59,152,&meter_20,INK,value,0);
}
static void report_readings(lv_obj_t *card,const incident *s,bool evidence){
    char a[48],b[40],label[68];
    const char *left,*right;
    if(s->kind==REPORT_SERIES){
        left=MSG("模块设置","模組設定","Configured");
        right=MSG("保护板读数","保護板讀數","BMS reading");
        snprintf(a,sizeof a,"%uS",s->before_cells);
        snprintf(b,sizeof b,"%uS",s->seen_cells);
    }else if(s->kind==REPORT_STOP || s->kind==REPORT_DROP || s->kind==REPORT_LOW_V ||
             (s->kind==REPORT_LIMITED && s->flags!=OP_XCHG)){
        left=MSG("此前本口峰值","此前本埠峰值","Previous peak");
        right=MSG("当时输入","當時輸入","At event");
        snprintf(a,sizeof a,"%u.%u W",s->before_dw/10,s->before_dw%10);
        snprintf(b,sizeof b,"%u.%u W",s->after_dw/10,s->after_dw%10);
    }else if(s->kind==REPORT_SW || (!s->has_ma && !s->sources)){
        const char *context=MSG("当时没有同步电流读数","當時沒有同步電流讀數","No matching current sample");
        if(s->kind==REPORT_SW && s->flags){
            snprintf(label,sizeof label,"%s  %s%s",MSG("端口记录","連接埠記錄","Latched"),
                event_label(__builtin_ctz(s->flags)),(s->flags&(s->flags-1))?" ...":"");
            context=label;
        }else if((s->kind==REPORT_SAFETY || s->kind==REPORT_PF) && !s->flags)
            context=MSG("未读到详细保护码","未讀到詳細保護碼","Protection code unavailable");
        report_text(card,14,49,evidence?318:435,&meter_16,INK,context,0);
        return;
    }else{
        const char *ids=source_names(s);
        snprintf(label,sizeof label,"%s %s",MSG("当时输入","當時輸入","Input"),ids);
        left=label;
        right=MSG("当时电池电流","當時電池電流","Pack at event");
        if(s->sources)snprintf(a,sizeof a,"%u.%u W",s->before_dw/10,s->before_dw%10);
        else strcpy(a,"--");
        if(s->has_ma){
            int32_t ma=s->charging_ma;
            uint32_t mag=ma<0?0u-(uint32_t)ma:(uint32_t)ma;
            snprintf(b,sizeof b,"%s%u.%03u A",ma<0?"-":"",(unsigned)(mag/1000),(unsigned)(mag%1000));
        }else strcpy(b,"--");
    }
    report_metric(card,14,left,a);
    box(card,173,43,1,39,0,LINE);
    report_metric(card,187,right,b);
}
static void report_detail(const incident *s,bool history){
    reports.history=history;
    reports.selected=*s;
    incident_read(s->serial);
    report_open();
    lv_obj_t *p=reports.sheet;
    solis_back(p,report_back,0,0,50,46);
    char line[112];
    report_text(p,53,12,202,&meter_16,INK,MSG("异常详情","異常詳情","Event details"),0);
    report_date(line,sizeof line,s,false);
    report_text(p,260,13,205,&meter_14,SUB,line,2);
    int role=severity(s->kind);
    bool evidence=s->cell_count || s->sources || s->has_ma ||
        (s->flags && (s->kind==REPORT_SW || s->kind==REPORT_SAFETY || s->kind==REPORT_PF));
    lv_obj_t *card=evidence?report_key(p,8,47,464,99,PANEL,show_evidence,NULL):box(p,8,47,464,99,12,PANEL);
    const char *code,*name=report_heading(s,&code);
    report_text(card,14,7,300,&meter_20,role,name,0);
    if(s->channel<3)snprintf(line,sizeof line,"USB%u",s->channel+1);
    else if(s->kind==REPORT_SERIES || s->kind==REPORT_BT_LOST)snprintf(line,sizeof line,"BMS");
    else if(*code)snprintf(line,sizeof line,"BQ  %s",code);
    else strcpy(line,"BQ");
    report_text(card,316,9,134,&meter_16,role,line,2);
    report_readings(card,s,evidence);
    if(evidence){
        lv_obj_t *jump=box(card,342,41,110,45,9,SOFT);
        report_text(jump,1,12,86,&meter_14,ACCENT,MSG("现场快照","現場快照","Snapshot"),1);
        report_text(jump,82,14,23,&lv_font_montserrat_14,ACCENT,LV_SYMBOL_RIGHT,1);
    }
    lv_obj_t *advice=box(p,8,152,464,104,12,PANEL);
    report_text(advice,14,9,430,&meter_14,ACCENT,MSG("建议处理","建議處理","What to check"),0);
    lv_obj_t *hint_text=text_leaf(advice,14,33,438,&meter_16,INK,incident_help(s),0,false);
    lv_label_set_long_mode(hint_text,LV_LABEL_LONG_WRAP);
    bool live=lv_scr_act()==home && (s->channel<3 || (s->kind!=REPORT_BT_LOST && bq_online() && !bt_mode()));
    lv_obj_t *l=report_key(p,8,264,live?206:464,48,PANEL,solis_incident_log,NULL);
    report_text(l,0,13,live?206:464,&meter_16,INK,MSG("全部记录","全部記錄","All events"),1);
    if(live){
        lv_obj_t *r=report_key(p,220,264,252,48,ACTION,report_live,NULL);
        report_text(r,0,13,252,&meter_16,WHITE,s->channel<3?
           MSG("查看端口","查看連接埠","View port"):MSG("查看当前保护","查看目前保護","Current BMS status"),1);
    }
}
static void report_pick(lv_event_t *e){report_detail(lv_event_get_user_data(e),true);}
void solis_incident_log(lv_event_t *e){
    (void)e;
    reports.history=false;
    report_open();
    lv_obj_t *p=reports.sheet;
    solis_back(p,report_back,0,0,50,47);
    report_text(p,52,12,162,&meter_16,INK,MSG("异常记录","異常記錄","Event log"),0);
    bool failed=log_device_state()>=STORE_OCCUPIED;
    report_text(p,181,13,284,&meter_14,failed?DANGER:SUB,
        failed?MSG("SPI 未保存 · 仅本次开机","SPI 未儲存 · 僅本次開機","SPI offline · This boot only"):
            MSG("最近 8 条  ·  + 开机时长","最近 8 筆  ·  + 開機時長","Last 8  ·  + Uptime"),2);
    lv_obj_t *list=box(p,8,48,464,264,0,PAPER);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(list,3,LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(list,sol(SUB),LV_PART_SCROLLBAR);
    if(!incident_count()){
        report_text(list,0,103,464,&meter_20,INK,MSG("暂未记录异常","暫未記錄異常","No events recorded"),1);
        report_text(list,0,147,464,&meter_14,SUB,MSG("检测到异常后，点首页提示查看建议","偵測到異常後，點首頁提示查看建議","Tap a home alert for details and guidance"),1);
    }
    for(unsigned n=0;n<INCIDENT_HISTORY;n++){
        incident *s=&reports.list[n];
        if(!incident_get(n,s))break;
        lv_obj_t *row=report_key(list,0,n*54,456,49,PANEL,report_pick,s);
        char line[100];
        report_date(line,sizeof line,s,true);
        report_text(row,9,15,99,&meter_14,SUB,line,0);
        // Shape distinguishes new items from previously viewed faults.
        int tone=severity(s->kind);
        if(s->unread)box(row,105,19,10,10,5,tone);
        else box(row,108,16,4,16,2,tone);
        report_title(line,sizeof line,s);
        report_text(row,124,13,294,&meter_16,INK,line,0);
        report_text(row,418,16,30,&lv_font_montserrat_16,SUB,LV_SYMBOL_RIGHT,1);
    }
}
static void report_tap(lv_event_t *e){
    (void)e;
    // A new, higher priority event can arrive between paint and release.
    // Acknowledge only the record that was actually on the display.
    if(reports.banner.serial)report_detail(&reports.banner,false);
}
static void report_banner(const incident *event){
    uint32_t serial=event?event->serial:0;
    uint16_t tint=sol(PANEL).full;
    language_t language=language_get();
    if(serial==reports.banner.serial && (!serial || (tint==reports.bar_color &&
        language==reports.language && reports.banner.flags==event->flags)))return;
    reports.bar_color=tint;
    reports.language=language;
    reports.banner=event?*event:(incident){0};
    if(reports.bar){lv_obj_del(reports.bar);reports.bar=NULL;}
    if(!event)return;
    reports.bar=report_key(home,208,109,264,42,PANEL,report_tap,NULL);
    int color=severity(event->kind);
    lv_obj_set_style_bg_color(reports.bar,lv_color_mix(sol(color),sol(PANEL),44),0);
    report_text(reports.bar,6,12,26,&lv_font_montserrat_16,color,LV_SYMBOL_WARNING,1);
    const char *code,*title=report_heading(event,&code);
    char action[80],channel[12];
    const char *prefix;
    if(event->channel<3){
        snprintf(channel,sizeof channel,"C%u",event->channel+1);
        prefix=channel;
    }else if(event->sources)prefix=source_names(event);
    else prefix=MSG("电池","電池","Battery");
    snprintf(action,sizeof action,"%s  ·  %s",prefix,MSG("查看处理建议","查看處理建議","What to check"));
    report_text(reports.bar,35,1,201,&meter_16,color,title,0);
    report_text(reports.bar,35,21,201,&meter_14,INK,action,0);
    report_text(reports.bar,235,13,23,&lv_font_montserrat_16,color,LV_SYMBOL_RIGHT,1);
}
static bool energy_visible(void);
void solis_incident_tick(void){
    // Don't cover another page or mark a background alert as read.
    if(lv_scr_act()!=home || reports.sheet || energy_visible() || solis_modal_active())return;
    uint32_t now=lv_tick_get();
    if(reports.checked && now-reports.checked<200)return;
    reports.checked=now;
    incident top;
    report_banner(incident_head(&top)?&top:NULL);
}
#ifdef SOLIS_SIM
void sim_report_banner(const incident *event){report_banner(event);}
#endif
#undef MSG
