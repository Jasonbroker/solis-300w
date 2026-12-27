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
    lv_obj_set_style_text_font(l,&meter_16,0);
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
    lv_label_set_text(limits_title,bad?LT("未核实","未核實","Unverified"):current==USB_3?LT("共用上限","共用上限","USB + DC"):
        meter_style()?LT("功率上限","功率上限","Power limits"):LT("功率设置","功率設定","Limits"));
    lv_obj_set_style_text_color(limits_title,sol(bad?DANGER:ACCENT),0);
}
static void limit_grid(void);
static uint8_t *limit_member(port_limits *p,int i){
    uint8_t *field[]={&p->in_w,&p->out_w,&p->in_bus,&p->out_bus,&p->in_bat,&p->out_bat};
    return field[i];
}
static uint8_t *limit_value(int i){return limit_member(&draft_limits,i);}
static const char *limit_name(int row){
    const char *names[]={LT("功率上限","功率上限","Power"),LT("端口限流","連接埠限流","Port limit"),
        LT("本路电池限流","本路電池限流","Branch limit")};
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
static void limit_page_title(const char *name,lv_event_cb_t cb){
    char title[80];
    const char *ports[]={"USB1","USB2","USB3 + DC"};
    snprintf(title,sizeof title,"%s  /  %s",ports[current],name);
    limit_header(title,cb);
}
// Parse fixed point without floats or rounding off-grid values up.
static unsigned keypad_units(unsigned steps){
    unsigned v=0,scale=0;
    for(const char *p=digits;*p;p++){
        if(*p=='.'){scale=1;continue;}
        v=10*v+(*p-'0');
        if(scale)scale*=10;
    }
    if(!scale)scale=1;
    if((v*steps)%scale)return 0;
    return v*steps/scale;
}
static unsigned limit_code(void){
    unsigned steps=focus_limit<2?1:focus_limit<4?20:10;
    unsigned code=keypad_units(steps);
    const unsigned ceiling[]={100,100,100,140,90,90};
    if(code>ceiling[focus_limit] || (steps==20 && code<4))return 0;
    return code;
}
static void limit_key_refresh(void){
    bool automatic=meter_style() && focus_limit/2==1 && !*digits &&
                   !draft_limits.in_bus && !draft_limits.out_bus;
    if(meter_style())lv_obj_set_style_text_font(limits_text,automatic?&meter_20:&meter_24,0);
    if(automatic)lv_label_set_text(limits_text,LT("自动","自動","Auto"));
    else lv_label_set_text_fmt(limits_text,"%s %s",digits[0]?digits:"--",focus_limit<2?"W":"A");
    bool valid=limit_code()!=0;
    lv_obj_set_style_bg_color(limits_ok,sol(valid?ACTION:SOFT),0);
    lv_obj_t *l=lv_obj_get_child(limits_ok,0);
    lv_obj_set_style_text_color(l,sol(valid?WHITE:SUB),0);
    lv_label_set_text(l,valid?LT("确定","確定","OK"):
        meter_style() && !*digits?LT("请输入数值","請輸入數值","Enter a value"):
        LT("检查范围和步进","檢查範圍和步進","Check range & step"));
}
enum { L_POINT=10,L_DEL,L_MINUS,L_PLUS,L_AUTO,L_OK };
static void keypad_edit(int k,int whole,int decimals){
    if(k==L_POINT && !decimals)return;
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
        if(dot && digits+n-dot>decimals)return;
        if(!dot && n>=whole)return;
        digits[n++]='0'+k;digits[n]=0;
    }
}

static void keypad_buttons(bool decimal,lv_event_cb_t handler){
    for(int j=0;j<12;j++){
        const int codes[]={1,2,3,4,5,6,7,8,9,L_POINT,0,L_DEL};
        const char *keys[]={"1","2","3","4","5","6","7","8","9",".","0",LV_SYMBOL_BACKSPACE};
        if(!decimal && j==9)continue;
        lv_obj_t *b=limit_button(limits_layer,keys[j],200+j%3*92,48+j/3*54,87,49,PANEL,INK,handler,codes[j]);
        lv_obj_set_style_text_font(lv_obj_get_child(b,0),codes[j]==L_DEL?&lv_font_montserrat_24:&meter_24,0);
    }
}

