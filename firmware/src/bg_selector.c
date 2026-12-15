#include "solis.h"
#include "usb_upgrade.h"
#include "picker_font.h"
#if SOLIS_DEV_MODE
#include "photo_chart.h"
#endif
/* 设置菜单 + 时间/亮度/壁纸/电源类型/高级设置等页面, 壁纸(背景图)也归这里管
 * GUI Guider生成的界面代码在setup_scr_screen.c, 别混到这来 */

#include "bg_selector.h"

/* guider_fonts里的外部字体 */
LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);
#include "gui_guider.h"
#include "ff.h"
#include "FreeRTOS.h"
#include "task.h"
#include "spi_flash.h"
#include "at32f435_437_flash.h"
#include "at32f435_437_wdt.h" /* 长时间擦写Flash时喂狗 */
#include <string.h>
#include <stdio.h>
#include "ertc.h"
#include "language.h"
#include "bq_config_ui.h"   /* BQ40Z80参数设置页(解锁/读写参数) */
#include "custom_icons.h"
#include "voltage_chart.h"  /* 电压曲线图模块 */
#include "sleep_ctrl.h"
#include "sys_config.h"
#include "soc.h"  /* soc_reset_for_mode_switch:模式切换时复位SOC */
#include "SW6306.h"
#include "at32f435_437_clock.h"
#include "usb_core.h"

extern otg_core_type otg_core_struct; /* 定义在main.c */
extern volatile uint8_t g_cdc_dtr; /* cdc_msc_class.c: 终端DTR */

extern void lv_port_fs_init(void);
extern void usb_msc_enable(void);
extern void usb_msc_disable(void);
extern uint8_t usb_msc_get_state(void);
extern void TMR1_SetCh1Duty(uint8_t duty);

#define DEFAULT_BRIGHTNESS 90U
static lv_obj_t * settings_scr = NULL;
static lv_obj_t * s_main_screen = NULL; /* Solis 主屏幕 */
static uint8_t current_brightness = DEFAULT_BRIGHTNESS;

/* 背光设置对话框控件 */
static lv_obj_t * bright_msgbox = NULL;
static lv_obj_t * g_confirm_msgbox; /* 前置声明, 定义在下面升级确认框处 */
static lv_obj_t * led_mode_dd = NULL; /* LED指示灯模式下拉框(背光设置页) */
static lv_obj_t * bright_label = NULL;

static lv_obj_t * time_screen_dd = NULL;
static lv_obj_t * time_sleep_dd = NULL;

static lv_obj_t * power_type_msgbox = NULL;
static lv_obj_t * power_type_dd;
static lv_obj_t * batt_type_dd;
static lv_obj_t * cell_count_dd;
static uint8_t g_power_type_idx = 0;
static uint8_t g_batt_type_idx = 0;
static uint8_t g_cell_count = 2;
static lv_obj_t * batt_cap_slider;
static lv_obj_t * batt_cap_value_lbl;
static lv_obj_t * batt_cap_minus_btn;
static lv_obj_t * batt_cap_plus_btn;
static uint16_t g_batt_cap_ah = 50;
static lv_obj_t * life_uv_dd = NULL;
static lv_obj_t * liion_uv_dd = NULL;
static uint8_t g_life_under_vol_idx = 0;
static uint8_t g_liion_under_vol_idx = 0;

/* 风扇设置(已并入高级设置页) */
static lv_obj_t * fan_label = NULL;
static uint8_t g_fan_on_temp = 35; /* 默认35C */


/* 回调函数前向声明 */
static void menu_item_cb(lv_event_t * e);
static void brightness_slider_cb(lv_event_t * e);
static void bright_save_cb(lv_event_t * e);
static void bright_cancel_cb(lv_event_t * e);
static void open_brightness_dialog(void);
static void back_btn_cb(lv_event_t * e);
static void open_power_type_dialog(void);
static void power_type_save_cb(lv_event_t * e);
static void power_type_cancel_cb(lv_event_t * e);
static void open_advanced_dialog(void);
static void advanced_btn_cb(lv_event_t * e);
static void upgrade_confirm_ok_cb(lv_event_t * e);
static void upgrade_confirm_cancel_cb(lv_event_t * e);
static void advanced_save_cb(lv_event_t * e);
static void advanced_cancel_cb(lv_event_t * e);
static void fan_slider_cb(lv_event_t * e);
static void power_type_dd_cb(lv_event_t * e);
static void batt_type_dd_cb(lv_event_t * e);
static void load_power_config(void);
static void save_power_config(void);
static void update_cell_count_options(void);
static void batt_cap_update_label(void);
static void batt_cap_slider_cb(lv_event_t * e);
static void batt_cap_minus_cb(lv_event_t * e);
static void batt_cap_plus_cb(lv_event_t * e);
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
    lv_slider_set_value(batt_cap_slider, val, LV_ANIM_ON);
    batt_cap_update_label();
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
    lv_slider_set_value(batt_cap_slider, val, LV_ANIM_ON);
    batt_cap_update_label();
}

