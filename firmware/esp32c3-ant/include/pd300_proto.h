#pragma once
#include <stdint.h>
#include <string.h>

// PD300 main-board <-> Bluetooth module protocol (ported from lian.h / phone_packet.h).
// The main APP.BIN only accepts brand 3 (LiAn) over this link, so the ANT bridge
// presents decoded ANT data in this same wire format.
namespace la {
constexpr unsigned size = 42, report = 49, list = 50;
constexpr uint8_t address = 0x2c, command = 0xa1;

inline uint16_t crc(const uint8_t *p, unsigned n) {
  uint16_t c = 0;
  while (n--) {
    c ^= uint16_t(*p++) << 8;
    for (int i = 0; i < 8; i++) c = (c << 1) ^ ((c & 0x8000) ? 0x1021 : 0);
  }
  return c;
}
inline uint16_t be(const uint8_t *p) { return (p[0] << 8) | p[1]; }
inline uint32_t wide(const uint8_t *p) { return (uint32_t(be(p)) << 16) | be(p + 2); }
inline void put(uint8_t *p, uint16_t x) { p[0] = x >> 8; p[1] = x; }
inline void put32(uint8_t *p, uint32_t x) {
  p[0] = x >> 24;
  p[1] = x >> 16;
  p[2] = x >> 8;
  p[3] = x;
}
inline void packet(uint8_t *out, const uint8_t *id, uint8_t state, uint8_t seq, const uint8_t *sample) {
  out[0] = 'L';
  out[1] = 'A';
  out[2] = 1;
  out[3] = state;
  memcpy(out + 4, id, 10);
  out[14] = seq;
  if (state == 3) memcpy(out + 15, sample, 32);
  else memset(out + 15, 0, 32);
  put(out + 47, crc(out, 47));
}
}  // namespace la

namespace pp {
// PD300 -> bridge SP1 packet: 40 bytes (base) or 76 bytes (extended port data).
inline bool valid(const uint8_t *p, unsigned len = 40) {
  if ((len != 40 && len != 76) || p[36] != (len == 76)) return false;
  return p[0] == 'S' && p[1] == 'P' && p[2] == 1 && la::be(p + len - 2) == la::crc(p, len - 2);
}

// Bridge -> phone body, 80 bytes, five MTU-23 notifications.
inline void compose(uint8_t *out, const uint8_t *pd, const uint8_t *bms, uint32_t version) {
  memcpy(out, pd, 38);
  out[4] &= ~0x20;  // only the bridge receiver can assert active balancing
  out[37] = 0;      // reserved in v1; bit7 would mark a LiAn status snapshot
  memset(out + 38, 0, 36);
  if (pd[36] == 1) {
    memcpy(out + 38, pd + 38, 36);
  } else if (bms[3] == 3) {
    out[38] = bms[4];          // brand
    memcpy(out + 39, bms + 11, 3);  // 24-bit display suffix
    memcpy(out + 42, bms + 15, 32); // BMS live sample
  }
  la::put(out + 74, version >> 16);
  la::put(out + 76, version);
  la::put(out + 78, la::crc(out, 78));
}

inline void fragment(uint8_t *out, const uint8_t *data, unsigned i) {
  out[0] = 'S';
  out[1] = 1;
  out[2] = data[3];
  out[3] = i;
  memcpy(out + 4, data + i * 16, 16);
}
}  // namespace pp
