// 480 x 320. A transfer is viewed at the connector; a cycle at the pack.
// Only a visible sheet has a timer. Rows snapshot on entry / page change,
// keeping a moving log from selecting the wrong entry under a finger.
#include "energy_log.h"
#include "../../../storage/worker.h"
#define ET solis_tr
#define et report_text
enum { USE_FLOW, USE_BATTERY, USE_LEARNING, USE_ALERT, USE_EVENT, USE_NOW, USE_ALLOWANCE };
static struct {
    lv_obj_t *sheet,*amount[2],*work[2],*note,*balance,*notice,*summary,*alert;
    lv_timer_t *timer;
    energy_event row[ENERGY_HISTORY+4],picked;
    energy_view view;
    incident nearby;
    lv_obj_t *span;
    uint8_t start_soc,end_soc;
    int filter;
    bool explaining,from_bus;
    unsigned tab,page,count,round;
#ifdef SOLIS_PORT_ALLOWANCE
    unsigned before_allowance;
#endif
} use;
static void use_render(void);
static void use_back(lv_event_t *e){
    (void)e;
#ifdef SOLIS_PORT_ALLOWANCE
    if(use.tab==USE_ALLOWANCE){use.tab=use.before_allowance;use_render();return;}
#endif
    if(use.tab==USE_EVENT){use.tab=USE_FLOW;use_render();return;}
    if(use.from_bus){
        use.from_bus=false;use.tab=USE_NOW;use.round=use.page=0;
        use_render();return;
    }
    if(use.sheet)lv_obj_del(use.sheet);
    reports.checked=0;
    solis_incident_tick();
}
static void use_deleted(lv_event_t *e){
    if(lv_event_get_target(e)!=use.sheet)return;
    if(use.timer)lv_timer_del(use.timer);
    use.timer=NULL;use.sheet=NULL;
}
static uint32_t view_ticks(void){
#ifdef SOLIS_SIM
    return lv_tick_get();
#else
    return xTaskGetTickCount();
#endif
}
#ifdef SOLIS_PORT_ALLOWANCE
#include "allowance.inc"
#endif
#include "clock.inc"
static bool energy_visible(void){return use.sheet!=NULL || civil_ui.sheet!=NULL;}
static const char *where(unsigned p){
    const char *names[]={"USB1","USB2","USB3","XT30","DC","MPPT","XT30"};
    return p<7?names[p]:"--";
}
static const char *supply(unsigned src){
    switch(src){
    case PACK_BQ:return "BQ40Z80";
    case PACK_BT:return ET("蓝牙保护板","藍牙保護板","BLE BMS");
    case PACK_XT:return "XT30";
    case PACK_CALC:return ET("估算","估算","Estimate");
    default:return "--";
    }
}
static void use_time(char *buf,size_t len,uint32_t stamp,uint8_t flags,bool brief){
    if((flags&E_CLOCK) && stamp>=820540800u && stamp<3155760000u){
        uint8_t p[6];wall_split(stamp,p);
        if(brief)snprintf(buf,len,"%02u/%02u  %02u:%02u",p[1],p[2],p[3],p[4]);
        else snprintf(buf,len,"20%02u-%02u-%02u  %02u:%02u:%02u",p[0],p[1],p[2],p[3],p[4],p[5]);
    }else{
        const char *base=brief?(flags&E_OLD?"* +":"+"):(flags&E_OLD?
             ET("上次开机后","上次開機後","Past boot +"):ET("开机后","開機後","Boot +"));
        snprintf(buf,len,"%s %02u:%02u:%02u",base,stamp/3600,stamp/60%60,stamp%60);
    }
}
static void use_span(char *buf,size_t size,uint32_t t){
    if(t>=3600)snprintf(buf,size,"%uh %02um",t/3600,t/60%60);
    else snprintf(buf,size,"%um %02us",t/60,t%60);
}
static void use_power(char *buf,size_t n,uint64_t amount){
    unsigned v=(unsigned)((amount+18000000ULL)/36000000ULL);
    snprintf(buf,n,"%u.%02u Wh",v/100,v%100);
}
static void use_capacity(char *buf,size_t n,uint64_t charge){
    unsigned v=(unsigned)((charge+180000)/360000);
    if(v<1000)snprintf(buf,n,"%u.%u mAh",v/10,v%10);
    else snprintf(buf,n,"%u mAh",(v+5)/10);
}
static void use_click(lv_event_t *e);
#include "bus.inc"
static lv_obj_t *use_key(int x,int y,int w,int h,const char *title,int role,int fg,
                         const lv_font_t *font,int tag){
    lv_obj_t *k=report_key(use.sheet,x,y,w,h,role,use_click,(void*)(intptr_t)tag);
    return et(k,1,(h-font->line_height)/2,w-2,font,fg,title,1);
}
static const char *use_storage(void){
    switch(log_device_state()){
    case STORE_SCAN:return ET("正在读取 SPI ...","正在讀取 SPI ...","Reading SPI ...");
    case STORE_OCCUPIED:return ET("SPI 已占用 · 仅本次开机","SPI 已佔用 · 僅本次開機","SPI in use · RAM only");
    case STORE_IO:return ET("SPI 异常 · 未保存","SPI 異常 · 未儲存","SPI error · Not saved");
    default:return "";
    }
}
static bool use_related(const energy_event *e);
static void use_list(void){
    lv_obj_t *p=use.sheet;
    const char *filters[]={ET("全部","全部","All"),"USB1","USB2","USB3 / DC","XT30"};
#ifdef SOLIS_PORT_ALLOWANCE
    const int step=78,width=74;
    use_key(398,53,74,40,ET("定量补电","定量補電","Top-up"),ACTION,WHITE,&meter_14,46);
#else
    const int step=94,width=88;
#endif
    for(int i=0;i<5;i++){
        bool chosen=use.filter==i-1;
        use_key(8+i*step,53,width,40,filters[i],chosen?SOFT:PANEL,chosen?ACCENT:SUB,&meter_14,10+i);
    }
    if(!use.page)use.count=energy_events(use.filter,use.row,ENERGY_HISTORY+4);
    unsigned pages=use.count?(use.count+3)/4:1;
    if(use.page>=pages)use.page=0;
    if(!use.count){
        et(p,8,143,464,&meter_20,INK,ET("暂无端口记录","暫無連接埠記錄","No transfers"),1);
        et(p,8,184,464,&meter_14,SUB,ET("检测到供电或取电后自动记录","偵測到供電或取電後自動記錄","Starts automatically when power flows"),1);
    }
    char buf[68];
    bool dated=true,old=false;
    for(unsigned i=0;i<4 && i+4*use.page<use.count;i++){
        energy_event *s=&use.row[i+4*use.page];
        bool active=s->end==END_LIVE;
        if(!(s->flags&E_CLOCK)){dated=false;if(s->flags&E_OLD)old=true;}
        lv_obj_t *o=report_key(p,8,99+i*43,464,40,PANEL,use_click,(void*)(uintptr_t)(20+i));
        use_time(buf,sizeof buf,s->start,s->flags,true);
        et(o,10,10,110,&meter_14,SUB,buf,0);
        et(o,125,9,54,&meter_16,INK,where(s->port),0);
        int tone=s->kind==FLOW_IN?AMBER:s->kind==FLOW_OUT?ACCENT:SUB;
        const char *flow=s->kind==FLOW_IN?"IN":s->kind==FLOW_OUT?"OUT":"IDLE";
        et(o,187,10,43,&meter_14,tone,flow,0);
        if(use_related(s)){
            // Timing is a clue, not proof of causality. The full record
            // retains the duration and links to the actual captured flags.
            et(o,228,12,20,&lv_font_montserrat_14,AMBER,LV_SYMBOL_WARNING,1);
            et(o,251,10,75,&meter_14,AMBER,ET("同期异常","同期異常","Near alert"),0);
        }else{
            use_span(buf,sizeof buf,s->seconds);
            et(o,234,10,90,&meter_14,active?ACCENT:SUB,
               active?ET("进行中","進行中","Live"):buf,0);
        }
        use_power(buf,sizeof buf,s->mw_ms);
        et(o,326,9,107,&meter_16,INK,s->kind?buf:"--",2);
        et(o,436,12,22,&lv_font_montserrat_14,SUB,LV_SYMBOL_RIGHT,1);
    }
    use_key(8,273,88,42,ET("刷新","重新整理","Refresh"),PANEL,ACCENT,&meter_14,31);
    const char *note=use_storage();
    if(!*note){
        const char *hint=dated?ET("开始时间","開始時間","Start time"):
             old?ET("* 旧记录","* 舊記錄","* Past boot"):ET("+ 开机时长","+ 開機時長","+ Uptime");
        et(p,100,285,96,&meter_14,SUB,hint,1);
        lv_obj_t *clock=report_key(p,201,273,94,42,SOFT,solis_clock_open,NULL);
        et(clock,0,11,94,&meter_14,ACCENT,ET("校时","校時","Set time"),1);
    }else et(p,103,285,195,&meter_14,log_device_state()>=STORE_OCCUPIED?DANGER:SUB,note,0);
    use_key(304,273,46,42,LV_SYMBOL_LEFT,PANEL,use.page?INK:LINE,&lv_font_montserrat_16,32);
    snprintf(buf,sizeof buf,"%u / %u",use.page+1,pages);
    et(p,352,284,72,&meter_16,INK,buf,1);
    use_key(426,273,46,42,LV_SYMBOL_RIGHT,PANEL,use.page+1<pages?INK:LINE,&lv_font_montserrat_16,33);
}

