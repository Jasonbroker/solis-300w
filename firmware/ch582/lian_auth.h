#pragma once
#include "lian_pages.h"
#include "monocypher.h"
#include <string.h>

// A verifier is itself sensitive. Never include it in diagnostics or telemetry.
// Domain and displayed device number are shared with the local provisioner.
// Both endpoints additionally match the complete BLE identity on every job.
static inline void la_verifier(uint8_t *out,const uint8_t *id,const uint8_t *digits){
    uint8_t input[16]={'S','o','l','i','s','L','A',1,3};
    memcpy(input+9,id+7,3);
    memcpy(input+12,digits,4);
    crypto_blake2b(out,LA_TOKEN,input,sizeof input);
    crypto_wipe(input,sizeof input);
}
