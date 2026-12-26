// All edits stay local until Save. The port's bus task owns the I2C transaction.
static lv_obj_t *limits_layer,*limits_tile,*limits_summary[2],*limits_text,*limits_ok;
static lv_obj_t *limit_keys[6],*limits_save,*limits_title;
static port_limits draft_limits;
static bool saving_limits,replace_digits;
static int focus_limit;
static char digits[8];

#define LT(a,b,c) solis_tr(a,b,c)
static lv_obj_t *limit_label(lv_obj_t *parent,const char *s,int x,int y,int role){
    lv_obj_t *l=label(parent,s,x,y,role);
    lv_obj_set_style_text_font(l,solis_menu_font(),0);
    return l;
}
static lv_obj_t *limit_button(lv_obj_t *parent,const char *s,int x,int y,int w,int h,
                              int bg,int fg,lv_event_cb_t cb,int id){
    lv_obj_t *b=panel(parent,x,y,w,h);
    lv_obj_set_style_bg_color(b,sol(bg),0);
    lv_obj_set_style_bg_color(b,sol(LINE),LV_STATE_PRESSED);
    lv_obj_t *l=limit_label(b,s,0,0,fg);
    lv_obj_center(l);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,(void *)(intptr_t)id);
    return b;
}
static void limit_summary(void){
    port_limits v=limits_get(current);
    lv_label_set_text_fmt(limits_summary[0],"%uW",v.in_w);
    lv_label_set_text_fmt(limits_summary[1],"%uW",v.out_w);
    bool bad=limits_state(current)==LIMIT_UNKNOWN;
    lv_label_set_text(limits_title,bad?LT("未核实","未核實","Unverified"):LT("功率设置","功率設定","Limits"));
    lv_obj_set_style_text_color(limits_title,sol(bad?DANGER:ACCENT),0);
}
static void limit_grid(void);
static uint8_t *limit_value(int i){
    uint8_t *field[]={&draft_limits.in_w,&draft_limits.out_w,&draft_limits.in_bus,
                      &draft_limits.out_bus,&draft_limits.in_bat,&draft_limits.out_bat};
    return field[i];
}
static const char *limit_name(int row){
    const char *names[]={LT("功率上限","功率上限","Power"),LT("端口限流","連接埠限流","Port limit"),
        LT("支路限流","支路限流","Branch limit")};
    return names[row];
}
static void limit_format(char *buf,size_t n,int row,unsigned code){
    if(row==0)snprintf(buf,n,"%u",code);
    if(row==1)snprintf(buf,n,"%u.%02u",code/20,code%20*5);
    if(row==2)snprintf(buf,n,"%u.%u",code/10,code%10);
}
static void limit_close(lv_event_t *e){
    (void)e;
    if(saving_limits)return;
    lv_obj_del(limits_layer);limits_layer=NULL;
    limit_summary();
}
static void limit_up(lv_event_t *e){(void)e;limit_grid();}
static void limit_header(const char *s,lv_event_cb_t cb){
    lv_obj_clean(limits_layer);
    solis_back(limits_layer,cb,0,0,51,46);
    limit_label(limits_layer,s,53,13,INK);
}
// Parse fixed point without floats or rounding off-grid values up.
static unsigned limit_code(void){
    unsigned v=0,scale=0;
    for(const char *p=digits;*p;p++){
        if(*p=='.'){scale=1;continue;}
        v=10*v+(*p-'0');
        if(scale)scale*=10;
    }
    if(!scale)scale=1;
    unsigned steps=focus_limit<2?1:focus_limit<4?20:10;
    if((v*steps)%scale)return 0;
    unsigned code=v*steps/scale;
    const unsigned ceiling[]={100,100,100,140,90,90};
    if(code>ceiling[focus_limit] || (steps==20 && code<4))return 0;
    return code;
}
static void limit_key_refresh(void){
    lv_label_set_text_fmt(limits_text,"%s %s",digits[0]?digits:"--",focus_limit<2?"W":"A");
    bool valid=limit_code()!=0;
    lv_obj_set_style_bg_color(limits_ok,sol(valid?ACTION:SOFT),0);
    lv_obj_t *l=lv_obj_get_child(limits_ok,0);
    lv_obj_set_style_text_color(l,sol(valid?WHITE:SUB),0);
    lv_label_set_text(l,valid?LT("确定","確定","OK"):LT("检查范围和步进","檢查範圍和步進","Check range & step"));
}
enum { L_POINT=10,L_DEL,L_MINUS,L_PLUS,L_AUTO,L_OK };
static void limit_input(lv_event_t *e){
    int k=(intptr_t)lv_event_get_user_data(e),row=focus_limit/2;
    unsigned v=limit_code();
    if(k==L_OK){
        if(v){*limit_value(focus_limit)=v;limit_grid();}
        return;
    }
    if(k==L_AUTO){
        draft_limits.in_bus=draft_limits.out_bus=0;limit_grid();return;
    }
    if(k==L_PLUS || k==L_MINUS){
        unsigned min=row==1?4:1,max=row==0||focus_limit==2?100:row==1?140:90;
        if(!v)v=min;
        else if(k==L_PLUS && v<max)v++;
        else if(k==L_MINUS && v>min)v--;
        limit_format(digits,sizeof digits,row,v);
        replace_digits=true;
    }else{
        if(k==L_POINT && !row)return;
        if(replace_digits)digits[0]=0;
        replace_digits=false;
        int n=strlen(digits);
        char *dot=strchr(digits,'.');
        if(k==L_DEL){if(n)digits[n-1]=0;}
        else if(k==L_POINT){
            if(dot)return;
            if(!n)digits[n++]='0';
            digits[n++]='.';digits[n]=0;
        }else{
            if(dot && digits+n-dot>(row==1?2:1))return;
            if(!dot && n>=(row?1:3))return;
            digits[n++]='0'+k;digits[n]=0;
        }
    }
    limit_key_refresh();
}
static void limit_pad(lv_event_t *e){
    if(saving_limits)return;
    focus_limit=(intptr_t)lv_event_get_user_data(e);
    int row=focus_limit/2;
    unsigned code=*limit_value(focus_limit);
    if(code)limit_format(digits,sizeof digits,row,code);
    else digits[0]=0;
    replace_digits=true;
    limit_header(limit_name(row),limit_up);
    lv_obj_align(label(limits_layer,focus_limit%2?"OUT":"IN",0,0,focus_limit%2?GREEN:AMBER),LV_ALIGN_TOP_RIGHT,-16,14);
    lv_obj_t *info=panel(limits_layer,8,48,185,264);
    limits_text=number(info,0,0,INK);
    lv_obj_align(limits_text,LV_ALIGN_TOP_MID,0,28);
    const char *ranges[]={"1 - 100 W","1 - 100 W","0.20 - 5.00 A","0.20 - 7.00 A","0.1 - 9.0 A","0.1 - 9.0 A"};
    lv_obj_align(label(info,ranges[focus_limit],0,0,SUB),LV_ALIGN_TOP_MID,0,87);
    lv_obj_align(label(info,((const char *[]){"1 W / step","0.05 A / step","0.1 A / step"})[row],0,0,SUB),LV_ALIGN_TOP_MID,0,114);
    for(int j=0;j<2;j++){
        lv_obj_t *b=limit_button(info,j?"+":"-",12+84*j,156,77,44,SOFT,INK,limit_input,j?L_PLUS:L_MINUS);
        lv_obj_add_event_cb(b,limit_input,LV_EVENT_LONG_PRESSED_REPEAT,(void *)(intptr_t)(j?L_PLUS:L_MINUS));
    }
    if(row==1)limit_button(info,LT("双向恢复自动","雙向恢復自動","Auto IN + OUT"),6,210,173,46,PANEL,ACCENT,limit_input,L_AUTO);
    else lv_obj_align(limit_label(info,row?LT("本路电池侧","本路電池側","Battery side"):LT("本通道","本通道","This channel"),0,0,SUB),LV_ALIGN_TOP_MID,0,223);
    for(int j=0;j<12;j++){
        const int codes[]={1,2,3,4,5,6,7,8,9,L_POINT,0,L_DEL};
        const char *keys[]={"1","2","3","4","5","6","7","8","9",".","0",LV_SYMBOL_BACKSPACE};
        if(!row && j==9)continue;
        lv_obj_t *b=limit_button(limits_layer,keys[j],200+j%3*92,48+j/3*54,87,49,PANEL,INK,limit_input,codes[j]);
        lv_obj_set_style_text_font(lv_obj_get_child(b,0),&lv_font_montserrat_24,0);
    }
    limits_ok=limit_button(limits_layer,"",200,264,271,48,ACTION,WHITE,limit_input,L_OK);
    limit_key_refresh();
}
static void limit_update(void){
    if(!saving_limits)return;
    enum limit_state state=limits_state(current);
    if(state==LIMIT_WAIT)return;
    saving_limits=false;
    if(state==LIMIT_OK){limit_close(NULL);return;}
    lv_label_set_text(lv_obj_get_child(limits_save,0),state==LIMIT_DC_ON?"DC / MPPT ON":
        state==LIMIT_UNKNOWN?LT("未核实，请重试","未核實，請重試","Unverified - retry"):
        LT("写入失败，已恢复","寫入失敗，已恢復","Failed - restored"));
}
static void limit_commit(lv_event_t *e){
    (void)e;
    if(saving_limits)return;
    if(!port_limits_valid(draft_limits)){
        lv_event_send(limit_keys[draft_limits.in_bus?3:2],LV_EVENT_CLICKED,NULL);return;
    }
    saving_limits=true;
    lv_label_set_text(lv_obj_get_child(limits_save,0),LT("正在核实","正在核實","Verifying"));
    limits_request(current,draft_limits);
    limit_update();
}
static void limit_reset(lv_event_t *e){
    (void)e;if(saving_limits)return;
    draft_limits=(port_limits)PORT_DEFAULTS;
    limit_grid();
}
static void limit_grid(void){
    char s[64];
    snprintf(s,sizeof s,"%s  /  %s",((const char *[]){"USB1","USB2","USB3 + DC"})[current],
        LT("功率设置","功率設定","Limits"));
    limit_header(s,limit_close);
    limit_button(limits_layer,LT("恢复默认","恢復預設","Defaults"),356,2,116,43,PAPER,ACCENT,limit_reset,0);
    for(int j=0;j<2;j++)lv_obj_align(label(limits_layer,j?"OUT":"IN",0,0,j?GREEN:AMBER),LV_ALIGN_TOP_MID,-18+163*j,52);
    for(int r=0;r<3;r++){
        int y=80+r*57;
        limit_label(limits_layer,limit_name(r),15,y+4,INK);
        label(limits_layer,((const char *[]){"POWER","IBUS","IBAT"})[r],16,y+29,SUB);
        for(int col=0;col<2;col++){
            int i=2*r+col;
            unsigned code=*limit_value(i);
            limit_format(s,sizeof s,r,code);
            strcat(s,r?" A":" W");
            const char *t=code?s:*limit_value(i^1)?LT("待设置","待設定","Required"):LT("自动","自動","Auto");
            lv_obj_t *b=limit_keys[i]=limit_button(limits_layer,t,144+166*col,y,161,52,PANEL,INK,limit_pad,i);
            if(code)lv_obj_set_style_text_font(lv_obj_get_child(b,0),&lv_font_montserrat_24,0);
        }
    }
    limit_button(limits_layer,LT("取消","取消","Cancel"),8,259,190,53,PANEL,INK,limit_close,0);
    limits_save=limit_button(limits_layer,port_limits_valid(draft_limits)?LT("保存","儲存","Save"):
        LT("补全端口限流","補全連接埠限流","Set both limits"),205,259,267,53,ACTION,WHITE,limit_commit,0);
}
static void limit_open(lv_event_t *e){
    (void)e;
    if(limits_layer)return;
    draft_limits=limits_get(current);
    limits_layer=panel(detail,0,0,480,320);
    lv_obj_set_style_radius(limits_layer,0,0);
    lv_obj_set_style_bg_color(limits_layer,sol(PAPER),0);
    limit_grid();
}
static void limit_card(void){
    limits_tile=panel(detail,313,48,159,84);
    lv_obj_set_style_bg_color(limits_tile,sol(SOFT),0);
    lv_obj_set_style_bg_color(limits_tile,sol(LINE),LV_STATE_PRESSED);
    lv_obj_add_event_cb(limits_tile,limit_open,LV_EVENT_CLICKED,NULL);
    limits_title=limit_label(limits_tile,"",12,5,ACCENT);
    lv_obj_t *arrow=label(limits_tile,LV_SYMBOL_RIGHT,130,8,ACCENT);
    lv_obj_set_style_text_font(arrow,&lv_font_montserrat_16,0);
    for(int i=0;i<2;i++){
        label(limits_tile,i?"OUT":"IN",12+74*i,32,i?GREEN:AMBER);
        limits_summary[i]=label(limits_tile,"",12+74*i,55,INK);
    }
    limit_summary();
}
#undef LT

