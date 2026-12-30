/* Single-screen LVGL host. Synthetic input enters the same publisher as the
 * panel simulator. There is no device driver, power control or phone data. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "lvgl.h"
#include "lab_font.h"
#include "roles.h"
#include "colors.inc"
#include "allowance_session.h"

#define API(name) __attribute__((export_name(#name)))
enum { WIDTH=480, HEIGHT=320, PERIOD_MS=200 };
static lv_color_t lines[WIDTH*20];
static uint8_t rgba[WIDTH*HEIGHT*4];
static lv_disp_t *display;
static lv_obj_t *screen;
static unsigned language;
static bool dark;
static uint32_t now,started,mv,ma;

static const char *ET(const char *zh,const char *tw,const char *en){
    return language==2?en:language==1?tw:zh;
}
static uint32_t view_ticks(void){return now;}
static lv_obj_t *box(lv_obj_t *p,int x,int y,int w,int h,int radius,int color){
    lv_obj_t *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_bg_color(o,meter_color(dark,color),0);
    lv_obj_set_style_radius(o,radius,0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    return o;
}
static lv_obj_t *et(lv_obj_t *p,int x,int y,int w,const lv_font_t *font,
                    int color,const char *s,int align){
    lv_obj_t *o=lv_label_create(p);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,font->line_height);
    lv_label_set_long_mode(o,LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_align(o,align==2?LV_TEXT_ALIGN_RIGHT:
                                align?LV_TEXT_ALIGN_CENTER:LV_TEXT_ALIGN_LEFT,0);
    lv_obj_set_style_text_color(o,meter_color(dark,color),0);
    lv_label_set_text(o,s);
    return o;
}
static lv_obj_t *report_key(lv_obj_t *p,int x,int y,int w,int h,int role,
                            lv_event_cb_t cb,void *ctx){
    lv_obj_t *o=box(p,x,y,w,h,10,role);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(o,ctx);
    lv_obj_add_event_cb(o,cb,LV_EVENT_CLICKED,ctx);
    return o;
}
/* The panel uses integer formats only. Keep stdout and WASI imports out. */
#define snprintf lv_snprintf
#include "allowance.inc"
#undef snprintf

static void flush(lv_disp_drv_t *drv,const lv_area_t *area,lv_color_t *pixels){
    for(int y=area->y1;y<=area->y2;y++){
        uint8_t *dst=rgba+4*(y*WIDTH+area->x1);
        for(int x=area->x1;x<=area->x2;x++){
            lv_color32_t c={.full=lv_color_to32(*pixels++)};
            *dst++=c.ch.red;
            *dst++=c.ch.green;
            *dst++=c.ch.blue;
            *dst++=255;
        }
    }
    lv_disp_flush_ready(drv);
}

API(reboot) void lab_reboot(void){
    energy_wipe_sim();
    started=now=0;
    mv=5000;ma=1000;
    qa_open(screen,E_USB1,NULL); // No parent journal screen in the standalone lab.
}
API(init) void lab_init(unsigned lang,bool night){
    static lv_disp_draw_buf_t buf;
    static lv_disp_drv_t drv;
    language=lang;dark=night;
    lv_init();
    lv_disp_draw_buf_init(&buf,lines,NULL,WIDTH*20);
    lv_disp_drv_init(&drv);
    drv.hor_res=WIDTH;drv.ver_res=HEIGHT;
    drv.draw_buf=&buf;drv.flush_cb=flush;
    display=lv_disp_drv_register(&drv);
    screen=box(lv_scr_act(),0,0,WIDTH,HEIGHT,0,PAPER);
    lab_reboot();
}
API(look) void lab_look(unsigned lang,bool night){
    language=lang;dark=night;
    lv_obj_set_style_bg_color(screen,meter_color(dark,PAPER),0);
    qa_draw();
}
API(pixels) const uint8_t *lab_pixels(void){
    qa_poll();
    lv_refr_now(display);
    return rgba;
}

/* Read the rendered LVGL tree, so neither touch targets nor translations
 * need to be duplicated in HTML. Only visible keys can be activated. */
