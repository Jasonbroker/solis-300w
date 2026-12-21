/* Shared by standalone and Next BL applications. */
#include "next_request.h"
#ifdef SOLIS_DEV_SLOT
#include "loader.h"

static const char *update_slot(void){
    return SOLIS_DEV_SLOT==0?solis_tr("B 区","B 區","Slot B"):solis_tr("A 区","A 區","Slot A");
}
#endif

static void about_open(lv_event_t *e){
    (void)e;
    if(prompt)return;
    lv_obj_t *box=dialog();
    lv_obj_align(sample_text(box,"Solis",&lv_font_montserrat_24,sol(INK)),
                 LV_ALIGN_TOP_MID,0,16);
    lv_obj_align(sample_text(box,SOLIS_VERSION,&lv_font_montserrat_16,sol(ACCENT)),
                 LV_ALIGN_TOP_MID,0,56);
    key(box,12,100,348,46,lang_confirm(),SOFT,INK,close_dialog_cb,0);
}

typedef enum { RESTART_APP, RESTART_NEXT, RESTART_FACTORY, RESTART_SWITCH } restart_target_t;
static bool restart_allowed(restart_target_t target){
#ifdef SOLIS_DEV_SLOT
    if(!solis_dev_ready)return false;
#endif
    if(target==RESTART_NEXT || target==RESTART_SWITCH)
        return upgrade_idle(solis_restart_state,xt30_internal());
    return solis_restart_state==REBOOT_IDLE;
}

static const char *restart_error(restart_target_t target){
#ifdef SOLIS_DEV_SLOT
    if(!solis_dev_ready)return solis_tr("应用尚未确认","應用程式尚未確認","App not confirmed");
    if(restart_allowed(target))return solis_tr("无法写入升级请求","無法寫入升級請求","Update request failed");
#else
    (void)target;
#endif
    switch(solis_restart_state){
    case REBOOT_DC:return solis_tr("请先关闭 DC","請先關閉 DC","Turn off DC first");
    case REBOOT_MPPT:return solis_tr("请先关闭 MPPT","請先關閉 MPPT","Turn off MPPT first");
    case REBOOT_POWER_OFF:return solis_tr("正在关机","正在關機","Shutting down");
    case REBOOT_USB1:return solis_tr("USB1 正在使用","USB1 正在使用","USB1 is active");
    case REBOOT_USB2:return solis_tr("USB2 正在使用","USB2 正在使用","USB2 is active");
    case REBOOT_USB3:return solis_tr("USB3 状态不允许重启","USB3 狀態不允許重啟","Check USB3 power direction");
    case REBOOT_XT30:return solis_tr("XT30 电流超过 50 mA","XT30 電流超過 50 mA","XT30 current exceeds 50 mA");
    default:return solis_tr("正在检查端口","正在檢查連接埠","Checking ports");
    }
}

