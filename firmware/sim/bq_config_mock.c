// SDK-compatible test doubles. Completion and parameter refresh are separate.
#include "bq_config.h"
#include <stdbool.h>
float sim_cfg[BQCFG_P_NUM];
uint8_t sim_open_seq,sim_write_seq,sim_live_seq;
int sim_bq_state,sim_bq_writes,sim_written_id;
float sim_written_value;
bool sim_reject;
bqcfg_status_t bq_config_get_status(void){return sim_bq_state;}
uint8_t bq_config_get_open_seq(void){return sim_open_seq;}
uint8_t bq_config_get_wr_seq(void){return sim_write_seq;}
uint8_t bq_config_get_live_seq(void){return sim_live_seq;}
uint8_t bq_config_df_busy(void){return sim_bq_state==BQCFG_ST_WRITING;}
void bq_config_preflight(void){}
void bq_config_request_close(void){}
void bq_config_request_live_read(void){sim_live_seq++;}
void bq_config_request_open(void){}
void bq_config_request_probe(void){}
void bq_config_request_reset(void){}
uint8_t bq_config_request_write(uint8_t p,float v){
    sim_bq_writes++;
    sim_written_id=p;sim_written_value=v;
    return sim_reject;
}
uint8_t bq_config_set_password(const char *s,uint8_t n){return n!=0;}

#define GET(type,fn,id) type bq_config_get_##fn(void){return (type)sim_cfg[BQCFG_P_##id];}
uint16_t bq_config_get_cov_mv(uint8_t zone){return sim_cfg[BQCFG_P_COV];}
GET(int32_t, design_cap, DESIGN_CAP)
GET(int32_t, design_cwh, DESIGN_CWH)
GET(uint16_t, design_volt, DESIGN_VOLT)
GET(int32_t, qmax, QMAX)
GET(uint8_t, cov_dly, COV_DLY)
GET(uint16_t, cov_rec, COV_REC)
GET(uint16_t, cuv_mv, CUV)
GET(uint8_t, cuv_dly, CUV_DLY)
GET(uint16_t, cuv_rec, CUV_REC)
GET(float, cc_gain, CC_GAIN)
GET(float, cap_gain, CAP_GAIN)
GET(int16_t, cc_offset, CC_OFFSET)
GET(int16_t, board_offset, BOARD_OFFSET)
GET(uint8_t, scale, SCALE)
GET(uint8_t, cell_cnt, CELL_CNT)
GET(int32_t, term_volt, TERM_VOLT)
GET(int32_t, chg_volt, CHG_VOLT)
GET(int32_t, occ1, OCC1)
GET(uint8_t, occ1_dly, OCC1_DLY)
GET(int32_t, occ2, OCC2)
GET(uint8_t, occ2_dly, OCC2_DLY)
GET(int32_t, ocd1, OCD1)
GET(uint8_t, ocd1_dly, OCD1_DLY)
GET(int32_t, ocd2, OCD2)
GET(uint8_t, ocd2_dly, OCD2_DLY)
GET(float, otc, OTC)
GET(uint8_t, otc_dly, OTC_DLY)
GET(float, otc_rec, OTC_REC)
GET(float, otd, OTD)
GET(uint8_t, otd_dly, OTD_DLY)
GET(float, otd_rec, OTD_REC)
GET(float, otf, OTF)
GET(uint8_t, otf_dly, OTF_DLY)
GET(float, otf_rec, OTF_REC)
GET(int32_t, oc_thr, OC_THR)
GET(int16_t, cell_gain, CELL_GAIN)
GET(uint16_t, pack_gain, PACK_GAIN)
GET(int32_t, live_cur, CAL_CURRENT)
GET(int32_t, live_cell1, CAL_CELLV)
GET(int32_t, live_pack, CAL_PACKV)
GET(float, scd1_mv, SCD1_MV)
GET(uint32_t, scd1_us, SCD1_US)
GET(float, scd2_mv, SCD2_MV)
GET(uint32_t, scd2_us, SCD2_US)
GET(float, scc_mv, SCC_MV)
GET(uint32_t, scc_us, SCC_US)
GET(uint8_t, scd_rec, SCD_REC)
GET(uint8_t, bal_cfg, BAL_CFG)
GET(uint8_t, bal_delta, BAL_DELTA)
GET(uint32_t, bal_intv, BAL_INTV)
GET(uint8_t, bal_rsoc, BAL_RSOC)
GET(uint16_t, bal_t1, BAL_T1)
GET(uint16_t, bal_t26, BAL_T26)
GET(uint16_t, bal_t7, BAL_T7)
GET(uint16_t, bal_slpt, BAL_SLPT)
GET(float, t3_temp, T3_TEMP)
GET(uint8_t, ts2_mode, TS2_MODE)
GET(int32_t, chgc_thr, CHGC_THR)
GET(uint8_t, chgc_dly, CHGC_DLY)
GET(int32_t, chgc_rec, CHGC_REC)
GET(uint8_t, chgc_rd, CHGC_RD)
GET(int32_t, pchgc_thr, PCHGC_THR)
GET(uint8_t, pchgc_dly, PCHGC_DLY)
GET(int32_t, pchgc_rec, PCHGC_REC)
GET(uint8_t, pchgc_rd, PCHGC_RD)
GET(int32_t, req_all, REQ_ALL)
GET(int32_t, req_pre, REQ_PRE)
GET(int32_t, req_low, REQ_LOW)
GET(int32_t, req_med, REQ_MED)
GET(int32_t, req_high, REQ_HIGH)
GET(int32_t, std_l_low, STD_L_LOW)
GET(int32_t, std_l_med, STD_L_MED)
GET(int32_t, std_l_high, STD_L_HIGH)
GET(int32_t, std_h_low, STD_H_LOW)
GET(int32_t, std_h_med, STD_H_MED)
GET(int32_t, std_h_high, STD_H_HIGH)

bool sim_table_invalid;
int power_charge_table(int32_t levels[9]){
    if(sim_table_invalid)return 0;
    if(levels){
        const int ids[]={BQCFG_P_STD_L_LOW,BQCFG_P_STD_L_MED,BQCFG_P_STD_L_HIGH,
                         BQCFG_P_STD_H_LOW,BQCFG_P_STD_H_MED,BQCFG_P_STD_H_HIGH,
                         BQCFG_P_REQ_LOW,BQCFG_P_REQ_MED,BQCFG_P_REQ_HIGH};
        for(unsigned i=0;i<9;i++)levels[i]=(int32_t)sim_cfg[ids[i]];
    }
    return 1;
}
