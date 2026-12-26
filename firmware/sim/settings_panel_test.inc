static void pick_dd(lv_obj_t *o,int value){
    lv_dropdown_set_selected(o,value);lv_event_send(o,LV_EVENT_VALUE_CHANGED,NULL);
}
void check_meter_settings(void){
    assert(meter_style());
    unsigned baseline=sim_config_saves;
    bg_selector_open_menu();snap("meter-settings");
    lv_dropdown_open(led_mode_dd);snap("meter-light-list");lv_dropdown_close(led_mode_dd);
    lv_obj_scroll_to_y(pane,500,LV_ANIM_OFF);snap("meter-sleep");
    tap_at(293,232);snap("clock-settings");tap_at(20,23);
    nav_tap(POWER);
    assert(selected_cells()==6 && observed_cells()==6 && !changed());
    snap("meter-pack");
    lv_dropdown_open(batt_type_dd);snap("meter-chemistry");lv_dropdown_close(batt_type_dd);
    pick_dd(power_type_dd,1);assert(selected_cells()==6);
    pick_dd(power_type_dd,2);assert(desk_draft() && lv_obj_has_flag(lv_obj_get_parent(batt_cap_slider),LV_OBJ_FLAG_HIDDEN));
    snap("meter-desk");
    pick_dd(power_type_dd,0);assert(selected_cells()==6 && !changed());
    for(int j=1;j<5;j++){
        pick_dd(batt_type_dd,j);
        assert(!selected_cells() && !pack_allowed(j,6));
    }
    snap("meter-incompatible");tap_at(350,290);
    assert(solis_modal_active());solis_test_answer(true);
    assert(!selected_cells() && g_sys_config.cell_count==6 && sim_config_saves==baseline);
    pick_dd(batt_type_dd,0);assert(selected_cells()==6 && !changed());
    pick_dd(cell_count_dd,2);
    assert(selected_cells()==4);
    tap_at(350,290);assert(solis_modal_active());
    snap("meter-mismatch");solis_test_answer(false);
    assert(sim_config_saves==baseline && g_sys_config.cell_count==6);
    pick_dd(cell_count_dd,4);pick_dd(batt_type_dd,5);
    assert(selected_cells()==6 && lv_obj_has_flag(lv_obj_get_parent(liion_uv_dd),LV_OBJ_FLAG_HIDDEN));
    tap_at(350,290);assert(solis_modal_active());snap("meter-confirm");solis_test_answer(false);
    tap_at(190,290);assert(!changed());
    lv_obj_scroll_to_view(lv_obj_get_parent(batt_cap_slider),LV_ANIM_OFF);
    snap("meter-cap");tap_at(390,184);assert(capacity_pad);
    tap_at(342,65);tap_at(251,227);
    assert(!capacity_value());
    tap_at(240,72);tap_at(343,71);tap_at(340,225);
    snap("meter-cap-pad");
    assert(capacity_value()==120);
    tap_at(365,281);
    assert(!capacity_pad && changed() && lv_slider_get_value(batt_cap_slider)==120);
    tap_at(191,290);assert(!changed() && sim_config_saves==baseline);
    nav_tap(THEMES);snap("meter-colors");nav_tap(STYLES);snap("meter-styles");
    nav_tap(ADVANCED);snap("meter-advanced");
    nav_tap(DEVELOPER);snap("meter-dev");
    nav_tap(BMS_PAGE);snap("meter-bms");check_bq();
    nav_tap(LANGUAGE);snap("meter-language");
    bg_selector_close_menu();
    for(int i=0;i<2;i++){
        language_set(i?LANG_ZH_TW:LANG_EN);
        bg_selector_open_menu();snap(i?"meter-display-tw":"meter-display-en");
        nav_tap(POWER);snap(i?"meter-power-tw":"meter-power-en");
        nav_tap(BMS_PAGE);snap(i?"meter-bms-tw":"meter-bms-en");
        bg_selector_close_menu();
    }
    language_set(LANG_ZH);
    assert(lv_scr_act()==s_main_screen);
}
