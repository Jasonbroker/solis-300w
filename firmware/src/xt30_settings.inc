// The role describes the wiring. It never switches a power path.
static bool xt30_draft;
static lv_obj_t *roles[2],*counted,*source,*role_hint;

static void role_labels(void){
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
    lv_obj_t *info=sheet(124,h);
    caption(info,solis_tr("顶部功率","頂部功率","IN / OUT"),13,h/4-11,SUB);
    caption(info,solis_tr("电池电流","電池電流","Pack current"),13,3*h/4-11,SUB);
    sample_box(info,13,h/2,308,1,0,sol(LINE));
    counted=sample_text(info,"",&lv_font_montserrat_16,sol(INK));
    lv_obj_align(counted,LV_ALIGN_RIGHT_MID,-13,-h/4);
    source=caption(info,"",0,0,INK);
    lv_obj_align(source,LV_ALIGN_RIGHT_MID,-13,h/4);
    role_hint=caption(pane,"",0,0,SUB);
    lv_obj_align(role_hint,LV_ALIGN_TOP_MID,0,BMS_LINK?257:234);
#if BMS_LINK
    lv_obj_t *row=sheet(302,76);
    caption(row,solis_tr("手机查看","手機查看","Phone access"),15,27,INK);
    share_button=key(row,180,14,142,48,"",SOFT,ACCENT,share_cb,0);
    share_update();
#endif
    role_labels();
}
