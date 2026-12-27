#pragma once
#if defined(SOLIS_SERVICES) || (defined(SOLIS_SIM) && defined(SOLIS_DEV_SLOT))
#define SOLIS_PANEL 1
#define SOLIS_BUILD_NUMBER 106
#define SOLIS_STRINGIFY_INNER(x) #x
#define SOLIS_STRINGIFY(x) SOLIS_STRINGIFY_INNER(x)
#define SOLIS_APP_VERSION "v0.3.1-beta.1+" SOLIS_STRINGIFY(SOLIS_BUILD_NUMBER)
#elif defined(SOLIS_BQ_PACED)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+56"
#elif defined(SOLIS_BQ_DEADLINE)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+55"
#elif defined(SOLIS_BQ_PROFILE)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+54"
#elif defined(SOLIS_SW1_COMPLETION)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+53"
#elif defined(SOLIS_SW1_GUARD)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+52"
#elif defined(SOLIS_BUS_PROFILE)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+51"
#elif defined(SOLIS_SCHEDULED)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+50"
#elif defined(SOLIS_SW1_SAMPLE)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+49"
#elif defined(SOLIS_SW1_GAP)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+48"
#elif defined(SOLIS_SW1_TRACE)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+46"
#elif defined(SOLIS_SW1_PROBE)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+45"
#elif defined(SOLIS_BETA)
#define SOLIS_APP_VERSION "v0.3.0-beta.2+44"
#else
#define SOLIS_APP_VERSION "v0.2.2"
#endif
#if defined(SOLIS_DEV_SLOT) && defined(SOLIS_BOOT_TRACE)
#define SOLIS_VERSION SOLIS_APP_VERSION " Next BL-B TRACE"
#elif defined(SOLIS_DEV_SLOT) && SOLIS_DEV_SLOT==0
#define SOLIS_VERSION SOLIS_APP_VERSION " Next BL-A"
#elif defined(SOLIS_DEV_SLOT)
#define SOLIS_VERSION SOLIS_APP_VERSION " Next BL-B"
#else
#define SOLIS_VERSION SOLIS_APP_VERSION
#endif
#include "lvgl.h"
#include <string.h>

#define SOLIS_COUNTDOWN_FORMAT "%u秒断电 点屏取消"

// LVGL 8 frees the previous string and invalidates even identical text.
static inline void home_text(lv_obj_t *label,const char *text){
    const char *old=lv_label_get_text(label);
    if(!old || strcmp(old,text))lv_label_set_text(label,text);
}

// Only development builds expose the panel calibration tools.
#ifndef SOLIS_DEV_MODE
#define SOLIS_DEV_MODE 0
#endif
#if SOLIS_DEV_MODE != 0 && SOLIS_DEV_MODE != 1
#error "SOLIS_DEV_MODE must be 0 or 1"
#endif
enum { PAPER, PANEL, INK, SUB, LINE, GREEN, AMBER, SOFT, ACTION, WARN, WHITE, DANGER, INSET, ACCENT, WATER, GOLD, RED, COUNT };
lv_color_t sol(int role);
#ifdef SOLIS_PANEL
void solis_incident_tick(void);
void solis_core_temperature(int tenths);
void solis_meter_plot(lv_event_t *event);
bool solis_fan_command(void);
void solis_incident_log(lv_event_t *e);
void solis_energy_log(lv_event_t *e);
void solis_port_log(lv_event_t *e);
void solis_clock_open(lv_event_t *e);
LV_FONT_DECLARE(meter_12);
LV_FONT_DECLARE(meter_14);
LV_FONT_DECLARE(meter_16);
LV_FONT_DECLARE(meter_20);
LV_FONT_DECLARE(meter_24);
LV_FONT_DECLARE(meter_28);
LV_FONT_DECLARE(meter_32);
LV_FONT_DECLARE(meter_36);
// Fixed-purpose subsets. Other text needs a general-purpose font.
LV_FONT_DECLARE(solis_countdown_20);
LV_FONT_DECLARE(solis_number_36);
#else
LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_20);
#define solis_countdown_20 lv_font_SourceHanSerifSC_Regular_20
#define solis_number_36 lv_font_montserrat_36
#endif
#include "ui/style.h"
void solis_soc(unsigned n);
void solis_port(int i,int d,int plug);
void solis_details(lv_event_t *e);
void solis_chart(lv_event_t *e);
void settings_btn_cb(lv_event_t *e);
void solis_bq_mount(lv_obj_t *pane);
void solis_bq_leave(void);
void solis_bq_page(void);
LV_FONT_DECLARE(lv_font_OPPO_16);
LV_FONT_DECLARE(lv_font_OPPO_12);

typedef enum { SOLIS_DAY, SOLIS_CLAY, SOLIS_APRICOT, SOLIS_WHEAT,
               SOLIS_GRAPHITE, SOLIS_WALNUT, SOLIS_CARBON, SOLIS_DUNE, SOLIS_THEMES } solis_theme_t;
typedef struct {uint8_t blue,green;} solis_balance_t;
extern const solis_balance_t solis_default_balance;
solis_balance_t solis_get_balance(void);
#if SOLIS_DEV_MODE
void solis_set_balance(solis_balance_t b);
lv_color_t solis_gray(unsigned value,solis_balance_t draft);
lv_color_t solis_sample(int role,solis_balance_t draft);
#endif
solis_theme_t solis_theme(void);
lv_color_t solis_input_color(solis_theme_t theme,unsigned variant);
lv_color_t solis_swatch(solis_theme_t theme,int role);
void solis_set_theme(solis_theme_t theme);
void solis_totals(float input,float output);
void solis_back(lv_obj_t*,lv_event_cb_t,int,int,int,int);
lv_obj_t *solis_switch(lv_obj_t *parent);

void solis_live(float watts,bool measured,bool valid,unsigned minutes,unsigned health,const int ntc[6],const int ic[3],bool fan);

void solis_home_cells(int32_t ma);
void solis_detail_cells(lv_obj_t *const values[6],lv_obj_t *status);

enum { SOLIS_ORIGINAL, SOLIS_VIVID, SOLIS_WARM, SOLIS_IVORY, SOLIS_SURFACES };
static inline bool solis_white_editable(unsigned s){
    return s==SOLIS_VIVID || s==SOLIS_WARM;
}
unsigned solis_surface(void);
enum { SOLIS_WHITES=6 };
#if SOLIS_DEV_MODE
void solis_set_surface(unsigned index);
lv_color_t solis_native(unsigned index,int role);
unsigned solis_white_index(void);
lv_color_t solis_white_sample(unsigned index);
void solis_set_white(unsigned index);
#endif

const char *solis_tr(const char *zh,const char *tw,const char *en);
const lv_font_t *solis_menu_font(void);
void solis_recording(bool on);
void solis_port_sample(const float watts[4],const uint8_t connected[4]);
int receiver_dialog(unsigned state,unsigned suffix,unsigned version,unsigned slot,unsigned progress);
void solis_confirm(const char *title,const char *message,void (*accept)(void));
bool solis_modal_active(void);
#ifdef SOLIS_SIM
void solis_test_answer(bool accept);
#endif
