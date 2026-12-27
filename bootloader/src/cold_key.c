/* Preserve PH0 and sample KEY0 before starting clocks, panel or USB. */
#include "at32f435_437_board.h"
#include "recovery.h"

static void setup_pins(void) {
    gpio_init_type pin;
    /* Preload the hold output before enabling it. */
    crm_periph_clock_enable(CRM_GPIOH_PERIPH_CLOCK, TRUE);
    gpio_default_para_init(&pin);
    pin.gpio_pins=GPIO_PINS_0;
    pin.gpio_mode=GPIO_MODE_OUTPUT;
    pin.gpio_out_type=GPIO_OUTPUT_PUSH_PULL;
    pin.gpio_pull=GPIO_PULL_NONE;
    pin.gpio_drive_strength=GPIO_DRIVE_STRENGTH_STRONGER;
    gpio_bits_set(GPIOH,GPIO_PINS_0);
    gpio_init(GPIOH,&pin);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    gpio_default_para_init(&pin);
    pin.gpio_pins=GPIO_PINS_10;
    pin.gpio_mode=GPIO_MODE_INPUT;
    pin.gpio_pull=GPIO_PULL_UP;
    gpio_init(GPIOA, &pin);
}

__attribute__((noinline)) bool cold_hold(void) {
    setup_pins();
    /* 8 MHz HICK, no SysTick interrupt and no external clock required. */
    SysTick->CTRL=0;
    SysTick->LOAD=HICK_VALUE/1000u-1u;
    SysTick->VAL=0;
    SysTick->CTRL=SysTick_CTRL_CLKSOURCE_Msk|SysTick_CTRL_ENABLE_Msk;
    unsigned high=0, low=0;
    bool forced=true;
    for (unsigned t=0; t<CONFIRM_MS+250; ++t) {
        unsigned budget=HICK_VALUE/1000u;
        while (!(SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk)) {
            if (!--budget) goto done; /* Timer fault must not release the application. */
        }
        if (!(t%25u)) wdt_counter_reload();
        if (gpio_input_data_bit_read(GPIOA,GPIO_PINS_10)==RESET) {
            high=0;
            if (++low>=CONFIRM_MS) break;
        } else if (++high>=FILTER_MS) {
            forced=false;
            break;
        }
    }
done:
    /* Continuous chatter beyond the bounded scan stays in recovery. */
    SysTick->CTRL=0;
    SysTick->LOAD=0;
    SysTick->VAL=0;
    return forced;
}
