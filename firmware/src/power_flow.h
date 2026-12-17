#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "SW6306.h"

/* Values are also used by solis_port(). UNKNOWN + current is shown as LIVE. */
enum { FLOW_OUT, FLOW_IN, FLOW_UNKNOWN };
enum { MODE_USB, MODE_DC_IN, MODE_DC_OUT, MODE_MPPT, MODE_PENDING };

typedef struct {
    float volts, amps, battery_amps;
    uint8_t direction, mode, protocol;
    bool connected, valid;
} port_flow_t;

uint8_t flow_mode(bool dc_in, bool dc_out, bool mppt, bool pending);
void flow_publish(unsigned port, const SW6306_DataTypeDef *data, bool ok,
                  uint8_t mode, uint32_t now);
port_flow_t flow_read(unsigned port, uint8_t mode, uint32_t now);
float flow_battery_amps(uint8_t mode, uint32_t now, int32_t xt30_ua);
void flow_totals(const float watts[4], const uint8_t direction[4],
                 const uint8_t connected[4], float *input, float *output);
uint8_t flow_dc_mode(void);
