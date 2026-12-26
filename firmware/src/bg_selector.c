#include "solis.h"
#include "../storage/worker.h"
#include "usb_upgrade.h"
#include "picker_font.h"
#if SOLIS_DEV_MODE
#include "photo_chart.h"
#endif
/* Two-pane settings. The active category owns the right pane only. */
#include "bg_selector.h"

#include "FreeRTOS.h"
#include "task.h"
#include "at32f435_437_flash.h"
#include <string.h>
#include <stdio.h>
#include "language.h"
#include "sleep_ctrl.h"
#include "sys_config.h"
#include "xt30.h"
#include "voltage_chart.h"
#include "soc.h"
#include "SW6306.h"
#include "at32f435_437_clock.h"

extern void TMR1_SetCh1Duty(uint8_t duty);

#define DEFAULT_BRIGHTNESS 90U
static lv_obj_t * settings_scr = NULL;
static lv_obj_t * s_main_screen = NULL; /* Solis 主屏幕 */
static uint8_t current_brightness = DEFAULT_BRIGHTNESS;

/* 背光设置对话框控件 */
static lv_obj_t * led_mode_dd = NULL; /* LED指示灯模式下拉框(背光设置页) */
static lv_obj_t * bright_label = NULL;

static lv_obj_t * time_screen_dd = NULL;
static lv_obj_t * time_sleep_dd = NULL;

static lv_obj_t * power_type_dd;
static lv_obj_t * batt_type_dd;
static lv_obj_t * cell_count_dd;
static uint8_t g_power_type_idx = 0;
static uint8_t g_batt_type_idx = 0;
static uint8_t g_cell_count = 2;
static lv_obj_t * batt_cap_slider;
static lv_obj_t * batt_cap_value_lbl;
static uint16_t g_batt_cap_ah = 50;
static lv_obj_t * life_uv_dd = NULL;
static lv_obj_t * liion_uv_dd = NULL;
static uint8_t g_life_under_vol_idx = 0;
static uint8_t g_liion_under_vol_idx = 0;

/* 风扇设置 */
static lv_obj_t * fan_label = NULL;
static uint8_t g_fan_on_temp = 35; /* 默认35C */


static lv_obj_t *sample_box(lv_obj_t *parent,int x,int y,int w,int h,int radius,lv_color_t color)
{
    lv_obj_t *o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_bg_color(o,color,0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,radius,0);
    return o;
}

static lv_obj_t *sample_text(lv_obj_t *parent,const char *text,const lv_font_t *font,lv_color_t color)
{
    lv_obj_t *o=lv_label_create(parent);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,color,0);
    lv_label_set_text(o,text);
    return o;
}


typedef enum {GENERAL, THEMES, STYLES, POWER, BMS_PAGE, ADVANCED, LANGUAGE, DEVELOPER, PAGE_COUNT} page_t;
typedef struct {
    ui_controls controls;
    int card_radius,dropdown_radius;
    bool pill_buttons,compact_title;
    void (*slider)(lv_obj_t *);
    void (*general_rows)(lv_obj_t **);
    void (*colors)(void);
    void (*miniature)(lv_draw_ctx_t *,int,int);
} settings_page;
static const settings_page *menu_layout(void);
static page_t page=PAGE_COUNT;
static lv_obj_t *rail,*pane,*actions,*save_key,*nav[PAGE_COUNT],*prompt;
static lv_obj_t *fan_slider;
static void show_page(page_t next);
static void edit_cb(lv_event_t *e);
static void rebuild(page_t next);
static void close_dialog_cb(lv_event_t *e);

