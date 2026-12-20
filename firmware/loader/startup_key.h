#pragma once
#include <stdbool.h>
#include <stdint.h>

enum boot_action { ANIMATING, START_APP, ENTER_USB, EXIT_USB };
enum { HOLD_MS=1000, SPLASH_MS=1650, DEBOUNCE_MS=25 };
typedef struct {
    uint32_t edge, pressed;
    bool raw, down, armed, clicked;
} boot_key;

// Accept a press beginning even on the last frame. Account for the debounce
// time in the measured duration, and decide on release using the raw edge.
static inline enum boot_action key_step(boot_key *k,uint32_t now,bool down,
                                        bool waiting,bool locked){
    if(k->raw!=down){k->raw=down;k->edge=now;}
    bool changed=k->down!=down && now-k->edge>=DEBOUNCE_MS;
    if(changed){
        k->down=down;
        if(down)k->pressed=k->edge;
    }
    if(waiting){
        if(locked){ k->armed=k->clicked=false;return ANIMATING; }
        if(!k->raw && !k->down && now-k->edge>=DEBOUNCE_MS){
            if(k->clicked)return EXIT_USB;
            k->armed=true;
        }
        if(changed && k->down && k->armed)k->clicked=true;
        return ANIMATING;
    }
    if((k->down || (changed && !down)) &&
       (down?now:k->edge)-k->pressed>=HOLD_MS)return ENTER_USB;
    if(now>=SPLASH_MS && !down && !k->down)return START_APP;
    return ANIMATING;
}
