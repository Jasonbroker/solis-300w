#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "loader.h"

/* Read-only decoder for the independent loader's frozen 4 MiB volume.
 * The caller owns storage, identity, authorization, ejection and locking. */
enum { DISK_BYTES=0x400000, DISK_BLOCK=512, CLUSTER=4096, DATA_START=8192,
       MAX_CHAIN=(SLOT_LEN+CLUSTER-1)/CLUSTER };
typedef bool (*disk_read_fn)(void *ctx,uint32_t off,uint8_t *bytes,uint32_t len);
typedef struct {
    uint16_t chain[MAX_CHAIN];
    uint32_t length;
    disk_read_fn read;
    void *ctx;
} disk_source;

bool disk_open_b(disk_source *src, disk_read_fn read, void *ctx);
bool disk_frame(const disk_source *src, unsigned index, uint8_t out[FRAME]);
bool staging_bounds(unsigned capacity, unsigned start, unsigned size);