static const char *ended(const energy_event *e){
    switch(e->end){
    case END_LIVE:return ET("进行中 · 列表刷新时","進行中 · 列表重新整理時","Live · At list refresh");
    case END_IDLE:return ET("电流停止或已断开","電流停止或已斷開","Idle or removed");
    case END_FLIP:return ET("方向改变","方向改變","Reversed");
    case END_PATH:return ET("通道用途改变","通道用途改變","Path changed");
    case END_LOST:return ET("采样中断","取樣中斷","Sample lost");
    case END_REBOOT:return ET("上次关机前未结束","上次關機前未結束","Open at shutdown");
    case END_WORK:return ET("开始传输","開始傳輸","Power started");
    default:return "--";
    }
}
static bool use_related(const energy_event *e){
    if(!e->kind || !e->end || e->end==END_REBOOT || e->port==E_XT30 || e->port==E_INTERNAL)return false;
    unsigned port=e->port>=E_DC?2:e->port;
    for(unsigned i=0;i<incident_count();i++){
        incident a;
        if(!incident_get(i,&a))break;
        if(a.channel<3 && a.channel!=port)continue;
        if(a.channel>=3 && (!(a.sources&(1u<<port)) || e->kind!=FLOW_IN))continue;
        // Correlation only. Never infer a cause or join uptime across boots.
        bool dated=(e->flags&E_CLOCK)!=0;
        if(dated!=(a.local!=0) || (!dated && (a.archived || e->flags&E_OLD)))continue;
        uint32_t end=e->start+e->seconds,when=dated?a.local:a.when/1000;
        if((end>=when?end-when:when-end)>5)continue;
        use.nearby=a;
        return true;
    }
    return false;
}
static void use_event(void){
    const energy_event *e=&use.picked;
    lv_obj_t *p=use.sheet;
    bool in=e->kind==FLOW_IN;
    char b[108],stamp[50];
    snprintf(b,sizeof b,"%s  %s",where(e->port),!e->kind?"IDLE":in?"IN":"OUT");
    et(p,54,9,205,&meter_20,INK,b,0);
    et(p,228,13,239,&meter_14,SUB,ended(e),2);
    lv_obj_t *card=box(p,8,51,464,92,12,PANEL);
    et(card,15,10,140,&meter_14,SUB,ET("端口能量","連接埠能量","Energy"),0);
    et(card,173,10,144,&meter_14,SUB,ET("端口电量","連接埠電量","Port charge"),0);
    et(card,336,10,116,&meter_14,SUB,ET("采样峰值","取樣峰值","Peak"),0);
    use_power(b,sizeof b,e->mw_ms);
    et(card,15,39,154,&meter_24,in?AMBER:ACCENT,e->kind?b:"--",0);
    use_capacity(b,sizeof b,e->ma_ms);
    et(card,173,39,157,&meter_24,INK,e->kind?b:"--",0);
    unsigned peak=(e->peak_mw+50)/100;
    snprintf(b,sizeof b,"%u.%u W",peak/10,peak%10);
    et(card,336,39,125,&meter_24,INK,e->kind?b:"--",0);
    card=box(p,8,150,464,110,12,PANEL);
    for(unsigned i=0;i<3;i++){
        const char *key=i==0?ET("开始","開始","Start"):i==2?ET("时长","時長","Duration"):
                e->end && e->end!=END_LOST && e->end!=END_REBOOT?ET("结束","結束","End"):ET("记录至","記錄至","Last sample");
        et(card,15,8+35*i,133,&meter_14,SUB,key,0);
        if(i==2)use_span(stamp,sizeof stamp,e->seconds);
        else use_time(stamp,sizeof stamp,e->start+(i?e->seconds:0),e->flags,false);
        et(card,137,7+35*i,312,&meter_16,INK,stamp,2);
    }
    const char *note=e->flags&E_GAP || e->end==END_REBOOT?
        ET("含采样缺口，只统计有效区间","含取樣缺口，只統計有效區間","Incomplete · Only covered intervals counted"):
        !e->kind?ET("有连接，未检测到持续电流","有連接，未偵測到持續電流","Connected without sustained current"):
        e->port==E_INTERNAL?(in?ET("内置电池放电，向模块供电","內建電池放電，向模組供電","Internal battery supplying the module"):
                                ET("模块向内置电池充电","模組向內建電池充電","Module charging its internal battery")):
        ET("按本口实际电压累计，电池消耗请看电池页","按本埠實際電壓累計，電池消耗請看電池頁","Measured at this port. See Battery for pack totals.");
    if(use_related(e)){
        const char *code;
        const char *name=report_heading(&use.nearby,&code);
        snprintf(b,sizeof b,"%s    %s    %s",ET("同期异常","同期異常","Nearby alert"),name,code?code:"");
        use_key(8,266,464,46,b,SOFT,ACCENT,&meter_16,45);
    }
#ifdef SOLIS_PORT_ALLOWANCE
    else if(e->port<=E_USB3 && e->kind==FLOW_OUT && e->end==END_LIVE && !(e->flags&E_GAP))
        use_key(8,266,464,46,ET("定量补电","定量補電","USB top-up"),SOFT,ACCENT,&meter_16,46);
#endif
    else et(p,8,276,464,&meter_14,SUB,note,1);
}

