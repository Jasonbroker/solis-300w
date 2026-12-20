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
_Bool developer_request(void){sim_requests++;return sim_request_ok;}
int NVIC_SystemReset(void){sim_resets++;return 0;}
int TMR1_SetCh1Duty(void){return 0;}
int battery_soc_ui_pause(void){return 0;}
int battery_soc_ui_resume(void){return 0;}
int bq40z80_charger_present(void){return 0;}
int bq_config_get_bal_cfg(void){return 0;}
int bq_config_get_bal_delta(void){return 0;}
int bq_config_get_bal_intv(void){return 0;}
int bq_config_get_bal_rsoc(void){return 0;}
int bq_config_get_bal_slpt(void){return 0;}
int bq_config_get_bal_t1(void){return 0;}
int bq_config_get_bal_t26(void){return 0;}
int bq_config_get_bal_t7(void){return 0;}
int bq_config_get_board_offset(void){return 0;}
int bq_config_get_cap_gain(void){return 0;}
int bq_config_get_cc_gain(void){return 0;}
int bq_config_get_cc_offset(void){return 0;}
int bq_config_get_cell_cnt(void){return 0;}
int bq_config_get_cell_gain(void){return 0;}
int bq_config_get_chg_volt(void){return 0;}
int bq_config_get_chgc_dly(void){return 0;}
int bq_config_get_chgc_rd(void){return 0;}
int bq_config_get_chgc_rec(void){return 0;}
int bq_config_get_chgc_thr(void){return 0;}
int bq_config_get_cov_dly(void){return 0;}
int bq_config_get_cov_mv(void){return 0;}
int bq_config_get_cov_rec(void){return 0;}
int bq_config_get_cuv_dly(void){return 0;}
int bq_config_get_cuv_mv(void){return 0;}
int bq_config_get_cuv_rec(void){return 0;}
int bq_config_get_design_cap(void){return 0;}
int bq_config_get_design_cwh(void){return 0;}
int bq_config_get_design_volt(void){return 0;}
int bq_config_get_live_cell1(void){return 0;}
int bq_config_get_live_cur(void){return 0;}
int bq_config_get_live_pack(void){return 0;}
int bq_config_get_live_seq(void){return 0;}
int bq_config_get_oc_thr(void){return 0;}
int bq_config_get_occ1(void){return 0;}
int bq_config_get_occ1_dly(void){return 0;}
int bq_config_get_occ2(void){return 0;}
int bq_config_get_occ2_dly(void){return 0;}
int bq_config_get_ocd1(void){return 0;}
int bq_config_get_ocd1_dly(void){return 0;}
int bq_config_get_ocd2(void){return 0;}
int bq_config_get_ocd2_dly(void){return 0;}
int bq_config_get_open_seq(void){return 0;}
int bq_config_get_otc(void){return 0;}
int bq_config_get_otc_dly(void){return 0;}
int bq_config_get_otc_rec(void){return 0;}
int bq_config_get_otd(void){return 0;}
int bq_config_get_otd_dly(void){return 0;}
int bq_config_get_otd_rec(void){return 0;}
int bq_config_get_otf(void){return 0;}
int bq_config_get_otf_dly(void){return 0;}
int bq_config_get_otf_rec(void){return 0;}
int bq_config_get_pack_gain(void){return 0;}
int bq_config_get_pchgc_dly(void){return 0;}
int bq_config_get_pchgc_rd(void){return 0;}
int bq_config_get_pchgc_rec(void){return 0;}
int bq_config_get_pchgc_thr(void){return 0;}
int bq_config_get_qmax(void){return 0;}
int bq_config_get_req_all(void){return 0;}
int bq_config_get_req_pre(void){return 0;}
int bq_config_get_scale(void){return 0;}
int bq_config_get_scc_mv(void){return 0;}
int bq_config_get_scc_us(void){return 0;}
int bq_config_get_scd1_mv(void){return 0;}
int bq_config_get_scd1_us(void){return 0;}
int bq_config_get_scd2_mv(void){return 0;}
int bq_config_get_scd2_us(void){return 0;}
int bq_config_get_scd_rec(void){return 0;}
int sim_bq_state,sim_bq_writes;
int bq_config_get_status(void){return sim_bq_state;}
int bq_config_get_t3_temp(void){return 0;}
int bq_config_get_term_volt(void){return 0;}
int bq_config_get_ts2_mode(void){return 0;}
int bq_config_get_wr_seq(void){return 0;}
int bq_config_preflight(void){return 0;}
int bq_config_request_close(void){return 0;}
int bq_config_request_live_read(void){return 0;}
int bq_config_request_open(void){return 0;}
int bq_config_request_probe(void){return 0;}
int bq_config_request_reset(void){return 0;}
int bq_config_request_write(void){sim_bq_writes++;return 0;}
int bq_config_set_password(void){return 0;}
int dc_ctrl_curr_dec(void){return 0;}
int dc_ctrl_curr_inc(void){return 0;}
int dc_ctrl_set_output(void){return 0;}
int dc_ctrl_set_volt(void){return 0;}
int dc_ctrl_volt_dec(void){return 0;}
int dc_ctrl_volt_inc(void){return 0;}
int ertc_set_datetime(void){return 0;}
int ertc_update_time(void){return 0;}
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
unsigned char g_bq_detect_req[512];
unsigned char g_spi_flash_ready[512];
void input_ctrl_set_dc_in(uint8_t n){}
void input_ctrl_set_mppt(uint8_t n){}
int pvPortMalloc(void){return 0;}
int refresh_label_vin_tishi_lang(void){return 0;}
int sleep_ctrl_get_screen_timeout(void){return 0;}
int sleep_ctrl_get_sleep_timeout(void){return 0;}
int sleep_ctrl_on_activity(void){return 0;}
int sleep_ctrl_set_screen_timeout(void){return 0;}
int sleep_ctrl_set_sleep_timeout(void){return 0;}
int soc_reset_for_mode_switch(void){return 0;}
int spi_flash_sector_erase(void){return 0;}
int spi_flash_write(void){return 0;}
int sys_config_flush_now(void){return 0;}
unsigned sim_config_saves;
void sys_config_save(void){sim_config_saves++;}
int usb_msc_disable(void){return 0;}
int usb_msc_enable(void){return 0;}
int usb_msc_get_state(void){return 0;}
int vPortFree(void){return 0;}
int vTaskDelay(void){return 0;}
int wdt_counter_reload(void){return 0;}
