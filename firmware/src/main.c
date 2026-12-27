#include "solis.h"
#include "startup_stats.h"
#include "bus_profile.h"
#ifdef SOLIS_SCHEDULED
#include "port_sample.h"
#ifdef SOLIS_SERVICES
#include "acquisition.h"
#include "bms_link.h"
#include "channel_limits.h"
#include "port_settings.h"
#include "incidents.h"
#include "phone_settings.h"
#include "thermal.h"
#include "refresh_slice.h"
#endif
#endif
#ifdef SOLIS_BOOT_TRACE
extern void trace_boot(unsigned stage);
#define BOOT_STEP(n) trace_boot(n)
#else
#define BOOT_STEP(n) ((void)0)
#endif
#ifdef SOLIS_BETA
#include "bq_view.h"
#endif
/* The signed application inherits the BL clock and enters its own slot. */
#include "at32f435_437_board.h"
#include "at32f435_437_clock.h"
#include "stdio.h"
#include "usb_conf.h"
#include "usb_core.h"
#include "usbd_int.h"
#include "usb_upgrade.h"
#include "next_request.h"

#include "ertc.h"
#include "adc.h"
#include "gpio.h"
#include "spi_flash.h"
#include "../storage/worker.h"

#include "lcd_ili9488.h"
#include "i2c.h"
#include "ft6236.h"
#include "SW6306.h"
#include "INA226.h"

#include "FreeRTOS.h"
#include "task.h"
#include "lvgl.h"
#include "lv_port_disp_template.h"
#include "lv_port_indev_template.h"
#include "lv_demo_stress.h"

#include <string.h>
#include "gui_guider.h"
#include "bg_selector.h"
#include "screen_C_ui.h"
#include "language.h"
#include "sleep_ctrl.h"
#ifdef SOLIS_SERVICES
#include "wall_clock.h"
#include "energy_log.h"
#include "xt30_counter.h"
#endif
#include "ui_interact.h"
#include "at32f435_437_flash.h"  /* Flash 操作接口：解锁/擦除/加锁 */
#include "sys_config.h"
#include "bq40z80.h"            /* BQ40Z80底层驱动(SMBus,I2C2硬件接口,与Dev1共享硬件I2C2) */
#include "bq_config.h"          /* BQ40Z80参数配置(DataFlash读写/校准/保护) */
#include "voltage_chart.h"      /* 电压曲线图表 */
#include "battery_monitor.h"    /* 电池监控模块 */
#include "xt30.h"
#include "soc.h"                /* SOC/SOH/循环次数/剩余时间等 */
#include "dc_ctrl.h"            /* DC 输出控制 */
#include "input_ctrl.h"         /* DC 输入/MPPT 控制 */

/* PD300 reads this legacy image identifier directly from the BIN. */
static const char image_id[] __attribute__((used,section(".solis_id"))) =
    "Solis " SOLIS_VERSION " / " APP_FW_VERSION;

lv_ui guider_ui;

/* 任务句柄 */
TaskHandle_t task_breath_led_handle;
TaskHandle_t task_lvgl_gui_handle;
TaskHandle_t task_i2c_hw1_handle;
TaskHandle_t task_i2c_hw2_handle;
TaskHandle_t task_i2c_hw3_handle;
TaskHandle_t task_i2c_sw_handle;
TaskHandle_t task_system_aux_handle;
TaskHandle_t task_usb_msc_handle;

/* 任务函数声明 */
void task_breath_led_func(void *pvParameters);
void task_lvgl_gui_func(void *pvParameters);
void task_i2c_hw1_func(void *pvParameters);
void task_i2c_hw2_func(void *pvParameters);
void task_i2c_hw3_func(void *pvParameters);
void task_i2c_sw_func(void *pvParameters);
void task_system_aux_func(void *pvParameters);
void task_usb_msc_func(void *pvParameters);


void settings_btn_cb(lv_event_t * e);


otg_core_type otg_core_struct;

/* SW6306 寄存器缓存（用于 LVGL 显示） */
void usb_clock48m_select(usb_clk48_s clk_s);
void usb_gpio_config(void);
void usb_low_power_wakeup_config(void);

/* FreeRTOS配置 */
/* 任务堆栈大小(单位:字,每字4字节;每个任务独立宏,方便单独调整) */
#define STACK_TASK_BREATH_LED   512U   // 呼吸灯+ADC采样(2KB)
#define STACK_TASK_LVGL_GUI     2048U  // LVGL界面渲染(8KB)
#define STACK_TASK_I2C_HW1      512U   // 硬件I2C1(保留)(2KB)
#define STACK_TASK_USB_MSC      512U   // USB大容量存储(2KB)
#define STACK_TASK_I2C_HW2      512U   // 硬件I2C2/SW6306设备1(2KB)
#define STACK_TASK_I2C_HW3      512U   // 硬件I2C3/SW6306设备2(2KB)
#define STACK_TASK_I2C_SW       512U   // 软件I2C/SW6306设备3+INA226(2KB)
#define STACK_TASK_SYSTEM_AUX   512U   // 系统辅助(2KB)
/* 任务优先级(每个任务独立宏,方便单独调整;合法范围0~4,4最高) */
#define PRIO_TASK_BREATH_LED    3U   // 呼吸灯+ADC采样
#define PRIO_TASK_LVGL_GUI      4U   // LVGL界面渲染(最高,保证UI流畅)
#define PRIO_TASK_I2C_HW1       3U   // 硬件I2C1(保留)
#define PRIO_TASK_USB_MSC       2U   // USB大容量存储(USB枚举耗时较长,优先级低于GUI,避免卡顿影响LVGL刷新)
#define PRIO_TASK_I2C_HW2       3U   // 硬件I2C2(SW6306设备1)
#define PRIO_TASK_I2C_HW3       3U   // 硬件I2C3(SW6306设备2)
#define PRIO_TASK_I2C_SW        3U   // 软件I2C(SW6306设备3+INA226; 软件I2C时序要求严格, 不能被BQ40Z80打断过长)
#define PRIO_TASK_SYSTEM_AUX    1U   // 系统辅助(电池/SOC/风扇)

volatile u8 TEST = 0;
INA226 ina226_dev;

/* Development and distribution use the same signed slot and vector offset. */
#ifdef SOLIS_DEV_SLOT
#include "loader.h"
#ifndef SOLIS_BOOT_TRACE
#include "panel_handoff.h"
#define SLOT_PANEL_HANDOFF 1
#endif
static bool trial_boot;
#ifdef SOLIS_SERVICES
#include "boot_check.h"
static boot_job boot_work;
bool boot_storage_busy(void){return boot_busy(&boot_work) || log_device_busy();}
#endif
#define APP_VTOR_OFFSET (slot_base(SOLIS_DEV_SLOT)+HEADER-0x08000000u)
#elif defined(APP_BASE_OLDIAP)
#define APP_VTOR_OFFSET              0x6000   /* 老 IAP 布局: APP 位于 0x08006000 */
#else
#define APP_VTOR_OFFSET              0x20000  /* 新 IAP 布局: APP 位于 0x08020000 */
#endif



/* 看门狗(8秒超时)
 * LIRC 40kHz / 256分频 ≈ 156Hz, 重载值1250 -> 超时约8.0秒
 * 喂狗策略: GUI任务检测I2C2硬件心跳(最近3秒内)来喂狗
 * => GUI任务持续运行且I2C2硬件正常时, 每8秒内必须喂狗 */
static volatile uint32_t g_hw2_hb_tick = 0;   /* I2C2硬件心跳时间(tick计数) */

static void wdt_init_8s(void)
{
    wdt_register_write_enable(TRUE);
    wdt_divider_set(WDT_CLK_DIV_256); /* 40kHz/256 约156Hz */
    wdt_reload_value_set(1250); /* 重载值: 1250/156 约8秒 */
    wdt_counter_reload();
    wdt_enable();
}

#ifdef SOLIS_SERVICES
static bool gauge_dirty;
static board_value display_temperature;
// Home and the split temperature table have the same expiry. A failed
// attempt must not discard a good, recent sample or keep one forever.
static float visible_ic(const acq_snapshot *s){
    unsigned i=__builtin_ctz(PORT_IC);
    return (s->valid&PORT_IC) && xTaskGetTickCount()-s->last_ms[i]<=6000?s->value.port.ic:0;
}
static bool temperature_dirty;
static void display_temperature_changed(const board_value *sample)
{
    display_temperature=*sample;
    temperature_dirty=true;
}
static int16_t fan_peak;
static void fan_temperature_changed(const board_value *sample)
{
    fan_peak=thermal_max_mos(sample);
}
static void home_changed(unsigned device,uint32_t fields,void *context)
{
    (void)fields;
    (void)context;
    if(device==GAUGE)gauge_dirty=true;
}
#endif

#if defined(SOLIS_DEV_SLOT) && defined(SOLIS_SERVICES)
// A resident BL only guarantees the power latch. Do not reconfigure PH0,
// the keys, the touch interrupt or the DC trigger while preparing the fan.
static __attribute__((noinline)) void fan_pin_init(void)
{
    gpio_init_type pin;
    crm_periph_clock_enable(CRM_GPIOH_PERIPH_CLOCK,TRUE);
    startup_fan_sample(FAN_INHERITED);
    gpio_bits_reset(GPIOH,GPIO_PINS_2); // preload off before enabling output
    gpio_default_para_init(&pin);
    pin.gpio_pins=GPIO_PINS_2;
    pin.gpio_mode=GPIO_MODE_OUTPUT;
    pin.gpio_out_type=GPIO_OUTPUT_PUSH_PULL;
    pin.gpio_pull=GPIO_PULL_NONE;
    pin.gpio_drive_strength=GPIO_DRIVE_STRENGTH_STRONGER;
    gpio_init(GPIOH,&pin);
}
#endif

