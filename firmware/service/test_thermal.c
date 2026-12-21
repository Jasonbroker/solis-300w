#include "thermal.h"
#include <assert.h>

static acq_snapshot adc;
static unsigned reads,fan_count,display_count;
static int16_t peak;
static board_value screen;

void acquisition_copy(unsigned device,acq_snapshot *out)
{
    assert(device==BOARD_ADC);
    *out=adc;
    ++reads;
}
static void fan(const board_value *sample)
{
    ++fan_count;
    peak=thermal_max_mos(sample);
}
static void display(const board_value *sample)
{
    ++display_count;
    screen=*sample;
}

int main(void)
{
    thermal_subscription control=thermal_subscribe(THERMAL_FAN_MS,fan);
    thermal_subscription gui=thermal_subscribe(THERMAL_DISPLAY_MS,display);
    // A cold start must wait for the first completed conversion.
    thermal_dispatch(&gui,0);
    thermal_dispatch(&control,0);
    assert(!fan_count && !display_count);
    reads=0;
    adc.valid=ADC_TEMPS;
    const uint32_t start=UINT32_MAX-2499;
    for(unsigned ms=0;ms<10000;ms+=10){
        uint32_t now=start+ms;
        adc.last_ms[0]=now;
        adc.value.board=(board_value){.core=300+ms/10};
        adc.value.board.ntc[(ms/500)%6]=400+ms/10;
        // Simulate redraws unrelated to temperature, even across tick wrap.
        thermal_dispatch(&gui,now);
        if(ms%500==0)thermal_dispatch(&control,now);
        assert(peak==400+ms/500*50);
        assert(screen.core==300+ms/2000*200);
        assert(thermal_max_mos(&screen)==screen.core+100);
    }
    assert(fan_count==20 && display_count==5 && reads==25);
    // The control task continues without a GUI task or any new UI requests.
    for(unsigned ms=10000;ms<13000;ms+=500){
        adc.last_ms[0]=start+ms;
        thermal_dispatch(&control,start+ms);
    }
    assert(fan_count==26 && display_count==5);
    thermal_dispatch(&gui,start+13000);
    assert(display_count==6);
    thermal_dispatch(&gui,start+15000);
    assert(display_count==6); // no duplicate delivery of the same conversion
    adc.failed=ADC_TEMPS;
    adc.last_ms[0]=start+15010;
    thermal_dispatch(&gui,start+15010);
    assert(display_count==6);
    adc.failed=0;
    adc.last_ms[0]=start+15020;
    thermal_dispatch(&gui,start+15020);
    assert(display_count==7 && gui.available);
    // Stop publishing conversions. Neither task replays an old reading.
    thermal_dispatch(&gui,start+18020);
    thermal_dispatch(&control,start+18020);
    assert(!gui.available && !control.available && display_count==7 && fan_count==26);
    adc.last_ms[0]=start+18030;
    thermal_dispatch(&control,start+18030);
    thermal_dispatch(&gui,start+18030);
    assert(gui.available && control.available && display_count==8 && fan_count==27);
    adc.failed=ADC_TEMPS;
    thermal_dispatch(&control,start+18530);
    assert(!control.available && gui.available && fan_count==27);
    adc.failed=0;
    adc.last_ms[0]=start+18541;
    thermal_dispatch(&control,start+18540);
    assert(control.available && fan_count==28);
    thermal_dispatch(&gui,start+20029);
    assert(display_count==8);
    thermal_dispatch(&gui,start+20030);
    assert(display_count==9);
}
