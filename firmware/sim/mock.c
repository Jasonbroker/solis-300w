#include "at32f435_437.h"
#include "at32f435_437_flash.h"
// Link-only test doubles for hardware calls. Never part of firmware.
int FT6236_Get_ChipID(void){return 0;}
int FT6236_Get_Touch_Data(void){return 0;}
int FT6236_IIC_ReadREG(void){return 0;}
unsigned char FT6236_Instance[512];
unsigned sim_resets,sim_requests,sim_factory_erases;
static uint32_t backup_words[20];
void pwc_battery_powered_domain_access(int enable){(void)enable;}
uint32_t ertc_bpr_data_read(int reg){return backup_words[reg];}
void ertc_bpr_data_write(int reg,uint32_t data){backup_words[reg]=data;}
_Bool sim_request_ok=1;
unsigned sim_switches;
_Bool developer_switch(void){sim_switches++;return sim_request_ok;}
_Bool developer_request(void){sim_requests++;return sim_request_ok;}
int NVIC_SystemReset(void){sim_resets++;return 0;}
int TMR1_SetCh1Duty(void){return 0;}
int battery_soc_ui_pause(void){return 0;}
int battery_soc_ui_resume(void){return 0;}
int bq40z80_charger_present(void){return 0;}
#include "dc_ctrl.h"
volatile uint8_t g_dc_apply_req,g_input_apply_req;
void dc_ctrl_set_curr(uint16_t ma){g_dc_curr_ma=ma;}
void dc_ctrl_curr_dec(uint16_t step){g_dc_curr_ma-=step;}
void dc_ctrl_curr_inc(uint16_t step){g_dc_curr_ma+=step;}
void dc_ctrl_set_output(uint8_t on){g_dc_output_on=on;}
void dc_ctrl_set_volt(uint16_t mv){
    g_dc_volt_mv=mv<DC_VOLT_MIN_MV?DC_VOLT_MIN_MV:mv>DC_VOLT_MAX_MV?DC_VOLT_MAX_MV:mv;
}
void dc_ctrl_volt_dec(uint16_t step){dc_ctrl_set_volt(g_dc_volt_mv-step);}
void dc_ctrl_volt_inc(uint16_t step){dc_ctrl_set_volt(g_dc_volt_mv+step);}
#include "ertc.h"
uint8_t ertc_set_datetime(const ertc_datetime_setting_t *s){
    g_ertc_datetime=(ertc_datetime_t){s->year,s->month,s->day,0,0,s->hour,s->min,s->sec};
    return 1;
}
void ertc_update_time(void){}
int f_close(void){return 0;}
int f_closedir(void){return 0;}
int f_lseek(void){return 0;}
int f_mount(void){return 1;}
int f_open(void){return 0;}
int f_opendir(void){return 0;}
int f_read(void){return 0;}
int f_readdir(void){return 0;}
int flash_lock(void){return 0;}
_Bool sim_erase_ok=1;
int flash_sector_erase(uint32_t address){
    if(address==0x0839e000u)sim_factory_erases++;
    return sim_erase_ok?FLASH_OPERATE_DONE:0;
}
int flash_unlock(void){return 0;}
int flash_word_program(void){return 0;}
volatile uint8_t g_bq_detect_req;
unsigned char g_spi_flash_ready[512];
void input_ctrl_set_dc_in(uint8_t n){g_dc_in_on=n;}
void input_ctrl_set_mppt(uint8_t n){g_mppt_in_on=n;}
int pvPortMalloc(void){return 0;}
int refresh_label_vin_tishi_lang(void){return 0;}
int sleep_ctrl_get_screen_timeout(void){return 0;}
int sleep_ctrl_get_sleep_timeout(void){return 0;}
int sleep_ctrl_on_activity(void){return 0;}
int sleep_ctrl_set_screen_timeout(void){return 0;}
int sleep_ctrl_set_sleep_timeout(void){return 0;}
int soc_reset_for_mode_switch(void){return 0;}
#ifndef SOLIS_DEV_SLOT
int spi_flash_sector_erase(void){return 0;}
int spi_flash_write(void){return 0;}
#endif
int sys_config_flush_now(void){return 0;}
unsigned sim_config_saves;
void sys_config_save(void){sim_config_saves++;}
int usb_msc_disable(void){return 0;}
int usb_msc_enable(void){return 0;}
int usb_msc_get_state(void){return 0;}
int vPortFree(void){return 0;}
int vTaskDelay(void){return 0;}
int wdt_counter_reload(void){return 0;}
