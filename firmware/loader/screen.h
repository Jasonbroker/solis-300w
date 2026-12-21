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
    bool first, rewrite;
} screen_view;

// Only the foreground loop draws to the LCD.
void screen_render(screen_view view);
void panel_begin(void);
void panel_send(unsigned y, unsigned rows, uint16_t *rgb565);
void panel_light(void);

bool boot_animation(void);
bool boot_exit_key(bool locked);
void splash_frame(unsigned ms,unsigned hold);
enum boot_message { VALIDATING, START_A, START_B, AUTH_ERROR, NO_IMAGE, MEDIA_ERROR, SCAN_MEDIA, OPEN_USB };
void splash_status(enum boot_message stage);
void panel_release(void);
