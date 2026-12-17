#include "gui_guider.h"
#include "sys_config.h"
#include "ertc.h"
#include "SW6306.h"
volatile uint8_t g_dc_apply_req,g_input_apply_req;
#include "dc_ctrl.h"
#include "language.h"
#include "screen_C_ui.h"
#include <stdio.h>
lv_ui guider_ui;
sys_config_t g_sys_config={.brightness=68,.ui_cont_opa=205,.proto_pd=1,.proto_pps=1,.proto_ufcs=1,.cell_count=6,.battery_capacity_ah=10,.fan_on_temp=45};
ertc_datetime_t g_ertc_datetime={26,12,13,7,0,9,41,30};
SW6306_DeviceTypeDef SW6306_Dev1,SW6306_Dev2,SW6306_Dev3;
uint8_t g_ertc_hour_mode;
volatile uint8_t g_small_current_req=255,g_small_current_req2=255,g_small_current_req3=255,g_sw6306_config_dirty,g_proto_update_req,g_proto_update_req2,g_dc_output_on,g_dc_in_on,g_mppt_in_on;
volatile uint16_t g_dc_volt_mv=5000,g_dc_curr_ma=2000;

void settings_btn_cb(lv_event_t*e){bg_selector_open_menu();}

#include "solis.h"
#include "usb_upgrade.h"
#include <assert.h>
static void check_link(void){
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
static bool online=true;
extern volatile uint8_t g_bq_cb_active;
static void sample(const char *name,int16_t mv[6],bool connected,bool balancing){
 online=connected;
 g_bq_cb_active=balancing;
 for(int i=0;i<6;i++)g_bq_cell_mv[i]=mv[i];
 solis_live(13.4f,online,true,68,98,(int[]){385,371,462,440,408,437},(int[]){41,51,39},428,true);
 solis_home_cells(567);
 if(name)snap(name);
}
void check_power_flow(void);
void run_pages(void){
 check_power_flow();
 check_link();
 uint32_t baseline=0;
 check_theme_config();
 for(int i=0;i<3*SOLIS_THEMES;i++){
 if(solis_theme()!=i%SOLIS_THEMES)abort();
 sample("offline",(int16_t[]){3940,3942,3941,3938,3940,3939},false,false);
 verify_cells(0,0,"BQ offline");
 sample(NULL,(int16_t[]){-1,0,-1,3940,0,-1},true,false);
 verify_cells(0,0,"BQ online");
 sample("partial",(int16_t[]){3941,3940,-1,3941,0,3939},true,false);
 verify_cells(9,32,"2 mV");
 sample("equal",(int16_t[]){3940,3940,3940,3940,3940,3940},true,false);
 verify_cells(0,0,"0 mV");
 sample("balance",(int16_t[]){3950,3950,3930,3930,3940,3940},true,true);
 verify_cells(3,12,"BQ  BAL  20 mV");
 if(i<SOLIS_THEMES){
  online=false;
  color_reference();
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
 verify_cells(2,8,"4 mV");
 if(i<SOLIS_THEMES)check_water();
 tap_cell_strip();check_ports();check_chart();check_settings();
 if(i==SOLIS_CLAY){
  online=false;
  lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
  snap("battery-offline");
  lv_event_send(lv_obj_get_child(lv_scr_act(),0),LV_EVENT_CLICKED,NULL);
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
