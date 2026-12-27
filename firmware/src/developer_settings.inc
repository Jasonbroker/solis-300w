/* Settings present a single upgrade action for the installed layout. */
#ifdef SOLIS_DEV_SLOT
#include "loader.h"
#endif

static void about_open(lv_event_t *e){
    (void)e;
    if(prompt)return;
    lv_obj_t *box=dialog();
    lv_obj_align(sample_text(box,"Solis",&lv_font_montserrat_24,sol(INK)),
                 LV_ALIGN_TOP_MID,0,16);
    lv_obj_align(sample_text(box,SOLIS_APP_VERSION,&lv_font_montserrat_16,sol(ACCENT)),
                 LV_ALIGN_TOP_MID,0,56);
    key(box,12,100,348,46,lang_confirm(),SOFT,INK,close_dialog_cb,0);
}

typedef enum { RESTART_APP, RESTART_BL, RESTART_SWITCH } restart_target_t;
// Panel actions use their own confirmation. The BL owns trial rollback.
static void restart_confirm(lv_event_t *e){
    restart_target_t target=(uintptr_t)lv_event_get_user_data(e);
#if defined(SOLIS_DEV_SLOT) && defined(SOLIS_SERVICES) && !defined(SOLIS_SIM)
    if(boot_storage_busy()){
        lv_label_set_text(upgrade_status,solis_tr("请稍后重试","請稍後重試","Try again shortly"));
        return;
    }
#endif
    if(log_device_busy()){
        lv_label_set_text(upgrade_status,solis_tr("正在保存，请稍后重试","正在儲存，請稍後重試","Saving, try again"));
        return;
    }
    lv_label_set_text(upgrade_status,solis_tr("正在重启","正在重新啟動","Restarting"));
    lv_refr_now(NULL);
    sys_config_flush_now();
    switch(target){
    case RESTART_APP:
        NVIC_SystemReset();
        return;
    case RESTART_BL:
#ifdef SOLIS_DEV_SLOT
        if(developer_request())NVIC_SystemReset();
        else lv_label_set_text(upgrade_status,solis_tr("无法写入升级请求","無法寫入升級請求","Update request failed"));
#else
        factory_bl_restart();
#endif
        return;
    case RESTART_SWITCH:
#ifdef SOLIS_DEV_SLOT
        if(developer_switch())NVIC_SystemReset();
        else lv_label_set_text(upgrade_status,solis_tr("切换失败，请检查固件","切換失敗，請檢查韌體","Switch failed. Check image"));
#endif
        return;
    }
}

static void restart_prompt(lv_event_t *e){
    if(prompt)return;
    restart_target_t target=(uintptr_t)lv_event_get_user_data(e);
    const char *title,*note;
    switch(target){
#ifdef SOLIS_DEV_SLOT
    case RESTART_SWITCH:
        title=SOLIS_DEV_SLOT?
            solis_tr("切换到 A 区稳定版？","切換到 A 區穩定版？","Switch to A / Stable?"):
            solis_tr("切换到 B 区 Beta？","切換到 B 區 Beta？","Switch to B / Beta?");
        note=solis_tr("重启后生效，两个分区均保留","重新啟動後生效，兩個分區均保留",
                      "Restart and keep both images");
        break;
#endif
    case RESTART_APP:
        title=solis_tr("重启设备？","重新啟動裝置？","Restart device?");
        note=solis_tr("重新启动当前应用","重新啟動目前的應用程式","Start the current app again");
        break;
    case RESTART_BL:
        title=solis_tr("重启进入 BL？","重新啟動進入 BL？","Restart into BL?");
#ifdef SOLIS_DEV_SLOT
        note=solis_tr("通过 USB 直传或 U 盘更新 B 区","透過 USB 直傳或升級碟更新 B 區",
                      "Update B via USB or USB drive");
#else
        note=solis_tr("重启后通过升级盘刷入 APP.BIN","重新啟動後透過升級碟刷入 APP.BIN",
                      "Use APP.BIN on the USB drive");
#endif
        break;
    default:return;
    }
    lv_obj_t *box=dialog();
    upgrade_status=caption(box,title,0,0,INK);
    lv_obj_align(upgrade_status,LV_ALIGN_TOP_MID,0,19);
    lv_obj_align(caption(box,note,0,0,SUB),LV_ALIGN_TOP_MID,0,57);
    key(box,12,100,171,46,lang_cancel(),SOFT,INK,close_dialog_cb,0);
    key(box,189,100,171,46,lang_confirm(),ACTION,WHITE,restart_confirm,target);
}

