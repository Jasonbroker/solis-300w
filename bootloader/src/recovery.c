#include "recovery.h"

void recovery_begin(recovery_key *k, uint32_t now, bool pressed) {
    *k = (recovery_key){.edge=now, .raw=pressed, .stable=pressed, .selected=DISK};
}

/* Raw edge timestamps preserve the one-second boundary. Requiring a complete
 * release before arming prevents the entry hold or a stuck button from also
 * confirming a menu operation. A USB transaction consumes any partial press. */
enum event recovery_input(recovery_key *k, uint32_t now, bool down, bool busy) {
    if (busy) {
        k->armed=false;
        k->pending=false;
        k->edge=now;
        k->raw=k->stable=down;
        return STAY;
    }
    if (k->raw!=down) { k->raw=down; k->edge=now; }
    if ((uint32_t)(now-k->edge)<FILTER_MS) return STAY;
    if (!k->armed) {
        k->stable=down;
        if (!down) k->armed=true;
        return STAY;
    }
    if (down==k->stable) return STAY;
    k->stable=down;
    if (down) {
        k->pressed=k->edge;
        k->pending=true;
        return STAY;
    }
    if (!k->pending) return STAY;
    k->pending=false;
    if ((uint32_t)(k->edge-k->pressed)<CONFIRM_MS) {
        k->selected=(k->selected+1)%OPTIONS;
        return REPAINT;
    }
    k->armed=false;
    k->edge=now;
    if (k->selected==LEAVE) return CHECK_APP;
    return k->selected==DIRECT ? OPEN_DIRECT : OPEN_DISK;
}

/* Verify again at the hand-off. A USB success, timeout, or disconnect is not
 * operator confirmation. A TRIAL/PENDING record by itself is not confirmation. */
bool recovery_can_launch(enum event action, bool busy, bool authorised,
                         bool valid_state, bool confirmed, bool verified) {
    return action==CHECK_APP && !busy && authorised && valid_state && confirmed && verified;
}
