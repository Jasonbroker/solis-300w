#include "incidents.h"
#include "language.h"
#include <assert.h>
static void report_hit(int x,int y){
    lv_obj_update_layout(lv_scr_act());
    lv_obj_t *o=lv_indev_search_obj(lv_scr_act(),&(lv_point_t){x,y});
    assert(o);
    lv_event_send(o,LV_EVENT_CLICKED,NULL);
}
static void check_incident_ui(void){
    incident selected;
    solis_incident_log(NULL);snap("meter-log-empty");
    report_hit(22,20);
    report_hit(292,130);
    unsigned layers=lv_obj_get_child_cnt(lv_scr_act());
    // Two input sources, then the BQ charge-current deviation safety bit.
    uint32_t now=182200;
    incident_link(true,true,now);
    incident_cells((int16_t[]){4090,4098,4097,4100,4090,4095},6,24570,now);
    incident_gauge(BQ_AMPS,7660,0,now);
    port_value v={.link=0x42,.direction=1,.watts=98.5f,.volts=19.7f};
    power_result ok={.ok=PORT_LINK|PORT_DIRECTION|PORT_VI};
    for(int i=0;i<2;i++)assert(!incident_port(i,&v,ok,now));
    incident_gauge(BQ_AMPS,0,0,now+200);
    assert(incident_due(now+200)==SAFETY);
    incident_result(SAFETY,true,1u<<23,true,now+225);
    assert(incident_head(&selected) && selected.flags==(1u<<23) &&
           selected.sources==3 && selected.before_dw==1970 && selected.charging_ma==7660);
    lv_tick_inc(1010);solis_incident_tick();snap("use-new-alert");
    assert(lv_obj_get_child_cnt(lv_scr_act())==layers);
    report_hit(22,22);
    assert(incident_head(&selected)); // Opening records must not acknowledge it.
    port_sample(0);
    for(int i=0;i<2;i++){
        lv_label_set_text(g_scui.ch_dir[i],"IN");lv_label_set_text(g_scui.ch_pill[i],"PD FIX");
        lv_label_set_text(g_scui.ch_v[i],"20.0V");
        lv_label_set_text(g_scui.ch_i[i],"0.00A");lv_label_set_text(g_scui.ch_p[i],"0.0W");
        solis_port(i,1,true);
    }
    for(unsigned i=0;i<60;i++){lv_tick_inc(500);solis_totals(i<14?98:i<49?197:0,0);}
    solis_live(0,true,true,0,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
    solis_home_cells(0);
    solis_incident_tick();snap("meter-trip");
    solis_set_night(false);lv_tick_inc(250);solis_incident_tick();snap("meter-trip-light");solis_set_night(true);
    report_hit(312,125);snap("meter-reason");
    assert(!incident_head(&selected));
    incident_result(POWER_SBS_REQUEST,true,0,true,now+270);
    report_hit(391,124);snap("meter-evidence");
    report_hit(379,25);snap("meter-codes");
    report_hit(20,20);
    report_hit(20,20);
    report_hit(322,286);
    assert(lv_scr_act()!=guider_ui.screen_C);
    report_hit(20,19);
    if(lv_scr_act()!=guider_ui.screen_C)report_hit(20,19);
    assert(lv_scr_act()==guider_ui.screen_C);
    incident_gauge(BQ_AMPS,0,0,187300);
    incident_link(true,false,187500);
    incident_port(0,&(port_value){.system=128},ok,193100);
    incident_port(0,&(port_value){.exceptions={[9]=1}},(power_result){.ok=PORT_FAULTS},193200);
    incident_pack(-1,4,3,195300);
    incident_pack(-1,4,3,195800);
    incident_pack(-1,4,3,196300);
    lv_tick_inc(300);solis_incident_tick();
    report_hit(315,126);snap("meter-wrong-pack");
    report_hit(118,293);snap("meter-log");
    report_hit(144,122);snap("meter-port-trip");
    report_hit(340,114);snap("meter-port-view");report_hit(24,21);
    report_hit(31,24);report_hit(160,177);snap("meter-bq-lost");
    report_hit(342,122);snap("meter-lost-view");report_hit(24,22);
    report_hit(26,20);report_hit(25,20);
    assert(!incident_head(&selected));
    restore_load();
}
static void check_advice_fit(lv_obj_t *o){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return;
    if(lv_obj_check_type(o,&lv_label_class)){
        lv_obj_t *p=lv_obj_get_parent(o);
        if(lv_obj_get_y(o)+lv_obj_get_height(o)>lv_obj_get_content_height(p)){
            fprintf(stderr,"Event text extends past card (%d + %d > %d) %s\n",
                    lv_obj_get_y(o),lv_obj_get_height(o),lv_obj_get_content_height(p),lv_label_get_text(o));
            abort();
        }
    }
    for(unsigned n=0;n<lv_obj_get_child_cnt(o);n++)check_advice_fit(lv_obj_get_child(o,n));
}
extern void sim_report_banner(const incident *event);
static void check_report_variants(void){
    lv_obj_t *root=lv_scr_act();
    incident pending;
    assert(!incident_head(&pending));
    unsigned count=lv_obj_get_child_cnt(root);
    // All error bodies and the three-input heading must fit in all locales.
    const uint32_t bits[]={1u<<23,4,1u<<25,1,256,4096,16,0};
    unsigned cases=0;
    solis_set_night(true);
    for(int i=0;i<3;i++){
        language_set(((language_t[]){LANG_ZH,LANG_EN,LANG_ZH_TW})[i]);
        for(int kind=REPORT_SAFETY;kind<=REPORT_BT_LOST;kind++){
            for(unsigned b=0;b<(kind==REPORT_SAFETY?sizeof bits/sizeof *bits:1);b++){
                bool port=kind==REPORT_SW || kind==REPORT_DROP || kind==REPORT_STOP ||
                          kind==REPORT_LOW_V || kind==REPORT_PORT_DATA || kind==REPORT_RESTORE;
                incident event={.serial=UINT32_MAX-cases++,.kind=kind,.channel=port?1:255,
                    .sources=kind==REPORT_SAFETY?7:0,.flags=kind==REPORT_SAFETY?bits[b]:1,
                    .when=125000,.has_ma=kind==REPORT_SAFETY,.charging_ma=11340,
                    .before_dw=kind==REPORT_SAFETY?2530:940,.after_dw=82,.before_cells=4,.seen_cells=3};
                sim_report_banner(&event);
                lv_obj_update_layout(root);
                check_glyphs(lv_obj_get_child(root,-1),"banner");
                check_advice_fit(lv_obj_get_child(root,-1));
                report_hit(245,127);
                lv_obj_update_layout(root);
                assert(lv_obj_get_child_cnt(root)==count+2);
                check_glyphs(lv_obj_get_child(root,-1),"event detail");
                check_advice_fit(lv_obj_get_child(root,-1));
                if(kind==REPORT_SAFETY && !b && i)snap(i==1?"meter-reason-en":"meter-reason-tw");
                if(!i && kind==REPORT_DROP)snap("meter-falling");
                report_hit(23,25);
                assert(lv_obj_get_child_cnt(root)==count);
            }
        }
    }
    language_set(LANG_ZH);
    // A fresh fault must wait for the keypad to close without stealing input.
    report_hit(421,125);
    lv_obj_t *editor=lv_obj_get_child(root,-1);
    incident_restore(0,1,lv_tick_get());
    lv_tick_inc(250);solis_incident_tick();
    assert(incident_head(&pending) && lv_obj_get_child(root,-1)==editor);
    report_hit(21,20);
    lv_tick_inc(250);solis_incident_tick();
    assert(incident_head(&pending) && lv_obj_get_child_cnt(root)==count+1);
    // Simulate another fault between rendering and the click.
    incident_restore(1,1,lv_tick_get());
    incident newer;
    assert(incident_head(&newer) && newer.serial!=pending.serial);
    report_hit(245,127);
    assert(incident_head(&pending) && pending.serial==newer.serial);
    report_hit(21,20);
    report_hit(245,127);
    report_hit(21,20);
    assert(!incident_head(&pending) && lv_obj_get_child_cnt(root)==count);
    printf("Alert layout and acknowledgement OK (%u translated cases)\n",cases);
}
