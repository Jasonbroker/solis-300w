#pragma once
#include "disk_source.h"

/* All media work runs on the foreground loop, including SPI write verification.
 * The IRQ only queues an operation or reports a completed USB transfer. */
/* Keep FAT metadata and the original reserved clusters in RAM. */
enum { U_RAM_END=176*1024 };
enum medium_state { U_OFF, U_OPEN, U_EJECT, U_SEALED, U_FAULT };
enum pack_state { U_EMPTY, U_INVALID, U_SIGNED };
#define U_DIGIT '2'
enum { U_BASE=0x08002000u, U_MARK=0x32305545u, U_TAG=0x55b1e902u, U_STAGE=0x08002211u };
enum { U_NOTE=0x20058000u };
extern bool u_primary;
void u_capture(void);
void u_handoff(void);
bool u_open(void);
void u_close(void);
bool u_flush(void);
bool u_read(void *strict,uint32_t off,uint8_t *p,uint32_t n);
bool u_write(uint32_t off,const uint8_t *p,uint32_t n);
uint32_t u_blocks(void);
enum pack_state u_check(disk_source *file);
void u_bus_open(void);
void u_bus_reset(void);
void u_pump(void);
bool u_bus_busy(void);
bool u_can_leave(void);
bool u_media_failed(void);
bool u_media_ejected(void);
bool u_seal(void);
bool u_touched(void);
bool u_disk_enter(void);
unsigned u_disk_finish(void);
bool u_auto_exit(void);
void u_lock(void);
void u_disk_leave(void);
bool u_settled(void);
