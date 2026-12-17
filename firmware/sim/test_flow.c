#include "power_flow.h"
#include "dc_ctrl.h"
#include "input_ctrl.h"
#include <assert.h>

static port_flow_t port3(SW6306_DataTypeDef d)
{
    uint8_t mode = flow_dc_mode();
    flow_publish(2,&d,true,mode,100);
    return flow_read(2,mode,100);
}

void check_power_flow(void)
{
    /* Field report: 20.9 V x 4.95 A, REG18[5:4] both clear. The synthetic
     * 4 A IBAT below is deliberately different from the bus current. */
    SW6306_DataTypeDef d = {.adc_data={20.9f,4.95f,21.71f,4.0f}};
    assert(flow_dc_mode()==MODE_USB);
    port_flow_t p = port3(d);
    assert(p.connected && p.direction==FLOW_UNKNOWN);
    g_dc_in_on=1;
    p=port3(d);
    assert(p.direction==FLOW_IN && p.battery_amps==4.0f);
    float input,output;
    float watts[]={0.8f,1.5f,p.volts*p.amps,0};
    uint8_t dir[]={FLOW_OUT,FLOW_OUT,p.direction,FLOW_UNKNOWN};
    uint8_t connected[]={1,1,1,0};
    flow_totals(watts,dir,connected,&input,&output);
    assert(input>103.45f && input<103.46f && output>2.29f && output<2.31f);
    assert(flow_battery_amps(MODE_DC_IN,100,500000)==3.5f);
    assert(!flow_read(2,MODE_DC_OUT,100).valid);
    assert(!flow_read(2,MODE_DC_IN,601).valid);
    flow_publish(2,&d,false,MODE_DC_IN,101);
    assert(!flow_read(2,MODE_DC_IN,101).valid);

    d.sys_state.discharge=1;
    p=port3(d);
    assert(p.connected && p.direction==FLOW_UNKNOWN && p.battery_amps==0);
    dir[2]=p.direction;
    flow_totals(watts,dir,connected,&input,&output);
    assert(input==0 && output<2.31f);
    d.sys_state.discharge=0;
    g_dc_output_on=1;
    assert(!port3(d).valid);
    g_dc_in_on=0;
    g_dc_apply_req=1;
    assert(!port3(d).valid);
    g_dc_apply_req=0;
    p=port3(d);
    assert(p.direction==FLOW_OUT && p.battery_amps==-4.0f);
    dir[2]=p.direction;
    flow_totals(watts,dir,connected,&input,&output);
    assert(input==0 && output>105.75f && output<105.76f);
    d.mode_stat.mppt_charging=1;
    assert(port3(d).direction==FLOW_UNKNOWN);
    g_dc_output_on=0;
    g_mppt_in_on=1;
    assert(port3(d).direction==FLOW_IN);
    d.adc_data[1]=0;
    assert(!port3(d).connected);

    g_mppt_in_on=0;
    d.mode_stat.mppt_charging=0;
    d.adc_data[1]=1;
    d.sys_state.C1_path=1;
    d.typec_state.C1_role=1;
    assert(port3(d).direction==FLOW_IN);
    d.typec_state.C1_role=2;
    assert(port3(d).direction==FLOW_OUT);
    d.sys_state.A1_path=1;
    assert(port3(d).direction==FLOW_UNKNOWN);
    d.sys_state.charge=1;
    assert(port3(d).direction==FLOW_IN);
    d.sys_state.discharge=1;
    assert(port3(d).direction==FLOW_UNKNOWN);
    d.sys_state.charge=0;
    assert(port3(d).direction==FLOW_OUT);
    d.sys_state.discharge_err=1;
    assert(port3(d).direction==FLOW_UNKNOWN);
    flow_publish(2,&d,false,MODE_USB,100);
}
