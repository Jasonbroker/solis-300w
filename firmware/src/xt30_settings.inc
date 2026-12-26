// The role describes the wiring. It never switches a power path.
static bool xt30_draft;
static lv_obj_t *roles[2],*counted,*source,*role_hint;

#if BMS_LINK
#include "xt30_counter.h"
#include "wall_clock.h"
static lv_obj_t *counter_key,*counter_status,*counter_clear,*counter_data[3];
static void counter_labels(lv_timer_t *timer){
    (void)timer;
    xt_totals v;
    xt_counter_state st=xt_counter_read(&v);
    bool ready=st==XT_READY && xt30_internal() && xt30_draft;
    const char *note=st==XT_STORAGE_ERROR?solis_tr("存储异常","儲存異常","Storage error"):
        st==XT_WAIT?solis_tr("正在读取","正在讀取","Loading"):
        !xt30_draft?solis_tr("仅限内置电源","僅限內置電源","Internal battery only"):
        !xt30_internal()?solis_tr("请先保存用途","請先儲存用途","Save role first"):
        v.enabled?solis_tr("积分中","積分中","Running"):solis_tr("已暂停","已暫停","Paused");
    char line[64];
    if(v.started && ready){
        uint8_t t[6];wall_split(v.started,t);
        snprintf(line,sizeof line,"%s   %02u-%02u %02u:%02u",note,t[1],t[2],t[3],t[4]);
        note=line;
    }
    if(strcmp(lv_label_get_text(counter_status),note))lv_label_set_text(counter_status,note);
    if(ready)lv_obj_clear_state(counter_key,LV_STATE_DISABLED);
    else lv_obj_add_state(counter_key,LV_STATE_DISABLED);
    if(ready && (v.in_ua_ms || v.out_ua_ms))lv_obj_clear_state(counter_clear,LV_STATE_DISABLED);
    else lv_obj_add_state(counter_clear,LV_STATE_DISABLED);
    lv_obj_t *label=lv_obj_get_child(counter_key,0);
    const char *action=v.enabled?solis_tr("暂停","暫停","Pause"):solis_tr("开启","開啟","Enable");
    if(strcmp(lv_label_get_text(label),action))lv_label_set_text(label,action);
    lv_obj_set_style_bg_color(counter_key,sol(v.enabled?ACTION:SOFT),0);
    lv_obj_set_style_text_color(label,sol(v.enabled?WHITE:ACCENT),0);
    for(unsigned i=0;i<3;i++){
        uint64_t q=i==0?v.in_ua_ms:v.out_ua_ms;
        uint64_t w=i==0?v.in_uw_ms:v.out_uw_ms;
        if(i==2){
            q=v.in_ua_ms>=q?v.in_ua_ms-q:q-v.in_ua_ms;
            w=v.in_uw_ms>=w?v.in_uw_ms-w:w-v.in_uw_ms;
        }
        bool large=q>=360000000000000ull;
        uint64_t tenth=q/(large?360000000000ull:360000000ull);
        uint64_t wh=w/36000000000ull;
        const char *qs=i!=2 || !tenth?"":v.in_ua_ms>v.out_ua_ms?"+":"-";
        const char *ws=i!=2 || !wh?"":v.in_uw_ms>v.out_uw_ms?"+":"-";
        snprintf(line,sizeof line,"%s%lu.%u %s   %s%lu.%02u Wh",qs,(unsigned long)(tenth/10),
                 (unsigned)(tenth%10),large?"Ah":"mAh",ws,(unsigned long)(wh/100),(unsigned)(wh%100));
        if(strcmp(lv_label_get_text(counter_data[i]),line))lv_label_set_text(counter_data[i],line);
    }
}
static void counter_toggle(lv_event_t *e){
    (void)e;
    xt_totals v;
    if(xt30_draft && xt30_internal() && xt_counter_read(&v)==XT_READY)
        xt_counter_change(!v.enabled,false);
    counter_labels(NULL);
}
static void counter_reset(void){
    xt_totals v;
    if(xt_counter_read(&v)==XT_READY)xt_counter_change(v.enabled,true);
    counter_labels(NULL);
}
static void counter_ask(lv_event_t *e){
    (void)e;
    solis_confirm(solis_tr("清零容量积分","清零容量積分","Reset totals"),
                  solis_tr("清零 XT30 充入和放出累计值","清零 XT30 充入和放出累計值",
                           "Clear XT30 charge and discharge totals?"),counter_reset);
}
static void counter_delete(lv_event_t *e){lv_timer_del(lv_event_get_user_data(e));}
static void counter_panel(void){
    lv_obj_t *card=sheet(124,234);
#ifdef SOLIS_DEV_SLOT
    caption(card,solis_tr("XT30 容量积分","XT30 容量積分","XT30 capacity"),14,15,INK);
#else
    caption(card,solis_tr("XT30 积分 (本次)","XT30 積分 (本次)","XT30 session"),14,15,INK);
#endif
    counter_status=caption(card,"",14,43,SUB);
    counter_key=key(card,221,13,101,49,"",SOFT,ACCENT,counter_toggle,0);
    sample_box(card,13,75,308,1,0,sol(LINE));
    const char *names[]={solis_tr("充入","充入","In"),solis_tr("放出","放出","Out"),solis_tr("净值","淨值","Net")};
    for(int i=0;i<3;i++){
        caption(card,names[i],14,86+i*32,i==2?ACCENT:SUB);
        counter_data[i]=sample_text(card,"",&lv_font_montserrat_16,sol(i==2?ACCENT:INK));
        lv_obj_align(counter_data[i],LV_ALIGN_TOP_RIGHT,-14,88+i*32);
    }
    counter_clear=key(card,11,183,311,41,solis_tr("清零","清零","Reset totals"),SOFT,INK,counter_ask,0);
    lv_obj_add_event_cb(card,counter_delete,LV_EVENT_DELETE,lv_timer_create(counter_labels,1000,NULL));
}
#endif
static void role_labels(void){
#if BMS_LINK
    counter_labels(NULL);
#endif
    for(int i=0;i<2;i++){
        bool selected=i==xt30_draft;
        lv_obj_set_style_bg_color(roles[i],sol(selected?ACTION:SOFT),0);
        lv_obj_set_style_text_color(lv_obj_get_child(roles[i],0),sol(selected?WHITE:INK),0);
    }
    lv_label_set_text(counted,xt30_draft?"USB / DC":"USB / DC / XT30");
    lv_label_set_text(source,xt30_draft?
        solis_tr("无 BQ 时用 XT30","無 BQ 時用 XT30","BQ then XT30"):
        solis_tr("无 BQ 时估算","無 BQ 時估算","BQ then estimate"));
    lv_label_set_text(role_hint,g_vc_state.recording?
        solis_tr("停止记录后可更改","停止記錄後可更改","Stop recording to change role"):
        xt30_draft?solis_tr("仅限电池只接 XT30 时使用","僅限電池只接 XT30 時使用","Battery on XT30 only"):
                   solis_tr("XT30 计入外部输入和输出","XT30 計入外部輸入和輸出","XT30 counts as external I/O"));
}
static void role_cb(lv_event_t *e){
    if(g_vc_state.recording)return;
    xt30_draft=(intptr_t)lv_event_get_user_data(e)!=0;
    role_labels();
    edit_cb(e);
}
#if BMS_LINK
#if defined(SOLIS_SERVICES) && !defined(SOLIS_SIM)
#include "phone_settings.h"
static void control_cb(lv_event_t *e){
    (void)e;
    unsigned code;
    if(phone_bound()){
        solis_confirm(solis_tr("解除手机绑定","解除手機綁定","Remove phone"),
            solis_tr("原手机将无法再修改端口参数","原手機將無法再修改連接埠參數","Revoke this phone's control access?"),phone_revoke);
    }else if(phone_pending(&code)){
        char text[96];
        lv_snprintf(text,sizeof text,solis_tr("请核对手机上的配对码\n%08u","請核對手機上的配對碼\n%08u","Check this code on your phone\n%08u"),code);
        solis_confirm(solis_tr("允许修改端口参数","允許修改連接埠參數","Allow port changes"),text,phone_accept);
    }else{
        solis_confirm(solis_tr("手机控制","手機控制","Phone control"),
            solis_tr("请开启手机查看，再从小程序发起绑定","請開啟手機查看，再從小程式發起綁定","Enable sharing and request pairing in Solis."),NULL);
    }
}
#endif
static lv_obj_t *share_button;
static void share_update(void){
    bool share_display=bt_sharing();
    lv_obj_t *label=lv_obj_get_child(share_button,0);
    lv_label_set_text(label,share_display?solis_tr("停止共享","停止共享","Stop sharing"):
        solis_tr("开启","開啟","Enable"));
    lv_obj_set_style_bg_color(share_button,sol(share_display?ACTION:SOFT),0);
    lv_obj_set_style_text_color(label,sol(share_display?WHITE:ACCENT),0);
}
static void share_set(bool on){
    bt_share(on);
    sys_config_save();
    sys_config_flush_now();
    share_update();
}
static void share_start(void){share_set(true);}
static void share_cb(lv_event_t *e){
    (void)e;
    if(bt_sharing()){share_set(false);return;}
    solis_confirm(solis_tr("开启手机查看","開啟手機查看","Share readings"),
                  solis_tr("附近手机可查看数据，重启后保持开启","附近手機可查看資料，重啟後保持開啟",
                           "Nearby phones can read data until you turn this off."),share_start);
}
#endif
static void advanced_page(void){
    xt30_draft=xt30_internal();
    lv_obj_t *group=sheet(0,114);
    caption(group,solis_tr("XT30 用途","XT30 用途","XT30 role"),15,14,INK);
    const char *titles[]={solis_tr("外部端口","外部連接埠","External port"),
                          solis_tr("内置电源","內置電源","Internal battery")};
    for(int i=0;i<2;i++){
        roles[i]=key(group,10+i*160,51,154,50,titles[i],SOFT,INK,role_cb,i);
        if(g_vc_state.recording)lv_obj_add_state(roles[i],LV_STATE_DISABLED);
    }
    const int h=BMS_LINK?114:100;
#if BMS_LINK
    counter_panel();
#endif
    lv_obj_t *info=sheet(BMS_LINK?454:124,h);
    caption(info,solis_tr("顶部功率","頂部功率","IN / OUT"),13,h/4-11,SUB);
    caption(info,solis_tr("电池电流","電池電流","Pack current"),13,3*h/4-11,SUB);
    sample_box(info,13,h/2,308,1,0,sol(LINE));
    counted=sample_text(info,"",&lv_font_montserrat_16,sol(INK));
    lv_obj_align(counted,LV_ALIGN_RIGHT_MID,-13,-h/4);
    source=caption(info,"",0,0,INK);
    lv_obj_align(source,LV_ALIGN_RIGHT_MID,-13,h/4);
    role_hint=caption(pane,"",0,0,SUB);
    lv_obj_align(role_hint,LV_ALIGN_TOP_MID,0,BMS_LINK?582:234);
#if BMS_LINK
    lv_obj_t *row=sheet(368,76);
    caption(row,solis_tr("手机查看","手機查看","Phone access"),15,27,INK);
    share_button=key(row,180,14,142,48,"",SOFT,ACCENT,share_cb,0);
    share_update();
#if defined(SOLIS_SERVICES) && !defined(SOLIS_SIM)
    row=sheet(620,76);
    caption(row,solis_tr("手机控制","手機控制","Phone control"),15,27,INK);
    key(row,180,14,142,48,solis_tr("管理绑定","管理綁定","Manage"),SOFT,ACCENT,control_cb,0);
#endif
#endif
    role_labels();
}
