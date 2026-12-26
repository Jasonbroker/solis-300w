// UI edits the module profile. The protection board has its own editor.
// Charging reference values follow SW6306 REG108, never inferred from voltage.
#include "../bms_link.h"
#include "incidents.h"
#include "BQ40Z80.h"
#ifdef SOLIS_SERVICES
#include "acquisition.h"
#endif
static const uint16_t full_cell_mv[]={4200,4300,4350,4400,4500,3600,3650};
static lv_obj_t *profile_summary,*profile_live,*desk_info,*capacity_pad,*capacity_digits,*capacity_apply;
static int pending_cells;
static char cap_text[4];
static bool cap_replace;
static int min_cells(int chemistry){return chemistry>=5?3:2;}
static int max_cells(int chemistry){return chemistry>=5?7:chemistry==0?6:5;}
static bool pack_allowed(int type,int count){
    return type>=0 && type<=6 && count>=min_cells(type) && count<=max_cells(type);
}
static bool desk_draft(void){return lv_dropdown_get_selected(power_type_dd)==2;}
static int selected_cells(void){
    int type=lv_dropdown_get_selected(batt_type_dd);
    int n=min_cells(type)+lv_dropdown_get_selected(cell_count_dd);
    return pack_allowed(type,n)?n:0;
}
static void refresh_series(void){
    int type=lv_dropdown_get_selected(batt_type_dd);
    const char *choices=type>=5?"3S\n4S\n5S\n6S\n7S":type==0?"2S\n3S\n4S\n5S\n6S":"2S\n3S\n4S\n5S";
    bool valid=pack_allowed(type,pending_cells);
    char list[48];
    snprintf(list,sizeof list,"%s%s",choices,valid?"":"\n--");
    lv_dropdown_set_options(cell_count_dd,list);
    lv_dropdown_set_selected(cell_count_dd,valid?pending_cells-min_cells(type):max_cells(type)-min_cells(type)+1);
}
static unsigned observed_cells(void){
    // Advisory count, not a replacement for BQ data-flash configuration.
    // Reject a gap or a missing high cell when the pack total disagrees.
    unsigned total=0;
    int16_t cells[6];
    if(bt_mode()){
        bms_info info;
        bt_copy(&info);
        if(info.state!=BMS_LIVE || info.cells>6)return 0;
        total=info.mv;
        for(int i=0;i<6;i++)cells[i]=i<info.cells?info.cell[i]:0;
    }else{
        if(!g_sys_config.bq_connected || !bq40z80_is_online())return 0;
#ifdef SOLIS_SERVICES
        acq_snapshot sample;
        acquisition_copy(GAUGE,&sample);
        unsigned m=BQ_CELLS_MV|BQ_VOLTS,now=xTaskGetTickCount();
        if(((sample.valid&~sample.failed)&m)!=m ||
           now-sample.last_ms[16]>2000 || now-sample.last_ms[17]>2000)return 0;
        memcpy(cells,sample.value.gauge.cells,sizeof cells);
        total=sample.value.gauge.mv;
#else
        for(int i=0;i<6;i++)cells[i]=g_bq_cell_mv[i];
        total=23640;
#endif
    }
    return incident_series(cells,total);

}
static void pack_update(void){
    int type=lv_dropdown_get_selected(batt_type_dd),n=selected_cells();
    bool desk=desk_draft();
    lv_obj_t *groups[]={lv_obj_get_parent(batt_type_dd),lv_obj_get_parent(cell_count_dd),
                        lv_obj_get_parent(batt_cap_slider),lv_obj_get_parent(profile_summary),
                        lv_obj_get_parent(life_uv_dd),lv_obj_get_parent(liion_uv_dd),desk_info};
    for(unsigned i=0;i<7;i++){
        bool visible=i==6?desk:!desk && !(i==4 && type<5) && !(i==5 && type>=5);
        if(visible)lv_obj_clear_flag(groups[i],LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(groups[i],LV_OBJ_FLAG_HIDDEN);
    }
    if(desk)return;
    if(!n){
        home_text(profile_summary,solis_tr("请重新选择串数","請重新選擇串數","Choose a cell count"));
        home_text(profile_live,solis_tr("原串数不适用","原串數不適用","Incompatible"));
        lv_obj_set_style_text_color(profile_summary,sol(DANGER),0);
        lv_obj_set_style_text_color(profile_live,sol(DANGER),0);
        return;
    }
    const unsigned mv=n*full_cell_mv[type];
    char line[64];
    snprintf(line,sizeof line,"%dS  /  %u.%02u V",n,mv/1000,mv/10%100);
    home_text(profile_summary,line);
    lv_obj_set_style_text_color(profile_summary,sol(ACCENT),0);
    unsigned seen=observed_cells();
    if(seen){
        snprintf(line,sizeof line,"%s %uS",solis_tr("读到","讀到","Seen"),seen);
        home_text(profile_live,line);
    }else home_text(profile_live,solis_tr("手动核对","手動核對","Check pack"));
    lv_obj_set_style_text_color(profile_live,sol(seen && seen!=n?DANGER:SUB),0);
}
static void pack_changed(lv_event_t *e){
    lv_obj_t *which=lv_event_get_target(e);
    if(which==batt_type_dd)refresh_series();
    if(which==cell_count_dd && selected_cells())pending_cells=selected_cells();
    pack_update();
    // Hiding the group also removes the scrollbar, outside the child bounds.
    if(which==power_type_dd)lv_obj_invalidate(pane);
    edit_cb(e);
}
static int capacity_value(void){
    int v=0;
    for(const char *p=cap_text;*p;p++)v=v*10+*p-'0';
    return v>=3 && v<=500?v:0;
}
static void cap_refresh(void){
    char s[12];snprintf(s,sizeof s,"%s Ah",cap_text[0]?cap_text:"--");
    home_text(capacity_digits,s);
    if(capacity_value())lv_obj_clear_state(capacity_apply,LV_STATE_DISABLED);
    else lv_obj_add_state(capacity_apply,LV_STATE_DISABLED);
}
static void close_capacity(lv_event_t *e){
    (void)e;
    if(capacity_pad)lv_obj_del(capacity_pad);
    capacity_pad=NULL;
}
static void capacity_key(lv_event_t *e){
    unsigned k=(uintptr_t)lv_event_get_user_data(e);
    if(k==12){
        int v=capacity_value();
        if(!v)return;
        lv_slider_set_value(batt_cap_slider,v,LV_ANIM_OFF);
        batt_cap_update_label();edit_cb(NULL);
        close_capacity(NULL);return;
    }
    if(cap_replace && k!=11)cap_text[0]=0;
    cap_replace=false;
    int len=strlen(cap_text);
    if(k==10)cap_text[0]=0;
    else if(k==11){if(len)cap_text[len-1]=0;}
    else if(len<3){cap_text[len]='0'+k;cap_text[len+1]=0;}
    cap_refresh();
}
static void cap_open(lv_event_t *e){
    (void)e;
    if(capacity_pad || desk_draft())return;
    snprintf(cap_text,sizeof cap_text,"%d",(int)lv_slider_get_value(batt_cap_slider));
    cap_replace=true;
    capacity_pad=sample_box(settings_scr,0,0,480,320,0,sol(PAPER));
    lv_obj_add_flag(capacity_pad,LV_OBJ_FLAG_CLICKABLE);
    solis_back(capacity_pad,close_capacity,0,0,50,45);
    caption(capacity_pad,solis_tr("模块标称容量","模組標稱容量","Module capacity"),54,11,INK);
    lv_obj_t *left=sample_box(capacity_pad,8,48,185,264,12,sol(PANEL));
    lv_obj_align(sample_text(left,"3 - 500 Ah",&meter_16,sol(SUB)),LV_ALIGN_TOP_MID,0,32);
    capacity_digits=sample_text(left,"",&meter_32,sol(INK));
    lv_obj_align(capacity_digits,LV_ALIGN_TOP_MID,0,101);
    lv_obj_align(sample_text(left,solis_tr("不写入保护板","不寫入保護板","Module only"),&meter_14,sol(ACCENT)),LV_ALIGN_BOTTOM_MID,0,-32);
    for(int j=0;j<12;j++){
        const char *s[]={"1","2","3","4","5","6","7","8","9",solis_tr("清空","清空","Clear"),"0",LV_SYMBOL_BACKSPACE};
        int code=(int[]){1,2,3,4,5,6,7,8,9,10,0,11}[j];
        lv_obj_t *k=key(capacity_pad,200+j%3*92,48+j/3*54,87,49,s[j],PANEL,INK,capacity_key,code);
        lv_obj_set_style_text_font(lv_obj_get_child(k,0),code==11?&lv_font_montserrat_24:code==10?&meter_16:&meter_24,0);
    }
    capacity_apply=key(capacity_pad,200,264,271,48,solis_tr("确定","確定","OK"),ACTION,WHITE,capacity_key,12);
    lv_obj_set_style_bg_color(capacity_apply,sol(LINE),LV_STATE_DISABLED);
    cap_refresh();
}
static void power_page(void){
    load_power_config();
    pending_cells=g_cell_count;
    power_type_dd=field(0,57,lang_power_mode(),123);
    lv_dropdown_set_options(power_type_dd,solis_tr("储能\n强启\n桌充","儲能\n強啟\n桌充","Storage\nBoost\nDesk"));
    lv_dropdown_set_selected(power_type_dd,g_power_type_idx);
    lv_obj_add_event_cb(power_type_dd,pack_changed,LV_EVENT_VALUE_CHANGED,NULL);
    batt_type_dd=field(62,57,solis_tr("电池类型","電池類型","Chemistry"),115);
    battery_choices();
    lv_dropdown_set_selected(batt_type_dd,g_batt_type_idx);
    lv_obj_add_event_cb(batt_type_dd,pack_changed,LV_EVENT_VALUE_CHANGED,NULL);
    cell_count_dd=field(124,57,solis_tr("电池串数","電池串數","Cells"),123);
    refresh_series();
    lv_obj_add_event_cb(cell_count_dd,pack_changed,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_t *summary=sheet(186,65);
    lv_obj_set_style_bg_color(summary,sol(INSET),0);
    lv_obj_set_pos(sample_text(summary,solis_tr("模块满充参考","模組滿充參考","Full pack reference"),&meter_14,sol(SUB)),13,5);
    profile_summary=sample_text(summary,"",&meter_20,sol(ACCENT));
    lv_obj_set_pos(profile_summary,12,30);
    profile_live=sample_text(summary,"",&meter_14,sol(SUB));
    lv_obj_align(profile_live,LV_ALIGN_RIGHT_MID,-13,7);
    lv_obj_t *cap=sheet(261,100);
    lv_obj_set_pos(sample_text(cap,solis_tr("标称容量","標稱容量","Capacity"),&meter_16,sol(INK)),14,10);
    lv_obj_t *edit=key(cap,163,0,162,42,"",SOFT,ACCENT,cap_open,0);
    batt_cap_value_lbl=lv_obj_get_child(edit,0);
    lv_obj_align(sample_text(edit,LV_SYMBOL_RIGHT,&lv_font_montserrat_14,sol(ACCENT)),LV_ALIGN_RIGHT_MID,-12,0);
    batt_cap_slider=slider(cap,70,61,194,3,500,g_batt_cap_ah,batt_cap_slider_cb);
    key(cap,10,43,46,46,"-",SOFT,INK,batt_cap_minus_cb,0);
    key(cap,278,43,46,46,"+",SOFT,INK,batt_cap_plus_cb,0);
    batt_cap_update_label();
    life_uv_dd=field(368,62,solis_tr("单节欠压","單節欠壓","Cell cutoff"),169);
    lv_obj_add_event_cb(life_uv_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_dropdown_set_options(life_uv_dd,"2.75V\n1.9V\n2.0V\n2.1V\n2.2V\n2.3V\n2.4V\n2.5V\n2.6V\n2.7V\n2.8V\n2.9V\n3.0V");
    lv_dropdown_set_selected(life_uv_dd,g_life_under_vol_idx);
    liion_uv_dd=field(368,62,solis_tr("单节欠压","單節欠壓","Cell cutoff"),169);
    lv_obj_add_event_cb(liion_uv_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_dropdown_set_options(liion_uv_dd,"3.0V\n2.6V\n2.7V\n2.8V\n2.9V\n3.1V\n3.2V\n3.3V");
    lv_dropdown_set_selected(liion_uv_dd,g_liion_under_vol_idx);
    desk_info=sheet(63,164);
    caption(desk_info,solis_tr("桌充模式","桌充模式","Desk mode"),14,14,INK);
    lv_obj_t *hint=sample_text(desk_info,solis_tr("保留电池设置，返回储能或强启时重新核对。桌充模式不能保证隔离电池。",
        "保留電池設定，返回儲能或強啟時重新核對。桌充模式不能保證隔離電池。",
        "Battery settings are kept. Check the pack when switching back. Desk mode does not isolate it."),&meter_16,sol(SUB));
    lv_obj_set_width(hint,300);lv_obj_set_pos(hint,15,54);
    pack_update();
}
static void power_type_save_cb(lv_event_t *e){
    (void)e;
    g_power_type_idx=lv_dropdown_get_selected(power_type_dd);
    if(g_power_type_idx!=2){
        g_batt_type_idx=lv_dropdown_get_selected(batt_type_dd);
        g_cell_count=selected_cells();
        g_life_under_vol_idx=lv_dropdown_get_selected(life_uv_dd);
        g_liion_under_vol_idx=lv_dropdown_get_selected(liion_uv_dd);
        g_batt_cap_ah=lv_slider_get_value(batt_cap_slider);
    }
    save_power_config();
    g_sw6306_config_dirty=0x07;
}
static void save_pack_after_review(void){
    if(!settings_scr || page!=POWER)return;
    if(!desk_draft()){
        pack_update();
        unsigned seen=observed_cells();
        if(!selected_cells() || (seen && seen!=selected_cells()))return;
    }
    power_type_save_cb(NULL);
    show_page(POWER);
}
static bool review_pack(void){
    bool desk=desk_draft();
    int type=lv_dropdown_get_selected(batt_type_dd),n=selected_cells();
    bool mode=lv_dropdown_get_selected(power_type_dd)!=g_power_type_idx;
    if(!desk){
        unsigned seen=observed_cells();
        if(!n || (seen && n!=seen)){
            pack_update();
            lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
            solis_confirm(solis_tr("请核对电池串数","請核對電池串數","Verify cell count"),
                solis_tr("所选串数与电池类型或保护板读数不符","所選串數與電池類型或保護板讀數不符",
                    "Check chemistry and protection board readings"),NULL);
            return true;
        }
    }
    if(!mode && type==g_batt_type_idx && n==g_cell_count &&
       g_life_under_vol_idx==lv_dropdown_get_selected(life_uv_dd) &&
       g_liion_under_vol_idx==lv_dropdown_get_selected(liion_uv_dd))return false;
    char summary[112];
    if(desk)snprintf(summary,sizeof summary,"%s",solis_tr("将重置电量估算，保留上次保存的电池设置",
        "將重設電量估算，保留上次儲存的電池設定","Resets SOC estimate. Keeps saved profile."));
    else{
        unsigned mv=full_cell_mv[type];
        const char *note=mode && lv_dropdown_get_selected(power_type_dd)!=1?
            solis_tr("将重置电量估算","將重設電量估算","Resets SOC estimate"):
            solis_tr("请与电池规格核对","請與電池規格核對","Verify against pack label");
        snprintf(summary,sizeof summary,"%dS x %u.%02u V = %u.%02u V\n%s",n,mv/1000,(mv/10)%100,mv*n/1000,(mv*n/10)%100,note);
    }
    solis_confirm(solis_tr("确认模块电源设置？","確認模組電源設定？","Apply module profile?"),summary,save_pack_after_review);
    return true;
}
