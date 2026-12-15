#include "solis.h"
/* 电池电压曲线图. 布局: 上480x150曲线图 | 左下300x170表格 | 右下180x170按钮区
 * 按钮全平铺在右下区, 采样间隔1~10分钟可选
 * LVGL操作只在GUI任务里做; 记录跨页面持续, 休眠触发时停止并保存 */

#include "voltage_chart.h"
#include "lvgl.h"
#include "language.h"
#include "sys_config.h"
#include "SW6306.h"
#include "INA226.h"
#include "gui_guider.h"
#include "FreeRTOS.h"
#include "task.h"
#include "at32f435_437_flash.h"
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);

vc_state_t g_vc_state;
extern INA226 ina226_dev;

/* UI对象 */
static lv_obj_t * chart_screen = NULL;
static lv_obj_t * chart_area = NULL; /* 上方曲线图 480x150 */
static lv_obj_t * curve_line = NULL;
static lv_obj_t * data_list = NULL; /* 左下表格 300x170 */
static lv_obj_t * btn_panel = NULL; /* 右下按钮区 180x170 */
static lv_obj_t * record_btn = NULL;
static lv_obj_t * prev_btn = NULL;
static lv_obj_t * next_btn = NULL;
static lv_obj_t * latest_btn = NULL;
static lv_obj_t * interval_label = NULL;
static lv_obj_t * interval_minus_btn = NULL;
static lv_obj_t * interval_plus_btn = NULL;
static lv_obj_t * group_label = NULL;
static lv_obj_t * info_label = NULL;

/* 持久化点数组 */
static lv_point_t vc_line_points[VC_MAX_POINTS];

/* 绘图区参数: 左边30px给Y轴标签,底部15px给X轴标签 */
#define CHART_X_OFFSET    30 /* Y轴标签宽度 */
#define CHART_Y_OFFSET    15 /* X轴标签高度 */
#define CHART_DRAW_W      450 /* 绘图区宽 = 480-30 */
#define CHART_DRAW_H      135 /* 绘图区高 = 150-15 */

/* 栅格点数组: 绘图区450x135, 45×27 像素一格 */

#define GRID_V_COUNT  9
#define GRID_H_COUNT  4
#define GRID_TOTAL_LINES (GRID_V_COUNT + GRID_H_COUNT)
static lv_point_t grid_points[GRID_TOTAL_LINES * 2];

/* 坐标轴线点数组 */
static lv_point_t axis_y_points[2]; /* Y轴线 */
static lv_point_t axis_x_points[2]; /* X轴线 */
/* Y轴刻度标签文本缓冲区 */
static char y_label_buf[4][16];
/* X轴刻度标签文本缓冲区 */
static char x_label_buf[5][24];

/* Flash存当前组数据点: 元数据2B + volt_mv[512]=1024B + cap_uah[512]=2048B = 3084B
 * AT32F435 Bank2扇区=2KB, 要擦2个扇区(0x0839F000+0x0839F800) */
#define VC_FLASH_ADDR           0x0839F000U
#define VC_FLASH_SECTOR_SIZE    2048U /* Bank2扇区大小 */
#define VC_FLASH_SECTORS        2 /* 3084B要占2个扇区 */
#define VC_FLASH_MAGIC          0x56434801U

typedef struct {
    uint32_t magic; /* 魔数校验 */
    uint8_t  cur_group; /* 当前组号 */
    uint8_t  reserved1; /* 对齐填充 */
    uint16_t point_count; /* 数据点数量 */
    int32_t  cap_accum_uah; /* 累计容量 */
    int16_t  volt_mv[VC_MAX_POINTS]; /* 电压值数组(mV) */
    int32_t  cap_uah[VC_MAX_POINTS]; /* 容量值数组(uAh) */
} vc_flash_data_t;

static uint8_t g_interval_min = 1;
/* Flash写入缓冲区,用静态全局变量避免占用任务栈(aux任务栈仅2KB) */
static vc_flash_data_t g_flash_buf;

/* 内部函数 */
static void create_chart_screen(void);
static void create_grid(void);
static void update_curve_only(void);
static void refresh_data_list(void);
static void update_info_label(void);
static void update_interval_label(void);
static void return_btn_cb(lv_event_t * e);
static void record_btn_cb(lv_event_t * e);
static void prev_btn_cb(lv_event_t * e);
static void next_btn_cb(lv_event_t * e);
static void latest_btn_cb(lv_event_t * e);

static void interval_minus_cb(lv_event_t * e);
static void update_nav_buttons_state(void); /* 更新上一组/下一组按钮禁用状态 */
static void interval_plus_cb(lv_event_t * e);
static void save_to_flash(void);
static void load_from_flash(void);

void voltage_chart_init(void)
{
    memset(&g_vc_state, 0, sizeof(g_vc_state));
    load_from_flash();
}

