// Browser-only in-memory peripherals. No power library, USB or device access.
#include <stdint.h>
#include "lvgl.h"
#include "dc_ctrl.h"
#include "sleep_ctrl.h"
#include "bq_config.h"
#include "sys_config.h"

unsigned sim_config_saves;
unsigned demo_event;
uint8_t demo_brightness=68;
static uint8_t screen_timeout, sleep_timeout;
void lv_fs_fatfs_init(void){}
void sys_config_save(void){sim_config_saves++;}
void sys_config_flush_now(void){}
void TMR1_SetCh1Duty(uint8_t duty){demo_brightness=duty;}
void sleep_ctrl_set_screen_timeout(uint8_t n){screen_timeout=n;}
void sleep_ctrl_set_sleep_timeout(uint8_t n){sleep_timeout=n;}
uint8_t sleep_ctrl_get_screen_timeout(void){return screen_timeout;}
uint8_t sleep_ctrl_get_sleep_timeout(void){return sleep_timeout;}
void refresh_label_vin_tishi_lang(void){}
void soc_reset_for_mode_switch(void){}
int flash_lock(void){return 0;}
int flash_unlock(void){return 0;}
int flash_sector_erase(unsigned addr){return 0;}
int flash_word_program(unsigned addr,unsigned data){return 0;}
int vTaskDelay(unsigned ms){return 0;}
int NVIC_SystemReset(void){demo_event=1;return 0;}

void input_ctrl_set_dc_in(uint8_t n){g_dc_in_on=n;}
void input_ctrl_set_mppt(uint8_t n){g_mppt_in_on=n;}
void dc_ctrl_set_output(uint8_t n){g_dc_output_on=n;}
void dc_ctrl_set_volt(uint16_t n){g_dc_volt_mv=LV_CLAMP(DC_VOLT_MIN_MV,n,DC_VOLT_MAX_MV);}
void dc_ctrl_set_curr(uint16_t n){g_dc_curr_ma=LV_CLAMP(DC_CURR_MIN_MA,n,DC_CURR_MAX_MA);}
void dc_ctrl_volt_inc(uint16_t step){dc_ctrl_set_volt(g_dc_volt_mv+step);}
void dc_ctrl_volt_dec(uint16_t step){dc_ctrl_set_volt(g_dc_volt_mv-step);}
void dc_ctrl_curr_inc(uint16_t step){dc_ctrl_set_curr(g_dc_curr_ma+step);}
void dc_ctrl_curr_dec(uint16_t step){dc_ctrl_set_curr(g_dc_curr_ma-step);}

static bqcfg_status_t state;
static uint8_t wr_seq, live_seq;
static float params[256] = {
    [BQCFG_P_DESIGN_CAP]=12000, [BQCFG_P_QMAX]=12000,
    [BQCFG_P_DESIGN_VOLT]=22200, [BQCFG_P_SCALE]=1, [BQCFG_P_CELL_CNT]=6
};
bqcfg_status_t bq_config_get_status(void){return state;}
void bq_config_preflight(void){}
void bq_config_request_probe(void){}
void bq_config_request_open(void){state=BQCFG_ST_READY;}
void bq_config_request_close(void){state=BQCFG_ST_IDLE;}
void bq_config_request_reset(void){state=BQCFG_ST_IDLE;demo_event=2;}
uint8_t bq_config_set_password(const char *digits,uint8_t len){return 1;}
uint8_t bq_config_request_write(uint8_t id,float value){
    params[id]=value;
    wr_seq++;
    state=BQCFG_ST_WR_OK;
    demo_event=3;
    return 1;
}
uint8_t bq_config_get_wr_seq(void){return wr_seq;}
void bq_config_request_live_read(void){live_seq++;}
uint8_t bq_config_get_live_seq(void){return live_seq;}
int32_t bq_config_get_live_cur(void){return 567;}
int32_t bq_config_get_live_pack(void){return 23640;}
int32_t bq_config_get_live_cell1(void){return 3940;}
uint16_t bq_config_get_cov_mv(uint8_t zone){return params[BQCFG_P_COV];}
uint16_t bq_config_get_cuv_mv(void){return params[BQCFG_P_CUV];}

