#pragma once
#include "screen.h"

// P01: fixed, read-only USB status. Never expose flash contents.
enum probe_step { AUTH=1, DISPLAY, SPI, JOURNAL, IMAGE, STOPPED };
enum probe_result { P_WAIT, P_OK, P_FAIL, P_ABSENT, P_EMPTY, P_SLOT_A, P_SLOT_B };
typedef struct {
    uint8_t magic[4], step, auth, spi, journal, image, mib, id[3], code, reserved[2];
} probe_status;
_Static_assert(sizeof(probe_status)==16,"USB P01");
void probe_display(const probe_status *p,bool connected);
_Noreturn void probe_run(void);
