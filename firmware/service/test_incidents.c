// Host-only deterministic replay. Evidence enters only through the public
// observation hooks, exactly as for the I2C clients.
#include "incidents.h"
#include "charge_check.h"
#include <assert.h>
#include <stdio.h>

static void sample(unsigned port,uint32_t t,float watts,float volts,bool attached)
{
    port_value value={.link=attached?0x42:0,.direction=attached?1:2,
                      .watts=watts,.volts=volts};
    assert(!incident_port(port,&value,(power_result){.ok=PORT_LINK|PORT_DIRECTION|PORT_VI},t));
}
static incident newest(unsigned kind)
{
    incident v;
    assert(incident_get(0,&v) && v.kind==kind);
    return v;
}
static void acknowledge(void)
{
    incident s;
    while(incident_head(&s))incident_read(s.serial);
}
static void idle_cost(void)
{
    incident_link(true,true,0);
    for(unsigned t=0;t<3600000;t+=50){
        if(!(t%200)){
            incident_gauge(BQ_AMPS,6060+(t%101),0,t);
            sample(0,t,68,20,true);
            sample(1,t,83,20,true);
        }
        if(!(t%500))incident_pack(-1,6,6,t);
        if(!(t%5000)){
            incident_pack(63,0,0,t);
            incident_gauge(BQ_OPER,0,1u<<28,t);
        }
        incident_link(true,true,t);
        assert(!incident_due(t));
    }
    assert(!incident_count());
    puts("1h, 72000 opportunities: zero alert probes, zero events");
}
static void normal(void)
{
    unsigned t=3600000;
    // Normal unplug of one of two chargers, then both. Current alone
    // can trigger two short reads, but no warning without evidence.
    sample(0,t,0,0,false);
    sample(1,t,79,20,true);
    incident_gauge(BQ_AMPS,3000,0,t);
    sample(1,t+200,0,0,false);
    incident_gauge(BQ_AMPS,0,0,t+200);
    assert(incident_due(t+200)==SAFETY);
    incident_result(SAFETY,true,0,true,t+200);
    assert(!incident_due(t+400) && incident_due(t+450)==SAFETY);
    incident_result(SAFETY,true,0,true,t+450);
    assert(!incident_due(t+500) && !incident_count());
    // Short PD renegotiation, a missed frame and full-battery taper.
    t+=2000;
    sample(0,t,65,20,true);
    sample(0,t+200,0,0,true);
    sample(0,t+400,58,20,true);
    sample(0,t+600,0,5,true);
    assert(!incident_port(0,&(port_value){0},(power_result){.failed=PORT_VI},t+800));
    for(unsigned i=0;i<20;i++)sample(0,t+1000+i*200,0,5,true);
    incident_pack(100,0,0,t+5000);
    sample(0,t+5000,25,15,true);
    for(unsigned i=0;i<20;i++)sample(0,t+5200+i*200,0,5,true);
    assert(!incident_count());
}
static void dual_charge(void)
{
    unsigned t=3800000;
    incident_gauge(BQ_AMPS,7900,0,t);
    incident_pack(41,0,0,t);
    incident_cells((int16_t[]){4090,4098,4097,4100,4090,4095},6,24570,t);
    sample(0,t,99,20,true);
    sample(1,t,98,20,true);
    sample(1,t+200,0,20,true); // other branch continues
    incident_gauge(BQ_AMPS,4000,0,t+200);
    assert(incident_due(t+200)==SAFETY);
    incident_result(SAFETY,false,0,true,t+200);
    assert(!incident_due(t+400) && incident_due(t+450)==SAFETY);
    incident_result(SAFETY,true,1u<<23,true,t+450);
    incident v=newest(REPORT_SAFETY);
    assert(v.flags==(1u<<23) && v.charging_ma==7900 && v.before_dw==1970 && v.sources==3);
    assert(v.port_dw[0]==990 && v.port_dw[1]==980 && !v.has_request);
    assert(v.cell_count==6 && v.cell_mv[3]==4100 && v.pack_mv==24570);
    assert(incident_due(t+500)==POWER_SBS_REQUEST);
    incident_result(POWER_SBS_REQUEST,true,0,true,t+500);
    v=newest(REPORT_SAFETY);
    assert(!incident_due(t+550) && v.has_request && !v.request_ma); // post-trip zero
    incident_result(SAFETY,true,1u<<23,false,t+600);
    assert(!incident_due(t+600));
    for(unsigned i=0;i<18;i++)sample(1,t+600+200*i,0,20,true);
    assert(incident_count()==1);
    incident_result(SAFETY,true,0,false,t+4400);
    assert(incident_head(&v) && v.flags==(1u<<23)); // auto-recovered
    acknowledge();
    assert(!incident_head(&v));
    assert(incident_get(0,&v) && !v.unread); // user action never clears BMS
    puts("Partial loss of one input: captured CHGC on follow-up, preserved 197W / 7900mA context");
}
static void status_edges(void)
{
    unsigned t=4000000;
    incident_gauge(BQ_OPER,0,OP_SS|OP_PF,t);
    assert(incident_due(t)==SAFETY);
    incident_result(SAFETY,true,8,true,t);
    assert(incident_due(t+50)==PF);
    incident_result(PF,true,0x100,true,t+50);
    incident a;
    assert(incident_head(&a) && a.kind==REPORT_PF && a.flags==0x100);
    incident_read(a.serial);
    assert(incident_head(&a) && a.kind==REPORT_SAFETY && a.flags==8);
    incident_gauge(BQ_OPER,0,OP_SS|OP_PF,t+5000);
    assert(!incident_due(t+5000));
    incident_gauge(BQ_OPER,0,0,t+10000);
    incident_gauge(BQ_OPER,0,OP_SS,t+15000);
    incident_result(SAFETY,false,0,true,t+15000);
    incident_result(SAFETY,false,0,true,t+15250);
    assert(!newest(REPORT_SAFETY).flags);
    incident_gauge(BQ_OPER,0,OP_XCHG,t+22000);
    assert(incident_due(t+22000)==SAFETY && !incident_due(t+24000)); // busy bus
    incident_detach();
    assert(!incident_due(t+24000));
    acknowledge();
}
static void sw(void)
{
    unsigned t=4100000;
    port_value p={.system=128,.exceptions={[9]=1,[12]=1,[20]=2}};
    assert(incident_port(2,&p,(power_result){.ok=PORT_DIRECTION},t));
    assert(!incident_port(2,&p,(power_result){.ok=PORT_DIRECTION|PORT_FAULTS},t+50));
    incident s=newest(REPORT_SW);
    assert(s.flags==(1u<<9) && s.trips==2 && s.channel==2);
    acknowledge();
    for(unsigned n=1;n<=100;n++)assert(!incident_port(2,&p,(power_result){.ok=PORT_DIRECTION},t+100*n));
    p.system=0;
    assert(!incident_port(2,&p,(power_result){.ok=PORT_DIRECTION|PORT_FAULTS},t+15000));
    assert(!incident_head(&s));
}
static void drop(void)
{
    unsigned t=4200000;
    sample(0,t,72,20,true);
    for(unsigned i=1;i<20;i++)sample(0,t+i*200,4.9f,5,true);
    incident a=newest(REPORT_LOW_V);
    assert(a.before_dw==720 && a.after_dw==49);
    sample(1,t,72,20,true);
    for(unsigned i=1;i<20;i++)sample(1,t+i*200,0,19.9f,true);
    assert(newest(REPORT_STOP).channel==1);
    sample(2,t+5000,72,20,true);
    for(unsigned i=1;i<20;i++)sample(2,t+5000+i*200,15,19.9f,true);
    assert(newest(REPORT_DROP).channel==2);
    sample(2,t+9000,52,20,true);
    for(unsigned i=0;i<7;i++)incident_port(2,&(port_value){0},(power_result){.failed=PORT_VI},t+9200+i*200);
    assert(newest(REPORT_PORT_DATA).channel==2);
    acknowledge();
}
static void pack(void)
{
    int16_t valid[]={3980,4000,4010,-1,-1,-1}, gap[]={3980,4000,0,4031,0,0};
    assert(incident_series(valid,12000)==3 && !incident_series(valid,15800));
    assert(!incident_series(gap,12000));
    unsigned t=4400000;
    incident a;
    incident_pack(-1,4,3,t);
    incident_pack(-1,4,3,t+500);
    assert(!incident_head(&a));
    incident_pack(-1,4,3,t+1000);
    a=newest(REPORT_SERIES);
    assert(a.seen_cells==3 && a.before_cells==4);
    incident_gauge(BQ_AMPS,1820,0,t+1500);
    incident_link(true,true,t+1500);
    incident_link(true,true,t+3501);
    newest(REPORT_BQ_LOST);
    assert(incident_head(&a) && a.kind==REPORT_SERIES);
    acknowledge();
    incident_detach();
    incident_link(false,false,t+4000);
    assert(!incident_head(&a));
    incident_restore(1,POLICY_IO,t+4300);
    newest(REPORT_RESTORE);
    acknowledge();
}
static void first_connection(void)
{
    incident_detach();
    uint32_t t=4600000;
    incident x;
    charge_check c;
    incident_link(true,true,t);
    incident_gauge(BQ_OPER|BQ_AMPS,0,OP_XCHG,t);
    incident_result(SAFETY,true,0,true,t);
    incident_result(SAFETY,true,0,true,t+250);
    for(unsigned n=0;n<25;n++){
        sample(0,t+n*200,0,20,true);
        incident_gauge(BQ_AMPS,0,0,t+n*200);
    }
    x=newest(REPORT_LIMITED);
    assert(x.flags==OP_XCHG && x.channel==0 && !x.after_dw);
    acknowledge();
    t+=5000;
    incident_gauge(BQ_OPER|BQ_AMPS,0,0,t);
    incident_check(&c,true,t);
    assert(c.pending && c.online && c.ma_ok && c.op_ok && incident_due(t)==SAFETY);
    incident_result(SAFETY,true,0,true,t+50);
    incident_check(&c,true,t+200);
    assert(!c.pending && c.safety_ok && !incident_due(t+200));
    incident_check(&c,true,t+1600);
    assert(c.pending && incident_due(t+1600)==SAFETY);
    incident_result(SAFETY,false,0,true,t+1600);
    incident_check(&c,true,t+1850);
    assert(!c.pending && !c.safety_ok && !incident_due(t+1850));
    assert(!incident_head(&x));
    for(int n=0;n<3;n++){
        incident_pack(-1,4,3,t+2000+n*500);
        incident_wireless(10,false,false,0,0,0,t+2000+n*500);
    }
    newest(REPORT_SERIES);
    acknowledge();
    incident_pack(-1,4,4,t+4000);
    // Both port callbacks before the next current sample.
    t+=10000;
    sample(0,t,64,19,true);
    sample(1,t,90,20,true);
    incident_gauge(BQ_AMPS,6620,0,t);
    sample(0,t+50,0,0,false);
    sample(1,t+100,0,0,false);
    incident_gauge(BQ_AMPS,-10,0,t+200);
    assert(incident_due(t+200)==SAFETY);
    incident_result(SAFETY,true,1u<<23,true,t+250);
    x=newest(REPORT_SAFETY);
    assert(x.sources==3 && x.before_dw==1540 && x.port_dw[0]==640 && x.port_dw[1]==900 && x.charging_ma==6620);
    acknowledge();
    incident_detach();
    puts("Initial blocked charge, wired / BLE isolation, manual reads and simultaneous detach OK");
}
static void explain(void)
{
    incident f;
    check_input s={.channel=1,.limits=PORT_DEFAULTS};
#define TEST(expected) assert(charge_reason(&s,&f)==CHECK_##expected)
    TEST(INCOMPLETE);
    s.valid=PORT_LINK|PORT_DIRECTION|PORT_VI;
    TEST(EMPTY);
    s.port.link=2;
    TEST(HANDSHAKE);
    s.port.link=0x42;s.port.typec=0x44;
    TEST(NO_POWER);
    s.pack.op=OP_XCHG;
    TEST(NO_POWER);
    s.pack.op_ok=true;
    TEST(BMS);assert(f.kind==REPORT_LIMITED);
    s.pack.percent=100;s.pack.soc_ok=true;
    TEST(FULL);
    s.pack.safety=1u<<23;s.pack.safety_ok=true;
    TEST(BMS);assert(f.kind==REPORT_SAFETY && f.flags==1u<<23);
    s.pack.op=OP_PF;
    TEST(BMS);assert(f.kind==REPORT_PF);
    s.pack=(charge_check){.seen=4,.configured=3};
    TEST(BMS);assert(f.kind==REPORT_SERIES);
    s.pack=(charge_check){0};
    s.port.system=128;
    TEST(BMS);assert(f.kind==REPORT_SW);
    s.port.system=0;
    s.shared=true;TEST(SHARED);s.shared=false;
    s.port.watts=45;s.port.volts=15;s.port.amps=3;
    TEST(IN);
    s.limits.in_w=45;
    TEST(WATTS);
    s.limits.in_bus=60;
    TEST(AMPS);
    s.limits_unknown=true;
    TEST(UNCERTAIN);
    s.pack.ma=-300;s.pack.ma_ok=true;
    TEST(NET_OUT);
    s.port.link=0x82;s.port.typec=0x88;
    s.limits_unknown=false;
    TEST(OUT);
    s.port.volts=5;s.port.watts=5;
    TEST(SLOW);
    s.port.watts=0;
    TEST(OUT_IDLE);
#undef TEST
    puts("Power check: stale, role, charge inhibit, PF, full, dual flow, limits and low voltage OK");
}
static void post_current(void)
{
    for(int k=0;k<5;k++){
        uint32_t t=4800000+20000*k;
        incident_detach();
        incident_link(true,true,t);
        incident_result(SAFETY,true,1u<<25,true,t);
        assert(incident_due(t+50)==POWER_SBS_REQUEST);
        if(k==0)incident_detach();
        else if(k==1)assert(!incident_due(t+1300));
        else incident_result(POWER_SBS_REQUEST,k!=2,k==3?65535:5700,true,t+100);
        incident e=newest(REPORT_SAFETY);
        assert(!incident_due(t+120));
        assert(e.has_request==(k>=3) && !e.cell_count);
        if(k==3)assert(e.request_ma==UINT16_MAX);
        if(k==4)assert(e.request_ma==5700);
        incident_result(SAFETY,true,1u<<25,false,t+180);
        assert(!incident_due(t+180));
        acknowledge();
    }
    puts("Single post-trip request: zero vs MAX, PEC loss, stale, disconnect and duplicate OK");
}
int main(void)
{
    idle_cost();normal();dual_charge();status_edges();sw();drop();pack();first_connection();explain();
    incident wireless;
    incident_wireless(1,true,true,5,6,6,4700000);
    incident_wireless(1,true,true,5,6,6,4703000);
    incident_wireless(2,false,false,5,6,6,4706000);
    assert(!incident_head(&wireless)); // intentional scan
    incident_wireless(3,true,true,9,6,6,4710000);
    incident_wireless(3,true,false,9,6,0,4715200);
    newest(REPORT_BT_LOST);
    post_current();
    incident_gauge(BQ_AMPS,1000,0,UINT32_MAX-50);
    incident_gauge(BQ_AMPS,-150,0,50);
    assert(incident_due(50)==SAFETY);
    incident_result(SAFETY,true,4,true,51);
    assert(newest(REPORT_SAFETY).flags==4);
    assert(incident_count()==INCIDENT_HISTORY);
    puts("Fault edges, stale bits, thermal trip, PF, disconnect, boot restore, downgrade, unplug, full, cell-count and tick wrap OK");
}
