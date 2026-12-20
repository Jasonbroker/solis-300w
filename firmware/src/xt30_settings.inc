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
static void advanced_page(void){
    xt30_draft=xt30_internal();
    lv_obj_t *group=sheet(0,103);
    caption(group,solis_tr("XT30 用途","XT30 用途","XT30 role"),13,11,INK);
    const char *titles[]={solis_tr("外部端口","外部連接埠","External port"),
                          solis_tr("内置电源","內置電源","Internal battery")};
    for(int i=0;i<2;i++){
        roles[i]=key(group,10+i*160,45,154,48,titles[i],SOFT,INK,role_cb,i);
        if(g_vc_state.recording)lv_obj_add_state(roles[i],LV_STATE_DISABLED);
    }
    lv_obj_t *info=sheet(109,99);
    caption(info,solis_tr("顶部功率","頂部功率","IN / OUT"),13,13,SUB);
    caption(info,solis_tr("电池电流","電池電流","Pack current"),13,61,SUB);
    sample_box(info,13,49,308,1,0,sol(LINE));
    counted=sample_text(info,"",&lv_font_montserrat_16,sol(INK));
    lv_obj_align(counted,LV_ALIGN_RIGHT_MID,-13,-24);
    source=caption(info,"",0,0,INK);
    lv_obj_align(source,LV_ALIGN_RIGHT_MID,-13,24);
    role_hint=caption(pane,"",0,0,SUB);
    lv_obj_align(role_hint,LV_ALIGN_TOP_MID,0,219);
    role_labels();
}
