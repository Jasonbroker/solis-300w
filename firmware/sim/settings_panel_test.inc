#ifdef SOLIS_SERVICES
// Match the simulated six-cell pack when exercising the public settings code.
void acquisition_copy(unsigned dev,acq_snapshot *out){
    assert(dev==GAUGE);
    memset(out,0,sizeof *out);
    out->valid=BQ_CELLS_MV|BQ_VOLTS;
    out->last_ms[16]=out->last_ms[17]=xTaskGetTickCount();
    out->value.gauge.mv=23640;
    for(int i=0;i<6;i++)out->value.gauge.cells[i]=g_bq_cell_mv[i];
}
#endif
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
    assert(!bt_sharing() && !phone_bound() && !changed());
    tap_at(389,229);assert(solis_modal_active());snap("meter-pair-help");solis_test_answer(false);
    tap_at(386,169);assert(solis_modal_active());snap("meter-share");solis_test_answer(false);
    assert(!bt_sharing() && !changed());
    tap_at(386,169);solis_test_answer(true);
    assert(bt_sharing() && !phone_bound() && !changed());snap("meter-sharing");
    sim_pair_request=true;
    tap_at(386,229);assert(solis_modal_active());snap("meter-pair");solis_test_answer(false);
    assert(!phone_bound());
    tap_at(386,229);sim_pair_request=false;tap_at(330,213);
    assert(!phone_bound() && solis_modal_active());snap("meter-expired");
    solis_test_answer(false);sim_pair_request=true;
    tap_at(386,229);solis_test_answer(true);
    assert(phone_bound() && !changed());snap("meter-bound");
    tap_at(386,229);snap("meter-remove-shared");solis_test_answer(true);
    assert(bt_sharing() && !phone_bound());
    sim_pair_request=true;
    tap_at(386,229);solis_test_answer(true);
    tap_at(386,169);assert(!bt_sharing() && phone_bound());snap("meter-private");
    tap_at(386,169);snap("meter-share-bound");solis_test_answer(false);
    assert(!bt_sharing() && phone_bound());
    tap_at(386,229);snap("meter-remove");solis_test_answer(false);
    assert(phone_bound());
    sim_binding_failure=true;
    tap_at(386,229);tap_at(330,213);
    assert(!phone_bound() && phone_binding_unsaved() && solis_modal_active());
    snap("meter-pair-error");solis_test_answer(false);snap("meter-pair-retry");
    sim_binding_failure=false;
    tap_at(386,229);snap("meter-revoke-retry");solis_test_answer(true);
    assert(!phone_binding_unsaved() && !phone_bound());
    assert(!changed());
    xt_counter_poll(1000);counter_labels(NULL);
    tap_at(388,35);assert(lv_obj_get_scroll_y(pane)>0);snap("meter-counter");
    lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
    tap_at(373,77);assert(changed() && xt30_draft && !xt30_internal());snap("meter-role");
    tap_at(192,291);assert(!changed() && !xt30_internal());
    nav_tap(DEVELOPER);snap("meter-dev");
    tap_developer(300,185);assert(prompt && upgrade_status);
    snap("meter-bl");tap_at(140,202);
    tap_developer(360,257);assert(prompt && !upgrade_status);
    snap("meter-about");tap_at(244,200);
    nav_tap(BMS_PAGE);snap("meter-bms");check_bq();
    nav_tap(LANGUAGE);snap("meter-language");
    bg_selector_close_menu();
    for(int i=0;i<2;i++){
        language_set(i?LANG_ZH_TW:LANG_EN);
        bg_selector_open_menu();snap(i?"meter-display-tw":"meter-display-en");
        nav_tap(POWER);snap(i?"meter-power-tw":"meter-power-en");
        nav_tap(ADVANCED);snap(i?"meter-advanced-tw":"meter-advanced-en");
        nav_tap(DEVELOPER);snap(i?"meter-dev-tw":"meter-dev-en");
        tap_developer(300,185);assert(prompt && upgrade_status);
        snap(i?"meter-bl-tw":"meter-bl-en");tap_at(140,202);
        nav_tap(BMS_PAGE);snap(i?"meter-bms-tw":"meter-bms-en");
        bg_selector_close_menu();
    }
    language_set(LANG_ZH);
    assert(lv_scr_act()==s_main_screen);
}
