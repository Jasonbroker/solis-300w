#include "allowance_session.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static port_allowance read_at(uint32_t t){
    port_allowance a;
    energy_allowance_read(&a,t);
    return a;
}

static void replay(unsigned port,uint32_t now,unsigned steps,uint32_t mv,uint32_t ma){
    for(unsigned i=0;i<=steps;i++){
        uint32_t t=now+200u*i;
        energy_clock(t,0);
        energy_port_sample(port,port,FLOW_OUT,true,mv,ma,t);
        energy_port_sample((port+1)%3,(port+1)%3,FLOW_OUT,true,9000,3000,t);
    }
}

static void single_session(void){
    energy_wipe_sim();
    replay(0,0,300,5000,1000);  // existing activity is not part of the target
    assert(read_at(60000).state==ALLOW_IDLE);
    assert(energy_allowance_begin(0,ALLOW_MAH,300,60000));
    assert(!energy_allowance_begin(1,ALLOW_MAH,500,60000));
    energy_allowance_dismiss();
    replay(0,60200,5399,5000,1000);
    port_allowance a=read_at(1140000);
    assert(a.state==ALLOW_RUNNING && a.ma_ms==1079800000u);
    replay(0,1140200,4,5000,1000);
    a=read_at(1141000);
    assert(a.state==ALLOW_REACHED && a.ma_ms==1080000000u && a.mw_ms==5400000000ull);
    // Normal logging carries on. The reminder itself is immutable after crossing.
    energy_event event[2];
    assert(energy_events(0,event,2)==1 && event[0].end==END_LIVE);
    assert(event[0].ma_ms>a.ma_ms && event[0].mw_ms>a.mw_ms);
    energy_allowance_cancel();
    assert(read_at(1141000).state==ALLOW_REACHED);
    energy_allowance_dismiss();
    assert(read_at(1141000).state==ALLOW_IDLE);
}
static void variable_voltage(void){
    energy_wipe_sim();
    assert(energy_allowance_begin(1,ALLOW_MWH,3500,0));
    replay(1,0,4500,5000,1000);       // 250 mAh at 5 V
    replay(1,900200,4499,9000,1000);  // trapezoid across the 5 -> 9 V boundary
    port_allowance a=read_at(1800000);
    assert(a.state==ALLOW_RUNNING && a.ma_ms==1800000000u);
    assert(a.mw_ms==12600000000ull-400000u);
    replay(1,1800200,0,9000,1000);
    a=read_at(1800200);
    assert(a.state==ALLOW_REACHED && a.mw_ms==12601400000ull);
}
static void stop_and_reset(void){
    energy_wipe_sim();
    assert(energy_allowance_begin(2,ALLOW_MAH,500,0));
    replay(2,0,5,9000,2000);
    energy_port_sample(2,E_DC,FLOW_OUT,true,9000,2000,1200);
    port_allowance a=read_at(1200);
    assert(a.state==ALLOW_INTERRUPTED && a.reason==ALLOW_PATH_CHANGED && a.ma_ms==2000000);
    assert(energy_allowance_begin(2,ALLOW_MAH,500,1200));
    energy_clock(3201,0);
    energy_port_sample(2,2,FLOW_OUT,true,5000,1000,3400);
    a=read_at(3400);
    assert(a.reason==ALLOW_TIMEOUT && !a.ma_ms);
    assert(energy_allowance_begin(1,ALLOW_MAH,500,3500));
    replay(1,3500,1,9000,2000);
    energy_allowance_cancel();
    assert(read_at(3900).state==ALLOW_CANCELLED);
    assert(energy_allowance_begin(0,ALLOW_MAH,500,3900));
    replay(0,3900,5,5000,1000);
    energy_frame last;
    memset(&last,0,sizeof last);
    energy_packet(&last,4900);
    energy_wipe_sim();
    energy_restore(&last,true,false);
    a=read_at(0);
    assert(a.state==ALLOW_IDLE && !a.ma_ms && !a.target);
}
int main(void){
    single_session();
    variable_voltage();
    stop_and_reset();
    puts("USB sessions: prior activity, concurrent ports, voltage, logging, cancellation and reboot OK");
}
