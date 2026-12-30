#include "port_allowance.h"
#include <assert.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>

static void output(port_allowance *a,uint32_t mv,uint32_t ma,uint32_t now){
    allowance_sample(a,a->port,a->port,FLOW_OUT,true,mv,ma,now);
}

static void lifecycle(void){
    port_allowance a={0};
    assert(!allowance_start(NULL,E_USB1,ALLOW_MAH,1,0));
    allowance_cancel(NULL);
    allowance_tick(NULL,0);
    allowance_sample(NULL,E_USB1,E_USB1,FLOW_OUT,true,5000,1000,0);
    output(&a,5000,1000,0);
    allowance_tick(&a,5000);
    allowance_cancel(&a);
    assert(a.state==ALLOW_IDLE && a.reason==ALLOW_NONE && !a.ma_ms && !a.mw_ms);
    for(unsigned port=E_XT30;port<=E_INTERNAL;port++)
        assert(!allowance_start(&a,port,ALLOW_MAH,300,0));
    assert(!allowance_start(&a,UINT_MAX,ALLOW_MAH,300,0));
    assert(!allowance_start(&a,E_USB1,2,300,0));
    assert(!allowance_start(&a,E_USB1,ALLOW_MAH,0,0));
    assert(!allowance_start(&a,E_USB1,ALLOW_MWH,0,0));
    assert(!allowance_start(&a,E_USB1,ALLOW_MAH,10000,0));
    assert(!allowance_start(&a,E_USB1,ALLOW_MWH,100000,0));
    assert(!allowance_start(&a,E_USB1,ALLOW_MWH,UINT32_MAX,0));
    assert(a.state==ALLOW_IDLE);

    assert(allowance_start(&a,E_USB2,ALLOW_MAH,300,100));
    output(&a,5000,1000,200);
    output(&a,5000,1000,400);
    assert(!allowance_start(&a,E_USB1,ALLOW_MWH,1,500));
    assert(a.port==E_USB2 && a.unit==ALLOW_MAH && a.target==300 && a.ma_ms==200000);
    output(&a,5000,1000,600);
    allowance_cancel(&a);
    output(&a,5000,1000,700);
    allowance_tick(&a,5000);
    assert(a.state==ALLOW_CANCELLED && a.reason==ALLOW_NONE);
    assert(a.ma_ms==400000 && a.mw_ms==2000000);

    assert(allowance_start(&a,E_USB3,ALLOW_MWH,1234,5100));
    output(&a,9000,2000,5300);
    assert(a.state==ALLOW_RUNNING && a.reason==ALLOW_NONE && !a.ma_ms && !a.mw_ms);
    output(&a,9000,2000,5500);
    assert(a.ma_ms==400000 && a.mw_ms==3600000);
    a=(port_allowance){0}; // Boot cannot resume a session.
    output(&a,9000,2000,10);
    output(&a,9000,2000,210);
    assert(a.state==ALLOW_IDLE && !a.ma_ms && !a.mw_ms);
}

static void preset(unsigned port,uint32_t target,uint32_t mv){
    port_allowance a={0};
    assert(allowance_start(&a,port,ALLOW_MAH,target,0));
    // Nine 200 ms intervals at 2 A deliver exactly one mAh.
    for(uint32_t i=0;i<=target*9;i++){
        assert(a.state==ALLOW_RUNNING);
        output(&a,mv,2000,i*200);
    }
    assert(a.state==ALLOW_REACHED && a.reason==ALLOW_NONE);
    output(&a,mv,2000,target*1800+200);
    allowance_cancel(&a);
    allowance_tick(&a,target*1800+4000);
    assert(a.state==ALLOW_REACHED && a.ma_ms==target*3600000ULL);
    assert(a.mw_ms==target*3600000ULL*mv/1000);
}

