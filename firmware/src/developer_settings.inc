/* Shared by standalone and Next BL applications. */
#include "next_request.h"
#ifdef SOLIS_DEV_SLOT
#include "loader.h"

static const char *slot_name(bool inactive){
    bool b=(SOLIS_DEV_SLOT!=0)^inactive;
    return b?solis_tr("B 区","B 區","Slot B"):solis_tr("A 区","A 區","Slot A");
}
#endif

static void about_open(lv_event_t *e){
    (void)e;
    if(prompt)return;
    lv_obj_t *box=dialog();
    // Keep the full ID contiguous for the PD300 tool's offline BIN check.
    static const char id[]="Solis " SOLIS_VERSION " / " APP_FW_VERSION;
    const char *base=id+sizeof("Solis " SOLIS_VERSION " / ")-1;
    lv_obj_set_pos(sample_text(box,"Solis",&lv_font_montserrat_16,sol(INK)),16,18);
    lv_obj_align(sample_text(box,SOLIS_VERSION,&lv_font_montserrat_16,sol(ACCENT)),
                 LV_ALIGN_TOP_RIGHT,-16,18);
    sample_box(box,16,51,340,1,0,sol(LINE));
    caption(box,solis_tr("原厂版本","原廠版本","Original firmware"),16,65,SUB);
    lv_obj_align(sample_text(box,base,&lv_font_montserrat_16,sol(SUB)),LV_ALIGN_TOP_RIGHT,-16,66);
    key(box,12,100,348,46,lang_confirm(),SOFT,INK,close_dialog_cb,0);
}

static bool restart_allowed(void){
#ifdef SOLIS_DEV_SLOT
    if(!solis_dev_ready)return false;
#endif
    return solis_restart_idle;
}

static const char *restart_error(void){
#ifdef SOLIS_DEV_SLOT
    if(!solis_dev_ready)return solis_tr("应用尚未确认","應用程式尚未確認","App not confirmed");
    if(solis_restart_idle)return solis_tr("无法写入升级请求","無法寫入升級請求","Update request failed");
#endif
    return solis_tr("请先断开负载并关闭 DC 和 MPPT","請先斷開負載並關閉 DC 和 MPPT",
                    "Remove loads, turn off DC and MPPT");
}

static void restart_confirm(lv_event_t *e){
    bool loader=lv_event_get_user_data(e)!=NULL;
    if(!restart_allowed()){
        lv_label_set_text(upgrade_status,restart_error());
        return;
    }
    lv_label_set_text(upgrade_status,solis_tr("正在重启","正在重新啟動","Restarting"));
    lv_refr_now(NULL);
    sys_config_flush_now();
    if(loader){
#ifdef SOLIS_DEV_SLOT
        firmware_upgrade_trigger();
        return; // A failed journal write must not reboot.
#else
        mark_next_request();
#endif
    }
    NVIC_SystemReset();
}

static void restart_prompt(lv_event_t *e){
    if(prompt)return;
    bool loader=lv_event_get_user_data(e)!=NULL;
    lv_obj_t *box=dialog();
    const char *title=loader?solis_tr("重启进入 Next BL？","重新啟動進入 Next BL？","Restart into Next BL?")
                            :solis_tr("重启设备？","重新啟動裝置？","Restart device?");
    const char *note=solis_tr("重新启动当前应用","重新啟動目前的應用程式","Start the current app again");
#ifdef SOLIS_DEV_SLOT
    if(loader)note=solis_tr("30 秒内未收到固件将自动返回","30 秒內未收到韌體將自動返回","Returns after 30 s without data");
#else
    if(loader)note=solis_tr("未进入升级时自动返回首页","未進入升級時自動返回首頁","Returns to Home if no update starts");
#endif
    upgrade_status=caption(box,title,0,0,INK);
    lv_obj_align(upgrade_status,LV_ALIGN_TOP_MID,0,19);
    lv_obj_align(caption(box,note,0,0,SUB),LV_ALIGN_TOP_MID,0,57);
    key(box,12,100,171,46,lang_cancel(),SOFT,INK,close_dialog_cb,0);
    key(box,189,100,171,46,lang_confirm(),ACTION,WHITE,restart_confirm,loader);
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

static void restart_row(int y,bool loader){
    const char *title=loader?solis_tr("重启进入 Next BL","重新啟動進入 Next BL","Restart into Next BL")
                            :solis_tr("普通重启","一般重新啟動","Restart");
    lv_obj_t *row=key(pane,0,y,334,74,title,PANEL,INK,restart_prompt,loader);
    lv_obj_align(lv_obj_get_child(row,0),LV_ALIGN_TOP_LEFT,16,10);
    lv_obj_t *note=caption(row,"",16,42,SUB);
#ifdef SOLIS_DEV_SLOT
    const char *detail=loader?solis_tr("通过 USB 更新 %s","透過 USB 更新 %s","Update %s over USB")
                             :solis_tr("启动当前 %s 应用","啟動目前 %s 應用程式","Start the app in %s");
    lv_label_set_text_fmt(note,detail,slot_name(loader));
#else
    lv_label_set_text(note,loader?solis_tr("请求 USB 刷机","請求 USB 刷機","Request a USB update")
                                 :solis_tr("重新启动当前应用","重新啟動目前的應用程式","Start the current app again"));
#endif
    lv_obj_t *icon=sample_box(row,270,15,46,44,12,sol(SOFT));
    lv_obj_center(sample_text(icon,loader?LV_SYMBOL_DOWNLOAD:LV_SYMBOL_REFRESH,
                              &lv_font_montserrat_16,sol(ACCENT)));
}

static void developer_page(void){
    lv_obj_t *usb=sheet(0,78);
    caption(usb,solis_tr("USB 调试","USB 偵錯","USB debugging"),16,12,INK);
    bool on=usb_upgrade_enabled(g_sys_config.reserved_bri[0]);
    lv_obj_t *note=caption(usb,usb_debug_hint(on),16,46,SUB);
    lv_obj_t *sw=lv_switch_create(usb);
    lv_obj_set_size(sw,58,32);
    lv_obj_set_pos(sw,258,10);
    lv_obj_set_ext_click_area(sw,8);
    lv_obj_set_style_anim_time(sw,0,0);
    lv_obj_set_style_bg_color(sw,sol(LINE),0);
    lv_obj_set_style_bg_color(sw,sol(ACTION),LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw,sol(ACTION),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(sw,LV_OPA_COVER,LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw,sol(WHITE),LV_PART_KNOB);
    if(on)lv_obj_add_state(sw,LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw,usb_debug_changed,LV_EVENT_VALUE_CHANGED,note);
    restart_row(84,false);
    restart_row(164,true);
    lv_obj_t *about=key(pane,0,244,334,60,solis_tr("关于","關於","About"),PANEL,INK,about_open,0);
    lv_obj_align(lv_obj_get_child(about,0),LV_ALIGN_LEFT_MID,16,0);
    lv_obj_align(sample_text(about,"Solis " SOLIS_APP_VERSION,&lv_font_montserrat_14,sol(SUB)),
                 LV_ALIGN_RIGHT_MID,-43,0);
    lv_obj_align(sample_text(about,LV_SYMBOL_RIGHT,&lv_font_montserrat_14,sol(ACCENT)),
                 LV_ALIGN_RIGHT_MID,-17,0);
}
