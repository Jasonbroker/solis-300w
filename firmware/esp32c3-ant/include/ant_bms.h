#pragma once
#include <stdint.h>
#include <string.h>

// ANT BMS BLE protocol: 0x7E 0xA1 <func> <addr_lo> <addr_hi> <len/value> ... CRC16-Modbus(LE) 0xAA 0x55
namespace ant {

constexpr size_t MAX_FRAME = 265;

inline uint16_t crc16(const uint8_t *d, size_t n) {
  uint16_t c = 0xFFFF;
  while (n--) {
    c ^= *d++;
    for (int i = 0; i < 8; i++) c = (c & 1) ? ((c >> 1) ^ 0xA001) : (c >> 1);
  }
  return c;
}

inline uint16_t u16le(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
inline int16_t i16le(const uint8_t *p) { return (int16_t)u16le(p); }
inline uint32_t u32le(const uint8_t *p) {
  return (uint32_t)u16le(p) | ((uint32_t)u16le(p + 2) << 16);
}

// Build a request frame. Status poll: function=0x01, addr=0x0000, value=0xBE.
// Device info: function=0x02, addr=0x026C, value=0x20.
inline void buildRequest(uint8_t out[10], uint8_t function, uint16_t addr, uint8_t value) {
  out[0] = 0x7E;
  out[1] = 0xA1;
  out[2] = function;
  out[3] = addr & 0xFF;
  out[4] = addr >> 8;
  out[5] = value;
  uint16_t c = crc16(out + 1, 5);
  out[6] = c & 0xFF;
  out[7] = c >> 8;
  out[8] = 0xAA;
  out[9] = 0x55;
}

struct Status {
  bool valid = false;
  uint32_t seq = 0;          // monotonic sequence, incremented per decoded status frame
  uint32_t updated_ms = 0;   // millis() when the frame was decoded
  uint8_t cells = 0;
  uint16_t cell_mv[32] = {};
  uint8_t temp_count = 0;
  int16_t temps_c[8] = {};
  int16_t mos_temp_c = 0;
  int16_t bal_temp_c = 0;
  uint16_t total_mv = 0;     // reported pack voltage in mV
  int32_t current_ma = 0;    // positive = charging, negative = discharging
  uint8_t soc = 0;
  uint8_t soh = 0;
  uint32_t full_uah = 0;
  uint32_t remain_uah = 0;
  uint32_t cycle_ah_milli = 0;
  uint32_t power_w = 0;
  uint8_t charge_mos = 0;
  uint8_t discharge_mos = 0;
  uint8_t balancer = 0;
  uint16_t max_mv = 0, min_mv = 0, delta_mv = 0, avg_mv = 0;
  uint8_t max_idx = 0, min_idx = 0;
  uint32_t prot_bits = 0, prot_bits2 = 0;
  uint32_t warn_bits = 0, warn_bits2 = 0;
};

class Parser {
 public:
  typedef void (*Handler)(void *ctx, uint8_t function, const uint8_t *frame, size_t len);

  void reset() { len_ = 0; total_ = 0; }

  void feed(uint8_t b, Handler h, void *ctx) {
    if (len_ == 0) {
      if (b == 0x7E) buf_[len_++] = b;
      return;
    }
    if (len_ == 1) {
      if (b == 0xA1) {
        buf_[len_++] = b;
      } else if (b == 0x7E) {
        // stay synced on repeated start bytes
      } else {
        len_ = 0;
      }
      return;
    }
    if (len_ >= MAX_FRAME) {
      len_ = 0;
      total_ = 0;
      if (b == 0x7E) buf_[len_++] = b;
      return;
    }
    buf_[len_++] = b;
    if (len_ < 6) return;
    if (total_ == 0) {
      total_ = 10u + buf_[5];
      if (total_ < 10 || total_ > MAX_FRAME) {
        len_ = 0;
        total_ = 0;
        return;
      }
    }
    if (len_ < total_) return;

    size_t n = len_;
    len_ = 0;
    total_ = 0;
    if (buf_[n - 2] != 0xAA || buf_[n - 1] != 0x55) return;
    uint16_t calc = crc16(buf_ + 1, n - 5);
    uint16_t got = ((uint16_t)buf_[n - 3] << 8) | buf_[n - 4];
    if (calc != got) return;
    h(ctx, buf_[2], buf_, n);
  }

 private:
  uint8_t buf_[MAX_FRAME];
  size_t len_ = 0;
  size_t total_ = 0;
};

// Decode function 0x11 status frame (whole frame including header/tail).
inline bool decodeStatus(Status &s, const uint8_t *f, size_t len, uint32_t now_ms) {
  if (len < 34 || f[0] != 0x7E || f[1] != 0xA1 || f[2] != 0x11) return false;
  uint8_t tc = f[8];
  uint8_t cells = f[9];
  if (cells < 1 || cells > 32 || tc > 8) return false;

  size_t cells_end = 34 + (size_t)cells * 2;
  size_t base = cells_end + (size_t)tc * 2;
  // We use fields up to remaining capacity (base+23). Keep clear of CRC/tail.
  if (base + 24 > len - 4) return false;

  s = Status();
  s.cells = cells;
  for (size_t i = 0; i < cells; i++) s.cell_mv[i] = u16le(f + 34 + i * 2);

  s.temp_count = tc;
  for (size_t i = 0; i < tc; i++) s.temps_c[i] = i16le(f + cells_end + i * 2);

  s.mos_temp_c = i16le(f + base + 0);
  s.bal_temp_c = i16le(f + base + 2);

  uint32_t total_mv = (uint32_t)u16le(f + base + 4) * 10u;  // 0.01 V -> mV
  if (total_mv > 65535u) total_mv = 65535u;
  s.total_mv = (uint16_t)total_mv;

  s.current_ma = (int32_t)i16le(f + base + 6) * 100;  // 0.1 A -> mA
  uint16_t soc = u16le(f + base + 8);
  s.soc = soc > 100 ? 100 : (uint8_t)soc;
  uint16_t soh = u16le(f + base + 10);
  s.soh = soh > 100 ? 100 : (uint8_t)soh;

  s.charge_mos = f[base + 12];
  s.discharge_mos = f[base + 13];
  s.balancer = f[base + 14];

  s.full_uah = u32le(f + base + 16);
  s.remain_uah = u32le(f + base + 20);

  if (base + 28 <= len - 4) s.cycle_ah_milli = u32le(f + base + 24);
  if (base + 32 <= len - 4) s.power_w = u32le(f + base + 28);
  if (base + 58 <= len - 4) {
    s.max_mv = u16le(f + base + 40);
    s.max_idx = (uint8_t)u16le(f + base + 42);
    s.min_mv = u16le(f + base + 44);
    s.min_idx = (uint8_t)u16le(f + base + 46);
    s.delta_mv = u16le(f + base + 48);
    s.avg_mv = u16le(f + base + 50);
  }
  s.prot_bits = u32le(f + 10);
  s.prot_bits2 = u32le(f + 14);
  s.warn_bits = u32le(f + 18);
  s.warn_bits2 = u32le(f + 22);

  s.valid = true;
  s.updated_ms = now_ms;
  return true;
}

}  // namespace ant
