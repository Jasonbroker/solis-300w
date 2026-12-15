#include "gui_guider.h"
#include "sys_config.h"
#include "ertc.h"
#include "SW6306.h"
#include "dc_ctrl.h"
#include "language.h"
#include "screen_C_ui.h"
#include <stdio.h>
lv_ui guider_ui;
sys_config_t g_sys_config={.brightness=68,.ui_cont_opa=205,.proto_pd=1,.proto_pps=1,.proto_ufcs=1,.cell_count=6,.battery_capacity_ah=12,.fan_on_temp=45};
ertc_datetime_t g_ertc_datetime={26,12,13,7,0,9,41,30};
SW6306_DeviceTypeDef SW6306_Dev1,SW6306_Dev2,SW6306_Dev3;
uint8_t g_ertc_hour_mode;
volatile uint8_t g_small_current_req=255,g_small_current_req2=255,g_small_current_req3=255;
volatile uint8_t g_sw6306_config_dirty,g_proto_update_req,g_proto_update_req2;
volatile uint8_t g_dc_output_on,g_dc_in_on,g_mppt_in_on;
volatile uint16_t g_dc_volt_mv=5000,g_dc_curr_ma=2000;

void settings_btn_cb(lv_event_t*e){bg_selector_open_menu();}

#include "solis.h"
#include "INA226.h"
#include "voltage_chart.h"
#include "BQ40Z80.h"
#define EXPORT(name) __attribute__((export_name(#name)))

INA226 ina226_dev;
volatile int16_t g_bq_cell_mv[6]={3940,3942,3941,3938,3940,3939};
volatile uint8_t g_bq_cb_active;
static unsigned scene;
extern volatile uint8_t g_bq_detect_req;
static bool bq_disabled;
uint8_t bq40z80_is_online(void){return scene!=3 && !bq_disabled;}
void bq40z80_request_cells(void){}

static lv_color_t buf[480*40];
static uint32_t rgba[480*320], dirty;
static lv_indev_drv_t touch;
static lv_indev_data_t point;
extern unsigned demo_event;
extern uint8_t demo_brightness;

static void flush(lv_disp_drv_t *d,const lv_area_t *a,lv_color_t *px){
    for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++){
        uint32_t rgb=lv_color_to32(*px++);
        rgba[y*480+x]=0xff000000u | (rgb>>16 & 255) | (rgb&0xff00) | ((rgb&255)<<16);
    }
    dirty=1;
    lv_disp_flush_ready(d);
}
static void read_pointer(lv_indev_drv_t *drv,lv_indev_data_t *data){
    data->point=point.point;
    data->state=point.state;
}
EXPORT(pointer) void pointer(int x,int y,int down){
    point.point=(lv_point_t){x,y};
    point.state=down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    // Sample even a tap shorter than the LVGL polling interval.
    lv_indev_read_timer_cb(touch.read_timer);
}
static float net;
static unsigned step;
static void simulate_requests(void){
    volatile uint8_t *request[]={&g_small_current_req,&g_small_current_req2,&g_small_current_req3};
    SW6306_DeviceTypeDef *port[]={&SW6306_Dev1,&SW6306_Dev2,&SW6306_Dev3};
    for(int i=0;i<3;i++){
        if(*request[i]==255)continue;
        port[i]->data.mode_stat.small_current_mode=*request[i];
        *request[i]=255;
    }
    if(g_bq_detect_req){
        bq_disabled=g_bq_detect_req==2;
        g_bq_detect_req=0;
    }
}

