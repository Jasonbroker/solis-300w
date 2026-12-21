// The BLE page never routes to the wired BQ editor.
static bms_info displayed;
static bool searching;
static bms_id connecting;
static const char *brand(uint8_t b){
    return b==3?TR("锂安","鋰安","LiAn"):"BQ40Z80";
}
static bool confirm_forget;
static void mode_cb(lv_event_t *e){
    bool ble=arg(e);
    if(ble==bt_mode() || bq_config_df_busy() || ui.status==BQCFG_ST_UNLOCKING)return;
    if(ble && g_sys_config.bq_connected)CONFIG_COMMAND(CLOSE,request_close);
    confirm_forget=false;
    bt_set_mode(ble);
    g_bq_detect_req=ble?2:1;
    sys_config_save();
    ui.loaded=ui.online=ui.live=false;
    ui.refresh_menu=true;
    connecting=bt_saved();searching=ble && !connecting.brand;
}
static bool showing_share;
static void share_start(void){
    if(bt_mode()){bt_share(true);ui.refresh_menu=true;}
}
static void share_cb(lv_event_t *e){
    (void)e;
    if(bt_sharing()){bt_share(false);ui.refresh_menu=true;return;}
    solis_confirm(TR("开启手机查看","開啟手機查看","Share readings"),
                  TR("附近手机可查看数据 15 分钟","附近手機可查看資料 15 分鐘",
                     "Nearby phones can view data for 15 min"),share_start);
}
static void mode_bar(lv_obj_t *p){
    int step=bt_mode()?108:170;
    showing_share=bt_sharing();
    if(bt_mode())key(p,216,0,118,39,showing_share?TR("停止共享","停止共享","Stop sharing"):
          TR("手机查看","手機查看","Phone"),16,showing_share?ACTION:SOFT,
          showing_share?WHITE:ACCENT,share_cb,0);
    const char *m[]={TR("有线连接","有線連接","Wired"),TR("蓝牙连接","藍牙連接","Bluetooth")};
    for(int i=0;i<2;i++){
        bool active=i==bt_mode();
        lv_obj_t *b=key(p,step*i,0,step-6,39,m[i],16,active?ACTION:SOFT,active?WHITE:INK,mode_cb,i);
        if(ui.busy || ui.status==BQCFG_ST_UNLOCKING)lv_obj_add_state(b,LV_STATE_DISABLED);
    }
}
static void find_cb(lv_event_t *e){
    (void)e;
    if(!bt_mode())return;
    confirm_forget=false;
    searching=!searching;
    connecting=bt_saved();
    if(!connecting.brand)searching=true;
    bt_browse(searching);
    ui.refresh_menu=true;
}
static void choose_cb(lv_event_t *e){
    int i=arg(e);
    if(!bt_mode() || !searching || i<0 || i>=displayed.count)return;
    connecting=displayed.peer[i].id;
    bt_select(connecting);
    searching=false;
    ui.refresh_menu=true;
}
static void forget_cb(lv_event_t *e){
    (void)e;
    bms_id saved=bt_saved();
    if(!bt_mode() || !saved.brand || memcmp(&saved,&connecting,sizeof saved))return;
    if(!confirm_forget)confirm_forget=true;
    else{
        bt_forget();
        connecting=(bms_id){0};searching=true;confirm_forget=false;
    }
    ui.refresh_menu=true;
}
static void wireless_menu(lv_obj_t *p){
    bt_copy(&displayed);
    const bms_info *s=&displayed;
    bms_id saved=bt_saved();
    char text[52];
    if(searching){
        label(p,TR("附近的保护板","附近的保護板","Nearby BMS"),16,INK,LV_ALIGN_TOP_LEFT,8,59);
        if(saved.brand)key(p,222,47,112,39,TR("返回设备","返回設備","Back"),16,SOFT,ACCENT,find_cb,0);
        else label(p,TR("搜索中","搜尋中","Scanning"),14,SUB,LV_ALIGN_TOP_RIGHT,-14,61);
        if(!s->count){
            label(p,s->state==BMS_ABSENT?TR("等待蓝牙模块","等待藍牙模組","Waiting for receiver"):
                  TR("正在搜索附近的保护板","正在搜尋附近的保護板","Searching for a BMS"),
                  16,SUB,LV_ALIGN_CENTER,0,12);
        }
        for(int i=0;i<s->count;i++){
            bms_peer peer=s->peer[i];
            lv_obj_t *row=button(p,0,91+i*53,334,48,PANEL,choose_cb,i);
            snprintf(text,sizeof text,"%s  %05u",brand(peer.id.brand),bt_suffix(peer.id));
            label(row,text,16,INK,LV_ALIGN_LEFT_MID,12,0);
            if(!memcmp(&peer.id,&saved,sizeof saved))
                label(row,TR("上次","上次","Last"),14,GREEN,LV_ALIGN_RIGHT_MID,-116,0);
            snprintf(text,sizeof text,"%d dBm",peer.dbm);
            label(row,text,14,SUB,LV_ALIGN_RIGHT_MID,-36,0);
            label(row,LV_SYMBOL_RIGHT,14,SUB,LV_ALIGN_RIGHT_MID,-12,0);
        }
        return;
    }
    bool live=s->state==BMS_LIVE;
    lv_obj_t *row=box(p,0,46,334,51,PANEL);
    snprintf(text,sizeof text,"%s  %05u",brand(connecting.brand),bt_suffix(connecting));
    label(row,text,16,INK,LV_ALIGN_LEFT_MID,11,0);
    key(row,220,5,107,41,TR("切换设备","切換設備","Switch"),16,SOFT,ACCENT,find_cb,0);
    const char *state=live?TR("已连接","已連接","Connected"):
        !s->state?TR("等待蓝牙模块","等待藍牙模組","Waiting for receiver"):
        s->state==BMS_LINKED?TR("正在核对数据","正在核對數據","Checking data"):
        TR("正在连接","正在連接","Connecting");
    label(p,state,16,live?GREEN:SUB,LV_ALIGN_TOP_LEFT,11,111);
    if(!memcmp(&saved,&connecting,sizeof saved)){
        key(p,204,101,130,43,confirm_forget?TR("确认忘记","確認忘記","Confirm forget"):
            TR("忘记设备","忘記設備","Forget device"),14,SOFT,DANGER,forget_cb,0);
    }
    lv_obj_t *settings=box(p,0,155,334,59,PANEL);
    const char *title=connecting.brand==3?TR("锂安设置","鋰安設定","LiAn settings"):
                                        TR("BQ 蓝牙设置","BQ 藍牙設定","BQ Bluetooth");
    label(settings,title,16,INK,LV_ALIGN_LEFT_MID,12,0);
    label(settings,TR("暂不支持","暫不支援","Unavailable"),16,SUB,LV_ALIGN_RIGHT_MID,-13,0);
}
