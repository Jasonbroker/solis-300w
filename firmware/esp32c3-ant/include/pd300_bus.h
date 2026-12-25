#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Raw ESP32-C3 I2C slave for the PD300 main board (address 0x2C).
// The PD300 issues the register byte and the read as one repeated-START
// transaction, so the TX FIFO must be fed from the I2C ISR with clock
// stretching enabled instead of waiting for a FreeRTOS task callback.
typedef struct {
  uint8_t reg;
  uint8_t len;
  uint8_t data[76];
} PdBusMessage;

typedef struct {
  unsigned reads;
  unsigned writes;
  unsigned drops;
  unsigned irqs;
  unsigned rxbytes;
  unsigned fTrans;
  unsigned fRxWm;
  unsigned fStretch;
  unsigned fTxWm;
  unsigned lastCause;
  unsigned rA1;
  unsigned rA2;
  unsigned rA8;
  unsigned rOther;
  unsigned lastOther;
  unsigned r0;
} PdBusCounts;

void pdBusInit(void);
void pdBusPublish(uint8_t reg, const uint8_t *data);
bool pdBusPop(PdBusMessage *m);
PdBusCounts pdBusCounts(void);

#ifdef __cplusplus
}
#endif
