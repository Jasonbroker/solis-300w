// Drive the actual LVGL controls via hit testing. The mock bus is idle.
#define DC_TEST(cond) do { if(!(cond)){fprintf(stderr,"DC test failed at %d: %s\n",__LINE__,#cond);abort();} } while(0)
static void check_dc_panel(void){
    unsigned mv=g_dc_volt_mv,ma=g_dc_curr_ma;
    DC_TEST(on_dc && mode==DC_OUTPUT && !g_dc_output_on);
    limit_tap(181,285); // 12 V quick selection
    DC_TEST(draft_mv==12000 && g_dc_volt_mv==mv);
    limit_tap(130,226);
    DC_TEST(limits_layer && !editing_current);
    limit_tap(240,70);limit_tap(335,70);limit_tap(240,234);
    limit_tap(420,70);limit_tap(240,125);
    DC_TEST(dc_entry()==12340 && !strcmp(digits,"12.34"));
    snap("dc-keypad");
    limit_tap(335,288);
    DC_TEST(!limits_layer && draft_mv==12340 && g_dc_volt_mv==mv);
    limit_tap(130,226);
    limit_tap(335,70);limit_tap(335,180); // 28 V
    limit_tap(335,288);
    DC_TEST(!dc_entry() && limits_layer && draft_mv==12340);
    limit_tap(100,285);
    DC_TEST(!limits_layer && draft_mv==12340);
    limit_tap(365,225);
    DC_TEST(limits_layer && editing_current);
    limit_tap(335,70);limit_tap(240,234);limit_tap(335,125); // 2.5 A
    DC_TEST(dc_entry()==2500);
    limit_tap(144,205);DC_TEST(dc_entry()==2550);
    limit_tap(50,205);DC_TEST(dc_entry()==2500);
    strcpy(digits,"2.51");DC_TEST(!dc_entry());
    strcpy(digits,"2.50");dc_entry_refresh();snap("dc-current");limit_tap(335,288);
    DC_TEST(draft_ma==2500 && g_dc_curr_ma==ma);
    limit_tap(410,161);
    snap("dc-confirm");solis_test_answer(false);
    DC_TEST(!g_dc_output_on && g_dc_volt_mv==mv && g_dc_curr_ma==ma);
    limit_tap(410,161);solis_test_answer(true);
    DC_TEST(g_dc_output_on && g_dc_volt_mv==12340 && g_dc_curr_ma==2500);
    lv_label_set_text(g_scui.ch_pill[2],"DC");
    lv_label_set_text(g_scui.ch_v[2],"12.32V");
    lv_label_set_text(g_scui.ch_i[2],"1.46A");
    sync_panel(NULL);snap("output");
    limit_tap(180,161);
    DC_TEST(mode==DC_OUTPUT && !g_dc_in_on);
    limit_tap(433,285); // live 24 V preset requires explicit confirmation
    DC_TEST(g_dc_volt_mv==12340);
    solis_test_answer(false);
    DC_TEST(g_dc_volt_mv==12340 && draft_mv==12340);
    limit_tap(130,226);limit_tap(144,205);limit_tap(335,288);
    DC_TEST(g_dc_volt_mv==12340);
    solis_test_answer(true);DC_TEST(g_dc_volt_mv==12350);
    limit_tap(33,285);
    g_dc_output_on=0; // USB conflict while confirmation is open
    limit_tap(325,215); // rejected edit opens a second dialog
    DC_TEST(!g_dc_output_on && g_dc_volt_mv==12350 && solis_modal_active());
    solis_test_answer(false);
    limit_tap(180,161);
    DC_TEST(mode==DC_INPUT && !g_dc_in_on && lv_obj_has_flag(dc_fields,LV_OBJ_FLAG_HIDDEN));
    if(meter_style()){
        lv_label_set_text(g_scui.ch_dir[2],"IDLE");
        sync_panel(NULL);snap("dc-mode-in");
    }
    limit_tap(410,161);DC_TEST(g_dc_in_on && !g_dc_output_on);
    limit_tap(410,161);DC_TEST(!g_dc_in_on);
    limit_tap(304,161);if(meter_style())snap("dc-mode-mppt");
    limit_tap(410,161);DC_TEST(g_mppt_in_on && !g_dc_in_on);
    limit_tap(410,161);DC_TEST(!g_mppt_in_on);
    limit_tap(98,25);DC_TEST(!on_dc && lv_obj_has_flag(dc_modes,LV_OBJ_FLAG_HIDDEN));
    lv_label_set_text(g_scui.ch_dir[2],"OUT");
    lv_label_set_text(g_scui.ch_pill[2],"QC3");
    lv_label_set_text(g_scui.ch_v[2],"9.00V");
    lv_label_set_text(g_scui.ch_i[2],"2.00A");
    g_dc_volt_mv=mv;g_dc_curr_ma=ma;
}
#undef DC_TEST
