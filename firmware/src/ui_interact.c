#include "solis.h"
#include "ui/meter/trace.h"
#if defined(SOLIS_SERVICES) || (defined(SOLIS_SIM) && defined(SOLIS_DEV_SLOT))
#define CHANNEL_LIMITS
#include "channel_limits.h"
#include "xt30.h"
#endif
#ifdef SOLIS_SERVICES
#include "acquisition.h"
#endif
#include "ui_interact.h"
#include "sys_config.h"
#include "gui_guider.h"  
#include "SW6306.h"  /* SW6306_DeviceTypeDef / SW6306_Dev1(第1颗设备,CH1小电流模式同步用) */
#include "dc_ctrl.h"  /* DC可调输出控制(电压/电流设置、输出开关等) */


#include "voltage_chart.h"  /* 电压曲线图页面接口 */
#include <stdio.h>

#ifndef CHANNEL_LIMITS
/* ==================== CH1协议开关切换回调 ==================== */
/* UFCS开关回调: 保存Flash配置 + 置I2C任务更新标志 */
static void sw_ch1_ufcs_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_ufcs = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req |= 0x01;  /* 通知I2C任务更新协议UFCS */
    sys_config_save();           /* 配置写入Flash */
}

/* SCP_L开关切换回调 */
static void sw_ch1_scp_l_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_scp_l = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req |= 0x02;  /* 通知I2C任务更新协议SCP_L */
    sys_config_save();
}

/* SCP_H开关切换回调 */
static void sw_ch1_scp_h_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_scp_h = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req |= 0x04;  /* 通知I2C任务更新协议SCP_H */
    sys_config_save();
}

/* PPS开关切换回调
  * proto_pps仅记录用户期望的开关状态(独立于PD开关记忆)
  * 实际PPS状态 = proto_pps && proto_pd (I2C同步时需两者同时开启) */
static void sw_ch1_pps_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_pps = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req |= 0x08;  /* 通知I2C任务更新协议PPS */
    sys_config_save();
}

/* PD开关切换回调
  * 关闭PD时: 同步关闭PPS开关显示(PD关闭后PPS状态在I2C同步时也会被强制关闭)
  * 打开PD时: 恢复PPS开关显示为之前记忆的期望状态(proto_pps) */
static void sw_ch1_pd_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    uint8_t pd_new = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_sys_config.proto_pd = pd_new;
    /* PD状态变化时联动PPS开关显示 */
    if(guider_ui.screen_A_sw_CH1_PPS != NULL) {
        if(pd_new)lv_obj_clear_state(guider_ui.screen_A_sw_CH1_PPS,LV_STATE_DISABLED);
        else lv_obj_add_state(guider_ui.screen_A_sw_CH1_PPS,LV_STATE_DISABLED);
        if(pd_new == 0) {
            /* 关闭PD: PPS开关显示一并清除 */
            lv_obj_clear_state(guider_ui.screen_A_sw_CH1_PPS, LV_STATE_CHECKED);
        } else {
            /* 打开PD: 按记忆值恢复PPS开关显示 */
            if(g_sys_config.proto_pps)
                lv_obj_add_state(guider_ui.screen_A_sw_CH1_PPS, LV_STATE_CHECKED);
            else
                lv_obj_clear_state(guider_ui.screen_A_sw_CH1_PPS, LV_STATE_CHECKED);
        }
    }
    /* PD和PPS状态同时通知I2C更新(bit4=PD, bit3=PPS) */
    g_proto_update_req |= 0x18;
    sys_config_save();
}

/* CH2协议开关回调,流程同CH1,请求写g_proto_update_req2 */
/* UFCS开关回调: 保存Flash配置 + 置I2C任务更新标志 */
static void sw_ch2_ufcs_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_ufcs_ch2 = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req2 |= 0x01;  /* 通知I2C任务更新协议UFCS */
    sys_config_save();
}

/* SCP_L开关切换回调 */
static void sw_ch2_scp_l_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_scp_l_ch2 = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req2 |= 0x02;
    sys_config_save();
}

/* SCP_H开关切换回调 */
static void sw_ch2_scp_h_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_scp_h_ch2 = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req2 |= 0x04;
    sys_config_save();
}

/* PPS开关切换回调
  * proto_pps_ch2仅记录用户期望的开关状态(独立于PD开关记忆)
  * 实际PPS状态 = proto_pps_ch2 && proto_pd_ch2 (I2C同步时需两者同时开启) */
static void sw_ch2_pps_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    g_sys_config.proto_pps_ch2 = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_proto_update_req2 |= 0x08;
    sys_config_save();
}

/* PD开关切换回调
  * 关闭PD时: 同步关闭PPS开关显示
  * 打开PD时: 按记忆值恢复PPS开关显示(proto_pps) */
static void sw_ch2_pd_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    uint8_t pd_new = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_sys_config.proto_pd_ch2 = pd_new;
    /* PD状态变化时联动PPS开关显示 */
    if(guider_ui.screen_A_sw_CH2_PPS != NULL) {
        if(pd_new)lv_obj_clear_state(guider_ui.screen_A_sw_CH2_PPS,LV_STATE_DISABLED);
        else lv_obj_add_state(guider_ui.screen_A_sw_CH2_PPS,LV_STATE_DISABLED);
        if(pd_new == 0) {
            lv_obj_clear_state(guider_ui.screen_A_sw_CH2_PPS, LV_STATE_CHECKED);
        } else {
            if(g_sys_config.proto_pps_ch2)
                lv_obj_add_state(guider_ui.screen_A_sw_CH2_PPS, LV_STATE_CHECKED);
            else
                lv_obj_clear_state(guider_ui.screen_A_sw_CH2_PPS, LV_STATE_CHECKED);
        }
    }
    /* PD和PPS状态同时通知I2C更新(bit4=PD, bit3=PPS) */
    g_proto_update_req2 |= 0x18;
    sys_config_save();
}

