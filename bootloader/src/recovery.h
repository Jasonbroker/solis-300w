#pragma once
#include <stdbool.h>
#include <stdint.h>

/* KEY0 is PA10, active low. A forced session is local to one power/reset cycle.
 * There is no automatic transition from recovery to any application. */
enum option { DISK, DIRECT, LEAVE, OPTIONS };
enum event { STAY, REPAINT, OPEN_DISK, OPEN_DIRECT, CHECK_APP };
enum { FILTER_MS=25, CONFIRM_MS=1000 };

typedef struct {
    uint32_t edge, pressed;
    unsigned selected;
    bool raw, stable, armed, pending;
} recovery_key;

void recovery_begin(recovery_key *k, uint32_t now, bool pressed);
enum event recovery_input(recovery_key *k, uint32_t now, bool down, bool busy);
bool recovery_can_launch(enum event action, bool busy, bool authorised,
                         bool valid_state, bool confirmed, bool verified);

bool cold_hold(void);
void menu_render(unsigned selected, bool connected, bool recovery);
