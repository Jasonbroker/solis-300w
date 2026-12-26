/* The publisher owns this adapter. Missing or old fields break the integral.
 * It adds no polling and never uses the smoothed values from the dashboard. */
#include "../src/bms_link.h"
#include "dc_ctrl.h"
#include "input_ctrl.h"
#include "energy_log.h"

static void observe_energy(unsigned d,power_result r,uint32_t now)
{
    const uint32_t touched=r.ok|r.failed;
    if(d<=USB_3 && (touched&PORT_VI)){
        const port_value *p=&devices[d].cache.value.port;
        bool shared=d==USB_3 && (g_dc_output_on || g_dc_in_on || g_mppt_in_on);
        unsigned port=shared?(g_mppt_in_on?E_MPPT:E_DC):d;
        bool valid=fresh(d,PORT_VI,now,300) && fresh(d,PORT_DIRECTION,now,400) &&
                   (shared || fresh(d,PORT_LINK,now,400)) && p->volts>=0 && p->volts<=60 &&
                   p->amps>=0 && p->amps<=40;
        bool linked=(p->link&2)!=0;
        unsigned kind=FLOW_IDLE;
        if(valid && p->amps>=0.01f && p->volts>=1.0f){
            if(p->direction<2)kind=p->direction?FLOW_IN:FLOW_OUT;
            else if(shared)kind=g_dc_output_on?FLOW_OUT:FLOW_IN;
            else if(linked && ((p->link>>6)==1 || (p->link>>6)==2))
                kind=(p->link>>6)==1?FLOW_IN:FLOW_OUT;
        }
        unsigned mv=valid && (kind || (linked && !shared))?(unsigned)(p->volts*1000+0.5f):0;
        energy_port_sample(d,port,kind,valid,mv,valid?(unsigned)(p->amps*1000+0.5f):0,now);
        return;
    }
    bool internal=xt30_internal();
    bool metered=d==METER && (touched&METER_VI);
    const meter_value *m=&devices[METER].cache.value.meter;
    bool valid=meter_ok() && fresh(METER,METER_VI,now,500);
    int32_t ma=valid?(m->ua+(m->ua>=0?500:-500))/1000:0;
    if(ma<10 && ma> -10)ma=0;
    if(metered)
        energy_port_sample(3,internal?E_INTERNAL:E_XT30,ma>0?FLOW_OUT:ma<0?FLOW_IN:FLOW_IDLE,
                         valid,ma?m->uv/1000:0,ma<0?-ma:ma,now);
    if(!metered && !(d==GAUGE && (touched&BQ_AMPS)))return;
    if(g_sys_config.power_type_idx==2){
        energy_pack_sample(PACK_NONE,0,0,0,-1,false,0,0,now);
        return;
    }
    unsigned series=g_sys_config.cell_count;
    if(g_sys_config.bq_connected){
        const gauge_value *g=&devices[GAUGE].cache.value.gauge;
        bool ok=bq40z80_is_online() && fresh(GAUGE,BQ_AMPS,now,600) &&
                fresh(GAUGE,BQ_VOLTS,now,1100);
        if(metered && ok)return;
        unsigned scale=g_sys_config.bq_scale;
        if(!pack_current_ma(g->ma,scale,&ma)){scale=0;ok=false;}
        if(!scale)scale=1;
        int soc=fresh(GAUGE,BQ_SOC,now,11000) && g->percent<=100?(int)g->percent:-1;
        unsigned seen=fresh(GAUGE,BQ_CELLS_MV,now,1500)?incident_series(g->cells,g->mv):0;
        // A reported series mismatch must never teach the wrong profile.
        energy_pack_sample(PACK_BQ,0,scale,series,soc,ok && (!seen || seen==series),
                           ma,g->mv,now);
    }else if(!bt_mode() && metered){
        if(!internal && valid){
            float sum=0;
            for(unsigned i=0;i<3;i++){
                const port_value *p=&devices[i].cache.value.port;
                if(!fresh(i,PORT_DIRECTION,now,450) || !fresh(i,PORT_VI,now,500)){
                    valid=false;break;
                }
                if(p->direction<2)sum+=p->direction?p->battery_amps:-p->battery_amps;
            }
            if(sum>=-300 && sum<=300)ma=(int32_t)(sum*1000)-ma;
            else valid=false;
        }
        energy_pack_sample(internal?PACK_XT:PACK_CALC,0,1,series,-1,valid,ma,
                           valid?m->uv/1000:0,now);
    }
}
