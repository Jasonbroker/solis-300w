#pragma once
#include <stdint.h>
#include <stdbool.h>
#if defined(SOLIS_SERVICES) || (defined(SOLIS_SIM) && defined(SOLIS_DEV_SLOT))
#define BMS_LINK 1
#include "../ch582/profile.h"
typedef struct { uint8_t brand,addr[6],number[3]; } bms_id;
typedef struct { bms_id id; int8_t dbm; } bms_peer;
typedef struct {
    bms_id id;
    uint8_t state,count,seq,cells,soc;
    bms_peer peer[4];
    uint16_t mv,cell[6],temperature,full,aux[2];
    uint32_t left;
    int32_t ma;
} bms_info;
enum { BMS_ABSENT, BMS_SEARCH, BMS_LINKED, BMS_LIVE, BMS_EMPTY, BMS_LIST };
static inline unsigned bt_suffix(bms_id id){
    return ((unsigned)id.number[0]<<16)|(id.number[1]<<8)|id.number[2];
}
#include "../ch582/lian_pages.h"
// Local diagnostics never change the receiver wire protocol.
enum { LA_LINK_LOST=32, LA_BUSY, LA_PROFILE, LA_NO_REPLY, LA_BUS };
uint8_t bt_la_submit(const bms_id *id,uint8_t page,uint8_t word,uint32_t before,uint32_t after,const uint8_t *pin);
bool bt_la_start(const bms_id *id,uint8_t page,uint8_t word,uint32_t before,uint32_t after,const uint8_t *pin);
void bt_la_cancel(void);
bool bt_la_saved(const bms_id *id);
void bt_la_clear(void);
void bt_la_load(const void *record);
void bt_la_store(void *record);
enum { LA_RECORD=32 };
uint8_t bt_la_result(uint8_t *out);
uint8_t *bt_la_debug(unsigned page);
void bt_boot_init(void);
bool bt_mode(void);
void bt_set_mode(bool wireless);
void bt_browse(bool search);
void bt_select(bms_id id);
void bt_leave(void);
void bt_forget(void);
bms_id bt_saved(void);
void bt_poll(void);
void bt_share(bool on);
bool bt_sharing(void);
void bt_copy(bms_info *out);
void bt_remember(void);
#ifdef SOLIS_SIM
bool bt_la_mock(unsigned page,const uint16_t *values,unsigned result);
bool bt_replay(bms_id id,const uint8_t *p,unsigned n);
void bt_fake(const bms_info *s);
#endif
#else
#define BMS_LINK 0
#endif
