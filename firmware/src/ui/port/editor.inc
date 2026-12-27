// A port screen owns its drafts. Only the port's bus task can transfer them.
#include "port_settings.h"
static lv_obj_t *port_sheet,*port_body,*port_note,*port_primary,*port_tabs[4];
static lv_obj_t *usb_actions;
static port_policy baseline,staged;
static uint8_t port_tab,writing,observing,can_edit;
static unsigned pending_op;
static bool applied,ufcs_edited;
static void port_close(lv_event_t *e);
static void port_tab_event(lv_event_t *e);
static void port_action(lv_event_t *e);
static void port_status(const char *s,int role){
    home_text(port_note,s);
    lv_obj_set_style_text_color(port_note,sol(role),0);
}
static void port_primary_text(const char *s,bool enabled){
    lv_obj_t *l=lv_obj_get_child(port_primary,0);
    home_text(l,s);
    if(enabled)lv_obj_clear_state(port_primary,LV_STATE_DISABLED);
    else lv_obj_add_state(port_primary,LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(port_primary,sol(enabled?ACTION:PANEL),0);
    lv_obj_set_style_text_color(l,sol(enabled?WHITE:SUB),0);
}
static const char *chip_error(unsigned status){
    switch(status){
    case POLICY_BUSY:return LT("请先断开本口设备","請先斷開本口裝置","Disconnect this port first");
    case PORT_SHARED:return LT("请先关闭 DC 和 MPPT","請先關閉 DC 和 MPPT","Turn off DC and MPPT");
    case POLICY_MISMATCH:return LT("协议已变，未发送","協議已變，未傳送","Protocol changed");
    case POLICY_AUTOMATIC:return LT("芯片自动管理 PPS","晶片自動管理 PPS","Chip manages PPS");
    case POLICY_UNCERTAIN:return LT("状态未核实，请重新读取","狀態未核實，請重新讀取","Unverified. Read again");
    case POLICY_NO_UFCS:return LT("请保留一档或关闭 UFCS","請保留一檔或關閉 UFCS","Keep a slot or turn off UFCS");
    case POLICY_INVALID:return LT("配置无效","設定無效","Invalid settings");
    default:return LT("通信失败，未保存","通訊失敗，未儲存","I/O error. Not saved");
    }
}
static port_policy changes(void){
    uint32_t m=baseline.enabled^staged.enabled;
    if(baseline.ceiling_v!=staged.ceiling_v)m|=RULE_BIT(RULE_CEILING);
    return (port_policy){m,staged.enabled&m,staged.ceiling_v};
}
static lv_obj_t *toggles[RULE_COUNT];
static void edit_status(void){
    bool dirty=!!changes().mask;
    port_primary_text(dirty?LT("保存并核对","儲存並核對","Save & verify"):LT("已同步","已同步","Synced"),dirty);
    if(port_tab==3 && (changes().mask&RULE_UFCS_LEVELS))
        port_status(LT("保存后需重发 UFCS 能力","儲存後需重發 UFCS 能力","Resend UFCS after saving"),AMBER);
    else if(dirty)port_status(LT("断开本口设备后保存","斷開本口裝置後儲存","Unplug this port to save"),AMBER);
    else if(applied && ufcs_edited)
        port_status(LT("已核对，诊断页可重发 UFCS","已核對，診斷頁可重發 UFCS","Verified. Resend in Diagnostics"),GREEN);
    else if(port_tab==3 && !(staged.enabled&RULE_BIT(RULE_FAST_OUT)))
        port_status(LT("快充输出已关","快充輸出已關","Fast output is off"),AMBER);
    else if(port_tab==3 && !(staged.enabled&RULE_BIT(RULE_PD)))
        port_status(LT("PD 输出已关","PD 輸出已關","PD output is off"),AMBER);
    else if(applied)port_status(LT("已核对，下次协商时使用","已核對，下次協商時使用","Verified. Next negotiation"),GREEN);
    else if(protocols_view(current).restore_error)
        port_status(LT("启动时配置未完全恢复","啟動時設定未完全恢復","Restore incomplete"),DANGER);
    else port_status(LT("已读取芯片当前配置","已讀取晶片目前設定","Read from chip"),SUB);
}
static const char *rule_name(unsigned id){
    switch(id){
    case RULE_FAST_IN:return LT("快充输入","快充輸入","Fast IN");
    case RULE_FAST_OUT:return LT("快充输出","快充輸出","Fast OUT");
    case RULE_CEILING:return LT("申请上限","申請上限","Max request");
    case RULE_HIGH_LOW_W:return LT("低于 35W 仍允超 12V","低於 35W 仍允超 12V","<35W allow >12V");
    case RULE_QC2:return "QC 2.0";
    case RULE_QC3:return "QC 3.0";
    case RULE_QC3_PLUS:return "QC 3+";
    case RULE_FCP:return "FCP";
    case RULE_AFC:return "AFC";
    case RULE_SCP_H:return "SCP HV";
    case RULE_SCP_L:return "SCP LV";
    case RULE_PE:return "PE";
    case RULE_SFCP:return "SFCP";
    case RULE_UFCS:return "UFCS OUT";
    case RULE_UFCS_IN:return "UFCS IN";
    case RULE_AFC_IN:return "AFC IN";
    case RULE_SCP_IN:return "SCP IN";
    case RULE_HVDCP_IN:return "HVDCP IN";
    case RULE_PD:return "PD OUT";
    case RULE_PD_IN:return "PD IN";
    case RULE_20:return "20 V";
    case RULE_15:return "15 V";
    case RULE_12:return "12 V";
    case RULE_9:return "9 V";
    case RULE_UFCS_5:return "UFCS 5V";
    case RULE_UFCS_10:return "UFCS 10V";
    case RULE_UFCS_20:return "UFCS 20V";
    case RULE_PPS0:return "PPS 0";
    case RULE_PPS1:return "PPS 1";
    case RULE_PPS2:return "PPS 2";
    case RULE_PPS3:return "PPS 3";
    default:return "--";
    }
}
static void mark_rule(unsigned id){
    lv_obj_t *o=toggles[id],*state=lv_obj_get_child(o,1);
    bool on=staged.enabled&RULE_BIT(id);
    lv_obj_set_style_bg_color(o,sol(on?SOFT:PANEL),0);
    if(id==RULE_CEILING)lv_label_set_text_fmt(state,"%uV",staged.ceiling_v);
    else home_text(state,on?LV_SYMBOL_OK:"-");
    lv_obj_set_style_text_color(state,sol(on || id==RULE_CEILING?ACCENT:SUB),0);
    lv_obj_set_style_border_width(o,changes().mask&RULE_BIT(id)?2:0,0);
}
static void edit_rule(lv_event_t *e){
    if(writing || !can_edit)return;
    unsigned id=(uintptr_t)lv_event_get_user_data(e);
    if(!(baseline.mask&RULE_BIT(id)))return;
    if(id==RULE_CEILING){
        staged.ceiling_v=staged.ceiling_v==20?9:staged.ceiling_v==9?12:staged.ceiling_v==12?15:20;
    }else staged.enabled^=RULE_BIT(id);
    mark_rule(id);
    edit_status();
}
static void port_select(unsigned tab){
    port_tab=tab;
    for(unsigned i=0;i<4;i++){
        lv_obj_set_style_bg_color(port_tabs[i],sol(i==tab?SOFT:PAPER),0);
        lv_obj_set_style_text_color(lv_obj_get_child(port_tabs[i],0),sol(i==tab?ACCENT:SUB),0);
    }
    lv_obj_clean(port_body);
}
static void editor_tab(unsigned tab){
    static const uint8_t groups[][11]={
        {RULE_FAST_IN,RULE_FAST_OUT,RULE_PD_IN,RULE_PD,RULE_UFCS_IN,RULE_UFCS},
        {RULE_CEILING,RULE_HVDCP_IN,RULE_AFC_IN,RULE_SCP_IN,RULE_HIGH_LOW_W},
        {RULE_QC2,RULE_QC3,RULE_QC3_PLUS,RULE_SCP_L,RULE_SCP_H,RULE_FCP,RULE_AFC,RULE_PE,RULE_SFCP},
        {RULE_9,RULE_12,RULE_15,RULE_20,RULE_PPS0,RULE_PPS1,RULE_PPS2,RULE_PPS3,RULE_UFCS_5,RULE_UFCS_10,RULE_UFCS_20}
    };
    port_select(tab);
    memset(toggles,0,sizeof toggles);
    unsigned cols=tab==3?4:tab==2?3:2;
    unsigned count=(unsigned[]){6,5,9,11}[tab];
    for(unsigned i=0;i<count;i++){
        int id=groups[tab][i],w=468/cols;
        if(!(baseline.mask&RULE_BIT(id)))continue;
        int step=55,x=(i%cols)*w,y=(i/cols)*step;
        if(tab==3 && i>=8){w=156;x=(i-8)*w;}
        int wide=id==RULE_HIGH_LOW_W;
        lv_obj_t *o=toggles[id]=panel(port_body,x,y,wide?464:w-5,step-5);
        lv_obj_set_style_border_color(o,sol(AMBER),0);
        lv_obj_set_style_bg_color(o,sol(LINE),LV_STATE_PRESSED);
        lv_obj_add_event_cb(o,edit_rule,LV_EVENT_CLICKED,(void *)(uintptr_t)id);
        lv_obj_t *name=limit_label(o,rule_name(id),0,0,INK);
        lv_obj_align(name,LV_ALIGN_LEFT_MID,13,0);
        lv_obj_t *mark=label(o,"",0,0,ACCENT);
        lv_obj_set_style_text_font(mark,id==RULE_CEILING?&meter_16:&lv_font_montserrat_16,0);
        lv_obj_align(mark,LV_ALIGN_RIGHT_MID,-13,0);
        mark_rule(id);
    }
    if(tab==3){
        bool automatic=!(baseline.mask&RULE_PPS);
        if(automatic){
            lv_obj_t *note=panel(port_body,0,55,464,50);
            lv_obj_set_style_bg_color(note,sol(INSET),0);
            lv_obj_align(limit_label(note,LT("PPS 档位由芯片自动管理","PPS 檔位由晶片自動管理","PPS profiles are managed by the chip"),0,0,SUB),LV_ALIGN_CENTER,0,0);
        }
    }
    edit_status();
}
static void begin_policy(unsigned op){
    if(writing)return;
    if(!protocols_request(current,op,op==POLICY_APPLY?changes():(port_policy){0})){
        port_status(LT("通道正忙，请稍后","通道正忙，請稍後","Port busy. Try later"),AMBER);
        return;
    }
    writing=1;
    pending_op=op;
    port_status(op==POLICY_READ?LT("正在读取","正在讀取","Reading"):op==POLICY_APPLY?
        LT("写入并回读核对","寫入並回讀核對","Writing & verifying"):LT("正在发送","正在傳送","Sending"),ACCENT);
    port_primary_text("...",false);
}
static void policy_update(void){
    protocol_view v=protocols_view(current);
    if(v.status==PORT_SAVING)return;
    writing=0;
    if(observing){
        port_status(v.status?chip_error(v.status):LT("已发指令，等待对端协商","已發指令，等待對端協商","Sent. Check negotiation"),v.status?AMBER:GREEN);
        return;
    }
    if(!v.status){
        can_edit=1;
        applied=pending_op==POLICY_APPLY;
        ufcs_edited=applied && (changes().mask&RULE_UFCS_LEVELS);
        baseline=staged=v.chip;
        editor_tab(port_tab);
    }else{
        if(pending_op==POLICY_READ || v.status==POLICY_UNCERTAIN || v.status==POLICY_AUTOMATIC){
            can_edit=0;
            lv_obj_clean(port_body);
            lv_obj_align(limit_label(port_body,chip_error(v.status),0,0,DANGER),LV_ALIGN_CENTER,0,0);
            port_primary_text(LT("重新读取","重新讀取","Read again"),true);
        }else port_primary_text(LT("重试保存","重試儲存","Retry save"),true);
        port_status(can_edit?chip_error(v.status):LT("未保存更改","未儲存變更","No changes saved"),AMBER);
    }
}
#include "inspect.inc"
#include "profiles.inc"
#include "check.inc"
static void discard_port(void){
    if(!port_sheet)return;
    inspect_stop();
    lv_obj_del(port_sheet);
    port_sheet=NULL;
    check_sheet=NULL;check_waiting=false;
    reg_key=reg_sheet=reg_body=NULL;reg_pending=reg_valid=false;
    viewing_profiles=false;
    observing=writing=can_edit=0;
}
static void port_close(lv_event_t *e){
    (void)e;
    if(reg_sheet){register_back(e);return;}
    if(viewing_profiles){profiles_toggle(e);return;}
    if(writing && pending_op!=POLICY_READ)return;
    if(can_edit && changes().mask){
        solis_confirm(LT("放弃更改？","放棄變更？","Discard changes?"),
          LT("尚未保存到端口","尚未儲存到連接埠","Nothing has been saved"),discard_port);
    }else discard_port();
}
static void port_tab_event(lv_event_t *e){
    unsigned tab=(uintptr_t)lv_event_get_user_data(e);
    if(writing || tab==port_tab)return;
    if(viewing_profiles){if(profile_valid)profiles_draw(tab);}
    else if(observing)inspect_tab(tab);
    else if(can_edit)editor_tab(tab);
}
static void replay_confirmed(void){
    if(port_sheet && observing && !writing && replay && replay==confirmed_replay)begin_policy(replay);
}
static void port_action(lv_event_t *e){
    (void)e;
    if(writing)return;
    if(viewing_profiles){profiles_read();return;}
    if(observing){
        confirmed_replay=replay;
        if(replay)solis_confirm(LT("重发供电能力？","重發供電能力？","Resend capabilities?"),
         LT("可能短暂中断供电","可能短暫中斷供電","Power may pause briefly"),replay_confirmed);
        return;
    }
    if(!can_edit)begin_policy(POLICY_READ);
    else if(changes().mask)begin_policy(POLICY_APPLY);
}
static void port_open(lv_event_t *e){
    if(port_sheet)return;
    observing=(uintptr_t)lv_event_get_user_data(e);
    port_tab=writing=can_edit=0;
    applied=false;
    port_sheet=panel(detail,0,0,480,320);
    lv_obj_set_style_radius(port_sheet,0,0);
    lv_obj_set_style_bg_color(port_sheet,sol(PAPER),0);
    solis_back(port_sheet,port_close,0,0,50,45);
    char title[80];
    snprintf(title,sizeof title,"USB%d   /   %s",current+1,observing?LT("端口诊断","連接埠診斷","Diagnostics"):LT("快充协议","快充協議","Fast charging"));
    port_heading=limit_label(port_sheet,title,54,12,INK);
    if(observing)profile_open=limit_button(port_sheet,LT("芯片配置 >","晶片設定 >","Chip settings >"),
        306,3,166,39,SOFT,ACCENT,profiles_toggle,0);
    else lv_obj_align(limit_label(port_sheet,"SW6306",0,0,SUB),LV_ALIGN_TOP_RIGHT,-16,12);
    const char *sections[]={LT("常用","常用","General"),LT("输入","輸入","Input"),LT("输出","輸出","Output"),LT("电压档位","電壓檔位","Profiles")};
    const char *diag[]={LT("连接","連線","Link"),LT("充电","充電","Charging"),LT("保护","保護","Events"),LT("计量","計量","Gauge")};
    for(unsigned i=0;i<4;i++)port_tabs[i]=limit_button(port_sheet,observing?diag[i]:sections[i],8+i*117,46,113,42,
        PAPER,SUB,port_tab_event,i);
    port_body=panel(port_sheet,8,95,464,163);
    lv_obj_set_style_bg_opa(port_body,LV_OPA_TRANSP,0);
    lv_obj_set_style_radius(port_body,0,0);
    port_note=limit_label(port_sheet,"",12,282,SUB);
    lv_obj_set_style_text_font(port_note,&meter_14,0);
    port_primary=limit_button(port_sheet,"",289,265,183,48,ACTION,WHITE,port_action,0);
    if(observing)inspect_tab(0);
    else {
        port_select(0);
        port_primary_text(LT("读取芯片","讀取晶片","Read chip"),true);
        begin_policy(POLICY_READ);
    }
}
static void port_update(void){
    if(check_sheet){if(check_waiting)check_render(false);return;}
    if(reg_sheet){register_update();return;}
    if(viewing_profiles){if(writing)profiles_update();return;}
    if(writing)policy_update();
    if(observing && !writing)inspect_update();
}
#ifdef SOLIS_PANEL
// Distinct silhouettes for protocol selection, live telemetry and a guided
// check. These replace nested rows, without adding callbacks or subscriptions.
static void action_mark(lv_event_t *event){
    static const int8_t bolt[][2]={{15,1},{4,13},{11,13},{9,23},{20,10},{13,10},{15,1}};
    static const int8_t pulse[][2]={{1,13},{6,13},{10,3},{14,21},{18,11},{23,11}};
    static const int8_t handle[][2]={{16,16},{22,22}};
    unsigned id=(uintptr_t)lv_event_get_user_data(event);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(event),&a);
    int x=a.x1+13,y=a.y1+11;
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(event);
    const int8_t (*shape)[2]=id==0?bolt:id==1?pulse:handle;
    int n=(id==0?sizeof bolt:id==1?sizeof pulse:sizeof handle)/sizeof *shape;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width=2;d.color=sol(ACCENT);d.round_start=d.round_end=1;
    for(int i=1;i<n;i++){
        lv_point_t start={x+shape[i-1][0],y+shape[i-1][1]},end={x+shape[i][0],y+shape[i][1]};
        lv_draw_line(ctx,&d,&start,&end);
    }
    if(id==2){
        lv_point_t center={x+10,y+10};
        lv_draw_arc_dsc_t arc;
        lv_draw_arc_dsc_init(&arc);
        arc.width=2;arc.color=d.color;
        lv_draw_arc(ctx,&arc,&center,9,0,360);
    }
}
#endif
static void port_controls(unsigned ch){
    usb_actions=panel(detail,8,140,464,104);
    lv_obj_set_style_bg_opa(usb_actions,LV_OPA_TRANSP,0);
    lv_obj_set_style_radius(usb_actions,0,0);
    for(unsigned i=0;i<3;i++){
        bool compact=meter_style();
        lv_obj_t *card=compact?panel(usb_actions,i*157,0,150,104):
                             panel(usb_actions,i?235:0,i==2?55:0,229,i?49:104);
        lv_obj_set_style_bg_color(card,sol(LINE),LV_STATE_PRESSED);
        lv_obj_add_event_cb(card,i==2?port_explain:port_open,LV_EVENT_CLICKED,(void*)(uintptr_t)i);
        const char *title=i==1?LT("端口诊断","連接埠診斷","Diagnostics"):i==2?
           LT("功率排查","功率排查","Power check"):LT("快充协议","快充協議","Fast charging");
        lv_obj_t *t=limit_label(card,title,14,compact?41:i?12:15,INK);
        lv_obj_set_style_text_font(t,compact && language_get()==LANG_EN?&meter_16:&meter_20,0);
        lv_obj_t *arrow=label(card,LV_SYMBOL_RIGHT,0,0,ACCENT);
        lv_obj_set_style_text_font(arrow,&lv_font_montserrat_16,0);
        lv_obj_align(arrow,LV_ALIGN_TOP_RIGHT,-14,compact?14:i?17:21);
#ifdef SOLIS_PANEL
        if(compact){
            lv_obj_add_event_cb(card,action_mark,LV_EVENT_DRAW_MAIN,(void *)(uintptr_t)i);
            const char *hint=i==1?LT("协商与保护","協商與保護","Link and faults"):i==2?
                LT("为什么变慢","為什麼變慢","Find a slowdown"):"PD · PPS · UFCS";
            lv_obj_t *s=limit_label(card,hint,14,73,SUB);
            lv_obj_set_style_text_font(s,&meter_14,0);
            continue;
        }
#endif
        if(!i){
            lv_obj_t *s=limit_label(card,"PD   /   PPS   /   UFCS",15,64,SUB);
            lv_obj_set_style_text_font(s,&meter_14,0);
        }
    }
    lv_obj_t *sw=choice(LT("小电流模式","小電流模式","Low current"),8,251,464,61,0,
        ch==0?sw_ch1_lcm_value_cb:ch==1?sw_ch2_lcm_value_cb:sw_ch3_lcm_value_cb);
    lv_obj_t *msg=limit_label(lv_obj_get_parent(sw),LT("耳机、手环等","耳機、手環等","Earbuds, watches"),0,0,SUB);
    lv_obj_set_style_text_font(msg,&meter_14,0);
    lv_obj_align(msg,LV_ALIGN_RIGHT_MID,-88,0);
    if(ch==0)UI(sw_CH1_LCM)=sw;
    else if(ch==1)UI(sw_CH2_LCM)=sw;
    else UI(sw_CH3_LCM)=sw;
}