#define READING(type, name, id) type bq_config_get_##name(void){return params[BQCFG_P_##id];}
READING(int32_t, design_cap, DESIGN_CAP)
READING(int32_t, design_cwh, DESIGN_CWH)
READING(uint16_t, design_volt, DESIGN_VOLT)
READING(int32_t, qmax, QMAX)
READING(float, cc_gain, CC_GAIN)
READING(float, cap_gain, CAP_GAIN)
READING(int16_t, cc_offset, CC_OFFSET)
READING(int16_t, board_offset, BOARD_OFFSET)
READING(uint8_t, scale, SCALE)
READING(int32_t, occ1, OCC1)
READING(uint8_t, occ1_dly, OCC1_DLY)
READING(int32_t, occ2, OCC2)
READING(uint8_t, occ2_dly, OCC2_DLY)
READING(int32_t, ocd1, OCD1)
READING(uint8_t, ocd1_dly, OCD1_DLY)
READING(int32_t, ocd2, OCD2)
READING(uint8_t, ocd2_dly, OCD2_DLY)
READING(uint8_t, cov_dly, COV_DLY)
READING(uint16_t, cov_rec, COV_REC)
READING(uint8_t, cuv_dly, CUV_DLY)
READING(uint16_t, cuv_rec, CUV_REC)
READING(float, otc, OTC)
READING(uint8_t, otc_dly, OTC_DLY)
READING(float, otc_rec, OTC_REC)
READING(float, otd, OTD)
READING(uint8_t, otd_dly, OTD_DLY)
READING(float, otd_rec, OTD_REC)
READING(float, otf, OTF)
READING(uint8_t, otf_dly, OTF_DLY)
READING(float, otf_rec, OTF_REC)
READING(float, t3_temp, T3_TEMP)
READING(uint8_t, ts2_mode, TS2_MODE)
READING(int32_t, oc_thr, OC_THR)
READING(int16_t, cell_gain, CELL_GAIN)
READING(uint16_t, pack_gain, PACK_GAIN)
READING(float, scd1_mv, SCD1_MV)
READING(uint32_t, scd1_us, SCD1_US)
READING(float, scd2_mv, SCD2_MV)
READING(uint32_t, scd2_us, SCD2_US)
READING(float, scc_mv, SCC_MV)
READING(uint32_t, scc_us, SCC_US)
READING(uint8_t, scd_rec, SCD_REC)
READING(uint8_t, bal_cfg, BAL_CFG)
READING(uint8_t, bal_delta, BAL_DELTA)
READING(uint32_t, bal_intv, BAL_INTV)
READING(uint8_t, bal_rsoc, BAL_RSOC)
READING(uint16_t, bal_t1, BAL_T1)
READING(uint16_t, bal_t26, BAL_T26)
READING(uint16_t, bal_t7, BAL_T7)
READING(uint16_t, bal_slpt, BAL_SLPT)
READING(int32_t, chgc_thr, CHGC_THR)
READING(uint8_t, chgc_dly, CHGC_DLY)
READING(int32_t, chgc_rec, CHGC_REC)
READING(uint8_t, chgc_rd, CHGC_RD)
READING(int32_t, pchgc_thr, PCHGC_THR)
READING(uint8_t, pchgc_dly, PCHGC_DLY)
READING(int32_t, pchgc_rec, PCHGC_REC)
READING(uint8_t, pchgc_rd, PCHGC_RD)
READING(int32_t, req_low, REQ_LOW)
READING(int32_t, req_med, REQ_MED)
READING(int32_t, req_high, REQ_HIGH)
READING(int32_t, req_pre, REQ_PRE)
READING(int32_t, std_l_low, STD_L_LOW)
READING(int32_t, std_l_med, STD_L_MED)
READING(int32_t, std_l_high, STD_L_HIGH)
READING(int32_t, std_h_low, STD_H_LOW)
READING(int32_t, std_h_med, STD_H_MED)
READING(int32_t, std_h_high, STD_H_HIGH)
READING(int32_t, req_all, REQ_ALL)
READING(uint8_t, cell_cnt, CELL_CNT)
READING(int32_t, term_volt, TERM_VOLT)
READING(int32_t, chg_volt, CHG_VOLT)
volatile uint8_t g_bq_detect_req;
uint8_t bq_config_get_open_seq(void){return state==BQCFG_ST_READY;}
