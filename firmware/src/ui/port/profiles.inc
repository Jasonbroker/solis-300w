// This is a single read of the chip's policy, never a PDO capture. Reuse
// the diagnostics sheet and release its optional subscriptions on entry.
static bool viewing_profiles,profile_valid;
static uint8_t previous_tab;
static port_profiles profile;
static void profile_field(unsigned slot,const char *name,const char *value,int role){
    lv_obj_t *col=lv_obj_get_child(port_body,slot/5);
    lv_obj_t *left=limit_label(col,name,12,7+slot%5*32,SUB);
    lv_obj_set_style_text_font(left,&meter_14,0);
    lv_obj_t *right=limit_label(col,value,0,0,role);
    lv_obj_set_style_text_font(right,&meter_14,0);
    lv_obj_align(right,LV_ALIGN_TOP_RIGHT,-12,7+slot%5*32);
}
static void profile_setting(unsigned i,const char *label,bool on){
    profile_field(i,label,on?"ON":"OFF",on?ACCENT:SUB);
}
static void profile_number(unsigned i,const char *label,unsigned n,const char *unit){
    char v[20];
    snprintf(v,sizeof v,"%u%s",n,unit);
    profile_field(i,label,n?v:LT("自动","自動","Auto"),INK);
}
static void profile_slot(unsigned i,const char *name,bool enabled,bool manual,unsigned ma){
    char v[20];
    snprintf(v,sizeof v,"%u.%02u A",ma/1000,ma%1000/10);
    profile_field(i,name,!enabled?"OFF":manual?v:LT("自动","自動","Auto"),enabled?INK:SUB);
}
static void profiles_draw(unsigned tab){
    port_select(tab);
    if(!profile_valid)return;
    lv_obj_set_style_bg_opa(port_body,LV_OPA_TRANSP,0);
    for(int i=0;i<2;i++)panel(port_body,i*235,0,229,163);
    const port_profiles *p=&profile;
    const uint32_t on=p->rules.enabled;
    if(!tab){
        const uint8_t ids[]={RULE_PD,RULE_9,RULE_12,RULE_15,RULE_20};
        for(unsigned i=0;i<5;i++)
            profile_slot(i,i?rule_name(ids[i]):"5 V",(on&RULE_BIT(RULE_PD)) && (on&RULE_BIT(ids[i])),
                         p->manual&MANUAL_FIXED,p->fixed_ma[i]);
        for(unsigned i=0;i<4;i++){
            bool enabled=(on&RULE_BIT(RULE_PD)) && (!(p->manual&MANUAL_PPS) || (on&RULE_BIT(RULE_PPS0+i)));
            profile_slot(i+5,rule_name(RULE_PPS0+i),enabled,p->manual&MANUAL_PPS,p->pps_ma[i]);
        }
        profile_field(9,LT("PPS 最低电压","PPS 最低電壓","PPS minimum"),p->pps_min_dv==33?"3.3 V":"5 V",INK);
    }else if(tab==1){
        for(unsigned i=0;i<3;i++)
            profile_slot(i,rule_name(RULE_UFCS_5+i),(on&RULE_BIT(RULE_UFCS)) && (on&RULE_BIT(RULE_UFCS_5+i)),
                         p->manual&MANUAL_UFCS,p->ufcs_ma[i]);
        profile_number(3,"DP / DM",p->dpdm_w," W");
        profile_number(4,"QC 3+",p->qc3plus_w," W");
        profile_number(5,"QC 2.0",p->qc2_v," V");
        profile_number(6,"QC 3.0",p->qc3_v," V");
        profile_number(7,"AFC",p->afc_v," V");
        profile_number(8,"FCP",p->fcp_v," V");
        profile_number(9,"PE",p->pe_v," V");
    }else if(tab==2){
        const char *roles[]={"DRP","OUT","IN","--"};
        profile_field(0,"Type-C",roles[p->role&3],INK);
        profile_number(1,LT("芯片串数","晶片串數","Cell count"),p->series,"S");
        profile_number(2,LT("单节目标","單節目標","Cell target"),p->cell_mv," mV");
        profile_number(3,"SFCP",p->sfcp_v," V");
        char offset[16];
        snprintf(offset,sizeof offset,"%u mA",p->pps_offset_da*100u);
        profile_field(4,LT("PPS 限流偏移","PPS 限流偏移","PPS offset"),offset,INK);
        profile_setting(5,"PD Alert",!(p->pd_flags&128));
        profile_setting(6,"Discover SVID",p->pd_flags&16);
        profile_setting(7,"Discover ID",p->pd_flags&8);
        profile_setting(8,"DR Swap",p->pd_flags&2);
        profile_setting(9,"VCONN Swap",p->pd_flags&1);
    }else{
        const char *names[]={
            LT("CC 过压","CC 過壓","CC overvoltage"),LT("DPDM 过压","DPDM 過壓","DPDM overvoltage"),
            LT("输出慢过压","輸出慢過壓","OUT slow OVP"),LT("放电低温","放電低溫","OUT cold"),
            LT("充电低温","充電低溫","IN cold"),LT("充电高温","充電高溫","IN hot"),
            LT("充电 NTC 过热","充電 NTC 過熱","IN NTC hot"),LT("VCONN 过流","VCONN 過流","VCONN overcurrent")};
        for(unsigned i=0;i<8;i++)profile_setting(i+(i>=4),names[i],p->guards&(1u<<i));
        profile_field(4,"SW6306",LT("只读","唯讀","Read only"),SUB);
        profile_field(9,LT("已开启","已開啟","Enabled"),(const char*[]){"0 / 8","1 / 8","2 / 8","3 / 8","4 / 8","5 / 8",
            "6 / 8","7 / 8","8 / 8"}[__builtin_popcount(p->guards)],p->guards==255?SUB:AMBER);
    }
    const char *notes[]={
        p->manual&MANUAL_PPS?LT("配置值，不代表已协商","設定值，不代表已協商","Settings, not a PD contract"):
        p->auto_pps_cp?LT("自动 PPS 允许恒功率","自動 PPS 允許恆功率","Auto PPS, constant power"):
                       LT("自动值需查看实际广播","自動值需查看實際廣播","Check actual PDOs for Auto"),
        LT("档位上限，不代表已启用","檔位上限，不代表已啟用","Limits, not active protocols"),
        LT("仅本路芯片的设置","僅本路晶片的設定","Local chip settings only"),
        LT("芯片保护开关，不是故障记录","晶片保護開關，不是故障記錄","Protection settings, not faults")};
    port_status(notes[tab],SUB);
}
static void profiles_update(void){
    protocol_view v=protocols_view(current);
    if(v.status==PORT_SAVING)return;
    writing=0;
    profile_valid=protocols_profiles(current,&profile);
    if(profile_valid)profiles_draw(port_tab);
    else{
        const char *hint=v.status==POLICY_IO?LT("通信失败，请重新读取","通訊失敗，請重新讀取","Read failed. Try again"):chip_error(v.status);
        lv_obj_clean(port_body);
        lv_obj_align(limit_label(port_body,hint,0,0,AMBER),LV_ALIGN_CENTER,0,0);
        port_status(LT("未获取到完整配置","未取得完整設定","No complete snapshot"),SUB);
    }
    port_primary_text(LT("重新读取","重新讀取","Read again"),true);
}
static void profiles_read(void){
    if(writing)return;
    if(!protocols_request(current,POLICY_PROFILES,(port_policy){0})){
        port_status(LT("通道正忙，请稍后","通道正忙，請稍後","Port busy. Try later"),AMBER);
        return;
    }
    profile_valid=false;
    writing=1;
    pending_op=POLICY_PROFILES;
    lv_obj_clean(port_body);
    port_status(LT("正在读取配置","正在讀取設定","Reading settings"),ACCENT);
    port_primary_text("...",false);
}
#include "registers.inc"
static lv_obj_t *port_heading,*profile_open;
static void profiles_toggle(lv_event_t *e){
    (void)e;
    if(writing && pending_op!=POLICY_PROFILES)return;
    const char *names[]={LT("连接","連線","Link"),LT("充电","充電","Charging"),LT("保护","保護","Events"),LT("计量","計量","Gauge")};
    const char *sections[]={"PD / PPS","UFCS +",LT("系统","系統","System"),LT("保护","保護","Guards")};
    viewing_profiles=!viewing_profiles;
    for(int i=0;i<4;i++)home_text(lv_obj_get_child(port_tabs[i],0),viewing_profiles?sections[i]:names[i]);
    const char *title=viewing_profiles?LT("芯片配置","晶片設定","Chip settings"):LT("端口诊断","連接埠診斷","Diagnostics");
    char s[64];
    snprintf(s,sizeof s,"USB%d   /   %s",current+1,title);
    home_text(port_heading,s);
    if(viewing_profiles){
        previous_tab=port_tab;
        inspect_stop();
        lv_obj_add_flag(profile_open,LV_OBJ_FLAG_HIDDEN);
        reg_key=limit_button(port_sheet,LT("寄存器 >","暫存器 >","Registers >"),
            306,3,166,39,SOFT,ACCENT,register_open,0);
        lv_obj_clear_flag(port_primary,LV_OBJ_FLAG_HIDDEN);
        profile_valid=false;
        port_select(0);
        port_primary_text(LT("重新读取","重新讀取","Read again"),true);
        profiles_read();
    }else{
        writing=0;
        lv_obj_del(reg_key);
        reg_key=NULL;
        lv_obj_clear_flag(profile_open,LV_OBJ_FLAG_HIDDEN);
        inspect_tab(previous_tab);
    }
}