// USB3 and the barrel jack share one converter. Tabs only change visibility.
static lv_obj_t *dc_tabs[2],*usb_hint,*dc_hint,*usb_dc_key;
static bool on_dc;
static lv_obj_t *dc_step_panel,*dc_steps[2];

static void choose_dc_step(lv_event_t *e){
    dc_step_mv=e?(uintptr_t)lv_event_get_user_data(e):DC_FINE_MV;
    for(int i=0;i<2;i++){
        bool selected=dc_step_mv==(i?DC_VOLT_STEP_MV:DC_FINE_MV);
        lv_obj_set_style_bg_color(dc_steps[i],sol(selected?ACTION:SOFT),0);
        lv_obj_set_style_text_color(lv_obj_get_child(dc_steps[i],0),sol(selected?WHITE:INK),0);
    }
}
static void limit_show(lv_obj_t *o,bool show){
    if(show)lv_obj_clear_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
static void dc_visibility(void){
    for(unsigned i=0;i<2;i++)lv_obj_set_style_bg_color(dc_tabs[i],sol(i==on_dc?PANEL:PAPER),0);
    limit_show(lv_obj_get_parent(UI(sw_CH3_LCM)),!on_dc);
    limit_show(usb_dc_key,!on_dc);
    limit_show(usb_hint,!on_dc);
    limit_show(lv_obj_get_parent(UI(sw_DC_OUT)),on_dc);
    limit_show(lv_obj_get_parent(UI(sw_DC_IN)),on_dc && !g_dc_output_on);
    limit_show(lv_obj_get_parent(UI(sw_MPPT)),on_dc && !g_dc_output_on);
    limit_show(dc_hint,on_dc && !g_dc_output_on);
    limit_show(UI(cont__CH3_FRC),on_dc && g_dc_output_on);
    limit_show(dc_step_panel,on_dc && g_dc_output_on);
}
static void dc_switch_page(lv_event_t *e){
    on_dc=(intptr_t)lv_event_get_user_data(e)!=0;
    dc_visibility();
}
static void channel_three(void){
    on_dc=g_dc_output_on || g_dc_in_on || g_mppt_in_on;
    live_card(2);
    dc_tabs[0]=limit_button(detail,"USB3",55,4,83,39,PANEL,INK,dc_switch_page,0);
    dc_tabs[1]=limit_button(detail,"DC 5.5",141,4,91,39,PAPER,INK,dc_switch_page,1);
    UI(sw_CH3_LCM)=choice("Low current",8,140,229,54,0,sw_ch3_lcm_value_cb);
    usb_dc_key=limit_button(detail,"DC 5.5   >",243,140,229,54,PANEL,ACCENT,dc_switch_page,1);
    usb_hint=panel(detail,8,201,464,110);
    lv_obj_align(limit_label(usb_hint,solis_tr("第三路共用功率和电流上限","第三路共用功率和電流上限",
        "USB3 and DC share the same limits"),0,0,SUB),LV_ALIGN_CENTER,0,0);
    UI(sw_DC_OUT)=choice("DC OUT",8,138,150,45,g_dc_output_on,sw_dc_out_value_cb);
    UI(sw_DC_IN)=choice("DC IN",165,138,150,45,g_dc_in_on,sw_dc_in_value_cb);
    UI(sw_MPPT)=choice("MPPT",322,138,150,45,g_mppt_in_on,sw_mppt_value_cb);
    dc_step_panel=panel(detail,165,138,307,45);
    limit_label(dc_step_panel,solis_tr("电压步进","電壓步進","V step"),12,12,SUB);
    for(int i=0;i<2;i++)
        dc_steps[i]=limit_button(dc_step_panel,i?"0.10 V":"0.01 V",102+101*i,3,98,39,
                                 SOFT,INK,choose_dc_step,i?DC_VOLT_STEP_MV:DC_FINE_MV);
    choose_dc_step(NULL);
    UI(label_DCIN)=lv_obj_get_parent(UI(sw_DC_IN));
    dc_hint=panel(detail,8,190,464,122);
    UI(label_VIN_TISHI)=limit_label(dc_hint,lang_dc_input_warning(),0,0,AMBER);
    lv_obj_set_width(UI(label_VIN_TISHI),440);
    lv_obj_set_style_text_align(UI(label_VIN_TISHI),LV_TEXT_ALIGN_CENTER,0);
    lv_obj_center(UI(label_VIN_TISHI));
}
