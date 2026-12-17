#include "power_flow.h"
#include "dc_ctrl.h"
#include "input_ctrl.h"
#include "FreeRTOS.h"
#include "task.h"

/* One producer per bus. Publish only after status, VBUS, IBUS and IBAT have
 * all been read. The SDK updates the individual fields across task delays. */
typedef struct {
    port_flow_t sample;
    uint32_t tick;
} frame_t;
static frame_t frames[3];

uint8_t flow_mode(bool dc_in, bool dc_out, bool mppt, bool pending)
{
    if(pending || dc_in + dc_out + mppt > 1) return MODE_PENDING;
    if(dc_in) return MODE_DC_IN;
    if(dc_out) return MODE_DC_OUT;
    return mppt ? MODE_MPPT : MODE_USB;
}

uint8_t flow_dc_mode(void)
{
    return flow_mode(g_dc_in_on, g_dc_output_on, g_mppt_in_on,
                     g_input_apply_req || g_dc_apply_req);
}

/* REG18 [5:4] is per converter, NOT the direction of the entire pack.
 * DC and MPPT share converter 3. A switch alone is not evidence of load. */
static uint8_t resolve(const SW6306_DataTypeDef *data, uint8_t mode, bool current)
{
    System_status s = data->sys_state;
    bool in = s.charge, out = s.discharge;
    if(s.charge_err || s.discharge_err) return FLOW_UNKNOWN;
    if(mode != MODE_USB){
        if(!current) return FLOW_UNKNOWN;
        in |= mode == MODE_DC_IN || mode == MODE_MPPT || data->mode_stat.mppt_charging;
        out |= mode == MODE_DC_OUT;
    }else if(!in && !out && current){
        /* REG19 [7:6]: C1 sink/source. Avoid guessing from a stale role
         * during a reset, or when the USB-A path is active too. */
        if(s.C1_path && !s.A1_path){
            in = data->typec_state.C1_role == 1;
            out = data->typec_state.C1_role == 2;
        }
    }
    if(in == out) return FLOW_UNKNOWN;
    return in ? FLOW_IN : FLOW_OUT;
}

void flow_publish(unsigned port, const SW6306_DataTypeDef *d, bool ok,
                  uint8_t mode, uint32_t now)
{
    frame_t next = {.tick=now, .sample={.mode=mode, .direction=FLOW_UNKNOWN}};
    port_flow_t *p = &next.sample;
    if(ok && mode != MODE_PENDING){
        p->valid = true;
        p->volts = d->adc_data[0];
        p->amps = d->adc_data[1];
        p->protocol = d->fc_info.fast_charge_ind;
        bool current = p->amps > 0.05f || p->amps < -0.05f;
        p->direction = resolve(d, mode, current);
        p->connected = current || p->direction != FLOW_UNKNOWN;
        if(p->direction == FLOW_IN) p->battery_amps = d->adc_data[3];
        if(p->direction == FLOW_OUT) p->battery_amps = -d->adc_data[3];
    }
#ifndef SOLIS_SIM
    taskENTER_CRITICAL();
#endif
    frames[port] = next;
#ifndef SOLIS_SIM
    taskEXIT_CRITICAL();
#endif
}

port_flow_t flow_read(unsigned port, uint8_t mode, uint32_t now)
{
#ifndef SOLIS_SIM
    taskENTER_CRITICAL();
#endif
    frame_t frame = frames[port];
#ifndef SOLIS_SIM
    taskEXIT_CRITICAL();
#endif
    if(!frame.sample.valid || frame.sample.mode != mode ||
       (uint32_t)(now - frame.tick) > pdMS_TO_TICKS(500))
        return (port_flow_t){.direction=FLOW_UNKNOWN, .mode=mode};
    return frame.sample;
}

float flow_battery_amps(uint8_t mode, uint32_t now, int32_t xt30_ua)
{
    /* IBAT is battery-side current. INA226 has the opposite polarity. */
    float total = -(float)xt30_ua / 1000000.0f;
    for(unsigned i=0; i<3; i++)
        total += flow_read(i, i==2 ? mode : MODE_USB, now).battery_amps;
    return total;
}

void flow_totals(const float watts[4], const uint8_t direction[4],
                 const uint8_t connected[4], float *input, float *output)
{
    *input = *output = 0;
    for(unsigned i=0; i<4; i++){
        if(!connected[i]) continue;
        float w = watts[i] < 0 ? -watts[i] : watts[i];
        if(direction[i] == FLOW_IN) *input += w;
        if(direction[i] == FLOW_OUT) *output += w;
    }
}