const char *solis_tr(const char *zh,const char *tw,const char *en){
    return language_get()==LANG_EN?en:language_get()==LANG_ZH_TW?tw:zh;
}
const lv_font_t *solis_menu_font(void){
#ifdef SOLIS_PANEL
    if(meter_style())return &meter_16;
#endif
    return language_get()==LANG_EN?&lv_font_montserrat_16:&picker_font;
}
static lv_obj_t *caption(lv_obj_t *parent,const char *text,int x,int y,int role){
    lv_obj_t *label=sample_text(parent,text,solis_menu_font(),sol(role));
    lv_obj_set_pos(label,x,y);
    return label;
}
static lv_obj_t *key(lv_obj_t *p,int x,int y,int w,int h,const char *s,
                     int bg,int fg,lv_event_cb_t cb,int id){
    lv_obj_t *btn=sample_box(p,x,y,w,h,menu_layout()->pill_buttons?h/2:9,sol(bg));
    lv_obj_add_flag(btn,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_style_bg_color(btn,sol(LINE),LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn,cb,LV_EVENT_CLICKED,(void*)(intptr_t)id);
    lv_obj_center(caption(btn,s,0,0,fg));
    return btn;
}
#if defined(SOLIS_SERVICES) || (defined(SOLIS_SIM) && defined(SOLIS_DEV_SLOT))
#include "receiver_ui.inc"
#endif
/* Keep confirmations on the invoking screen, with cancel on the left. */
static lv_obj_t *modal;
bool solis_modal_active(void){return modal!=NULL;}
static void (*on_confirm)(void);
static void modal_answer(lv_event_t *e){
    void (*submit)(void)=on_confirm;
    bool accept=lv_event_get_user_data(e)!=NULL;
    lv_obj_del(modal);
    modal=NULL;
    on_confirm=NULL;
    if(accept && submit)submit();
}
static void action_dialog(const char *title,const char *message,void (*accept)(void),int color){
    if(modal)return;
    on_confirm=accept;
    modal=sample_box(lv_scr_act(),0,0,480,320,0,lv_color_black());
    lv_obj_add_flag(modal,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(modal,LV_OPA_50,0);
    lv_obj_t *box=sample_box(modal,40,67,400,186,15,sol(PANEL));
    lv_obj_align(caption(box,title,0,0,INK),LV_ALIGN_TOP_MID,0,20);
    lv_obj_t *msg=caption(box,message,0,0,ACCENT);
    lv_obj_set_width(msg,366);
    lv_obj_set_style_text_align(msg,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(msg,LV_ALIGN_TOP_MID,0,61);
    if(!accept){
        key(box,12,124,376,48,solis_tr("知道了","知道了","OK"),ACTION,WHITE,modal_answer,0);
    }else{
        key(box,12,124,184,48,lang_cancel(),SOFT,INK,modal_answer,0);
        key(box,204,124,184,48,lang_confirm(),color,WHITE,modal_answer,1);
    }
}
void solis_confirm(const char *title,const char *message,void (*accept)(void)){
    action_dialog(title,message,accept,WARN);
}
#ifdef SOLIS_SIM
void solis_test_answer(bool accept){
    if(!modal)abort();
    lv_obj_update_layout(modal);
    lv_point_t p={accept?330:120,213};
    lv_event_send(lv_indev_search_obj(modal,&p),LV_EVENT_CLICKED,NULL);
    if(modal)abort();
}
#endif
static lv_obj_t *sheet(int y,int h){
    return sample_box(pane,0,y,334,h,menu_layout()->card_radius,sol(PANEL));
}
static lv_obj_t *scroll_area(lv_obj_t *p,int x,int y,int w,int h,int role){
    lv_obj_t *o=sample_box(p,x,y,w,h,0,sol(role));
    lv_obj_add_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_SCROLL_CHAIN_VER|LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_dir(o,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(o,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_radius(o,2,LV_PART_SCROLLBAR);
    lv_obj_set_style_width(o,3,LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(o,LV_OPA_40,LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(o,sol(SUB),LV_PART_SCROLLBAR);
    return o;
}
static lv_obj_t *slider(lv_obj_t *p,int x,int y,int w,int lo,int hi,int value,lv_event_cb_t cb){
    lv_obj_t *s=lv_slider_create(p);
    lv_obj_set_pos(s,x,y);
    lv_obj_set_size(s,w,10);
    lv_slider_set_range(s,lo,hi);
    lv_slider_set_value(s,value,LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s,sol(LINE),0);
    lv_obj_set_style_bg_color(s,sol(ACCENT),LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s,sol(ACCENT),LV_PART_KNOB);
    if(menu_layout()->slider)menu_layout()->slider(s);
    lv_obj_add_event_cb(s,cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_add_event_cb(s,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    return s;
}
static void style_dd(lv_obj_t * dd, int x, int y, int w)
{
    lv_obj_t * list;
    lv_obj_set_pos(dd, x, y);
    lv_obj_set_size(dd, w, 44);
    lv_obj_set_style_bg_color(dd, sol(SOFT), 0);
    lv_obj_set_style_bg_opa(dd, 255, 0);
    lv_obj_set_style_border_width(dd, 0, 0);
    lv_obj_set_style_border_color(dd, sol(LINE), 0);
    lv_obj_set_style_radius(dd, menu_layout()->dropdown_radius, 0);
    lv_obj_set_style_pad_left(dd, 10, 0);
    lv_obj_set_style_pad_ver(dd, meter_style()?12:10, 0);
    lv_obj_set_style_text_color(dd, sol(INK), 0);
    lv_obj_set_style_text_font(dd, solis_menu_font(), 0);
#ifdef SOLIS_PANEL
    // Give large list items a full fingertip height even in the 16 px theme.
    lv_obj_set_style_pad_right(dd,6,0);
    lv_obj_set_style_text_font(dd,&meter_16,0);
#endif
    lv_obj_set_style_bg_color(dd, sol(LINE), LV_STATE_DISABLED);
    lv_obj_set_style_text_color(dd, sol(SUB), LV_STATE_DISABLED);

    list = lv_dropdown_get_list(dd);
    if(list != NULL)
    {
        lv_obj_set_style_bg_color(list, sol(SOFT), 0);
        lv_obj_set_style_bg_opa(list, 255, 0);
        lv_obj_set_style_border_width(list, 1, 0);
        lv_obj_set_style_border_color(list, sol(LINE), 0);
        lv_obj_set_style_text_color(list, sol(INK), 0);
        lv_obj_set_style_text_font(list, solis_menu_font(), 0);
#ifdef SOLIS_PANEL
        lv_obj_set_style_text_font(list,&meter_16,0);
        lv_obj_set_style_text_line_space(list,20,0);
#endif
        lv_obj_set_style_bg_color(list,sol(ACTION),LV_PART_SELECTED);
        lv_obj_set_style_text_color(list,sol(WHITE),LV_PART_SELECTED);
        lv_obj_set_style_max_height(list, 168, 0);
        lv_obj_set_style_pad_ver(list, 4, 0);
    }
}

static void batt_cap_update_label(void)
{
    int32_t val = lv_slider_get_value(batt_cap_slider);
    char buf[16];
    snprintf(buf, sizeof(buf), "%dAh", (int)val);
    lv_label_set_text(batt_cap_value_lbl, buf);
}

/* "-"键: 每按一次减1Ah */
static void batt_cap_minus_cb(lv_event_t * e)
{
    (void)e;
    int32_t val = lv_slider_get_value(batt_cap_slider);
    val -= 1;
    if(val < 3) val = 3;
    lv_slider_set_value(batt_cap_slider, val, LV_ANIM_OFF);
    batt_cap_update_label();
    edit_cb(e);
}

/* 滑块: 容量取整, 限3~500 */
static void batt_cap_slider_cb(lv_event_t * e)
{
    lv_obj_t * slider = lv_event_get_target(e);
    int32_t val = lv_slider_get_value(slider);
    int32_t step = 1;
    int32_t rounded = (val / step) * step;
    if(val % step > step / 2) rounded += step;
    if(rounded < 3) rounded = 3;
    if(rounded > 500) rounded = 500;
    if(rounded != val) lv_slider_set_value(slider, rounded, LV_ANIM_OFF);
    batt_cap_update_label();
}

/* "+"键: 每按一次加1Ah */
static void batt_cap_plus_cb(lv_event_t * e)
{
    (void)e;
    int32_t val = lv_slider_get_value(batt_cap_slider);
    val += 1;
    if(val > 500) val = 500;
    lv_slider_set_value(batt_cap_slider, val, LV_ANIM_OFF);
    batt_cap_update_label();
    edit_cb(e);
}

static uint8_t load_brightness(void)
{
    return g_sys_config.brightness;
}

/* 电源配置读写 */

static void load_power_config(void)
{
    g_power_type_idx = g_sys_config.power_type_idx;
    g_batt_type_idx  = g_sys_config.batt_type_idx;
    g_cell_count     = g_sys_config.cell_count;
    g_batt_cap_ah    = g_sys_config.battery_capacity_ah;
    if(g_batt_cap_ah < 3 || g_batt_cap_ah > 500) g_batt_cap_ah = 50;
    g_life_under_vol_idx = g_sys_config.life_under_vol_idx;
    g_liion_under_vol_idx = g_sys_config.liion_under_vol_idx;
    if(g_life_under_vol_idx > 12) g_life_under_vol_idx = 0;
    if(g_liion_under_vol_idx > 7) g_liion_under_vol_idx = 0;
}


static void save_power_config(void)
{
    uint8_t old_power_type = g_sys_config.power_type_idx;
    g_sys_config.power_type_idx = g_power_type_idx;
    g_sys_config.batt_type_idx  = g_batt_type_idx;
    g_sys_config.cell_count     = g_cell_count;
    g_sys_config.battery_capacity_ah = g_batt_cap_ah;
    g_sys_config.life_under_vol_idx = g_life_under_vol_idx;
    g_sys_config.liion_under_vol_idx = g_liion_under_vol_idx;
    sys_config_save();

    /* 电源类型切换时重置SOC: 不同模式充放电策略不同,需重新学习SOC */
    if(old_power_type != g_power_type_idx && g_power_type_idx != 1)
    {
        soc_reset_for_mode_switch();
    }
}

#ifndef SOLIS_PANEL
static void update_cell_count_options(void)
{
    uint8_t batt_idx = lv_dropdown_get_selected(batt_type_dd);
    if(language_get() == LANG_ZH)
    {
        if(batt_idx <= 3)
        {
            lv_dropdown_set_options(cell_count_dd,
                "2\xE4\xB8\xB2\n"
                "3\xE4\xB8\xB2\n"
                "4\xE4\xB8\xB2\n"
                "5\xE4\xB8\xB2\n"
                "6\xE4\xB8\xB2");
        }
        else if(batt_idx == 4)
        {
            lv_dropdown_set_options(cell_count_dd,
                "2\xE4\xB8\xB2\n"
                "3\xE4\xB8\xB2\n"
                "4\xE4\xB8\xB2\n"
                "5\xE4\xB8\xB2");
        }
        else
        {
            lv_dropdown_set_options(cell_count_dd,
                "3\xE4\xB8\xB2\n"
                "4\xE4\xB8\xB2\n"
                "5\xE4\xB8\xB2\n"
                "6\xE4\xB8\xB2\n"
                "7\xE4\xB8\xB2");
        }
    }
    else if(language_get() == LANG_ZH_TW)
    {
        if(batt_idx <= 3)
        {
            lv_dropdown_set_options(cell_count_dd,
                "2\xE4\xB8\xB2\n3\xE4\xB8\xB2\n4\xE4\xB8\xB2\n5\xE4\xB8\xB2\n6\xE4\xB8\xB2");
        }
        else if(batt_idx == 4)
        {
            lv_dropdown_set_options(cell_count_dd,
                "2\xE4\xB8\xB2\n3\xE4\xB8\xB2\n4\xE4\xB8\xB2\n5\xE4\xB8\xB2");
        }
        else
        {
            lv_dropdown_set_options(cell_count_dd,
                "3\xE4\xB8\xB2\n4\xE4\xB8\xB2\n5\xE4\xB8\xB2\n6\xE4\xB8\xB2\n7\xE4\xB8\xB2");
        }
    }
    else
    {
        if(batt_idx <= 3)
        {
            lv_dropdown_set_options(cell_count_dd,
                "2S\n3S\n4S\n5S\n6S");
        }
        else if(batt_idx == 4)
        {
            lv_dropdown_set_options(cell_count_dd,
                "2S\n3S\n4S\n5S");
        }
        else
        {
            lv_dropdown_set_options(cell_count_dd,
                "3S\n4S\n5S\n6S\n7S");
        }
    }
}

#endif
static lv_obj_t *field(int y,int height,const char *name,int split){
    lv_obj_t *row=sheet(y,height);
    caption(row,name,14,(height-22)/2,INK);
    lv_obj_t *dd=lv_dropdown_create(row);
    style_dd(dd,split,(height-44)/2,322-split);
    return dd;
}
static void battery_choices(void){
    if(language_get() == LANG_ZH)
    {
        lv_dropdown_set_options(batt_type_dd,
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.2V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.3V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.35V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.4V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.5V\n"
            "\xE7\xA3\xB7\xE9\x85\xB8\xE9\x93\x81\xE9\x94\x82 3.6V\n"
            "\xE7\xA3\xB7\xE9\x85\xB8\xE9\x93\x81\xE9\x94\x82 3.65V");
    }
    else if(language_get() == LANG_ZH_TW)
    {
        lv_dropdown_set_options(batt_type_dd,
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.2V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.3V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.35V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.4V\n"
            "\xE4\xB8\x89\xE5\x85\x83\xE9\x94\x82 4.5V\n"
            "\xE7\xA3\xB7\xE9\x85\xB8\xE9\x90\xB5\xE9\x94\x82 3.6V\n"
            "\xE7\xA3\xB7\xE9\x85\xB8\xE9\x90\xB5\xE9\x94\x82 3.65V");
    }
    else
    {
        lv_dropdown_set_options(batt_type_dd,
            "Li-ion 4.2V\nLi-ion 4.3V\nLi-ion 4.35V\nLi-ion 4.4V\nLi-ion 4.5V\nLiFePO4 3.6V\nLiFePO4 3.65V");
    }
}

#ifdef SOLIS_PANEL
#include "ui/power_settings.inc"
#else
static void power_type_dd_cb(lv_event_t * e)
{
    (void)e;
    uint8_t pwr_idx = lv_dropdown_get_selected(power_type_dd);
    if(pwr_idx == 2)
    {
        lv_dropdown_set_options(batt_type_dd, "------");
        lv_dropdown_set_options(cell_count_dd, "------");
        lv_dropdown_set_selected(batt_type_dd, 0);
        lv_dropdown_set_selected(cell_count_dd, 0);
        lv_obj_add_state(batt_type_dd, LV_STATE_DISABLED);
        lv_obj_add_state(cell_count_dd, LV_STATE_DISABLED);
    }
    else
    {
        lv_obj_clear_state(batt_type_dd, LV_STATE_DISABLED);
        lv_obj_clear_state(cell_count_dd, LV_STATE_DISABLED);
        battery_choices();
        lv_dropdown_set_selected(batt_type_dd, 0);
        update_cell_count_options();
        lv_dropdown_set_selected(cell_count_dd, 0);
    }
}

static void batt_type_dd_cb(lv_event_t * e)
{
    (void)e;
    update_cell_count_options();
    lv_dropdown_set_selected(cell_count_dd, 0);
}


static void power_page(void){
    load_power_config();
    power_type_dd=field(0,78,lang_power_mode(),125);
    if(language_get() == LANG_ZH)
    {
        lv_dropdown_set_options(power_type_dd,
            "\xE5\x82\xA8\xE8\x83\xBD\xE6\xA8\xA1\xE5\xBC\x8F\n"
            "\xE5\xBC\xBA\xE5\x90\xAF\xE6\xA8\xA1\xE5\xBC\x8F\n"
            "\xE6\xA1\x8C\xE5\x85\x85\xE6\xA8\xA1\xE5\xBC\x8F");
    }
    else if(language_get() == LANG_ZH_TW)
    {
        lv_dropdown_set_options(power_type_dd,
            "\xE5\x84\xB2\xE8\x83\xBD\xE6\xA8\xA1\xE5\xBC\x8F\n"
            "\xE5\xBC\xB7\xE5\x95\x9F\xE6\xA8\xA1\xE5\xBC\x8F\n"
            "\xE6\xA1\x8C\xE5\x85\x85\xE6\xA8\xA1\xE5\xBC\x8F");
    }
    else
    {
        lv_dropdown_set_options(power_type_dd,
            "Storage\nBooster\nDesk Charger");
    }
    lv_dropdown_set_selected(power_type_dd, g_power_type_idx);
    lv_obj_add_event_cb(power_type_dd,power_type_dd_cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_add_event_cb(power_type_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    batt_type_dd=field(88,78,lang_battery_type(),125);
    battery_choices();
    lv_dropdown_set_selected(batt_type_dd, g_batt_type_idx);
    lv_obj_add_event_cb(batt_type_dd,batt_type_dd_cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_add_event_cb(batt_type_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    cell_count_dd=field(176,78,lang_battery_count(),150);
    lv_obj_add_event_cb(cell_count_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    update_cell_count_options();
    if(g_power_type_idx != 2)
    {
        uint8_t batt_idx = g_batt_type_idx;
        uint8_t cell_sel = 0;
        if(batt_idx <= 3)
        {
            if(g_cell_count >= 2 && g_cell_count <= 6) cell_sel = g_cell_count - 2;
        }
        else if(batt_idx == 4)
        {
            if(g_cell_count >= 2 && g_cell_count <= 5) cell_sel = g_cell_count - 2;
        }
        else
        {
            if(g_cell_count >= 3 && g_cell_count <= 7) cell_sel = g_cell_count - 3;
        }
        lv_dropdown_set_selected(cell_count_dd, cell_sel);
    }


    if(g_power_type_idx == 2)
    {
        lv_dropdown_set_options(batt_type_dd, "------");
        lv_dropdown_set_options(cell_count_dd, "------");
        lv_dropdown_set_selected(batt_type_dd, 0);
        lv_dropdown_set_selected(cell_count_dd, 0);
        lv_obj_add_state(batt_type_dd, LV_STATE_DISABLED);
        lv_obj_add_state(cell_count_dd, LV_STATE_DISABLED);
    }

    lv_obj_t *cap=sheet(264,100);
    caption(cap,lang_battery_capacity(),14,12,INK);
    batt_cap_value_lbl=caption(cap,"",0,0,ACCENT);
    lv_obj_align(batt_cap_value_lbl,LV_ALIGN_TOP_RIGHT,-13,12);
    batt_cap_slider=slider(cap,70,61,194,3,500,g_batt_cap_ah,batt_cap_slider_cb);
    key(cap,10,43,46,46,"-",SOFT,INK,batt_cap_minus_cb,0);
    key(cap,278,43,46,46,"+",SOFT,INK,batt_cap_plus_cb,0);
    batt_cap_update_label();
    life_uv_dd=field(374,67,lang_life_under_voltage(),195);
    lv_obj_add_event_cb(life_uv_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_dropdown_set_options(life_uv_dd, "2.75V\n1.9V\n2.0V\n2.1V\n2.2V\n2.3V\n2.4V\n2.5V\n2.6V\n2.7V\n2.8V\n2.9V\n3.0V");
    lv_dropdown_set_selected(life_uv_dd, g_life_under_vol_idx);
    liion_uv_dd=field(451,67,lang_liion_under_voltage(),195);
    lv_obj_add_event_cb(liion_uv_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_dropdown_set_options(liion_uv_dd, "3.0V\n2.6V\n2.7V\n2.8V\n2.9V\n3.1V\n3.2V\n3.3V");
    lv_dropdown_set_selected(liion_uv_dd, g_liion_under_vol_idx);
}
static void power_type_save_cb(lv_event_t * e)
{
    (void)e;
    g_power_type_idx = lv_dropdown_get_selected(power_type_dd);

    if(g_power_type_idx == 2)
    {
        g_batt_type_idx = 0;
        g_cell_count = 2;
    }
    else
    {
        g_batt_type_idx = lv_dropdown_get_selected(batt_type_dd);
        uint8_t cell_sel = lv_dropdown_get_selected(cell_count_dd);
        if(g_batt_type_idx <= 3)
            g_cell_count = cell_sel + 2;
        else if(g_batt_type_idx == 4)
            g_cell_count = cell_sel + 2;
        else
            g_cell_count = cell_sel + 3;
    }

    g_life_under_vol_idx = lv_dropdown_get_selected(life_uv_dd);
    g_liion_under_vol_idx = lv_dropdown_get_selected(liion_uv_dd);

    g_batt_cap_ah = (uint16_t)lv_slider_get_value(batt_cap_slider);

    save_power_config();
    g_sw6306_config_dirty = 0x07;
}
#endif
static lv_obj_t * time_make_dd(lv_obj_t * parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, int kind)
{
    lv_obj_t * dd = lv_dropdown_create(parent);
    if(kind == 1) {
        /* 息屏超时档位:1/2/3/5/10/20/30/60分钟+常亮(索引0-8,与sleep_ctrl一致) */
        if(language_get() == LANG_ZH) {
            lv_dropdown_set_options(dd,
                "1\xE5\x88\x86\xE9\x92\x9F\n"
                "2\xE5\x88\x86\xE9\x92\x9F\n"
                "3\xE5\x88\x86\xE9\x92\x9F\n"
                "5\xE5\x88\x86\xE9\x92\x9F\n"
                "10\xE5\x88\x86\xE9\x92\x9F\n"
                "20\xE5\x88\x86\xE9\x92\x9F\n"
                "30\xE5\x88\x86\xE9\x92\x9F\n"
                "60\xE5\x88\x86\xE9\x92\x9F\n"
                "\xE5\xB8\xB8\xE4\xBA\xAE");
        } else if(language_get() == LANG_ZH_TW) {
            lv_dropdown_set_options(dd,
                "1\xE5\x88\x86\xE9\x90\x98\n"
                "2\xE5\x88\x86\xE9\x90\x98\n"
                "3\xE5\x88\x86\xE9\x90\x98\n"
                "5\xE5\x88\x86\xE9\x90\x98\n"
                "10\xE5\x88\x86\xE9\x90\x98\n"
                "20\xE5\x88\x86\xE9\x90\x98\n"
                "30\xE5\x88\x86\xE9\x90\x98\n"
                "60\xE5\x88\x86\xE9\x90\x98\n"
                "\xE5\xB8\xB8\xE4\xBA\xAE");
        } else {
            lv_dropdown_set_options(dd,
                "1 min\n2 min\n3 min\n5 min\n10 min\n20 min\n30 min\n60 min\nAlways On");
        }
    } else {
        /* 休眠超时档位:2/3/5/10/20/30分钟+永不(索引0-6,与sleep_ctrl一致) */
        if(language_get() == LANG_ZH) {
            lv_dropdown_set_options(dd,
                "2\xE5\x88\x86\xE9\x92\x9F\n"
                "3\xE5\x88\x86\xE9\x92\x9F\n"
                "5\xE5\x88\x86\xE9\x92\x9F\n"
                "10\xE5\x88\x86\xE9\x92\x9F\n"
                "20\xE5\x88\x86\xE9\x92\x9F\n"
                "30\xE5\x88\x86\xE9\x92\x9F\n"
                "\xE6\xB0\xB8\xE4\xB8\x8D\xE4\xBC\x91\xE7\x9C\xA0");
        } else if(language_get() == LANG_ZH_TW) {
            lv_dropdown_set_options(dd,
                "2\xE5\x88\x86\xE9\x90\x98\n"
                "3\xE5\x88\x86\xE9\x90\x98\n"
                "5\xE5\x88\x86\xE9\x90\x98\n"
                "10\xE5\x88\x86\xE9\x90\x98\n"
                "20\xE5\x88\x86\xE9\x90\x98\n"
                "30\xE5\x88\x86\xE9\x90\x98\n"
                "\xE6\xB0\xB8\xE4\xB8\x8D\xE4\xBC\x91\xE7\x9C\xA0");
        } else {
            lv_dropdown_set_options(dd,
                "2 min\n3 min\n5 min\n10 min\n20 min\n30 min\nNever");
        }
    }
    style_dd(dd,x,y,w);
    return dd;
}
static void brightness_slider_cb(lv_event_t * e)
{
    lv_obj_t * slider = lv_event_get_target(e);
    int32_t val = lv_slider_get_value(slider);
    current_brightness = (uint8_t)val;
    TMR1_SetCh1Duty(current_brightness);
    if(bright_label) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", current_brightness);
        lv_label_set_text(bright_label, buf);
    }
}

static void general_save(void)
{
    g_sys_config.brightness = current_brightness;
    /* LED指示灯模式一并保存: 0=心跳闪 1=呼吸灯 2=关闭
     * 呼吸灯任务下个10ms周期读取led_mode自动切换灯效 */
    if(led_mode_dd != NULL) {
        g_sys_config.led_mode = (uint8_t)lv_dropdown_get_selected(led_mode_dd);
    }
    bool fan_changed=g_fan_on_temp!=g_sys_config.fan_on_temp;
    if(fan_changed){
        g_sys_config.fan_on_temp=g_fan_on_temp;
        g_sys_config.fan_enable=1;
    }
    sleep_ctrl_set_screen_timeout(lv_dropdown_get_selected(time_screen_dd));
    sleep_ctrl_set_sleep_timeout(lv_dropdown_get_selected(time_sleep_dd));
    sys_config_save();
    if(fan_changed)sys_config_flush_now();
}

static void fan_slider_cb(lv_event_t *e){
    g_fan_on_temp=35+5*lv_slider_get_value(lv_event_get_target(e));
    lv_label_set_text_fmt(fan_label,"%d°C",g_fan_on_temp);
}

static void general_page(void){
    current_brightness=load_brightness();
    lv_obj_t *rows[5];
    menu_layout()->general_rows(rows);
    lv_obj_t *light=rows[0];
    caption(light,lang_brightness(),16,12,INK);
    bright_label=sample_text(light,"",&lv_font_montserrat_16,sol(ACCENT));
    lv_label_set_text_fmt(bright_label,"%d%%",current_brightness);
    lv_obj_align(bright_label,LV_ALIGN_TOP_RIGHT,-16,13);
    lv_obj_set_ext_click_area(slider(light,24,49,286,10,100,current_brightness,brightness_slider_cb),12);

    // A legacy value such as 43°C stays intact until the slider is touched.
    g_fan_on_temp=LV_CLAMP(35,g_sys_config.fan_on_temp,90);
    lv_obj_t *fan=rows[1];
    caption(fan,solis_tr("风扇启动","風扇啟動","Fan start"),16,12,INK);
    fan_label=sample_text(fan,"",&lv_font_montserrat_16,sol(ACCENT));
    lv_label_set_text_fmt(fan_label,"%d°C",g_fan_on_temp);
    lv_obj_align(fan_label,LV_ALIGN_TOP_RIGHT,-16,13);
    fan_slider=slider(fan,24,49,286,0,11,(g_fan_on_temp-35+2)/5,fan_slider_cb);
    lv_obj_set_ext_click_area(fan_slider,12);
    // Tapping the nearest detent also accepts it for a non-grid legacy value.
    lv_obj_add_event_cb(fan_slider,fan_slider_cb,LV_EVENT_CLICKED,NULL);
    lv_obj_add_event_cb(fan_slider,edit_cb,LV_EVENT_CLICKED,NULL);
    for(int i=0;i<=11;i++)sample_box(fan,24+i*26,66,2,4,0,sol(LINE));

    lv_obj_t *led=rows[2];
    int line=(lv_obj_get_style_height(led,0)-44)/2;
    caption(led,lang_led_light(),16,line+11,INK);
    led_mode_dd=lv_dropdown_create(led);
    style_dd(led_mode_dd,146,line,176);
    lv_obj_add_event_cb(led_mode_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    if(language_get() == LANG_ZH) {
        lv_dropdown_set_options(led_mode_dd,
            "\xE5\xBF\x83\xE8\xB7\xB3\xE9\x97\xAA\n"   /* 心跳闪 */
            "\xE5\x91\xBC\xE5\x90\xB8\xE7\x81\xAF\n"   /* 呼吸灯 */
            "\xE5\x85\xB3\xE9\x97\xAD");               /* 关闭 */
    } else if(language_get() == LANG_ZH_TW) {
        lv_dropdown_set_options(led_mode_dd,
            "\xE5\xBF\x83\xE8\xB7\xB3\xE9\x96\x83\n"   /* 心跳閃 */
            "\xE5\x91\xBC\xE5\x90\xB8\xE7\x87\x88\n"   /* 呼吸燈 */
            "\xE9\x97\x9C\xE9\x96\x89");               /* 關閉 */
    } else {
        lv_dropdown_set_options(led_mode_dd, "Heartbeat\nBreathing\nOff");
    }
    lv_dropdown_set_selected(led_mode_dd, (g_sys_config.led_mode <= 2) ? g_sys_config.led_mode : 0);
    lv_obj_t *off=rows[3], *sleep=rows[4];
    caption(off,lang_screen_timeout(),16,line+11,INK);
    caption(sleep,lang_sleep_timeout(),16,line+11,INK);
    time_screen_dd=time_make_dd(off,146,line,176,1);
    lv_obj_add_event_cb(time_screen_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    time_sleep_dd=time_make_dd(sleep,146,line,176,2);
    lv_obj_add_event_cb(time_sleep_dd,edit_cb,LV_EVENT_VALUE_CHANGED,NULL);
    lv_dropdown_set_selected(time_screen_dd,sleep_ctrl_get_screen_timeout());
    lv_dropdown_set_selected(time_sleep_dd,sleep_ctrl_get_sleep_timeout());
#ifdef SOLIS_PANEL
    // Apple groups these options inside an extra card. Follow its bounds
    // instead of measuring a nested row in the pane's coordinate system.
    lv_obj_t *last=sleep;
    while(lv_obj_get_parent(last)!=pane)last=lv_obj_get_parent(last);
    int y=lv_obj_get_style_y(last,0)+lv_obj_get_style_height(last,0)+6;
    key(pane,0,y,334,56,solis_tr("日期与时间 >","日期與時間 >","Date and time >"),
        PANEL,ACCENT,solis_clock_open,0);
#endif
}
/* 获取当前背光亮度设置(UI首帧后点亮用) */
uint8_t bg_selector_get_brightness(void)
{
    return current_brightness;
}

/* 模块初始化 */
void bg_selector_init(void)
{
    current_brightness = load_brightness();

    load_power_config();

    /* SW6306的寄存器配置I2C已由sw6306_init()完成,此处无需重复,
     * 仅在UI需要时访问I2C(如参数配置+状态查询) */
}

void bg_selector_set_main_screen_only(lv_obj_t *obj){
    s_main_screen=obj;
}
static bool changed(void);
static lv_obj_t *upgrade_status;
static lv_obj_t *dialog(void){
    prompt=sample_box(settings_scr,0,0,480,320,0,lv_color_black());
    lv_obj_set_style_bg_opa(prompt,LV_OPA_50,0);
    lv_obj_add_flag(prompt,LV_OBJ_FLAG_CLICKABLE);
    return sample_box(prompt,54,80,372,160,14,sol(PANEL));
}
static void dismiss(void){
    lv_obj_del(prompt);
    prompt=NULL;
    upgrade_status=NULL;
}
static void factory_bl_restart(void);
#include "developer_settings.inc"
static void close_dialog_cb(lv_event_t *e){
    (void)e;
    dismiss();
}

#include "bms_link.h"
#include "xt30_settings.inc"

/* ---------- 固件升级触发 ---------- */
restart_state_t solis_restart_state;
// V7 factory IAP recognises its erased flag sector. Keep this operation
// isolated from the Next BL journal and from the slot USB command handler.
static __attribute__((noinline)) void factory_bl_restart(void){
    const uint32_t flag=0x0839E000u;
    flash_unlock();
    bool ok=flash_sector_erase(flag)==FLASH_OPERATE_DONE;
    flash_lock();
#ifndef SOLIS_SIM
    ok=ok && *(volatile const uint32_t *)flag==UINT32_MAX;
#endif
    if(!ok){
        if(upgrade_status)lv_label_set_text(upgrade_status,
            solis_tr("原厂升级标记写入失败","原廠升級標記寫入失敗","Factory request failed"));
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
    NVIC_SystemReset();
}

#ifdef SOLIS_DEV_SLOT
bool solis_dev_ready;

// USB debug is the explicit opt-in. Keep the boot journal transaction mandatory.
void firmware_upgrade_trigger(void){
    if(solis_dev_ready && developer_request())
        NVIC_SystemReset();
}
#else
void firmware_upgrade_trigger(void){
    factory_bl_restart();
}
#endif

#if SOLIS_DEV_MODE
// A live, isolated sample lets the user tune their panel without changing
// the active theme, triggering a write, or recoloring the reference controls.
static lv_obj_t *tuning,*ramp[10],*example,*digits[5],*steps[2][7];
static solis_balance_t draft;


static lv_obj_t *tone_key(lv_obj_t *parent,int x,int y,int w,int h,const char *text,
                         const lv_font_t *font,lv_event_cb_t cb,int id){
    lv_obj_t *key=sample_box(parent,x,y,w,h,10,sol(SOFT));
    lv_obj_add_flag(key,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key,cb,LV_EVENT_CLICKED,(void*)(intptr_t)id);
    lv_obj_center(sample_text(key,text,font,sol(INK)));
    lv_obj_set_style_bg_color(key,sol(LINE),LV_STATE_PRESSED);
    return key;
}

static void tone_preview(void){
    static const uint8_t grays[]={0,24,48,76,104,136,168,200,232,255};
    for(int i=0;i<10;i++)
        lv_obj_set_style_bg_color(ramp[i],solis_gray(grays[i],draft),0);
    lv_obj_set_style_bg_color(example,solis_sample(PANEL,draft),0);
    const int roles[]={INK,AMBER,GREEN,DANGER,SUB};
    for(int i=0;i<5;i++)lv_obj_set_style_text_color(digits[i],solis_sample(roles[i],draft),0);
    for(int row=0;row<2;row++)for(int n=0;n<7;n++){
        bool on=(row?draft.green:draft.blue)==n;
        lv_obj_t *key=steps[row][n];
        lv_obj_set_style_bg_color(key,sol(on?ACTION:PANEL),0);
        lv_obj_set_style_border_width(key,on?2:0,0);
        lv_obj_set_style_border_color(key,sol(ACCENT),0);
        lv_obj_set_style_text_color(lv_obj_get_child(key,0),sol(on?WHITE:INK),0);
    }
}

static void tone_adjust(lv_event_t *e){
    int id=(intptr_t)lv_event_get_user_data(e);
    if(id==14)draft=solis_default_balance;
    else if(id==15)draft=(solis_balance_t){0,0};
    else if(id<7)draft.blue=id;
    else draft.green=id-7;
    tone_preview();
}

static void tone_back(lv_event_t *e){
    (void)e;
    lv_scr_load(settings_scr);
    lv_obj_del(tuning);
    tuning=NULL;
}

// Native, opaque patches. One draw pass instead of 63 retained objects.
static void photo_draw(lv_event_t *e){
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    for(int row=0;row<7;row++){
        int y=55+37*row;
        if(y>ctx->clip_area->y2 || y+34<ctx->clip_area->y1)continue;
        for(int col=0;col<9;col++){
            int x=24+50*col;
            lv_area_t rect={x,y,x+47,y+34};
            fill.bg_color.full=photo_chart[row][col];
            lv_draw_rect(ctx,&fill,&rect);
        }
    }
}

static void photo_open(lv_event_t *e){
    (void)e;
    if(tuning)return;
    lv_color_t label={.full=0xffff};
    tuning=sample_box(NULL,0,0,480,320,0,(lv_color_t){.full=0x4208});
    lv_obj_add_event_cb(tuning,photo_draw,LV_EVENT_DRAW_MAIN,NULL);
    solis_back(tuning,tone_back,0,0,46,44);
    lv_obj_t *back=lv_obj_get_child(tuning,0);
    lv_obj_set_style_line_color(lv_obj_get_child(back,0),label,0);
    lv_obj_align(sample_text(tuning,"SOLIS   /   RGB565   /   01",&lv_font_montserrat_16,label),
                 LV_ALIGN_TOP_MID,0,6);
    for(int i=0;i<16;i++){
        char id[2]={(char)(i<9?'1'+i:'A'+i-9),0};
        lv_obj_t *axis=sample_text(tuning,id,&lv_font_montserrat_14,label);
        int x=i<9?48+50*i:12, y=i<9?41:72+37*(i-9);
        lv_obj_align(axis,LV_ALIGN_CENTER,x-240,y-160);
    }
    lv_scr_load(tuning);
}

static void tone_save(lv_event_t *e){
    solis_balance_t old=solis_get_balance();
    tone_back(e);
    if(old.blue==draft.blue && old.green==draft.green)return;
    solis_set_balance(draft);
    rebuild(THEMES);
}

static void native_choose(lv_event_t *e){
    unsigned index=(uintptr_t)lv_event_get_user_data(e);
    tone_back(NULL);
    solis_set_surface(index);
    rebuild(THEMES);
}

static void tone_open(lv_event_t *e);
static void white_back(lv_event_t *e){
    tone_back(e);
    tone_open(e);
}
static void white_select(lv_event_t *e){
    unsigned index=(uintptr_t)lv_event_get_user_data(e);
    tone_back(NULL);
    solis_set_white(index);
    rebuild(THEMES);
}
static void white_open(lv_event_t *e){
    (void)e;
    tone_back(NULL);
    bool en=language_get()==LANG_EN;
    tuning=sample_box(NULL,0,0,480,320,0,sol(PAPER));
    solis_back(tuning,white_back,0,0,56,44);
    lv_obj_t *title=sample_text(tuning,en?"Card white":"卡片白色",en?&lv_font_montserrat_16:&picker_font,sol(INK));
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,10);
    for(unsigned i=0;i<SOLIS_WHITES;i++){
        lv_obj_t *tile=sample_box(tuning,8+(i%3)*156,48+(i/3)*132,152,126,10,solis_white_sample(i));
        lv_obj_add_flag(tile,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(tile,white_select,LV_EVENT_CLICKED,(void*)(uintptr_t)i);
        char name[18];
        snprintf(name,sizeof name,"%c   %04X",'A'+(int)i,(unsigned)solis_white_sample(i).full);
        lv_obj_align(sample_text(tile,name,&lv_font_montserrat_16,sol(SUB)),LV_ALIGN_TOP_LEFT,10,10);
        if(i==solis_white_index())
            lv_obj_align(sample_text(tile,LV_SYMBOL_OK,&lv_font_montserrat_16,sol(INK)),LV_ALIGN_TOP_RIGHT,-10,10);
        lv_obj_align(sample_text(tile,"65.0W",&lv_font_montserrat_24,sol(INK)),LV_ALIGN_BOTTOM_MID,0,-32);
        lv_obj_align(sample_text(tile,"INPUT",&lv_font_montserrat_16,sol(ACCENT)),LV_ALIGN_BOTTOM_MID,0,-8);
    }
    lv_scr_load(tuning);
}
static void native_picker(const lv_font_t *font,bool en){
    tuning=sample_box(NULL,0,0,480,320,0,sol(PANEL));
    solis_back(tuning,tone_back,0,0,56,44);
    lv_obj_t *title=sample_text(tuning,en?"Daylight  /  RGB565":"日光  /  RGB565",font,sol(INK));
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,10);
    if(solis_white_editable(solis_surface()))tone_key(tuning,376,3,96,41,en?"White":"白色",font,white_open,0);
    const char *names[]={en?"Original":"原色",en?"Vivid":"微彩",en?"Warm":"暖米",en?"Ivory":"柔白"};
    for(int i=0;i<SOLIS_SURFACES;i++){
        lv_obj_t *tile=sample_box(tuning,8,48+67*i,464,61,10,solis_native(i,PAPER));
        lv_obj_add_flag(tile,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(tile,native_choose,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        lv_obj_align(sample_text(tile,names[i],font,sol(INK)),LV_ALIGN_LEFT_MID,12,0);
        if(solis_surface()==(unsigned)i)
            lv_obj_align(sample_text(tile,LV_SYMBOL_OK,&lv_font_montserrat_16,sol(ACCENT)),LV_ALIGN_LEFT_MID,93,0);
        const lv_color_t values[]={solis_native(i,INK),solis_input_color(SOLIS_CLAY,i),solis_native(i,GREEN)};
        const char *text[]={"82%","65.0W","3.942V"};
        for(int j=0;j<3;j++){
            lv_obj_t *face=sample_box(tile,120+112*j,7,104,47,8,solis_native(i,j==0?WATER:j==1?PANEL:INSET));
            lv_obj_t *val=sample_text(face,text[j],&lv_font_montserrat_24,values[j]);
            lv_obj_center(val);
        }
    }
    lv_scr_load(tuning);
}

static void tone_open(lv_event_t *e){
    (void)e;
    if(tuning)return;
    bool en=language_get()==LANG_EN,tw=language_get()==LANG_ZH_TW;
    const lv_font_t *font=en?&lv_font_montserrat_16:&picker_font;
    if(solis_theme()==SOLIS_CLAY){native_picker(font,en);return;}
    draft=solis_get_balance();
    tuning=sample_box(NULL,0,0,480,320,0,sol(PAPER));
    solis_back(tuning,tone_back,0,0,56,44);
    lv_obj_t *title=sample_text(tuning,en?"Color balance":tw?"螢幕校色":"屏幕校色",font,sol(INK));
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,10);
    tone_key(tuning,384,3,88,40,en?"Default":tw?"默認":"默认",font,tone_adjust,14);
    for(int i=0;i<10;i++)ramp[i]=sample_box(tuning,10+46*i,51,46,35,0,sol(PANEL));
    example=sample_box(tuning,10,94,460,48,10,sol(PANEL));
    const char *values[]={"78%","65.0W","3.942V","3.938V","41 C"};
    const int x[]={43,144,246,336,420};
    for(int i=0;i<5;i++){
        digits[i]=sample_text(example,values[i],i<2?&lv_font_montserrat_24:&lv_font_montserrat_16,sol(INK));
        lv_obj_align(digits[i],LV_ALIGN_CENTER,x[i]-230,0);
    }
    for(int row=0;row<2;row++){
        int y=152+row*55;
        const char *name=en?(row?"Green -":"Blue -"):tw?(row?"減綠":"減藍"):(row?"减绿":"减蓝");
        lv_obj_t *label=sample_text(tuning,name,font,sol(INK));
        lv_obj_set_pos(label,en?9:20,y+12);
        for(int i=0;i<7;i++){
            char num[2]={(char)('0'+i),0};
            steps[row][i]=tone_key(tuning,80+i*57,y,50,46,num,&lv_font_montserrat_16,tone_adjust,row*7+i);
        }
    }
    tone_key(tuning,10,265,226,46,en?"No correction":tw?"無補償":"无补偿",font,tone_adjust,15);
    lv_obj_t *save=tone_key(tuning,244,265,226,46,lang_save(),font,tone_save,0);
    lv_obj_set_style_bg_color(save,sol(ACTION),0);
    lv_obj_set_style_text_color(lv_obj_get_child(save,0),sol(WHITE),0);
    tone_preview();
    lv_scr_load(tuning);
}

#endif

// Draw the available layouts directly into the current LVGL strip.
#ifdef SOLIS_PANEL
static int icon_x,icon_y;
#endif
static void mini_rect(lv_draw_ctx_t *ctx,int x,int y,int w,int h,int r,int role){
#ifdef SOLIS_PANEL
    x=icon_x+x*2/3;y=icon_y+y*2/3;
    w=LV_MAX(1,w*2/3);h=LV_MAX(1,h*2/3);r=r*2/3;
#endif
    lv_area_t a={x,y,x+w-1,y+h-1};
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius=r;d.bg_color=sol(role);
    lv_draw_rect(ctx,&d,&a);
}
#include "ui/classic/settings.inc"
#include "ui/apple/settings.inc"
#ifdef SOLIS_PANEL
#include "ui/meter/colors.inc"
#include "ui/meter/settings.inc"
#endif
static const settings_page *const menus[UI_STYLE_COUNT]={
#ifdef SOLIS_PANEL
    [UI_METER]=&meter_settings,
#endif
    [UI_CLASSIC]=&classic_settings, [UI_APPLE]=&apple_settings
};
static const settings_page *menu_layout(void){return menus[solis_style()];}
const ui_controls *solis_controls(void){return &menu_layout()->controls;}

static void style_preview(lv_event_t *e){
    int id=(intptr_t)lv_event_get_user_data(e);
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e),&a);
#ifdef SOLIS_PANEL
    int x=0,y=0;
    icon_x=a.x1+11;icon_y=a.y1+10;
#else
    int x=a.x1+13,y=a.y1+13;
#endif
    mini_rect(ctx,x,y,174,116,10,PAPER);
    mini_rect(ctx,x+4,y+4,68,70,6,PANEL);
    menus[id]->miniature(ctx,x,y);
    for(int i=0;i<3;i++)mini_rect(ctx,x+43,y+11+i*9,23-i*3,4,2,i?SUB:INK);
    mini_rect(ctx,x+8,y+40,60,30,4,INSET);
    for(int i=0;i<6;i++)mini_rect(ctx,x+13+i%2*28,y+45+i/2*8,21,3,1,SUB);
    mini_rect(ctx,x+75,y+55,74,19,5,PANEL);
    mini_rect(ctx,x+152,y+55,18,19,4,SOFT);
    for(int i=0;i<4;i++){
        int left=x+4+42*i;
        mini_rect(ctx,left+6,y+83,13,4,2,i==1?AMBER:GREEN);
        mini_rect(ctx,left+6,y+92,28,6,2,INK);
        mini_rect(ctx,left+6,y+103,24,3,1,LINE);
    }
}
static void choose_style(lv_event_t *e){
    ui_style_id id=(intptr_t)lv_event_get_user_data(e);
    if(id==solis_style())return;
    solis_set_style(id);
    rebuild(STYLES);
}
static void styles_page(void){
    for(int i=0;i<UI_STYLE_COUNT;i++){
        bool on=solis_style()==i;
#ifdef SOLIS_PANEL
        lv_obj_t *tile=sample_box(pane,0,2+102*i,334,96,13,sol(PANEL));
#else
        lv_obj_t *tile=sample_box(pane,0,2+152*i,334,142,18,sol(PANEL));
#endif
        lv_obj_add_flag(tile,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(tile,sol(SOFT),LV_STATE_PRESSED);
        lv_obj_add_event_cb(tile,style_preview,LV_EVENT_DRAW_MAIN,(void*)(intptr_t)i);
        lv_obj_add_event_cb(tile,choose_style,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        const char *label=i?solis_tr("苹果风格","蘋果風格","Apple"):solis_tr("经典","經典","Classic");
#ifdef SOLIS_PANEL
        if(i==UI_METER)label=solis_tr("仪表盘","儀表板","Meter");
#endif
        lv_obj_t *name=caption(tile,label,0,0,on?ACCENT:INK);
#ifdef SOLIS_PANEL
        const char *terms[]={solis_tr("多色主题","多色主題","Color themes"),
            solis_tr("水波电量","水波電量","Liquid gauge"),solis_tr("独立端口卡片","獨立連接埠卡片","Port cards")};
        lv_obj_set_style_text_font(name,&meter_20,0);
        lv_obj_set_pos(name,144,20);
        lv_obj_set_pos(sample_text(tile,terms[i],&meter_14,sol(SUB)),144,55);
#else
        lv_obj_align(name,LV_ALIGN_CENTER,88,0);
#endif
        if(on){
            lv_obj_set_style_border_width(tile,2,0);
            lv_obj_set_style_border_color(tile,sol(ACCENT),0);
            lv_obj_t *check=sample_text(tile,LV_SYMBOL_OK,&lv_font_montserrat_16,sol(ACCENT));
            lv_obj_align(check,LV_ALIGN_TOP_RIGHT,-12,12);
        }
    }
}
static void choose_language(lv_event_t *e){
    language_t lang=(language_t)(intptr_t)lv_event_get_user_data(e);
    if(lang==language_get())return;
    language_set(lang);
    extern void refresh_label_vin_tishi_lang(void);
    refresh_label_vin_tishi_lang();
    rebuild(LANGUAGE);
}
static void language_page(void){
    const language_t ids[]={LANG_ZH,LANG_ZH_TW,LANG_EN};
    const char *names[]={"简体中文","繁體中文","English"};
    for(int i=0;i<3;i++){
        lv_obj_t *row=key(pane,0,i*70,334,60,names[i],PANEL,INK,choose_language,ids[i]);
        lv_obj_t *name=lv_obj_get_child(row,0);
        lv_obj_set_style_text_font(name,i==2?&lv_font_montserrat_16:&picker_font,0);
        lv_obj_align(name,LV_ALIGN_LEFT_MID,14,0);
        if(language_get()==ids[i])
            lv_obj_align(sample_text(row,LV_SYMBOL_OK,&lv_font_montserrat_16,sol(ACCENT)),LV_ALIGN_RIGHT_MID,-15,0);
    }
}

/* Snapshot actual controls after loading, including any clamped values. */
typedef struct { int field[6]; } values_t;
static values_t initial;
static values_t values(void){
    switch(page){
    case GENERAL:return (values_t){{current_brightness,lv_dropdown_get_selected(led_mode_dd),
        lv_dropdown_get_selected(time_screen_dd),lv_dropdown_get_selected(time_sleep_dd),g_fan_on_temp}};
    case POWER:return (values_t){{lv_dropdown_get_selected(power_type_dd),lv_dropdown_get_selected(batt_type_dd),
        lv_dropdown_get_selected(cell_count_dd),lv_slider_get_value(batt_cap_slider),lv_dropdown_get_selected(life_uv_dd),
        lv_dropdown_get_selected(liion_uv_dd)}};
    case ADVANCED:return (values_t){{xt30_draft}};
    default:return (values_t){{0}};
    }
}
static bool changed(void){
    values_t v=values();
    return memcmp(v.field,initial.field,sizeof(v.field))!=0;
}
static void leave_page(void){
    if(page==GENERAL && current_brightness!=initial.field[0]){
        current_brightness=load_brightness();
        TMR1_SetCh1Duty(current_brightness);
    }
    if(page==BMS_PAGE)solis_bq_leave();
#ifdef SOLIS_PANEL
    if(page==POWER)close_capacity(NULL);
#endif
}
static void edit_cb(lv_event_t *e){
    (void)e;
    if(changed())lv_obj_clear_state(save_key,LV_STATE_DISABLED);
    else lv_obj_add_state(save_key,LV_STATE_DISABLED);
}
static void save_cb(lv_event_t *e){
    (void)e;
    if(!changed())return;
#ifdef SOLIS_PANEL
    if(page==POWER && review_pack())return;
#endif
    if(page==POWER)power_type_save_cb(NULL);
    if(page==GENERAL)general_save();
    if(page==ADVANCED){
        if(g_vc_state.recording)return;
        xt30_set_internal(xt30_draft);
#if BMS_LINK
        xt_totals totals;
        if(!xt30_draft && xt_counter_read(&totals)==XT_READY && totals.enabled)
            xt_counter_change(false,false);
        counter_labels(NULL);
#endif
        sys_config_save();
    }
    initial=values();
    edit_cb(e);
}
static void cancel_cb(lv_event_t *e){
    (void)e;
    show_page(page);
}
static void show_page(page_t next){
    leave_page();
    lv_obj_clean(pane);
    lv_obj_clean(actions);
    page=next;
    for(int i=0;i<PAGE_COUNT;i++){
        lv_obj_set_style_bg_color(nav[i],sol(i==page?ACTION:PANEL),0);
        lv_obj_set_style_text_color(lv_obj_get_child(nav[i],0),sol(i==page?WHITE:INK),0);
    }
    bool edit=page==POWER || page==GENERAL || page==ADVANCED;
    lv_obj_set_height(pane,edit?254:304);
    if(edit){
        lv_obj_clear_flag(actions,LV_OBJ_FLAG_HIDDEN);
        key(actions,0,0,132,44,lang_cancel(),PANEL,INK,cancel_cb,0);
        save_key=key(actions,138,0,196,44,lang_save(),ACTION,WHITE,save_cb,0);
        lv_obj_set_style_bg_color(save_key,sol(SOFT),LV_STATE_DISABLED);
        lv_obj_set_style_text_color(save_key,sol(SUB),LV_STATE_DISABLED);
        lv_obj_remove_local_style_prop(lv_obj_get_child(save_key,0),LV_STYLE_TEXT_COLOR,0);
        lv_obj_set_style_text_color(save_key,sol(WHITE),0);
        lv_obj_add_state(save_key,LV_STATE_DISABLED);
    }else lv_obj_add_flag(actions,LV_OBJ_FLAG_HIDDEN);
    switch(page){
    case GENERAL:general_page();break;
    case POWER:power_page();break;
    case THEMES:menu_layout()->colors();break;
    case STYLES:styles_page();break;
    case BMS_PAGE:solis_bq_mount(pane);break;
    case ADVANCED:advanced_page();break;
    case DEVELOPER:developer_page();break;
    case LANGUAGE:language_page();break;
    default:break;
    }
    initial=values();
    lv_obj_update_layout(settings_scr);
    lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
    lv_obj_scroll_to_view(nav[page],LV_ANIM_OFF);
}
static void navigate(page_t next){
    if(next==PAGE_COUNT)bg_selector_close_menu();
    else show_page(next);
}
static void answer_cb(lv_event_t *e){
    int next=(intptr_t)lv_event_get_user_data(e);
    dismiss();
    if(next>=0)navigate((page_t)next);
}
static void request_page(page_t next){
    if(next==page || prompt)return;
    if(!changed()){navigate(next);return;}
    lv_obj_t *box=dialog();
    lv_obj_t *title=caption(box,solis_tr("放弃修改？","捨棄變更？","Discard changes?"),0,0,INK);
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,39);
    key(box,12,100,171,46,solis_tr("继续编辑","繼續編輯","Keep editing"),SOFT,INK,answer_cb,-1);
    key(box,189,100,171,46,solis_tr("放弃","捨棄","Discard"),WARN,WHITE,answer_cb,next);
}
static void select_cb(lv_event_t *e){
    request_page((page_t)(intptr_t)lv_event_get_user_data(e));
}
static void back_cb(lv_event_t *e){
    (void)e;
    request_page(PAGE_COUNT);
}
static void open_settings(page_t first){
    const char *items[]={solis_tr("通用","通用","General"),solis_tr("配色","配色","Colors"),
        solis_tr("界面样式","介面樣式","Style"),
        solis_tr("电源","電源","Power"),solis_tr("保护板","保護板","BMS"),
        solis_tr("高级","進階","Advanced"),solis_tr("语言","語言","Language"),
        menu_layout()->compact_title?solis_tr("开发者","開發者","Developer"):solis_tr("开发者选项","開發者選項","Developer")};
    _Static_assert(sizeof items/sizeof items[0]==PAGE_COUNT,"Missing settings entry");
    if(meter_style()){
        items[POWER]=solis_tr("电池与电源","電池與電源","Battery");
        items[THEMES]=solis_tr("深浅模式","深淺模式","Light / Dark");
        items[ADVANCED]=solis_tr("高级","進階","Advanced");
    }
    settings_scr=sample_box(NULL,0,0,480,320,0,sol(PAPER));
    lv_obj_t *side=sample_box(settings_scr,6,6,122,308,12,sol(PANEL));
    solis_back(side,back_cb,0,0,42,44);
    lv_obj_align(caption(side,solis_tr("设置","設定","Settings"),0,0,INK),LV_ALIGN_TOP_MID,17,10);
    sample_box(side,10,46,102,1,0,sol(LINE));
    rail=scroll_area(side,5,51,115,252,PANEL);
    // A fixed touch pitch keeps the rail independent of the number of pages.
    const int row=50;
    for(int i=0;i<PAGE_COUNT;i++){
        const page_t order[]={GENERAL,POWER,BMS_PAGE,ADVANCED,THEMES,STYLES,LANGUAGE,DEVELOPER};
        page_t item=meter_style()?order[i]:i;
        int slot=i;
#ifdef SOLIS_PANEL
        if(i==3)key(rail,0,slot*row+2,110,row-4,solis_tr("用电记录","用電記錄","Activity"),
                    PANEL,ACCENT,solis_energy_log,0);
        slot+=i>=3;
#endif
        nav[item]=key(rail,0,slot*row+2,110,row-4,items[item],PANEL,INK,select_cb,item);
    }
    pane=scroll_area(settings_scr,136,8,340,304,PAPER);
    actions=sample_box(settings_scr,136,268,334,44,0,sol(PAPER));
    lv_scr_load(settings_scr);
    show_page(first);
}
void bg_selector_open_menu(void){
    if(!settings_scr)open_settings(GENERAL);
}
void bg_selector_close_menu(void){
    if(!settings_scr)return;
    lv_scr_load(s_main_screen);
    leave_page();
    lv_obj_del(settings_scr);
    settings_scr=NULL;
    prompt=NULL;
    page=PAGE_COUNT;
}
static void rebuild(page_t next){
    bg_selector_close_menu();
    open_settings(next);
}
void bg_selector_back_to_main(void){
    if(s_main_screen)lv_scr_load(s_main_screen);
}
void bg_selector_back_to_settings(void){
    bg_selector_open_menu();
    lv_scr_load(settings_scr);
    if(page==BMS_PAGE)show_page(GENERAL);
}
void solis_bq_page(void){
    if(!settings_scr)open_settings(BMS_PAGE);
    else request_page(BMS_PAGE);
}
#ifdef SOLIS_SIM
#include <assert.h>
static void tap_at(int x,int y){
    lv_obj_update_layout(lv_scr_act());
    lv_point_t point={x,y};
    lv_obj_t *o=lv_indev_search_obj(lv_scr_act(),&point);
    if(!o)abort();
    lv_event_send(o,LV_EVENT_CLICKED,NULL);
}
static void nav_tap(page_t index){
    lv_obj_scroll_to_view(nav[index],LV_ANIM_OFF);
    lv_obj_update_layout(settings_scr);
    lv_area_t r;
    lv_obj_get_coords(nav[index],&r);
    tap_at((r.x1+r.x2)/2,(r.y1+r.y2)/2);
    if(page!=index && !prompt)abort();
}
static void tap_developer(int x,int content_y){
    lv_obj_scroll_to_y(pane,content_y>304?lv_obj_get_scroll_y(pane)+lv_obj_get_scroll_bottom(pane):0,LV_ANIM_OFF);
    tap_at(x,8+content_y-lv_obj_get_scroll_y(pane));
}
static void check_developer(void){
    extern unsigned sim_resets,sim_requests,sim_factory_erases;
    unsigned erases=sim_factory_erases;
    extern bool sim_request_ok;
    unsigned resets=sim_resets, requests=sim_requests, saves=sim_config_saves;
    nav_tap(DEVELOPER);
    snap("developer-off");
    lv_obj_t *sw=lv_obj_get_child(lv_obj_get_child(pane,0),2);
    if(lv_obj_has_state(sw,LV_STATE_CHECKED))abort();
    lv_obj_add_state(sw,LV_STATE_CHECKED);
    lv_event_send(sw,LV_EVENT_VALUE_CHANGED,NULL);
    lv_event_send(sw,LV_EVENT_VALUE_CHANGED,NULL);
    if(sim_config_saves!=saves+1 || !usb_upgrade_enabled(g_sys_config.reserved_bri[0]))abort();
    nav_tap(ADVANCED);nav_tap(DEVELOPER);
    snap("developer");snap("usb");
    lv_obj_scroll_to_y(pane,lv_obj_get_scroll_bottom(pane),LV_ANIM_OFF);
    snap("developer-more");
    lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
    sw=lv_obj_get_child(lv_obj_get_child(pane,0),2);
    if(!lv_obj_has_state(sw,LV_STATE_CHECKED))abort();
    lv_obj_clear_state(sw,LV_STATE_CHECKED);
    lv_event_send(sw,LV_EVENT_VALUE_CHANGED,NULL);
    solis_balance_t b=solis_get_balance();
    if(sim_config_saves!=saves+2 || g_sys_config.reserved_bri[0]!=display_slot(b.blue,b.green,false))abort();

    tap_developer(420,337);
    if(!prompt || upgrade_status)abort();
    snap("about");
    tap_at(240,206);
    if(prompt || page!=DEVELOPER || sim_config_saves!=saves+2)abort();
#ifdef SOLIS_DEV_SLOT
    solis_dev_ready=true;
    extern unsigned sim_switches;
    unsigned switches=sim_switches;
    solis_restart_state=REBOOT_IDLE;
    tap_developer(SOLIS_DEV_SLOT?390:215,113);
    if(prompt)abort();
    tap_developer(SOLIS_DEV_SLOT?215:390,113);
    if(!prompt)abort();
    snap("slot-switch");tap_at(140,202);
    if(prompt || sim_switches!=switches || sim_resets!=resets)abort();
    tap_developer(SOLIS_DEV_SLOT?215:390,113);
    solis_restart_state=REBOOT_PENDING;
    solis_dev_ready=false;
    sim_request_ok=false;tap_at(320,202);
    if(sim_switches!=switches+1 || sim_resets!=resets)abort();
    sim_request_ok=true;tap_at(320,202);
    if(sim_switches!=switches+2 || sim_resets!=resets+1 ||
       sim_requests!=requests || sim_factory_erases!=erases)abort();
    resets=sim_resets;
    dismiss();
    const int restart_y=337;
#else
    const int restart_y=113;
    // A standalone build never owns the off-chip slot journal or another
    // firmware's backup word. Do not overwrite an unknown retention value.
    ertc_bpr_data_write(ERTC_DT20,1234);
    mark_next_request();
    consume_next_request();
    if(ertc_bpr_data_read(ERTC_DT20)!=1234)abort();
    ertc_bpr_data_write(ERTC_DT20,0);
#endif
    solis_restart_state=REBOOT_IDLE;
    tap_developer(195,restart_y);if(!prompt)abort();
    snap("restart");tap_at(140,202);
    tap_developer(420,185);if(!prompt)abort();
    snap("upgrade");tap_at(140,202);
    if(prompt || sim_requests!=requests || sim_resets!=resets)abort();
    bool previous_internal=xt30_internal();
    xt30_set_internal(true);
    tap_developer(195,restart_y);solis_restart_state=REBOOT_XT30;tap_at(320,202);
    if(sim_resets!=resets+1 || sim_requests!=requests)abort();
    dismiss();
    tap_developer(310,185);
    solis_restart_state=REBOOT_XT30;
#ifdef SOLIS_DEV_SLOT
    // Exercise the final reboot path independently of the USB readiness check.
    solis_dev_ready=true;
    xt30_set_internal(false);
    for(unsigned state=REBOOT_PENDING;state<=REBOOT_XT30;state++){
        unsigned before=sim_requests;
        solis_restart_state=(restart_state_t)state;
        firmware_upgrade_trigger();
        if(sim_requests!=before+1 || sim_resets!=resets+2)abort();
        ++requests;++resets;
    }
    solis_restart_state=REBOOT_IDLE;
    solis_dev_ready=false;
    firmware_upgrade_trigger();
    if(sim_requests!=requests || sim_resets!=resets+1)abort();
    solis_restart_state=REBOOT_XT30;
    xt30_set_internal(false);
    sim_request_ok=false;tap_at(320,202);
    if(sim_requests!=requests+1 || sim_resets!=resets+1)abort();
    sim_request_ok=true;tap_at(320,202);
    if(sim_requests!=requests+2 || sim_resets!=resets+2)abort();
#else
    if(ertc_bpr_data_read(ERTC_DT20))abort();
    tap_at(320,202);
    if(sim_requests!=requests || sim_resets!=resets+2 ||
       ertc_bpr_data_read(ERTC_DT20)!=SOLIS_NEXT_MARK)abort();
    consume_next_request();
    consume_next_request();
    if(ertc_bpr_data_read(ERTC_DT20) || sim_resets!=resets+2)abort();
#endif
    if(sim_factory_erases!=erases)abort();
    dismiss();

    // Only an explicit, confirmed factory action may erase the IAP marker.
    extern bool sim_erase_ok;
    unsigned before_factory=sim_requests;
    tap_developer(300,265);if(!prompt)abort();
    snap("factory");tap_at(140,202);
    if(prompt || sim_factory_erases!=erases || sim_resets!=resets+2)abort();
    tap_developer(420,265);solis_restart_state=REBOOT_MPPT;
    sim_erase_ok=false;tap_at(320,202);
    if(sim_factory_erases!=erases+1 || sim_resets!=resets+2)abort();
    tap_at(140,202);sim_erase_ok=true;
    solis_restart_state=REBOOT_XT30;tap_developer(300,265);tap_at(320,202);
    if(sim_factory_erases!=erases+2 || sim_resets!=resets+3 || sim_requests!=before_factory)abort();
#ifndef SOLIS_DEV_SLOT
    if(ertc_bpr_data_read(ERTC_DT20))abort();
#endif
    dismiss();
#ifdef SOLIS_DEV_SLOT
    // The same USB request that external XT30 blocks is allowed for the pack.
    solis_dev_ready=true;
    firmware_upgrade_trigger();
    if(sim_requests!=before_factory+1 || sim_resets!=resets+4)abort();
#endif
    xt30_set_internal(previous_internal);
    solis_restart_state=REBOOT_IDLE;
}
// Deliver pointer events through LVGL's real scroll arbitration. In particular
// a vertical swipe starting on a menu button must not activate that page.
static lv_indev_data_t swipe_point;
static void swipe_read(lv_indev_drv_t *drv,lv_indev_data_t *data){
    (void)drv;
    *data=swipe_point;
}
static void swipe_up(int x,int y){
    lv_indev_drv_t drv;
    lv_indev_drv_init(&drv);
    drv.type=LV_INDEV_TYPE_POINTER;
    drv.read_cb=swipe_read;
    lv_indev_t *input=lv_indev_drv_register(&drv);
    for(int i=0;i<=20;i++){
        swipe_point.point=(lv_point_t){x,y-12*LV_MIN(i,17)};
        swipe_point.state=i<20?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
        lv_tick_inc(15);
        lv_indev_read_timer_cb(drv.read_timer);
    }
    lv_indev_delete(input);
}
static void check_scrolling(const char *frame){
    unsigned saves=sim_config_saves;
    lv_obj_update_layout(settings_scr);
    if(solis_style()==UI_APPLE){
        for(int i=0;i<PAGE_COUNT;i++){
            lv_obj_t *label=lv_obj_get_child(nav[i],0);
            assert(lv_obj_get_child_cnt(nav[i])==1);
            int margin=lv_obj_get_width(nav[i])-lv_obj_get_width(label);
            assert(margin>=16 && abs(2*lv_obj_get_x(label)-margin)<=1);
        }
    }
    assert(lv_obj_get_scroll_bottom(rail)>100 && lv_obj_get_scroll_bottom(pane)>90);
    swipe_up(58,233);
    assert(page==GENERAL && lv_obj_get_scroll_y(rail)>90 && !lv_obj_get_scroll_y(pane));
    int left=lv_obj_get_scroll_y(rail);
    swipe_up(160,219);
    assert(page==GENERAL && lv_obj_get_scroll_y(pane)>90 && lv_obj_get_scroll_y(rail)==left);
#ifdef SOLIS_PANEL
    if(lv_obj_get_scroll_bottom(pane)>0)swipe_up(160,219);
    assert(lv_obj_get_scroll_y(rail)==left);
    lv_obj_t *date=lv_obj_get_child(pane,-1);
    lv_obj_update_layout(settings_scr);
    lv_area_t last_row, date_box, bounds;
    lv_obj_get_coords(lv_obj_get_child(pane,-2),&last_row);
    lv_obj_get_coords(date,&date_box);
    lv_obj_get_coords(pane,&bounds);
    assert(date_box.y1>last_row.y2 && date_box.y2<=bounds.y2 && date_box.y1>=bounds.y1);
#endif
    assert(!changed() && saves==sim_config_saves);
    assert(lv_obj_get_scroll_bottom(pane)<=0 && lv_obj_get_scroll_bottom(rail)<=0);
    lv_obj_update_layout(settings_scr);
    assert(lv_indev_search_obj(settings_scr,&(lv_point_t){188,290})==lv_obj_get_child(actions,0));
    snap(frame);
    lv_obj_scroll_to_y(rail,0,LV_ANIM_OFF);
    lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
}
void check_styles(void){
    verify_pack_power();
    unsigned saves=sim_config_saves;
    uint8_t palette=g_sys_config.reserved_future[16];
    bg_selector_open_menu();
    nav_tap(STYLES);
    snap("classic-styles");
    tap_at(218,71);
    assert(solis_style()==UI_CLASSIC && sim_config_saves==saves);
    tap_at(218,185);
    assert(page==STYLES && solis_style()==UI_APPLE && sim_config_saves==saves+1);
    check_theme_config();
    snap("styles");
    nav_tap(GENERAL);snap("apple-settings");
    check_scrolling("apple-scrolled");
    nav_tap(THEMES);snap("apple-colors");
    bg_selector_close_menu();
    snap("apple-home");verify_pack_power();
    bg_selector_open_menu();nav_tap(THEMES);
    tap_at(285,217);
    assert(solis_night() && sim_config_saves==saves+2);
    snap("apple-night-colors");
    nav_tap(GENERAL);snap("apple-night-settings");
    check_scrolling("apple-night-scrolled");
    nav_tap(STYLES);snap("apple-night-styles");
    bg_selector_close_menu();snap("apple-night");
    bg_selector_open_menu();nav_tap(STYLES);tap_at(218,71);
    assert(solis_style()==UI_CLASSIC && g_sys_config.reserved_future[16]==palette);
    tap_at(218,185);assert(solis_night());
    nav_tap(THEMES);tap_at(285,217);
    assert(sim_config_saves==saves+4);
    tap_at(285,70);assert(!solis_night());
    bg_selector_close_menu();
    verify_ports(7);tap_cell_strip();
    check_apple_ports();
    bg_selector_open_menu();
    nav_tap(STYLES);tap_at(380,71);
    assert(solis_style()==UI_CLASSIC && sim_config_saves==saves+6);
    assert(g_sys_config.reserved_future[16]==palette);
    check_theme_config();
    bg_selector_close_menu();
    verify_ports(7);
}
void next_theme(void){
    unsigned saves=sim_config_saves;
    solis_theme_t before=solis_theme(),next=(before+1)%SOLIS_THEMES;
    bg_selector_open_menu();
    nav_tap(THEMES);
    if(page!=THEMES)abort();
    snap("themes");
#if SOLIS_DEV_MODE
    lv_obj_scroll_to_y(pane,lv_obj_get_scroll_y(pane)+lv_obj_get_scroll_bottom(pane),LV_ANIM_OFF);
    snap("themes-more");
    lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
    tap_at(205,23);
    if(!tuning || lv_scr_act()!=tuning)abort();
    snap("photo");
    tap_at(22,21);
    if(tuning || lv_scr_act()!=settings_scr || sim_config_saves!=saves)abort();
    tap_at(420,22);
    if(!tuning || lv_scr_act()!=tuning)abort();
    snap("balance_color");
    if(before==SOLIS_CLAY){
        tap_at(421,24);snap("whites");tap_at(22,21);
        if(sim_config_saves!=saves || !tuning)abort();
        for(unsigned i=1;i<=SOLIS_WHITES;i++){
            unsigned v=i%SOLIS_WHITES;
            tap_at(421,24);
            tap_at(78+(v%3)*156,108+(v/3)*132);
            if(solis_white_index()!=v || sol(PANEL).full!=solis_white_sample(v).full ||
               sim_config_saves!=saves+i || lv_scr_act()!=settings_scr)abort();
            check_theme_config();
            tap_at(421,24);
        }
        saves=sim_config_saves;
        tap_at(24,21);
        if(tuning || sim_config_saves!=saves)abort();
        for(int i=0;i<SOLIS_SURFACES;i++){
            unsigned v=(int[]){SOLIS_ORIGINAL,SOLIS_WARM,SOLIS_IVORY,SOLIS_VIVID}[i];
            tap_at(420,22);
            tap_at(230,78+67*v);
            if(solis_surface()!=v || sim_config_saves!=saves+i+1)abort();
        }
    }else{
        tap_at(100,286); // cancel unsaved changes
        tap_at(24,21);
        if(tuning || lv_scr_act()!=settings_scr || sim_config_saves!=saves)abort();
        tap_at(420,22);
        tap_at(352,290); // unchanged
        if(sim_config_saves!=saves)abort();
        tap_at(420,22);
        tap_at(105+57*2,172);
        tap_at(105+57*5,224);
        tap_at(352,290);
        solis_balance_t b=solis_get_balance();
        if(b.blue!=2 || b.green!=5 || g_sys_config.reserved_bri[0]!=0x95 || sim_config_saves!=saves+1)abort();
        tap_at(420,22);
        tap_at(420,22); // reset to default
        tap_at(352,290);
        if(sim_config_saves!=saves+2 || g_sys_config.reserved_bri[0]!=0xa3)abort();
    }
#else
    if(lv_obj_get_child_cnt(pane)!=SOLIS_THEMES)abort();
#endif
    saves=sim_config_saves;
    int offset=lv_obj_get_child_cnt(pane)-SOLIS_THEMES;
    lv_event_send(lv_obj_get_child(pane,offset+before),LV_EVENT_CLICKED,NULL);
    if(sim_config_saves!=saves)abort();
    lv_event_send(lv_obj_get_child(pane,offset+next),LV_EVENT_CLICKED,NULL);
    if(lv_scr_act()!=settings_scr || solis_theme()!=next || page!=THEMES)abort();
    if(sim_config_saves!=saves+1)abort();
    check_theme_config();
    bg_selector_close_menu();
}
#ifdef SOLIS_PANEL
#include "../sim/settings_panel_test.inc"
#endif
void check_settings(void){
    bg_selector_open_menu();
    snap("settings");snap("light");
    check_scrolling("settings-scrolled");
    unsigned saves=sim_config_saves;
    lv_obj_t *light=lv_obj_get_child(lv_obj_get_child(pane,0),2);
    lv_slider_set_value(light,34,LV_ANIM_OFF);
    lv_event_send(light,LV_EVENT_VALUE_CHANGED,NULL);
    tap_at(24,24);
    if(!prompt || current_brightness!=34)abort();
    tap_at(118,204);tap_at(192,290);
    if(current_brightness!=load_brightness() || sim_config_saves!=saves)abort();
    nav_tap(POWER);
    if(page!=POWER || lv_obj_get_scroll_bottom(pane)<=0)abort();
    snap("power");
    int cap=lv_slider_get_value(batt_cap_slider);
    lv_obj_scroll_to_view(lv_obj_get_parent(batt_cap_slider),LV_ANIM_OFF);
    tap_at(438,228);
    if(!changed() || lv_slider_get_value(batt_cap_slider)!=cap+1)abort();
    nav_tap(ADVANCED);
    if(!prompt)abort();
    tap_at(322,194);
    if(page!=ADVANCED || sim_config_saves!=saves)abort();
    nav_tap(POWER);
    if(lv_slider_get_value(batt_cap_slider)!=cap)abort();
    lv_dropdown_open(batt_type_dd);
    snap("chemistry");
    lv_dropdown_close(batt_type_dd);
    lv_obj_scroll_to_view(lv_obj_get_parent(batt_cap_slider),LV_ANIM_OFF);
    tap_at(438,228);tap_at(350,290);
    saves++;
    if(changed() || g_sys_config.battery_capacity_ah!=cap+1 || sim_config_saves!=saves)abort();
    tap_at(161,228);tap_at(350,290);
    saves++;
    if(changed() || g_sys_config.battery_capacity_ah!=cap || sim_config_saves!=saves)abort();
    lv_obj_scroll_to_y(pane,lv_obj_get_scroll_y(pane)+lv_obj_get_scroll_bottom(pane),LV_ANIM_OFF);
    snap("voltage");
    nav_tap(ADVANCED);
    if(page!=ADVANCED || lv_obj_get_scroll_y(pane))abort();
    snap("advanced");
#if BMS_LINK
    if(bt_sharing())abort();
    lv_obj_scroll_to_view(lv_obj_get_parent(share_button),LV_ANIM_OFF);
    tap_at(393,232);snap("phone-share");solis_test_answer(false);
    if(bt_sharing())abort();
    lv_obj_scroll_to_view(lv_obj_get_parent(share_button),LV_ANIM_OFF);
    tap_at(393,232);solis_test_answer(true);snap("phone-active");
    if(!bt_sharing() || changed())abort();
    tap_at(393,232);
    lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
    if(bt_sharing() || changed() || sim_config_saves!=saves+2)abort();
    saves+=2;
#endif
    if(xt30_internal())abort();
    tap_at(370,75);snap("internal");
    if(xt30_internal() || !xt30_draft)abort();
    if(!changed() || lv_obj_has_state(save_key,LV_STATE_DISABLED))abort();
    nav_tap(DEVELOPER);
    if(!prompt || page!=ADVANCED)abort();
    snap("discard");tap_at(120,194);
    if(prompt || !changed())abort();
    tap_at(196,290);
    if(changed() || xt30_draft || sim_config_saves!=saves)abort();
    uint8_t saved_theme=g_sys_config.reserved_future[16];
    tap_at(370,75);tap_at(350,290);saves++;
    if(!xt30_internal() || changed() || g_sys_config.reserved_future[16]!=saved_theme)abort();
    nav_tap(GENERAL);nav_tap(ADVANCED);
    if(!xt30_draft)abort();
#if BMS_LINK
    xt_counter_poll(1000);counter_labels(NULL);
    tap_at(402,168);
    xt_totals check;
    assert(xt_counter_read(&check)==XT_READY && check.enabled);
    for(unsigned t=0;t<=3600;t++)xt_counter_sample(1000+t*1000,true,15000000,1000000);
    for(unsigned t=3600;t<=7200;t++)xt_counter_sample(1000+t*1000,true,15000000,-40000);
    xt_counter_read(&check);
    assert(check.in_ua_ms==3600000000000ull && check.out_ua_ms==144000000000ull);
    assert(check.in_uw_ms==54000000000000ull && check.out_uw_ms==2160000000000ull);
    counter_labels(NULL);
    lv_obj_scroll_to_y(pane,116,LV_ANIM_OFF);
    assert(!strcmp(lv_label_get_text(counter_data[2]),"+960.0 mAh   +14.40 Wh"));
    snap("xt30-integral");
    lv_obj_scroll_to_y(pane,0,LV_ANIM_OFF);
    tap_at(402,168);
    assert(xt_counter_read(&check)==XT_READY && !check.enabled);
    counter_reset();
#endif
    tap_at(210,75);tap_at(350,290);saves++;
    if(xt30_internal() || sim_config_saves!=saves)abort();
    g_vc_state.recording=true;
    show_page(ADVANCED);
    if(!lv_obj_has_state(roles[1],LV_STATE_DISABLED))abort();
    g_vc_state.recording=false;
    nav_tap(GENERAL);
    if(lv_obj_get_scroll_bottom(pane)<=0)abort();
    int temp=g_fan_on_temp;
    for(int i=0;i<=11;i++){
        lv_slider_set_value(fan_slider,i,LV_ANIM_OFF);
        lv_event_send(fan_slider,LV_EVENT_VALUE_CHANGED,NULL);
        if(g_fan_on_temp!=35+5*i || g_sys_config.fan_on_temp!=temp)abort();
    }
    tap_at(196,290);
    if(changed() || g_fan_on_temp!=temp || sim_config_saves!=saves)abort();
    g_sys_config.fan_on_temp=43;
    show_page(GENERAL);
    lv_dropdown_set_selected(led_mode_dd,1);lv_event_send(led_mode_dd,LV_EVENT_VALUE_CHANGED,NULL);
    tap_at(350,290);saves++;
    if(g_sys_config.fan_on_temp!=43)abort();
    lv_dropdown_set_selected(led_mode_dd,0);
    lv_slider_set_value(fan_slider,(temp-35)/5,LV_ANIM_OFF);
    lv_event_send(fan_slider,LV_EVENT_VALUE_CHANGED,NULL);
    tap_at(350,290);saves++;
    if(g_sys_config.fan_on_temp!=temp || !g_sys_config.fan_enable || sim_config_saves!=saves)abort();
    check_developer();
    nav_tap(BMS_PAGE);
    if(page!=BMS_PAGE)abort();
    check_bq();
    if(lv_scr_act()!=settings_scr || page!=BMS_PAGE)abort();
    lv_obj_scroll_to_y(rail,lv_obj_get_scroll_bottom(rail),LV_ANIM_OFF);
    nav_tap(LANGUAGE);
    if(page!=LANGUAGE)abort();
    snap("language");
    if(solis_theme()==SOLIS_CLAY){
        tap_at(200,174);
        if(language_get()!=LANG_EN)abort();
        nav_tap(GENERAL);snap("display-en");
        nav_tap(ADVANCED);tap_at(370,75);snap("internal-en");tap_at(196,290);
        nav_tap(POWER);snap("power-en");
        nav_tap(DEVELOPER);snap("developer-en");
        tap_developer(300,185);snap("upgrade-en");tap_at(140,202);
        tap_developer(300,265);snap("factory-en");tap_at(140,202);
        tap_developer(300,337);snap("about-en");tap_at(240,202);
        nav_tap(LANGUAGE);tap_at(200,108);
        if(language_get()!=LANG_ZH_TW)abort();
        nav_tap(GENERAL);snap("display-tw");
        nav_tap(ADVANCED);tap_at(370,75);snap("internal-tw");tap_at(196,290);
        nav_tap(DEVELOPER);snap("developer-tw");
        tap_developer(300,185);snap("upgrade-tw");tap_at(140,202);
        tap_developer(300,265);snap("factory-tw");tap_at(140,202);
        tap_developer(300,337);snap("about-tw");tap_at(240,202);
        nav_tap(LANGUAGE);tap_at(200,30);
        if(language_get()!=LANG_ZH)abort();
    }
    tap_at(24,24);
    if(settings_scr)abort();
}
#endif
