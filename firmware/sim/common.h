#include "bg_selector.h"
void snap(const char*);
void run_pages(void);
void check_settings(void);
void check_styles(void);
void verify_pack_power(void);
void check_apple_ports(void);
void check_bq(void);
void check_chart(void);
void check_ports(void);
void verify_cells(unsigned,unsigned,const char*);
void tap_cell_strip(void);
void check_water(void);
void water_bounds(lv_area_t *);
void next_theme(void);
void check_theme_config(void);
extern unsigned sim_config_saves;
void check_port_states(void);
void verify_ports(unsigned mask);
void check_missing_temp(void);
void color_reference(void);

void check_internal_home(void);
