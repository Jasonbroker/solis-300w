// Tap the curve to inspect one recorded point. Do not re-render the full
// graph or recompute the series while moving the readout.
static lv_obj_t *log_help,*stats_name[3],*needle,*log_note,*log_counter,*log_clock;
static int cursor=-1;
static uint8_t log_shade[WIDTH+1];
static int start_column;
// Precompute once per sample so a tiny marker update doesn't walk 512 points.
static void make_log_fill(int count){
    start_column=line[0].x-LEFT;
    for(int i=1;i<count;i++){
        int x=line[i-1].x;
        int w=line[i].x-x;
        if(!w)continue;
        int y=line[i-1].y;
        int dy=line[i].y-y;
        for(int t=0;t<w;t++)log_shade[x+t-LEFT]=y+dy*t/w;
    }
    log_shade[line[count-1].x-LEFT]=line[count-1].y;
}
static void draw_log_fill(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(plot,&a);
    int origin=a.x1+LEFT;
    int end=LV_MIN(WIDTH,ctx->clip_area->x2-origin);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=sol(ACCENT);
    d.bg_opa=LV_OPA_10;
    for(int x=LV_MAX(start_column,ctx->clip_area->x1-origin);x<=end;){
        int next=x+1;
        while(next<=end && log_shade[next]==log_shade[x])next++;
        lv_area_t r={origin+x,a.y1+log_shade[x],origin+next-1,a.y1+TOP+HEIGHT-1};
        if(r.y1<=r.y2 && _lv_area_is_on(&r,ctx->clip_area))lv_draw_rect(ctx,&d,&r);
        x=next;
    }
}
static void clock_text(char *s,size_t n,unsigned mins){
    snprintf(s,n,"%u:%02u",mins/60,mins%60);
}
static void log_point(int picked){
    const vc_group_t *g=&g_vc_state.groups[g_vc_state.view_group];
    unsigned n=LV_MIN(g->count,VC_MAX_POINTS);
    if(!n)return;
    cursor=(picked>=0 && (unsigned)picked<n)?picked:-1;
    unsigned i=cursor<0?n-1:(unsigned)cursor;
    int mv=g->points[i].volt_mv;
    int mah=g->points[i].cap_uah/1000;
    if(mv>0)lv_label_set_text_fmt(stats[0],"%d.%03d V",mv/1000,mv%1000);
    else lv_label_set_text(stats[0],"-- V");
    lv_obj_set_style_text_font(stats[1],mah>=10000?&meter_20:&meter_24,0);
    lv_label_set_text_fmt(stats[1],"%d mAh",mah);
    if(timed_axis){
        char s[18];
        clock_text(s,sizeof s,minute_at[i]);
        lv_label_set_text(stats[2],s);
    }else lv_label_set_text_fmt(stats[2],"%u / %u",i+1,n);
    lv_label_set_text(stats_name[2],timed_axis?
       solis_tr("用时 h:mm","用時 h:mm","Time h:mm"):solis_tr("采样序号","採樣序號","Sample no."));
    lv_obj_set_style_text_color(stats[2],sol(cursor>=0?AMBER:INK),0);
    if(!table){
        lv_obj_set_style_bg_color(marker,sol(cursor>=0?AMBER:ACCENT),0);
        lv_obj_set_pos(marker,line[i].x-4,line[i].y-4);
        visible(needle,cursor>=0);
        if(cursor>=0)lv_obj_set_x(needle,line[i].x);
    }
}
static void plot_pick(int x){
    const vc_group_t *g=&g_vc_state.groups[g_vc_state.view_group];
    int n=LV_MIN(g->count,VC_MAX_POINTS);
    if(n<2 || table)return;
    int nearest=0,distance=1000;
    for(int i=0;i<n;i++){
        int d=LV_ABS(line[i].x-x);
        if(d<=distance){distance=d;nearest=i;}
    }
    log_point((nearest==cursor || nearest==n-1)?-1:nearest);
}
static void plot_click(lv_event_t *e){
    lv_indev_t *indev=lv_indev_get_act();
    if(!indev)return;
    lv_point_t p;
    lv_indev_get_point(indev,&p);
    lv_area_t box;
    lv_obj_get_coords(lv_event_get_target(e),&box);
    plot_pick(p.x-box.x1);
}
static void log_help_close(lv_event_t *e){
    (void)e;
    lv_obj_del(log_help);
    log_help=NULL;
}
static void log_help_open(lv_event_t *e){
    (void)e;
    if(log_help)return;
    log_help=box(chart_screen,0,0,480,320,0,PAPER);
    lv_obj_add_flag(log_help,LV_OBJ_FLAG_CLICKABLE);
    solis_back(log_help,log_help_close,0,0,52,45);
    text(log_help,solis_tr("记录说明","記錄說明","About this log"),55,11,&meter_20,INK);
    unsigned gi=g_vc_state.view_group;
    const log_timing *t=&timing[gi];
    bool known=t->tag==LOG_TIME_V1;
    const char *source=(!known || !t->sources)?"--":t->sources==2?"BQ":t->sources==4?"XT30":
        t->sources==8?solis_tr("估算","估算","Estimated"):solis_tr("混合来源","混合來源","Mixed");
    lv_obj_t *reading=box(log_help,8,48,464,69,12,PANEL);
    char top[160];
    snprintf(top,sizeof top,solis_tr("第 %u 组    %u / 512 点     电流来源  %s",
        "第 %u 組    %u / 512 點     電流來源  %s","Log %u    %u / 512      Current  %s"),
        gi+1,g_vc_state.groups[gi].count,source);
    text(reading,top,14,9,&meter_16,INK);
    if(!known)snprintf(top,sizeof top,"%s",solis_tr("无计时数据，横轴采用采样序号","無計時資料，橫軸採用採樣序號","No timestamps. Axis shows sample numbers."));
    else if(t->limited)snprintf(top,sizeof top,"%s",solis_tr("已达到累计电量显示上限","已達到累計電量顯示上限","Charge counter reached its limit."));
    else if(!t->cell_count)snprintf(top,sizeof top,"%s",solis_tr("串数设置有变化，请分段查看","串數設定有變化，請分段查看","Series count changed during recording."));
    else snprintf(top,sizeof top,solis_tr("按 %uS 求均压     缺测约 %u 秒，不计入电量",
        "按 %uS 求均壓     缺測約 %u 秒，不計入電量","%uS average    ~%u s not integrated"),t->cell_count,(unsigned)t->missing_sec);
    text(reading,top,14,39,&meter_14,SUB);
    const char *names[]={solis_tr("读图","讀圖","Curve"),solis_tr("电量","電量","Total"),solis_tr("保存","保存","Storage")};
    const char *notes[]={
        solis_tr("轻点曲线看读数。用时从开始记录算起，取整到分钟。",
         "輕點曲線看讀數。用時從開始記錄算起，取整到分鐘。",
         "Tap the curve for a sample. Time is rounded to minutes from start."),
        solis_tr("充入和放出都计入合计，不代表电池剩余电量。",
         "充入和放出都計入合計，不代表電池剩餘電量。",
         "Both charging and discharging add to the total. This is not remaining charge."),
        solis_tr("四组曲线分别保存到 SPI，满 512 点停止。",
         "四組曲線分別儲存到 SPI，滿 512 點停止。",
         "Four logs on SPI flash. Each stops at 512 samples.")};
    for(int i=0;i<3;i++){
        lv_obj_t *row=box(log_help,8,123+i*64,464,59,11,PANEL);
        text(row,names[i],13,19,&meter_14,ACCENT);
        lv_obj_t *line=text(row,notes[i],89,0,&meter_14,INK);
        lv_obj_set_width(line,363);
        lv_label_set_long_mode(line,LV_LABEL_LONG_WRAP);
        lv_obj_align(line,LV_ALIGN_LEFT_MID,88,0);
    }
}
