#pragma once
#include "lvgl.h"

// Only development builds expose the panel calibration tools.
#ifndef SOLIS_DEV_MODE
#define SOLIS_DEV_MODE 0
#endif
#if SOLIS_DEV_MODE != 0 && SOLIS_DEV_MODE != 1
#error "SOLIS_DEV_MODE must be 0 or 1"
#endif
enum { PAPER, PANEL, INK, SUB, LINE, GREEN, AMBER, SOFT, ACTION, WARN, WHITE, DANGER, INSET, ACCENT, WATER, GOLD, RED, COUNT };
lv_color_t sol(int role);
void solis_soc(unsigned n);
void solis_port(int i,int d,int plug);
void solis_details(lv_event_t *e);
void solis_chart(lv_event_t *e);
void settings_btn_cb(lv_event_t *e);
lv_obj_t *solis_row(lv_obj_t *parent,int x,int y,int w,int h,const char *name,const lv_img_dsc_t *icon,lv_event_cb_t cb,int id);
LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);
LV_FONT_DECLARE(lv_font_OPPO_16);
LV_FONT_DECLARE(lv_font_OPPO_12);

typedef enum { SOLIS_DAY, SOLIS_CLAY, SOLIS_APRICOT, SOLIS_WHEAT,
               SOLIS_GRAPHITE, SOLIS_WALNUT, SOLIS_CARBON, SOLIS_DUNE, SOLIS_THEMES } solis_theme_t;
typedef struct {uint8_t blue,green;} solis_balance_t;
extern const solis_balance_t solis_default_balance;
solis_balance_t solis_get_balance(void);
#if SOLIS_DEV_MODE
void solis_set_balance(solis_balance_t b);
#endif
lv_color_t solis_gray(unsigned value,solis_balance_t draft);
#if SOLIS_DEV_MODE
lv_color_t solis_sample(int role,solis_balance_t draft);
#endif
solis_theme_t solis_theme(void);
lv_color_t solis_input_color(solis_theme_t theme,unsigned variant);
lv_color_t solis_swatch(solis_theme_t theme,int role);
void solis_set_theme(solis_theme_t theme);
void solis_totals(float input,float output);
void solis_back(lv_obj_t*,lv_event_cb_t,int,int,int,int);

void solis_live(float watts,bool measured,bool valid,unsigned minutes,unsigned health,const int ntc[6],const int ic[3],bool fan);

void solis_home_cells(int32_t ma);
void solis_detail_cells(lv_obj_t *const values[6],lv_obj_t *status);

enum { SOLIS_ORIGINAL, SOLIS_VIVID, SOLIS_WARM, SOLIS_IVORY, SOLIS_SURFACES };
static inline bool solis_white_editable(unsigned s){
    return s==SOLIS_VIVID || s==SOLIS_WARM;
}
unsigned solis_surface(void);
lv_color_t solis_native(unsigned index,int role);
enum { SOLIS_WHITES=6 };
#if SOLIS_DEV_MODE
void solis_set_surface(unsigned index);
unsigned solis_white_index(void);
lv_color_t solis_white_sample(unsigned index);
void solis_set_white(unsigned index);
#endif
