#include "incidents.h"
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