static void apply_output(bool dc_on)
{
    /* 步骤1: cont__CH3_FRC随DC_OUT开关显示/隐藏 */
    if(guider_ui.screen_A_cont__CH3_FRC != NULL) {
        if(dc_on) lv_obj_clear_flag(guider_ui.screen_A_cont__CH3_FRC, LV_OBJ_FLAG_HIDDEN);
        else      lv_obj_add_flag(guider_ui.screen_A_cont__CH3_FRC, LV_OBJ_FLAG_HIDDEN);
    }

    /* 步骤2: DC_OUT开启时隐藏输入指示控件(VIN_TISHI/DCIN/sw_DC_IN),关闭时恢复显示 */
    if(dc_on) {
        if(guider_ui.screen_A_label_VIN_TISHI != NULL) lv_obj_add_flag(guider_ui.screen_A_label_VIN_TISHI, LV_OBJ_FLAG_HIDDEN);
        if(guider_ui.screen_A_label_DCIN     != NULL) lv_obj_add_flag(guider_ui.screen_A_label_DCIN,     LV_OBJ_FLAG_HIDDEN);
        if(guider_ui.screen_A_sw_DC_IN       != NULL) lv_obj_add_flag(guider_ui.screen_A_sw_DC_IN,       LV_OBJ_FLAG_HIDDEN);
    } else {
        if(guider_ui.screen_A_label_VIN_TISHI != NULL) lv_obj_clear_flag(guider_ui.screen_A_label_VIN_TISHI, LV_OBJ_FLAG_HIDDEN);
        if(guider_ui.screen_A_label_DCIN     != NULL) lv_obj_clear_flag(guider_ui.screen_A_label_DCIN,     LV_OBJ_FLAG_HIDDEN);
        if(guider_ui.screen_A_sw_DC_IN       != NULL) lv_obj_clear_flag(guider_ui.screen_A_sw_DC_IN,       LV_OBJ_FLAG_HIDDEN);
    }

    /* 步骤3: DC_OUT开启时禁用并关闭输入开关sw_DC_IN与sw_MPPT(输出输入互斥),关闭时恢复可用 */
    if(dc_on) {
        /* 输出时禁用DC_IN输入开关 */
        if(guider_ui.screen_A_sw_DC_IN != NULL) {
            lv_obj_clear_state(guider_ui.screen_A_sw_DC_IN, LV_STATE_CHECKED);
            lv_obj_add_state(guider_ui.screen_A_sw_DC_IN, LV_STATE_DISABLED);
        }
        /* 输出时禁用MPPT开关 */
        if(guider_ui.screen_A_sw_MPPT != NULL) {
            lv_obj_clear_state(guider_ui.screen_A_sw_MPPT, LV_STATE_CHECKED);
            lv_obj_add_state(guider_ui.screen_A_sw_MPPT, LV_STATE_DISABLED);
        }
        /* 同时关闭输入功能(DC_IN与MPPT均置0) */
        input_ctrl_set_dc_in(0);
        input_ctrl_set_mppt(0);
    } else {
        /* DC_OUT关闭后恢复DC_IN与MPPT开关可用 */
        if(guider_ui.screen_A_sw_DC_IN != NULL) lv_obj_clear_state(guider_ui.screen_A_sw_DC_IN, LV_STATE_DISABLED);
        if(guider_ui.screen_A_sw_MPPT != NULL) lv_obj_clear_state(guider_ui.screen_A_sw_MPPT, LV_STATE_DISABLED);
    }

    /* 步骤4: 输出状态经I2C任务写入SW6306_Dev3生效,由dc_ctrl模块管理SW6306通信 */
    dc_ctrl_set_output(dc_on);
}

static uint16_t pending_mv,pending_ma;
static void enable_output(void){
    if(!guider_ui.screen_A_sw_DC_OUT || g_dc_output_on ||
       pending_mv!=g_dc_volt_mv || pending_ma!=g_dc_curr_ma)return;
    lv_obj_add_state(guider_ui.screen_A_sw_DC_OUT,LV_STATE_CHECKED);
    apply_output(true);
}
static void sw_dc_out_value_cb(lv_event_t *e){
    lv_obj_t *sw=lv_event_get_target(e);
    if(!lv_obj_has_state(sw,LV_STATE_CHECKED)){apply_output(false);return;}
    lv_obj_clear_state(sw,LV_STATE_CHECKED);
    pending_mv=g_dc_volt_mv;
    pending_ma=g_dc_curr_ma;
    unsigned allowed=pending_ma;
    char msg[48];
    snprintf(msg,sizeof(msg),"%u.%02u V     %u.%02u A",pending_mv/1000,pending_mv/10%100,
             allowed/1000,allowed/10%100);
    solis_confirm(solis_tr("开启 DC 输出？","開啟 DC 輸出？","Enable DC output?"),msg,enable_output);
}

/* DC_IN开关回调: 打开DC_IN时顺手关掉MPPT和DC_OUT */
static void sw_dc_in_value_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    uint8_t in_on = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;

    if(in_on) {
        /* 输入开启: 清除MPPT开关并停止MPPT */
        if(guider_ui.screen_A_sw_MPPT != NULL) lv_obj_clear_state(guider_ui.screen_A_sw_MPPT, LV_STATE_CHECKED);
        input_ctrl_set_mppt(0);
        /* 输入开启: 清除DC_OUT开关并关闭输出 */
        if(guider_ui.screen_A_sw_DC_OUT != NULL) lv_obj_clear_state(guider_ui.screen_A_sw_DC_OUT, LV_STATE_CHECKED);
        if(guider_ui.screen_A_cont__CH3_FRC != NULL) lv_obj_add_flag(guider_ui.screen_A_cont__CH3_FRC, LV_OBJ_FLAG_HIDDEN);
        dc_ctrl_set_output(0);
    }

    /* 输入状态经I2C任务写入SW6306_Dev3后生效 */
    input_ctrl_set_dc_in(in_on);
}

/* MPPT开关回调: 打开MPPT时顺手关掉DC_IN和DC_OUT */
static void sw_mppt_value_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    uint8_t mppt_on = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;

    if(mppt_on) {
        /* 开MPPT: 清除DC_IN开关并停止输入 */
        if(guider_ui.screen_A_sw_DC_IN != NULL) lv_obj_clear_state(guider_ui.screen_A_sw_DC_IN, LV_STATE_CHECKED);
        input_ctrl_set_dc_in(0);
        /* 开MPPT: 清除DC_OUT开关并关闭输出 */
        if(guider_ui.screen_A_sw_DC_OUT != NULL) lv_obj_clear_state(guider_ui.screen_A_sw_DC_OUT, LV_STATE_CHECKED);
        if(guider_ui.screen_A_cont__CH3_FRC != NULL) lv_obj_add_flag(guider_ui.screen_A_cont__CH3_FRC, LV_OBJ_FLAG_HIDDEN);
        dc_ctrl_set_output(0);
    }

    /* MPPT状态经I2C任务写入SW6306_Dev3生效 */
    input_ctrl_set_mppt(mppt_on);
}

/* SW6306 REG41/42 use 10 mV units. The display shows the setpoint. */
static void dc_setpoints(void){
    unsigned mv=g_dc_volt_mv,ma=g_dc_curr_ma;
    char text[16];
    snprintf(text,sizeof(text),"%u.%02uV",mv/1000,mv/10%100);
    home_text(guider_ui.screen_A_label_DC_SET_U,text);
    snprintf(text,sizeof(text),"%u.%02uA",ma/1000,ma/10%100);
    home_text(guider_ui.screen_A_label_DC_EST_I,text);
}

