// V7 BL2 application only. The controller retains the last frame on the LCD.
#include "panel_handoff.h"
#include "lcd_ili9488.h"

extern uint8_t TMR1_PWM_Init(uint32_t frequency);
extern void TMR1_SetCh1Duty(uint8_t duty);
extern void LCD_GPIO_Init(void);
extern void __real_LCD_Init(void);

static bool retained;
static bool first_init = true;

static bool panel_idle(void)
{
    // P02 leaves reset deasserted (PB8), CS high (PA15) and PA8 on AF1.
    // These GPIO states survive the original P02's reset of the timer.
    return GPIOB->cfgr_bit.iomc8 == GPIO_MODE_OUTPUT && (GPIOB->odt & GPIO_PINS_8) &&
           GPIOA->cfgr_bit.iomc15 == GPIO_MODE_OUTPUT && (GPIOA->odt & GPIO_PINS_15) &&
           GPIOA->cfgr_bit.iomc8 == GPIO_MODE_MUX && GPIOA->muxh_bit.muxh8 == GPIO_MUX_1 &&
           g_lcd_orientation == 2;
}

void slot_panel_begin(void)
{
    retained = panel_idle();
    // The APP needs its own PWM driver's period for both the backlight and LED.
    TMR1_PWM_Init(PANEL_PWM_HZ);
    TMR1_SetCh1Duty(retained ? SPLASH_BRIGHTNESS : 0);
}

// Only intercept the port's first LCD_Init. Keep the ordinary recovery path.
void __wrap_LCD_Init(void)
{
    if (!first_init) {
        __real_LCD_Init();
        return;
    }
    first_init = false;
    if (!retained || !panel_idle()) {
        if (retained) TMR1_SetCh1Duty(0);
        retained = false;
        __real_LCD_Init();
        return;
    }
    // Rebuild the APP's SPI, RGB conversion tables, DMA buffers and IRQ setup.
    // No reset pulse, sleep-out sequence, orientation change or black fill.
    LCD_GPIO_Init();
    gpio_bits_set(GPIOA, GPIO_PINS_15);
}

bool slot_panel_first_frame(uint32_t now_ms, uint8_t target)
{
    enum { FADE_MS = 160 };
    static bool fading;
    static uint32_t start;
    if (!fading) {
        start = now_ms;
        fading = true;
    }
    uint32_t elapsed = now_ms - start;
    if (!retained || target == SPLASH_BRIGHTNESS || elapsed >= FADE_MS) {
        TMR1_SetCh1Duty(target);
        return true;
    }
    TMR1_SetCh1Duty((SPLASH_BRIGHTNESS * (FADE_MS - elapsed) + target * elapsed) / FADE_MS);
    return false;
}
