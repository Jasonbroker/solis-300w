#include "energy_log.h"
#include "language.h"
#include "wall_clock.h"
static void key_clock(const char *digits){
    while(*digits){
        unsigned d=*digits++-'0';
        unsigned index=d?d-1:10;
        report_hit(279+(index%3)*78,81+(index/3)*67);
    }
}
static void clock_test(void){
    uint32_t before=wall_now();
    report_hit(242,290);
    report_hit(52,82);key_clock("202702291437");report_hit(90,292);
    assert(wall_now()==before);
    snap("clock-error");
    report_hit(52,82);key_clock("2028");
    report_hit(188,170);key_clock("38");
    report_hit(280,286);key_clock("7");
    snap("clock-pad");report_hit(92,296);
    uint8_t p[6];
    wall_split(wall_now(),p);
    assert(!memcmp(p,(uint8_t[]){28,2,29,14,37,0},6));
    report_hit(242,290);key_clock("20261231");
    report_hit(26,23);
    wall_split(wall_now(),p);
    assert(p[0]==28 && p[1]==2 && p[2]==29);
}
static void flow_mock(unsigned i,unsigned dir,unsigned mv,unsigned ma,unsigned sec){
    energy_port_sample(i,i,dir,true,dir?mv:0,ma,sec*1000u);
}
static void check_bus_ui(void){
    lv_obj_t *root=lv_scr_act();
    unsigned before=lv_obj_get_child_cnt(root);
    for(int k=0;k<4;k++){
        energy_wipe_sim();
        uint32_t t=lv_tick_get();
        // Keep the home, the rail and each tapped port on one simulated
        // 20-minute session so watts, accumulated energy and direction agree.
        uint32_t start=wall_now()-1200;
        for(int dt=1200000;dt>=0;dt-=1000){
            if(dt%60000==0)energy_clock(t-dt,start+1200-dt/1000);
            energy_port_sample(0,E_USB1,FLOW_OUT,true,20000,3250,t-dt);
            energy_port_sample(1,E_USB2,FLOW_IN,true,20000,5000,t-dt);
            energy_port_sample(2,E_USB3,FLOW_OUT,true,9000,2000,t-dt);
            energy_port_sample(3,E_XT30,FLOW_IDLE,true,0,0,t-dt);
            energy_pack_sample(PACK_BQ,1,1,6,78-(dt+299999)/600000,true,568,23640,t-dt);
        }
        language_set(((language_t[]){LANG_ZH,LANG_ZH,LANG_EN,LANG_ZH_TW})[k]);
        solis_set_night(k!=1);
        report_hit(240,132);
        assert(lv_obj_get_child_cnt(root)==before+1);
        snap(((const char*[]){"use-live","use-live-light","use-live-en","use-live-tw"})[k]);
        if(!k){
            for(int i=0;i<4;i++){
                report_hit(65+i*117,240);
                snap(((const char*[]){"bus-c1","bus-c2","bus-c3","bus-xt"})[i]);
                if(i!=3){
                    report_hit(272,120);
                    snap(((const char*[]){"bus-c1-record","bus-c2-record","bus-c3-record"})[i]);
                    report_hit(24,24);
                }
                report_hit(21,21);
                assert(lv_obj_get_child_cnt(root)==before+1);
            }
            report_hit(229,91);snap("bus-pack");report_hit(23,20);
            report_hit(171,22);report_hit(42,73);snap("bus-ports");
            report_hit(340,20);snap("bus-study");report_hit(257,20);
            assert(lv_obj_get_child_cnt(root)==before+1);
        }
        report_hit(18,25);
        assert(lv_obj_get_child_cnt(root)==before);
    }
    language_set(LANG_ZH);
    uint32_t t=lv_tick_get();
    energy_wipe_sim();
    energy_port_sample(0,E_USB1,FLOW_OUT,true,20000,3250,t);
    energy_port_sample(1,E_USB2,FLOW_IDLE,true,0,0,t);
    energy_port_sample(2,E_DC,FLOW_OUT,true,9000,2000,t);
    energy_port_sample(3,E_INTERNAL,FLOW_IN,true,23640,3750,t);
    energy_pack_sample(PACK_XT,1,1,6,-1,true,-3750,23640,t);
    report_hit(241,126);snap("use-internal");report_hit(27,27);
    energy_wipe_sim();
    energy_port_sample(0,E_USB1,FLOW_OUT,true,9000,3000,t);
    energy_port_sample(1,E_USB2,FLOW_IDLE,false,0,0,t);
    energy_port_sample(2,E_MPPT,FLOW_IN,true,15300,3000,t);
    energy_port_sample(3,E_XT30,FLOW_IDLE,true,0,0,t);
    report_hit(239,133);snap("use-gaps");report_hit(23,24);
    energy_wipe_sim();
    for(int i=0;i<4;i++)energy_port_sample(i,i==2?E_MPPT:i,FLOW_IN,true,20000,1000,t);
    energy_pack_sample(PACK_BT,2,1,6,100,true,3000,24300,t);
    report_hit(239,133);snap("bus-four");
    t=lv_tick_get();
    for(int i=0;i<4;i++)energy_port_sample(i,i,FLOW_IDLE,true,0,0,t);
    energy_pack_sample(PACK_BT,2,1,6,100,true,0,24300,t);
    lv_tick_inc(501);snap("bus-idle");
    lv_tick_inc(2100);snap("bus-stale");
    unsigned old_mode=g_sys_config.power_type_idx;
    g_sys_config.power_type_idx=2;
    energy_wipe_sim();
    for(int s=0;s<11;s++){
        if(s)lv_tick_inc(1000);
        energy_port_sample(0,E_USB1,FLOW_IN,true,20000,3250,lv_tick_get());
        energy_port_sample(1,E_USB2,FLOW_OUT,true,9000,2000,lv_tick_get());
        energy_port_sample(2,E_DC,FLOW_OUT,true,12000,2000,lv_tick_get());
        energy_port_sample(3,E_XT30,FLOW_IDLE,true,0,0,lv_tick_get());
    }
    lv_tick_inc(501);snap("bus-desk");
    assert(visible_word(root,"3 / 4"));
    report_hit(225,91);
    assert(visible_word(root,"全部"));
    snap("bus-desk-log");report_hit(20,21);
    assert(visible_word(root,"在用端口"));
    g_sys_config.power_type_idx=old_mode;
    report_hit(24,24);
    energy_wipe_sim();
    report_hit(297,135);snap("home-log-empty");
    // LVGL should not flush any rectangles when only an unchanged
    // measurement-cache poll elapsed.
    report_hit(91,24);snap("bus-empty");
    pixels_sent=0;
    lv_tick_inc(501);lv_timer_handler();lv_refr_now(NULL);
    assert(!pixels_sent);
    report_hit(24,24);
    assert(lv_obj_get_child_cnt(root)==before);
    lv_mem_monitor_t start,end;
    lv_mem_monitor(&start);
    for(int i=0;i<24;i++){
        report_hit(241,128);report_hit(66+117*(i%4),252);
        report_hit(19,22);report_hit(19,22);
        assert(lv_obj_get_child_cnt(root)==before);
    }
    lv_mem_monitor(&end);
    assert(end.free_size+128>=start.free_size);
}
static void energy_demo(void){
    energy_wipe_sim();
    for(unsigned t=0;t<=5400;t++){
        if(!(t%60))energy_clock(t*1000,851421600+t);
        unsigned soc=96-t/78;
        energy_pack_sample(PACK_BQ,1,1,6,soc,true,-5400,22400,t*1000);
        if(t<1200)flow_mock(2,FLOW_OUT,9000,1800,t);
        if(t>=1200 && t<=1202)flow_mock(2,FLOW_IDLE,0,0,t);
        if(t>=1800 && t<3050)flow_mock(3,FLOW_OUT,22400,1000,t);
        if(t>=3050 && t<=3052)flow_mock(3,FLOW_IDLE,0,0,t);
        if(t>=3940 && t<4230)flow_mock(1,FLOW_OUT,15000,1680,t);
        if(t>=4230 && t<4890)flow_mock(1,FLOW_IN,20000,2250,t);
        if(t>=4890 && t<4893)flow_mock(1,FLOW_IDLE,0,0,t);
        if(t>=5080)flow_mock(0,FLOW_OUT,20000,3200,t);
    }
    lv_tick_inc(5400000u-lv_tick_get());
}
static void check_energy_ui(void){
    extern void solis_test_answer(bool);
    lv_obj_t *root=lv_scr_act();
    unsigned start=lv_obj_get_child_cnt(root);
    solis_energy_log(NULL);snap("use-empty");
    report_hit(255,21);snap("pack-empty");
    report_hit(345,21);snap("learn-empty");report_hit(27,19);
    // The earlier CHGC event belongs to both input sessions. The user can
    // reach the captured detail from either of them and back out safely.
    for(unsigned t=120;t<=185;t++){
        energy_clock(t*1000,0);
        flow_mock(0,t<182?FLOW_IN:FLOW_IDLE,19700,5000,t);
        if(t>=150)flow_mock(1,t<182?FLOW_IN:FLOW_IDLE,19700,5000,t);
    }
    solis_energy_log(NULL);snap("use-dual");
    for(int i=0;i<2;i++){
        report_hit(220,116+43*i);snap(i?"use-second":"use-linked");
        unsigned n=lv_obj_get_child_cnt(root);
        report_hit(231,291);assert(lv_obj_get_child_cnt(root)>n);
        snap("use-linked-report");
        report_hit(23,23);assert(lv_obj_get_child_cnt(root)==n);
        report_hit(24,23);
    }
    report_hit(22,21);assert(lv_obj_get_child_cnt(root)==start);
    energy_demo();
    for(unsigned lang=0;lang<3;lang++){
        language_set(((language_t[]){LANG_ZH,LANG_ZH_TW,LANG_EN})[lang]);
        solis_energy_log(NULL);
        snap(lang==0?"use-flows":lang==1?"use-tw":"use-en");
        if(lang==2){report_hit(248,292);snap("clock-en");report_hit(25,21);}
        if(!lang){
            for(int i=0;i<4;i++){
                report_hit(208,117+43*i);
                snap(((const char*[]){"use-first","use-one","use-reverse","use-xt"})[i]);
                report_hit(25,23);
            }
            for(int i=0;i<4;i++){
                report_hit(140+94*i,74);
                snap(((const char*[]){"use-usb1","use-filter","use-usb3","use-xt30"})[i]);
            }
            report_hit(332,73);report_hit(210,120);snap("use-c3");report_hit(23,22);report_hit(41,71);
            clock_test();
        }
        report_hit(233,160);snap(lang==0?"use-one":"use-one-alt");
        report_hit(23,22);report_hit(451,292);snap(lang==0?"use-page":"use-page-alt");
        report_hit(321,296);report_hit(226,72);snap(lang==0?"use-filter":"use-filter-alt");
        report_hit(255,20);snap(lang==0?"use-battery":"use-battery-alt");
        report_hit(345,20);snap(lang==0?"use-learn":"use-learn-alt");
        report_hit(311,290);snap(lang==0?"use-method":"use-method-alt");
        report_hit(25,23);
        report_hit(434,23);snap(lang==0?"use-alerts":"use-alerts-alt");report_hit(26,18);
        report_hit(255,25);report_hit(388,282);snap(lang==0?"use-reset":"use-reset-alt");
        solis_test_answer(false);
        report_hit(23,23);
        assert(lv_obj_get_child_cnt(root)==start);
    }
    language_set(LANG_ZH);
    solis_energy_log(NULL);report_hit(255,25);report_hit(360,282);solis_test_answer(true);
    report_hit(28,76);snap("use-prior");report_hit(21,22);
    energy_wipe_sim();
    for(unsigned i=0;i<1800;i++)
        energy_pack_sample(PACK_BQ,1,1,6,98-i/60,true,-5100,23600,lv_tick_get()-1800000+i*1000);
    solis_energy_log(NULL);report_hit(345,18);snap("use-progress");report_hit(20,20);
    energy_wipe_sim();
    energy_pack_sample(PACK_CALC,0,1,6,-1,true,-2500,22400,lv_tick_get()-2000);
    energy_pack_sample(PACK_CALC,0,1,6,-1,true,-2600,22400,lv_tick_get()-1000);
    solis_energy_log(NULL);report_hit(255,20);snap("use-no-bq");report_hit(20,22);
    assert(lv_obj_get_child_cnt(root)==start);
}