static void use_set(lv_obj_t *o,const char *s){
    if(o && strcmp(lv_label_get_text(o),s))lv_label_set_text(o,s);
}
// A full 0..100 scale for both the observed and the completed span. The
// bar measures percentage points, not time or completion of a 60% target.
static void soc_track(lv_event_t *e){
    lv_obj_t *o=lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(o,&a);
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    int left=a.x1+37,right=a.x2-51,y=a.y1+11;
    int start=left+((right-left)*use.start_soc+50)/100;
    int end=left+((right-left)*use.end_soc+50)/100;
    bus_line(ctx,left,y,right,y,LINE,6);
    if(start!=end){
        bus_line(ctx,LV_MIN(start,end),y,LV_MAX(start,end),y,WATER,6);
        bus_line(ctx,start,y,start+1,y,SUB,10);
        bus_line(ctx,start,y,start+1,y,lv_obj_get_parent(o)==use.sheet?PAPER:PANEL,5);
    }
    bus_line(ctx,end,y,end+1,y,ACCENT,11);
}
static void soc_span(unsigned first,unsigned last){
    bool valid=first<=100 && last<=100;
    visibility(use.span,valid);
    if(!valid || (first==use.start_soc && last==use.end_soc))return;
    use.start_soc=first;use.end_soc=last;
    lv_obj_invalidate(use.span);
}
static void soc_ruler(lv_obj_t *p,int x,int y,int w){
    use.span=box(p,x,y,w,22,0,p==use.sheet?PAPER:PANEL);
    lv_obj_add_event_cb(use.span,soc_track,LV_EVENT_DRAW_MAIN,NULL);
    et(use.span,0,3,28,&meter_12,SUB,"0%",0);
    et(use.span,w-45,3,45,&meter_12,SUB,"100%",2);
}
static void use_values(void){
    energy_round *r=&use.view.value;
    char buf[96],span[30];
    use_capacity(buf,sizeof buf,r->out_ma_ms);use_set(use.amount[0],buf);
    use_capacity(buf,sizeof buf,r->in_ma_ms);use_set(use.amount[1],buf);
    use_power(buf,sizeof buf,r->out_mw_ms);use_set(use.work[0],buf);
    use_power(buf,sizeof buf,r->in_mw_ms);use_set(use.work[1],buf);
    use_span(span,sizeof span,r->covered);
    snprintf(buf,sizeof buf,"%s  %s",ET("已统计","已統計","Counted"),span);
    use_set(use.summary,buf);
    if(r->first<=100 && r->last<=100)snprintf(buf,sizeof buf,"%u%%  →  %u%%",r->first,r->last);
    else snprintf(buf,sizeof buf,"%s",ET("电量未知","電量未知","SOC --"));
    use_set(use.balance,buf);
    soc_span(r->first,r->last);
    if(r->flags&E_GAP){
        unsigned m=r->missing_ms/1000+(r->missing_ms%1000!=0);
        snprintf(buf,sizeof buf,ET("缺测 %u 秒","缺測 %u 秒","Gap %u s"),m);
    }else if(r->source==PACK_CALC)snprintf(buf,sizeof buf,"%s",ET("端口推算","連接埠推算","Approx."));
    else if(r->source==PACK_BQ && r->scale>1)snprintf(buf,sizeof buf,"BQ   x%u",r->scale);
    else snprintf(buf,sizeof buf,"%s",supply(r->source));
    bq_text(use.note,r->flags&E_GAP?AMBER:SUB,buf);
    const char *s=use_storage();
    if(!*s){
        if(r->flags&E_RESTART)s=ET("上次开机 · 截至最后保存","上次開機 · 截至最後儲存","Past boot · Last checkpoint");
        else if(use.round)s=ET("已结算 · 数据保留","已結算 · 資料保留","Completed round");
        else if(!use.view.live)s=ET("等待新采样 · 已暂停积分","等待新取樣 · 已暫停積分","No fresh readings · Paused");
        else if(r->source==PACK_CALC)s=ET("估算不含板上自耗","估算不含板上自耗","Estimate excludes board use");
        else s=ET("按电池侧电流双向累计","按電池側電流雙向累計","At the battery terminals");
    }
    use_set(use.notice,s);
}
static void use_round(void){
    lv_obj_t *p=use.sheet;
    energy_view next;
    char stamp[48],label[96];
    bool exists=energy_pack_at(use.round,view_ticks(),&use.view);
    bool older=energy_pack_at(use.round+1,view_ticks(),&next);
    energy_round *r=&use.view.value;
    use_key(8,52,48,42,LV_SYMBOL_LEFT,PANEL,older?INK:LINE,&lv_font_montserrat_16,40);
    use_key(424,52,48,42,LV_SYMBOL_RIGHT,PANEL,use.round?INK:LINE,&lv_font_montserrat_16,41);
    use_time(stamp,sizeof stamp,r->start,r->flags,false);
    if(use.round)snprintf(label,sizeof label,ET("往前 %u 轮    %s","往前 %u 輪    %s","%u back    %s"),use.round,stamp);
    else snprintf(label,sizeof label,"%s    %s",ET("本轮","本輪","Current"),exists?stamp:"");
    et(p,60,62,360,&meter_16,INK,label,1);
    if(!exists){
        const char *reason=g_sys_config.power_type_idx==2?ET("桌充模式不统计电池","桌充模式不統計電池","Desk mode · Battery paused"):
          ET("等待电池采样","等待電池取樣","Waiting for pack readings");
        et(p,10,142,460,&meter_20,INK,reason,1);
        const char *info=g_sys_config.power_type_idx==2?ET("查看端口流水或翻看之前的记录","查看連接埠流水或翻看之前的記錄","Open Ports or use the arrows for past rounds"):
          ET("请检查保护板连接和 XT30 用途","請檢查保護板連接和 XT30 用途","Check the BMS connection and XT30 role");
        et(p,10,184,460,&meter_14,SUB,info,1);
        et(p,10,275,460,&meter_14,DANGER,use_storage(),1);
        return;
    }
    for(unsigned i=0;i<2;i++){
        lv_obj_t *c=box(p,8+i*235,100,229,100,12,PANEL);
        int tone=i?ACCENT:RED;
        box(c,14,15,9,9,2,tone);
        et(c,30,10,180,&meter_14,SUB,i?ET("充入","充入","Charged"):ET("放出","放出","Discharged"),0);
        use.amount[i]=et(c,13,31,210,&meter_28,INK,"",0);
        use.work[i]=et(c,14,69,202,&meter_16,SUB,"",0);
    }
    use.summary=et(p,12,209,167,&meter_14,SUB,"",0);
    use.balance=et(p,167,208,146,&meter_16,INK,"",1);
    use.note=et(p,317,209,151,&meter_14,SUB,"",2);
    soc_ruler(p,12,233,456);
    use.notice=et(p,12,280,281,&meter_14,log_device_state()>=STORE_OCCUPIED?DANGER:SUB,"",0);
    if(use.round)use_key(299,266,173,46,ET("回到本轮","回到本輪","Current round"),SOFT,ACCENT,&meter_16,42);
    else use_key(299,266,173,46,ET("开始新一轮","開始新一輪","New round"),SOFT,ACCENT,&meter_16,43);
    use_values();
}

