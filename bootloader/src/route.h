#pragma once
#include "input.h"
#include "loader.h"

/* USB mode selector. No mode value exists for boot, erase or slot A. */
enum { FROM_APP_HOME=6, FROM_APP_DISK=7, REMOTE_NONE=255 };
enum route_work { ROUTE_IDLE, ROUTE_BUSY, ROUTE_OK, ROUTE_FAIL };
void k2_enter_menu(unsigned why);
void k2_set_page(unsigned view, bool can_arm);
unsigned k2_take(bool physical_input);
void k2_key_gate(bool deny);
unsigned k2_step(uint32_t now);
bool k2_can_exit(const boot_state *s);
bool k2_link_open(void);
void k2_link_close(void);
bool k2_waiting(void);
