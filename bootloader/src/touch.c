/* Poll only the FT6236 at 0x38 over its dedicated I2C1. No EXINT, DMA, RTOS,
 * scheduler, charger buses or BOOT pin. See solis-power-core/src/{i2c,ft6236}.c. */
#include "at32f435_437_board.h"
#include "input.h"

static void bus_start(void){
    i2c_reset(I2C1);
    i2c_init(I2C1,0x0f,0x80504c4e);
    i2c_enable(I2C1,TRUE);
}
static bool wait_bits(uint32_t bits,uint32_t from){
    for(unsigned spin=0;spin<120000;spin++){
        uint32_t st=I2C1->sts;
        if(st&(I2C_ACKFAIL_FLAG|I2C_BUSERR_FLAG|I2C_ARLOST_FLAG|I2C_OUF_FLAG|I2C_TMOUT_FLAG))
            return false;
        if(st&bits)return true;
        if((uint32_t)(boot_ms()-from)>4)return false;
    }
    return false;
}

void touch_start(void){
    gpio_init_type p;
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK,TRUE);
    crm_periph_clock_enable(CRM_I2C1_PERIPH_CLOCK,TRUE);
    gpio_pin_mux_config(GPIOB,GPIO_PINS_SOURCE6,GPIO_MUX_4);
    gpio_pin_mux_config(GPIOB,GPIO_PINS_SOURCE7,GPIO_MUX_4);
    gpio_default_para_init(&p);
    p.gpio_pins=GPIO_PINS_6|GPIO_PINS_7;
    p.gpio_mode=GPIO_MODE_MUX;
    p.gpio_out_type=GPIO_OUTPUT_OPEN_DRAIN;
    p.gpio_drive_strength=GPIO_DRIVE_STRENGTH_STRONGER;
    p.gpio_pull=GPIO_PULL_UP;
    gpio_init(GPIOB,&p);
    bus_start();
    p.gpio_pins=GPIO_PINS_12;
    p.gpio_mode=GPIO_MODE_OUTPUT;
    p.gpio_out_type=GPIO_OUTPUT_PUSH_PULL;
    gpio_init(GPIOB,&p);
    gpio_bits_reset(GPIOB,GPIO_PINS_12);
    delay_ms(50);
    wdt_counter_reload();
    gpio_bits_set(GPIOB,GPIO_PINS_12);
    delay_ms(100);
    wdt_counter_reload();
}

/* One bounded repeated START reads count, event and both coordinates.
 * Rotation 2 is fixed in this loader's 480x320 panel initialization. */
int touch_read(int *x,int *y){
    uint8_t buf[5];
    uint32_t t=boot_ms();
    if(I2C1->sts&I2C_BUSYF_FLAG)goto failed;
    i2c_transmit_set(I2C1,0x70,1,I2C_SOFT_STOP_MODE,I2C_GEN_START_WRITE);
    if(!wait_bits(I2C_TDIS_FLAG,t))goto failed;
    i2c_data_send(I2C1,2);
    if(!wait_bits(I2C_TDC_FLAG,t))goto failed;
    i2c_transmit_set(I2C1,0x70,5,I2C_AUTO_STOP_MODE,I2C_GEN_START_READ);
    for(unsigned i=0;i<5;i++){
        if(!wait_bits(I2C_RDBF_FLAG,t))goto failed;
        buf[i]=i2c_data_receive(I2C1);
    }
    if(!wait_bits(I2C_STOPF_FLAG,t))goto failed;
    i2c_flag_clear(I2C1,I2C_STOPF_FLAG);
    I2C1->ctrl2=0;
    if(!(buf[0]&15))return TOUCH_UP;
    if((buf[0]&15)!=1 || (buf[1]&0x40))return TOUCH_INVALID;
    unsigned rx=((buf[1]&15)<<8)|buf[2],ry=((buf[3]&15)<<8)|buf[4];
    if(rx>=320 || ry>=480)return TOUCH_INVALID;
    *x=(int)ry;
    *y=319-(int)rx;
    return 1;
failed:
    bus_start();
    return TOUCH_INVALID;
}