static void changing_load(void){
    port_allowance a={0};
    assert(allowance_start(&a,E_USB3,ALLOW_MWH,1,100));
    output(&a,5000,1000,113);
    assert(!a.ma_ms && !a.mw_ms);
    output(&a,9000,1500,313);
    assert(a.state==ALLOW_RUNNING && a.ma_ms==250000 && a.mw_ms==1850000);
    output(&a,5000,2000,463); // Cross inside the frame. Keep the entire measurement.
    assert(a.state==ALLOW_REACHED && a.ma_ms==512500 && a.mw_ms==3612500);

    assert(allowance_start(&a,E_USB1,ALLOW_MAH,1,500));
    output(&a,5000,2000,500);
    output(&a,5000,2000,2299);
    output(&a,5000,1999,2300); // 0.5 mA ms short. Never round up to the target.
    assert(a.state==ALLOW_RUNNING && a.ma_ms==3599999 && a.mw_ms==17999997);
    output(&a,5000,2000,2301);
    assert(a.state==ALLOW_REACHED && a.ma_ms==3601999 && a.mw_ms==18009995);

    assert(allowance_start(&a,E_USB2,ALLOW_MWH,1,3000));
    output(&a,9999,500,3000); // 4999.5 mW, not 5000 mW.
    output(&a,9999,500,3720);
    assert(a.state==ALLOW_RUNNING && a.mw_ms==3599640);
    output(&a,9999,500,3721);
    assert(a.state==ALLOW_REACHED && a.mw_ms==3604639);

    // Discard the half mW ms from the previous task on restart.
    assert(allowance_start(&a,E_USB2,ALLOW_MWH,5,4000));
    output(&a,9999,500,4000);
    output(&a,9999,500,4001);
    assert(a.mw_ms==4999);
    allowance_cancel(&a);
    assert(allowance_start(&a,E_USB2,ALLOW_MWH,5,4200));
    output(&a,9000,1000,4200);
    output(&a,9000,1000,6200);
    assert(a.state==ALLOW_REACHED && a.ma_ms==2000000 && a.mw_ms==18000000);
}

static void interruptions(void){
    static const struct {
        unsigned port,kind;
        bool valid;
        uint32_t mv,ma;
        unsigned reason;
    } cases[]={
        {E_DC,  FLOW_OUT,true,  9000,1000,ALLOW_PATH_CHANGED},
        {E_MPPT,FLOW_IN, true, 18000,2000,ALLOW_PATH_CHANGED},
        {E_DC,  FLOW_IDLE,false,   0,   0,ALLOW_PATH_CHANGED},
        {E_USB3,FLOW_IN, true,  5000,1000,ALLOW_REVERSED},
        {E_USB3,FLOW_IDLE,true,    0,   0,ALLOW_UNPLUGGED},
        {E_USB3,FLOW_IDLE,true, 5000,   0,ALLOW_NO_OUTPUT},
        {E_USB3,FLOW_OUT,true,  5000,   9,ALLOW_NO_OUTPUT},
        {E_USB3,FLOW_OUT,false, 5000,1000,ALLOW_INVALID},
        {E_USB3,UINT_MAX,true,  5000,1000,ALLOW_INVALID},
        {E_USB3,FLOW_OUT,true,   999,1000,ALLOW_INVALID},
        {E_USB3,FLOW_OUT,true, 60001,1000,ALLOW_INVALID},
        {E_USB3,FLOW_OUT,true,  5000,40001,ALLOW_INVALID},
        {E_USB3,FLOW_OUT,true,UINT32_MAX,UINT32_MAX,ALLOW_INVALID}
    };
    port_allowance a={0};
    for(unsigned i=0;i<sizeof cases/sizeof cases[0];i++){
        assert(allowance_start(&a,E_USB3,ALLOW_MWH,1,0));
        assert(a.reason==ALLOW_NONE && !a.ma_ms && !a.mw_ms);
        output(&a,5000,1000,0);
        output(&a,5000,1000,500);
        allowance_sample(&a,E_USB3,cases[i].port,cases[i].kind,cases[i].valid,
                         cases[i].mv,cases[i].ma,1000);
        output(&a,5000,1000,1100);
        allowance_cancel(&a);
        allowance_tick(&a,5000);
        assert(a.state==ALLOW_INTERRUPTED && a.reason==cases[i].reason);
        assert(a.ma_ms==500000 && a.mw_ms==2500000);
    }
}