static lv_obj_t *key_at(unsigned index){
    for(unsigned i=0;i<lv_obj_get_child_cnt(screen);i++){
        lv_obj_t *o=lv_obj_get_child(screen,i);
        if(!lv_obj_has_flag(o,LV_OBJ_FLAG_CLICKABLE))continue;
        if(!index)return o;
        index--;
    }
    return NULL;
}
API(button) const uint32_t *lab_button(unsigned index){
    static uint32_t key[7];
    lv_obj_t *o=key_at(index);
    if(!o)return NULL;
    unsigned id=(uintptr_t)lv_obj_get_user_data(o);
    bool option=(id>=QA_PORT && id<=QA_CUSTOM) || id==QA_MAH || id==QA_MWH;
    key[0]=id;
    key[1]=lv_obj_get_x(o);key[2]=lv_obj_get_y(o);
    key[3]=lv_obj_get_width(o);key[4]=lv_obj_get_height(o);
    key[5]=(uintptr_t)lv_label_get_text(lv_obj_get_child(o,0));
    key[6]=option?1+lv_obj_has_state(o,LV_STATE_CHECKED):0;
    return key;
}
static void output(void){
    energy_clock(now,0);
    energy_port_sample(quota.port,quota.port,FLOW_OUT,true,mv,ma,now);
}
API(press) bool lab_press(unsigned cmd){
    lv_obj_t *o;
    for(unsigned i=0;(o=key_at(i));i++){
        if((uintptr_t)lv_obj_get_user_data(o)!=cmd)continue;
        lv_event_send(o,LV_EVENT_CLICKED,NULL);
        if(cmd==QA_START && quota.state==ALLOW_RUNNING){
            started=now;
            output(); // Fresh baseline at the instant the virtual load is attached.
        }
        return true;
    }
    return false;
}
API(load) bool lab_load(uint32_t voltage,uint32_t current){
    if((voltage!=5000 && voltage!=9000 && voltage!=12000) ||
       (current!=500 && current!=1000 && current!=2000))return false;
    mv=voltage;ma=current;
    return true;
}
API(advance) void lab_advance(uint32_t frames){
    port_allowance a;
    energy_allowance_read(&a,now);
    /* 40 h covers even 99999 mWh at 5 V, 0.5 A. Stop playback on the first
     * crossing frame. Nothing here changes the load or disconnects a port. */
    if(frames>720000)frames=720000;
    for(;frames && a.state==ALLOW_RUNNING;frames--){
        now+=PERIOD_MS;
        output();
        energy_allowance_read(&a,now);
    }
}
API(interrupt) bool lab_interrupt(unsigned reason,bool mppt){
    port_allowance a;
    energy_allowance_read(&a,now);
    if(a.state!=ALLOW_RUNNING)return false;
    unsigned port=a.port,kind=FLOW_OUT;
    uint32_t volts=mv,amps=ma;
    switch(reason){
    case ALLOW_INVALID:break;
    case ALLOW_UNPLUGGED:kind=FLOW_IDLE;volts=amps=0;break;
    case ALLOW_REVERSED:kind=FLOW_IN;break;
    case ALLOW_PATH_CHANGED:
        if(port!=E_USB3)return false;
        port=mppt?E_MPPT:E_DC;
        kind=mppt?FLOW_IN:FLOW_OUT;
        break;
    case ALLOW_TIMEOUT:
        now+=2001;energy_clock(now,0);return true;
    case ALLOW_NO_OUTPUT:kind=FLOW_IDLE;amps=0;break;
    default:return false;
    }
    now+=PERIOD_MS;
    energy_clock(now,0);
    energy_port_sample(a.port,port,kind,reason!=ALLOW_INVALID,volts,amps,now);
    return true;
}

API(snapshot) const char *lab_snapshot(void){
    static char json[320];
    port_allowance a;
    energy_allowance_read(&a,now);
    lv_snprintf(json,sizeof json,
        "{\"state\":%u,\"reason\":%u,\"port\":%u,\"target\":%u,\"unit\":%u,"
        "\"editing\":%u,\"digits\":%u,\"ms\":%u,\"mv\":%u,\"ma\":%u,"
        "\"ma_ms\":%llu,\"mw_ms\":%llu}",
        (unsigned)a.state,(unsigned)a.reason,quota.port,quota.target,
        quota.editing?quota.edit_unit:quota.unit,(unsigned)quota.editing,
        quota.editing?quota.digits:0u,a.state==ALLOW_IDLE?0u:now-started,mv,ma,
        (unsigned long long)a.ma_ms,(unsigned long long)a.mw_ms);
    return json;
}

/* Supply actual label text for screen readers and check every frame for
 * clipping in the offline tests, including three languages and both themes. */
static char labels[1024];
static const char *clipped;
static void collect(lv_obj_t *parent){
    for(unsigned i=0;i<lv_obj_get_child_cnt(parent);i++){
        lv_obj_t *o=lv_obj_get_child(parent,i);
        if(!lv_obj_check_type(o,&lv_label_class)){collect(o);continue;}
        const char *s=lv_label_get_text(o);
        const lv_font_t *font=lv_obj_get_style_text_font(o,0);
        if(lv_txt_get_width(s,strlen(s),font,0,LV_TEXT_FLAG_NONE)>lv_obj_get_width(o))clipped=s;
        size_t n=strlen(labels);
        if(n+strlen(s)+2<=sizeof labels){
            if(n)labels[n++]='\n';
            strcpy(labels+n,s);
        }
    }
}
API(text) const char *lab_text(void){
    labels[0]=0;clipped=NULL;
    collect(screen);
    return labels;
}
API(clipped) const char *lab_clipped(void){return clipped;}
