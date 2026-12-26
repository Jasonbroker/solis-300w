#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"
// ESP32-C3 only. PD300 uses a repeated START, with no task scheduling
// interval after the register byte. Feed the hardware FIFO in the ISR.
#include "bus.h"
#include "phone_time.h"
#include "phone_control.h"
#include "driver/i2c.h"
#include "hal/i2c_ll.h"
#include "soc/i2c_reg.h"
#include "esp_intr_alloc.h"
#include "esp_attr.h"

#include <string.h>
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static uint8_t live[49],list[50],result[50],tx[CONTROL_SIZE],command[CONTROL_SIZE],rx[77],selector;
static uint8_t calendar[PHONE_TIME_SIZE];
static unsigned used,offset,count,head,tail;
static Counts stats;
static Message inbox[8];

void bus_publish(uint8_t reg,const uint8_t *data){
    taskENTER_CRITICAL(&lock);
    if(reg==0xa1)memcpy(live,data,sizeof live);
    else if(reg==0xa2)memcpy(list,data,sizeof list);
    else if(reg==0xa8)memcpy(result,data,sizeof result);
    else if(reg==CONTROL_REQUEST)memcpy(command,data,sizeof command);
    else if(reg==PHONE_TIME_REG)memcpy(calendar,data,sizeof calendar);
    taskEXIT_CRITICAL(&lock);
}
Counts bus_counts(void){
    taskENTER_CRITICAL(&lock);
    Counts value=stats;
    taskEXIT_CRITICAL(&lock);
    return value;
}
bool bus_pop(Message *m){
    taskENTER_CRITICAL(&lock);
    bool any=head!=tail;
    if(any){
        *m=inbox[tail];
        memset(&inbox[tail],0,sizeof *m);
        tail=(tail+1)%8;
    }
    taskEXIT_CRITICAL(&lock);
    return any;
}
static void IRAM_ATTR accept(){
    if(!used)return;
    selector=used==1?rx[0]:0;
    if(used>1){
        unsigned next=(head+1)%8;
        if(used<=sizeof rx && next!=tail){
            Message *m=&inbox[head];
            m->reg=rx[0];m->len=used-1;
            memcpy(m->data,rx+1,m->len);
            head=next;
            stats.writes++;
        }else stats.drops++;
        memset(rx,0,sizeof rx);
    }
    used=0;
}
static void IRAM_ATTR interrupt(void *arg){
    i2c_dev_t *hw=I2C_LL_GET_HW(0);
    uint32_t flags=hw->int_status.val;
    const bool stretch=flags&I2C_SLAVE_STRETCH_INT_ENA;
    const bool read=stretch && hw->sr.stretch_cause==0;
    hw->int_clr.val=flags;
    unsigned n=hw->sr.rx_fifo_cnt;
    while(n--){
        uint8_t byte=hw->fifo_data.val;
        if(used<sizeof rx)rx[used++]=byte;
        else used=sizeof rx+1;
    }
    if((flags&I2C_TRANS_COMPLETE_INT_ENA)||read){
        accept();
        hw->int_ena.tx_fifo_wm=0;
        i2c_ll_txfifo_rst(hw);
        offset=count=0;
    }
    if(read){
        stats.reads++;
        count=selector==0xa1?49:50;
        if(selector==0xa1)memcpy(tx,live,49);
        else if(selector==0xa2)memcpy(tx,list,50);
        else if(selector==0xa8)memcpy(tx,result,50);
        else if(selector==CONTROL_REQUEST){count=CONTROL_SIZE;memcpy(tx,command,count);}
        else if(selector==PHONE_TIME_REG){count=PHONE_TIME_SIZE;memcpy(tx,calendar,count);}
        else memset(tx,0xff,50); // no CH582 bootloader commands
        selector=0;
    }
    if(offset<count){
        unsigned slots=SOC_I2C_FIFO_LEN-hw->sr.tx_fifo_cnt;
        while(slots-- && offset<count)hw->fifo_data.val=tx[offset++];
        hw->int_ena.tx_fifo_wm=offset<count;
    }
    if(stretch)hw->scl_stretch_conf.slave_scl_stretch_clr=1;
}
void bus_init(void){
    i2c_config_t pins={0};
    pins.mode=I2C_MODE_SLAVE;
    pins.sda_io_num=GPIO_NUM_6;
    pins.scl_io_num=GPIO_NUM_7;
    pins.sda_pullup_en=pins.scl_pullup_en=GPIO_PULLUP_ENABLE;
    pins.slave.slave_addr=0x2c;
    pins.slave.maximum_speed=400000;
    ESP_ERROR_CHECK(i2c_param_config(I2C_NUM_0,&pins));
    // The IDF 5.1 slave initializer leaves SCL input-only. Route its
    // open drain output too so FIFO stretching can reach the master.
    ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_7,1));
    ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_7,GPIO_MODE_INPUT_OUTPUT_OD));
    esp_rom_gpio_connect_out_signal(GPIO_NUM_7,I2CEXT0_SCL_OUT_IDX,false,false);
    i2c_dev_t *hw=I2C_LL_GET_HW(0);
    hw->int_ena.val=0;
    i2c_ll_slave_tx_auto_start_en(hw,false);
    i2c_hal_clk_config_t timing;
    i2c_ll_cal_bus_clk(40000000,400000,&timing);
    i2c_ll_set_bus_timing(hw,&timing);
    i2c_ll_set_filter(hw,4);
    i2c_ll_set_tout(hw,20);
    i2c_ll_set_rxfifo_full_thr(hw,16);
    i2c_ll_set_txfifo_empty_thr(hw,12);
    i2c_ll_rxfifo_rst(hw);
    i2c_ll_txfifo_rst(hw);
    hw->scl_stretch_conf.stretch_protect_num=1023;
    hw->scl_stretch_conf.slave_scl_stretch_en=1;
    hw->scl_stretch_conf.slave_scl_stretch_clr=1;
    i2c_ll_update(hw);
    hw->int_clr.val=I2C_LL_INTR_MASK;
    ESP_ERROR_CHECK(esp_intr_alloc(ETS_I2C_EXT0_INTR_SOURCE,ESP_INTR_FLAG_IRAM|ESP_INTR_FLAG_LEVEL1,interrupt,NULL,NULL));
    hw->int_ena.val=I2C_TRANS_COMPLETE_INT_ENA|I2C_RXFIFO_WM_INT_ENA|I2C_SLAVE_STRETCH_INT_ENA;
}