void voltage_chart_open(void)
{
    if(chart_screen != NULL) {
        lv_scr_load(chart_screen);
        return;
    }
    create_chart_screen();
    lv_scr_load(chart_screen);
    create_grid();
    lv_obj_move_foreground(curve_line);
    update_curve_only();
    refresh_data_list();
    update_info_label();
    update_interval_label();

}

void voltage_chart_close(void)
{
    /* 先删除chart_screen及其所有子对象,再清空指针 */
    /* 不停止记录,记录跨页面持续 */
    if(chart_screen != NULL)
    {
        lv_obj_del(chart_screen);
        chart_screen = NULL;
    }
    chart_area = NULL;
    curve_line = NULL;
    data_list = NULL;
    btn_panel = NULL;
    record_btn = NULL;
    prev_btn = NULL;
    next_btn = NULL;
    latest_btn = NULL;
    interval_label = NULL;
    interval_minus_btn = NULL;
    interval_plus_btn = NULL;
    group_label = NULL;
    info_label = NULL;

}

/* 休眠触发时调用,停止记录并保存数据到Flash */
void voltage_chart_stop_and_save(void)
{
    if(g_vc_state.recording)
    {
        g_vc_state.recording = 0;
        save_to_flash();
    }
}

/* 建页面: 上480x150曲线图, 左下300x170表格, 右下180x170按钮区(5行布局) */
static void create_chart_screen(void)
{
    chart_screen = lv_obj_create(NULL);
    lv_obj_set_size(chart_screen, 480, 320);
    lv_obj_set_style_bg_color(chart_screen, sol(PAPER), 0);
    lv_obj_set_style_bg_opa(chart_screen, 255, 0);
    lv_obj_set_scrollbar_mode(chart_screen, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(chart_screen, LV_OBJ_FLAG_SCROLLABLE);

    chart_area = lv_obj_create(chart_screen);
    lv_obj_set_size(chart_area, 480, 150);
    lv_obj_align(chart_area, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(chart_area, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(chart_area, 255, 0);
    lv_obj_set_style_border_width(chart_area, 1, 0);
    lv_obj_set_style_border_color(chart_area, sol(LINE), 0);
    lv_obj_set_style_pad_all(chart_area, 0, 0);
    lv_obj_clear_flag(chart_area, LV_OBJ_FLAG_SCROLLABLE);

    curve_line = lv_line_create(chart_area);
    lv_obj_set_style_line_color(curve_line, sol(ACCENT), 0);
    lv_obj_set_style_line_width(curve_line, 2, 0);
    lv_obj_set_style_line_opa(curve_line, 255, 0);

    data_list = lv_obj_create(chart_screen);
    lv_obj_set_size(data_list, 300, 170);
    lv_obj_align(data_list, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(data_list, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(data_list, 255, 0);
    lv_obj_set_style_border_width(data_list, 1, 0);
    lv_obj_set_style_border_color(data_list, sol(LINE), 0);
    lv_obj_set_style_pad_all(data_list, 0, 0);
    lv_obj_clear_flag(data_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(data_list, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_scroll_dir(data_list, LV_DIR_VER);

    /* 内部可用宽172(180-2*4), 高162(170-2*4) */
    /* 5行,每行28高,行间距约5 */
    btn_panel = lv_obj_create(chart_screen);
    lv_obj_set_size(btn_panel, 180, 170);
    lv_obj_align(btn_panel, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_set_style_bg_color(btn_panel, sol(PANEL), 0);
    lv_obj_set_style_bg_opa(btn_panel, 255, 0);
    lv_obj_set_style_border_width(btn_panel, 1, 0);
    lv_obj_set_style_border_color(btn_panel, sol(LINE), 0);
    lv_obj_set_style_pad_all(btn_panel, 4, 0);
    lv_obj_clear_flag(btn_panel, LV_OBJ_FLAG_SCROLLABLE);

    /* 第1行(y=0): 开始/停止记录(75x28)靠左 | 返回(75x28)靠右 */
    record_btn = lv_btn_create(btn_panel);
    lv_obj_set_style_bg_color(record_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(record_btn,0,0); lv_obj_set_style_pad_all(record_btn,0,0);
    lv_obj_set_size(record_btn, 75, 28);
    lv_obj_align(record_btn, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(record_btn, sol(ACTION), 0);
    lv_obj_set_style_radius(record_btn, 4, 0);
    lv_obj_set_style_shadow_width(record_btn, 0, 0);
    lv_obj_t * rec_lbl = lv_label_create(record_btn);
    lv_label_set_text(rec_lbl, LV_SYMBOL_PLAY " REC");
    lv_obj_center(rec_lbl);
    lv_obj_add_event_cb(record_btn, record_btn_cb, LV_EVENT_CLICKED, NULL);

    solis_back(btn_panel,return_btn_cb,97,0,75,28);

    /* 第2行(y=33): 上一组(75x28)靠左 | 下一组(75x28)靠右 */
    /* 正在记录时禁用(变灰) */
    prev_btn = lv_btn_create(btn_panel);
    lv_obj_set_style_bg_color(prev_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(prev_btn,0,0); lv_obj_set_style_pad_all(prev_btn,0,0);
    lv_obj_set_size(prev_btn, 75, 28);
    lv_obj_align(prev_btn, LV_ALIGN_TOP_LEFT, 0, 33);
    lv_obj_set_style_bg_color(prev_btn, sol(ACTION), 0);
    lv_obj_set_style_radius(prev_btn, 4, 0);
    lv_obj_set_style_shadow_width(prev_btn, 0, 0);
    lv_obj_set_style_bg_color(prev_btn, sol(LINE), LV_STATE_DISABLED);
    lv_obj_set_style_text_color(prev_btn, sol(SUB), LV_STATE_DISABLED);
    lv_obj_t * prev_lbl = lv_label_create(prev_btn);
    lv_label_set_text(prev_lbl, LV_SYMBOL_UP " Prev");
    lv_obj_center(prev_lbl);
    lv_obj_add_event_cb(prev_btn, prev_btn_cb, LV_EVENT_CLICKED, NULL);

    next_btn = lv_btn_create(btn_panel);
    lv_obj_set_style_bg_color(next_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(next_btn,0,0); lv_obj_set_style_pad_all(next_btn,0,0);
    lv_obj_set_size(next_btn, 75, 28);
    lv_obj_align(next_btn, LV_ALIGN_TOP_LEFT, 97, 33);
    lv_obj_set_style_bg_color(next_btn, sol(ACTION), 0);
    lv_obj_set_style_radius(next_btn, 4, 0);
    lv_obj_set_style_shadow_width(next_btn, 0, 0);
    lv_obj_set_style_bg_color(next_btn, sol(LINE), LV_STATE_DISABLED);
    lv_obj_set_style_text_color(next_btn, sol(SUB), LV_STATE_DISABLED);
    lv_obj_t * next_lbl = lv_label_create(next_btn);
    lv_label_set_text(next_lbl, LV_SYMBOL_DOWN " Next");
    lv_obj_center(next_lbl);
    lv_obj_add_event_cb(next_btn, next_btn_cb, LV_EVENT_CLICKED, NULL);

    /* 第3行(y=66): 组号标签(75x28)靠左 | 最新数据(75x28)靠右 */
    group_label = lv_label_create(btn_panel);
    lv_obj_set_size(group_label, 75, 28);
    lv_obj_align(group_label, LV_ALIGN_TOP_LEFT, 0, 66);
    lv_obj_set_style_bg_color(group_label, sol(SOFT), 0);
    lv_obj_set_style_bg_opa(group_label, 255, 0);
    lv_obj_set_style_text_color(group_label, sol(INK), 0);
    lv_obj_set_style_text_font(group_label, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_pad_all(group_label, 0, 0);
    lv_obj_set_style_text_align(group_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(group_label, 4, 0);
    lv_label_set_text(group_label, "G1:0");

    latest_btn = lv_btn_create(btn_panel);
    lv_obj_set_style_bg_color(latest_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(latest_btn,0,0); lv_obj_set_style_pad_all(latest_btn,0,0);
    lv_obj_set_size(latest_btn, 75, 28);
    lv_obj_align(latest_btn, LV_ALIGN_TOP_LEFT, 97, 66);
    lv_obj_set_style_bg_color(latest_btn, sol(ACTION), 0);
    lv_obj_set_style_radius(latest_btn, 4, 0);
    lv_obj_set_style_shadow_width(latest_btn, 0, 0);
    lv_obj_t * app_lbl = lv_label_create(latest_btn);
    lv_label_set_text(app_lbl, "Latest");
    lv_obj_center(app_lbl);
    lv_obj_add_event_cb(latest_btn, latest_btn_cb, LV_EVENT_CLICKED, NULL);

    /* 第4行(y=99): 间隔-(28x28) | 间隔标签(110x28) | 间隔+(28x28) */
    interval_minus_btn = lv_btn_create(btn_panel);
    lv_obj_set_style_bg_color(interval_minus_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(interval_minus_btn,0,0); lv_obj_set_style_pad_all(interval_minus_btn,0,0);
    lv_obj_set_size(interval_minus_btn, 28, 28);
    lv_obj_align(interval_minus_btn, LV_ALIGN_TOP_LEFT, 0, 99);
    lv_obj_set_style_bg_color(interval_minus_btn, sol(ACTION), 0);
    lv_obj_set_style_radius(interval_minus_btn, 4, 0);
    lv_obj_set_style_shadow_width(interval_minus_btn, 0, 0);
    lv_obj_t * minus_lbl = lv_label_create(interval_minus_btn);
    lv_label_set_text(minus_lbl, "-");
    lv_obj_center(minus_lbl);
    lv_obj_add_event_cb(interval_minus_btn, interval_minus_cb, LV_EVENT_CLICKED, NULL);

    interval_label = lv_label_create(btn_panel);
    lv_obj_set_size(interval_label, 110, 28);
    lv_obj_align(interval_label, LV_ALIGN_TOP_LEFT, 31, 99);
    lv_obj_set_style_bg_color(interval_label, sol(SOFT), 0);
    lv_obj_set_style_bg_opa(interval_label, 255, 0);
    lv_obj_set_style_text_color(interval_label, sol(ACCENT), 0);
    lv_obj_set_style_text_font(interval_label, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_pad_all(interval_label, 0, 0);
    lv_obj_set_style_text_align(interval_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(interval_label, 4, 0);
    lv_label_set_text(interval_label, "1m");

    interval_plus_btn = lv_btn_create(btn_panel);
    lv_obj_set_style_bg_color(interval_plus_btn,sol(ACTION),0); lv_obj_set_style_shadow_width(interval_plus_btn,0,0); lv_obj_set_style_pad_all(interval_plus_btn,0,0);
    lv_obj_set_size(interval_plus_btn, 28, 28);
    lv_obj_align(interval_plus_btn, LV_ALIGN_TOP_LEFT, 144, 99);
    lv_obj_set_style_bg_color(interval_plus_btn, sol(ACTION), 0);
    lv_obj_set_style_radius(interval_plus_btn, 4, 0);
    lv_obj_set_style_shadow_width(interval_plus_btn, 0, 0);
    lv_obj_t * plus_lbl = lv_label_create(interval_plus_btn);
    lv_label_set_text(plus_lbl, "+");
    lv_obj_center(plus_lbl);
    lv_obj_add_event_cb(interval_plus_btn, interval_plus_cb, LV_EVENT_CLICKED, NULL);

    /* 第5行(y=132): 状态标签(172x28) */
    info_label = lv_label_create(btn_panel);
    lv_obj_set_size(info_label, 172, 28);
    lv_obj_align(info_label, LV_ALIGN_TOP_LEFT, 0, 132);
    lv_obj_set_style_bg_color(info_label, sol(SOFT), 0);
    lv_obj_set_style_bg_opa(info_label, 255, 0);
    lv_obj_set_style_text_color(info_label, sol(ACCENT), 0);
    lv_obj_set_style_text_font(info_label, &lv_font_SourceHanSerifSC_Regular_20, 0);
    lv_obj_set_style_pad_all(info_label, 0, 0);
    lv_obj_set_style_text_align(info_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(info_label, 4, 0);
    lv_label_set_text(info_label, "IDLE");
}
/* 坐标轴+栅格: 绘图区x=30~480(宽450) y=0~135(高135)
 * Y轴刻度4.6V/3.9V/3.2V/2.3V, X轴刻度按百分比, 栅格45×27 */
static void create_grid(void)
{
    uint16_t idx = 0;

    /* === Y轴垂直线(亮色) === */
    axis_y_points[0].x = CHART_X_OFFSET;
    axis_y_points[0].y = 0;
    axis_y_points[1].x = CHART_X_OFFSET;
    axis_y_points[1].y = CHART_DRAW_H;
    lv_obj_t * yaxis = lv_line_create(chart_area);
    lv_line_set_points(yaxis, axis_y_points, 2);
    lv_obj_set_style_line_color(yaxis, sol(SUB), 0);
    lv_obj_set_style_line_width(yaxis, 1, 0);

    /* === X轴水平线(亮色) === */
    axis_x_points[0].x = CHART_X_OFFSET;
    axis_x_points[0].y = CHART_DRAW_H;
    axis_x_points[1].x = 480;
    axis_x_points[1].y = CHART_DRAW_H;
    lv_obj_t * xaxis = lv_line_create(chart_area);
    lv_line_set_points(xaxis, axis_x_points, 2);
    lv_obj_set_style_line_color(xaxis, sol(SUB), 0);
    lv_obj_set_style_line_width(xaxis, 1, 0);

    /* === Y轴刻度标签: 4.6V, 3.9V, 3.2V, 2.3V === */
    /* 电压范围2.3V~4.6V, 3等分 -> 4个刻度 */
    {
        const int16_t y_volt[4] = {4600, 3900, 3200, 2300};
        for(int i = 0; i < 4; i++)
        {
            int y = (VC_VOLT_MAX_MV-y_volt[i])*(CHART_DRAW_H-1)/(VC_VOLT_MAX_MV-VC_VOLT_MIN_MV);
            snprintf(y_label_buf[i], sizeof(y_label_buf[i]), "%d.%dV", y_volt[i]/1000, (y_volt[i]%1000)/100);
            lv_obj_t * lbl = lv_label_create(chart_area);
            lv_label_set_text(lbl, y_label_buf[i]);
            lv_obj_set_style_text_color(lbl, sol(INK), 0);
            lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
            lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 0, LV_CLAMP(0, y - 6, 118));
        }
    }

    /* === X轴刻度标签: 显示时间(0, 25%, 50%, 75%, 100%) === */
    {
        for(int i = 0; i < 5; i++)
        {
            int x = CHART_X_OFFSET + CHART_DRAW_W * i / 4;
            snprintf(x_label_buf[i], sizeof(x_label_buf[i]), "%d%%", i * 25);
            lv_obj_t * lbl = lv_label_create(chart_area);
            lv_label_set_text(lbl, x_label_buf[i]);
            lv_obj_set_style_text_color(lbl, sol(INK), 0);
            lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
            lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, i==4?441:x - 10, CHART_DRAW_H);
        }
    }

    /* === 栅格: 垂直线 === */
    for(int x = CHART_X_OFFSET + 45; x < 480; x += 45)
    {
        grid_points[idx*2].x = x;
        grid_points[idx*2].y = 0;
        grid_points[idx*2+1].x = x;
        grid_points[idx*2+1].y = CHART_DRAW_H;
        lv_obj_t * gl = lv_line_create(chart_area);
        lv_line_set_points(gl, &grid_points[idx*2], 2);
        lv_obj_set_style_line_color(gl, sol(LINE), 0);
        lv_obj_set_style_line_width(gl, 1, 0);
        lv_obj_set_style_line_opa(gl, 150, 0);
        idx++;
    }

    /* === 栅格: 水平线 === */
    for(int y = 27; y < CHART_DRAW_H; y += 27)
    {
        grid_points[idx*2].x = CHART_X_OFFSET;
        grid_points[idx*2].y = y;
        grid_points[idx*2+1].x = 480;
        grid_points[idx*2+1].y = y;
        lv_obj_t * gl = lv_line_create(chart_area);
        lv_line_set_points(gl, &grid_points[idx*2], 2);
        lv_obj_set_style_line_color(gl, sol(LINE), 0);
        lv_obj_set_style_line_width(gl, 1, 0);
        lv_obj_set_style_line_opa(gl, 150, 0);
        idx++;
    }
}

/* 更新曲线: 1个点也画(水平线), X按点数均分(30~480px映射0~n-1),
 * Y反向映射2.3V~4.6V到0~135px */
static void update_curve_only(void)
{
    if(curve_line == NULL) return;

    vc_group_t * grp = &g_vc_state.groups[g_vc_state.view_group];
    if(grp->valid == 0 || grp->count == 0)
    {
        lv_line_set_points(curve_line, vc_line_points, 0);
        return;
    }

    uint16_t n = grp->count;
    if(n > VC_MAX_POINTS) n = VC_MAX_POINTS;

    float x_span = (float)(CHART_DRAW_W-3);
    float x_step = (n > 1) ? (x_span / (float)(n - 1)) : 0.0f;
    float y_scale = (float)(CHART_DRAW_H-1) / (float)(VC_VOLT_MAX_MV - VC_VOLT_MIN_MV);

    for(uint16_t i = 0; i < n; i++)
    {
        int16_t v = grp->points[i].volt_mv;
        if(v < VC_VOLT_MIN_MV) v = VC_VOLT_MIN_MV;
        if(v > VC_VOLT_MAX_MV) v = VC_VOLT_MAX_MV;
        if(n == 1)
            vc_line_points[i].x = CHART_X_OFFSET + (lv_coord_t)(x_span / 2.0f);
        else
            vc_line_points[i].x = CHART_X_OFFSET + (lv_coord_t)((float)i * x_step);
        vc_line_points[i].y = CHART_DRAW_H - 1 - (lv_coord_t)((float)(v - VC_VOLT_MIN_MV) * y_scale);
    }

    lv_line_set_points(curve_line, vc_line_points, n);
    lv_obj_move_foreground(curve_line);
}

/* Only materialize the visible rows. The data stays in the original VC group. */
#define VC_ROW_H 21
#define VC_ROWS 8
static lv_obj_t *cells[VC_ROWS][3];
static uint16_t view_count;
static int first_row;
/* LVGL 8 encodes special sizes above 8191. Map 15 scroll pixels to a 21 px
 * screen row so even 512 samples fit with room for the last viewport. */
#define SCROLL_STEP 15

static lv_obj_t *column(lv_obj_t *parent, int col, int row)
{
    const int left[] = {0,58,154}, width[] = {58,96,144};
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_size(label,width[col],VC_ROW_H);
    lv_obj_set_pos(label,left[col],row<0?0:row*VC_ROW_H);
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_set_style_pad_right(label,14,0);
    lv_obj_set_style_pad_top(label,2,0);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_14,0);
    lv_obj_set_style_bg_opa(label,255,0);
    lv_obj_set_style_bg_color(label,sol(row<0?SOFT:row%2?PANEL:PAPER),0);
    lv_obj_set_style_text_color(label,sol(row<0?ACCENT:INK),0);
    return label;
}

static void show_samples(int first)
{
    if(first==first_row) return;
    first_row=first;
    vc_group_t *g=&g_vc_state.groups[g_vc_state.view_group];
    for(int j=0;j<VC_ROWS;j++){
        int i=first+j;
        for(int k=0;k<3;k++){
            lv_obj_t *label=cells[j][k];
            if(i>=view_count) { lv_obj_add_flag(label,LV_OBJ_FLAG_HIDDEN); continue; }
            lv_obj_clear_flag(label,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_y(label,first*SCROLL_STEP+j*VC_ROW_H);
        }
        if(i>=view_count) continue;
        lv_label_set_text_fmt(cells[j][0],"%u",(unsigned)(i+1));
        lv_label_set_text_fmt(cells[j][1],"%d",(int)g->points[i].volt_mv);
        lv_label_set_text_fmt(cells[j][2],"%d",(int)(g->points[i].cap_uah/1000));
    }
}
static void table_scroll(lv_event_t *e)
{
    int y=lv_obj_get_scroll_y(lv_event_get_target(e));
    show_samples(y<0?0:y/SCROLL_STEP);
}

static void refresh_data_list(void)
{
    if(!data_list) return;
    lv_obj_clean(data_list);
    vc_group_t *grp=&g_vc_state.groups[g_vc_state.view_group];
    view_count=grp->valid?LV_MIN(grp->count,VC_MAX_POINTS):0;
    const char *title[]={"No.","V (mV)","Cap (mAh)"};
    for(int k=0;k<3;k++)lv_label_set_text(column(data_list,k,-1),title[k]);
    if(!view_count){
        lv_obj_t *empty=lv_label_create(data_list);
        lv_label_set_text(empty,"No data");
        lv_obj_set_style_text_color(empty,sol(SUB),0);
        lv_obj_center(empty);
        return;
    }
    lv_obj_t *scroll=lv_obj_create(data_list);
    lv_obj_remove_style_all(scroll);
    lv_obj_set_size(scroll,298,7*VC_ROW_H);
    lv_obj_set_pos(scroll,0,VC_ROW_H);
    lv_obj_set_scroll_dir(scroll,LV_DIR_VER);
    lv_obj_clear_flag(scroll,LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scrollbar_mode(scroll,LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_t *body=lv_obj_create(scroll);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body,298,7*VC_ROW_H+LV_MAX(0,(int)view_count-7)*SCROLL_STEP);
    lv_obj_clear_flag(body,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    for(int j=0;j<VC_ROWS;j++)
        for(int k=0;k<3;k++)cells[j][k]=column(body,k,j);
    first_row=-1;
    int first=view_count>7?view_count-7:0;
    show_samples(first);
    lv_obj_add_event_cb(scroll,table_scroll,LV_EVENT_SCROLL,NULL);
    lv_obj_scroll_to_y(scroll,first*SCROLL_STEP,LV_ANIM_OFF);
}

static void update_info_label(void)
{
    char buf[32];
    vc_group_t * grp = &g_vc_state.groups[g_vc_state.view_group];
    snprintf(buf, sizeof(buf), "G%u:%u",
             (unsigned)(g_vc_state.view_group + 1),
             (unsigned)grp->count);
    if(group_label) lv_label_set_text(group_label, buf);

    /* Also refresh after automatic stop when the group fills. */
    if(record_btn){
        lv_obj_t *label=lv_obj_get_child(record_btn,0);
        lv_label_set_text(label,g_vc_state.recording?LV_SYMBOL_STOP " STOP":LV_SYMBOL_PLAY " REC");
        lv_obj_set_style_bg_color(record_btn,sol(g_vc_state.recording?WARN:ACTION),0);
    }
    update_nav_buttons_state();
    if(info_label)
    {
        if(g_vc_state.recording)
            lv_label_set_text(info_label, "REC");
        else
            lv_label_set_text(info_label, "IDLE");
    }
}

static void update_interval_label(void)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%um", g_interval_min);
    if(interval_label) lv_label_set_text(interval_label, buf);
}

/* ---------- Flash持久化 ---------- */
static void save_to_flash(void)
{
    /* 保存当前组的实际数据点到Flash */
    /* 使用静态全局缓冲区g_flash_buf,避免3KB局部变量撑爆aux任务栈(仅2KB) */
    memset(&g_flash_buf, 0, sizeof(g_flash_buf));
    g_flash_buf.magic = VC_FLASH_MAGIC;
    g_flash_buf.cur_group = g_vc_state.cur_group;
    vc_group_t * grp = &g_vc_state.groups[g_vc_state.cur_group];
    g_flash_buf.point_count = grp->count;
    g_flash_buf.cap_accum_uah = g_vc_state.cap_accum_uah;
    for(uint16_t i = 0; i < grp->count && i < VC_MAX_POINTS; i++)
    {
        g_flash_buf.volt_mv[i] = grp->points[i].volt_mv;
        g_flash_buf.cap_uah[i] = grp->points[i].cap_uah;
    }

    flash_unlock();
    /* 擦除2个扇区(每个2KB),因为vc_flash_data_t=3084B > 2KB */
    flash_sector_erase(VC_FLASH_ADDR);
    flash_sector_erase(VC_FLASH_ADDR + VC_FLASH_SECTOR_SIZE);
    uint32_t * src = (uint32_t *)&g_flash_buf;
    for(uint32_t i = 0; i < (sizeof(vc_flash_data_t) + 3) / 4; i++)
    {
        flash_word_program(VC_FLASH_ADDR + i * 4, src[i]);
    }
    flash_lock();
}

static void load_from_flash(void)
{
    /* 从Flash恢复当前组的实际数据点 */
    vc_flash_data_t * fdata = (vc_flash_data_t *)VC_FLASH_ADDR;
    if(fdata->magic != VC_FLASH_MAGIC) return;
    if(fdata->cur_group >= VC_MAX_GROUPS) return;
    if(fdata->point_count > VC_MAX_POINTS) return;

    uint8_t g = fdata->cur_group;
    g_vc_state.cur_group = g;
    g_vc_state.view_group = g;
    g_vc_state.cap_accum_uah = fdata->cap_accum_uah;
    g_vc_state.groups[g].valid = 1;
    g_vc_state.groups[g].count = fdata->point_count;
    for(uint16_t i = 0; i < fdata->point_count; i++)
    {
        g_vc_state.groups[g].points[i].volt_mv = fdata->volt_mv[i];
        g_vc_state.groups[g].points[i].cap_uah = fdata->cap_uah[i];
    }
}

static void return_btn_cb(lv_event_t * e)
{
    (void)e;
    /* 先切换回主屏幕,再删除曲线图页面对象(避免删除active screen) */
    /* 不停止记录,记录跨页面持续 */
    extern void bg_selector_back_to_main(void);
    bg_selector_back_to_main();
    voltage_chart_close();
}

static void record_btn_cb(lv_event_t * e)
{
    (void)e;
    if(g_vc_state.recording)
    {
        g_vc_state.recording = 0;
        save_to_flash();
    }
    else
    {
        g_vc_state.cur_group = (g_vc_state.cur_group + 1) % VC_MAX_GROUPS;
        g_vc_state.groups[g_vc_state.cur_group].count = 0;
        g_vc_state.groups[g_vc_state.cur_group].valid = 1;
        g_vc_state.view_group = g_vc_state.cur_group;
        g_vc_state.cap_accum_uah = 0;
        g_vc_state.last_current_tick = xTaskGetTickCount();
        g_vc_state.last_save_tick = xTaskGetTickCount();
        g_vc_state.recording = 1;
    }
    update_info_label();
    update_curve_only();
    refresh_data_list();
}
static void prev_btn_cb(lv_event_t * e)
{
    (void)e;
    /* 正在记录时不允许切换组 */
    if(g_vc_state.recording) return;
    if(g_vc_state.view_group == 0)
        g_vc_state.view_group = VC_MAX_GROUPS - 1;
    else
        g_vc_state.view_group--;
    update_info_label();
    update_curve_only();
    refresh_data_list();
}
static void next_btn_cb(lv_event_t * e)
{
    (void)e;
    /* 正在记录时不允许切换组 */
    if(g_vc_state.recording) return;
    g_vc_state.view_group = (g_vc_state.view_group + 1) % VC_MAX_GROUPS;
    update_info_label();
    update_curve_only();
    refresh_data_list();
}
static void latest_btn_cb(lv_event_t * e)
{
    (void)e;
    g_vc_state.view_group=g_vc_state.cur_group;
    update_info_label();
    update_curve_only();
    refresh_data_list();
}

/* 更新上一组/下一组按钮的禁用状态,记录中禁用 */
static void update_nav_buttons_state(void)
{
    if(prev_btn == NULL || next_btn == NULL) return;
    if(g_vc_state.recording)
    {
        lv_obj_add_state(prev_btn, LV_STATE_DISABLED);
        lv_obj_add_state(next_btn, LV_STATE_DISABLED);
    }
    else
    {
        lv_obj_clear_state(prev_btn, LV_STATE_DISABLED);
        lv_obj_clear_state(next_btn, LV_STATE_DISABLED);
    }
}
static void interval_minus_cb(lv_event_t * e)
{
    (void)e;
    if(g_interval_min > 1)
    {
        g_interval_min--;
        update_interval_label();
    }
}

static void interval_plus_cb(lv_event_t * e)
{
    (void)e;
    if(g_interval_min < 10)
    {
        g_interval_min++;
        update_interval_label();
    }
}

/* 采样, 在aux任务里调: 间隔g_interval_min分钟, 只更新RAM并置need_refresh
 * recording=1就一直采, 跨页面不中断 */
void voltage_chart_task(void)
{
    if(!g_vc_state.recording) return;

    uint32_t now = xTaskGetTickCount();

    /* === 1. 容量累加(每次调用都执行,500ms一次=每秒2次) === */
    uint32_t dt_ms = (now - g_vc_state.last_current_tick) * portTICK_PERIOD_MS;
    g_vc_state.last_current_tick = now;
    /* 限制dt防止异常(如刚启动记录或任务被阻塞恢复后dt过大) */
    if(dt_ms > 5000) dt_ms = 500;

    /* 计算总电流(带符号): 放电为负, 充电为正 (符合BQ40Z80规范) */
    float total_current_a = 0.0f;

    /* SW6306 Dev1: 放电为负, 充电为正 */
    if(SW6306_Dev1.data.sys_state.discharge)
        total_current_a -= SW6306_Dev1.data.adc_data[3];
    else if(SW6306_Dev1.data.sys_state.charge)
        total_current_a += SW6306_Dev1.data.adc_data[3];

    /* SW6306 Dev2: 放电为负, 充电为正 */
    if(SW6306_Dev2.data.sys_state.discharge)
        total_current_a -= SW6306_Dev2.data.adc_data[3];
    else if(SW6306_Dev2.data.sys_state.charge)
        total_current_a += SW6306_Dev2.data.adc_data[3];

    /* SW6306 Dev3: 放电为负, 充电为正 */
    if(SW6306_Dev3.data.sys_state.discharge)
        total_current_a -= SW6306_Dev3.data.adc_data[3];
    else if(SW6306_Dev3.data.sys_state.charge)
        total_current_a += SW6306_Dev3.data.adc_data[3];

    /* INA226: 硬件接线方向和SW6306相反,需取反使方向一致(充电为正,放电为负) */
    total_current_a -= (float)ina226_dev.Result.Current_uA / 1000000.0f;

    /* 累计容量(uAh): 无论充电还是放电,容量都按绝对值递增 */
    /* 电压曲线图X轴是累计通过的电荷量,充电记录和放电记录都从0递增 */
    /* 公式: Q(uAh) = |I(A)| * t(ms) / 3.6 */
    float abs_current_a = (total_current_a >= 0.0f) ? total_current_a : -total_current_a;
    g_vc_state.cap_accum_uah += (int32_t)(abs_current_a * (float)dt_ms / 3.6f);

    /* === 2. 检查是否到达保存时间 === */
    uint32_t save_interval_ms = (uint32_t)g_interval_min * 60 * 1000;
    if((now - g_vc_state.last_save_tick) < pdMS_TO_TICKS(save_interval_ms))
        return;

    g_vc_state.last_save_tick = now;

    /* === 3. 保存数据点到Flash === */
    vc_group_t * grp = &g_vc_state.groups[g_vc_state.cur_group];
    if(grp->count >= VC_MAX_POINTS)
    {
        g_vc_state.recording = 0;
        save_to_flash();
        g_vc_state.need_refresh = 1;
        return;
    }

    /* 采样电压: 使用INA226总线电压(电池总电压),除以电池串数得到单体电压 */
    float batt_v = (float)ina226_dev.Result.BusVoltage_uV / 1000000.0f;
    uint8_t cells = g_sys_config.cell_count;
    if(cells < 2) cells = 2;
    float cell_v = batt_v / (float)cells;
    int16_t volt_mv = (int16_t)(cell_v * 1000.0f);

    grp->points[grp->count].volt_mv = volt_mv;
    grp->points[grp->count].cap_uah = g_vc_state.cap_accum_uah;
    grp->count++;

    save_to_flash();

    g_vc_state.need_refresh = 1;
}

/* UI刷新, 在LVGL任务里调(线程安全) */
void voltage_chart_refresh(void)
{
    if(chart_screen == NULL) return;
    if(!g_vc_state.need_refresh) return;

    g_vc_state.need_refresh = 0;

    update_curve_only();
    update_info_label();

    if(g_vc_state.view_group == g_vc_state.cur_group)
    {
        refresh_data_list();
    }
}
#ifdef SOLIS_SIM
void check_chart(void){
 vc_group_t*g=&g_vc_state.groups[0];g->count=VC_MAX_POINTS;g->valid=1;
 for(int i=0;i<VC_MAX_POINTS;i++){g->points[i].volt_mv=3400+i*8/5+(i%8)*5;g->points[i].cap_uah=i*10000;}
 voltage_chart_open();snap("chart");
 lv_obj_t *scroll=lv_obj_get_child(data_list,-1);
 if(first_row!=505||strcmp(lv_label_get_text(cells[6][0]),"512"))abort();
 lv_obj_scroll_to_y(scroll,0,LV_ANIM_OFF);
 if(first_row!=0)abort();
 lv_obj_scroll_to_y(scroll,200*SCROLL_STEP+10,LV_ANIM_OFF);
 if(first_row!=200)abort();
 next_btn_cb(NULL);
 if(view_count!=0)abort();
 latest_btn_cb(NULL);
 if(first_row!=505)abort();
 return_btn_cb(NULL);
}
#endif