static const char *usb_debug_hint(bool on){
    if(!on)return solis_tr("仅连接可信电脑时开启","僅連接可信電腦時開啟","Enable only with a trusted PC");
#ifdef SOLIS_DEV_SLOT
    return solis_tr("电脑可直接进入 BL","電腦可直接進入 BL","PC can start BL directly");
#else
    return solis_tr("电脑可从首页进入 BL","電腦可從首頁進入 BL","PC can start BL from Home");
#endif
}
static void usb_debug_changed(lv_event_t *e){
    bool on=lv_obj_has_state(lv_event_get_target(e),LV_STATE_CHECKED);
    lv_label_set_text(lv_event_get_user_data(e),usb_debug_hint(on));
    if(usb_upgrade_enabled(g_sys_config.reserved_bri[0])==on)return;
    solis_balance_t b=solis_get_balance();
    g_sys_config.reserved_bri[0]=display_slot(b.blue,b.green,on);
    sys_config_save();
    sys_config_flush_now();
}

static void restart_row(int y,restart_target_t target,const char *title,const char *icon){
    bool app=target==RESTART_APP;
    lv_obj_t *row=key(pane,0,y,334,app?54:70,title,PANEL,INK,restart_prompt,target);
    lv_obj_align(lv_obj_get_child(row,0),app?LV_ALIGN_LEFT_MID:LV_ALIGN_TOP_LEFT,16,app?0:11);
    lv_obj_align(sample_text(row,icon,&lv_font_montserrat_16,sol(ACCENT)),LV_ALIGN_RIGHT_MID,-21,0);
    if(app)return;
    lv_obj_t *note=caption(row,"",16,39,SUB);
#ifdef SOLIS_DEV_SLOT
    lv_label_set_text(note,solis_tr("USB 直传  /  U 盘升级","USB 直傳  /  升級碟","USB transfer  /  USB drive"));
#else
    lv_label_set_text(note,solis_tr("升级盘  /  APP.BIN","升級碟  /  APP.BIN","USB drive  /  APP.BIN"));
#endif
}

static void developer_page(void){
    lv_obj_t *usb=sheet(0,76);
    caption(usb,solis_tr("USB 调试","USB 偵錯","USB debugging"),16,13,INK);
    bool on=usb_upgrade_enabled(g_sys_config.reserved_bri[0]);
    lv_obj_t *note=caption(usb,usb_debug_hint(on),16,44,SUB);
    lv_obj_t *sw=solis_switch(usb);
    lv_obj_set_size(sw,58,32);
    lv_obj_set_pos(sw,258,9);
    lv_obj_set_ext_click_area(sw,8);
    if(on)lv_obj_add_state(sw,LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw,usb_debug_changed,LV_EVENT_VALUE_CHANGED,note);
#ifdef SOLIS_DEV_SLOT
    for(int i=0;i<2;i++){
        const char *name=i?"B  /  Beta":solis_tr("A  /  稳定版","A  /  穩定版","A  /  Stable");
        bool active=i==SOLIS_DEV_SLOT;
        lv_obj_t *button=key(pane,i*170,86,164,54,name,active?ACTION:PANEL,
                             active?WHITE:INK,restart_prompt,RESTART_SWITCH);
        if(active){
            lv_obj_clear_flag(button,LV_OBJ_FLAG_CLICKABLE);
            lv_obj_align(lv_obj_get_child(button,0),LV_ALIGN_CENTER,11,0);
            lv_obj_align(sample_text(button,LV_SYMBOL_OK,&lv_font_montserrat_14,sol(WHITE)),
                         LV_ALIGN_LEFT_MID,16,0);
        }
    }
#else
    restart_row(86,RESTART_APP,solis_tr("普通重启","一般重新啟動","Restart"),LV_SYMBOL_REFRESH);
#endif
    restart_row(150,RESTART_BL,solis_tr("重启进入 BL","重新啟動進入 BL","Restart into BL"),LV_SYMBOL_USB);
#ifdef SOLIS_DEV_SLOT
    key(pane,0,230,110,54,solis_tr("普通重启","一般重啟","Restart"),PANEL,INK,restart_prompt,RESTART_APP);
    lv_obj_t *about=key(pane,118,230,216,54,solis_tr("关于","關於","About"),PANEL,INK,about_open,0);
#else
    lv_obj_t *about=key(pane,0,230,334,54,solis_tr("关于","關於","About"),PANEL,INK,about_open,0);
#endif
    lv_obj_align(lv_obj_get_child(about,0),LV_ALIGN_LEFT_MID,16,0);
#ifdef SOLIS_DEV_SLOT
    lv_obj_align(sample_text(about,SOLIS_APP_VERSION,&lv_font_montserrat_14,sol(SUB)),
                 LV_ALIGN_RIGHT_MID,-31,0);
#else
    lv_obj_align(sample_text(about,"Solis " SOLIS_APP_VERSION,&lv_font_montserrat_14,sol(SUB)),
                 LV_ALIGN_RIGHT_MID,-43,0);
#endif
    lv_obj_align(sample_text(about,LV_SYMBOL_RIGHT,&lv_font_montserrat_14,sol(ACCENT)),
                 LV_ALIGN_RIGHT_MID,-17,0);
}
