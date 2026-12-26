#include "fake_nor.h"
#include "../worker.h"
#include "energy_log.h"
#include "incidents.h"
void worker_reboot(void);
void incident_reboot(void);
static unsigned next_curve,latest,restored;
static uint8_t data[CURVE_TIMED];
bool chart_read_slot(unsigned slot,bool choose){
    assert(log_device_busy());
    if(!journal_back(TRACE0+slot,0,data,sizeof data))return false;
    for(unsigned i=0;i<sizeof data;i++)assert(data[i]==slot+1);
    if(choose)latest=slot+1;
    restored++;
    return true;
}
bool chart_write_pending(void){
    if(!next_curve)return false;
    memset(data,next_curve,sizeof data);
    assert(journal_append(TRACE0+next_curve-1,data,sizeof data));
    next_curve=0;
    return true;
}
static void power_on(void){
    energy_wipe_sim();incident_reboot();worker_reboot();
    latest=restored=0;
    for(unsigned t=0;t<20000 && log_device_state()==STORE_SCAN;t+=10)log_worker(t);
    assert(!log_device_busy() && log_device_state()==STORE_READY);
}
static void sample(unsigned t,unsigned p,unsigned ch,unsigned dir){
    energy_port_sample(ch,ch,dir,true,dir?9000:0,dir?1200:0,t);
    energy_pack_sample(PACK_XT,0,1,3,-1,true,-(int)p,12200,t);
    energy_clock(t,852000000+t/1000);
    log_worker(t);
}
static energy_event rows[36];
int main(void){
    memset(chip,255,sizeof chip);
    power_on();
    for(unsigned i=1;i<=4;i++){next_curve=i;log_worker(20000+100*i);}
    assert(!next_curve && !latest);
    for(unsigned t=21000;t<25000;t+=200)sample(t,2000,0,FLOW_OUT);
    incident_restore(0,3,23800);
    for(unsigned t=25000;t<27000;t+=200)sample(t,2000,0,FLOW_IDLE);
    assert(energy_events(-1,rows,36)==1 && rows[0].end==END_IDLE);
    for(unsigned t=27000;t<=43227000;t+=1000)sample(t,2000,1,FLOW_OUT);
    assert(journal_latest(FLOWS)<15 && journal_latest(LIVE_SAMPLES)>330);
    log_checkpoint();log_worker(43227020);
    power_on();
    assert(restored==4 && latest==4);
    assert(energy_events(-1,rows,36)==2);
    assert(rows[0].port==E_USB2 && rows[0].end==END_REBOOT && rows[0].seconds==43200);
    assert(rows[1].port==E_USB1 && rows[1].end==END_IDLE);
    energy_view v;incident e;
    assert(!energy_pack_at(0,0,&v) && energy_pack_at(1,0,&v) &&
            v.value.out_ma_ms>86400000000ULL && (v.value.flags&E_RESTART));
    assert(!incident_head(&e) && incident_get(0,&e) && e.archived && !e.unread && e.local);
    int prior=writes;
    for(unsigned i=0;i<4;i++)power_on();
    assert(writes==prior && energy_events(-1,rows,36)==2 && !energy_pack_at(2,0,&v));
    for(unsigned t=20000;t<50000;t+=200)sample(t,1234,2,FLOW_IN);
    energy_new_round();
    for(unsigned t=50000;t<60000;t+=200)sample(t,1300,2,FLOW_IN);
    log_checkpoint();log_worker(60000);
    power_on();
    assert(energy_events(-1,rows,36)==3 && rows[0].port==E_USB3);
    assert(energy_pack_at(1,0,&v) && v.value.out_ma_ms==1300*9800);
    assert(energy_pack_at(2,0,&v) && v.value.out_ma_ms==1234*29800 && v.value.flags&E_SETTLED);
    assert(energy_pack_at(3,0,&v) && v.value.flags&E_RESTART);
    assert(!energy_pack_at(4,0,&v) && incident_count()==1);
    // Port-only use (for example desk supply) must also flush on shutdown.
    for(unsigned t=20000;t<=28000;t+=200){
        energy_port_sample(0,0,FLOW_OUT,true,9000,1000,t);
        log_worker(t);
    }
    log_checkpoint();log_worker(28001);power_on();
    assert(energy_events(0,rows,36)==2 && rows[0].seconds==8 && rows[0].ma_ms==8000000);
    // Even a foreign record behind a newer valid one must block the worker
    // before it writes the end-of-boot marker, another stream or a new curve.
    assert(!journal_append(FLOWS,"?",1));
    const unsigned offsets[]={0,FLOW_SLOTS*PAGE,(FLOW_SLOTS+LIVE_SLOTS)*PAGE,
        (FLOW_SLOTS+LIVE_SLOTS+TRIP_SLOTS)*PAGE};
    for(unsigned i=0;i<sizeof offsets/sizeof offsets[0];i++){
        uint8_t *h=chip+start()+offsets[i];
        assert(h[0]!=255);
        h[8]^=1;
        int stopped=writes;
        worker_reboot();
        for(unsigned t=0;t<20000;t+=10)log_worker(t);
        assert(log_device_state()==STORE_OCCUPIED && !log_device_busy() && stopped==writes);
        h[8]^=1;
    }
    puts("Storage worker: all four charts, 12 h live traffic, 3 rounds, 6 reboots and archived trip OK");
}
