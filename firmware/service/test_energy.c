#include "energy_log.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static energy_event events[ENERGY_HISTORY+4];
static energy_view v;
static void port(unsigned channel,unsigned kind,unsigned t){
    energy_port_sample(channel,channel,kind,true,kind?9000:0,1000,t);
}
static void telemetry(void){
    energy_wipe_sim();
    energy_clock(1000,900000100);
    for(unsigned i=0;i<=10;i++){
        port(0,FLOW_IN,1000+200*i);port(1,FLOW_IN,1000+200*i);
        port(2,FLOW_OUT,1000+200*i);
        energy_port_sample(3,E_INTERNAL,FLOW_IN,true,12000,2000,1000+200*i);
    }
    assert(energy_events(-1,events,36)==4);
    assert(events[0].start==900000100 && events[0].ma_ms==2000000 && events[0].mw_ms==18000000);
    assert(events[0].flags==E_CLOCK && events[0].peak_mw==9000 && events[0].seconds==2);
    assert(events[3].port==E_INTERNAL && events[3].kind==FLOW_IN);
    energy_port_sample(0,0,FLOW_IN,false,0,0,3200);
    port(0,FLOW_IN,3400);
    assert(energy_events(0,events,36)==1 && events[0].ma_ms==2000000 && events[0].flags&E_GAP);
    for(unsigned i=3600;i<=4200;i+=200)port(0,FLOW_OUT,i);
    assert(energy_events(0,events,36)==2 && events[1].end==END_FLIP && events[0].kind==FLOW_OUT);
    for(unsigned i=4400;i<=5600;i+=200)port(0,FLOW_IDLE,i);
    assert(energy_events(0,events,36)==2 && events[0].end==END_IDLE);
    energy_clock(6200,900000105);
    assert(energy_events(1,events,36)==1 && events[0].end==END_LOST);
    for(unsigned i=7000;i<=8200;i+=200)energy_port_sample(2,E_USB3,FLOW_IDLE,true,5000,0,i);
    for(unsigned i=8400;i<=9200;i+=200)port(2,FLOW_OUT,i);
    for(unsigned i=9400;i<=10200;i+=200)energy_port_sample(2,E_DC,FLOW_OUT,true,9000,400,i);
    assert(energy_events(2,events,36)==4);
    assert(events[0].port==E_DC && events[1].end==END_PATH && events[2].end==END_WORK);
    energy_frame p={0};
    unsigned steps=0;
    while(energy_packet(&p,10200)){
        assert(steps++<10);
        energy_committed(&p,10200);
    }
    assert(steps==7);
    energy_wipe_sim();
    energy_restore(&p,true,true);
    assert(energy_events(2,events,36)>=1 && events[0].end==END_REBOOT && events[0].flags&E_OLD);
    assert(!energy_packet(&p,100));
    energy_wipe_sim();
    port(0,FLOW_OUT,UINT32_MAX-400);port(0,FLOW_OUT,100);
    assert(energy_events(0,events,36)==1 && events[0].ma_ms==501000);
    port(0,FLOW_IDLE,300);port(0,FLOW_OUT,500);
    assert(energy_events(0,events,36)==1 && events[0].flags&E_GAP);
}
static void pack(int ma,int soc,unsigned time){
    energy_pack_sample(PACK_BQ,1,1,3,soc,true,ma,12000,time);
}
static void directional(void){
    energy_wipe_sim();
    for(unsigned s=0;s<=3600;s++)pack(-1000,98-(int)(s/50),s*1000);
    assert(energy_pack_at(0,3600000,&v));
    assert(v.live && v.value.out_ma_ms==3600000000ULL && !v.value.in_ma_ms);
    assert(v.value.out_mw_ms==43200000000ULL && v.value.covered==3600);
    assert(v.value.from==98 && v.value.to==30 && v.value.sample_mah==944);
    assert(v.value.reference_mah==1388);
    pack(1000,26,3601000);
    assert(energy_pack_at(0,3601000,&v) && v.value.in_ma_ms==250000 && v.value.out_ma_ms==3600250000ULL);
    pack(1000,26,3604000);
    assert(energy_pack_at(0,3604000,&v) && v.value.missing_ms==3000 && v.value.in_ma_ms==250000);
    energy_pack_sample(PACK_CALC,0,1,3,-1,true,2000,12000,3605000);
    assert(energy_pack_at(0,3605000,&v) && !v.value.in_ma_ms && v.value.source==PACK_CALC);
    assert(energy_pack_at(1,3605000,&v) && v.value.source==PACK_BQ);
    energy_frame tx;
    assert(energy_packet(&tx,3605100) && tx.pack.source==PACK_BQ);
    energy_committed(&tx,3605100);
    assert(energy_packet(&tx,3605200) && tx.pack.source==PACK_CALC);
    energy_committed(&tx,3605200);
    energy_new_round();
    assert(!energy_pack_at(0,3605200,&v));
    energy_wireless(2,true,true,4,3,99,-5000,12000,3606000);
    energy_wireless(2,true,true,4,3,99,-5000,12000,3606400);
    assert(energy_pack_at(0,3606400,&v) && !v.value.out_ma_ms);
    energy_wireless(2,true,true,5,3,98,-4000,12000,3606600);
    assert(energy_pack_at(0,3606600,&v) && v.value.out_ma_ms==2700000);
    energy_wireless(3,true,true,6,3,60,-4000,12000,3606800);
    assert(energy_pack_at(0,3606800,&v) && !v.value.out_ma_ms);
}
static void reject(void){
    for(unsigned scenario=0;scenario<5;scenario++){
        energy_wipe_sim();
        for(unsigned s=0;s<=3600;s++){
            int soc=(scenario?96:80)-(int)(s/50),ma=-1000;
            if(scenario==1 && s==1500)soc=40;
            if(scenario==2 && s>1500 && s<1520)continue;
            if(scenario==3 && s>1500 && s<1520)ma=4000;
            if(scenario==4)energy_pack_sample(PACK_CALC,0,1,3,soc,true,ma,12000,s*1000);
            else pack(ma,soc,s*1000);
        }
        assert(energy_pack_at(0,3600000,&v) && !v.value.reference_mah);
    }
    energy_wipe_sim();
    pack(-2000,98,UINT32_MAX-400);pack(-2000,97,100);
    assert(energy_pack_at(0,100,&v) && v.value.out_ma_ms==1002000);
}
static void concurrent(void){
    energy_wipe_sim();
    for(unsigned t=0;t<=4000;t+=200){
        port(0,FLOW_OUT,t);
        pack(-2000,98,t);
        if(t)energy_clock(t-1,0);
    }
    assert(energy_pack_at(0,3999,&v) && v.live && v.value.covered==4);
    assert(energy_events(0,events,36)==1 && !events[0].end && events[0].seconds==4);
    energy_new_round();
    energy_frame e;
    assert(energy_packet(&e,4000) && e.round==0 && e.pack.out_ma_ms==8000000);
    // Close two more rounds while the storage task is blocked.
    for(int i=1;i<=2;i++){
        pack(-1000*i,96,4000+i*1000);pack(-1000*i,95,4500+i*1000);
        energy_new_round();
    }
    energy_committed(&e,6500);
    for(unsigned i=1;i<=2;i++){
        assert(energy_packet(&e,6500) && e.round==i && e.pack.out_ma_ms==500000*i);
        energy_committed(&e,6500);
    }
    assert(!energy_packet(&e,6500));
    energy_wipe_sim();
    // Long-running plugged-in devices can cross a tick rollover in one session.
    for(uint64_t t=0;t<=4300000000ULL;t+=2000){
        port(1,FLOW_IN,(uint32_t)t);pack(1000,60,(uint32_t)t);
    }
    assert(energy_pack_at(0,(uint32_t)4300000000ULL,&v) && v.value.seconds==4300000);
    assert(energy_events(1,events,36)==1 && events[0].seconds==v.value.seconds);
}
static void board_display(void){
    energy_bus v;
    uint32_t t=0xffffff00u;
    energy_wipe_sim();
    energy_bus_read(t,&v);
    assert(v.unknown==15 && !v.pack_valid && v.soc==UNKNOWN_SOC);
    for(unsigned i=0;i<4;i++)assert(v.lane[i].port==i && !v.lane[i].valid);
    energy_port_sample(0,E_USB1,FLOW_OUT,true,20000,3250,t);
    energy_port_sample(1,E_USB2,FLOW_IN,true,20000,5000,t);
    energy_port_sample(2,E_DC,FLOW_OUT,true,9000,2000,t);
    energy_port_sample(3,E_INTERNAL,FLOW_IN,true,24000,2000,t);
    energy_pack_sample(PACK_BQ,0,1,6,78,true,570,23640,t);
    energy_bus_read(t-1,&v);
    assert(!v.unknown && v.in_count==1 && v.out_count==2 && v.in_mw==100000 && v.out_mw==83000);
    assert(v.pack_valid && v.pack_mw==13475 && v.soc==78 && v.pack_mv==23640 && v.pack_ma==570);
    assert(v.lane[3].port==E_INTERNAL && v.lane[2].port==E_DC);
    assert(!energy_events(-1,events,36)); // no fabricated transfers on display refresh
    energy_port_sample(0,E_USB1,FLOW_OUT,false,0,0,t+200);
    energy_bus_read(t+300,&v);
    assert(!v.unknown && v.out_mw==83000);
    energy_port_sample(2,E_MPPT,FLOW_IN,false,0,0,t+400);
    energy_bus_read(t+450,&v);
    assert(v.unknown==4 && v.lane[2].port==E_MPPT && v.out_mw==65000);
    energy_port_sample(3,E_XT30,FLOW_IN,true,12000,2100,t+500);
    energy_port_sample(2,E_MPPT,FLOW_IN,true,18000,3000,t+500);
    energy_pack_sample(PACK_BQ,0,1,6,-1,true,-2500,23700,t+500);
    energy_bus_read(t+501,&v);
    assert(!v.unknown && v.in_count==3 && v.in_mw==179200);
    assert(v.pack_valid && v.pack_ma==-2500 && v.pack_mw==59250 && v.soc==UNKNOWN_SOC);
    energy_bus_read(t+901,&v);
    assert(v.unknown==3 && v.in_mw==79200 && !v.out_mw);
    energy_bus_read(t+2501,&v);
    assert(v.unknown==15 && !v.pack_valid && !v.pack_ma && !v.pack_mw);
    energy_port_sample(0,E_USB1,FLOW_IDLE,true,5000,1800,t+2600);
    energy_port_sample(1,E_USB2,FLOW_IDLE,true,5000,0,t+2600);
    energy_port_sample(2,E_USB3,FLOW_IDLE,true,0,0,t+2600);
    energy_port_sample(3,E_INTERNAL,FLOW_IDLE,false,0,0,t+2600);
    energy_bus_read(t+2601,&v);
    assert(v.unknown==1 && v.lane[1].mv==5000 && v.lane[2].valid && !v.lane[3].valid);
    assert(!v.in_count && !v.out_count && !v.in_mw && !v.out_mw);
}
int main(void){
    board_display();
    concurrent();
    telemetry();directional();reject();
    puts("Flows + battery: dual input, direction changes, mAh, Wh, stale, learning, XT30, BLE, RTC & wrap OK");
}
