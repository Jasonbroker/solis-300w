// Calendar only. No display records or settings fields are edited here.
static struct {
    lv_obj_t *sheet,*slot[5],*word[5],*message,*apply;
    unsigned cursor,n[5],len[5];
    bool replace;
} civil_ui;

static bool clock_fields(uint8_t out[6]){
    for(unsigned i=0;i<5;i++)if(!civil_ui.len[i])return false;
    if(civil_ui.n[0]<2026 || civil_ui.n[0]>2099)return false;
    out[0]=civil_ui.n[0]-2000;
    for(unsigned i=1;i<5;i++)out[i]=civil_ui.n[i];
    out[5]=0;
    return calendar_valid(out);
}
static void clock_preview(void){
    char s[12];
    uint8_t fields[6];
    bool ok=clock_fields(fields);
    for(unsigned i=0;i<5;i++){
        bool chosen=i==civil_ui.cursor;
        lv_obj_t *k=civil_ui.slot[i];
        lv_obj_set_style_border_color(k,sol(ACCENT),0);
        lv_obj_set_style_border_width(k,chosen?2:0,0);
        lv_obj_set_style_text_color(civil_ui.word[i],sol(chosen?ACCENT:INK),0);
        if(!civil_ui.len[i])snprintf(s,sizeof s,"%s",i?"--":"----");
        else snprintf(s,sizeof s,"%0*u",civil_ui.len[i],civil_ui.n[i]);
        lv_label_set_text(civil_ui.word[i],s);
    }
    lv_obj_set_style_bg_color(civil_ui.apply,sol(ok?ACTION:PANEL),0);
    lv_obj_set_style_text_color(lv_obj_get_child(civil_ui.apply,0),sol(ok?WHITE:SUB),0);
    lv_obj_set_style_text_color(civil_ui.message,sol(SUB),0);
    lv_label_set_text(civil_ui.message,ok?ET("只影响后续记录","只影響後續記錄","For new records only"):
        ET("请输入 2026 到 2099 年的日期","請輸入 2026 至 2099 年的日期","Use years 2026 - 2099"));
}
static void clock_deleted(lv_event_t *e){
    if(lv_event_get_target(e)==civil_ui.sheet)civil_ui.sheet=NULL;
}
static void clock_cancel(lv_event_t *e){
    (void)e;
    lv_obj_del(civil_ui.sheet);
}
static void clock_action(lv_event_t *e){
    unsigned code=(uintptr_t)lv_event_get_user_data(e);
    unsigned i=civil_ui.cursor;
    if(code>=20 && code<25){
        civil_ui.cursor=code-20;
        civil_ui.replace=true;
    }else if(code==10){
        if(!civil_ui.len[i] && i)civil_ui.cursor=--i;
        if(civil_ui.len[i])civil_ui.len[i]--;
        civil_ui.n[i]/=10;
        civil_ui.replace=false;
    }else if(code==11){
        civil_ui.cursor=(i+1)%5;
        civil_ui.replace=true;
    }else if(code==12){
        uint8_t fields[6];
        bool valid=clock_fields(fields);
        if(!valid || !wall_manual(fields)){
            lv_obj_set_style_text_color(civil_ui.message,sol(AMBER),0);
            lv_label_set_text(civil_ui.message,
                valid?ET("校时失败，请重试","校時失敗，請重試","Clock write failed"):
                ET("请检查日期和时间","請檢查日期和時間","Check date and time"));
            return;
        }
        energy_clock(view_ticks(),wall_now());
        clock_cancel(e);
        return;
    }else{
        unsigned limit=i?2:4;
        if(civil_ui.replace || civil_ui.len[i]==limit)civil_ui.n[i]=civil_ui.len[i]=0;
        civil_ui.n[i]=civil_ui.n[i]*10+code;civil_ui.len[i]++;
        civil_ui.replace=false;
        if(civil_ui.len[i]==limit && i<4){
            civil_ui.cursor++;
            civil_ui.replace=true;
        }
    }
    clock_preview();
}
void solis_clock_open(lv_event_t *e){
    (void)e;
    if(civil_ui.sheet)return;
    memset(&civil_ui,0,sizeof civil_ui);
    uint32_t stamp=wall_now();
    if(stamp){
        uint8_t fields[6];
        wall_split(stamp,fields);
        for(int i=0;i<5;i++){
            civil_ui.n[i]=fields[i]+(i?0:2000);
            civil_ui.len[i]=i?2:4;
        }
        civil_ui.replace=true;
    }
    lv_obj_t *p=civil_ui.sheet=box(lv_scr_act(),0,0,480,320,0,PAPER);
    lv_obj_add_flag(p,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p,clock_deleted,LV_EVENT_DELETE,NULL);
    solis_back(p,clock_cancel,0,0,48,48);
    et(p,52,11,238,&meter_16,INK,ET("日期与时间","日期與時間","Date and time"),0);
    et(p,290,12,178,&meter_14,SUB,"YYYY / MM / DD   24h",2);
    const int x[]={8,106,173,8,127},w[]={92,61,61,112,107};
    const char *labels[]={ET("年","年","Year"),ET("月","月","Month"),ET("日","日","Day"),
                          ET("时","時","Hour"),ET("分","分","Minute")};
    for(unsigned i=0;i<5;i++){
        lv_obj_t *k=civil_ui.slot[i]=report_key(p,x[i],i<3?51:131,w[i],73,PANEL,clock_action,(void*)(uintptr_t)(20+i));
        et(k,0,6,w[i],&meter_14,SUB,labels[i],1);
        civil_ui.word[i]=et(k,0,30,w[i],&meter_24,INK,"",1);
    }
    civil_ui.message=et(p,6,213,228,&meter_14,SUB,"",1);
    et(p,6,236,228,&meter_14,SUB,ET("手机同步也会校时","手機同步也會校時","Phone sync also sets time"),1);
    civil_ui.apply=report_key(p,8,265,226,48,ACTION,clock_action,(void*)12);
    et(civil_ui.apply,0,12,226,&meter_16,WHITE,ET("设置时间","設定時間","Set time"),1);
    const char *keys[]={"1","2","3","4","5","6","7","8","9",LV_SYMBOL_BACKSPACE,"0",LV_SYMBOL_RIGHT};
    for(unsigned j=0;j<12;j++){
        unsigned cmd=j<9?j+1:j==9?10:j==10?0:11;
        lv_obj_t *k=report_key(p,244+j%3*78,51+j/3*67,72,61,cmd<10?PANEL:SOFT,clock_action,(void*)(uintptr_t)cmd);
        const lv_font_t *font=cmd<10?&meter_24:&lv_font_montserrat_16;
        et(k,0,(61-font->line_height)/2,72,font,cmd<10?INK:ACCENT,keys[j],1);
    }
    clock_preview();
}
