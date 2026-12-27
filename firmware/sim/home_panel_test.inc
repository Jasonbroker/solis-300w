// Use the same LVGL screen and callbacks as the device. Check the visible
// labels as well as the framebuffer so a hidden caption can't pass a test.
#include "language.h"
#include "wall_clock.h"
#include "dc_ctrl.h"
#include "input_ctrl.h"
extern void sim_gauge_status(bool connected);
static bool visible_word(lv_obj_t *o,const char *s){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(o,&lv_label_class) && !strcmp(lv_label_get_text(o),s))return true;
    for(unsigned i=0;i<lv_obj_get_child_cnt(o);i++)
        if(visible_word(lv_obj_get_child(o,i),s))return true;
    return false;
}
static void home_fixture(int n,int mv,unsigned pct,const char *capacity,int ma,unsigned eta,bool valid){
    static const int temperatures[]={385,371,462,440,408,437},ic[]={41,51,39};
    for(int i=0;i<6;i++)g_bq_cell_mv[i]=i<n?mv+(int[]){0,2,1,-2,0,-1}[i]:0;
    unsigned cv=(mv*n+5)/10;
    if(valid)lv_label_set_text_fmt(g_scui.cap_val[5],"%u.%02uV",cv/100,cv%100);
    else lv_label_set_text(g_scui.cap_val[5],"--");
    home_text(g_scui.cap_val[1],capacity);
    solis_soc(pct);
    solis_live(mv*n*(float)ma/1000000,true,valid,eta,98,temperatures,ic,ma!=0);
    solis_home_cells(ma);
}
// Compare the *actual* dirty areas selected by LVGL to a full repaint at
// the same tick. This catches stale pixels even when the next sample hides them.
static void verify_dirty(const char *page,unsigned frame){
    static lv_color_t partial[480*320];
    lv_timer_handler();
    lv_refr_now(NULL);
    memcpy(partial,pix,sizeof pix);
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
    if(memcmp(partial,pix,sizeof pix)){
        for(int i=0;i<480*320;i++)if(partial[i].full!=pix[i].full){
            fprintf(stderr,"Dirty repaint %s frame %u differs at %d,%d (%04x vs %04x)\n",
                page,frame,i%480,i/480,partial[i].full,pix[i].full);
            abort();
        }
    }
}
static void check_live_repaint(void){
    lv_obj_t *home=lv_scr_act();
    for(unsigned t=0;t<180;t++){
        if(t==18 || t==106)solis_set_night(false);
        if(t==29 || t==137)solis_set_night(true);
        if(t==31 || t==107)xt30_set_internal(t==31);
        if(!(t%13))port_sample((t/13)%8);
        lv_tick_inc(500);
        float in=t%31<9?100.0f:t%31<20?0.0f:(t*1117%3000)*0.1f;
        float out=t%8<4?59.9f:(t*637%1000)*0.1f;
        solis_totals(in,out);
        if(!(t%7))home_fixture(3+t%4,3920,t*31%102,"7820mAh",in>out?2100:-2040,t*14,true);
        verify_dirty("dashboard",t);
    }
    port_sample(1);
    report_hit(59,271);
    assert(visible_word(lv_scr_act(),"端口诊断"));
    for(unsigned t=0;t<100;t++){
        lv_tick_inc(t==78?1700:500);
        if(!(t%20))port_sample(t==60?0:1);
        float w=t%29<13?5.0f:(t*733%1000)*0.1f;
        solis_port_sample((float[]){w,0,0,0},(uint8_t[]){t<60||t>=80,0,0,0});
        verify_dirty("channel",t);
    }
    report_hit(22,20);
    assert(lv_scr_act()==home && !visible_word(home,"端口诊断"));
    puts("Dirty repaint matches full redraw in 180 dashboard and 100 channel frames");
}
void check_dashboard_states(void){
    lv_obj_t *home=lv_scr_act();
    uint32_t time=wall_now();
    report_hit(432,127);
    assert(visible_word(home,"只影响后续记录"));
    snap("meter-set-clock");
    report_hit(18,23);
    assert(lv_scr_act()==home && wall_now()==time && !visible_word(home,"只影响后续记录"));
    assert(visible_word(home,"C1 + C3") && visible_word(home,"1h08m 充满"));
    assert(lv_obj_get_style_text_color(g_scui.ch_i[1],0).full==sol(SUB).full);
    port_sample(1);
    for(int i=0;i<60;i++){
        lv_tick_inc(500);
        solis_totals(0,i<18?18:i<28?43:65);
    }
    home_fixture(4,3790,42,"5040mAh",-4550,62,true);
    snap("meter-discharge");
    assert(visible_word(home,"可用 1h02m") && visible_word(home,"放电中"));
    assert(visible_word(home,"BQ 4S") && !visible_word(home,"#5"));
    home_fixture(3,3530,12,"1440mAh",-6400,13,true);
    snap("meter-low");
    assert(visible_word(home,"可用 13m") && !visible_word(home,"#4"));
    port_sample(0);
    for(int i=0;i<60;i++){lv_tick_inc(500);solis_totals(0,0);}
    home_fixture(6,4200,100,"12000mAh",0,65535,true);
    snap("meter-full");
    assert(visible_word(home,"已充满") && !visible_word(home,"可用 13m"));
    sim_gauge_status(false);
    home_fixture(6,0,101,"--",0,10,false);
    snap("meter-missing");
    assert(visible_word(home,"BQ 离线") && visible_word(home,"--%"));
    assert(visible_word(home,"保护板设置") && !visible_word(home,"循环次数"));
    report_hit(100,175);
    assert(lv_scr_act()!=home);
    snap("meter-reconnect");
    report_hit(22,25);
    assert(lv_scr_act()==home);
    restore_load();
    home_fixture(6,3940,78,"9360mAh",568,68,true);
    assert(visible_word(home,"估算") && visible_word(home,"平均电压"));
    snap("meter-estimate");
    sim_gauge_status(true);
    language_set(LANG_EN);
    home_fixture(6,3940,78,"9360mAh",567,68,true);
    snap("meter-home-en");
    assert(visible_word(home,"Full in 1h08m") && visible_word(home,"Flow"));
    home_fixture(6,3940,100,"65535mAh",567,5999,true);
    snap("meter-long-eta");
    home_fixture(6,3940,0,"0mAh",567,65534,true);
    snap("meter-days");
    home_fixture(6,3940,78,"9360mAh",-567,65535,true);
    snap("meter-no-eta");
    assert(visible_word(home,"No ETA"));
    language_set(LANG_ZH_TW);
    home_fixture(6,3940,78,"9360mAh",567,68,true);
    snap("meter-home-tw");
    assert(visible_word(home,"1h08m 充滿") && visible_word(home,"日誌"));
    language_set(LANG_ZH);
    // Simulate switching the third lane from USB to the shared DC converter.
    g_dc_output_on=1;
    lv_tick_inc(500);solis_totals(100,83);
    assert(visible_word(home,"C1 + DC") && !visible_word(home,"C1 + C3"));
    g_dc_output_on=0;
    g_mppt_in_on=1;
    lv_tick_inc(500);solis_totals(100,83);
    assert(visible_word(home,"C1+MPPT"));
    lv_obj_update_layout(home);
    check_glyphs(home,"MPPT");
    g_mppt_in_on=0;
    port_sample(15);
    xt30_set_internal(true);
    lv_tick_inc(500);solis_totals(100,83);
    assert(visible_word(home,"C1 + C3") && !visible_word(home,"3 路"));
    xt30_set_internal(false);
    check_live_repaint();
    home_fixture(6,3940,78,"9360mAh",567,68,true);
    restore_load();
}