static void restart_confirm(lv_event_t *e){
    restart_target_t target=(uintptr_t)lv_event_get_user_data(e);
    if(!restart_allowed(target)){
        lv_label_set_text(upgrade_status,restart_error(target));
        return;
    }
    lv_label_set_text(upgrade_status,solis_tr("正在重启","正在重新啟動","Restarting"));
    lv_refr_now(NULL);
    sys_config_flush_now();
    switch(target){
    case RESTART_APP:
        NVIC_SystemReset();
        return;
    case RESTART_NEXT:
#ifdef SOLIS_DEV_SLOT
        firmware_upgrade_trigger();
#else
        mark_next_request();
        NVIC_SystemReset();
#endif
        return;
    case RESTART_FACTORY:
        factory_bl_restart();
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
    case RESTART_NEXT:
        title=solis_tr("重启进入 Next BL？","重新啟動進入 Next BL？","Restart into Next BL?");
#ifdef SOLIS_DEV_SLOT
        note=SOLIS_DEV_SLOT?
            solis_tr("目标为 A 稳定区，仅刷已验证版本","目標為 A 穩定區，僅刷已驗證版本","A is for verified stable builds only"):
            solis_tr("重启后请从电脑发送固件","重新啟動後請從電腦傳送韌體","Send firmware from PC after restart");
#else
        note=solis_tr("未进入升级时自动返回首页","未進入升級時自動返回首頁","Returns to Home if no update starts");
#endif
        break;
    case RESTART_FACTORY:
        title=solis_tr("重启进入原厂 BL？","重新啟動進入原廠 BL？","Restart into factory BL?");
#ifdef SOLIS_DEV_SLOT
        note=solis_tr("刷入普通固件将覆盖 Next BL","刷入一般韌體將覆蓋 Next BL",
                      "Flashing APP.BIN replaces Next BL");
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
    key(box,189,100,171,46,lang_confirm(),target==RESTART_FACTORY?WARN:ACTION,WHITE,restart_confirm,target);
}

static const char *usb_debug_hint(bool on){
    if(!on)return solis_tr("仅连接可信电脑时开启","僅連接可信電腦時開啟","Enable only with a trusted PC");
#ifdef SOLIS_DEV_SLOT
    return solis_tr("电脑可从首页进入 Next BL","電腦可從首頁進入 Next BL","PC can start Next BL from Home");
#else
    return solis_tr("电脑可从首页发起原厂升级","電腦可從首頁發起原廠升級","PC can start USB IAP from Home");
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
    lv_obj_t *row=key(pane,0,y,334,app?46:60,title,PANEL,INK,restart_prompt,target);
    lv_obj_align(lv_obj_get_child(row,0),app?LV_ALIGN_LEFT_MID:LV_ALIGN_TOP_LEFT,16,app?0:6);
    lv_obj_align(sample_text(row,icon,&lv_font_montserrat_16,sol(ACCENT)),LV_ALIGN_RIGHT_MID,-21,0);
    if(app)return;
    lv_obj_t *note=caption(row,"",16,33,SUB);
    if(target==RESTART_FACTORY){
        lv_label_set_text(note,solis_tr("升级盘  /  APP.BIN","升級碟  /  APP.BIN","USB drive  /  APP.BIN"));
        return;
    }
#ifdef SOLIS_DEV_SLOT
    lv_label_set_text_fmt(note,solis_tr("USB 直传  /  目标 %s","USB 直傳  /  目標 %s","USB target  /  %s"),update_slot());
#else
    lv_label_set_text(note,solis_tr("USB 直传","USB 直傳","USB transfer"));
#endif
}

static void developer_page(void){
    lv_obj_t *usb=sheet(0,68);
    caption(usb,solis_tr("USB 调试","USB 偵錯","USB debugging"),16,9,INK);
    bool on=usb_upgrade_enabled(g_sys_config.reserved_bri[0]);
    lv_obj_t *note=caption(usb,usb_debug_hint(on),16,39,SUB);
    lv_obj_t *sw=solis_switch(usb);
    lv_obj_set_size(sw,58,32);
    lv_obj_set_pos(sw,258,5);
    lv_obj_set_ext_click_area(sw,8);
    if(on)lv_obj_add_state(sw,LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw,usb_debug_changed,LV_EVENT_VALUE_CHANGED,note);
#ifdef SOLIS_DEV_SLOT
    for(int i=0;i<2;i++){
        const char *name=i?"B  /  Beta":solis_tr("A  /  稳定版","A  /  穩定版","A  /  Stable");
        bool active=i==SOLIS_DEV_SLOT;
        lv_obj_t *button=key(pane,i*170,74,164,46,name,active?ACTION:PANEL,
                             active?WHITE:INK,restart_prompt,RESTART_SWITCH);
        if(active){
            lv_obj_clear_flag(button,LV_OBJ_FLAG_CLICKABLE);
            lv_obj_align(lv_obj_get_child(button,0),LV_ALIGN_CENTER,11,0);
            lv_obj_align(sample_text(button,LV_SYMBOL_OK,&lv_font_montserrat_14,sol(WHITE)),
                         LV_ALIGN_LEFT_MID,16,0);
        }
    }
#else
    restart_row(74,RESTART_APP,solis_tr("普通重启","一般重新啟動","Restart"),LV_SYMBOL_REFRESH);
#endif
    restart_row(126,RESTART_NEXT,solis_tr("重启进入 Next BL","重新啟動進入 Next BL","Restart into Next BL"),LV_SYMBOL_USB);
    restart_row(192,RESTART_FACTORY,solis_tr("重启进入原厂 BL","重新啟動進入原廠 BL","Restart into factory BL"),LV_SYMBOL_DRIVE);
#ifdef SOLIS_DEV_SLOT
    key(pane,0,258,116,46,solis_tr("普通重启","一般重新啟動","Restart"),PANEL,INK,restart_prompt,RESTART_APP);
    lv_obj_t *about=key(pane,122,258,212,46,solis_tr("关于","關於","About"),PANEL,INK,about_open,0);
#else
    lv_obj_t *about=key(pane,0,258,334,46,solis_tr("关于","關於","About"),PANEL,INK,about_open,0);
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
