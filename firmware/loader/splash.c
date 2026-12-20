#include "startup_key.h"
#include "screen.h"
#include "at32f435_437_board.h"
#include "at32f435_437_clock.h"

// The key labelled KEY0 on the module is APP Key1_Scan_Process (PA10).
// Read only the input. Do not start the app's power, fan or DC GPIO sequence.
static boot_key key;
static uint32_t splash_begin;
extern uint32_t boot_ms(void);
static bool down(void){return gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)==RESET;}

bool boot_animation(void){
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK,TRUE);
    gpio_init_type pin;
    gpio_default_para_init(&pin);
    pin.gpio_pins=GPIO_PINS_10;
    pin.gpio_mode=GPIO_MODE_INPUT;
    pin.gpio_pull=GPIO_PULL_UP;
    gpio_init(GPIOA,&pin);
    SysTick_Config(system_core_clock/1000);
    __enable_irq();
    panel_begin();
    splash_begin=boot_ms();
    uint32_t last=0;
    for(;;){
        uint32_t now=boot_ms()-splash_begin;
        enum boot_action action=key_step(&key,now,down(),false,false);
        if(action==ENTER_USB)return true;
        if(action==START_APP)return false;
        if(!last || now-last>=32){
            splash_frame(now,key.down?(key.raw?now:key.edge)-key.pressed:0);
            last=now;
        }
        __WFI();
    }
}

bool boot_exit_key(bool locked){
    return key_step(&key,boot_ms()-splash_begin,down(),true,locked)==EXIT_USB;
}
