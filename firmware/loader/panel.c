// Use the V7 power library's synchronous LCD path. No LVGL or scheduler.
#include "screen.h"
#include "panel_handoff.h"
#include "lcd_ili9488.h"

extern uint8_t TMR1_PWM_Init(uint32_t frequency);
extern void TMR1_SetCh1Duty(uint8_t duty);
extern void LCD_Address_Set(uint16_t, uint16_t, uint16_t, uint16_t);
_Static_assert(sizeof(lv_color_t)==sizeof(uint16_t) && LCD_Width==480 && LCD_Height==320,
               "BL2 requires a 480x320 RGB565 panel");

// LCD_Init uses four short delays in 1 ms ticks. Only linked into BL2.
void vTaskDelay(uint32_t ticks){
    delay_ms((uint16_t)ticks);
}

void panel_begin(void){
    TMR1_PWM_Init(PANEL_PWM_HZ);
    TMR1_SetCh1Duty(0);
    LCD_Init();
    // The library also supports asynchronous flush in the application.
    // BL2 polls DMA completion and does not install an LCD IRQ handler.
    NVIC_DisableIRQ(DMA1_Channel3_IRQn);
}

void panel_light(void){ TMR1_SetCh1Duty(SPLASH_BRIGHTNESS); }

void panel_send(unsigned y, unsigned rows, uint16_t *rgb565){
    LCD_Address_Set(0,y,479,y+rows-1);
    LCD_Send_16bitData_DMA((lv_color_t *)rgb565,480*rows);
}

// An application reached via BL2 does not get a hardware peripheral reset.
// Release only what the splash and the external NOR driver actually used.
void panel_release(void){
    // Keep PA8 PWM running while the child initializes its data and BSS.
    // The final synchronous LCD transfer already left CS and reset high.
    dma_channel_enable(DMA1_CHANNEL3,FALSE);
    dma_flag_clear(DMA1_GL3_FLAG);
    spi_enable(SPI1,FALSE);
    spi_enable(SPI2,FALSE);
    spi_i2s_reset(SPI1);
    spi_i2s_reset(SPI2);
}
