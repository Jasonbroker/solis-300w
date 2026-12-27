// A what-if preview for the draft only. No PDO / cable detection or writes.
// Return hundredths of a watt. 1 IBUS step = 50 mA = 5 hundredths of an amp.
static unsigned test_volts,test_amps;
static lv_obj_t *budget_keys[7],*budget_value[2],*budget_cause[2];
static const uint8_t budget_choices[]={5,9,12,15,20,3,5};
enum budget_cap { SAMPLE_CABLE, SAMPLE_POWER, SAMPLE_BUS };
static unsigned budget_limit(port_limits p,bool out,unsigned volts,unsigned amps,int *reason){
    unsigned watts=out?p.out_w:p.in_w,bus=out?p.out_bus:p.in_bus;
    unsigned value=volts*amps*100;
    *reason=SAMPLE_CABLE;
    if(bus && volts*bus*5<value){value=volts*bus*5;*reason=SAMPLE_BUS;}
    if(watts*100<=value){value=watts*100;*reason=SAMPLE_POWER;}
    return value;
}
static void budget_refresh(void){
    for(int i=0;i<7;i++){
        bool on=budget_choices[i]==(i<5?test_volts:test_amps);
        lv_obj_set_style_bg_color(budget_keys[i],sol(on?SOFT:PANEL),0);
        lv_obj_set_style_text_color(lv_obj_get_child(budget_keys[i],0),sol(on?ACCENT:SUB),0);
        lv_obj_set_style_border_width(budget_keys[i],on?2:0,0);
    }
    const char *reason[]={LT("受试算电流限制","受試算電流限制","Test current"),
        LT("受功率设置限制","受功率設定限制","Power setting"),
        LT("受端口限流限制","受連接埠限流限制","Port limit")};
    for(int i=0;i<2;i++){
        int cause;
        unsigned cap=budget_limit(draft_limits,i,test_volts,test_amps,&cause);
        lv_label_set_text_fmt(budget_value[i],"%u.%02u W",cap/100,cap%100);
        home_text(budget_cause[i],reason[cause]);
    }
}
static void budget_pick(lv_event_t *e){
    int i=(intptr_t)lv_event_get_user_data(e);
    if(i<5)test_volts=budget_choices[i];
    else test_amps=budget_choices[i];
    budget_refresh();
}
static void budget_open(lv_event_t *e){
    (void)e;
    if(saving_limits)return;
    if(!port_limits_valid(draft_limits)){
        lv_event_send(limit_keys[draft_limits.in_bus?3:2],LV_EVENT_CLICKED,NULL);return;
    }
    limit_page_title(LT("功率试算","功率試算","Power estimate"),limit_up);
    test_volts=20;test_amps=3;
    lv_obj_t *note=limit_label(limits_layer,LT("仅试算，不更改输出","僅試算，不變更輸出","Preview only"),0,0,SUB);
    lv_obj_set_style_text_font(note,&meter_14,0);
    lv_obj_align(note,LV_ALIGN_TOP_RIGHT,-15,14);
    for(int i=0;i<2;i++){
        lv_obj_t *box=panel(limits_layer,8+235*i,48,229,102);
        limit_label(box,i?"OUT":"IN",13,9,i?GREEN:AMBER);
        budget_value[i]=number(box,0,0,INK);
        lv_obj_set_style_text_font(budget_value[i],&meter_28,0);
        lv_obj_align(budget_value[i],LV_ALIGN_TOP_MID,0,30);
        budget_cause[i]=limit_label(box,"",0,0,SUB);
        lv_obj_set_style_text_font(budget_cause[i],&meter_14,0);
        lv_obj_align(budget_cause[i],LV_ALIGN_TOP_MID,0,73);
    }
    for(int i=0;i<7;i++){
        char s[12];
        snprintf(s,sizeof s,"%u %c",budget_choices[i],i<5?'V':'A');
        int half=i>=5;
        lv_obj_t *k=budget_keys[i]=limit_button(limits_layer,s,8+(half?(i-5)*235:i*94),158+half*56,half?229:88,49,PANEL,INK,budget_pick,i);
        lv_obj_set_style_border_color(k,sol(ACCENT),0);
    }
    lv_obj_t *help=limit_label(limits_layer,LT("按当前草稿计算，未计入协议、线材和电池限制",
       "按目前草稿計算，未計入協議、線材和電池限制","Draft only. PD, cable and battery can lower it."),0,0,SUB);
    lv_obj_set_style_text_font(help,&meter_14,0);
    lv_obj_align(help,LV_ALIGN_TOP_MID,0,281);
    budget_refresh();
}