int main(void)
{
    /* 发布版本：设置中断向量表偏移（IAP 方式） */
    nvic_vector_table_set(NVIC_VECTTAB_FLASH, APP_VTOR_OFFSET);



    BOOT_STEP(2);
    wk_system_clock_config();
#if defined(SOLIS_DEV_SLOT) && defined(SOLIS_SERVICES)
    fan_pin_init();
#endif

    /* 清CRM复位标志(读后清除, 防下次上电误判) */
    crm_flag_clear(CRM_ALL_RESET_FLAG);
#ifdef SLOT_PANEL_HANDOFF
    slot_panel_begin();
#endif

    /* 加载系统配置(语言/休眠/UI/亮度/LED模式等)提前到LED初始化之前:
     * 319行的LED初始占空比需要读取g_sys_config.led_mode, 关闭模式上电即保持灭灯 */
    BOOT_STEP(3);
    sys_config_load();
#ifdef SOLIS_SERVICES
    sw1_bind_limit_reads();
    limits_load();
    bt_boot_init();
#endif

    // LVGL心跳
    BOOT_STEP(4);
    TMR2_TIMX_init(1);
#ifndef SLOT_PANEL_HANDOFF
    // 10kHz PWM
    TMR1_PWM_Init(10000);

    TMR1_SetCh1Duty(0);  /* 背光初始关闭: 等待UI首帧渲染完成再点亮(避免花屏), 首帧后由GUI任务开启 */
#endif
    /* LED初始占空比: 关闭模式(led_mode==2)直接灭, 其余模式50%亮作上电指示
     * (呼吸灯任务启动后按g_sys_config.led_mode接管, sys_config_load已在前面完成) */
    TMR1_SetCh2Duty(g_sys_config.led_mode == 2 ? 0 : 50);
    BOOT_STEP(5);
    ertc_init();
#ifndef SOLIS_DEV_SLOT
    consume_next_request();
#endif

    nvic_priority_group_config(NVIC_PRIORITY_GROUP_4);

    /* SPI Flash, USB MSC要用 */
    BOOT_STEP(6);
    spi_flash_init();
#ifdef SOLIS_DEV_SLOT
    BOOT_STEP(7);
    boot_state boot;
    if(state_load(&boot))trial_boot=boot.phase==TRIAL && boot.slot!=SOLIS_DEV_SLOT;
#endif

    BOOT_STEP(8);
    usb_gpio_config();

#ifdef USB_LOW_POWER_WAKUP
    usb_low_power_wakeup_config();
#endif

    crm_periph_clock_enable(OTG_CLOCK, TRUE);

    usb_clock48m_select(USB_CLK_HICK);

    nvic_irq_enable(OTG_IRQ, 0, 0);

    solis_usb_init();

    /* (sys_config_load已提前至时钟初始化后, 为LED初始占空比提供led_mode) */

    BOOT_STEP(9);
    language_init();
    sleep_ctrl_init();
    dc_ctrl_init();
    input_ctrl_init();
    voltage_chart_init();

    /* 看门狗初始化(在所有任务创建前启动) */
    /* 超时8秒, GUI/I2C2心跳正常时持续喂狗 */
    BOOT_STEP(10);
    wdt_init_8s();

    taskENTER_CRITICAL();

#ifdef SOLIS_SERVICES
    acquisition_init(home_changed);
#endif
    xTaskCreate(task_breath_led_func,
                "task_breath_led",
                STACK_TASK_BREATH_LED,
                NULL,
                PRIO_TASK_BREATH_LED,
                &task_breath_led_handle);

    xTaskCreate(task_lvgl_gui_func,
                "task_lvgl_gui",
                STACK_TASK_LVGL_GUI,
                NULL,
                PRIO_TASK_LVGL_GUI,
                &task_lvgl_gui_handle);

    xTaskCreate(task_i2c_hw1_func,
                "task_i2c_hw1",
                STACK_TASK_I2C_HW1,
                NULL,
                PRIO_TASK_I2C_HW1,
                &task_i2c_hw1_handle);

    // 4. 低优先级存储任务，串行处理引导状态及 SPI 日志
    xTaskCreate(task_usb_msc_func,
                "task_usb_msc",
                STACK_TASK_USB_MSC,
                NULL,
                PRIO_TASK_USB_MSC,
                &task_usb_msc_handle);

    xTaskCreate(task_i2c_hw2_func,
                "task_i2c_hw2",
                STACK_TASK_I2C_HW2,
                NULL,
                PRIO_TASK_I2C_HW2,
                &task_i2c_hw2_handle);

    xTaskCreate(task_i2c_hw3_func,
                "task_i2c_hw3",
                STACK_TASK_I2C_HW3,
                NULL,
                PRIO_TASK_I2C_HW3,
                &task_i2c_hw3_handle);

    xTaskCreate(task_i2c_sw_func,
                "task_i2c_sw",
                STACK_TASK_I2C_SW,
                NULL,
                PRIO_TASK_I2C_SW,
                &task_i2c_sw_handle);

    xTaskCreate(task_system_aux_func,
                "task_system_aux",
                STACK_TASK_SYSTEM_AUX,
                NULL,
                PRIO_TASK_SYSTEM_AUX,
                &task_system_aux_handle);

    taskEXIT_CRITICAL();

    BOOT_STEP(11);
    startup_begin();
    vTaskStartScheduler();

    /* 正常情况下不会执行到这里 */
    while(1);
}

