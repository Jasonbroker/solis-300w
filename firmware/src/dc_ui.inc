// The barrel jack and USB3 share a converter. Selecting a tab or typing a
// number never touches it. Only an explicit start or confirmed edit can.
enum dc_mode { DC_IDLE, DC_OUTPUT, DC_INPUT, DC_SOLAR };
static enum dc_mode mode,shown_active;
static bool on_dc,editing_current,editing_live;
static lv_obj_t *dc_tabs[2],*usb_hint,*usb_dc_key,*dc_modes,*mode_keys[3],*dc_power;
static lv_obj_t *dc_hint,*dc_fields,*dc_values[2],*preset_keys[6];
static const uint8_t preset_v[]={5,9,12,19,20,24};
static unsigned draft_mv,draft_ma;
static struct {unsigned mv,ma;bool live;} dc_request;

static enum dc_mode active_dc(void){
    return g_dc_output_on?DC_OUTPUT:g_dc_in_on?DC_INPUT:g_mppt_in_on?DC_SOLAR:DC_IDLE;
}
static void limit_show(lv_obj_t *o,bool show){
    if(show)lv_obj_clear_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
static unsigned dc_ceiling(unsigned mv){
    return port_dc_ma(limits_get(USB_3),mv,DC_CURR_MAX_MA);
}
static void dc_format(char *s,size_t size,unsigned value){
    snprintf(s,size,"%u.%02u",value/1000,value/10%100);
}
static void dc_values_refresh(void){
    unsigned ma=port_dc_ma(limits_get(USB_3),draft_mv,draft_ma);
    for(int i=0;i<2;i++){
        char s[16];
        unsigned value=i?ma:draft_mv;
        if(value)snprintf(s,sizeof s,"%u.%02u %c",value/1000,value/10%100,i?'A':'V');
        else strcpy(s,"-- A");
        home_text(dc_values[i],s);
    }
    for(int i=0;i<6;i++)check(preset_keys[i],draft_mv==1000u*preset_v[i]);
}
static void dc_visibility(void){
    shown_active=active_dc();
    if(shown_active!=DC_IDLE)mode=shown_active;
    for(int i=0;i<2;i++)check(dc_tabs[i],i==on_dc);
    limit_show(lv_obj_get_parent(UI(sw_CH3_LCM)),!on_dc);
    limit_show(usb_dc_key,!on_dc);
    limit_show(usb_hint,!on_dc);
    limit_show(dc_modes,on_dc);
    limit_show(dc_power,on_dc);
    limit_show(dc_hint,on_dc && mode!=DC_OUTPUT);
    limit_show(dc_fields,on_dc && mode==DC_OUTPUT);
    for(int i=0;i<3;i++){
        bool selected=mode==DC_OUTPUT+i;
        check(mode_keys[i],selected);
        bool locked=shown_active && !selected;
        if(locked!=lv_obj_has_state(mode_keys[i],LV_STATE_DISABLED)){
            if(locked)lv_obj_add_state(mode_keys[i],LV_STATE_DISABLED);
            else lv_obj_clear_state(mode_keys[i],LV_STATE_DISABLED);
            lv_obj_set_style_text_color(lv_obj_get_child(mode_keys[i],0),sol(locked?SUB:INK),0);
        }
    }
    check(dc_power,shown_active!=DC_IDLE);
    home_text(lv_obj_get_child(dc_power,0),shown_active?LT("关闭","關閉","Stop"):LT("开启","開啟","Start"));
    dc_values_refresh();
}
static void dc_switch_page(lv_event_t *e){
    on_dc=(intptr_t)lv_event_get_user_data(e)!=0;
    dc_visibility();
}
static void dc_choose(lv_event_t *e){
    if(!active_dc())mode=(enum dc_mode)(intptr_t)lv_event_get_user_data(e);
    dc_visibility();
}
static void dc_unavailable(void){
    solis_confirm(LT("无法开启输出","無法開啟輸出","Output unavailable"),
                  LT("检查 USB3 和功率上限","檢查 USB3 和功率上限","Check USB3 and limits"),NULL);
}
static void dc_confirmed(void){
    if(!detail || current!=2 || !on_dc || mode!=DC_OUTPUT)return;
    if(limits_dc_apply(dc_request.live,dc_request.mv,dc_request.ma)){
        draft_mv=dc_request.mv;
        draft_ma=dc_request.ma;
    }else dc_unavailable();
    dc_visibility();
}
static void dc_confirm(unsigned mv,unsigned ma,bool live){
    unsigned allowed=port_dc_ma(limits_get(USB_3),mv,ma);
    if(!allowed || limits_state(USB_3)==LIMIT_UNKNOWN){dc_unavailable();return;}
    dc_request.mv=mv;dc_request.ma=allowed;dc_request.live=live;
    char msg[48];
    snprintf(msg,sizeof msg,"%u.%02u V     %u.%02u A",mv/1000,mv/10%100,allowed/1000,allowed/10%100);
    solis_confirm(live?LT("调整 DC 输出？","調整 DC 輸出？","Change DC output?"):
                   LT("开启 DC 输出？","開啟 DC 輸出？","Enable DC output?"),msg,dc_confirmed);
}
static void dc_toggle(lv_event_t *e){
    (void)e;
    // A stale Stop button after a conflict must never start a new session.
    if(active_dc()!=shown_active){dc_visibility();return;}
    if(shown_active==DC_OUTPUT)dc_ctrl_set_output(0);
    else if(shown_active==DC_INPUT)input_ctrl_set_dc_in(0);
    else if(shown_active==DC_SOLAR)input_ctrl_set_mppt(0);
    else if(mode==DC_OUTPUT)dc_confirm(draft_mv,draft_ma,false);
    else if(!g_dc_apply_req && !g_input_apply_req){
        if(mode==DC_INPUT)input_ctrl_set_dc_in(1);
        else input_ctrl_set_mppt(1);
    }
    dc_visibility();
}
static void dc_edit(unsigned mv,unsigned ma,bool live){
    if(active_dc()!=(live?DC_OUTPUT:DC_IDLE)){
        dc_visibility();
        dc_unavailable();
        return;
    }
    if(live)dc_confirm(mv,ma,true);
    else{
        draft_mv=mv;
        draft_ma=ma;
        dc_values_refresh();
    }
}
static void dc_quick(lv_event_t *e){
    unsigned mv=(uintptr_t)lv_event_get_user_data(e);
    if(mv!=draft_mv)dc_edit(mv,draft_ma,shown_active==DC_OUTPUT);
}

static unsigned dc_entry(void){
    unsigned value=keypad_units(1000);
    if(editing_current)
        return value>=DC_CURR_MIN_MA && value<=dc_ceiling(draft_mv) && !(value%50)?value:0;
    return value>=DC_VOLT_MIN_MV && value<=DC_VOLT_MAX_MV && !(value%10)?value:0;
}
static void dc_entry_refresh(void){
    lv_label_set_text_fmt(limits_text,"%s %s",*digits?digits:"--",editing_current?"A":"V");
    bool valid=dc_entry()!=0;
    lv_obj_set_style_bg_color(limits_ok,sol(valid?ACTION:SOFT),0);
    lv_obj_t *l=lv_obj_get_child(limits_ok,0);
    lv_obj_set_style_text_color(l,sol(valid?WHITE:SUB),0);
    home_text(l,valid?LT("确定","確定","OK"):LT("检查范围和步进","檢查範圍和步進","Check range & step"));
}
static void dc_input_key(lv_event_t *e){
    int k=(intptr_t)lv_event_get_user_data(e);
    unsigned value=dc_entry();
    if(k==L_OK){
        if(!value)return;
        limit_close(NULL);
        dc_edit(editing_current?draft_mv:value,editing_current?value:draft_ma,editing_live);
        return;
    }
    if(k==L_MINUS || k==L_PLUS){
        if(!value)return;
        unsigned step=editing_current?50:10;
        unsigned lo=editing_current?DC_CURR_MIN_MA:DC_VOLT_MIN_MV;
        unsigned hi=editing_current?dc_ceiling(draft_mv):DC_VOLT_MAX_MV;
        if(k==L_MINUS && value>lo)value-=step;
        if(k==L_PLUS && value<hi)value+=step;
        dc_format(digits,sizeof digits,value);
        replace_digits=true;
    }else keypad_edit(k,editing_current?1:2,2);
    dc_entry_refresh();
}
static void dc_keypad(lv_event_t *e){
    if(limits_layer || active_dc()!=shown_active)return;
    editing_current=(intptr_t)lv_event_get_user_data(e)!=0;
    editing_live=shown_active==DC_OUTPUT;
    unsigned ma=port_dc_ma(limits_get(USB_3),draft_mv,draft_ma);
    if(editing_current && !ma){dc_unavailable();return;}
    dc_format(digits,sizeof digits,editing_current?ma:draft_mv);
    replace_digits=true;
    limit_begin();
    limit_header(editing_current?LT("输出限流","輸出限流","Current limit"):
                 LT("输出电压","輸出電壓","Output voltage"),limit_close);
    lv_obj_align(label(limits_layer,"DC OUT",0,0,SUB),LV_ALIGN_TOP_RIGHT,-16,14);
    lv_obj_t *info=panel(limits_layer,8,48,185,264);
    limits_text=number(info,0,0,INK);
    lv_obj_align(limits_text,LV_ALIGN_TOP_MID,0,31);
    char range[28]="5.00 - 27.30 V";
    if(editing_current){
        unsigned hi=dc_ceiling(draft_mv);
        snprintf(range,sizeof range,"0.20 - %u.%02u A",hi/1000,hi/10%100);
    }
    lv_obj_align(label(info,range,0,0,SUB),LV_ALIGN_TOP_MID,0,82);
    for(int i=0;i<2;i++){
        const char *text=editing_current?(i?"+0.05":"-0.05"):(i?"+0.01":"-0.01");
        limit_button(info,text,8+i*87,132,81,52,SOFT,ACCENT,dc_input_key,i?L_PLUS:L_MINUS);
    }
    limit_button(info,LT("取消","取消","Cancel"),8,208,169,48,SOFT,INK,limit_close,0);
    keypad_buttons(true,dc_input_key);
    limits_ok=limit_button(limits_layer,"",200,264,271,48,ACTION,WHITE,dc_input_key,L_OK);
    dc_entry_refresh();
}

static void dc_controls(void){
    dc_modes=panel(detail,8,139,350,47);
    const char *names[]={"DC OUT","DC IN","MPPT"};
    for(int i=0;i<3;i++){
        lv_obj_t *b=mode_keys[i]=limit_button(dc_modes,names[i],3+115*i,3,114,41,PANEL,INK,dc_choose,DC_OUTPUT+i);
        lv_obj_set_style_bg_color(b,sol(SOFT),LV_STATE_CHECKED);
    }
    dc_power=limit_button(detail,"",365,139,107,47,ACTION,WHITE,dc_toggle,0);
    lv_obj_set_style_bg_color(dc_power,sol(WARN),LV_STATE_CHECKED);
    dc_hint=panel(detail,8,193,464,119);
    lv_obj_t *warning=limit_label(dc_hint,lang_dc_input_warning(),0,0,AMBER);
    lv_obj_set_width(warning,440);
    lv_obj_set_style_text_align(warning,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_center(warning);
    dc_fields=panel(detail,8,193,464,119);
    lv_obj_set_style_bg_opa(dc_fields,LV_OPA_TRANSP,0);
    lv_obj_clear_flag(dc_fields,LV_OBJ_FLAG_CLICKABLE);
    for(int i=0;i<2;i++){
        lv_obj_t *b=panel(dc_fields,i*235,0,229,63);
        lv_obj_add_event_cb(b,dc_keypad,LV_EVENT_CLICKED,(void *)(intptr_t)i);
        lv_obj_set_style_bg_color(b,sol(LINE),LV_STATE_PRESSED);
        limit_label(b,i?LT("限流","限流","Limit"):LT("电压","電壓","Volt"),12,21,SUB);
        dc_values[i]=number(b,0,0,INK);
        lv_obj_align(dc_values[i],LV_ALIGN_RIGHT_MID,-37,0);
        lv_obj_t *arrow=label(b,LV_SYMBOL_RIGHT,0,0,ACCENT);
        lv_obj_set_style_text_font(arrow,&lv_font_montserrat_16,0);
        lv_obj_align(arrow,LV_ALIGN_RIGHT_MID,-12,0);
    }
    for(int i=0;i<6;i++){
        char text[8];
        snprintf(text,sizeof text,"%uV",preset_v[i]);
        preset_keys[i]=limit_button(dc_fields,text,i*78,70,73,49,PANEL,ACCENT,dc_quick,preset_v[i]*1000);
        lv_obj_set_style_bg_color(preset_keys[i],sol(SOFT),LV_STATE_CHECKED);
    }
}
static void channel_three(void){
    mode=active_dc();
    on_dc=mode!=DC_IDLE;
    if(!on_dc)mode=DC_OUTPUT;
    draft_mv=g_dc_volt_mv;
    draft_ma=g_dc_curr_ma;
    live_card(2);
    dc_tabs[0]=limit_button(detail,"USB3",55,4,83,39,PAPER,INK,dc_switch_page,0);
    dc_tabs[1]=limit_button(detail,"DC 5.5",141,4,91,39,PAPER,INK,dc_switch_page,1);
    for(int i=0;i<2;i++)lv_obj_set_style_bg_color(dc_tabs[i],sol(PANEL),LV_STATE_CHECKED);
    UI(sw_CH3_LCM)=choice("Low current",8,140,229,54,0,sw_ch3_lcm_value_cb);
    usb_dc_key=limit_button(detail,"DC 5.5   >",243,140,229,54,PANEL,ACCENT,dc_switch_page,1);
    usb_hint=panel(detail,8,201,464,110);
    lv_obj_align(limit_label(usb_hint,LT("第三路共用功率和电流上限","第三路共用功率和電流上限",
        "USB3 and DC share the same limits"),0,0,SUB),LV_ALIGN_CENTER,0,0);
    dc_controls();
}
