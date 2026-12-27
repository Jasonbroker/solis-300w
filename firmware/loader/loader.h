#pragma once
#include <stdbool.h>
#include <stdint.h>

// All bounds are exclusive. Slot addresses are shared by the resident BL,
// signed apps and the host. BL2_BASE only describes historical installations.
#define BL2_BASE 0x08020000u
#define SLOT_A   0x08040000u
#define SLOT_B   0x08200000u
#define SLOT_LEN 0x0019c000u
#define HEADER   1024u
#define PAGE     4096u
#define FRAME    1024u
_Static_assert(SLOT_A+SLOT_LEN<=SLOT_B && SLOT_B+SLOT_LEN==0x0839c000u,"V7 boundaries");
static inline uint32_t slot_base(unsigned b){return b?SLOT_B:SLOT_A;}

enum phase { STABLE, REQUEST, PENDING, TRIAL, TRANSFER };
typedef struct {
    uint32_t sequence, slot, phase; // slot is the rollback image while transferring or trying an update
} boot_state;

bool state_load(boot_state *state);
bool state_save(boot_state *state, enum phase phase, unsigned slot);
bool developer_request(void);
bool developer_switch(void);
bool developer_storage_ready(void);
bool developer_confirm(void);
extern unsigned app_uid_verify_check(void);

// Interface shared by firmware and NOR emulator. Offsets are relative to
// the indicated slot, never supplied by the host as flash addresses.
const uint8_t *slot_data(unsigned slot);
void slot_guard(unsigned target);
bool slot_write(unsigned slot,uint32_t offset,const uint8_t *frame);
bool image_valid(unsigned slot);
enum { WAITING, RECEIVING, COMMITTED, REJECTED };
enum rx_error { RX_PACKET, RX_HEADER, RX_STORAGE, RX_VERIFY, RX_JOURNAL };
typedef struct {
    boot_state state;
    uint32_t offset, length, status, buffered;
    enum rx_error error;
    bool rewrite; // explicit USB target equals the previous application
    bool first; // restricted standalone provisioning, never selected by USB
    void (*before_verify)(uint32_t length);
} receiver;
bool receive_frame(receiver *r,uint32_t index,const uint8_t *frame);
int choose_image(boot_state *state);
void usb_receive(boot_state state,bool manual,bool first);
#ifdef BL2_FIRST_A
const uint8_t *first_image_id(void);
bool first_available(const boot_state *state);
bool first_storage_empty(void);
#endif
