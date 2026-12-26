#pragma once

// The style owns its page layouts and palette picker. Sensor data, gestures
// and the four physical connector hit areas are shared by all styles.
typedef enum { UI_CLASSIC, UI_APPLE,
#ifdef SOLIS_PANEL
    UI_METER,
#endif
    UI_STYLE_COUNT } ui_style_id;
typedef struct {
    uint8_t back_points, back_role, detail_radius, config_radius, chart_radius;
} ui_controls;
ui_style_id solis_style(void);
static inline bool meter_style(void){
#ifdef SOLIS_PANEL
    return solis_style()==UI_METER;
#else
    return false;
#endif
}
const ui_controls *solis_controls(void);
void solis_set_style(ui_style_id id);
bool solis_night(void);
void solis_set_night(bool dark);
lv_color_t solis_apple_color(bool dark,int role);
