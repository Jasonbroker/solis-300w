#pragma once
#include "recovery.h"

/* The USB mode protocol uses the same view IDs as the recovery menu. */
enum view { V_HOME, V_DISK, V_LINK, V_BLOCKED, V_VERIFY };
enum task { IDLE, DRAW, CHANGE_USB, TRY_BOOT };
enum reason { EARLY_HOLD=1, SPLASH_HOLD, NO_BOOT, AUTH_DENIED, STORAGE_FAULT };
enum trial { NO_TEST, ACTIVE, TEST_OK, TEST_BAD };
enum { BACK=3, NOWHERE=-1, TOUCH_INVALID=-2, TOUCH_UP=-1 };
typedef struct {
    recovery_key key;
    uint32_t started,shorts,holds,taps,bad_reads,pb2_edges;
    int16_t px,py;
    int8_t target;
    uint8_t samples,clean,view,reason,probe;
    bool inhibited,watch_pb2,pb2;
} inputs;

void input_init(inputs *s,uint32_t now,bool key,unsigned why);
enum task input_step(inputs *s,uint32_t now,bool key,int contact,int x,int y);
void read_pb2(inputs *s,bool low);
void touch_start(void);
int touch_read(int *x,int *y);
void board_draw(const inputs *s,bool usb);
void menu_run(unsigned why) __attribute__((noreturn));
void menu_usb_start(bool disk);
void menu_usb_stop(void);
bool menu_usb_ready(void);
void menu_snapshot(const inputs *s,uint32_t now,uint32_t reset_flags,bool down);
uint32_t boot_ms(void);
extern uint32_t observed_reset;
