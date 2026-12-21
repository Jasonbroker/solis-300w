#pragma once

#include <stdbool.h>
#include "i2c_application.h"

#ifdef SOLIS_SERVICES
bool solis_sw1_prepare_dma(i2c_handle_type *,uint16_t);
#endif

// Defined by the AT32 middleware but absent from its public header.
i2c_status_type i2c_wait_flag(i2c_handle_type *,uint32_t,uint32_t,uint32_t);
i2c_status_type solis_bq_wait_flag(i2c_handle_type *,uint16_t,uint32_t,uint32_t,uint32_t);
bool solis_bq_wait_end(i2c_handle_type *,uint32_t,i2c_status_type *);