/* 电源设置页: 统一标签样式(20号字, 左对齐定位) */
static lv_obj_t * power_page_label(lv_obj_t * parent, const char * txt, int x, int y)
{
    lv_obj_t * lbl = lv_label_create(parent);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_font(lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(lbl, sol(ACCENT), 0);
    lv_obj_set_pos(lbl, x, y);
    return lbl;
}

/* 电源设置页: 统一下拉框外观(深色底+细边框, 列表同风格并限高) */
static void power_page_style_dd(lv_obj_t * dd, int x, int y, int w)
{
    lv_obj_t * list;
    lv_obj_set_pos(dd, x, y);
    lv_obj_set_size(dd, w, 34);
    lv_obj_set_style_bg_color(dd, sol(SOFT), 0);
    lv_obj_set_style_bg_opa(dd, 255, 0);
    lv_obj_set_style_border_width(dd, 1, 0);
    lv_obj_set_style_border_color(dd, sol(LINE), 0);
    lv_obj_set_style_radius(dd, 8, 0);
    lv_obj_set_style_pad_left(dd, 10, 0);
    lv_obj_set_style_pad_ver(dd, 5, 0);
    lv_obj_set_style_text_color(dd, sol(INK), 0);
    lv_obj_set_style_text_font(dd, &lv_font_SourceHanSerifSC_Regular_20, 0);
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
        lv_obj_set_style_text_font(list, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_bg_color(list,sol(ACTION),LV_PART_SELECTED);
        lv_obj_set_style_text_color(list,sol(WHITE),LV_PART_SELECTED);
        lv_obj_set_style_max_height(list, 168, 0);
        lv_obj_set_style_pad_ver(list, 4, 0);
    }
}

/* 电源设置页: 卡片的统一深色外观 */
static lv_obj_t * power_page_card(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * card = lv_obj_create(parent);
    lv_obj_set_size(card, w, h);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_style_bg_color(card, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(card, 255, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, sol(LINE), 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_pad_all(card, 0, 0);
    lv_obj_set_style_shadow_width(card, 0, 0);
    lv_obj_set_scrollbar_mode(card, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
}

/* 电源设置页(全屏480x320): 左卡=电源模式/电池类型/电池串数, 右卡=两组欠压阈值+电池容量
 * 顶部标题栏带返回键, 底部保存/取消; 逻辑与原弹窗完全一致 */
static void open_power_type_dialog(void)
{
    lv_obj_t * topbar;
    lv_obj_t * title;
    lv_obj_t * card_l;
    lv_obj_t * card_r;
    lv_obj_t * save_btn;
    lv_obj_t * cancel_btn;

    /* ---------- 全屏页面(覆盖设置菜单) ---------- */
    power_type_msgbox = lv_obj_create(NULL);
    lv_scr_load(power_type_msgbox);
    lv_obj_set_size(power_type_msgbox, 480, 320);
    lv_obj_set_pos(power_type_msgbox, 0, 0);
    lv_obj_set_style_bg_color(power_type_msgbox, sol(PAPER), 0);
    lv_obj_set_style_bg_opa(power_type_msgbox, 255, 0);
    lv_obj_set_style_border_width(power_type_msgbox, 0, 0);
    lv_obj_set_style_radius(power_type_msgbox, 0, 0);
    lv_obj_set_style_pad_all(power_type_msgbox, 0, 0);
    lv_obj_set_scrollbar_mode(power_type_msgbox, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(power_type_msgbox, LV_OBJ_FLAG_SCROLLABLE);

    /* ---------- 顶部标题栏: 返回键 + 居中标题 ---------- */
    topbar = lv_obj_create(power_type_msgbox);
    lv_obj_set_size(topbar, 480, 44);
    lv_obj_set_pos(topbar, 0, 0);
    lv_obj_set_style_bg_color(topbar, sol(PAPER), 0);
    lv_obj_set_style_bg_opa(topbar, 255, 0);
    lv_obj_set_style_border_width(topbar, 0, 0);
    lv_obj_set_style_radius(topbar, 0, 0);
    lv_obj_set_style_pad_all(topbar, 0, 0);
    lv_obj_set_scrollbar_mode(topbar, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(topbar, LV_OBJ_FLAG_SCROLLABLE);

    solis_back(topbar,power_type_cancel_cb,0,0,56,44);

    title = lv_label_create(topbar);
    lv_label_set_text(title, lang_power_type());
    lv_obj_set_style_text_font(title, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(title, sol(INK), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    /* ---------- 左卡: 电源模式 / 电池类型 / 电池串数 ---------- */
    card_l = power_page_card(power_type_msgbox, 8, 50, 226, 222);

    power_page_label(card_l, lang_power_mode(), 12, 10);
    power_type_dd = lv_dropdown_create(card_l);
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
    power_page_style_dd(power_type_dd, 12, 36, 202);
    lv_obj_add_event_cb(power_type_dd, power_type_dd_cb, LV_EVENT_VALUE_CHANGED, NULL);

    power_page_label(card_l, lang_battery_type(), 12, 76);
    batt_type_dd = lv_dropdown_create(card_l);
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
    lv_dropdown_set_selected(batt_type_dd, g_batt_type_idx);
    power_page_style_dd(batt_type_dd, 12, 102, 202);
    lv_obj_add_event_cb(batt_type_dd, batt_type_dd_cb, LV_EVENT_VALUE_CHANGED, NULL);

    power_page_label(card_l, lang_battery_count(), 12, 142);
    cell_count_dd = lv_dropdown_create(card_l);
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
    power_page_style_dd(cell_count_dd, 12, 168, 202);

    if(g_power_type_idx == 2)
    {
        lv_dropdown_set_options(batt_type_dd, "------");
        lv_dropdown_set_options(cell_count_dd, "------");
        lv_dropdown_set_selected(batt_type_dd, 0);
        lv_dropdown_set_selected(cell_count_dd, 0);
        lv_obj_add_state(batt_type_dd, LV_STATE_DISABLED);
        lv_obj_add_state(cell_count_dd, LV_STATE_DISABLED);
    }

    /* ---------- 右卡: 两组欠压阈值 + 电池容量 ---------- */
    card_r = power_page_card(power_type_msgbox, 246, 50, 226, 222);

    power_page_label(card_r, lang_life_under_voltage(), 12, 10);
    life_uv_dd = lv_dropdown_create(card_r);
    lv_dropdown_set_options(life_uv_dd, "2.75V\n1.9V\n2.0V\n2.1V\n2.2V\n2.3V\n2.4V\n2.5V\n2.6V\n2.7V\n2.8V\n2.9V\n3.0V");
    lv_dropdown_set_selected(life_uv_dd, g_life_under_vol_idx);
    power_page_style_dd(life_uv_dd, 12, 36, 202);

    power_page_label(card_r, lang_liion_under_voltage(), 12, 76);
    liion_uv_dd = lv_dropdown_create(card_r);
    lv_dropdown_set_options(liion_uv_dd, "3.0V\n2.6V\n2.7V\n2.8V\n2.9V\n3.1V\n3.2V\n3.3V");
    lv_dropdown_set_selected(liion_uv_dd, g_liion_under_vol_idx);
    power_page_style_dd(liion_uv_dd, 12, 102, 202);

    power_page_label(card_r, lang_battery_capacity(), 12, 142);
    batt_cap_value_lbl = lv_label_create(card_r);
    {
        char cap_buf[16];
        snprintf(cap_buf, sizeof(cap_buf), "%dAh", (int)g_batt_cap_ah);
        lv_label_set_text(batt_cap_value_lbl, cap_buf);
    }
    lv_obj_set_style_text_font(batt_cap_value_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(batt_cap_value_lbl, sol(ACCENT), 0);
    lv_obj_align(batt_cap_value_lbl, LV_ALIGN_TOP_RIGHT, -12, 142);

    batt_cap_minus_btn = lv_btn_create(card_r);
    lv_obj_set_style_bg_color(batt_cap_minus_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(batt_cap_minus_btn,0,0); lv_obj_set_style_pad_all(batt_cap_minus_btn,0,0);
    lv_obj_set_size(batt_cap_minus_btn, 34, 34);
    lv_obj_set_pos(batt_cap_minus_btn, 12, 172);
    lv_obj_set_style_bg_color(batt_cap_minus_btn, sol(ACTION), 0);
    lv_obj_set_style_bg_color(batt_cap_minus_btn, sol(WARN), LV_STATE_PRESSED);
    lv_obj_set_style_radius(batt_cap_minus_btn, 8, 0);
    lv_obj_set_style_shadow_width(batt_cap_minus_btn, 0, 0);
    {
        lv_obj_t * minus_lbl = lv_label_create(batt_cap_minus_btn);
        lv_label_set_text(minus_lbl, "-");
        lv_obj_set_style_text_font(minus_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(minus_lbl, sol(WHITE), 0);
        lv_obj_center(minus_lbl);
    }
    lv_obj_add_event_cb(batt_cap_minus_btn, batt_cap_minus_cb, LV_EVENT_CLICKED, NULL);

    batt_cap_slider = lv_slider_create(card_r);
    lv_obj_set_size(batt_cap_slider, 122, 16);
    lv_obj_set_pos(batt_cap_slider, 52, 181);
    lv_slider_set_range(batt_cap_slider, 3, 500);
    lv_slider_set_value(batt_cap_slider, g_batt_cap_ah, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(batt_cap_slider, sol(LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(batt_cap_slider, 255, LV_PART_MAIN);
    lv_obj_set_style_radius(batt_cap_slider, 7, LV_PART_MAIN);
    lv_obj_set_style_bg_color(batt_cap_slider, sol(ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(batt_cap_slider, 255, LV_PART_INDICATOR);
    lv_obj_set_style_radius(batt_cap_slider, 7, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(batt_cap_slider, sol(ACCENT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(batt_cap_slider, 255, LV_PART_KNOB);
    lv_obj_set_style_radius(batt_cap_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(batt_cap_slider, 0, LV_PART_KNOB);
    lv_obj_add_event_cb(batt_cap_slider, batt_cap_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    batt_cap_plus_btn = lv_btn_create(card_r);
    lv_obj_set_style_bg_color(batt_cap_plus_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(batt_cap_plus_btn,0,0); lv_obj_set_style_pad_all(batt_cap_plus_btn,0,0);
    lv_obj_set_size(batt_cap_plus_btn, 34, 34);
    lv_obj_set_pos(batt_cap_plus_btn, 180, 172);
    lv_obj_set_style_bg_color(batt_cap_plus_btn, sol(ACTION), 0);
    lv_obj_set_style_bg_color(batt_cap_plus_btn, sol(WARN), LV_STATE_PRESSED);
    lv_obj_set_style_radius(batt_cap_plus_btn, 8, 0);
    lv_obj_set_style_shadow_width(batt_cap_plus_btn, 0, 0);
    {
        lv_obj_t * plus_lbl = lv_label_create(batt_cap_plus_btn);
        lv_label_set_text(plus_lbl, "+");
        lv_obj_set_style_text_font(plus_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(plus_lbl, sol(WHITE), 0);
        lv_obj_center(plus_lbl);
    }
    lv_obj_add_event_cb(batt_cap_plus_btn, batt_cap_plus_cb, LV_EVENT_CLICKED, NULL);

    /* ---------- 底部: 保存(橙) / 取消(灰) ---------- */
    save_btn = lv_btn_create(power_type_msgbox);
    lv_obj_set_style_bg_color(save_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(save_btn,0,0); lv_obj_set_style_pad_all(save_btn,0,0);
    lv_obj_set_size(save_btn, 226, 36);
    lv_obj_set_pos(save_btn, 8, 278);
    lv_obj_set_style_bg_color(save_btn, sol(ACTION), 0);
    lv_obj_set_style_bg_color(save_btn, sol(WARN), LV_STATE_PRESSED);
    lv_obj_set_style_radius(save_btn, 10, 0);
    lv_obj_set_style_shadow_width(save_btn, 0, 0);
    {
        lv_obj_t * save_lbl = lv_label_create(save_btn);
        lv_label_set_text(save_lbl, lang_save());
        lv_obj_set_style_text_font(save_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(save_lbl, sol(WHITE), 0);
        lv_obj_center(save_lbl);
    }
    lv_obj_add_event_cb(save_btn, power_type_save_cb, LV_EVENT_CLICKED, NULL);

    cancel_btn = lv_btn_create(power_type_msgbox);
    lv_obj_set_style_bg_color(cancel_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(cancel_btn,0,0); lv_obj_set_style_pad_all(cancel_btn,0,0);
    lv_obj_set_size(cancel_btn, 226, 36);
    lv_obj_set_pos(cancel_btn, 246, 278);
    lv_obj_set_style_bg_color(cancel_btn, sol(WARN), 0);
    lv_obj_set_style_bg_color(cancel_btn, sol(WARN), LV_STATE_PRESSED);
    lv_obj_set_style_radius(cancel_btn, 10, 0);
    lv_obj_set_style_shadow_width(cancel_btn, 0, 0);
    {
        lv_obj_t * cancel_lbl = lv_label_create(cancel_btn);
        lv_label_set_text(cancel_lbl, lang_cancel());
        lv_obj_set_style_text_font(cancel_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(cancel_lbl, sol(WHITE), 0);
        lv_obj_center(cancel_lbl);
    }
    lv_obj_add_event_cb(cancel_btn, power_type_cancel_cb, LV_EVENT_CLICKED, NULL);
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
    if(power_type_msgbox) { lv_scr_load(settings_scr); lv_obj_del(power_type_msgbox); power_type_msgbox = NULL; }
}

static void power_type_cancel_cb(lv_event_t * e)
{
    (void)e;
    if(power_type_msgbox) { lv_scr_load(settings_scr); lv_obj_del(power_type_msgbox); power_type_msgbox = NULL; }
}

/* 从Flash读取背光亮度 */
static uint8_t load_brightness(void)
{
    return g_sys_config.brightness;
}

static void menu_item_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    switch(idx)
    {
        case 1: open_brightness_dialog(); break;
        case 4: open_power_type_dialog(); break;
        case 5: open_advanced_dialog(); break; /* 高级设置(含风扇启动温度) */
        case 6: bg_selector_close_menu(); bq_config_ui_open(); break;
    }
}

static void back_btn_cb(lv_event_t * e)
{
    (void)e;
    bg_selector_close_menu();
}

// Each sample uses its own palette, independent of the active menu theme.
static lv_obj_t *theme_screen;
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

static void theme_back(lv_event_t *e)
{
    (void)e;
    lv_scr_load(settings_scr);
    lv_obj_del(theme_screen);
    theme_screen=NULL;
}

static void choose_theme(lv_event_t *e)
{
    solis_theme_t next=(solis_theme_t)(intptr_t)lv_event_get_user_data(e);
    theme_back(e);
    if(next==solis_theme())return;
    bg_selector_close_menu();
    solis_set_theme(next);
    bg_selector_open_menu();
}

#if SOLIS_DEV_MODE
// A live, isolated sample lets the user tune their panel without changing
// the active theme, triggering a write, or recoloring the reference controls.
static lv_obj_t *tuning,*ramp[10],*example,*digits[5],*steps[2][7];
static solis_balance_t draft;
static void theme_cb(lv_event_t *e);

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
    lv_scr_load(theme_screen);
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
    theme_back(NULL);
    bg_selector_close_menu();
    solis_set_balance(draft);
    bg_selector_open_menu();
    theme_cb(NULL);
}

static void native_choose(lv_event_t *e){
    unsigned index=(uintptr_t)lv_event_get_user_data(e);
    tone_back(NULL);
    theme_back(NULL);
    bg_selector_close_menu();
    solis_set_surface(index);
    bg_selector_open_menu();
    theme_cb(NULL);
}

static void tone_open(lv_event_t *e);
static void white_back(lv_event_t *e){
    tone_back(e);
    tone_open(e);
}
static void white_select(lv_event_t *e){
    unsigned index=(uintptr_t)lv_event_get_user_data(e);
    tone_back(NULL);
    theme_back(NULL);
    bg_selector_close_menu();
    solis_set_white(index);
    bg_selector_open_menu();
    theme_cb(NULL);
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
static void theme_cb(lv_event_t *e)
{
    (void)e;
    if(theme_screen)return;
    static const char *names[SOLIS_THEMES]={"月白","日光","杏粉","麦芽","深灰","深棕","炭橙","砂岩"};
    static const char *en_names[SOLIS_THEMES]={"Day","Clay","Apricot","Wheat","Graphite","Walnut","Carbon","Dune"};
    bool en=language_get()==LANG_EN,tw=language_get()==LANG_ZH_TW;
    const lv_font_t *font=en?&lv_font_montserrat_16:&picker_font;
    static const lv_point_t trace[]={{0,13},{14,13},{19,7},{34,7},{38,10},{50,10},{56,2},{77,2}};
    theme_screen=sample_box(NULL,0,0,480,320,0,sol(PAPER));
    solis_back(theme_screen,theme_back,0,0,56,44);
#if SOLIS_DEV_MODE
    tone_key(theme_screen,60,3,84,41,en?"Chart":"色卡",font,photo_open,0);
    tone_key(theme_screen,376,3,96,41,en?"Balance":"校色",font,tone_open,0);
#endif
    lv_obj_t *title=sample_text(theme_screen,en?"Theme":tw?"選擇配色":"选择配色",font,sol(INK));
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,9);
    for(int i=0;i<SOLIS_THEMES;i++){
        lv_obj_t *tile=sample_box(theme_screen,8+i%4*118,51+i/4*132,110,124,12,solis_swatch(i,PANEL));
        lv_obj_add_flag(tile,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(tile,solis_swatch(i,SOFT),LV_STATE_PRESSED);
        lv_obj_add_event_cb(tile,choose_theme,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        const char *caption=en?en_names[i]:(tw && i==SOLIS_WHEAT?"麥芽":names[i]);
        lv_obj_t *name=sample_text(tile,caption,font,solis_swatch(i,INK));
        lv_obj_set_pos(name,10,9);
        if(i==solis_theme()){
            lv_obj_t *check=sample_text(tile,LV_SYMBOL_OK,&lv_font_montserrat_16,solis_swatch(i,ACCENT));
            lv_obj_align(check,LV_ALIGN_TOP_RIGHT,-8,10);
        }
        lv_obj_t *face=sample_box(tile,6,36,98,58,8,solis_swatch(i,INSET));
        lv_obj_t *power=sample_text(face,"65.0W",&lv_font_montserrat_24,solis_input_color(i,solis_surface()));
        lv_obj_align(power,LV_ALIGN_TOP_MID,0,4);
        lv_obj_t *line=lv_line_create(face);
        lv_line_set_points(line,trace,8);
        lv_obj_set_pos(line,10,36);
        lv_obj_set_style_line_width(line,2,0);
        lv_obj_set_style_line_color(line,solis_swatch(i,AMBER),0);
        lv_obj_clear_flag(line,LV_OBJ_FLAG_CLICKABLE);
        const int chips[]={PAPER,ACCENT,WATER,INK};
        for(int k=0;k<4;k++)sample_box(tile,8+k*24,102,22,13,4,solis_swatch(i,chips[k]));
    }
    lv_scr_load(theme_screen);
}

#ifdef SOLIS_SIM
static void tap_at(int x,int y){
    lv_obj_update_layout(lv_scr_act());
    lv_point_t point={x,y};
    lv_obj_t *o=lv_indev_search_obj(lv_scr_act(),&point);
    if(!o)abort();
    lv_event_send(o,LV_EVENT_CLICKED,NULL);
}
void next_theme(void){
    unsigned saves=sim_config_saves;
    solis_theme_t before=solis_theme(),next=(before+1)%SOLIS_THEMES;
    bg_selector_open_menu();
    tap_at(420,20);
    if(!theme_screen || lv_scr_act()!=theme_screen)abort();
    snap("themes");
#if SOLIS_DEV_MODE
    tap_at(102,23);
    if(!tuning || lv_scr_act()!=tuning)abort();
    snap("photo");
    tap_at(22,21);
    if(tuning || lv_scr_act()!=theme_screen || sim_config_saves!=saves)abort();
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
               sim_config_saves!=saves+i || lv_scr_act()!=theme_screen)abort();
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
        if(tuning || lv_scr_act()!=theme_screen || sim_config_saves!=saves)abort();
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
    // Back, title and eight theme tiles only. No invisible touch targets.
    if(lv_obj_get_child_cnt(theme_screen)!=2+SOLIS_THEMES)abort();
#endif
    saves=sim_config_saves;
    tap_at(25,22);
    if(lv_scr_act()!=settings_scr || solis_theme()!=before)abort();
    tap_at(420,20);
    tap_at(63+before%4*118,108+before/4*132);
    if(lv_scr_act()!=settings_scr || solis_theme()!=before)abort();
    if(sim_config_saves!=saves)abort();
    tap_at(420,20);
    tap_at(63+next%4*118,108+next/4*132);
    if(lv_scr_act()!=settings_scr || solis_theme()!=next)abort();
    if(sim_config_saves!=saves+1)abort();
    check_theme_config();
    bg_selector_close_menu();
}
#endif
void bg_selector_open_menu(void)
{
    if(settings_scr != NULL) return;

    /* Solis 设置主页 */
    settings_scr = lv_obj_create(NULL);
    lv_obj_set_size(settings_scr, 480, 320);
    lv_obj_set_style_bg_color(settings_scr, sol(PAPER), 0);
    lv_obj_set_style_bg_grad_dir(settings_scr, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_opa(settings_scr, 255, 0);
    lv_obj_clear_flag(settings_scr, LV_OBJ_FLAG_SCROLLABLE);

    /* 顶部栏: 返回键 / 居中标题 / 配色 */
    lv_obj_t * topbar = lv_obj_create(settings_scr);
    lv_obj_set_size(topbar, 480, 44);
    lv_obj_set_pos(topbar, 0, 0);
    lv_obj_set_style_bg_color(topbar, sol(PAPER), 0);
    lv_obj_set_style_bg_opa(topbar, 255, 0);
    lv_obj_set_style_border_width(topbar, 0, 0);
    lv_obj_set_style_radius(topbar, 0, 0);
    lv_obj_set_style_pad_all(topbar, 0, 0);
    lv_obj_clear_flag(topbar, LV_OBJ_FLAG_SCROLLABLE);

    solis_back(topbar,back_btn_cb,0,0,56,44);

    lv_obj_t * title = lv_label_create(topbar);
    lv_label_set_text(title, lang_settings_title());
    lv_obj_set_style_text_color(title, sol(INK), 0);
    lv_obj_set_style_text_font(title, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *theme=sample_box(topbar,380,2,92,40,12,sol(SOFT));
    lv_obj_add_flag(theme,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(theme,sol(LINE),LV_STATE_PRESSED);
    sample_box(theme,12,11,9,9,5,sol(AMBER));
    sample_box(theme,19,19,9,9,5,sol(GREEN));
    bool en=language_get()==LANG_EN;
    lv_obj_t *caption=sample_text(theme,en?"Theme":"配色",
                                  en?&lv_font_montserrat_16:&lv_font_SourceHanSerifSC_Regular_20,sol(INK));
    lv_obj_align(caption,LV_ALIGN_RIGHT_MID,en?-5:-12,0);
    lv_obj_add_event_cb(theme,theme_cb,LV_EVENT_CLICKED,NULL);
    const struct {
        const char *title;
        const lv_img_dsc_t *icon;
        int route;
    } items[]={
        {lang_power_type(), &icon_settings_power, 4},
        {lang_bq_setting(), &icon_settings_bq, 6},
        {lang_brightness_setting(), &icon_settings_brightness, 1},
        {lang_advanced_setting(), &icon_settings_advanced, 5}
    };
    for(int i=0;i<4;i++)
        solis_row(settings_scr,10+i%2*234,54+i/2*131,226,121,
                  items[i].title,items[i].icon,menu_item_cb,items[i].route);
    lv_scr_load_anim(settings_scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, false);
}

/* 关闭设置菜单页 */
void bg_selector_close_menu(void)
{
    if(settings_scr == NULL) return;

    /* 切回主屏幕(无动画; 主屏幕未注册时,返回当前屏幕) */
    lv_scr_load_anim((s_main_screen != NULL) ? s_main_screen : lv_scr_act(),
                     LV_SCR_LOAD_ANIM_NONE, 0, 0, false);


    lv_obj_del(settings_scr);
    settings_scr = NULL;
}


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
    lv_obj_set_size(dd, w, 40);
    lv_obj_set_pos(dd, x, y);
    lv_obj_set_style_text_font(dd, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_font(lv_dropdown_get_list(dd), &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_bg_color(dd, sol(SOFT), 0);
    lv_obj_set_style_border_color(dd, sol(LINE), 0);
    lv_obj_set_style_radius(dd, 8, 0);
    lv_obj_set_style_shadow_width(dd, 0, 0);
    /* 深色主题下强制浅色文字 */
    lv_obj_set_style_text_color(dd, sol(INK), 0);
    lv_obj_t * list = lv_dropdown_get_list(dd);
    lv_obj_set_style_bg_color(list, sol(SOFT), 0);
    lv_obj_set_style_border_color(list, sol(LINE), 0);
    lv_obj_set_style_text_color(list, sol(INK), 0);
    lv_obj_set_style_bg_color(list, sol(ACTION), LV_PART_SELECTED);
    lv_obj_set_style_text_color(list, sol(WHITE), LV_PART_SELECTED);
    return dd;
}

static void open_brightness_dialog(void)
{
    /* 全屏容器: 显式清零radius(默认主题card样式带圆角)/border/pad, 保证480x320全屏直角 */
    bright_msgbox = lv_obj_create(NULL);
    lv_scr_load(bright_msgbox);
    lv_obj_set_pos(bright_msgbox, 0, 0);
    lv_obj_set_size(bright_msgbox, 480, 320);
    lv_obj_set_style_radius(bright_msgbox, 0, 0);
    lv_obj_set_style_border_width(bright_msgbox, 0, 0);
    lv_obj_set_style_pad_all(bright_msgbox, 0, 0);
    lv_obj_set_style_bg_color(bright_msgbox, sol(PAPER), 0);
    lv_obj_set_style_bg_opa(bright_msgbox, 255, 0);
    lv_obj_clear_flag(bright_msgbox, LV_OBJ_FLAG_SCROLLABLE);

    /* ===== 顶部标题栏 ===== */
    solis_back(bright_msgbox,bright_cancel_cb,0,0,56,44);
    lv_obj_t * title = lv_label_create(bright_msgbox);
    lv_label_set_text(title, lang_brightness_setting());
    lv_obj_set_style_text_font(title, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(title, sol(INK), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t * line1 = lv_obj_create(bright_msgbox);
    lv_obj_set_pos(line1, 0, 44);
    lv_obj_set_size(line1, 480, 2);
    lv_obj_set_style_radius(line1, 0, 0);
    lv_obj_set_style_border_width(line1, 0, 0);
    lv_obj_set_style_bg_color(line1, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(line1, 255, 0);
    lv_obj_clear_flag(line1, LV_OBJ_FLAG_SCROLLABLE);

    /* ===== 卡片1: 背光亮度 (16,52) 448x76 ===== */
    lv_obj_t * card1 = lv_obj_create(bright_msgbox);
    lv_obj_set_pos(card1, 16, 52);
    lv_obj_set_size(card1, 448, 76);
    lv_obj_set_style_radius(card1, 10, 0);
    lv_obj_set_style_bg_color(card1, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(card1, 255, 0);
    lv_obj_set_style_border_width(card1, 1, 0);
    lv_obj_set_style_border_color(card1, sol(LINE), 0);
    lv_obj_set_style_shadow_width(card1, 0, 0);
    lv_obj_set_style_pad_all(card1, 0, 0);
    lv_obj_clear_flag(card1, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * bri_cap = lv_label_create(card1);
    lv_label_set_text(bri_cap, lang_brightness());
    lv_obj_set_style_text_font(bri_cap, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(bri_cap, sol(INK), 0);
    lv_obj_set_pos(bri_cap, 16, 10);

    bright_label = lv_label_create(card1);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", current_brightness);
    lv_label_set_text(bright_label, buf);
    lv_obj_set_style_text_font(bright_label, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(bright_label, sol(ACCENT), 0);
    lv_obj_align(bright_label, LV_ALIGN_TOP_RIGHT, -16, 10);

    /* 亮度滑块: 10~100, 拖动实时生效; 琥珀色指示条=光 */
    lv_obj_t * slider = lv_slider_create(card1);
    lv_obj_set_pos(slider, 16, 44);
    lv_obj_set_size(slider, 416, 12);
    lv_slider_set_range(slider, 10, 100);
    lv_slider_set_value(slider, current_brightness, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, sol(LINE), 0);
    lv_obj_set_style_bg_color(slider, sol(ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, sol(ACCENT), LV_PART_KNOB);
    lv_obj_add_event_cb(slider, brightness_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* ===== 卡片2: LED指示灯模式 (16,136) 448x56 ===== */
    lv_obj_t * card2 = lv_obj_create(bright_msgbox);
    lv_obj_set_pos(card2, 16, 136);
    lv_obj_set_size(card2, 448, 56);
    lv_obj_set_style_radius(card2, 10, 0);
    lv_obj_set_style_bg_color(card2, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(card2, 255, 0);
    lv_obj_set_style_border_width(card2, 1, 0);
    lv_obj_set_style_border_color(card2, sol(LINE), 0);
    lv_obj_set_style_shadow_width(card2, 0, 0);
    lv_obj_set_style_pad_all(card2, 0, 0);
    lv_obj_clear_flag(card2, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * led_cap = lv_label_create(card2);
    lv_label_set_text(led_cap, lang_led_light());
    lv_obj_set_style_text_font(led_cap, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(led_cap, sol(INK), 0);
    lv_obj_set_pos(led_cap, 16, 14);

    /* LED模式下拉框: 0=心跳闪(默认) 1=呼吸灯(3s) 2=关闭 */
    led_mode_dd = lv_dropdown_create(card2);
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
    lv_obj_align(led_mode_dd, LV_ALIGN_TOP_RIGHT, -16, 10);
    lv_obj_set_size(led_mode_dd, 160, 36);
    lv_obj_set_style_text_font(led_mode_dd, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_font(lv_dropdown_get_list(led_mode_dd), &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_bg_color(led_mode_dd, sol(SOFT), 0);
    lv_obj_set_style_border_color(led_mode_dd, sol(LINE), 0);
    lv_obj_set_style_radius(led_mode_dd, 8, 0);
    lv_obj_set_style_shadow_width(led_mode_dd, 0, 0);
    lv_obj_set_style_text_color(led_mode_dd, sol(INK), 0);
    lv_obj_t * dd_list = lv_dropdown_get_list(led_mode_dd);
    lv_obj_set_style_bg_color(dd_list, sol(SOFT), 0);
    lv_obj_set_style_border_color(dd_list, sol(LINE), 0);
    lv_obj_set_style_text_color(dd_list, sol(INK), 0);
    lv_obj_set_style_bg_color(dd_list, sol(ACTION), LV_PART_SELECTED);
    lv_obj_set_style_text_color(dd_list, sol(WHITE), LV_PART_SELECTED);

    /* ===== 卡片3: UI容器透明度 (16,200) 448x76 ===== */
    lv_obj_t * card3 = lv_obj_create(bright_msgbox);
    lv_obj_set_pos(card3, 16, 200);
    lv_obj_set_size(card3, 448, 76);
    lv_obj_set_style_radius(card3, 10, 0);
    lv_obj_set_style_bg_color(card3, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(card3, 255, 0);
    lv_obj_set_style_border_width(card3, 1, 0);
    lv_obj_set_style_border_color(card3, sol(LINE), 0);
    lv_obj_set_style_shadow_width(card3, 0, 0);
    lv_obj_set_style_pad_all(card3, 0, 0);
    lv_obj_clear_flag(card3, LV_OBJ_FLAG_SCROLLABLE);

    for(int i=0;i<2;i++){
        lv_obj_t *label=lv_label_create(card3);
        lv_obj_set_style_text_font(label,&lv_font_SourceHanSerifSC_Regular_20,0);
        lv_obj_set_style_text_color(label,sol(INK),0);
        lv_label_set_text(label,i?lang_sleep_timeout():lang_screen_timeout());
        lv_obj_set_pos(label,12+i*222,2);
    }
    time_screen_dd=time_make_dd(card3,10,30,204,1);
    time_sleep_dd=time_make_dd(card3,232,30,204,0);
    lv_dropdown_set_selected(time_screen_dd,sleep_ctrl_get_screen_timeout());
    lv_dropdown_set_selected(time_sleep_dd,sleep_ctrl_get_sleep_timeout());

    /* ===== 底部按钮 ===== */
    lv_obj_t * save_btn = lv_btn_create(bright_msgbox);
    lv_obj_set_style_bg_color(save_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(save_btn,0,0); lv_obj_set_style_pad_all(save_btn,0,0);
    lv_obj_set_pos(save_btn, 36, 282);
    lv_obj_set_size(save_btn, 190, 32);
    lv_obj_set_style_bg_color(save_btn, sol(ACTION), 0);
    lv_obj_set_style_radius(save_btn, 8, 0);
    lv_obj_set_style_shadow_width(save_btn, 0, 0);
    lv_obj_t * save_lbl = lv_label_create(save_btn);
    lv_label_set_text(save_lbl, lang_save());
    lv_obj_set_style_text_font(save_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_center(save_lbl);
    lv_obj_add_event_cb(save_btn, bright_save_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t * cancel_btn = lv_btn_create(bright_msgbox);
    lv_obj_set_style_bg_color(cancel_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(cancel_btn,0,0); lv_obj_set_style_pad_all(cancel_btn,0,0);
    lv_obj_set_pos(cancel_btn, 254, 282);
    lv_obj_set_size(cancel_btn, 190, 32);
    lv_obj_set_style_bg_color(cancel_btn, sol(WARN), 0);
    lv_obj_set_style_radius(cancel_btn, 8, 0);
    lv_obj_set_style_shadow_width(cancel_btn, 0, 0);
    lv_obj_t * cancel_lbl = lv_label_create(cancel_btn);
    lv_label_set_text(cancel_lbl, lang_cancel());
    lv_obj_set_style_text_font(cancel_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_center(cancel_lbl);
    lv_obj_add_event_cb(cancel_btn, bright_cancel_cb, LV_EVENT_CLICKED, NULL);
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

static void bright_save_cb(lv_event_t * e)
{
    (void)e;
    g_sys_config.brightness = current_brightness;
    /* LED指示灯模式一并保存: 0=心跳闪 1=呼吸灯 2=关闭
     * 呼吸灯任务下个10ms周期读取led_mode自动切换灯效 */
    if(led_mode_dd != NULL) {
        g_sys_config.led_mode = (uint8_t)lv_dropdown_get_selected(led_mode_dd);
    }
    sleep_ctrl_set_screen_timeout(lv_dropdown_get_selected(time_screen_dd));
    sleep_ctrl_set_sleep_timeout(lv_dropdown_get_selected(time_sleep_dd));
    sys_config_save();
    if(bright_msgbox) { lv_scr_load(settings_scr); lv_obj_del(bright_msgbox); bright_msgbox = NULL; }
    led_mode_dd = NULL;
}

static void bright_cancel_cb(lv_event_t * e)
{
    (void)e;
    current_brightness = load_brightness();
    TMR1_SetCh1Duty(current_brightness);
    if(bright_msgbox) { lv_scr_load(settings_scr); lv_obj_del(bright_msgbox); bright_msgbox = NULL; }
    led_mode_dd = NULL;
}
/* 风扇启动温度滑块回调: 仅更新本地值与显示, 由高级设置页"保存"统一提交 */
static void fan_slider_cb(lv_event_t * e)
{
    lv_obj_t * slider = lv_event_get_target(e);
    int32_t val = lv_slider_get_value(slider);
    g_fan_on_temp = (uint8_t)val;
    if(fan_label) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d C", g_fan_on_temp);
        lv_label_set_text(fan_label, buf);
    }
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

/* ---------- 高级设置 ---------- */
static lv_obj_t * g_advanced_msgbox = NULL;
static void advanced_diag_close(void) { } /* 发布版没调试控件, 空着 */

/* 升级确认框 */
static lv_obj_t * g_confirm_msgbox = NULL;
static lv_obj_t * g_confirm_status_lbl = NULL;

/* 升级二次确认框 */
static void open_upgrade_confirm_dialog(void)
{
    if(g_confirm_msgbox)return;
    g_confirm_msgbox = lv_obj_create(NULL);
    lv_scr_load(g_confirm_msgbox);
    lv_obj_set_size(g_confirm_msgbox, 480, 320);
    lv_obj_center(g_confirm_msgbox);
    lv_obj_set_style_bg_color(g_confirm_msgbox, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(g_confirm_msgbox, 255, 0);
    lv_obj_set_style_border_width(g_confirm_msgbox, 2, 0);
    lv_obj_set_style_border_color(g_confirm_msgbox, sol(LINE), 0);
    lv_obj_set_style_radius(g_confirm_msgbox, 10, 0);
    lv_obj_clear_flag(g_confirm_msgbox, LV_OBJ_FLAG_SCROLLABLE);

    g_confirm_status_lbl = lv_label_create(g_confirm_msgbox);
    lv_label_set_text(g_confirm_status_lbl, lang_upgrade_confirm());
    lv_obj_set_style_text_color(g_confirm_status_lbl, sol(AMBER), 0);
    lv_obj_set_style_text_font(g_confirm_status_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_align(g_confirm_status_lbl, LV_ALIGN_TOP_MID, 0, 82);

    /* 确认键: 执行升级 */
    lv_obj_t * ok_btn = lv_btn_create(g_confirm_msgbox);
    lv_obj_set_style_bg_color(ok_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(ok_btn,0,0); lv_obj_set_style_pad_all(ok_btn,0,0);
    lv_obj_set_size(ok_btn, 120, 40);
    lv_obj_set_style_bg_color(ok_btn,sol(WARN),0);
    lv_obj_align(ok_btn, LV_ALIGN_TOP_LEFT, 40, 180);
    lv_obj_t * ok_lbl = lv_label_create(ok_btn);
    lv_label_set_text(ok_lbl, lang_confirm());
    lv_obj_set_style_text_font(ok_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_center(ok_lbl);
    lv_obj_add_event_cb(ok_btn, upgrade_confirm_ok_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t * cancel_btn = lv_btn_create(g_confirm_msgbox);
    lv_obj_set_style_bg_color(cancel_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(cancel_btn,0,0); lv_obj_set_style_pad_all(cancel_btn,0,0);
    lv_obj_set_size(cancel_btn, 120, 40);
    lv_obj_align(cancel_btn, LV_ALIGN_TOP_RIGHT, -40, 180);
    lv_obj_t * cancel_lbl = lv_label_create(cancel_btn);
    lv_label_set_text(cancel_lbl, lang_cancel());
    lv_obj_set_style_text_font(cancel_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_center(cancel_lbl);
    lv_obj_add_event_cb(cancel_btn, upgrade_confirm_cancel_cb, LV_EVENT_CLICKED, NULL);
}

/* 高级设置里的升级按钮 -> 弹二次确认框 */
static void advanced_btn_cb(lv_event_t * e)
{
    (void)e;
    open_upgrade_confirm_dialog();
}

/* 确认框点OK -> 触发升级 */
static void upgrade_confirm_ok_cb(lv_event_t * e)
{
    (void)e;
    if(g_confirm_status_lbl) {
        lv_label_set_text(g_confirm_status_lbl, lang_upgrade_switching());
    }
    firmware_upgrade_trigger();
}

static void upgrade_confirm_cancel_cb(lv_event_t * e)
{
    (void)e;
    if(g_confirm_msgbox) {
        lv_scr_load(g_advanced_msgbox);
        lv_obj_del(g_confirm_msgbox);
        g_confirm_status_lbl = NULL;
        g_confirm_msgbox = NULL;
    }
}

/* 高级设置页(全屏) */
/* 语言分段选择: 状态 + 控件指针 */
static lv_obj_t * s_adv_fan_slider = NULL;
static bool usb_draft;
static lv_obj_t *usb_key,*usb_caption;
static uint8_t s_adv_keep_local = 0;   /* 语言切换后重开本页时保留未保存的本地选择 */

/* 语言分段按钮: 立即切换语言, 重建菜单后回到本页 (user_data: 语言枚举值) */
static void adv_lang_btn_cb(lv_event_t * e)
{
    uint8_t idx = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    language_t lang = (idx == (uint8_t)LANG_ZH_TW) ? LANG_ZH_TW : ((idx == (uint8_t)LANG_EN) ? LANG_EN : LANG_ZH);

    if(language_get() == lang) return;

    language_set(lang);
    {
        extern void refresh_label_vin_tishi_lang(void);
        refresh_label_vin_tishi_lang();
    }

    /* 重建设置菜单刷新全部文本, 再回到高级设置页 */
    s_adv_keep_local = 1;
    advanced_diag_close();
    lv_scr_load(s_main_screen); lv_obj_del_async(g_advanced_msgbox); g_advanced_msgbox=NULL;
    if(settings_scr != NULL)
    {
        lv_obj_del(settings_scr);
        settings_scr = NULL;
    }
    bg_selector_open_menu();
    open_advanced_dialog();
}

static void adv_fan_set(int32_t v)
{
    if(v < 35) v = 35;
    if(v > 90) v = 90;
    g_fan_on_temp = (uint8_t)v;
    if(s_adv_fan_slider) lv_slider_set_value(s_adv_fan_slider, g_fan_on_temp, LV_ANIM_OFF);
    if(fan_label)
    {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d C", g_fan_on_temp);
        lv_label_set_text(fan_label, buf);
    }
}

/* 风扇温度 +/- 按钮 (user_data: -1 / +1) */
static void adv_fan_step_cb(lv_event_t * e)
{
    int step = (int)(intptr_t)lv_event_get_user_data(e);
    adv_fan_set((int32_t)g_fan_on_temp + step);
}

static void show_usb_draft(void){
    lv_obj_set_style_bg_color(usb_key,sol(usb_draft?ACTION:PANEL),0);
    lv_obj_set_style_text_color(usb_caption,sol(usb_draft?WHITE:INK),0);
    lv_obj_set_style_text_color(lv_obj_get_child(usb_key,1),sol(usb_draft?WHITE:SUB),0);
    lv_label_set_text(usb_caption,usb_draft?"USB IAP   ON":"USB IAP   OFF");
    lv_obj_align(usb_caption,LV_ALIGN_TOP_MID,0,12);
}
static void toggle_usb(lv_event_t *e){
    (void)e;
    usb_draft=!usb_draft;
    show_usb_draft();
}

/* 打开高级设置页(全屏480x320): 固件升级 / 语言 / 风扇启动温度 */
static void open_advanced_dialog(void)
{
    lv_obj_t * topbar;
    lv_obj_t * title;
    lv_obj_t * upgrade_btn;
    lv_obj_t * fan_card;
    lv_obj_t * save_btn;
    lv_obj_t * cancel_btn;
    int i;

    /* 载入当前配置到本地临时值(风扇温度点保存才提交); 语言切换重开时保留本地选择 */
    if(!s_adv_keep_local)
    {
        usb_draft=usb_upgrade_enabled(g_sys_config.reserved_bri[0]);
        g_fan_on_temp = g_sys_config.fan_on_temp;
        if(g_fan_on_temp < 35) g_fan_on_temp = 35;
        if(g_fan_on_temp > 90) g_fan_on_temp = 90;
    }
    s_adv_keep_local = 0;

    g_advanced_msgbox = lv_obj_create(NULL);
    lv_scr_load(g_advanced_msgbox);
    lv_obj_set_size(g_advanced_msgbox, 480, 320);
    lv_obj_set_pos(g_advanced_msgbox, 0, 0);
    lv_obj_set_style_bg_color(g_advanced_msgbox, sol(PAPER), 0);
    lv_obj_set_style_bg_opa(g_advanced_msgbox, 255, 0);
    lv_obj_set_style_border_width(g_advanced_msgbox, 0, 0);
    lv_obj_set_style_radius(g_advanced_msgbox, 0, 0);
    lv_obj_set_style_pad_all(g_advanced_msgbox, 0, 0);
    lv_obj_set_scrollbar_mode(g_advanced_msgbox, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(g_advanced_msgbox, LV_OBJ_FLAG_SCROLLABLE);

    /* ---------- 顶部粉色标题栏 ---------- */
    topbar = lv_obj_create(g_advanced_msgbox);
    lv_obj_set_size(topbar, 480, 44);
    lv_obj_set_pos(topbar, 0, 0);
    lv_obj_set_style_bg_color(topbar, sol(PAPER), 0);
    lv_obj_set_style_bg_opa(topbar, 255, 0);
    lv_obj_set_style_border_width(topbar, 0, 0);
    lv_obj_set_style_radius(topbar, 0, 0);
    lv_obj_set_style_pad_all(topbar, 0, 0);
    lv_obj_clear_flag(topbar, LV_OBJ_FLAG_SCROLLABLE);

    solis_back(topbar,advanced_cancel_cb,0,0,56,44);

    title = lv_label_create(topbar);
    lv_label_set_text(title, lang_advanced_setting());
    lv_obj_set_style_text_font(title, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(title, sol(INK), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    /* ---------- 固件升级: 整卡按钮 ---------- */
    upgrade_btn = lv_btn_create(g_advanced_msgbox);
    lv_obj_set_style_bg_color(upgrade_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(upgrade_btn,0,0); lv_obj_set_style_pad_all(upgrade_btn,0,0);
    lv_obj_set_size(upgrade_btn, 282, 72);
    lv_obj_set_pos(upgrade_btn, 8, 50);
    lv_obj_set_style_bg_color(upgrade_btn, sol(WARN), 0);
    lv_obj_set_style_bg_color(upgrade_btn, sol(WARN), LV_STATE_PRESSED);
    lv_obj_set_style_radius(upgrade_btn, 12, 0);
    lv_obj_set_style_shadow_width(upgrade_btn, 0, 0);
    {
        lv_obj_t * upgrade_lbl = lv_label_create(upgrade_btn);
        lv_label_set_text_fmt(upgrade_lbl, "%s\n%s", lang_firmware_upgrade(), "Solis 3 / " APP_FW_VERSION);
        lv_obj_set_style_text_font(upgrade_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(upgrade_lbl, sol(WHITE), 0);
        lv_obj_set_style_text_align(upgrade_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(upgrade_lbl);
    }
    lv_obj_add_event_cb(upgrade_btn, advanced_btn_cb, LV_EVENT_CLICKED, NULL);

    usb_key=sample_box(g_advanced_msgbox,296,50,176,72,12,sol(PANEL));
    lv_obj_add_flag(usb_key,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(usb_key,toggle_usb,LV_EVENT_CLICKED,NULL);
    usb_caption=sample_text(usb_key,"",&lv_font_montserrat_16,sol(INK));
    lv_obj_t *hint=sample_text(usb_key,language_get()==LANG_EN?"Trusted PC only":
        language_get()==LANG_ZH_TW?"僅限可信電腦":"仅限可信电脑",&picker_font,sol(SUB));
    lv_obj_set_style_text_font(hint,language_get()==LANG_EN?&lv_font_montserrat_16:&picker_font,0);
    lv_obj_align(hint,LV_ALIGN_BOTTOM_MID,0,-9);
    show_usb_draft();

    /* ---------- 风扇启动温度卡 ---------- */
    fan_card = lv_obj_create(g_advanced_msgbox);
    lv_obj_set_size(fan_card, 464, 64);
    lv_obj_set_pos(fan_card, 8, 206);
    lv_obj_set_style_bg_color(fan_card, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(fan_card, 255, 0);
    lv_obj_set_style_border_width(fan_card, 1, 0);
    lv_obj_set_style_border_color(fan_card, sol(LINE), 0);
    lv_obj_set_style_radius(fan_card, 12, 0);
    lv_obj_set_style_pad_all(fan_card, 0, 0);
    lv_obj_clear_flag(fan_card, LV_OBJ_FLAG_SCROLLABLE);

    {
        lv_obj_t * fan_lbl = lv_label_create(fan_card);
        lv_label_set_text(fan_lbl, lang_fan_setting());
        lv_obj_set_style_text_font(fan_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(fan_lbl, sol(INK), 0);
        lv_obj_set_pos(fan_lbl, 14, 6);
    }

    fan_label = lv_label_create(fan_card);
    {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d C", (int)g_fan_on_temp);
        lv_label_set_text(fan_label, buf);
    }
    lv_obj_set_style_text_font(fan_label, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_text_color(fan_label, sol(ACCENT), 0);
    lv_obj_align(fan_label, LV_ALIGN_TOP_RIGHT, -14, 6);

    {
        lv_obj_t * minus_btn = lv_btn_create(fan_card);
        lv_obj_set_style_bg_color(minus_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(minus_btn,0,0); lv_obj_set_style_pad_all(minus_btn,0,0);
        lv_obj_set_size(minus_btn, 32, 32);
        lv_obj_set_pos(minus_btn, 14, 26);
        lv_obj_set_style_bg_color(minus_btn, sol(ACTION), 0);
        lv_obj_set_style_bg_color(minus_btn, sol(WARN), LV_STATE_PRESSED);
        lv_obj_set_style_radius(minus_btn, 8, 0);
        lv_obj_set_style_shadow_width(minus_btn, 0, 0);
        lv_obj_t * minus_lbl = lv_label_create(minus_btn);
        lv_label_set_text(minus_lbl, "-");
        lv_obj_set_style_text_font(minus_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(minus_lbl, sol(WHITE), 0);
        lv_obj_center(minus_lbl);
        lv_obj_add_event_cb(minus_btn, adv_fan_step_cb, LV_EVENT_CLICKED, (void*)(intptr_t)-1);
    }

    s_adv_fan_slider = lv_slider_create(fan_card);
    lv_obj_set_size(s_adv_fan_slider, 348, 14);
    lv_obj_set_pos(s_adv_fan_slider, 60, 35);
    lv_slider_set_range(s_adv_fan_slider, 35, 90);
    lv_slider_set_value(s_adv_fan_slider, g_fan_on_temp, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_adv_fan_slider, sol(LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_adv_fan_slider, 255, LV_PART_MAIN);
    lv_obj_set_style_radius(s_adv_fan_slider, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_adv_fan_slider, sol(ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_adv_fan_slider, 255, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_adv_fan_slider, 8, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_adv_fan_slider, sol(ACCENT), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_adv_fan_slider, 255, LV_PART_KNOB);
    lv_obj_set_style_radius(s_adv_fan_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_adv_fan_slider, 0, LV_PART_KNOB);
    lv_obj_add_event_cb(s_adv_fan_slider, fan_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    {
        lv_obj_t * plus_btn = lv_btn_create(fan_card);
        lv_obj_set_style_bg_color(plus_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(plus_btn,0,0); lv_obj_set_style_pad_all(plus_btn,0,0);
        lv_obj_set_size(plus_btn, 32, 32);
        lv_obj_set_pos(plus_btn, 420, 26);
        lv_obj_set_style_bg_color(plus_btn, sol(ACTION), 0);
        lv_obj_set_style_bg_color(plus_btn, sol(WARN), LV_STATE_PRESSED);
        lv_obj_set_style_radius(plus_btn, 8, 0);
        lv_obj_set_style_shadow_width(plus_btn, 0, 0);
        lv_obj_t * plus_lbl = lv_label_create(plus_btn);
        lv_label_set_text(plus_lbl, "+");
        lv_obj_set_style_text_font(plus_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(plus_lbl, sol(WHITE), 0);
        lv_obj_center(plus_lbl);
        lv_obj_add_event_cb(plus_btn, adv_fan_step_cb, LV_EVENT_CLICKED, (void*)(intptr_t)1);
    }

    /* ---------- 第2行: 语言卡(左) + USB调试卡(右, 仅调试版) ---------- */
    {
        lv_obj_t * lang_card;
        lv_obj_t * lang_title;
        int j;
        lv_coord_t lang_w = 464; /* 发布版: 语言卡占满整行 */
        int lang_title_y = 23;
        int lang_btn_x0 = 250;
        int lang_btn_y = 19;

        lang_card = lv_obj_create(g_advanced_msgbox);
        lv_obj_set_size(lang_card, lang_w, 72);
        lv_obj_set_pos(lang_card, 8, 128);
        lv_obj_set_style_bg_color(lang_card, sol(PANEL), 0);
        lv_obj_set_style_bg_opa(lang_card, 255, 0);
        lv_obj_set_style_border_width(lang_card, 1, 0);
        lv_obj_set_style_border_color(lang_card, sol(LINE), 0);
        lv_obj_set_style_radius(lang_card, 12, 0);
        lv_obj_set_style_pad_all(lang_card, 0, 0);
        lv_obj_clear_flag(lang_card, LV_OBJ_FLAG_SCROLLABLE);

        lang_title = lv_label_create(lang_card);
        lv_label_set_text(lang_title, lang_language());
        lv_obj_set_style_text_font(lang_title, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(lang_title, sol(INK), 0);
        lv_obj_set_pos(lang_title, 14, lang_title_y);

        /* 语言分段: 中 / 繁 / EN, user_data 直接传语言枚举值 */
        for(j = 0; j < 3; j++)
        {
            static const uint8_t lang_map[3] = {LANG_ZH, LANG_ZH_TW, LANG_EN};
            int sel = ((uint8_t)language_get() == lang_map[j]) ? 1 : 0;
            lv_obj_t * lb;
            lv_obj_t * lb_lbl;

            lb = lv_btn_create(lang_card);
            lv_obj_set_style_bg_color(lb,sol(ACTION),0); lv_obj_set_style_shadow_width(lb,0,0); lv_obj_set_style_pad_all(lb,0,0);
            lv_obj_set_size(lb, 62, 34);
            lv_obj_set_pos(lb, lang_btn_x0 + j * 70, lang_btn_y);
            lv_obj_set_style_bg_color(lb, sol(sel?ACTION:SOFT), 0);
            lv_obj_set_style_bg_color(lb, sol(WARN), LV_STATE_PRESSED);
            lv_obj_set_style_radius(lb, 8, 0);
            lv_obj_set_style_shadow_width(lb, 0, 0);

            lb_lbl = lv_label_create(lb);
            lv_label_set_text(lb_lbl, (j == 0) ? "\xE4\xB8\xAD" : ((j == 1) ? "\xE7\xB9\x81" : "EN"));
            lv_obj_set_style_text_font(lb_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
            lv_obj_set_style_text_color(lb_lbl, sol(sel?WHITE:INK), 0);
            lv_obj_center(lb_lbl);

            lv_obj_add_event_cb(lb, adv_lang_btn_cb, LV_EVENT_CLICKED, (void*)(intptr_t)lang_map[j]);
        }
    }


    /* ---------- 底部: 保存(粉) / 返回(灰) ---------- */
    save_btn = lv_btn_create(g_advanced_msgbox);
    lv_obj_set_style_bg_color(save_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(save_btn,0,0); lv_obj_set_style_pad_all(save_btn,0,0);
    lv_obj_set_size(save_btn, 226, 36);
    lv_obj_set_pos(save_btn, 8, 276);
    lv_obj_set_style_bg_color(save_btn, sol(ACTION), 0);
    lv_obj_set_style_bg_color(save_btn, sol(WARN), LV_STATE_PRESSED);
    lv_obj_set_style_radius(save_btn, 10, 0);
    lv_obj_set_style_shadow_width(save_btn, 0, 0);
    {
        lv_obj_t * save_lbl = lv_label_create(save_btn);
        lv_label_set_text(save_lbl, lang_save());
        lv_obj_set_style_text_font(save_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(save_lbl, sol(WHITE), 0);
        lv_obj_center(save_lbl);
    }
    lv_obj_add_event_cb(save_btn, advanced_save_cb, LV_EVENT_CLICKED, NULL);

    cancel_btn = lv_btn_create(g_advanced_msgbox);
    lv_obj_set_style_bg_color(cancel_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(cancel_btn,0,0); lv_obj_set_style_pad_all(cancel_btn,0,0);
    lv_obj_set_size(cancel_btn, 226, 36);
    lv_obj_set_pos(cancel_btn, 246, 276);
    lv_obj_set_style_bg_color(cancel_btn, sol(WARN), 0);
    lv_obj_set_style_bg_color(cancel_btn, sol(WARN), LV_STATE_PRESSED);
    lv_obj_set_style_radius(cancel_btn, 10, 0);
    lv_obj_set_style_shadow_width(cancel_btn, 0, 0);
    {
        lv_obj_t * cancel_lbl = lv_label_create(cancel_btn);
        lv_label_set_text(cancel_lbl, lang_back());
        lv_obj_set_style_text_font(cancel_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
        lv_obj_set_style_text_color(cancel_lbl, sol(WHITE), 0);
        lv_obj_center(cancel_lbl);
    }
    lv_obj_add_event_cb(cancel_btn, advanced_cancel_cb, LV_EVENT_CLICKED, NULL);
}

/* 保存键回调 */
static void advanced_save_cb(lv_event_t * e)
{
    (void)e;
    uint8_t changed = 0;
    if(usb_upgrade_enabled(g_sys_config.reserved_bri[0])!=usb_draft){
        solis_balance_t b=solis_get_balance();
        g_sys_config.reserved_bri[0]=display_slot(b.blue,b.green,usb_draft);
        changed=1;
    }
    /* 风扇启动温度: 保存时提交并启用风扇 */
    if(g_fan_on_temp != g_sys_config.fan_on_temp) {
        g_sys_config.fan_on_temp = g_fan_on_temp;
        g_sys_config.fan_enable = 1;
        changed = 1;
    }
    if(changed) {
        sys_config_save();
        sys_config_flush_now(); /* 立刻落盘, 后面可能跟着复位 */
    }
    /* 无论是否有改动, 保存都关闭本页 */
    advanced_diag_close();
    if(g_advanced_msgbox) { lv_scr_load(settings_scr); lv_obj_del(g_advanced_msgbox); g_advanced_msgbox = NULL; }

}

static void advanced_cancel_cb(lv_event_t * e)
{
    (void)e;
    advanced_diag_close();
    if(g_advanced_msgbox) {
        lv_scr_load(settings_scr); lv_obj_del(g_advanced_msgbox);
        g_advanced_msgbox = NULL;
    }
}
/* ---------- 固件升级触发 ---------- */
/* 跳转标志B地址(跟IAP约定一致, 独立2KB扇区) */
#define IAP_JUMP_FLAG_ADDR   0x0839E000
#define IAP_JUMP_FLAG        0x4A554150

/* 触发固件升级: 清跳转标志B后复位; IAP看标志B, 清了留IAP, 没清跳APP */
void firmware_upgrade_trigger(void)
{
    /* 清标志B: 整扇区擦成0xFFFFFFFF */
    flash_unlock();
    flash_sector_erase(IAP_JUMP_FLAG_ADDR);
    flash_lock();

    /* 延时1s让UI把升级提示显示出来 */
    vTaskDelay(pdMS_TO_TICKS(1000));

    NVIC_SystemReset();
}

/* 返回主屏幕(供外部模块调用) */
void bg_selector_back_to_main(void)
{
    /* 直接加载主屏幕(主屏幕未注册时,返回当前屏幕) */
    lv_scr_load((s_main_screen != NULL) ? s_main_screen : lv_scr_act());
}
/* 返回设置菜单(供BQ配置页面等调用): 重新创建设置菜单, SOC页面等外部模块可跳转至此 */
void bg_selector_back_to_settings(void)
{
    bg_selector_open_menu(); /* 菜单可能已被关过, 得重建 */
    if(settings_scr != NULL) lv_scr_load(settings_scr);
}

#ifdef SOLIS_SIM
void check_settings(void){
 load_power_config();current_brightness=load_brightness();
 bg_selector_open_menu();snap("settings");
 open_brightness_dialog();snap("light");bright_cancel_cb(NULL);
 lv_event_send(lv_obj_get_child(settings_scr,1),LV_EVENT_CLICKED,NULL);
 if(lv_scr_act()!=power_type_msgbox)abort();
 snap("power");power_type_cancel_cb(NULL);
 open_advanced_dialog();snap("advanced");
 unsigned saves=sim_config_saves;
 tap_at(373,84);
 if(!usb_draft)abort();
 advanced_cancel_cb(NULL);
 open_advanced_dialog();
 if(usb_draft||sim_config_saves!=saves)abort();
 tap_at(373,84);tap_at(88,296);
 if(!usb_upgrade_enabled(g_sys_config.reserved_bri[0])||sim_config_saves!=saves+1)abort();
 open_advanced_dialog();
 if(!usb_draft)abort();
 tap_at(373,84);tap_at(88,296);
 if(usb_upgrade_enabled(g_sys_config.reserved_bri[0])||sim_config_saves!=saves+2)abort();
 open_advanced_dialog();open_upgrade_confirm_dialog();snap("upgrade");upgrade_confirm_cancel_cb(NULL);advanced_cancel_cb(NULL);
 lv_event_send(lv_obj_get_child(settings_scr,2),LV_EVENT_CLICKED,NULL);
 if(settings_scr)abort();
 check_bq();
}
#endif