static void limit_input(lv_event_t *e){
    if(saving_limits)return;
    int k=(intptr_t)lv_event_get_user_data(e),row=focus_limit/2;
    // Both entry points edit the same two draft fields. No port writes here.
    if(k==L_AUTO){
        draft_limits.in_bus=draft_limits.out_bus=0;limit_grid();return;
    }
    unsigned v=limit_code();
    if(k==L_OK){
        if(v){*limit_value(focus_limit)=v;limit_grid();}
        return;
    }
    if(k==L_PLUS || k==L_MINUS){
        unsigned min=row==1?4:1,max=row==0||focus_limit==2?100:row==1?140:90;
        if(!v)v=min;
        else if(k==L_PLUS && v<max)v++;
        else if(k==L_MINUS && v>min)v--;
        limit_format(digits,sizeof digits,row,v);
        replace_digits=true;
    }else{
        keypad_edit(k,row?1:3,row==1?2:row?1:0);
    }
    limit_key_refresh();
}
static void limit_preset(lv_event_t *e){
    if(focus_limit>1)return;
    unsigned w=(uintptr_t)lv_event_get_user_data(e);
    snprintf(digits,sizeof digits,"%u",w);
    replace_digits=true;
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
    if(meter_style())limit_page_title(limit_name(row),limit_up);
    else limit_header(limit_name(row),limit_up);
    lv_obj_align(label(limits_layer,focus_limit%2?"OUT":"IN",0,0,focus_limit%2?GREEN:AMBER),LV_ALIGN_TOP_RIGHT,-16,14);
    lv_obj_t *info=panel(limits_layer,8,48,185,264);
    limits_text=number(info,0,0,INK);
    lv_obj_align(limits_text,LV_ALIGN_TOP_MID,0,row?26:9);
    const char *ranges[]={"1 - 100 W","1 - 100 W","0.20 - 5.00 A","0.20 - 7.00 A","0.1 - 9.0 A","0.1 - 9.0 A"};
    lv_obj_align(label(info,ranges[focus_limit],0,0,SUB),LV_ALIGN_TOP_MID,0,row?79:46);
    if(row){
        lv_obj_t *step=limit_label(info,row==1?LT("每步 0.05 A","每步 0.05 A","0.05 A / step"):
            LT("每步 0.1 A","每步 0.1 A","0.1 A / step"),0,0,SUB);
        lv_obj_set_style_text_font(step,&meter_14,0);
        lv_obj_align(step,LV_ALIGN_TOP_MID,0,109);
    }else for(int j=0;j<6;j++){
        unsigned w=(unsigned[]){18,30,45,65,80,100}[j];
        char s[9];snprintf(s,sizeof s,"%u W",w);
        limit_button(info,s,9+86*(j%2),76+45*(j/2),81,40,INSET,ACCENT,limit_preset,w);
    }
    for(int j=0;j<2;j++){
        lv_obj_t *b=limit_button(info,j?"+":"-",9+86*j,row?145:211,81,44,SOFT,INK,limit_input,j?L_PLUS:L_MINUS);
        lv_obj_add_event_cb(b,limit_input,LV_EVENT_LONG_PRESSED_REPEAT,(void *)(intptr_t)(j?L_PLUS:L_MINUS));
    }
    if(row==1)limit_button(info,LT("双向恢复自动","雙向恢復自動","Auto IN + OUT"),8,199,169,55,SOFT,ACCENT,limit_input,L_AUTO);
    if(row==2){
        lv_obj_t *desc=limit_label(info,LT("仅限本路电池侧","僅限本路電池側","This converter only"),0,0,SUB);
        lv_obj_set_style_text_font(desc,&meter_14,0);
        lv_obj_align(desc,LV_ALIGN_TOP_MID,0,217);
    }
    keypad_buttons(row!=0,limit_input);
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
#include "ui/port/budget.inc"
static void limit_grid(void){
    char s[64];
    port_limits saved=limits_get(current);
    limit_page_title(LT("功率设置","功率設定","Limits"),limit_close);
    limit_button(limits_layer,LT("试算","試算","Estimate"),245,2,104,43,SOFT,ACCENT,budget_open,0);
    limit_button(limits_layer,LT("恢复默认","恢復預設","Defaults"),356,2,116,43,PAPER,ACCENT,limit_reset,0);
    for(int j=0;j<2;j++)lv_obj_align(label(limits_layer,j?"OUT":"IN",0,0,j?GREEN:AMBER),LV_ALIGN_TOP_MID,-18+163*j,52);
    for(int r=0;r<3;r++){
        int y=80+r*57;
        if(meter_style() && r==1 && (draft_limits.in_bus || draft_limits.out_bus)){
            lv_obj_t *auto_key=limit_button(limits_layer,LT("双向恢复自动","雙向恢復自動","Auto IN + OUT"),
                                         8,y,130,52,SOFT,ACCENT,limit_input,L_AUTO);
            lv_obj_t *action=lv_obj_get_child(auto_key,0);
            lv_obj_set_style_text_font(action,&meter_14,0);
            lv_obj_align(action,LV_ALIGN_BOTTOM_LEFT,9,-5);
            limit_label(auto_key,limit_name(r),9,4,INK);
        }else{
            limit_label(limits_layer,limit_name(r),15,y+4,INK);
            lv_obj_set_style_text_font(label(limits_layer,((const char *[]){"POWER","IBUS","IBAT"})[r],16,y+29,SUB),&meter_12,0);
        }
        for(int col=0;col<2;col++){
            int i=2*r+col;
            unsigned code=*limit_value(i);
            limit_format(s,sizeof s,r,code);
            strcat(s,r?" A":" W");
            const char *t=code?s:*limit_value(i^1)?LT("待设置","待設定","Required"):LT("自动","自動","Auto");
            bool changed=meter_style() && code!=*limit_member(&saved,i);
            lv_obj_t *b=limit_keys[i]=limit_button(limits_layer,t,144+166*col,y,161,52,
                changed?SOFT:PANEL,changed?ACCENT:INK,limit_pad,i);
            if(code)lv_obj_set_style_text_font(lv_obj_get_child(b,0),&meter_24,0);
        }
    }
    limit_button(limits_layer,LT("取消","取消","Cancel"),8,259,190,53,PANEL,INK,limit_close,0);
    const char *save=meter_style() && memcmp(&draft_limits,&saved,sizeof saved)?
        LT("保存更改","儲存變更","Save changes"):LT("保存","儲存","Save");
    if(!port_limits_valid(draft_limits))save=LT("补全端口限流","補全連接埠限流","Set both limits");
    limits_save=limit_button(limits_layer,save,205,259,267,53,ACTION,WHITE,limit_commit,0);
}
static void limit_begin(void){
    limits_layer=panel(detail,0,0,480,320);
    lv_obj_set_style_radius(limits_layer,0,0);
    lv_obj_set_style_bg_color(limits_layer,sol(PAPER),0);
}
static void limit_open(lv_event_t *e){
    (void)e;
    if(limits_layer)return;
    draft_limits=limits_get(current);
    limit_begin();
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
        lv_obj_t *name=label(limits_tile,i?"OUT":"IN",12+74*i,32,i?GREEN:AMBER);
        limits_summary[i]=label(limits_tile,"",12+74*i,55,INK);
        if(meter_style()){
            lv_obj_set_style_text_font(name,&meter_14,0);
            lv_obj_set_y(limits_summary[i],51);
            lv_obj_set_style_text_font(limits_summary[i],&meter_20,0);
        }
    }
    limit_summary();
}
#include "ui/port/editor.inc"
#include "dc_ui.inc"
#undef LT
