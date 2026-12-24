#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint8_t reg, len, data[76];
} Message;
typedef struct { unsigned reads,writes,drops; } Counts;
void bus_init(void);
bool bus_pop(Message *m);
void bus_publish(uint8_t reg,const uint8_t *data);
Counts bus_counts(void);
#ifdef __cplusplus
}
#endif
