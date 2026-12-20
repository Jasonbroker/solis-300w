// Signed diagnostic B only. Reuse the already awake BL2 controller without
// invoking LCD_Init (which calls vTaskDelay before the scheduler is available).
#include "at32f435_437_board.h"
#include "lcd_ili9488.h"
#include "trace_lines.h"
extern void LCD_GPIO_Init(void);
extern void LCD_Address_Set(uint16_t,uint16_t,uint16_t,uint16_t);
extern uint8_t TMR1_PWM_Init(uint32_t);
extern void TMR1_SetCh1Duty(uint8_t);
extern void __real_SystemInit(void);
_Static_assert(sizeof(lv_color_t)==2,"expected RGB565");

void trace_boot(unsigned stage){
    static lv_color_t stripe[320*4];
    if(!stage || stage>sizeof lines/sizeof *lines)return;
    const uint8_t *mask=lines[stage-1];
    for(unsigned y=0;y<32;y+=4){
        for(unsigned i=0;i<320*4;i++)
            stripe[i].full=mask[40*y+i/8]&(1u<<(i%8))?0xfd6d:0;
        LCD_Address_Set(80,252+y,399,255+y);
        LCD_Send_16bitData_DMA(stripe,320*4);
    }
    TMR1_SetCh1Duty(60);
    // The trial watchdog is left running. Do not add any sleeps in GUI tasks.
    if(stage>=3 && stage<=11)delay_ms(65);
}

void __wrap_SystemInit(void){
    // At this point Reset_Handler has installed data/BSS and the BL2 clocks
    // are still running. Reopen SPI1 and PWM only. Never modify power outputs.
    TMR1_PWM_Init(10000);
    LCD_GPIO_Init();
    trace_boot(1);
    __real_SystemInit();
}
