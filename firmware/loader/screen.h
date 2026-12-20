#pragma once
#include <stdbool.h>
#include <stdint.h>

enum screen_phase {
    WAIT_USB, WAIT_IMAGE, WRITING, STALLED, CHECKING, VERIFIED,
    BAD_PACKET, BAD_IMAGE, BAD_WRITE, BAD_SIGNATURE, BAD_RECORD, TIMED_OUT
};

typedef struct {
    enum screen_phase phase;
    bool connected;
    unsigned current, percent, written_kib, total_kib, speed_kib, seconds;
} screen_view;

// Only the USB receive loop owns the LCD. Neither IRQs nor normal boot draw.
void screen_render(screen_view view);
void panel_begin(void);
void panel_send(unsigned y, unsigned rows, uint16_t *rgb565);
void panel_light(void);