static void dc_adjust(lv_event_t *e){
    if(!g_dc_output_on)return;
    switch((intptr_t)lv_event_get_user_data(e)){
        case 0: dc_ctrl_volt_dec(DC_VOLT_STEP_MV);break;
        case 1: dc_ctrl_volt_inc(DC_VOLT_STEP_MV);break;
        case 2: dc_ctrl_curr_dec(DC_CURR_STEP_MA);break;
        case 3: dc_ctrl_curr_inc(DC_CURR_STEP_MA);break;
    }
    dc_setpoints();
}

static void dc_preset(lv_event_t *e){
    if(!g_dc_output_on)return;
    dc_ctrl_set_volt((uintptr_t)lv_event_get_user_data(e));
    dc_setpoints();
}

#endif

/* CH1小电流模式开关与同步: sw_CH1_LCM只置请求标志,由软件I2C任务写入SW6306,UI不直接碰总线
 * 实际状态以SW6306回读为准,定时器周期校正显示,不做Flash保存 */
extern volatile uint8_t g_small_current_req;
static void sw_ch1_lcm_value_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    /* 仅更新请求标志,不直接通信(写入动作由I2C任务完成) */
    uint8_t req = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_small_current_req = req;
}

/* 同步回调: 读SW6306_Dev1实际小电流模式并校正sw_CH1_LCM显示
  * 原则: 有未处理的用户请求时跳过,避免覆盖刚设置的值 */
static void sw_ch1_lcm_sync_timer_cb(lv_timer_t * t)
{
    (void)t;
    if(guider_ui.screen_A_sw_CH1_LCM == NULL) return;
    /* 有未完成的I2C写入请求时不同步,等I2C任务处理完再校正显示 */
    if(g_small_current_req != 0xFF) return;
    /* 读取SW6306_Dev1缓存的小电流模式位(软件I2C轮询更新的mode_stat) */
    extern SW6306_DeviceTypeDef SW6306_Dev1;
#ifdef SOLIS_SERVICES
    acq_snapshot snapshot;
    acquisition_copy(USB_1,&snapshot);
    if(!(snapshot.valid&PORT_PROTOCOL))return;
    uint8_t actual=snapshot.value.port.small_current;
#else
    uint8_t actual = SW6306_Dev1.data.mode_stat.small_current_mode;
#endif
    uint8_t shown = lv_obj_has_state(guider_ui.screen_A_sw_CH1_LCM, LV_STATE_CHECKED) ? 1 : 0;
    /* 实际状态与显示不一致时校正开关勾选态 */
    if(actual != shown) {
        if(actual) lv_obj_add_state(guider_ui.screen_A_sw_CH1_LCM, LV_STATE_CHECKED);
        else       lv_obj_clear_state(guider_ui.screen_A_sw_CH1_LCM, LV_STATE_CHECKED);
    }
}

/* CH2小电流模式开关与同步(第2颗SW6306) */
extern volatile uint8_t g_small_current_req2;
static void sw_ch2_lcm_value_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    /* 仅更新请求标志,不直接通信(写入动作由I2C任务完成) */
    uint8_t req = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_small_current_req2 = req;
}

/* 同步回调: 读SW6306_Dev2实际小电流模式并校正sw_CH2_LCM显示 */
static void sw_ch2_lcm_sync_timer_cb(lv_timer_t * t)
{
    (void)t;
    if(guider_ui.screen_A_sw_CH2_LCM == NULL) return;
    /* 有未完成的I2C写入请求时不同步,等I2C任务处理完再校正显示 */
    if(g_small_current_req2 != 0xFF) return;
    /* 读取SW6306_Dev2缓存的小电流模式位(软件I2C轮询更新的mode_stat) */
    extern SW6306_DeviceTypeDef SW6306_Dev2;
#ifdef SOLIS_SERVICES
    acq_snapshot snapshot;
    acquisition_copy(USB_2,&snapshot);
    if(!(snapshot.valid&PORT_PROTOCOL))return;
    uint8_t actual=snapshot.value.port.small_current;
#else
    uint8_t actual = SW6306_Dev2.data.mode_stat.small_current_mode;
#endif
    uint8_t shown = lv_obj_has_state(guider_ui.screen_A_sw_CH2_LCM, LV_STATE_CHECKED) ? 1 : 0;
    /* 实际状态与显示不一致时校正开关勾选态 */
    if(actual != shown) {
        if(actual) lv_obj_add_state(guider_ui.screen_A_sw_CH2_LCM, LV_STATE_CHECKED);
        else       lv_obj_clear_state(guider_ui.screen_A_sw_CH2_LCM, LV_STATE_CHECKED);
    }
}

/* CH3小电流模式开关与同步(第3颗SW6306) */
extern volatile uint8_t g_small_current_req3;
static void sw_ch3_lcm_value_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    if(sw == NULL) return;
    /* 仅更新请求标志,不直接通信(写入动作由I2C任务完成) */
    uint8_t req = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    g_small_current_req3 = req;
}

/* 同步回调: 读SW6306_Dev3实际小电流模式并校正sw_CH3_LCM显示 */
static void sw_ch3_lcm_sync_timer_cb(lv_timer_t * t)
{
    (void)t;
    if(guider_ui.screen_A_sw_CH3_LCM == NULL) return;
    /* 有未完成的I2C写入请求时不同步,等I2C任务处理完再校正显示 */
    if(g_small_current_req3 != 0xFF) return;
    /* 读取SW6306_Dev3缓存的小电流模式位(软件I2C轮询更新的mode_stat) */
    extern SW6306_DeviceTypeDef SW6306_Dev3;
#ifdef SOLIS_SERVICES
    acq_snapshot snapshot;
    acquisition_copy(USB_3,&snapshot);
    if(!(snapshot.valid&PORT_PROTOCOL))return;
    uint8_t actual=snapshot.value.port.small_current;
#else
    uint8_t actual = SW6306_Dev3.data.mode_stat.small_current_mode;
#endif
    uint8_t shown = lv_obj_has_state(guider_ui.screen_A_sw_CH3_LCM, LV_STATE_CHECKED) ? 1 : 0;
    /* 实际状态与显示不一致时校正开关勾选态 */
    if(actual != shown) {
        if(actual) lv_obj_add_state(guider_ui.screen_A_sw_CH3_LCM, LV_STATE_CHECKED);
        else       lv_obj_clear_state(guider_ui.screen_A_sw_CH3_LCM, LV_STATE_CHECKED);
    }
}
#include "solis.h"
#include "language.h"
#include "bg_selector.h"
#include "screen_C_ui.h"