static void timeouts(void){
    port_allowance a={0};
    assert(allowance_start(&a,E_USB1,ALLOW_MAH,1,100));
    output(&a,5000,1000,99); // Cached before start.
    allowance_sample(&a,E_USB2,E_USB2,FLOW_OUT,true,5000,1000,2000);
    allowance_tick(&a,2100);
    assert(a.state==ALLOW_RUNNING);
    allowance_tick(&a,2101);
    assert(a.state==ALLOW_INTERRUPTED && a.reason==ALLOW_TIMEOUT && !a.ma_ms);

    assert(allowance_start(&a,E_USB1,ALLOW_MAH,1,3000));
    output(&a,5000,1000,5001);
    assert(a.state==ALLOW_INTERRUPTED && a.reason==ALLOW_TIMEOUT && !a.ma_ms);
    assert(allowance_start(&a,E_USB1,ALLOW_MAH,1,6000));
    output(&a,5000,1000,8000);
    assert(a.state==ALLOW_RUNNING && !a.ma_ms);
    output(&a,5000,1000,10000);
    assert(a.state==ALLOW_RUNNING && a.ma_ms==2000000);
    allowance_sample(&a,E_USB2,E_USB2,FLOW_OUT,true,9000,3000,11000);
    output(&a,5000,1000,12001); // A bridged gap would have reached the target.
    assert(a.state==ALLOW_INTERRUPTED && a.reason==ALLOW_TIMEOUT);
    assert(a.ma_ms==2000000 && a.mw_ms==10000000);
}

static void wrap_and_filter(void){
    port_allowance a={0};
    assert(allowance_start(&a,E_USB3,ALLOW_MAH,1,UINT32_MAX-499));
    output(&a,9000,2000,UINT32_MAX-500);
    output(&a,5000,1000,UINT32_MAX-199);
    output(&a,9000,3000,UINT32_MAX-199); // Conflicting duplicate cannot replace the baseline.
    allowance_sample(&a,E_USB2,E_USB2,FLOW_IN,true,9000,2000,0);
    allowance_sample(&a,E_USB1,E_USB3,FLOW_OUT,true,9000,2000,100);
    allowance_sample(&a,3,E_XT30,FLOW_OUT,false,0,0,200);
    output(&a,5000,1000,300);
    assert(a.state==ALLOW_RUNNING && a.ma_ms==500000 && a.mw_ms==2500000);
    allowance_tick(&a,299);
    allowance_sample(&a,E_USB3,E_DC,FLOW_OUT,true,9000,1000,UINT32_MAX-1);
    output(&a,9000,3000,299);
    output(&a,5000,1000,500);
    assert(a.state==ALLOW_RUNNING && a.ma_ms==700000 && a.mw_ms==3500000);
    allowance_tick(&a,2500);
    assert(a.state==ALLOW_RUNNING);
    allowance_tick(&a,2501);
    assert(a.state==ALLOW_INTERRUPTED && a.reason==ALLOW_TIMEOUT && a.ma_ms==700000);

    assert(allowance_start(&a,E_USB1,ALLOW_MAH,1,UINT32_MAX-999));
    output(&a,1000,10,UINT32_MAX-999);
    allowance_tick(&a,1000);
    assert(a.state==ALLOW_RUNNING);
    allowance_tick(&a,1001);
    assert(a.state==ALLOW_INTERRUPTED && a.reason==ALLOW_TIMEOUT);
}

static void upper_bounds(void){
    port_allowance a={0};
    assert(allowance_start(&a,E_USB1,ALLOW_MWH,99999,0));
    for(uint32_t i=0;i<=75;i++){
        assert(a.state==ALLOW_RUNNING);
        output(&a,60000,40000,i*2000);
    }
    assert(a.state==ALLOW_REACHED && a.ma_ms==6000000000ULL && a.mw_ms==360000000000ULL);
    assert(allowance_start(&a,E_USB3,ALLOW_MAH,9999,150000));
    for(uint32_t i=0;i<=450;i++){
        assert(a.state==ALLOW_RUNNING);
        output(&a,60000,40000,150000+i*2000);
    }
    assert(a.state==ALLOW_REACHED && a.ma_ms==36000000000ULL && a.mw_ms==2160000000000ULL);
}

int main(void){
    lifecycle();
    preset(E_USB1,300,5000);
    preset(E_USB2,300,9000);
    preset(E_USB3,500,5000);
    preset(E_USB1,500,9000);
    changing_load();
    interruptions();
    timeouts();
    wrap_and_filter();
    upper_bounds();
    puts("USB allowance: presets, energy, thresholds, isolation, interruptions and wrap OK");
    return 0;
}
