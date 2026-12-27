#include "gui_guider.h"
#include "sys_config.h"
#include "ant_frame.h"
#include "ertc.h"
#include "SW6306.h"
#include "dc_ctrl.h"
#include "language.h"
#include "screen_C_ui.h"
#include <stdio.h>
lv_ui guider_ui;
sys_config_t g_sys_config={.bq_connected=1,.brightness=68,.ui_cont_opa=205,.proto_pd=1,.proto_pps=1,.proto_ufcs=1,.cell_count=6,.battery_capacity_ah=10,.fan_on_temp=45};
ertc_datetime_t g_ertc_datetime={26,12,13,7,0,9,41,30};
SW6306_DeviceTypeDef SW6306_Dev1,SW6306_Dev2,SW6306_Dev3;
uint8_t g_ertc_hour_mode;
volatile uint8_t g_small_current_req=255,g_small_current_req2=255,g_small_current_req3=255,g_sw6306_config_dirty,g_proto_update_req,g_proto_update_req2,g_dc_output_on,g_dc_in_on,g_mppt_in_on;
volatile uint16_t g_dc_volt_mv=5000,g_dc_curr_ma=2000;

void settings_btn_cb(lv_event_t*e){bg_selector_open_menu();}

#include "solis.h"
#include "bms_link.h"
#include "wall_clock.h"
#include "usb_upgrade.h"
#include <assert.h>
static void check_link(void){
 for(unsigned flags=0;flags<128;flags++)for(unsigned dir=0;dir<3;dir++){
  uint8_t plug[4]={flags&1,flags&2,flags&4,flags&8};
  bool dc=flags&16,mppt=flags&32,poweroff=flags&64;
  bool old=dir!=0 && !dc && !mppt && !poweroff && !plug[0] && !plug[1] &&
           !plug[3] && (!plug[2] || dir==1);
  restart_state_t reason=restart_state(dc,mppt,poweroff,plug,dir);
  assert((reason==REBOOT_IDLE)==old);
  assert(upgrade_idle(reason,false)==upgrade_idle(reason,true));
#ifdef SOLIS_DEV_SLOT
  assert(upgrade_idle(reason,true)==(dir!=0 && !dc && !mppt && !poweroff &&
         !plug[0] && !plug[1] && (!plug[2] || dir==1)));
#else
  assert(upgrade_idle(reason,true)==old);
#endif
  if(flags==8 && dir==1)assert(restart_state(dc,mppt,poweroff,plug,dir)==REBOOT_XT30);
 }
 for(int i=0;i<256;i++){
  unsigned b=(i>>3)&7,g=i&7;
  assert(usb_upgrade_enabled(i)==(i>=192 && b!=7 && g!=7));
  if(b<7 && g<7)assert(usb_upgrade_enabled(display_slot(b,g,true)));
 }
 awake_lease_t lease={0};
 assert(!awake_left(&lease,100));
 uint32_t start=UINT32_MAX-1000;
 assert(awake_set(&lease,10,start));
 assert(!awake_set(&lease,61,start));
 assert(awake_left(&lease,start)==10 && awake_left(&lease,start+60000)==9);
 assert(awake_left(&lease,start+599999)==1 && !awake_left(&lease,start+600000));
 assert(awake_set(&lease,60,start) && awake_left(&lease,start)==60);
 assert(awake_set(&lease,0,start) && !awake_left(&lease,start));
 upgrade_link_t s={0};
 assert(upgrade_probe(&s,23)==0 && !upgrade_accept(&s,0,24));
 s.ready=true;
 uint16_t t=upgrade_probe(&s,30);
 assert(t && !upgrade_accept(&s,t+1,31) && !upgrade_accept(&s,t,32));
 t=upgrade_probe(&s,100);
 assert(!upgrade_accept(&s,t,2101));
 t=upgrade_probe(&s,0xfffffff0);
 assert(upgrade_accept(&s,t,20) && s.requested);
 assert(!upgrade_accept(&s,t,21) && !upgrade_probe(&s,21));
 upgrade_clear(&s);
 assert(!s.requested && !upgrade_accept(&s,t,22));
}
#include "BQ40Z80.h"
#include "xt30.h"
#include "voltage_chart.h"
#include <string.h>
volatile int16_t g_bq_cur_ma;
static bool online=true;
extern volatile uint8_t g_bq_cb_active;
static void sample(const char *name,int16_t mv[6],bool connected,bool balancing){
 online=connected;
 g_bq_cb_active=balancing;
 for(int i=0;i<6;i++)g_bq_cell_mv[i]=mv[i];
 solis_live(13.4f,online,true,68,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
 solis_home_cells(567);
 if(name)snap(name);
}
static void test_xt30(void){
    const uint8_t plug[]={1,1,1,1};
    const uint8_t dir[]={0,1,0,1};
    const float watt[]={20,35,60,50};
    float in,out;
    for(int i=0;i<2;i++){
        memset(g_sys_config.reserved_future+14,i?0xff:0,2);
        assert(!xt30_internal());
    }
    port_totals(watt,dir,plug,&in,&out);
    assert(in==85 && out==80);
    xt30_set_internal(true);
    port_totals(watt,dir,plug,&in,&out);
    assert(in==35 && out==80);
    port_totals(watt,(uint8_t[]){2,1,2,0},plug,&in,&out);
    assert(in==35 && out==0);
    port_totals(watt,(uint8_t[]){0,2,2,1},plug,&in,&out);
    assert(in==0 && out==20);
    battery_monitor_t monitor={0};
    // The internal XT30 card uses the battery direction at >50 mA, not
    // the external connector's 300 mA direction threshold.
    const int ma[]={-301,-300,-51,-50,-40,40,50,51,300,301};
    for(unsigned i=0;i<sizeof ma/sizeof ma[0];i++){
        xt30_publish(16000000,ma[i]*1000);
        solis_xt30_card();
        const char *state=ma[i]>50?"CHG":ma[i]<-50?"DIS":"IDLE";
        assert(!strcmp(lv_label_get_text(g_scui.ch_dir[3]),state));
        if(abs(ma[i])==40)assert(!strcmp(lv_label_get_text(g_scui.ch_i[3]),"0.04A"));
    }
    xt30_publish(23640000,1500000);
    xt30_sample_t s=xt30_sample();
    assert(s.valid && xt30_pack_ma(s,true,-22)==-22 && xt30_pack_ma(s,false,0)==1500);
    xt30_pack_monitor(&monitor,s);
    assert(monitor.state==BATT_STATE_CHARGING && monitor.total_current_ma==1500);
    solis_xt30_card();
    assert(!strcmp(lv_label_get_text(g_scui.ch_dir[3]),"CHG"));
    xt30_publish(23640000,-8800);
    xt30_pack_monitor(&monitor,xt30_sample());
    assert(monitor.state==BATT_STATE_RELAX && !monitor.total_current_ma);
    xt30_publish(23640000,-2200000);
    xt30_pack_monitor(&monitor,xt30_sample());
    assert(monitor.state==BATT_STATE_DISCHARGING && monitor.total_current_ma==-2200);
    solis_xt30_card();
    assert(!strcmp(lv_label_get_text(g_scui.ch_dir[3]),"DIS"));
    assert(!strcmp(lv_label_get_text(g_scui.ch_p[3]),"52.0W"));
    lv_tick_inc(501);
    assert(!xt30_sample().valid && solis_xt30_card().mv==23640);
    assert(!strcmp(lv_label_get_text(g_scui.ch_p[3]),"52.0W"));
    lv_tick_inc(1800);
    assert(solis_xt30_card().valid && !xt30_sample().valid);
    xt30_publish(11770000,360000);
    assert(solis_xt30_card().mv==11770);
    assert(!strcmp(lv_label_get_text(g_scui.ch_p[3]),"4.2W"));
    lv_tick_inc(3000);assert(solis_xt30_card().valid);
    lv_tick_inc(1);solis_xt30_card();
    assert(!xt30_sample().valid && !strcmp(lv_label_get_text(g_scui.ch_dir[3]),"N/A"));
    xt30_publish(11770000,360000);
    xt30_publish(0,500000);assert(!xt30_sample().valid && !solis_xt30_card().valid);
    // 3.6 A for 500 ms = 500 uAh, even while a USB converter is active.
    SW6306_Dev1.data.sys_state.discharge=1;
    SW6306_Dev1.data.adc_data[3]=3.1f;
    g_vc_state.recording=1;
    g_vc_state.last_current_tick=g_vc_state.last_save_tick=lv_tick_get();
    online=false;
    xt30_publish(23640000,-3600000);
    lv_tick_inc(500);voltage_chart_task();
    assert(g_vc_state.cap_accum_uah==500);
    lv_tick_inc(500);voltage_chart_task();
    assert(g_vc_state.cap_accum_uah==500);
    online=true;
    g_bq_cur_ma=1800;
    xt30_publish(23640000,3600000);
    lv_tick_inc(500);voltage_chart_task();
    assert(g_vc_state.cap_accum_uah==750);
    g_bq_cur_ma=0;
    SW6306_Dev1.data.sys_state.discharge=0;
    SW6306_Dev1.data.adc_data[3]=0;
    memset(&g_vc_state,0,sizeof g_vc_state);
    xt30_set_internal(false);
}
#if BMS_LINK
static void send_calendar(uint8_t *p){
 unsigned sum=0;
 for(int i=0;i<10;i++){
  sum^=p[i]<<8;
  for(int b=0;b<8;b++)sum=((sum<<1)^(sum&0x8000?0x1021:0))&65535;
 }
 p[10]=sum>>8;p[11]=sum;
 wall_offer(p,0);wall_service();
}
static void test_calendar(void){
 uint8_t p[12]={'S','T',1,255,26,2,29,21,37,0};
 bt_share(true);
 send_calendar(p);assert(!solis_modal_active() && !wall_now());
 p[5]=12;p[6]=22;
 send_calendar(p);assert(!solis_modal_active());
 uint32_t first=wall_now();assert(first);
 uint8_t out[6];wall_split(first,out);assert(!memcmp(out,p+4,6));
 p[9]=10;send_calendar(p);assert(wall_now()==first+10 && !solis_modal_active());
 p[7]=9;send_calendar(p);assert(!solis_modal_active() && wall_now()==first+10-12*3600);
 p[7]=21;send_calendar(p);assert(!solis_modal_active() && wall_now()==first+10);
 p[9]=12;send_calendar(p);assert(wall_now()==first+10);
 p[9]=20;
 bt_share(false);send_calendar(p);assert(!solis_modal_active() && wall_now()==first+10);
 p[4]=28;p[5]=2;p[6]=29;assert(calendar_valid(p+4));
 p[9]=60;assert(!calendar_valid(p+4));
}
#endif
void run_pages(void){
 check_link();
 test_xt30();
#if BMS_LINK
 test_calendar();
 extern void check_xt30_storage(void);
 check_xt30_storage();
#endif
 uint32_t baseline=0;
 check_theme_config();
 for(int i=0;i<3*SOLIS_THEMES;i++){
 if(solis_theme()!=i%SOLIS_THEMES)abort();
 sample("offline",(int16_t[]){3940,3942,3941,3938,3940,3939},false,false);
 verify_cells(0,0,"6S");
 sample(NULL,(int16_t[]){-1,0,-1,3940,0,-1},true,false);
 verify_cells(0,0,"--");
 sample("partial",(int16_t[]){3941,3940,-1,3941,0,3939},true,false);
 verify_cells(9,32,"--");
 sample("equal",(int16_t[]){3940,3940,3940,3940,3940,3940},true,false);
 verify_cells(0,0,"0mV");
 sample("balance",(int16_t[]){3950,3950,3930,3930,3940,3940},true,true);
 verify_cells(3,12,"20mV");
 if(i<SOLIS_THEMES){
  online=false;
  color_reference();
  check_internal_home();
  sample(NULL,(int16_t[]){3940,3942,3941,3938,3940,3939},true,false);
  check_port_states();
 }
 sample("home",(int16_t[]){3940,3942,3941,3938,3940,3939},true,false);
#if SOLIS_DEV_MODE
 if(i==SOLIS_CLAY){
  solis_set_surface(0);snap("original");
  solis_set_surface(2);snap("warm");
  solis_set_white(3);
  solis_set_surface(SOLIS_IVORY);
  if(sol(PANEL).full!=0xff5a || g_sys_config.reserved_future[16]!=0xe3)abort();
  snap("ivory");
  solis_set_surface(SOLIS_VIVID);
  if(sol(PANEL).full!=solis_white_sample(3).full || g_sys_config.reserved_future[16]!=0xb3)abort();
  solis_set_white(0);
 }
#endif
 verify_cells(2,8,"4mV");
 if(i<SOLIS_THEMES){check_styles();check_water();}
 tap_cell_strip();check_ports();check_chart();check_settings();
#if BMS_LINK
 if(i==SOLIS_DAY){
  sys_config_t old=g_sys_config;
  bms_id id={BMS_ANT,{57,48,0,4,5,6},{0,48,57}};
  bt_set_mode(true);bt_select(id);
  assert(bt_replay(id,ant_report,sizeof ant_report));bt_remember();
  lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
  assert(lv_scr_act()!=guider_ui.screen_C);snap("bms-ant");
  lv_tick_inc(2300);lv_timer_handler();assert(lv_scr_act()==guider_ui.screen_C);
  lv_tick_inc(2300);lv_timer_handler();
  bt_set_mode(false);g_sys_config=old;
 }
#endif
 if(i==SOLIS_CLAY){
  extern void check_battery_pages(void);check_battery_pages();
  online=false;solis_home_cells(0);
  lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
  snap("battery-offline");
  assert(lv_scr_act()==guider_ui.screen_C);lv_tick_inc(2300);lv_timer_handler();
#if BMS_LINK
  sys_config_t old=g_sys_config;
  bms_id id={3,{1,2,3,4,5,6},{0,0x94,0xb1}};
  bt_set_mode(true);bt_select(id);
  bms_info li={.id=id,.state=BMS_LIVE,.cells=4,.cell={3950,3949,3966,3949},
               .mv=15814,.soc=97,.left=9621,.full=1000,.temperature=3041,.aux={3040,3037}};
  bt_fake(&li);bt_remember();
  bt_browse(false);
  int count=lv_obj_get_child_cnt(guider_ui.screen_C);
  xt30_publish(15814000,0);
  for(int mode=1;mode<=2;mode++){
      g_sys_config.power_type_idx=mode;bt_boot_init();solis_home_cells(0);
      assert(lv_obj_get_child_cnt(guider_ui.screen_C)==count);
  }
  g_sys_config.power_type_idx=0;bt_boot_init();
  solis_live(0,true,false,0,0,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
  solis_soc(101);home_text(g_scui.cap_val[1],"--");home_text(g_scui.cap_val[5],"--");
  xt30_publish(0,0);solis_home_cells(0);
  assert(lv_obj_get_child_cnt(guider_ui.screen_C)==count);
  xt30_publish(15814000,0);solis_home_cells(0);
  assert(lv_obj_get_child_cnt(guider_ui.screen_C)==count+1);
  snap("bms-boot");
  receiver_dialog(1,0x4f29,3,1,0);snap("rx-confirm");
  receiver_dialog(2,0x4f29,3,1,38);snap("rx-update");
  receiver_dialog(0,0,0,0,0);
  lv_tick_inc(2300);lv_timer_handler();xt30_publish(15814000,0);solis_home_cells(0);
  assert(lv_obj_get_child_cnt(guider_ui.screen_C)==count);
  lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
  assert(lv_scr_act()==guider_ui.screen_C && lv_obj_get_child_cnt(guider_ui.screen_C)==count+1);
  lv_tick_inc(2300);lv_timer_handler();
  bt_fake(&li);solis_home_cells(0);verify_cells(4,10,"17mV");
  lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
  assert(lv_scr_act()!=guider_ui.screen_C);
  uint16_t state[16]={[2]=3,[5]=3,[14]=0x401};
  assert(bt_la_mock(LA_STATE,state,LA_OK));
  lv_tick_inc(310);lv_timer_handler();
  snap("bms-lian");
  // B103 replay, R12 bit 7 toggles independently of R15 and the cell spread.
  li.ma=1301;li.seq++;li.soc=100;li.mv=16774;
  li.cell[0]=4185;li.cell[1]=4214;li.cell[2]=4193;li.cell[3]=4182;
  li.left=10000;bt_fake(&li);
  lv_tick_inc(1250);lv_timer_handler();
  state[2]=0x83;state[5]=0x1103;
  assert(bt_la_mock(LA_STATE,state,LA_OK));
  lv_tick_inc(310);lv_timer_handler();snap("bms-lian-balancing");
  li.soc=97;li.mv=15814;li.left=9621;
  li.cell[0]=3950;li.cell[1]=3949;li.cell[2]=3966;li.cell[3]=3949;
  li.ma=-1250;li.seq++;bt_fake(&li);
  lv_tick_inc(1250);lv_timer_handler();
  state[2]=2;state[5]=0x803;
  assert(bt_la_mock(LA_STATE,state,LA_OK));
  lv_tick_inc(310);lv_timer_handler();snap("bms-lian-out");
  li.ma=0;
  lv_event_send(lv_obj_get_child(lv_scr_act(),0),LV_EVENT_CLICKED,NULL);
  assert(lv_scr_act()==guider_ui.screen_C);
  extern void verify_balance(const char *);
  bms_info charging=li;
  charging.seq++;charging.soc=100;charging.ma=1301;charging.left=10000;charging.mv=16774;
  charging.cell[0]=4185;charging.cell[1]=4214;charging.cell[2]=4193;charging.cell[3]=4182;
  bt_fake(&charging);
  solis_soc(100);home_text(g_scui.cap_val[1],"10000mAh");home_text(g_scui.cap_val[5],"16.77V");
  solis_live(21.82f,true,true,0,0,(int[]){385,371,462,440,408,437},(int[]){41,51,39},true);
  solis_home_cells(charging.ma);verify_balance("--");
  state[2]=0x83;state[5]=0x1103;
  assert(bt_la_mock(LA_STATE,state,LA_OK));
  solis_home_cells(charging.ma);verify_balance("BL ON");verify_cells(2,8,"32mV");
  snap("home-lian-balancing");
  lv_tick_inc(1510);charging.seq++;bt_fake(&charging);solis_home_cells(charging.ma);
  state[2]=3;assert(bt_la_mock(LA_STATE,state,LA_OK));
  solis_home_cells(charging.ma);verify_balance("BL OFF");
  snap("home-lian-not-balancing");
  lv_tick_inc(1510);li.seq++;bt_fake(&li);solis_home_cells(0);
  lv_tick_inc(1510);li.seq++;bt_fake(&li);solis_home_cells(0);verify_balance("--");
  bg_selector_open_menu();
  assert(bt_la_start(&id,LA_SYSTEM,LA_READ,0,0,NULL));
  bt_la_cancel();bg_selector_close_menu();
  bms_id antId={BMS_ANT,{57,48,0,4,5,6},{0,48,57}};
  bt_select(antId);assert(bt_saved().brand==3);
  assert(bt_replay(antId,ant_report,sizeof ant_report));bt_remember();
  assert(bt_mode() && bt_saved().brand==BMS_ANT && !bt_la_start(&antId,LA_SYSTEM,LA_READ,0,0,NULL));
  solis_home_cells(-1200);verify_balance("BL ON");
  lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
  assert(lv_scr_act()!=guider_ui.screen_C);snap("bms-ant");
  lv_tick_inc(2300);lv_timer_handler();assert(lv_scr_act()==guider_ui.screen_C);
  bt_select(id);bt_fake(&li);bt_remember();assert(bt_saved().brand==3);
  li.id.brand=1;li.aux[0]=94;li.aux[1]=73;li.cells=6;li.mv=23714;
  li.cell[4]=li.cell[5]=3950;bt_select(li.id);bt_fake(&li);bt_remember();
  solis_home_cells(0);verify_balance("BQ BLE");
  lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
  assert(lv_scr_act()!=guider_ui.screen_C);snap("bms-bq");
  lv_tick_inc(2300);lv_timer_handler();assert(lv_scr_act()==guider_ui.screen_C);
  lv_tick_inc(2300);lv_timer_handler();bms_info expired;bt_copy(&expired);assert(!expired.state);
  bt_set_mode(false);g_sys_config=old;
  solis_soc(78);home_text(g_scui.cap_val[1],"9360mAh");home_text(g_scui.cap_val[5],"23.64V");
#endif
  online=true;
 }
 lv_tick_inc(400);lv_timer_handler();lv_refr_now(NULL);
 if(lv_scr_act()!=guider_ui.screen_C||lv_obj_get_child_cnt(lv_layer_top())||lv_mem_test()!=LV_RES_OK)abort();
 lv_mem_monitor_t m;lv_mem_monitor(&m);
 printf("Round %d free=%u\n",i+1,(unsigned)m.free_size);
 if(!i)baseline=m.free_size;
 if(m.free_size+512<baseline)abort();
 next_theme();
 }
}

#include "INA226.h"
INA226 ina226_dev;
volatile int16_t g_bq_cell_mv[6]={3940,3942,3941,3938,3940,3939};
volatile uint8_t g_bq_cb_active;
uint8_t bq40z80_is_online(void){return online;}
void bq40z80_request_cells(void){}

#ifdef SOLIS_PANEL
void sim_gauge_status(bool connected){
 online=connected;
}
void run_meter(void)
{
 assert(meter_style() && solis_night());
 check_theme_config();
 test_calendar();
 sample(NULL,(int16_t[]){3940,3942,3941,3938,3940,3939},true,false);
 solis_core_temperature(428);
 check_port_states();
 snap("meter-home");
 solis_set_night(false);
 snap("meter-light");
 solis_set_night(true);
 extern void check_dashboard_states(void);
 check_dashboard_states();
 check_ports();
 check_chart();
 extern void check_meter_settings(void);
 check_meter_settings();
 extern void check_battery_pages(void);
 check_battery_pages();
}
#endif