static void sample(void){
    float watts[4]={65,100,18,11.8f};
    float volts[4]={20,20,9,23.6f};
    const char *protocols[4]={"PD PPS","PD FIX","QC3","XT30"};
    uint8_t connected[4]={scene!=1,scene!=1,scene!=1,scene==2};
    bool dc_in=g_dc_in_on || g_mppt_in_on;
    if(g_dc_output_on || dc_in){
        connected[2]=1;
        protocols[2]=g_mppt_in_on?"MPPT":"DC";
        volts[2]=dc_in?12:g_dc_volt_mv/1000.f;
        watts[2]=volts[2]*(dc_in?1.5f:LV_MIN(2.f,g_dc_curr_ma/1000.f));
    }else watts[2]-=(step%9)*.22f;
    float input=0,output=0;
    for(int i=0;i<4;i++){
        bool in=i==1 || (i==2 && dc_in);
        if(!connected[i])watts[i]=0;
        if(in)input+=watts[i];else output+=watts[i];
        lv_label_set_text(g_scui.ch_dir[i],!connected[i]?"IDLE":in?"IN":"OUT");
        lv_label_set_text(g_scui.ch_pill[i],connected[i]?protocols[i]:"");
        char w[16]="--.-W",v[16]="--.-V",a[16]="--.-A";
        if(connected[i]){
            snprintf(w,sizeof(w),watts[i]>=100?"%.0fW":"%.1fW",watts[i]);
            snprintf(v,sizeof(v),volts[i]>=10?"%.1fV":"%.2fV",volts[i]);
            snprintf(a,sizeof(a),"%.2fA",watts[i]/volts[i]);
        }
        lv_label_set_text(g_scui.ch_p[i],w);
        lv_label_set_text(g_scui.ch_v[i],v);
        lv_label_set_text(g_scui.ch_i[i],a);
        solis_port(i,connected[i]?(int)in:2,connected[i]);
    }
    net=input-output-(input+output)*.02f;
    solis_totals(input,output);
    solis_port_sample(watts,connected);
    solis_live(net,bq40z80_is_online(),true,68,98,(int[]){385,371,462,440,408,437},
               (int[]){41,51,39},428,scene!=1);
    solis_home_cells((int)(net*1000/23.64f));
    step++;
}
EXPORT(start) void start(void){
    static lv_disp_draw_buf_t db;
    static lv_disp_drv_t drv;
    g_sys_config.reserved_future[16]=0xe3;
    lv_init();
    lv_disp_draw_buf_init(&db,buf,NULL,480*40);
    lv_disp_drv_init(&drv);
    drv.hor_res=480;drv.ver_res=320;drv.draw_buf=&db;drv.flush_cb=flush;
    lv_disp_drv_register(&drv);
    lv_indev_drv_init(&touch);
    touch.type=LV_INDEV_TYPE_POINTER;touch.read_cb=read_pointer;
    lv_indev_drv_register(&touch);
    guider_ui.screen_C=lv_scr_act();
    screen_C_ui_build(&guider_ui);
    bg_selector_set_main_screen_only(guider_ui.screen_C);
    const char *bat[]={"78%","9360mAh","126","98%","1h08m","23.64V"};
    for(int i=0;i<6;i++)lv_label_set_text(g_scui.cap_val[i],bat[i]);
    solis_soc(78);
    voltage_chart_init();
    vc_group_t *g=&g_vc_state.groups[0];
    g->valid=1;g->count=VC_MAX_POINTS;
    for(int i=0;i<VC_MAX_POINTS;i++){
        g->points[i].volt_mv=3400+i*8/5+i%8*5;
        g->points[i].cap_uah=i*10000;
    }
    for(int i=0;i<59;i++){
        lv_tick_inc(500);
        float p[]={i<11?20:65,i<25?50:100,i<15?0:18-(i%9)*.22f,0};
        solis_totals(p[1],p[0]+p[2]);
        solis_port_sample(p,(uint8_t[]){1,1,1,0});
    }
    lv_tick_inc(500);
    sample();
    lv_refr_now(NULL);
}

EXPORT(home) int is_home(void){return lv_scr_act()==guider_ui.screen_C;}
EXPORT(theme) int theme(int id){
    if(is_home() && id>=0 && id<SOLIS_THEMES)solis_set_theme(id);
    return solis_theme();
}
EXPORT(load) void set_scene(unsigned n){if(n<=3){scene=n;sample();}}
EXPORT(brightness) unsigned brightness(void){return demo_brightness;}
EXPORT(event) unsigned event(void){unsigned n=demo_event;demo_event=0;return n;}
EXPORT(recording) int recording(void){return g_vc_state.recording;}
EXPORT(frame) uint32_t *frame(unsigned elapsed){
    static uint32_t last;
    lv_tick_inc(elapsed);
    simulate_requests();
    if(lv_tick_elaps(last)>=500){
        last=lv_tick_get();
        sample();
    }
    // Accelerate only the recording clock. LVGL gestures run at real speed.
    if(g_vc_state.recording){
        int n=g_vc_state.groups[g_vc_state.cur_group].count;
        ina226_dev.Result.BusVoltage_uV=(3940+(n%30)*3)*6000;
        ina226_dev.Result.Current_uA=(int32_t)(-net*1000000/23.64f);
        g_vc_state.last_save_tick-=59*elapsed;
        g_vc_state.last_current_tick-=59*elapsed;
        voltage_chart_task();
    }
    voltage_chart_refresh();
    lv_timer_handler();
    if(!dirty)return NULL;
    dirty=0;
    return rgba;
}

// Wheel scrolling must never activate the control beneath the mouse.
EXPORT(wheel) int wheel(int x,int y,int dy){
    lv_point_t p={x,y};
    if(lv_obj_get_child_cnt(lv_layer_top()))return 0;
    lv_obj_t *o=lv_indev_search_obj(lv_scr_act(),&p);
    for(;o;o=lv_obj_get_parent(o)){
        if(!lv_obj_has_flag(o,LV_OBJ_FLAG_SCROLLABLE))continue;
        int pos=lv_obj_get_scroll_y(o), max=pos+lv_obj_get_scroll_bottom(o);
        if(max<=0)continue;
        lv_obj_scroll_to_y(o,LV_CLAMP(0,pos+dy,max),LV_ANIM_OFF);
        return 1;
    }
    return 0;
}
