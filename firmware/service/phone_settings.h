#pragma once
#include "../ch582/phone_control.h"
#include <stdbool.h>
#define PHONE_RECORD 44
void phone_load(const void *record);
void phone_store(void *record);
bool phone_offer(const uint8_t *request,uint8_t *reply);
void phone_settings_gui(void);
void phone_port_poll(unsigned i);
bool phone_editing(unsigned i);
bool phone_bound(void);
bool phone_binding_unsaved(void);
bool phone_pending(unsigned *code);
void phone_accept(void);
void phone_revoke(void);