static lv_obj_t *detail, *readout, *dc_trend, *dc_curve, *input_curve;
static lv_timer_t *monitor;
static int current;
bool phone_editing(unsigned i){return detail && current==(int)i;}

static lv_obj_t *panel(lv_obj_t*p,int x,int y,int w,int h){
    lv_obj_t*o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o,w,h);lv_obj_set_pos(o,x,y);
    lv_obj_set_style_bg_opa(o,255,0);
    lv_obj_set_style_radius(o,solis_controls()->detail_radius,0);
    lv_obj_set_style_bg_color(o,sol(PANEL),0);return o;
}
static lv_obj_t *label(lv_obj_t*p,const char*s,int x,int y,int role){
    lv_obj_t*l=lv_label_create(p);lv_label_set_text(l,s);
#ifdef CHANNEL_LIMITS
    lv_obj_set_style_text_font(l,&meter_16,0);
#else
    lv_obj_set_style_text_font(l,&lv_font_OPPO_16,0);
#endif
    lv_obj_set_style_text_color(l,sol(role),0);lv_obj_set_pos(l,x,y);return l;
}
#ifndef CHANNEL_LIMITS
static lv_obj_t *key(lv_obj_t*p,const char*s,int x,int y,int w){
    lv_obj_t*o=panel(p,x,y,w,40);
    lv_obj_set_style_bg_color(o,sol(SOFT),0);
    lv_obj_set_style_bg_color(o,sol(LINE),LV_STATE_PRESSED);
    lv_obj_t*l=label(o,s,0,0,ACCENT);lv_obj_center(l);
    return o;
}
#endif
static void check(lv_obj_t*o,bool on){
    if(on)lv_obj_add_state(o,LV_STATE_CHECKED);else lv_obj_clear_state(o,LV_STATE_CHECKED);
}
static lv_obj_t *choice(const char*s,int x,int y,int w,int h,int on,lv_event_cb_t fn){
    lv_obj_t*p=panel(detail,x,y,w,h);
    label(p,s,13,(h-20)/2,INK);
    lv_obj_t*o=solis_switch(p);
    lv_obj_set_size(o,50,30);
    lv_obj_set_ext_click_area(o,6);
    lv_obj_align(o,LV_ALIGN_RIGHT_MID,-12,0);
    lv_obj_set_style_bg_color(o,sol(SOFT),LV_STATE_DISABLED);
    check(o,on);lv_obj_add_event_cb(o,fn,LV_EVENT_VALUE_CHANGED,NULL);return o;
}

/* Share the same four 30 s windows between battery and port detail.
 * Store tenths of a watt only, no LVGL operations from sampling tasks. */
#include "BQ40Z80.h"
#include <string.h>
static lv_obj_t *cell_name[6], *cells[6], *curves[4], *values[4], *pack[3], *health, *meter[3];
static lv_point_t points[4][TRACE_SAMPLES];
static int16_t samples[4][TRACE_SAMPLES];
static uint8_t count,phase;
static uint32_t last_sample;