static void use_learning(void){
    lv_obj_t *p=use.sheet;
    energy_round r={0};
    energy_view a;
    bool have=energy_pack_at(0,view_ticks(),&a);
    use.view=a;
    if(have)r=a.value;
    bool can=have && (r.source==PACK_BQ || r.source==PACK_BT);
    bool tracking=can && a.learning;
    bool reference=can && r.reference_mah;
    bool past=false;
    if(!reference && !tracking){
        for(unsigned i=1;i<=PACK_HISTORY;i++){
            energy_view h;
            if(!energy_pack_at(i,view_ticks(),&h))break;
            if(h.value.reference_mah){r=h.value;reference=past=true;break;}
        }
    }
    char buf[110];
    lv_obj_t *c=box(p,8,54,464,145,12,PANEL);
    if(reference){
        et(c,15,10,228,&meter_14,SUB,past?ET("上次参考容量","上次參考容量","Prior estimate"):ET("参考容量","參考容量","Capacity estimate"),0);
        snprintf(buf,sizeof buf,"%u mAh",r.reference_mah);
        et(c,14,32,230,&meter_28,ACCENT,buf,0);
        box(c,241,14,1,49,0,LINE);
        et(c,259,10,196,&meter_14,SUB,ET("区间净放出","區間淨放出","Net discharge"),0);
        snprintf(buf,sizeof buf,"%u mAh",r.sample_mah);
        et(c,258,35,196,&meter_24,INK,buf,0);
        snprintf(buf,sizeof buf,"%s   %u%%  →  %u%%",supply(r.source),r.from,r.to);
        et(c,15,78,252,&meter_14,SUB,buf,0);
        snprintf(buf,sizeof buf,ET("覆盖 %u%%","涵蓋 %u%%","Span %u%%"),r.from-r.to);
        et(c,266,78,182,&meter_14,INK,buf,2);
        soc_ruler(c,15,108,434);
        soc_span(r.from,r.to);
    }else if(tracking && r.last<=100){
        unsigned drop=a.learning_from>r.last?a.learning_from-r.last:0;
        et(c,15,10,224,&meter_14,SUB,ET("正在记录放电区间","正在記錄放電區間","Learning discharge"),0);
        snprintf(buf,sizeof buf,"%u%%  →  %u%%",a.learning_from,r.last);
        et(c,15,37,330,&meter_28,INK,buf,0);
        snprintf(buf,sizeof buf,ET("覆盖 %u%%","涵蓋 %u%%","Span %u%%"),drop);
        et(c,292,42,156,&meter_20,ACCENT,buf,2);
        et(c,15,78,430,&meter_14,SUB,a.live?supply(r.source):
             ET("等待新采样","等待新取樣","Waiting for readings"),0);
        soc_ruler(c,15,108,434);
        soc_span(a.learning_from,r.last);
    }else{
        et(c,10,23,444,&meter_20,INK,can?ET("等待合适的放电区间","等待合適的放電區間","Waiting for discharge"):
                ET("需要保护板电量","需要保護板電量","BMS charge level needed"),1);
        et(c,10,70,444,&meter_14,SUB,can?ET("无需特意放空，日常使用即可","無需特意放空，日常使用即可","Use normally. No deep discharge needed."):
                ET("没有可靠百分比时，只统计充入和放出","沒有可靠百分比時，只統計充入和放出","Without a reliable % only transfers are counted"),1);
    }
    const char *a1=past?ET("可能来自其他电池，请核对时间。","可能來自其他電池，請核對時間。","May belong to another pack. Check the date."):
             ET("从 90% 以上连续放电至 30% 以下，覆盖至少 60%。",
                "從 90% 以上連續放電至 30% 以下，涵蓋至少 60%。",
                "From 90% or higher to 30% or less. Minimum span 60%.");
    et(p,12,208,456,&meter_14,past?AMBER:INK,a1,0);
    if(past)use_time(buf,sizeof buf,r.start,r.flags,false);
    else snprintf(buf,sizeof buf,"%s",ET("补电或长时间缺测会中止学习，不改保护参数。","補電或長時間缺測會中止學習，不改保護參數。",
                                         "Gaps or recharge stop learning. No settings changed."));
    et(p,12,234,456,&meter_14,SUB,buf,0);
    use_key(8,266,220,46,ET("看电池统计","看電池統計","Battery totals"),PANEL,INK,&meter_16,1);
    use_key(234,266,238,46,ET("了解算法","瞭解算法","How it works"),SOFT,ACCENT,&meter_16,44);
}
static void use_alert(void){
    incident a;
    bool pending=incident_head(&a);
    visibility(use.alert,pending);
    if(pending && lv_obj_get_style_bg_color(use.alert,0).full!=sol(severity(a.kind)).full)
        lv_obj_set_style_bg_color(use.alert,sol(severity(a.kind)),0);
}
static void use_render(void){
    use.explaining=false;
    if(!use.sheet)return;
    lv_obj_t *p=use.sheet;
    if(use.timer)lv_timer_set_period(use.timer,use.tab==USE_NOW?500:1000);
    lv_obj_clean(p);
#ifdef SOLIS_PORT_ALLOWANCE
    if(use.tab==USE_ALLOWANCE){
        if(use.timer)lv_timer_set_period(use.timer,250);
        unsigned port=use.before_allowance==USE_EVENT?use.picked.port:(unsigned)use.filter;
        qa_open(p,port,use_back);
        return;
    }
#endif
    solis_back(p,use_back,0,0,49,48);
    if(use.tab==USE_EVENT){use_event();return;}
    const char *names[]={ET("流向","流向","Flow"),ET("端口流水","連接埠記錄","Ports"),
                         ET("电池","電池","Battery"),ET("容量学习","容量學習","Capacity"),
                         ET("异常","異常","Alerts")};
    const unsigned tags[]={USE_NOW,USE_FLOW,USE_BATTERY,USE_LEARNING,USE_ALERT};
    const int x[]={52,126,219,301,394,476};
    for(unsigned i=0;i<5;i++){
        bool active=use.tab==tags[i];
        lv_obj_t *label=use_key(x[i],4,x[i+1]-x[i]-4,42,names[i],
                 active?ACTION:PANEL,active?WHITE:SUB,&meter_16,tags[i]);
        if(tags[i]==USE_ALERT)use.alert=box(lv_obj_get_parent(label),63,6,8,8,4,DANGER);
    }
    use_alert();
    if(use.tab==USE_NOW)bus_build();
    else if(use.tab==USE_FLOW)use_list();
    else if(use.tab==USE_BATTERY)use_round();
    else use_learning();
}
static void learning_back(lv_event_t *e){(void)e;use_render();}
static void learning_explain(void){
    use.explaining=true;
    lv_obj_t *p=use.sheet;
    lv_obj_clean(p);
    solis_back(p,learning_back,0,0,48,48);
    et(p,53,11,412,&meter_16,INK,ET("容量怎么计算","容量如何計算","How capacity is estimated"),0);
    const char *l[]={
        ET("每次采样按电流和时间累计，电压用于计算 Wh。","每次取樣按電流和時間累計，電壓用於計算 Wh。","We integrate current and voltage over time."),
        ET("以保护板为先，无保护板时用内置 XT30 计量。","以保護板為先，無保護板時用內建 XT30 計量。","BMS first, then the internal XT30 shunt."),
        ET("后置电池仅作估算，不用 USB 电流相加。","後置電池僅作估算，不將 USB 電流相加。","Rear pack without BMS is an estimate only."),
        ET("参考容量 = 实测净放出 / 电量下降比例","參考容量 = 實測淨放出 / 電量下降比例","Estimate = net mAh / fraction discharged"),
        ET("例  90% 至 30% 放出 6000 mAh，折算 10000 mAh。","例  90% 至 30% 放出 6000 mAh，換算 10000 mAh。",
           "90% to 30% with 6000 mAh gives 10000 mAh."),
        ET("依赖保护板百分比，不代表健康度或额定容量。","依賴保護板百分比，不代表健康度或額定容量。",
           "Based on reported %. Not a health rating.")};
    for(int i=0;i<2;i++){
        lv_obj_t *c=box(p,8,54+i*130,464,124,12,PANEL);
        for(int j=0;j<3;j++)et(c,13,13+j*35,438,&meter_14,j?SUB:INK,l[i*3+j],0);
    }
}
static void use_start(void){
    energy_new_round();use.round=0;
    use_render();
}
static void use_click(lv_event_t *e){
    unsigned cmd=(uintptr_t)lv_event_get_user_data(e);
    if(cmd==USE_ALERT){solis_incident_log(NULL);return;}
    if(cmd<3 || cmd==USE_NOW){
        if(use.tab==cmd)return;
        use.from_bus=false;use.tab=cmd;use.round=0;use.page=0;
    }
    else if(cmd>=10 && cmd<=14){use.filter=(int)cmd-11;use.page=0;}
    else if(cmd>=20 && cmd<=23){
        unsigned i=4*use.page+cmd-20;
        if(i>=use.count)return;
        use.picked=use.row[i];use.tab=USE_EVENT;
    }else if(cmd==31)use.page=0;
    else if(cmd==32 && use.page)use.page--;
    else if(cmd==33 && 4*(use.page+1)<use.count)use.page++;
    else if(cmd==40){
        energy_view tmp;
        if(!energy_pack_at(use.round+1,view_ticks(),&tmp))return;
        use.round++;
    }else if(cmd==41 && use.round)use.round--;
    else if(cmd==42)use.round=0;
    else if(cmd==43){
        solis_confirm(ET("开始新一轮？","開始新一輪？","Start a new round?"),
            ET("保留本轮记录，重新累计。不会改动保护板。","保留本輪記錄，重新累計。不會改動保護板。",
               "Keep this round and start fresh. BMS is unchanged."),use_start);
        return;
    }else if(cmd==44){learning_explain();return;}
    else if(cmd==45){report_detail(&use.nearby,false);return;}
#ifdef SOLIS_PORT_ALLOWANCE
    else if(cmd==46){
        use.before_allowance=use.tab;
        use.tab=USE_ALLOWANCE;
    }
#endif
    else if(cmd>=50 && cmd<=54){
        use.from_bus=true;
        use.tab=cmd==50 && g_sys_config.power_type_idx!=2?USE_BATTERY:USE_FLOW;
        if(cmd>50)use.filter=cmd-51;
        else if(use.tab==USE_FLOW)use.filter=-1;
        use.round=use.page=0;
    }
    else return;
    use_render();
}
static void use_poll(lv_timer_t *t){
    (void)t;
    if(!use.sheet || reports.sheet || use.explaining || civil_ui.sheet ||
       solis_modal_active() || use.tab==USE_EVENT || lv_scr_act()!=lv_obj_get_screen(use.sheet))return;
#ifdef SOLIS_PORT_ALLOWANCE
    if(use.tab==USE_ALLOWANCE){qa_poll();return;}
#endif
    use_alert();
    if(use.tab==USE_NOW){bus_refresh();return;}
    if(use.round || (use.tab!=USE_BATTERY && use.tab!=USE_LEARNING))return;
    energy_view v;
    bool exists=energy_pack_at(0,view_ticks(),&v);
    bool reset=exists!=(use.view.value.source!=0) || v.value.start!=use.view.value.start ||
               v.value.source!=use.view.value.source;
    if(use.tab==USE_LEARNING){
        // SOC updates slowly. Keep the help screen and idle sheet untouched.
        if(reset || v.learning!=use.view.learning || v.learning_from!=use.view.learning_from ||
           v.value.reference_mah!=use.view.value.reference_mah ||
           (v.learning && (v.live!=use.view.live || v.value.last!=use.view.value.last)))use_render();
        return;
    }
    use.view=v;
    if(reset)use_render();
    else if(exists)use_values();
}
static void use_open(unsigned tab,int filter){
    // A related alert may have taken us directly from a log to a different
    // screen. Don't keep a hidden singleton blocking that screen's shortcut.
    if(use.sheet && lv_obj_get_screen(use.sheet)!=lv_scr_act())lv_obj_del(use.sheet);
    if(use.sheet)return;
    use.sheet=box(lv_scr_act(),0,0,480,320,0,PAPER);
    lv_obj_add_flag(use.sheet,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(use.sheet,use_deleted,LV_EVENT_DELETE,NULL);
    use.filter=filter;use.round=use.page=0;use.tab=tab;use.from_bus=false;
    use.timer=lv_timer_create(use_poll,1000,NULL);
    use_render();
}
void solis_energy_log(lv_event_t *e){(void)e;use_open(USE_FLOW,-1);}
void solis_port_log(lv_event_t *e){
    unsigned i=(uintptr_t)lv_event_get_user_data(e);
    if(i<4)use_open(USE_FLOW,i);
}
static void solis_bus_open(lv_event_t *e){(void)e;use_open(USE_NOW,-1);}
#undef et
#undef ET