/* 呼吸灯任务 */
void task_breath_led_func(void *pvParameters)
{
    (void)pvParameters;
    vTaskDelay(pdMS_TO_TICKS(10));
    adc_init();

    while(1)
    {
#ifdef SOLIS_SERVICES
        acquisition_adc();
#else
        if(g_adc_conv_done_flag){
            adc_update_sample_data();
        }
#endif
    
        /* LED指示灯模式(g_sys_config.led_mode, 背光设置页配置存Flash):
         * 0=心跳闪(默认,每5秒闪200ms) 1=呼吸灯(3秒渐亮渐暗) 2=关闭 */
        if(g_sys_config.led_mode == 2)      Breath_Led_Ctrl(0, 0);
        else if(g_sys_config.led_mode == 1) Breath_Led_Ctrl(1, 7);
        else                                Breath_Led_Ctrl(1, 6);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* LVGL GUI任务 */
/* 双击 KEY1 后倒计时结束，执行原有断电顺序。 */
static void system_power_off(void)
{
    DC_Dst_Trigger_Disable();   /* 关闭DC输出触发(GPIO直接拉低, 不依赖I2C) */
    Fan_Disable();
    TMR1_SetCh1Duty(0);
    vTaskDelay(pdMS_TO_TICKS(50));
    /* 写断电标记到备份寄存器DT6(纽扣电池供电,断电不丢):
     * 防止断电瞬间备份域欠压把DT1初始化标记打丢, 下次上电被误判为首次上电而重置时间 */
    pwc_battery_powered_domain_access(TRUE);
    ertc_bpr_data_write(ERTC_DT6, 0xDEAD);
    Buck_Disable();
    /* 所有GPIO切模拟输入高阻, 仅保留电源保持引脚输出低:
     * 断电垂死期消除引脚驱动级漏电路径(引脚配置在闭源库内实现) */
    Board_PowerOff_GPIO();
    while(1) { vTaskDelay(pdMS_TO_TICKS(1000)); }  /* MCU持续运行, 等待硬件断电 */
}

/* Use the SDK pack voltage in mV, independent of XT30 plug detection. */
static void pack_voltage_text(char *buf, size_t size, uint16_t mv)
{
    if (mv == 0 || mv == UINT16_MAX) {
        snprintf(buf, size, "--");
        return;
    }
    unsigned cv = ((unsigned)mv + 5U) / 10U;
    snprintf(buf, size, "%u.%02uV", cv / 100U, cv % 100U);
}

static volatile uint8_t fan_state;
static void screen_c_battery_refresh(void)
{
    char cbuf[24];

    if(g_scui.cap_val[0] == NULL) return;
#ifdef SOLIS_SERVICES
    bool measured=bq40z80_is_online();
    acq_snapshot snap;
    acquisition_copy(GAUGE,&snap);
    gauge_value *g=&snap.value.gauge;
    bms_info remote;
    bt_copy(&remote);
    bool wireless=bt_mode();
    if(wireless){
        measured=true;
        snap.valid=0;
        if(remote.state==BMS_LIVE){
            snap.valid=BQ_SOC|BQ_LEFT;
            g->percent=remote.soc;
            if(remote.id.brand==BMS_ANT){
                unsigned soh=remote.aux[0]>>8;
                if(soh<=100){g->health=soh;snap.valid|=BQ_SOH;}
            }else if(remote.id.brand==1){
                if(remote.aux[0]<=100){g->health=remote.aux[0];snap.valid|=BQ_SOH;}
                if(remote.aux[1]!=UINT16_MAX){g->cycles=remote.aux[1];snap.valid|=BQ_CYCLES;}
            }
        }
    }
    unsigned pct=measured?((snap.valid&BQ_SOC)?g->percent:101):soc_get_percent();
    solis_soc(pct);
    unsigned rem=measured?((snap.valid&BQ_LEFT)?g->remaining:UINT16_MAX):soc_get_remain_capacity_mah();
    if(wireless && remote.state==BMS_LIVE)snprintf(cbuf,sizeof cbuf,"%umAh",(unsigned)remote.left);
    else if(rem!=UINT16_MAX && (measured || rem))snprintf(cbuf,sizeof cbuf,"%umAh",rem);
    else strcpy(cbuf,"--");
    home_text(g_scui.cap_val[1],cbuf);
    if(measured && !(snap.valid&BQ_CYCLES))strcpy(cbuf,"--");
    else snprintf(cbuf,sizeof cbuf,"%u",measured?(unsigned)g->cycles:(unsigned)soc_get_cycle_count());
    home_text(g_scui.cap_val[2],cbuf);
    if(measured && !(snap.valid&BQ_SOH))strcpy(cbuf,"--");
    else snprintf(cbuf,sizeof cbuf,"%u%%",measured?(unsigned)g->health:(unsigned)soc_get_soh());
    home_text(g_scui.cap_val[3],cbuf);
    xt30_sample_t meter=xt30_internal()?solis_xt30_card():xt30_display_sample();
    uint16_t mv=meter.mv;
    int32_t ma=xt30_internal()?meter.ma:battery_get_total_current_ma();
    bool valid;
    if(wireless){
        valid=remote.state==BMS_LIVE;
        ma=valid?remote.ma:0;
        mv=valid?remote.mv:0;
    }else valid=measured?acquisition_pack(&ma,&mv,true):meter.valid;
    unsigned minutes=ma>0?soc_get_remain_charge_min():soc_get_remain_discharge_min();
    if(measured){
        uint32_t bit=ma>0?BQ_FULL_MIN:BQ_EMPTY_MIN;
        minutes=(snap.valid&bit) && xTaskGetTickCount()-snap.last_ms[__builtin_ctz(bit)]<=30000?
                (ma>0?g->full_min:g->empty_min):0;
    }
    int ntc[6],ic[3];
    for(unsigned i=0;i<6;i++)ntc[i]=display_temperature.ntc[i];
    for(unsigned i=0;i<3;i++){
        acquisition_copy(i,&snap);
        ic[i]=(int)visible_ic(&snap);
    }
    solis_core_temperature(display_temperature.core);
#else
    unsigned pct=soc_get_percent();
    solis_soc(pct);
    /* 容量mAh: BQ40Z80剩余容量, 随充放电实时变化; BQ离线/无效时显示"--" */
    {
        uint16_t rem = soc_get_remain_capacity_mah();
        if(rem != 0 && rem != 0xFFFF)
            snprintf(cbuf, sizeof(cbuf), "%umAh", (unsigned)rem);
        else
            snprintf(cbuf, sizeof(cbuf), "--");
        home_text(g_scui.cap_val[1], cbuf);
    }
    snprintf(cbuf, sizeof(cbuf), "%u", (unsigned)soc_get_cycle_count());
    home_text(g_scui.cap_val[2], cbuf);
    snprintf(cbuf, sizeof(cbuf), "%d%%", soc_get_soh());
    home_text(g_scui.cap_val[3], cbuf);
    uint16_t mv=soc_get_ina226_voltage_mv();
    bool measured=bq40z80_is_online();
    int32_t ma=measured?g_bq_cur_ma:battery_get_total_current_ma();
    if(xt30_internal()){
        // Use the same timestamp and validity for XT30, pack voltage and watts.
        xt30_sample_t s=solis_xt30_card();
        mv=s.mv;
        ma=xt30_pack_ma(s,measured,ma);
    }
    bool valid=mv && mv!=UINT16_MAX;
    unsigned minutes=ma>0?soc_get_remain_charge_min():soc_get_remain_discharge_min();
    int ntc[]={g_adc_sample_data.ntc1_temp,g_adc_sample_data.ntc2_temp,
               g_adc_sample_data.ntc3_temp,g_adc_sample_data.ntc4_temp,
               g_adc_sample_data.ntc5_temp,g_adc_sample_data.ntc6_temp};
    int ic[]={(int)SW6306_Dev1.data.adc_data[4],(int)SW6306_Dev2.data.adc_data[4],
              (int)SW6306_Dev3.data.adc_data[4]};
#endif
    solis_live(mv*(float)ma/1000000.0f,measured,valid,minutes,
               soc_get_soh(),ntc,ic,fan_state);
    pack_voltage_text(cbuf,sizeof cbuf,mv);
    home_text(g_scui.cap_val[5], cbuf);
    solis_home_cells(ma);
#ifdef SOLIS_DEV_SLOT
    if(lv_scr_act()==guider_ui.screen_C){
        if(measured && g_bq_cell_mv[0]>0)startup_mark(GUI_CELLS);
        if(mv && mv!=UINT16_MAX)startup_mark(GUI_VOLTAGE);
        if(strcmp(lv_label_get_text(g_scui.cap_val[1]),"--"))startup_mark(GUI_CAPACITY);
        if(pct>0 && pct<=100)startup_mark(GUI_NONZERO_SOC);
        if(ma && mv && mv!=UINT16_MAX)startup_mark(GUI_NONZERO_FLOW);
    }
#endif
}

static void temperature_label(lv_obj_t *label,float degrees)
{
    if(degrees>0 && degrees<200){
        char buf[16];
        snprintf(buf,sizeof(buf),"%.1f",degrees);
        home_text(label,buf);
    }else home_text(label,"NA");
}

#ifdef SOLIS_BETA
static void (*panel_flush)(lv_disp_drv_t *, const lv_area_t *, lv_color_t *);

static void flush_area(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *pixels)
{
    /* LVGL waits for the previous DMA before handing us the next area.
     * The IRQ clears flushing, so LVGL normally skips the idle wait_cb
     * that resets the V7 driver's timeout counter. Reset it before launch. */
    lcd_ili9488_flush_wait_cb(drv);
#ifdef SOLIS_SERVICES
    task_profile_flush((area->x2-area->x1+1u)*(area->y2-area->y1+1u));
#endif
    panel_flush(drv, area, pixels);
}
#endif

void task_lvgl_gui_func(void *pvParameters)
{
    (void)pvParameters;
    vTaskDelay(pdMS_TO_TICKS(10));

    startup_mark(GUI_BEGIN);
#ifdef SOLIS_SERVICES
    energy_clock(xTaskGetTickCount(),wall_now());
#endif
    BOOT_STEP(12);
    lv_init();
    BOOT_STEP(13);
    lv_port_disp_init();
#ifdef SOLIS_BETA
    lv_disp_t *display = lv_disp_get_default();
    lv_disp_drv_t *drv = display ? display->driver : NULL;
    if(drv && drv->wait_cb == lcd_ili9488_flush_wait_cb &&
       drv->flush_cb && drv->flush_cb != flush_area) {
        panel_flush = drv->flush_cb;
        drv->flush_cb = flush_area;
#ifdef SOLIS_SERVICES
        lv_timer_set_cb(display->refr_timer, refresh_slice);
#endif
    }
#endif
    BOOT_STEP(14);
    lv_port_indev_init();

    // Reuse LVGL's initial screen. No generated dashboard or floating toolbar.
    BOOT_STEP(15);
    guider_ui.screen_C=lv_scr_act();
    screen_C_ui_build(&guider_ui);
    bg_selector_init();
    bg_selector_set_main_screen_only(guider_ui.screen_C);
    BOOT_STEP(16);
#ifdef SOLIS_SERVICES
    thermal_subscription display_feed=thermal_subscribe(THERMAL_DISPLAY_MS,display_temperature_changed);
#endif
    startup_mark(GUI_BUILT);
    lv_obj_invalidate(guider_ui.screen_C);


    uint8_t bk_lighted = 0;  /* 首帧亮度调整完成 */
    bool poweroff_pending = false;
    TickType_t poweroff_start = 0;
    static lv_obj_t * s_pwoff_lbl = NULL;  /* 关机倒计时提示标签(顶层, 倒计时可见可取消) */
    static uint8_t s_pwoff_disp_sec = 0xFF;  /* 提示标签当前显示的剩余秒数(变化才刷新文本) */

    while(1)
    {
        startup_gui_begin();
        /* 普通应用首次点亮背光，BL2 分区应用从启动亮度过渡到用户亮度。 */
        if(!bk_lighted && g_lcd_first_flush_done
#ifdef SOLIS_SERVICES
           && painting.next==painting.count
#endif
        )
        {
            startup_mark(GUI_FLUSHED);
#ifdef SLOT_PANEL_HANDOFF
            bk_lighted = slot_panel_first_frame(lv_tick_get(), bg_selector_get_brightness());
#else
            bk_lighted = 1;
            TMR1_SetCh1Duty(bg_selector_get_brightness());
#endif
        }
        /* 5 ms 是任务主动休眠时间，不包含渲染和抢占。按 RTOS 实际经过时间倒计时。 */
        extern volatile uint8_t touch_int_flag;
        if(g_key_event != KEY_EVENT_NONE)
        {
            /* 双击开始关机倒计时，其他按键事件取消。 */
            poweroff_pending = g_key_event == KEY1_EVENT_DOUBLE_CLICK;
            if(poweroff_pending)log_checkpoint();
            poweroff_start = xTaskGetTickCount();
            g_key_event = KEY_EVENT_NONE;
            sleep_ctrl_on_activity();
        }
        /* 有触摸活动时取消关机,防止误触。
         * 注意: 触摸驱动改为每次LVGL采样主动轮询I2C后(修多点触控),touch_int_flag在
         * indev采样时即被清零,而本处检测每轮都晚于清零执行,几乎永远读到0——
         * "双击KEY1后3秒倒计时关机"期间触摸屏幕无法取消,3秒后必然断电关机
         * 补充判断FT6236_Instance.Touch_Count: 手指按住/点击屏幕期间>0,且与本检测
         * 同在GUI任务内(每30ms刷新,无跨任务竞争),可靠恢复触摸取消保护 */
        if(touch_int_flag || FT6236_Instance.Touch_Count > 0) poweroff_pending = false;

        /* 关机倒计时提示: 顶部显示"3秒断电 点屏取消"并每秒递减, 取消时删除
         * (让倒计时对用户可见, 避免"莫名其妙黑屏关机") */
        if(poweroff_pending)
        {
            TickType_t elapsed = xTaskGetTickCount() - poweroff_start;
            if(elapsed >= pdMS_TO_TICKS(3000)) system_power_off();
            uint8_t left_sec = 3 - elapsed / pdMS_TO_TICKS(1000);
            if(s_pwoff_lbl == NULL)
            {
                s_pwoff_lbl = lv_label_create(lv_layer_top());
                lv_obj_set_style_text_font(s_pwoff_lbl, &lv_font_SourceHanSerifSC_Regular_20, 0);
                lv_obj_set_style_text_color(s_pwoff_lbl, sol(DANGER), 0);
                lv_obj_align(s_pwoff_lbl, LV_ALIGN_TOP_MID, 0, 50);
            }
            if(left_sec != s_pwoff_disp_sec)
            {
                char buf[32];
                s_pwoff_disp_sec = left_sec;
                snprintf(buf, sizeof(buf), "%u\xE7\xA7\x92\xE6\x96\xAD\xE7\x94\xB5 \xE7\x82\xB9\xE5\xB1\x8F\xE5\x8F\x96\xE6\xB6\x88", (unsigned)left_sec);
                lv_label_set_text(s_pwoff_lbl, buf);
            }
        }
        else if(s_pwoff_lbl != NULL)
        {
            lv_obj_del(s_pwoff_lbl);
            s_pwoff_lbl = NULL;
            s_pwoff_disp_sec = 0xFF;
        }

        static uint32_t last_battery;
#ifdef SOLIS_SERVICES
        phone_settings_gui();
        acquisition_dispatch();
        bq_view_dispatch();
        bool had_temperature=display_feed.available;
        thermal_dispatch(&display_feed,xTaskGetTickCount());
        if(had_temperature && !display_feed.available){
            display_temperature=(board_value){0};
            temperature_dirty=true;
        }
        bool refresh=temperature_dirty || (gauge_dirty && lv_tick_elaps(last_battery)>=200);
        if(!last_battery || refresh || lv_tick_elaps(last_battery)>=1000){
            temperature_dirty=false;
            gauge_dirty=false;
#else
        if(!last_battery || lv_tick_elaps(last_battery)>=1000){
#endif
            last_battery=lv_tick_get();
            screen_c_battery_refresh();
        }

        /* 每 50ms 刷新一次 SW6306 / INA226 显示数据(与CH2/3采集节拍50ms对齐, 显示延迟最低) */
        static uint8_t sw6306_disp_cnt = 0;
        if(++sw6306_disp_cnt >= 10)
        {
            sw6306_disp_cnt = 0;

#ifdef SOLIS_SERVICES
            acq_snapshot latest;
            port_value ports[3];
            bool inputs_known=true;
            for(unsigned i=0;i<3;i++){
                acquisition_copy(i,&latest);
                ports[i]=latest.value.port;
                if((latest.valid&(PORT_VI|PORT_DIRECTION))!=(PORT_VI|PORT_DIRECTION) ||
                   xTaskGetTickCount()-latest.last_ms[2]>500 ||
                   xTaskGetTickCount()-latest.last_ms[1]>500)inputs_known=false;
                if(!(latest.valid&PORT_VI) || xTaskGetTickCount()-latest.last_ms[2]>3000)
                    ports[i].volts=ports[i].amps=ports[i].watts=0;
            }
            acquisition_copy(METER,&latest);
            meter_value meter=latest.value.meter;
            // INA226 freshness affects rendering, not the Next BL interlock.
#ifndef SOLIS_DEV_SLOT
            if(!(latest.valid&METER_VI) || xTaskGetTickCount()-latest.last_ms[0]>500)
                inputs_known=false;
#endif
            if(!(latest.valid&METER_VI) || xTaskGetTickCount()-latest.last_ms[0]>3000)
                meter=(meter_value){0};
            float vbus4=meter.uv/1000000.0f;
            float ibus4=meter.ua/1000000.0f;
            float pbus4=meter.uw/1000000.0f;
            float i_ina_raw=ibus4;
#else
            /* SW6306 设备1 数据 */
            float vbus = SW6306_Dev1.data.adc_data[0];
            float ibus = SW6306_Dev1.data.adc_data[1];
            float pbus = vbus * ibus;
            uint8_t fc_ind = SW6306_Dev1.data.fc_info.fast_charge_ind;

            /* SW6306 设备2 数据 */
            float vbus2 = SW6306_Dev2.data.adc_data[0];
            float ibus2 = SW6306_Dev2.data.adc_data[1];
            float pbus2 = vbus2 * ibus2;
            uint8_t fc_ind2 = SW6306_Dev2.data.fc_info.fast_charge_ind;

            /* SW6306 设备3 数据 */
            float vbus3 = SW6306_Dev3.data.adc_data[0];
            float ibus3 = SW6306_Dev3.data.adc_data[1];
            float pbus3 = vbus3 * ibus3;
            uint8_t fc_ind3 = SW6306_Dev3.data.fc_info.fast_charge_ind;

            /* INA226 设备4 数据 */
            float vbus4 =  ina226_dev.Result.BusVoltage_uV / 1000000.0f;
            float ibus4 =  ina226_dev.Result.Current_uA / 1000000.0f;
            float pbus4=ina226_dev.Result.Power_uW/1000000.0f;
            float i_ina_raw=ibus4;
#endif
            if(ibus4 < 0) ibus4 = -ibus4;
            if(ibus4 < 0.01f) ibus4 = 0;   /* <10mA置0:INA226噪声约1mA,小电流时取绝对值避免UI显示负电流 */
            if(pbus4 < 0) pbus4 = -pbus4;
            if(ibus4 == 0) pbus4 = 0;      /* 电流为零时功率也置零(避免乘出极小值) */

            char buf[32];

            static const char *fc_names[] = {
                "None", "QC2", "QC3", "QC3+", "FCP", "SCP", "PD FIX", "PD PPS",
                "PE 1.1", "PE 2.0", "--", "--", "--",
                "SFCP", "AFC", "UFCS"
            };

            {
                static const char * const dir_text[3] = {
                    "OUT",      /* 输出 */
                    "IN",       /* 输入 */
                    "IDLE"      /* 空闲 */
                };

                float cv[4], cc[4], cw[4];
                uint8_t fci[4];
                uint8_t dir[4], plug[4];
                uint8_t ri;
                /* XT30原始电流符号(ibus4上面已取绝对值): >0.3A输出 / <-0.3A输入 */
#ifdef SOLIS_SERVICES
                for(unsigned i=0;i<3;i++){
                    cv[i]=ports[i].volts;cc[i]=ports[i].amps;cw[i]=ports[i].watts;
                    fci[i]=ports[i].protocol;dir[i]=ports[i].direction;
                }
                cv[3]=vbus4;cc[3]=ibus4;cw[3]=pbus4;fci[3]=0;
#else
                cv[0] = vbus;  cc[0] = ibus;  cw[0] = pbus;  fci[0] = fc_ind;
                cv[1] = vbus2; cc[1] = ibus2; cw[1] = pbus2; fci[1] = fc_ind2;
                cv[2] = vbus3; cc[2] = ibus3; cw[2] = pbus3; fci[2] = fc_ind3;
                cv[3] = vbus4; cc[3] = ibus4; cw[3] = pbus4; fci[3] = 0;

                /* 方向: 0=输出 1=输入 2=空闲(CH1~3按sys_state, CH4按XT30电流符号) */
                dir[0] = SW6306_Dev1.data.sys_state.charge ? 1 :
                         (SW6306_Dev1.data.sys_state.discharge ? 0 : 2);
                dir[1] = SW6306_Dev2.data.sys_state.charge ? 1 :
                         (SW6306_Dev2.data.sys_state.discharge ? 0 : 2);
                dir[2] = SW6306_Dev3.data.sys_state.charge ? 1 :
                         (SW6306_Dev3.data.sys_state.discharge ? 0 : 2);
#endif
                dir[3] = (i_ina_raw > 0.3f) ? 0 : ((i_ina_raw < -0.3f) ? 1 : 2);
                /* 插入判定: 只认电流与充放状态(|I|>50mA或该芯片正在充/放)。
                 * 不能用电压判插入——SW6306输出口空口常态带5V(VBUS>0.5V恒真导致
                 * 没插线也显示PLUG, 2026-11-02真机验证), 也不用REG0x1D在线位
                 * (真机实测语义与注释相反: 未插=1/插入=0) */
                plug[0] = (cc[0] > 0.05f) || (cc[0] < -0.05f) || (dir[0] != 2);
                plug[1] = (cc[1] > 0.05f) || (cc[1] < -0.05f) || (dir[1] != 2);
                plug[2] = (cc[2] > 0.05f) || (cc[2] < -0.05f) || (dir[2] != 2);
                /* XT30/INA226无插入检测引脚: 同样只认电流(空口带电压不算) */
                plug[3] = (i_ina_raw > 0.05f) || (i_ina_raw < -0.05f);

                float input,output;
                port_totals(cw,dir,plug,&input,&output);
                bool dc=g_dc_output_on || g_dc_in_on, mppt=g_mppt_in_on;
                bool usb_ok=dir[2]!=0 && !dc && !mppt;
                solis_restart_state=restart_state(dc,mppt,poweroff_pending,plug,dir[2]);
#ifdef SOLIS_SERVICES
                if(!inputs_known && upgrade_idle(solis_restart_state,xt30_internal()))
                    solis_restart_state=REBOOT_PENDING;
#endif
                bool idle=upgrade_idle(solis_restart_state,xt30_internal()) &&
                          lv_scr_act()==guider_ui.screen_C;
#ifdef SOLIS_DEV_SLOT
                // Confirm only after the GUI and the I2C task have both run.
#ifdef SOLIS_SERVICES
                if(!solis_dev_ready)
                    solis_dev_ready=boot_poll(&boot_work,lv_tick_get(),g_hw2_hb_tick);
#else
                static bool storage, tested;
                if(!storage)storage=developer_storage_ready();
                if(storage && !tested && lv_tick_get()>=5000 && g_hw2_hb_tick &&
                   lv_tick_elaps(g_hw2_hb_tick)<1000){
                    tested=true;
                    solis_dev_ready=developer_confirm();
                }
#endif
                if(trial_boot && !solis_dev_ready && lv_tick_get()>=15000)
                    NVIC_SystemReset();
#endif
                solis_usb_poll(usb_ok && lv_tick_get()>2000, idle);
                solis_port_sample(cw,plug);
                solis_totals(input,output);
                for(ri = 0; ri < 4; ri++) {
                    if(ri==3 && xt30_internal())continue;
                    char cbuf[16];
                    /* 功率大字/V/I小字: 未插通道显示"--.-"占位 */
                    if(plug[ri]) {
                        if(cv[ri] < 10.0f) snprintf(cbuf, sizeof(cbuf), "%.2fV", cv[ri]);
                        else               snprintf(cbuf, sizeof(cbuf), "%.1fV", cv[ri]);
                        home_text(g_scui.ch_v[ri], cbuf);
                        if(cc[ri] < 10.0f) snprintf(cbuf, sizeof(cbuf), "%.2fA", cc[ri]);
                        else               snprintf(cbuf, sizeof(cbuf), "%.1fA", cc[ri]);
                        home_text(g_scui.ch_i[ri], cbuf);
                        if(cw[ri] < 100.0f) snprintf(cbuf, sizeof(cbuf), "%.1fW", cw[ri]);
                        else                snprintf(cbuf, sizeof(cbuf), "%.0fW", cw[ri]);
                        home_text(g_scui.ch_p[ri], cbuf);
                    } else {
                        home_text(g_scui.ch_v[ri], "--.-V");
                        home_text(g_scui.ch_i[ri], "--.-A");
                        home_text(g_scui.ch_p[ri], "--.-W");
                    }
                    /* Current can be detected before the controller reports a direction. */
                    if(dir[ri] > 2) dir[ri] = 2;
                    solis_port(ri,dir[ri],plug[ri] & 1);
                    home_text(g_scui.ch_dir[ri], plug[ri] && dir[ri]==2 ? "LIVE" : dir_text[dir[ri]]);
                    /* 协议文本: 未插强制None(SW6306拔线后协议指示寄存器可能保持旧值, 芯片不清则UI一直显示旧协议) */
                    if(ri < 3) {
                        if(!plug[ri] || fci[ri] > 15) fci[ri] = 0;
                        const char *protocol=fc_names[fci[ri]];
                        if(ri==2){
                            if(g_mppt_in_on)protocol="MPPT";
                            else if(g_dc_in_on||g_dc_output_on)protocol="DC";
                        }
                        home_text(g_scui.ch_pill[ri],protocol);
                    } else {
                        home_text(g_scui.ch_pill[ri], "XT30");
                    }

                }
            }
        }

        /* 温度区域刷新 */
        if(lv_scr_act() == guider_ui.screen_A_cont_TEMP && guider_ui.screen_A_cont_TEMP != NULL &&
           !lv_obj_has_flag(guider_ui.screen_A_cont_TEMP, LV_OBJ_FLAG_HIDDEN)) {
#ifdef SOLIS_SERVICES
            if(guider_ui.screen_A_label_MBAT_V)
                home_text(guider_ui.screen_A_label_MBAT_V,lv_label_get_text(g_scui.cap_val[5]));
            acq_snapshot temp;
            if(guider_ui.screen_A_label_MCU_T)
                temperature_label(guider_ui.screen_A_label_MCU_T,display_temperature.core/10.0f);
            lv_obj_t *q[]={guider_ui.screen_A_label_Q1A_T,guider_ui.screen_A_label_Q1B_T,
                guider_ui.screen_A_label_Q2A_T,guider_ui.screen_A_label_Q2B_T,
                guider_ui.screen_A_label_Q3A_T,guider_ui.screen_A_label_Q3B_T};
            for(unsigned i=0;i<6;i++)if(q[i])temperature_label(q[i],display_temperature.ntc[5-i]/10.0f);
            lv_obj_t *ic[]={guider_ui.screen_A_label_SW6306_1_T,guider_ui.screen_A_label_SW6306_2_T,
                guider_ui.screen_A_label_SW6306_3_T};
            for(unsigned i=0;i<3;i++)if(ic[i]){
                acquisition_copy(i,&temp);
                temperature_label(ic[i],visible_ic(&temp));
            }
#else
            char tbuf[16];
            /* 电池电压 */
            if(guider_ui.screen_A_label_MBAT_V != NULL) {
                pack_voltage_text(tbuf,sizeof tbuf,xt30_internal()?xt30_display_sample().mv:soc_get_ina226_voltage_mv());
                lv_label_set_text(guider_ui.screen_A_label_MBAT_V, tbuf);
            }
            /* MCU 内核温度 */
            if(guider_ui.screen_A_label_MCU_T != NULL) {
                temperature_label(guider_ui.screen_A_label_MCU_T,g_adc_sample_data.core_temp / 10.0f);
            }
            /* SW6306 芯片温度 */
            if(guider_ui.screen_A_label_SW6306_1_T != NULL) {
                temperature_label(guider_ui.screen_A_label_SW6306_1_T,SW6306_Dev1.data.adc_data[4]);
            }
            if(guider_ui.screen_A_label_SW6306_2_T != NULL) {
                temperature_label(guider_ui.screen_A_label_SW6306_2_T,SW6306_Dev2.data.adc_data[4]);
            }
            if(guider_ui.screen_A_label_SW6306_3_T != NULL) {
                temperature_label(guider_ui.screen_A_label_SW6306_3_T,SW6306_Dev3.data.adc_data[4]);
            }
            /* 外部 NTC 温度 */
            if(guider_ui.screen_A_label_Q1A_T != NULL) {
                temperature_label(guider_ui.screen_A_label_Q1A_T,g_adc_sample_data.ntc6_temp / 10.0f);
            }
            if(guider_ui.screen_A_label_Q1B_T != NULL) {
                temperature_label(guider_ui.screen_A_label_Q1B_T,g_adc_sample_data.ntc5_temp / 10.0f);
            }
            if(guider_ui.screen_A_label_Q2A_T != NULL) {
                temperature_label(guider_ui.screen_A_label_Q2A_T,g_adc_sample_data.ntc4_temp / 10.0f);
            }
            if(guider_ui.screen_A_label_Q2B_T != NULL) {
                temperature_label(guider_ui.screen_A_label_Q2B_T,g_adc_sample_data.ntc3_temp / 10.0f);
            }
            if(guider_ui.screen_A_label_Q3A_T != NULL) {
                temperature_label(guider_ui.screen_A_label_Q3A_T,g_adc_sample_data.ntc2_temp / 10.0f);
            }
            if(guider_ui.screen_A_label_Q3B_T != NULL) {
                temperature_label(guider_ui.screen_A_label_Q3B_T,g_adc_sample_data.ntc1_temp / 10.0f);
            }
#endif
        }

        /* 休眠控制轮询: 仅主界面A/B/C允许自动息屏,
         * 进入设置/图表等页面时禁用计时并保持亮屏(V18需求) */
        static uint32_t last_sleep_tick = 0;
        uint32_t now_sleep_tick = xTaskGetTickCount();
        if((now_sleep_tick - last_sleep_tick) >= pdMS_TO_TICKS(1000))
        {
            last_sleep_tick = now_sleep_tick;
#ifdef SOLIS_SERVICES
            wall_service();
            energy_clock(now_sleep_tick,wall_now());
#endif
            lv_obj_t *act_scr = lv_scr_act();
            uint8_t on_home = (act_scr == guider_ui.screen_C);
            sleep_ctrl_set_enabled(on_home);
            sleep_ctrl_poll();
        }

        /* DC 输出关闭时 UI 复位 */
        if(g_dc_ui_refresh_req)
        {
            g_dc_ui_refresh_req = 0;
            if(guider_ui.screen_A_sw_DC_OUT != NULL) {
                lv_obj_clear_state(guider_ui.screen_A_sw_DC_OUT, LV_STATE_CHECKED);
            }
            if(guider_ui.screen_A_cont__CH3_FRC != NULL) {
                lv_obj_add_flag(guider_ui.screen_A_cont__CH3_FRC, LV_OBJ_FLAG_HIDDEN);
            }
            if(guider_ui.screen_A_label_VIN_TISHI != NULL)
                lv_obj_clear_flag(guider_ui.screen_A_label_VIN_TISHI, LV_OBJ_FLAG_HIDDEN);
            if(guider_ui.screen_A_label_DCIN != NULL)
                lv_obj_clear_flag(guider_ui.screen_A_label_DCIN, LV_OBJ_FLAG_HIDDEN);
            if(guider_ui.screen_A_sw_DC_IN != NULL)
                lv_obj_clear_flag(guider_ui.screen_A_sw_DC_IN, LV_OBJ_FLAG_HIDDEN);
            if(guider_ui.screen_A_sw_MPPT != NULL) {
                lv_obj_clear_state(guider_ui.screen_A_sw_MPPT, LV_STATE_DISABLED);
            }
        }

        /* DC 输入 / MPPT 模式切换 UI 复位 */
        if(g_input_ui_refresh_req)
        {
            g_input_ui_refresh_req = 0;
            if(guider_ui.screen_A_sw_DC_IN != NULL) {
                lv_obj_clear_state(guider_ui.screen_A_sw_DC_IN, LV_STATE_CHECKED);
            }
            if(guider_ui.screen_A_sw_MPPT != NULL) {
                lv_obj_clear_state(guider_ui.screen_A_sw_MPPT, LV_STATE_CHECKED);
            }
        }

        /* 休眠状态处理 */
        if(sleep_ctrl_get_state() == SLEEP_STATE_AWAKE)
        {
            extern volatile uint8_t touch_int_flag;
            if(touch_int_flag)
            {
                sleep_ctrl_on_activity();
            }

            /* 渲染期间到达的按键留给下一轮统一处理，避免吞掉取消事件。 */
            voltage_chart_refresh();
#ifdef SOLIS_SERVICES
            if(!poweroff_pending)solis_incident_tick();
            gui_profile_render(true);
#endif
            lv_timer_handler();
#ifdef SOLIS_SERVICES
            gui_profile_render(false);
#endif
        }
        else
        {
            extern volatile uint8_t touch_int_flag;
            if(touch_int_flag)
            {
                touch_int_flag = 0;
                lv_indev_touch_swallow_arm();  /* 触摸唤醒的那次按下只亮屏, 不触发UI */
                sleep_ctrl_on_activity();
            }
            if(g_key_event != KEY_EVENT_NONE)
            {
                g_key_event = KEY_EVENT_NONE;
                sleep_ctrl_on_activity();
            }
        }
        /* 看门狗: GUI任务存活即喂狗(无条件)。
         * V17改动: 不再以I2C2心跳为喂狗条件——I2C2异常有自己的总线恢复机制,
         * 旧策略把它升级成整机重启(r12实测AL重启类), 得不偿失;
         * 无条件喂狗后, 看门狗只抓真正的系统冻结(GUI任务/调度器停摆) */
        wdt_counter_reload();
        startup_gui_end();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

/* 硬件I2C1任务(保留) */
void task_i2c_hw1_func(void *pvParameters)
{
    (void)pvParameters;
    vTaskDelay(pdMS_TO_TICKS(10));

    while(1)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

/* 硬件I2C2任务: SW6306设备1 */
/* shared with task_i2c_hw2 sw6306 stall handling + stage timing */
#ifndef SOLIS_SCHEDULED
static uint8_t  s_sw_last_ps = 0xFFU;  /* 上次端口状态字节(0x1D): 翻转=插拔事件(检测变化不依赖位的语义方向, 避开"未插=1/插入=0"语义混乱) */

#endif
volatile uint8_t g_bq_cb_active = 0;   /* 1=BQ cell balancing(OperationStatus[CB]), read by UI */


#ifdef SOLIS_BQ_PACED
// The I2C2 owner has already verified the complete OperationStatus response.
void solis_bq_operation(uint32_t status)
{
    g_bq_cb_active=(status & 0x10000000UL)!=0;
    bq_view_operation(status);
}
#else
/* 读取指定MAC子命令的32位状态值, 返回格式: [count][MAC命令2B][数据4B] */
static uint8_t bq_read_mac32(uint8_t mac, uint32_t *out)
{
    uint8_t b[8];
    uint8_t w[2];
    w[0] = mac;
    w[1] = 0x00U;
    if(I2C2_WriteBytes(BQ40Z80_ADDR_8BIT, BQ_CMD_MANUACCESS, w, 2) != 0) return 1;
    if(I2C2_ReadBytes(BQ40Z80_ADDR_8BIT, BQ_CMD_MANUBLOCK, b, 7) != 0) return 1;
    if((b[1] != mac) || (b[2] != 0x00U)) return 1;
    if(b[0] == 6U)        /* 4B payload: SafetyStatus/PFStatus/OperationStatus */
    {
        *out = (uint32_t)b[3] | ((uint32_t)b[4] << 8) |
               ((uint32_t)b[5] << 16) | ((uint32_t)b[6] << 24);
    }
    else if(b[0] == 5U)   /* 3B payload: ChargingStatus (24bit) */
    {
        *out = (uint32_t)b[3] | ((uint32_t)b[4] << 8) | ((uint32_t)b[5] << 16);
    }
    else if(b[0] == 4U)   /* 2B payload: SafetyAlert/PFAlert/GaugingStatus/MfgStatus/FETStatus */
    {
        *out = (uint32_t)b[3] | ((uint32_t)b[4] << 8);
    }
    else { return 1; }
    return 0;
}

static bool balance_icon_poll(void)
{
    /* UI均衡图标: 轻量OperationStatus轮询(~500ms); 离线时零总线访问并清平衡标志 */
#ifndef SOLIS_SCHEDULED
    static uint8_t div = 0;
    if(++div < 10U)return false;
    div=0;
#endif
    {
        bqcfg_status_t st = bq_config_get_status();
        if(g_bq40z80_online == 0U)
        {
            g_bq_cb_active = 0;
        }
        else if(st != BQCFG_ST_UNLOCKING && st != BQCFG_ST_WRITING &&
           !bq_config_df_busy())
        {
            uint32_t os = 0;
            if(bq_read_mac32(0x54U, &os) == 0U)
            {
#ifdef SOLIS_BETA
                bq_view_operation(os);
#endif
                g_bq_cb_active = (uint8_t)((os & 0x10000000UL) != 0UL);
            }
            return true; // Used this slot even when the transfer failed.
        }
    }
    return false;
}

#endif

/* The caller must exclude DataFlash transactions during the SBS MAC read. */
#ifdef SOLIS_SERVICES
#include "phone_report.h"
static __attribute__((noinline)) void phone_poll(void){
    static uint32_t sent;
    static uint8_t packet[76],sequence;
    static bool was_on;
    uint32_t now=xTaskGetTickCount();
    bool on=bt_sharing();
    static uint32_t checked;
    if(on && was_on && now-checked>=350){
        static uint8_t request[CONTROL_SIZE],response[CONTROL_REPLY];
        checked=now;
        memset(request,0,sizeof request);
        if(!I2C2_ReadBytes(0x58,CONTROL_REQUEST,request,sizeof request) &&
           !DMA1_CHANNEL5->dtcnt_bit.cnt && phone_offer(request,response))
            I2C2_WriteBytes(0x58,CONTROL_RESPONSE,response,sizeof response);
    }
    if(on==was_on && (!on || now-sent<1000))return;
    // Read the time for the preceding snapshot before advancing its sequence.
    if(on && was_on && now-sent<=2000){
        static uint8_t stamp[PHONE_TIME_SIZE],previous[PHONE_TIME_SIZE];
        memset(stamp,0,sizeof stamp);
        if(!I2C2_ReadBytes(0x58,PHONE_TIME_REG,stamp,sizeof stamp) &&
           !DMA1_CHANNEL5->dtcnt_bit.cnt && memcmp(previous,stamp,sizeof stamp)){
            wall_offer(stamp,sequence);
            memcpy(previous,stamp,sizeof stamp);
        }
    }
    memset(packet,0,sizeof packet);
    packet[0]='S';packet[1]='P';packet[2]=1;packet[3]=++sequence;
    if(on){
        packet[4]=1 | CONTROL_CAP | PHONE_TIME_CAP | (xt30_internal()?2:0) | (g_dc_output_on?4:0) |
            (g_dc_in_on?8:0) | (g_mppt_in_on?16:0);
        phone_u16(packet+6,SOLIS_BUILD_NUMBER);
        for(unsigned i=0;i<4;i++){
            acq_snapshot s;
            acquisition_copy(i==3?METER:i,&s);
            phone_port(packet,i,&s,xTaskGetTickCount());
        }
        if(!bt_mode()){
            packet[36]=1;
            if(g_sys_config.bq_connected && !g_bq_detect_req && bq40z80_is_online()){
                acq_snapshot gauge;
                acquisition_copy(GAUGE,&gauge);
                phone_wired(packet,&gauge,xTaskGetTickCount(),g_sys_config.bq_scale);
            }
        }
    }
    phone_seal(packet);
    I2C2_WriteBytes(0x58,0xa6,packet,packet[36]?76:40);
    sent=now;was_on=on;
}
static void gauge_service(port_clock_t *clock)
{
    bool enabled=g_sys_config.bq_connected;
    uint8_t request=g_bq_detect_req;
    if(request){
        g_bq_detect_req=0;
        acquisition_invalidate(GAUGE,UINT32_MAX);
        bq_view_poll(false,false);
        power_execute(GAUGE,enabled && request==1?GAUGE_DETECT:GAUGE_OFF,0,0);
        clock->detect=clock->slot+REPROBE_SLOTS;
    }
    bool online=enabled && bq40z80_is_online();
    if(enabled){
        power_execute(GAUGE,CONFIG_STEP,0,0);
        bqcfg_status_t st=bq_config_get_status();
        bool free=!bq_config_df_busy() && st!=BQCFG_ST_UNLOCKING && st!=BQCFG_ST_WRITING;
        if(!online && !request && free && poll_due(clock->slot,&clock->detect,REPROBE_SLOTS)){
            power_execute(GAUGE,GAUGE_DETECT,0,0);
            online=bq40z80_is_online();
        }
        if(online && free){
            acquisition_gauge_tick();
            if(!bq40z80_is_online()){
                acquisition_invalidate(GAUGE,UINT32_MAX);
                clock->detect=clock->slot+REPROBE_SLOTS;
                online=false;
            }
        }
        // Flash operations can pause SBS polling. Do not call that a disconnect.
        if(free)incident_link(true,online,xTaskGetTickCount());
        bq_view_poll(online,free);
    }else incident_link(false,false,xTaskGetTickCount());
    // The receiver exists independently of the selected battery source.
    // Keep all I2C2 transfers on the owning task, outside BQ Flash operations.
    if(!enabled || (!bq_config_df_busy() && bq_config_get_status()!=BQCFG_ST_UNLOCKING &&
                    bq_config_get_status()!=BQCFG_ST_WRITING)){
        receiver_service();
        if(!receiver_active()){
            if(bt_mode() && poll_due(clock->slot,&clock->sbs,8))bt_poll();
            else phone_poll();
        }
    }
    if(!online)g_bq_cb_active=0;
    g_hw2_hb_tick=lv_tick_get();
}
#else
static void poll_sbs(void)
{
    startup_mark(SBS_BEGIN);
    bus_begin(P_SBS);
    bq40z80_poll();
    bus_end(P_SBS);
    startup_mark(SBS_END);
#ifdef SOLIS_DEV_SLOT
    if(startup_pending(SBS_CAPACITY)){
        unsigned full=soc_get_full_capacity_mah();
        if(full && full!=UINT16_MAX)startup_mark(SBS_CAPACITY);
    }
#endif
}

#endif

#ifdef SOLIS_SERVICES
#define PORT_INIT(n) power_execute((n)-1,PORT_START,0,0)
#define PORT_CONFIG(n) power_execute((n)-1,PORT_APPLY,0,0)
#define PROTOCOL_SET(n,id,on) power_execute((n)-1,PORT_SWITCH,id,on)
#define SMALL_MODE(n,on) power_execute((n)-1,PORT_SMALL,0,on)
#else
#define PORT_INIT(n) sw6306_init(&SW6306_Dev##n)
#define PORT_CONFIG(n) sw6306_apply_user_config(&SW6306_Dev##n,1)
#define PROTOCOL_SET(n,id,on) sw6306_set_protocol_switch(&SW6306_Dev##n,id,on)
#define SMALL_MODE(n,on) ((on)?sw6306_enter_small_current(&SW6306_Dev##n):sw6306_exit_small_current(&SW6306_Dev##n))
#endif
void task_i2c_hw2_func(void *pvParameters)
{
    (void)pvParameters;

    vTaskDelay(pdMS_TO_TICKS(10));
    I2C2_Master_Init();
    vTaskDelay(pdMS_TO_TICKS(50));

    /* 加载设备1协议配置 */
    SW6306_Dev1.cfg.ufcs  = g_sys_config.proto_ufcs;
    SW6306_Dev1.cfg.scp_l = g_sys_config.proto_scp_l;
    SW6306_Dev1.cfg.scp_h = g_sys_config.proto_scp_h;
    SW6306_Dev1.cfg.pps   = g_sys_config.proto_pps;
    SW6306_Dev1.cfg.pd    = g_sys_config.proto_pd;

    /* 先初始化SW6306设备1, 再探测BQ40Z80: 避免BQ离线时多次重试把CH1上线时间拖后
     * (设备2/3无此前置, 顺序对齐后三通道同时上线) */
    vTaskSuspendAll();
    startup_mark(SW1_BEGIN);
#ifdef SOLIS_SERVICES
    startup_sw1(SW1_INIT, sw1_start());
#else
    startup_sw1(SW1_INIT, PORT_INIT(1));
#endif
    startup_mark(SW1_END);
#ifdef SOLIS_SERVICES
    incident_restore(0,power_policy(0,POLICY_BOOT_STATUS,NULL,NULL),xTaskGetTickCount());
#endif
    xTaskResumeAll();

    /* BQ连接开关(sys_config持久化, "其他设置"页可切): 开=上电检测BQ40Z80;
     * 关=I2C2上仅SW6306, 对BQ零访问(探测NACK连环总线恢复会扰动SW6306致Dev1不显示, 已在错误路径区分NACK) */
#ifdef SOLIS_SERVICES
    power_execute(GAUGE,g_sys_config.bq_connected?GAUGE_DETECT:GAUGE_OFF,0,0);
#else
    if(g_sys_config.bq_connected) {
        bq40z80_detect();
    } else {
        bq40z80_set_offline();
    }
#endif
    startup_mark(BQ_DETECT_END);

#ifdef SOLIS_SCHEDULED
    port_clock_t clock=port_clock_init(xTaskGetTickCount());
#else
    uint8_t bq_poll_cnt = 0;

    uint8_t bq_retry_cnt = 0;     /* BQ离线重试计数(每25次x200ms=5秒轻探一次SOC, 其余时间对BQ零读取) */
#endif
    while(1)
    {
#ifdef SOLIS_SERVICES
        phone_port_poll(0);
        limits_poll(0);
        protocols_poll(0);
#endif
        if(g_sw6306_config_dirty & 0x01) {
            PORT_CONFIG(1);
            g_sw6306_config_dirty &= ~0x01;
        }

        /* 协议开关更新 */
        if(g_proto_update_req) {
            if(g_proto_update_req & 0x01) {
                PROTOCOL_SET(1, 9, g_sys_config.proto_ufcs);
                PROTOCOL_SET(1, 16, g_sys_config.proto_ufcs);
            }
            if(g_proto_update_req & 0x02) {
                PROTOCOL_SET(1, 6, g_sys_config.proto_scp_l);
                PROTOCOL_SET(1, 17, g_sys_config.proto_scp_l);
            }
            if(g_proto_update_req & 0x04) {
                PROTOCOL_SET(1, 5, g_sys_config.proto_scp_h);
            }
            if(g_proto_update_req & 0x08) {
                uint8_t pps_actual = g_sys_config.proto_pps && g_sys_config.proto_pd;
                PROTOCOL_SET(1, 12, pps_actual);
            }
            if(g_proto_update_req & 0x10) {
                PROTOCOL_SET(1, 10, g_sys_config.proto_pd);
                uint8_t pps_actual = g_sys_config.proto_pps && g_sys_config.proto_pd;
                PROTOCOL_SET(1, 12, pps_actual);
            }
            g_proto_update_req = 0;
        }

        /* 小电流模式切换 */
        if(g_small_current_req != 0xFF) {
            if(g_small_current_req == 1) {
                SMALL_MODE(1,1);
            } else {
                SMALL_MODE(1,0);
            }
            g_small_current_req = 0xFF;
        }

        {
#ifdef SOLIS_SCHEDULED
            port_sample(&clock,0,false);
#else
            /* 与设备2/3(硬件I2C3 / 软件I2C4)完全一致: 每tick(50ms)全量采集一次,
             * 不分频、不整套重试、不静默冻结; 偶发失败下一tick自然重读 */
#ifdef SOLIS_SW1_SAMPLE
            sw_sample_begin();
#endif
#if defined(SOLIS_SW1_TRACE)
            startup_sw1(SW1_PORT, sw_trace_port(0));
#elif defined(SOLIS_SW1_PROBE)
            startup_sw1(SW1_PORT, sw1_probe_port());
#else
            startup_sw1(SW1_PORT, sw6306_read_port_status(&SW6306_Dev1));   /* 先读0x1C+0x1D,更新port_state供adc使用 */
#endif
            {   /* 插拔事件(端口状态字节翻转, 芯片硬件检测微秒级翻转): 立即清V/I与协议缓存,
                 * UI(50ms)即刻响应, 不等芯片ADC读数自然衰减(输出电容+内部平均滤波衰减可达6~30秒)。
                 * 不清sys_state: 充电宝充电(IN)不依赖A/C口, 拔线不应影响方向徽章 */
                uint8_t ps = *(uint8_t *)&SW6306_Dev1.data.port_state;
                if(ps != s_sw_last_ps)
                {
                    s_sw_last_ps = ps;
                    SW6306_Dev1.data.adc_data[0] = 0.0f;
                    SW6306_Dev1.data.adc_data[1] = 0.0f;
                    SW6306_Dev1.data.fc_info.fast_charge_ind = 0;
                }
            }
            startup_sw1(SW1_SYSTEM, sw6306_read_system_status(&SW6306_Dev1));  /* 再读0x18+0x19,更新sys_state供adc使用 */
            startup_mark(SW1_ADC_BEGIN);
            startup_sw1(SW1_ADC, sw6306_read_adc(&SW6306_Dev1));
            startup_mark(SW1_ADC_END);
#ifdef SOLIS_DEV_SLOT
            if(SW6306_Dev1.data.adc_data[4]>0)startup_mark(SW1_IC_VALID);
#endif
            startup_sw1(SW1_STATUS, sw6306_read_status_all(&SW6306_Dev1));     /* 读0x0E~0x15状态寄存器 */
#ifdef SOLIS_SW1_SAMPLE
            sw_sample_end();
#endif
#endif

#ifdef SOLIS_SERVICES
        gauge_service(&clock);
#else
#ifdef SOLIS_SCHEDULED
        bool gauge_busy=false;
#endif
        /* BQ连接开关运行时切换请求(UI开关回调置值): 1=立即探测上线 2=立即离线 */
        if(g_bq_detect_req != 0U)
        {
            if(g_bq_detect_req == 1U) { bq40z80_detect(); }
            else                      { bq40z80_set_offline(); }
            g_bq_detect_req = 0U;
#ifdef SOLIS_SCHEDULED
            gauge_busy=true;
            clock.detect=clock.slot+REPROBE_SLOTS;
            clock.sbs=clock.slot+1;
#endif
        }

        /* BQ 关闭时不访问总线。离线时每 5 秒轻探一次。 */
        if(g_sys_config.bq_connected)
        {
#ifdef SOLIS_SCHEDULED
            if(!gauge_busy && !bq_config_df_busy()){
                if(!bq40z80_is_online()){
                    if(poll_due(clock.slot,&clock.detect,REPROBE_SLOTS)){
                        bq40z80_detect();
                        clock.sbs=clock.slot+1;
                        gauge_busy=true;
                    }
                }else if(poll_due(clock.slot,&clock.sbs,SBS_SLOTS)){
                    poll_sbs();
                    if(!bq40z80_is_online())clock.detect=clock.slot+REPROBE_SLOTS;
                    gauge_busy=true;
                }
            }
#else
            if(++bq_poll_cnt >= 4)
            {
                bq_poll_cnt = 0;
                if(!bq40z80_is_online())
                {
                    if(++bq_retry_cnt >= 25) { bq_retry_cnt = 0; bq40z80_detect(); }
                }
                else if(!bq_config_df_busy())poll_sbs();
            }
#endif
            /* BQ40Z80参数配置状态机: 处理UI发起的DataFlash读写/校准/解锁等操作 */
            bq_config_poll();
        }
#ifdef SOLIS_SCHEDULED
        bool balance_busy=false;
        if(!g_sys_config.bq_connected || !bq40z80_is_online())g_bq_cb_active=0;
#ifndef SOLIS_BQ_PACED
        else if(!gauge_busy && poll_due(clock.slot,&clock.balance,BALANCE_SLOTS))
            balance_busy=balance_icon_poll();
#endif
        bool view_slot=!gauge_busy && !balance_busy && poll_due(clock.slot,&clock.view,VIEW_SLOTS);
#else
        bool balance_busy=balance_icon_poll();
#ifdef SOLIS_BETA
        bool view_slot=!balance_busy && bq_poll_cnt%2==1;
#endif
#endif
#ifdef SOLIS_DEV_SLOT
        g_hw2_hb_tick=lv_tick_get();
#endif
#ifdef SOLIS_BETA
        // Leave the SBS and port sampling schedule intact. No MAC access
        // during DF operations, on the SBS tick or on the balance icon tick.
        bool connected=g_sys_config.bq_connected && bq40z80_is_online();
        bqcfg_status_t state=bq_config_get_status();
        bq_view_poll(connected,view_slot && !bq_config_df_busy() &&
                     state!=BQCFG_ST_UNLOCKING && state!=BQCFG_ST_WRITING);
#else
        (void)balance_busy;
#endif
#endif
        }

#ifdef SOLIS_SCHEDULED
        port_wait(&clock,0);
#else
        vTaskDelay(pdMS_TO_TICKS(50));
#endif
    }
}

/* 硬件I2C3任务: SW6306设备2 */
void task_i2c_hw3_func(void *pvParameters)
{
    (void)pvParameters;

    vTaskDelay(pdMS_TO_TICKS(10));
    I2C3_Master_Init();
    vTaskDelay(pdMS_TO_TICKS(50));

    /* 加载设备2协议配置 */
    SW6306_Dev2.cfg.ufcs  = g_sys_config.proto_ufcs_ch2;
    SW6306_Dev2.cfg.scp_l = g_sys_config.proto_scp_l_ch2;
    SW6306_Dev2.cfg.scp_h = g_sys_config.proto_scp_h_ch2;
    SW6306_Dev2.cfg.pps   = g_sys_config.proto_pps_ch2;
    SW6306_Dev2.cfg.pd    = g_sys_config.proto_pd_ch2;

    vTaskSuspendAll();
    startup_mark(SW2_BEGIN);
    PORT_INIT(2);
    startup_mark(SW2_END);
#ifdef SOLIS_SERVICES
    incident_restore(1,power_policy(1,POLICY_BOOT_STATUS,NULL,NULL),xTaskGetTickCount());
#endif
    xTaskResumeAll();

#ifdef SOLIS_SCHEDULED
    port_clock_t clock=port_clock_init(xTaskGetTickCount());
#else
    uint8_t status_cnt = 0;
#endif
    while(1)
    {
#ifdef SOLIS_SERVICES
        phone_port_poll(1);
        limits_poll(1);
        protocols_poll(1);
#endif
        if(g_sw6306_config_dirty & 0x02) {
            PORT_CONFIG(2);
            g_sw6306_config_dirty &= ~0x02;
        }

        if(g_proto_update_req2) {
            if(g_proto_update_req2 & 0x01) {
                PROTOCOL_SET(2, 9, g_sys_config.proto_ufcs_ch2);
                PROTOCOL_SET(2, 16, g_sys_config.proto_ufcs_ch2);
            }
            if(g_proto_update_req2 & 0x02) {
                PROTOCOL_SET(2, 6, g_sys_config.proto_scp_l_ch2);
                PROTOCOL_SET(2, 17, g_sys_config.proto_scp_l_ch2);
            }
            if(g_proto_update_req2 & 0x04) {
                PROTOCOL_SET(2, 5, g_sys_config.proto_scp_h_ch2);
            }
            if(g_proto_update_req2 & 0x08) {
                uint8_t pps_actual = g_sys_config.proto_pps_ch2 && g_sys_config.proto_pd_ch2;
                PROTOCOL_SET(2, 12, pps_actual);
            }
            if(g_proto_update_req2 & 0x10) {
                PROTOCOL_SET(2, 10, g_sys_config.proto_pd_ch2);
                uint8_t pps_actual = g_sys_config.proto_pps_ch2 && g_sys_config.proto_pd_ch2;
                PROTOCOL_SET(2, 12, pps_actual);
            }
            g_proto_update_req2 = 0;
        }

        if(g_small_current_req2 != 0xFF) {
            if(g_small_current_req2 == 1) {
                SMALL_MODE(2,1);
            } else {
                SMALL_MODE(2,0);
            }
            g_small_current_req2 = 0xFF;
        }

#ifdef SOLIS_SCHEDULED
        port_sample(&clock,1,false);
        port_wait(&clock,1);
#else
#ifdef SOLIS_SW1_TRACE
        sw_trace_port(1);
#else
        sw6306_read_port_status(&SW6306_Dev2);
#endif
        {   /* 插拔事件: 端口状态字节翻转立即清V/I与协议缓存(同设备1逻辑, 三通道行为一致便于对照测试) */
            static uint8_t s_hw3_last_ps = 0xFFU;
            uint8_t ps2 = *(uint8_t *)&SW6306_Dev2.data.port_state;
            if(ps2 != s_hw3_last_ps)
            {
                s_hw3_last_ps = ps2;
                SW6306_Dev2.data.adc_data[0] = 0.0f;
                SW6306_Dev2.data.adc_data[1] = 0.0f;
                SW6306_Dev2.data.fc_info.fast_charge_ind = 0;
            }
        }
        sw6306_read_system_status(&SW6306_Dev2);
        sw6306_read_adc(&SW6306_Dev2);
        sw6306_read_status_all(&SW6306_Dev2);

        if(++status_cnt >= 10)
        {
            status_cnt = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
#endif
    }
}

/* 软件I2C任务: SW6306设备3+INA226 */
void task_i2c_sw_func(void *pvParameters)
{
    (void)pvParameters;

    vTaskDelay(pdMS_TO_TICKS(500));

    /* USB3 默认协议。服务版在初始化时合并此通道的独立协议设置。 */
    SW6306_Dev3.cfg.ufcs  = 1;
    SW6306_Dev3.cfg.scp_l = 1;
    SW6306_Dev3.cfg.scp_h = 1;
    SW6306_Dev3.cfg.pps   = 1;
    SW6306_Dev3.cfg.pd    = 1;


    {
        bus_begin(P_INIT_INA);
        startup_mark(INA_BEGIN);
        uint8_t ina_try;
        for(ina_try = 0; ina_try < 3; ina_try++) {
#ifdef SOLIS_SERVICES
            if(!power_execute(METER,METER_START,0,0))break;
#else
            if(INA226_Init(&ina226_dev, INA226_ADDR_0, 0.001, 20) == INA226_OK) break;
#endif
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        startup_mark(INA_END);
        bus_end(P_INIT_INA);
    }


	
	vTaskDelay(pdMS_TO_TICKS(100));
    /* 显式初始化Dev3快充协议开关(全开),防止sw6306_init因I2C错误提前返回时遗漏 */
#ifndef SOLIS_SERVICES
    vTaskSuspendAll();
#endif
    bus_begin(P_INIT_SW3);
    startup_mark(SW3_BEGIN);
    PORT_INIT(3);
    startup_mark(SW3_END);
#ifdef SOLIS_SERVICES
    incident_restore(2,power_policy(2,POLICY_BOOT_STATUS,NULL,NULL),xTaskGetTickCount());
#endif
    bus_end(P_INIT_SW3);
#ifndef SOLIS_SERVICES
    xTaskResumeAll();
#endif

#ifdef SOLIS_SCHEDULED
    port_clock_t clock=port_clock_init(xTaskGetTickCount());
#else
    uint8_t status_cnt = 0;
#endif
    while(1)
    {
#ifdef SOLIS_SERVICES
        phone_port_poll(2);
        limits_poll(2);
        protocols_poll(2);
#endif
        if(g_sw6306_config_dirty & 0x04) {
            PORT_CONFIG(3);
            g_sw6306_config_dirty &= ~0x04;
        }

        if(g_small_current_req3 != 0xFF) {
            if(g_small_current_req3 == 1) {
                SMALL_MODE(3,1);
            } else {
                SMALL_MODE(3,0);
            }
            g_small_current_req3 = 0xFF;
        }

        bus_begin(P_ROUND);
        dc_ctrl_poll();
        input_ctrl_poll();

        /* XT30 采样独立于 SW6306。仅在未初始化时走低频重试。 */
#ifdef SOLIS_SERVICES
        if(ina226_dev.Config.mInitialized)acquisition_meter();
        else if(poll_due(clock.slot,&clock.ina_retry,REPROBE_SLOTS))
            power_execute(METER,METER_START,0,0);
#else
        if(ina226_dev.Config.mInitialized) {
#ifdef SOLIS_SCHEDULED
            if(poll_due(clock.slot,&clock.ina,POWER_SLOTS)){
#endif
                bus_begin(P_INA);
                if(INA226_MeasureAll(&ina226_dev)==INA226_OK){
                    xt30_publish(ina226_dev.Result.BusVoltage_uV,ina226_dev.Result.Current_uA);
#ifdef SOLIS_DEV_SLOT
                    if(ina226_dev.Result.BusVoltage_uV>=5000000 && ina226_dev.Result.BusVoltage_uV<=36000000)
                        startup_mark(INA_VOLTAGE);
#endif
                }else startup_ina_error();
                bus_end(P_INA);
#ifdef SOLIS_SCHEDULED
            }
#endif
        } else {
#ifdef SOLIS_SCHEDULED
            if(poll_due(clock.slot,&clock.ina_retry,REPROBE_SLOTS))
                INA226_Init(&ina226_dev, INA226_ADDR_0, 0.001, 20);
#else
            static uint8_t ina_retry = 0;
            if(++ina_retry >= 100) { ina_retry = 0; INA226_Init(&ina226_dev, INA226_ADDR_0, 0.001, 20); }
#endif
        }
#endif
#ifdef SOLIS_SCHEDULED
        port_sample(&clock,2,g_dc_in_on || g_dc_output_on || g_mppt_in_on);
        bus_end(P_ROUND);
        port_wait(&clock,2);
#else
        sw6306_read_port_status(&SW6306_Dev3);   /* 先读0x1C+0x1D,更新port_state供adc使用 */
        {   /* 插拔事件: 端口状态字节翻转立即清V/I与协议缓存(同设备1/2逻辑, 三通道行为一致便于对照测试) */
            static uint8_t s_dev3_last_ps = 0xFFU;
            uint8_t ps3 = *(uint8_t *)&SW6306_Dev3.data.port_state;
            if(ps3 != s_dev3_last_ps)
            {
                s_dev3_last_ps = ps3;
                SW6306_Dev3.data.adc_data[0] = 0.0f;
                SW6306_Dev3.data.adc_data[1] = 0.0f;
                SW6306_Dev3.data.fc_info.fast_charge_ind = 0;
            }
        }
        sw6306_read_system_status(&SW6306_Dev3);  /* 再读0x18+0x19,更新sys_state供adc使用 */
        sw6306_read_adc(&SW6306_Dev3);
        sw6306_read_status_all(&SW6306_Dev3);       /* 读0x0E~0x15状态寄存器 */

        if(++status_cnt >= 10)
        {
            status_cnt = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
#endif
    }
}

/* 系统辅助任务 */
void task_system_aux_func(void *pvParameters)
{
    (void)pvParameters;
    vTaskDelay(pdMS_TO_TICKS(100));

    startup_mark(AUX_BEGIN);
    battery_monitor_init();

    /* 等待 INA226 首次有效数据 */
    for(int i = 0; i < 30; i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
        battery_monitor_update();
        startup_mark(AUX_SAMPLE);
        if(battery_get_total_voltage_mv() >= 5000){
            startup_mark(AUX_VOLTAGE);
            break;
        }
    }
    startup_mark(AUX_WAIT_END);
    soc_init();
    startup_mark(SOC_INIT_END);

    // The two-wire fan has no tachometer. Report the command, not RPM.
    Fan_Enable();
    fan_state=1;
    startup_fan_sample(FAN_ON);
    vTaskDelay(pdMS_TO_TICKS(3000));
    startup_fan_sample(FAN_HELD);
    Fan_Disable();
    fan_state=0;
    startup_fan_sample(FAN_OFF);
    startup_mark(FAN_TEST_END);
#ifdef SOLIS_SERVICES
    thermal_subscription fan_feed=thermal_subscribe(THERMAL_FAN_MS,fan_temperature_changed);
#endif

    while(1)
    {
#ifdef SOLIS_SERVICES
        thermal_dispatch(&fan_feed,xTaskGetTickCount());
#endif
        // Hold the last fan output if the sensor feed expires. An explicit
        // disable still takes effect even while waiting for fresh data.
        if(!g_sys_config.fan_enable){
            if(fan_state){
                Fan_Disable();
                fan_state=0;
            }
        }
#ifdef SOLIS_SERVICES
        else if(fan_feed.available)
        {
            int16_t max_temp=fan_peak;
#else
        else
        {
            int16_t max_temp = g_adc_sample_data.ntc1_temp;
            if(g_adc_sample_data.ntc2_temp > max_temp) max_temp = g_adc_sample_data.ntc2_temp;
            if(g_adc_sample_data.ntc3_temp > max_temp) max_temp = g_adc_sample_data.ntc3_temp;
            if(g_adc_sample_data.ntc4_temp > max_temp) max_temp = g_adc_sample_data.ntc4_temp;
            if(g_adc_sample_data.ntc5_temp > max_temp) max_temp = g_adc_sample_data.ntc5_temp;
            if(g_adc_sample_data.ntc6_temp > max_temp) max_temp = g_adc_sample_data.ntc6_temp;

#endif
            int16_t temp_c = max_temp / 10;
            int16_t on_threshold = (int16_t)g_sys_config.fan_on_temp;
            int16_t off_threshold = on_threshold - 5;

            /* 滞回控制 */
            if(!fan_state && temp_c >= on_threshold)
            {
                Fan_Enable();
                fan_state = 1;
            }
            else if(fan_state && temp_c <= off_threshold)
            {
                Fan_Disable();
                fan_state = 0;
            }
        }

        battery_monitor_update();
#ifdef SOLIS_DEV_SLOT
        if(battery_get_total_voltage_mv()>=5000)startup_mark(AUX_VOLTAGE);
#endif
        if(xt30_internal() && !bq40z80_is_online()){
            xt30_sample_t s=xt30_sample();
            xt30_pack_monitor(&g_battery,s);
            if(s.valid)soc_update();
        }else soc_update();
        startup_mark(AUX_LOOP_END);
        voltage_chart_task();

        /* 系统配置处理(Flash参数变更同步与UI状态机,不阻塞LVGL刷新) */
        sys_config_process();

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void settings_btn_cb(lv_event_t * e)
{
    (void)e;
    bg_selector_open_menu();
}

void task_usb_msc_func(void *pvParameters)
{
    (void)pvParameters;
    vTaskDelay(pdMS_TO_TICKS(100));

    while(1)
    {
#if defined(SOLIS_DEV_SLOT) && defined(SOLIS_SERVICES)
        // EP0 is IRQ-driven. Run the slow SPI2 journal at priority 2.
        boot_run(&boot_work);
#endif
#ifdef SOLIS_DEV_SLOT
        if(solis_dev_ready)
#endif
            log_worker(xTaskGetTickCount());
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* ============================================================
 * 中断服务函数
 * ============================================================ */

/* TMR2中断: LVGL 1ms时基+按键扫描 */
void TMR2_GLOBAL_IRQHandler(void)
{
    if(tmr_interrupt_flag_get(TMR2, TMR_OVF_FLAG) == SET)
    {
        lv_tick_inc(1);

        uint8_t evt1 = Key1_Scan_Process();
        uint8_t evt2 = Key2_Scan_Process();

        if(evt2 != KEY_EVENT_NONE)
        {
            g_key_event = evt2;
        }
        else if(evt1 != KEY_EVENT_NONE)
        {
            g_key_event = evt1;
        }

        tmr_flag_clear(TMR2, TMR_OVF_FLAG);
    }
}

/* ============================================================
 * USB 底层驱动函数
 * ============================================================ */

#include "../platform/usb_board.inc"

/* 刷新 DC 输入警告标签语言 */
void refresh_label_vin_tishi_lang(void)
{
    if(guider_ui.screen_A_label_VIN_TISHI != NULL)
        lv_label_set_text(guider_ui.screen_A_label_VIN_TISHI, lang_dc_input_warning());
}