void solis_port_sample(const float watts[4],const uint8_t connected[4]){
    if(count && lv_tick_elaps(last_sample)<500)return;
    if(count && lv_tick_elaps(last_sample)>1500)count=0;
    last_sample=lv_tick_get();
    if(count<TRACE_SAMPLES)count++;
    for(int i=0;i<4;i++){
        memmove(samples[i],samples[i]+1,(TRACE_SAMPLES-1)*sizeof(int16_t));
        float w=connected[i]?watts[i]:0;
        samples[i][TRACE_SAMPLES-1]=(int16_t)LV_CLAMP(-32000.0f,w*10,32000.0f);
    }
}
static lv_obj_t *number(lv_obj_t *p,int x,int y,int role){
    lv_obj_t *o=label(p,"--",x,y,role);
#ifdef CHANNEL_LIMITS
    lv_obj_set_style_text_font(o,&meter_24,0);
#else
    lv_obj_set_style_text_font(o,&lv_font_montserrat_24,0);
#endif
    return o;
}
static lv_obj_t *trace(lv_obj_t *p,int x,int y){
    lv_obj_t *o=lv_line_create(p);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_style_line_width(o,2,0);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static void draw_history(int i,int w,int h){
    int lo=0,hi=10;
    int16_t *row=samples[i];
    trace_change changed={.first=TRACE_SAMPLES};
    for(int j=TRACE_SAMPLES-count;j<TRACE_SAMPLES;j++){
        lo=LV_MIN(lo,row[j]);hi=LV_MAX(hi,row[j]);
    }
    for(int j=TRACE_SAMPLES-count;j<TRACE_SAMPLES;j++){
        trace_point(&changed,points[i],j,j*w/(TRACE_SAMPLES-1),h-(row[j]-lo)*h/(hi-lo));
    }
    const char *d=lv_label_get_text(g_scui.ch_dir[i]);
    int role=!strcmp(d,"IN")?AMBER:!strcmp(d,"OUT")?GREEN:SUB;
    if(lv_obj_get_style_line_color(curves[i],0).full!=sol(role).full)
        lv_obj_set_style_line_color(curves[i],sol(role),0);
    trace_commit(curves[i],points[i],count,&changed,meter_style() && i<3 && w==108);
}
static void battery_page(void){
    phase=0;
    lv_obj_t *summary=panel(detail,8,48,464,95);
    for(int i=0;i<6;i++){
        int x=12+i%3*153,y=12+i/3*43;
        char id[5];snprintf(id,sizeof(id),meter_style()?"#%d":"C%d",i+1);
        cell_name[i]=label(summary,id,x,y+4,SUB);
        cells[i]=label(summary,"--",x+39,y+4,INK);
        lv_obj_set_style_text_font(cells[i],&lv_font_montserrat_16,0);
        if(i<3){
            pack[i]=number(summary,x,y+21,INK);
            if(i==2)lv_obj_set_style_text_font(pack[i],&lv_font_montserrat_16,0);
        }
    }
    health=label(detail,"",12,151,SUB);
    lv_obj_t *legend=label(detail,"30 s  /  W",0,0,SUB);
    lv_obj_align(legend,LV_ALIGN_TOP_RIGHT,-14,151);
    const char *names[]={"USB1","USB2","USB3","XT30"};
    for(int i=0;i<4;i++){
        lv_obj_t *o=panel(detail,8+i%2*235,178+i/2*70,229,64);
        label(o,names[i],12,9,SUB);
        values[i]=label(o,"--",12,34,INK);
        curves[i]=trace(o,91,10);
    }
}
static void sync_battery(void){
    bool online=bq40z80_is_online();
#ifndef SOLIS_SERVICES
    if(online && !phase)bq40z80_request_cells();
#endif
    phase^=1;
    solis_detail_cells(cells,readout);
    for(int i=0;i<6;i++){
        lv_obj_t *name=cell_name[i];
        if(online){lv_obj_clear_flag(cells[i],LV_OBJ_FLAG_HIDDEN);lv_obj_clear_flag(name,LV_OBJ_FLAG_HIDDEN);}
        else{lv_obj_add_flag(cells[i],LV_OBJ_FLAG_HIDDEN);lv_obj_add_flag(name,LV_OBJ_FLAG_HIDDEN);}
    }
    for(int i=0;i<3;i++){
        if(online)lv_obj_add_flag(pack[i],LV_OBJ_FLAG_HIDDEN);
        else{
            lv_obj_clear_flag(pack[i],LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(pack[i],lv_label_get_text(g_scui.cap_val[(int[]){0,5,1}[i]]));
        }
    }
    lv_label_set_text_fmt(health,"SOH %s    Cycles %s",lv_label_get_text(g_scui.cap_val[3]),lv_label_get_text(g_scui.cap_val[2]));
    for(int i=0;i<4;i++){
        lv_label_set_text(values[i],lv_obj_has_flag(g_scui.ch_p[i],LV_OBJ_FLAG_HIDDEN)?"IDLE":lv_label_get_text(g_scui.ch_p[i]));
        draw_history(i,123,42);
    }
}
#ifdef CHANNEL_LIMITS
#define UI(n) guider_ui.screen_A_##n
static void live_card(int ch);
#include "limits_ui.inc"
#include "ui/meter/sensors.inc"
#endif
static void live_card(int ch){
#ifdef CHANNEL_LIMITS
    if(ch<3){
        lv_obj_t *p=panel(detail,8,48,298,84);
        meter[0]=number(p,12,5,INK);
        lv_obj_set_style_text_font(meter[0],&meter_32,0);
        meter[1]=label(p,"--",12,51,SUB);
        meter[2]=label(p,"--",93,51,SUB);
        curves[ch]=trace(p,175,30);
#ifdef SOLIS_PANEL
        if(meter_style()){
            lv_obj_set_size(curves[ch],109,40);
            lv_obj_add_event_cb(curves[ch],solis_meter_plot,LV_EVENT_DRAW_MAIN_BEGIN,NULL);
            lv_obj_t *period=label(p,"30s",0,0,SUB);
            lv_obj_set_style_text_font(period,&meter_14,0);
            lv_obj_align(period,LV_ALIGN_TOP_RIGHT,-13,6);
        }else
#endif
        label(p,"30s",174,6,SUB);
        limit_card();
        return;
    }
#endif
    lv_obj_t *p=panel(detail,8,48,464,84);
    meter[0]=number(p,14,8,INK);
    meter[1]=label(p,"--",15,51,SUB);
    meter[2]=label(p,"--",104,51,SUB);
    curves[ch]=trace(p,187,13);
    label(p,"30s",413,8,SUB);
}
static void sync_meter(int ch){
    const char *d=lv_label_get_text(g_scui.ch_dir[ch]);
    const char *proto=lv_label_get_text(g_scui.ch_pill[ch]);
    bool idle=!strcmp(d,"IDLE");
#ifdef CHANNEL_LIMITS
    bool unknown=!strcmp(d,"N/A") || !strcmp(d,"NA");
    bool local_battery=ch==3 && xt30_internal();
    bool show=!unknown && (!idle || local_battery);
    bool inbound=!strcmp(d,"IN") || !strcmp(d,"CHG");
    int color=unknown?AMBER:idle?SUB:inbound?AMBER:!strcmp(d,"LIVE")?SUB:GREEN;
    char header[48];
    snprintf(header,sizeof header,"%s%s%s",idle || unknown || ch==3 || !strcmp(proto,"None")?"":proto,
              idle || unknown || ch==3 || !strcmp(proto,"None")?"":"  ",d);
    home_text(readout,header);
    if(lv_obj_get_style_text_color(readout,0).full!=sol(color).full)lv_obj_set_style_text_color(readout,sol(color),0);
    home_text(meter[0],show?lv_label_get_text(g_scui.ch_p[ch]):"-- W");
    home_text(meter[1],show?lv_label_get_text(g_scui.ch_v[ch]):"-- V");
    home_text(meter[2],show?lv_label_get_text(g_scui.ch_i[ch]):"-- A");
    if(ch==3)thermal_sync();
#else
    lv_label_set_text_fmt(readout,"%s  %s",idle || !strcmp(proto,"None")?"":proto,d);
    lv_obj_set_style_text_color(readout,sol(idle?SUB:!strcmp(d,"IN")?AMBER:GREEN),0);
    lv_label_set_text(meter[0],idle?"-- W":lv_label_get_text(g_scui.ch_p[ch]));
    lv_label_set_text(meter[1],idle?"-- V":lv_label_get_text(g_scui.ch_v[ch]));
    lv_label_set_text(meter[2],idle?"-- A":lv_label_get_text(g_scui.ch_i[ch]));
#endif
#ifdef CHANNEL_LIMITS
    if(ch<3){draw_history(ch,108,39);return;}
#endif
    draw_history(ch,213,56);
}
#define UI(n) guider_ui.screen_A_##n
static void sync_panel(lv_timer_t*t){
    (void)t;
    if(current==4){sync_battery();return;}
#ifdef CHANNEL_LIMITS
    if(port_sheet){port_update();return;}
    if(limits_layer){limit_update();return;}
    sync_meter(current);
#else
    if(current!=2)sync_meter(current);
    else lv_label_set_text_fmt(readout,"%s    %s   %s   %s",lv_label_get_text(g_scui.ch_dir[2]),
        lv_label_get_text(g_scui.ch_p[2]),lv_label_get_text(g_scui.ch_v[2]),lv_label_get_text(g_scui.ch_i[2]));
#endif
    if(current==0)sw_ch1_lcm_sync_timer_cb(NULL);
    if(current==1)sw_ch2_lcm_sync_timer_cb(NULL);
    if(current==2){
        sw_ch3_lcm_sync_timer_cb(NULL);
#ifndef CHANNEL_LIMITS
        if(g_dc_output_on){
            lv_obj_clear_flag(dc_trend,LV_OBJ_FLAG_HIDDEN);
            curves[2]=dc_curve;
            draw_history(2,151,28);
        }else{
            lv_obj_add_flag(dc_trend,LV_OBJ_FLAG_HIDDEN);
            curves[2]=input_curve;
            draw_history(2,384,67);
        }
        const char *dir=lv_label_get_text(g_scui.ch_dir[2]);
        lv_obj_set_style_text_color(readout,sol(!strcmp(dir,"OUT")?GREEN:!strcmp(dir,"IN")?AMBER:SUB),0);
        bool out=g_dc_output_on;
        check(UI(sw_DC_OUT),out);
        if(out){
            lv_obj_clear_flag(UI(cont__CH3_FRC),LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(UI(label_DCIN),LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(UI(label_VIN_TISHI),LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_state(UI(sw_MPPT),LV_STATE_DISABLED);
            lv_obj_add_state(UI(sw_DC_IN),LV_STATE_DISABLED);
        }else{
            lv_obj_add_flag(UI(cont__CH3_FRC),LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(UI(label_DCIN),LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(UI(sw_DC_IN),LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(UI(label_VIN_TISHI),LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_state(UI(sw_MPPT),LV_STATE_DISABLED);
            lv_obj_clear_state(UI(sw_DC_IN),LV_STATE_DISABLED);
        }
        check(UI(sw_DC_IN),g_dc_in_on);
        check(UI(sw_MPPT),g_mppt_in_on);
        if(out)dc_setpoints();
#else
        dc_visibility();
#endif
    }
}
static void leave(lv_event_t*e){
    (void)e;
#ifdef CHANNEL_LIMITS
    if(port_sheet || limits_layer)return;
#endif
    lv_timer_del(monitor);monitor=NULL;
    bg_selector_back_to_main();
    // Clear the compatibility bindings before freeing their owner.
    UI(cont_TEMP)=NULL;
    UI(cont__CH3_FRC)=NULL;
    UI(label_DCIN)=NULL;
    UI(label_DC_EST_I)=NULL;
    UI(label_DC_SET_U)=NULL;
    UI(label_MBAT_V)=NULL;
    UI(label_MCU_T)=NULL;
    UI(label_Q1A_T)=NULL;
    UI(label_Q1B_T)=NULL;
    UI(label_Q2A_T)=NULL;
    UI(label_Q2B_T)=NULL;
    UI(label_Q3A_T)=NULL;
    UI(label_Q3B_T)=NULL;
    UI(label_SW6306_1_T)=NULL;
    UI(label_SW6306_2_T)=NULL;
    UI(label_SW6306_3_T)=NULL;
    UI(label_VIN_TISHI)=NULL;
    UI(sw_CH1_LCM)=NULL;
    UI(sw_CH1_PD)=NULL;
    UI(sw_CH1_PPS)=NULL;
    UI(sw_CH1_SCP_H)=NULL;
    UI(sw_CH1_SCP_L)=NULL;
    UI(sw_CH1_UFCS)=NULL;
    UI(sw_CH2_LCM)=NULL;
    UI(sw_CH2_PD)=NULL;
    UI(sw_CH2_PPS)=NULL;
    UI(sw_CH2_SCP_H)=NULL;
    UI(sw_CH2_SCP_L)=NULL;
    UI(sw_CH2_UFCS)=NULL;
    UI(sw_CH3_LCM)=NULL;
    UI(sw_DC_IN)=NULL;
    UI(sw_DC_OUT)=NULL;
    UI(sw_MPPT)=NULL;
    lv_obj_del(detail);detail=NULL;
}
static void proto(int ch){
    live_card(ch);
#ifdef CHANNEL_LIMITS
    port_controls(ch);
#else
    #define PROTOCOL(N,S) \
    UI(sw_CH##N##_PD)=choice("PD",8,140,229,54,g_sys_config.proto_pd##S,sw_ch##N##_pd_cb); \
    UI(sw_CH##N##_PPS)=choice("PPS",243,140,229,54,g_sys_config.proto_pps##S&&g_sys_config.proto_pd##S,sw_ch##N##_pps_cb); \
    UI(sw_CH##N##_SCP_L)=choice("SCP L",8,199,229,54,g_sys_config.proto_scp_l##S,sw_ch##N##_scp_l_cb); \
    UI(sw_CH##N##_SCP_H)=choice("SCP H",243,199,229,54,g_sys_config.proto_scp_h##S,sw_ch##N##_scp_h_cb); \
    UI(sw_CH##N##_UFCS)=choice("UFCS",8,258,229,54,g_sys_config.proto_ufcs##S,sw_ch##N##_ufcs_cb); \
    UI(sw_CH##N##_LCM)=choice("Low current",243,258,229,54,0,sw_ch##N##_lcm_value_cb)
    if(ch==0){PROTOCOL(1,);}else{PROTOCOL(2,_ch2);}
    if(ch==0 && !g_sys_config.proto_pd)lv_obj_add_state(UI(sw_CH1_PPS),LV_STATE_DISABLED);
    if(ch==1 && !g_sys_config.proto_pd_ch2)lv_obj_add_state(UI(sw_CH2_PPS),LV_STATE_DISABLED);
    #undef PROTOCOL
#endif
}
static void dc_page(void){
#ifdef CHANNEL_LIMITS
    channel_three();
#else
    UI(sw_CH3_LCM)=choice("Low current",10,52,226,50,0,sw_ch3_lcm_value_cb);
    UI(sw_DC_OUT)=choice("DC OUT",243,52,226,50,g_dc_output_on,sw_dc_out_value_cb);
    UI(sw_MPPT)=choice("MPPT",10,110,226,50,g_mppt_in_on,sw_mppt_value_cb);
    UI(sw_DC_IN)=choice("DC IN",243,110,226,50,g_dc_in_on,sw_dc_in_value_cb);
    // The complete input card is hidden during output.
    UI(label_DCIN)=lv_obj_get_parent(UI(sw_DC_IN));
    lv_obj_t *dc_plot=panel(detail,10,170,460,140);
    UI(label_VIN_TISHI)=label(dc_plot,lang_dc_input_warning(),10,8,AMBER);
    input_curve=trace(dc_plot,16,52);
    dc_trend=panel(detail,243,110,226,50);
    dc_curve=trace(dc_trend,12,10);
    label(dc_trend,"30s",181,15,SUB);
    label(dc_plot,"30s",410,49,SUB);
    lv_obj_set_style_text_font(UI(label_VIN_TISHI),solis_menu_font(),0);
    lv_obj_set_width(UI(label_VIN_TISHI),440);
    lv_obj_set_style_text_align(UI(label_VIN_TISHI),LV_TEXT_ALIGN_CENTER,0);
    lv_obj_t*f=UI(cont__CH3_FRC)=panel(detail,10,170,460,140);
    UI(label_DC_SET_U)=label(f,"--",0,0,INK);
    UI(label_DC_EST_I)=label(f,"--",0,0,INK);
    lv_obj_align(UI(label_DC_SET_U),LV_ALIGN_TOP_MID,-112,25);
    lv_obj_align(UI(label_DC_EST_I),LV_ALIGN_TOP_MID,112,25);
    for(int i=0;i<4;i++){
        lv_obj_t*k=key(f,i%2?"+":"-",12+(i/2)*224+(i%2)*160,14,52);
        // CLICKED also fires on long-press release. Never add a step on release.
        void *id=(void *)(intptr_t)i;
        lv_obj_add_event_cb(k,dc_adjust,LV_EVENT_SHORT_CLICKED,id);
        lv_obj_add_event_cb(k,dc_adjust,LV_EVENT_LONG_PRESSED,id);
        lv_obj_add_event_cb(k,dc_adjust,LV_EVENT_LONG_PRESSED_REPEAT,id);
    }
    static const uint8_t volts[]={5,9,12,19,20,24};
    for(unsigned i=0;i<sizeof(volts)/sizeof(volts[0]);i++){
        char text[8];
        snprintf(text,sizeof(text),"%uV",volts[i]);
        lv_obj_t*k=key(f,text,11+i*74,80,68);
        lv_obj_add_event_cb(k,dc_preset,LV_EVENT_CLICKED,(void *)(uintptr_t)(volts[i]*1000));
    }
#endif
}
static void sensors(void){
    live_card(3);
#ifdef CHANNEL_LIMITS
    thermal_panel();
#else
    lv_obj_t *grid=panel(detail,8,139,464,173);
    const char *names[]={"CH","IC","MOS A","MOS B"};
    for(int i=0;i<4;i++)label(grid,names[i],14+113*i,46,SUB);
    label(grid,"PACK",14,12,SUB);
    label(grid,"MCU",240,12,SUB);
    lv_obj_set_style_text_font(label(grid,"°C",425,12,SUB),&lv_font_montserrat_16,0);
    lv_obj_t *rule=panel(grid,12,37,440,1);
    lv_obj_set_style_bg_color(rule,sol(LINE),0);
    lv_obj_t**fields[]={&UI(label_MBAT_V),&UI(label_MCU_T),&UI(label_SW6306_1_T),&UI(label_SW6306_2_T),&UI(label_SW6306_3_T),
        &UI(label_Q1A_T),&UI(label_Q1B_T),&UI(label_Q2A_T),&UI(label_Q2B_T),&UI(label_Q3A_T),&UI(label_Q3B_T)};
    UI(cont_TEMP)=detail;
    for(int i=0;i<3;i++){
        char name[6];snprintf(name,sizeof(name),"Q%d",i+1);
        label(grid,name,14,74+32*i,INK);
    }
    for(int i=0;i<11;i++){
        int x=i==0?103:i==1?335:i<5?127:240+113*((i-5)%2);
        int y=i<2?12:74+32*(i<5?i-2:(i-5)/2);
        *fields[i]=label(grid,"--",x,y,INK);
        lv_obj_set_style_text_font(*fields[i],&lv_font_montserrat_16,0);
#ifdef SOLIS_SIM
        const char *v[]={"23.64V","42.8","41.0","51.0","39.0","43.7","40.8","44.0","46.2","37.1","38.5"};
        lv_label_set_text(*fields[i],v[i]);
#endif
    }
#endif
}
void solis_details(lv_event_t*e){
    if(detail)return;
    current=(int)(intptr_t)lv_event_get_user_data(e);
    detail=lv_obj_create(NULL);
    lv_obj_set_style_bg_color(detail,sol(PAPER),0);lv_obj_clear_flag(detail,LV_OBJ_FLAG_SCROLLABLE);
    solis_back(detail,leave,0,1,58,46);
    const char*titles[]={"USB1","USB2","USB3 / DC 5.5","XT30  /  TEMP","BATTERY"};
#ifdef CHANNEL_LIMITS
    if(current==3)titles[3]=xt30_internal()?solis_tr("XT30   内置电源","XT30   內置電源","XT30   Battery"):
        solis_tr("XT30   外部端口","XT30   外部連接埠","XT30   External");
    if(current!=2)
#endif
    label(detail,titles[current],57,15,INK);
    readout=label(detail,"",0,0,ACCENT);lv_obj_align(readout,LV_ALIGN_TOP_RIGHT,-12,15);
    if(current<2)proto(current);else if(current==2)dc_page();else if(current==3)sensors();else battery_page();
#ifdef SOLIS_PANEL
    if(current<4)
        limit_button(detail,solis_tr("本口日志","本埠日誌","Port log"),238,4,84,39,
                     SOFT,ACCENT,solis_port_log,current);
#endif
    sync_panel(NULL);monitor=lv_timer_create(sync_panel,500,NULL);lv_scr_load(detail);
}
void solis_chart(lv_event_t*e){(void)e;voltage_chart_open();}
#ifdef SOLIS_SIM
#ifdef CHANNEL_LIMITS
static void limit_tap(int x,int y){
    lv_obj_update_layout(lv_scr_act());
    lv_obj_t *target=lv_indev_search_obj(lv_scr_act(),&(lv_point_t){x,y});
    if(!target){fprintf(stderr,"Missing target at %d,%d\n",x,y);abort();}
    lv_event_send(target,LV_EVENT_CLICKED,NULL);
}
#include "../sim/dc_panel_test.inc"
#include "../sim/port_panel_test.inc"
#endif
void check_ports(void){
 for(int j=0;j<60;j++){
    lv_tick_inc(500);
    solis_port_sample((float[]){j<11?20:65-(59-j)%5*0.4f,j<25?50:j<41?90:100,
        j<15?0:18-(59-j)%9*0.25f,0},(uint8_t[]){1,1,1,0});
 }
 for(int i=0;i<4;i++){
 lv_event_send(lv_obj_get_parent(g_scui.ch_p[i]),LV_EVENT_CLICKED,NULL);
#ifdef SOLIS_PANEL
 if(meter_style()){
    unsigned n=lv_obj_get_child_cnt(detail);
    limit_tap(276,23);
    assert(lv_obj_get_child_cnt(detail)==n+1);
    limit_tap(25,22);
    assert(lv_scr_act()==detail && lv_obj_get_child_cnt(detail)==n);
 }
#endif
#ifdef CHANNEL_LIMITS
 if(i<3){
    if(meter_style())check_port_tools(i);
    lv_event_send(limits_tile,LV_EVENT_CLICKED,NULL);
    if(!limits_layer)abort();
    snap("limits");
    if(i==1 && meter_style())snap("limits-usb2");
    if(meter_style()){
        int cause;
        assert(budget_limit(draft_limits,false,9,3,&cause)==2700 && cause==SAMPLE_CABLE);
        limit_tap(220,105);limit_tap(143,183);
        assert(limit_code()==65 && draft_limits.in_w==100);
        snap(((const char*[]){"power-pad","c2-power-pad","c3-power-pad"})[i]);
        limit_tap(330,279);
        assert(draft_limits.in_w==65 && limits_get(i).in_w==100);
        limit_tap(289,24);
        assert(test_volts==20 && test_amps==3);
        limit_tap(375,230);
        assert(test_amps==5 && budget_limit(draft_limits,false,20,5,&cause)==6500 && cause==SAMPLE_POWER);
        snap(((const char*[]){"budget","c2-budget","c3-budget"})[i]);
        limit_tap(25,24);
        assert(draft_limits.in_w==65 && limits_get(i).in_w==100);
    }
    lv_event_send(limit_keys[2],LV_EVENT_CLICKED,NULL);
    if(meter_style()){
        assert(!strcmp(lv_label_get_text(limits_text),"自动"));
        snap(((const char*[]){"limit-keypad","c2-limit-keypad","c3-limit-keypad"})[i]);
    }else snap("limit-keypad");
    strcpy(digits,"2.52");if(limit_code())abort();
    strcpy(digits,"2.55");if(limit_code()!=51)abort();
    lv_event_send(limits_ok,LV_EVENT_CLICKED,NULL);
    if(draft_limits.in_bus!=51 || port_limits_valid(draft_limits))abort();
    lv_event_send(limits_save,LV_EVENT_CLICKED,NULL);
    if(focus_limit!=3)abort();
    if(meter_style())assert(strcmp(lv_label_get_text(limits_text),"自动"));
    strcpy(digits,"3.00");lv_event_send(limits_ok,LV_EVENT_CLICKED,NULL);
    draft_limits.in_w=45;draft_limits.out_w=65;
    draft_limits.in_bat=40;draft_limits.out_bat=70;
    lv_event_send(limits_save,LV_EVENT_CLICKED,NULL);
    if(limits_layer || limits_get(i).in_bus!=51 || limits_get(i).out_bus!=60)abort();
    lv_event_send(limits_tile,LV_EVENT_CLICKED,NULL);snap("limits-saved");
    if(meter_style()){
        if(!i)snap("meter-limits-manual");
        limit_tap(70,163);
        assert(!draft_limits.in_bus && !draft_limits.out_bus);
        assert(draft_limits.in_w==45 && draft_limits.out_w==65 &&
               draft_limits.in_bat==40 && draft_limits.out_bat==70);
        if(!i)snap("meter-limits-auto");
        assert(limits_get(i).in_bus==51 && limits_get(i).out_bus==60);
        limit_tap(66,285);
        lv_event_send(limits_tile,LV_EVENT_CLICKED,NULL);
        assert(draft_limits.in_bus==51 && draft_limits.out_bus==60);
    }
    for(int side=0;side<2;side++){
        limit_tap(side?390:223,162);
        if(focus_limit!=2+side)abort();
        if(!meter_style() || (!i && side))snap("limits-manual-pad");
        if(meter_style() && !i && !side)snap("meter-manual-in");
        limit_tap(95,280);
        if(draft_limits.in_bus || draft_limits.out_bus)abort();
        limit_tap(60,285);
        if(limits_layer || limits_get(i).in_bus!=51 || limits_get(i).out_bus!=60)abort();
        lv_event_send(limits_tile,LV_EVENT_CLICKED,NULL);
    }
    if(meter_style())limit_tap(90,158);
    else {limit_tap(223,162);limit_tap(95,280);}
    limit_tap(395,285);
    if(limits_layer)abort();
    lv_event_send(limits_tile,LV_EVENT_CLICKED,NULL);
    if(draft_limits.in_bus || draft_limits.out_bus || draft_limits.in_w!=45 ||
       draft_limits.out_w!=65 || draft_limits.in_bat!=40 || draft_limits.out_bat!=70)abort();
    if(!meter_style() || !i)snap("limits-auto-restored");
    if(i==0 && meter_style())snap("limits-usb1");
    limit_reset(NULL);limit_close(NULL);
    if(limits_get(i).in_w!=45)abort();
    limits_request(i,(port_limits)PORT_DEFAULTS);
    if(meter_style() && i>0)limit_summary();
    if(i==2)lv_event_send(dc_tabs[1],LV_EVENT_CLICKED,NULL);
 }
#endif
 snap((const char*[]){"port1","port2","dc","temperature"}[i]);
#ifdef CHANNEL_LIMITS
 if(i==3){
    bool before=xt30_internal();
    xt30_set_internal(true);
    home_text(g_scui.ch_v[3],"23.7V");
    home_text(g_scui.ch_i[3],"0.00A");
    home_text(g_scui.ch_p[3],"0.0W");
    sync_meter(3);
    if(strcmp(lv_label_get_text(meter[1]),"23.7V"))abort();
    home_text(g_scui.ch_dir[3],"N/A");
    sync_meter(3);
    if(strcmp(lv_label_get_text(meter[1]),"-- V"))abort();
    home_text(g_scui.ch_dir[3],"IDLE");
    xt30_set_internal(before);
 }
#endif
 if(i==2){
#ifdef CHANNEL_LIMITS
    check_dc_panel();
#else
    lv_obj_add_state(UI(sw_DC_OUT),LV_STATE_CHECKED);
    lv_event_send(UI(sw_DC_OUT),LV_EVENT_VALUE_CHANGED,NULL);
    snap("dc-confirm");solis_test_answer(false);
    if(lv_obj_has_state(UI(sw_DC_OUT),LV_STATE_CHECKED) || g_dc_output_on)abort();
    g_dc_output_on=1;sync_panel(NULL);
    snap("output");
    g_dc_output_on=0;sync_panel(NULL);
    if(lv_obj_has_state(UI(sw_DC_IN),LV_STATE_DISABLED))abort();
#endif
 }
 lv_event_send(lv_obj_get_child(detail,0),LV_EVENT_CLICKED,NULL);
 if(detail||lv_scr_act()!=guider_ui.screen_C)abort();
 }
 lv_event_send(lv_obj_get_parent(g_scui.cap_val[0]),LV_EVENT_CLICKED,NULL);
 snap("battery");
 lv_event_send(lv_obj_get_child(lv_scr_act(),0),LV_EVENT_CLICKED,NULL);
}
#endif
