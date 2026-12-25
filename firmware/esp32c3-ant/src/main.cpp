// PD300 Solis Bluetooth bridge for ESP32-C3 SuperMini
// Replaces the CH582F bridge: connects an ANT BMS over BLE (central) and
// talks to the PD300 main board over I2C slave at 0x2C. Optionally relays
// live data to the WeChat mini-program (BLE peripheral "Solis-XXXX").
//
// Wiring (PD300 main board -> ESP32-C3 SuperMini):
//   C (SCL) -> GPIO7, D (SDA) -> GPIO6, G -> GND, fan 5V -> 5V
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEClient.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <BLERemoteCharacteristic.h>
#include <BLEAdvertising.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <esp_mac.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <Update.h>
#include "ant_bms.h"
#include "pd300_proto.h"
#include "pd300_bus.h"

// Serial logging is only compiled into the bench/debug environments. In the
// production build USB CDC is never written to, so a missing host (or a host
// that is not reading COM7) can never block the bridge or stretch the I2C bus.
#if defined(BENCH_MODE) || defined(I2C_DEBUG) || defined(BRIDGE_DEBUG)
#define BRIDGE_LOG 1
#define LOGF(...) Serial.printf(__VA_ARGS__)
#define LOGLN(...) Serial.println(__VA_ARGS__)
#else
#define BRIDGE_LOG 0
#define LOGF(...) ((void)0)
#define LOGLN(...) ((void)0)
#endif

static constexpr uint8_t I2C_ADDR = 0x2C;
static constexpr int I2C_SDA = 6;
static constexpr int I2C_SCL = 7;

static constexpr uint32_t LEASE_MS = 2400;
static constexpr uint32_t LIVE_FRESH_MS = 1800;
static constexpr uint32_t PHONE_TIMEOUT_MS = 2600;
static constexpr uint32_t PHONE_PART_MS = 30;
static constexpr uint32_t PHONE_VERSION = 8;
static constexpr uint32_t C3_FW_VERSION = 100;

static const char *SOLIS_SVC_UUID = "50153041-CDF7-4591-A245-F83A32F89212";
static const char *SOLIS_CHR_UUID = "50153042-CDF7-4591-A245-F83A32F89212";
static const char *CLOCK_UUID = "50153044-CDF7-4591-A245-F83A32F89212";
static const char *OTA_CHR_UUID = "50153043-CDF7-4591-A245-F83A32F89212";
static const char *CFG_SVC_UUID = "50153050-CDF7-4591-A245-F83A32F89212";
static const char *CFG_WR_UUID = "50153051-CDF7-4591-A245-F83A32F89212";
static const char *CFG_ST_UUID = "50153052-CDF7-4591-A245-F83A32F89212";

static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE g_parserMux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t g_centralTask = nullptr;

// ---------------------------------------------------------------------------
// Shared state (protect with g_mux)
// ---------------------------------------------------------------------------
struct PeerEntry {
  bool used = false;
  uint8_t id[10] = {};
  BLEAddress addr;
  uint8_t type = 0;
  int8_t rssi = -127;
  char name[24] = {};
};

static bool g_enabled = false;
static uint32_t g_leaseMs = 0;
static uint8_t g_target[10] = {};
static volatile bool g_connected = false;
static uint8_t g_connId[10] = {};
static ant::Status g_ant;
static uint8_t g_antId[10] = {};
static uint32_t g_antSeq = 0;
static PeerEntry g_peers[4];
static uint8_t g_peerCount = 0;

// Phone sharing state
static uint8_t g_pdInbox[76];
static volatile uint8_t g_pdPending = 0;
static uint8_t g_pd[76] = {};
static uint8_t g_pdLen = 40;
static uint32_t g_pdMs = 0;
static uint32_t g_phoneReceivedMs = 0;
static bool g_sharing = false;
static bool g_advActive = false;
static bool g_phoneConnected = false;
static bool g_phoneSubscribed = false;
static bool g_phoneDirty = false;
static uint8_t g_phonePart = 5;
static uint16_t g_phoneConn = 0xFFFF;
static uint8_t g_phoneBody[80];

// I2C shared responses
static bool g_settingsPending = false;
static uint8_t g_settingReply[50] = {};

// ESP32-C3 BLE OTA state (raw .bin, no signing; personal use)
struct OtaCtx {
  uint8_t state = 0;  // 0 idle, 1 receiving, 2 reboot, 3 error, 4 trial
  uint8_t reason = 0;
  uint32_t total = 0;
  uint32_t offset = 0;
  uint32_t expectedCrc = 0;
  uint32_t crc = 0xFFFFFFFFu;
  uint32_t lastMs = 0;
};
static OtaCtx g_ota;

// WiFi / cloud configuration (stored in NVS by BLE provisioning)
struct CloudCfg {
  String ssid;
  String pass;
  String url;
  String key;
};
static CloudCfg g_cfg;
static String g_cfgTmp[4];
static SemaphoreHandle_t g_cfgMux = nullptr;
static volatile bool g_wifiReconfig = false;
static volatile uint8_t g_cfgAck = 0;
static volatile uint8_t g_wifiStatus = 0;  // 0 no cfg, 1 connecting, 2 connected
static volatile uint8_t g_cloudStatus = 0; // 0 no url, 1 ok, 2 error
static volatile uint32_t g_uploadOk = 0, g_uploadErr = 0;
static volatile uint16_t g_lastHttpCode = 0;
static volatile uint8_t g_ip[4] = {};
static volatile int8_t g_rssi = 0;
static Preferences g_prefs;

static bool otaBusy() { return g_ota.state == 1 || g_ota.state == 2; }

static uint32_t crc32Update(uint32_t crc, const uint8_t *p, size_t n) {
  while (n--) {
    crc ^= *p++;
    for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return crc;
}
static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put32le(uint8_t *p, uint32_t x) {
  p[0] = (uint8_t)x; p[1] = (uint8_t)(x >> 8); p[2] = (uint8_t)(x >> 16); p[3] = (uint8_t)(x >> 24);
}

#ifdef BRIDGE_DEBUG
static volatile uint32_t g_dbgSelections = 0;
#endif

static ant::Parser g_parser;
static BLEServer *g_server = nullptr;
static BLECharacteristic *g_streamChar = nullptr;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
#if BRIDGE_LOG
static void hexDump(const char *tag, const uint8_t *p, size_t n) {
  Serial.printf("[%s]", tag);
  for (size_t i = 0; i < n; i++) Serial.printf(" %02X", p[i]);
  Serial.println();
}
#endif

static bool lookupPeer(const uint8_t id[10], PeerEntry *out) {
  bool found = false;
  portENTER_CRITICAL(&g_mux);
  for (uint8_t i = 0; i < g_peerCount; i++) {
    if (g_peers[i].used && memcmp(g_peers[i].id, id, 10) == 0) {
      if (out) *out = g_peers[i];
      found = true;
      break;
    }
  }
  portEXIT_CRITICAL(&g_mux);
  return found;
}

// Convert ANT status into the 32-byte sample blob expected by the PD300
// LiAn-compatible report frame.
static bool makeSample(const ant::Status &a, uint8_t sample[32]) {
  if (!a.valid || a.cells < 2 || a.cells > 6) return false;
  memset(sample, 0, 32);

  uint32_t sum = 0;
  for (uint8_t i = 0; i < a.cells; i++) {
    uint16_t mv = a.cell_mv[i];
    if (mv == 0 || mv > 5500) return false;
    sum += mv;
  }
  uint32_t mv = a.total_mv;
  if (mv == 0 || (sum > mv ? sum - mv : mv - sum) > 300) mv = sum;
  if (mv > 65535) mv = 65535;

  int32_t ma = a.current_ma;
  if (ma > 500000) ma = 500000;
  if (ma < -500000) ma = -500000;

  uint32_t left = a.remain_uah / 1000u;
  if (left > 1000000u) left = 1000000u;
  uint32_t full10 = a.full_uah / 10000u;
  if (full10 > 65535u) full10 = 65535u;

  int16_t tc = a.temp_count > 0 ? a.temps_c[0] : a.mos_temp_c;
  int32_t temp_dk = (int32_t)tc * 10 + 2732;
  if (temp_dk < 0) temp_dk = 0;
  if (temp_dk > 65535) temp_dk = 65535;
  int32_t mos_dk = (int32_t)a.mos_temp_c * 10 + 2732;
  if (mos_dk < 0) mos_dk = 0;
  if (mos_dk > 65535) mos_dk = 65535;
  int32_t bal_dk = (int32_t)a.bal_temp_c * 10 + 2732;
  if (bal_dk < 0) bal_dk = 0;
  if (bal_dk > 65535) bal_dk = 65535;

  sample[0] = a.cells;
  sample[1] = a.soc;
  la::put(sample + 2, (uint16_t)mv);
  la::put32(sample + 4, (uint32_t)ma);
  la::put32(sample + 8, left);
  la::put(sample + 12, (uint16_t)full10);
  la::put(sample + 14, (uint16_t)temp_dk);
  for (uint8_t i = 0; i < a.cells; i++) la::put(sample + 16 + i * 2, a.cell_mv[i]);
  la::put(sample + 28, (uint16_t)mos_dk);
  la::put(sample + 30, (uint16_t)bal_dk);
  return true;
}

static void buildBmsFrame(uint8_t out[49]) {
  uint8_t id[10];
  uint8_t sample[32];
  uint8_t state = 1;
  uint8_t seq = 0;

  bool hasSample = false;
  uint32_t now = millis();

  portENTER_CRITICAL(&g_mux);
  memcpy(id, g_target, 10);
  seq = (uint8_t)(g_antSeq & 0xFF);
  bool enabled = g_enabled;
  bool connected = g_connected;
  bool idMatch = connected && memcmp(g_connId, g_target, 10) == 0 && memcmp(g_antId, g_target, 10) == 0;
  bool fresh = g_ant.valid && (now - g_ant.updated_ms) <= LIVE_FRESH_MS;
  if (enabled && idMatch && fresh) {
    hasSample = makeSample(g_ant, sample);
  }
  portEXIT_CRITICAL(&g_mux);

  if (!enabled) {
    state = 1;
  } else if (connected && memcmp(g_connId, g_target, 10) == 0) {
    state = hasSample ? 3 : 2;
  } else {
    state = 1;
  }
  la::packet(out, id, state, seq, sample);
}

static void buildScanResults(uint8_t out[50]) {
  memset(out, 0, sizeof(uint8_t) * 50);
  out[0] = 'L';
  out[1] = 'S';
  out[2] = 1;
  portENTER_CRITICAL(&g_mux);
  uint8_t count = 0;
  for (uint8_t i = 0; i < g_peerCount && count < 4; i++) {
    if (!g_peers[i].used) continue;
    memcpy(out + 4 + 11 * count, g_peers[i].id, 10);
    out[14 + 11 * count] = (uint8_t)g_peers[i].rssi;
    count++;
  }
  out[3] = count;
  portEXIT_CRITICAL(&g_mux);
  la::put(out + 48, la::crc(out, 48));
}

// Build the 80-byte Solis v1 panel snapshot from the latest PD300 0xA6 frame
// plus the current BMS sample. Works whether or not PD300's "手机查看" switch is
// on, so the mini-program can always display panel data and WiFi can upload it.
static bool buildPanelBody(uint8_t out[80]) {
  uint8_t pd[76];
  uint8_t len = 0;
  portENTER_CRITICAL(&g_mux);
  len = g_pdLen;
  if (len >= 40 && len <= 76) memcpy(pd, g_pd, len);
  portEXIT_CRITICAL(&g_mux);
  if (len < 40 || !pp::valid(pd, len)) return false;
  uint8_t frame[49];
  buildBmsFrame(frame);
  pp::compose(out, pd, frame, PHONE_VERSION);
  out[4] |= 1;  // mark stream valid even when PD300 sharing toggle is off
  return true;
}

// ---------------------------------------------------------------------------
// I2C slave (PD300 main board)
// ---------------------------------------------------------------------------
static void handleSelect(const uint8_t *c) {
  if (la::be(c + 10) != la::crc(c, 10)) return;
#ifdef BRIDGE_DEBUG
  g_dbgSelections++;
#endif
  if (c[0] != 0 && c[0] != 3) return;  // only browse(0) or our LiAn-format ANT(3)
  bool changed = false;
  portENTER_CRITICAL(&g_mux);
  if (memcmp(g_target, c, 10) != 0) {
    memcpy(g_target, c, 10);
    changed = true;
  }
  g_enabled = true;
  g_leaseMs = millis();
  portEXIT_CRITICAL(&g_mux);
  if (changed) {
    LOGF("[I2C] select brand=%u suffix=%u\n", (unsigned)c[0],
         (unsigned)(((uint32_t)c[7] << 16) | ((uint32_t)c[8] << 8) | c[9]));
  }
}

static void handleSettings(const uint8_t *c, size_t len) {
  // ANT BMS has no LiAn register block: reply LA_UNSUPPORTED (7) with a
  // matching 15-byte command echo so the PD300 UI fails gracefully.
  if (len < 15) return;
  uint8_t reply[50] = {};
  memcpy(reply, c, 15);
  reply[15] = 7;  // LA_UNSUPPORTED
  la::put(reply + 48, la::crc(reply, 48));
  portENTER_CRITICAL(&g_mux);
  memcpy(g_settingReply, reply, 50);
  g_settingsPending = true;
  portEXIT_CRITICAL(&g_mux);
}

// Drain PD300 writes and refresh the frames the ISR serves on reads.
// Called from loop(); the ISR reads the published copies directly.
static void pollPd300Bus() {
  PdBusMessage m;
  while (pdBusPop(&m)) {
    if (m.reg == 0xA3 && m.len == 12) {
      handleSelect(m.data);
    } else if (m.reg == 0xA6 && (m.len == 40 || m.len == 76)) {
      portENTER_CRITICAL(&g_mux);
      memcpy(g_pdInbox, m.data, m.len);
      g_pdPending = m.len;
      portEXIT_CRITICAL(&g_mux);
    } else if (m.reg == 0xA7 && m.len == 30) {
      handleSettings(m.data, m.len);
    }
  }

  uint8_t frame[49];
  buildBmsFrame(frame);
  pdBusPublish(0xA1, frame);
#ifdef BRIDGE_DEBUG
  {
    static bool frameDumped = false;
    if (!frameDumped && frame[3] == 3) {
      frameDumped = true;
      hexDump("A1FRAME", frame, 49);
    }
  }
#endif

  uint8_t list[50];
  buildScanResults(list);
  pdBusPublish(0xA2, list);
#ifdef BRIDGE_DEBUG
  {
    static bool scanDumped = false;
    if (!scanDumped && list[3] > 0) {
      scanDumped = true;
      hexDump("A2FRAME", list, 50);
    }
  }
#endif

  bool serveSettings;
  uint8_t reply[50];
  portENTER_CRITICAL(&g_mux);
  serveSettings = g_settingsPending;
  g_settingsPending = false;
  if (serveSettings) memcpy(reply, g_settingReply, 50);
  portEXIT_CRITICAL(&g_mux);
  if (serveSettings) pdBusPublish(0xA8, reply);
}

// ---------------------------------------------------------------------------
// ANT BMS central side
// ---------------------------------------------------------------------------
#ifdef BENCH_MODE
static volatile bool g_dbgBadPending = false;
static uint8_t g_dbgBadRaw[64];
static size_t g_dbgBadLen = 0;
#endif

static void onAntFrame(void *, uint8_t function, const uint8_t *frame, size_t len) {
  if (function == 0x11) {
    ant::Status s;
    if (!ant::decodeStatus(s, frame, len, millis())) {
#ifdef BENCH_MODE
      static int bad = 0;
      if (bad++ < 3 && !g_dbgBadPending) {
        g_dbgBadLen = len < sizeof(g_dbgBadRaw) ? len : sizeof(g_dbgBadRaw);
        memcpy(g_dbgBadRaw, frame, g_dbgBadLen);
        g_dbgBadPending = true;
      }
#endif
      return;
    }
    portENTER_CRITICAL(&g_mux);
    g_ant = s;
    g_ant.seq = ++g_antSeq;
    memcpy(g_antId, g_connId, 10);
    portEXIT_CRITICAL(&g_mux);
  } else if (function == 0x12) {
    // Device info received; not needed for telemetry.
  }
}

static void antNotify(BLERemoteCharacteristic *, uint8_t *data, size_t len, bool) {
  portENTER_CRITICAL(&g_parserMux);
  for (size_t i = 0; i < len; i++) g_parser.feed(data[i], onAntFrame, nullptr);
  portEXIT_CRITICAL(&g_parserMux);
}

static bool isAntDevice(BLEAdvertisedDevice &dev) {
  if (dev.haveName()) {
    String name = dev.getName();
    String up = name;
    up.toUpperCase();
    if (up.indexOf("ANT") >= 0) return true;
  }
  if (dev.haveServiceUUID()) {
    if (dev.isAdvertisingService(BLEUUID((uint16_t)0xFFE0))) return true;
  }
  return false;
}

static void handleAdvertisement(BLEAdvertisedDevice &dev) {
#ifdef BENCH_MODE
  {
    static uint8_t seen[16][6] = {};
    static uint8_t seenN = 0;
    static uint32_t seenAt[16] = {};
    uint8_t ra[6];
    memcpy(ra, dev.getAddress().getNative(), 6);
    int idx = -1;
    for (uint8_t i = 0; i < seenN; i++) {
      if (memcmp(seen[i], ra, 6) == 0) { idx = i; break; }
    }
    if (idx < 0 && seenN < 16) {
      idx = seenN++;
      memcpy(seen[idx], ra, 6);
    }
    if (idx >= 0 && (seenAt[idx] == 0 || millis() - seenAt[idx] > 5000)) {
      seenAt[idx] = millis();
      String nm = dev.haveName() ? dev.getName() : String("");
      LOGF("[ADV] name='%s' addr=%s rssi=%d svc=%d ant=%d\n", nm.c_str(),
           dev.getAddress().toString().c_str(), (int)dev.getRSSI(),
           dev.haveServiceUUID() ? 1 : 0, isAntDevice(dev) ? 1 : 0);
    }
  }
#endif
  if (!isAntDevice(dev)) return;

  BLEAddress addr = dev.getAddress();
  uint8_t raw[6];
  memcpy(raw, addr.getNative(), 6);
  uint8_t type = addr.getType();
  int8_t rssi = dev.getRSSI();

  // Stable 5-digit suffix derived from the BLE address (last 3 bytes).
  uint32_t num = (((uint32_t)raw[3] << 16) | ((uint32_t)raw[4] << 8) | raw[5]) % 100000u;
  uint8_t id[10] = {};
  id[0] = 3;  // PD300 APP.BIN only accepts brand 3 over this link
  memcpy(id + 1, raw, 6);
  id[7] = (uint8_t)(num >> 16);
  id[8] = (uint8_t)(num >> 8);
  id[9] = (uint8_t)num;

  String nm = dev.haveName() ? dev.getName() : String("");

  portENTER_CRITICAL(&g_mux);
  int found = -1;
  for (uint8_t i = 0; i < g_peerCount; i++) {
    if (g_peers[i].used && memcmp(g_peers[i].id, id, 10) == 0) {
      found = i;
      break;
    }
  }
  if (found < 0 && g_peerCount < 4) {
    found = g_peerCount++;
    g_peers[found] = PeerEntry();
    g_peers[found].used = true;
    memcpy(g_peers[found].id, id, 10);
  }
  if (found >= 0) {
    g_peers[found].addr = addr;
    g_peers[found].type = type;
    g_peers[found].rssi = rssi;
    if (nm.length()) {
      snprintf(g_peers[found].name, sizeof(g_peers[found].name), "%s", nm.c_str());
    }
  }
  portEXIT_CRITICAL(&g_mux);

  if (found >= 0 && nm.length()) {
    static uint32_t lastLog = 0;
    if (millis() - lastLog > 1000) {
      lastLog = millis();
      LOGF("[SCAN] %s (%s) rssi=%d id=%05u\n", nm.c_str(),
           addr.toString().c_str(), (int)rssi, (unsigned)num);
    }
  }
}

class ScanCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice dev) override {
    handleAdvertisement(dev);
  }
};
static ScanCallbacks g_scanCb;

class AntClientCallbacks : public BLEClientCallbacks {
  void onConnect(BLEClient *) override {}
  void onDisconnect(BLEClient *) override {
    portENTER_CRITICAL(&g_mux);
    g_connected = false;
    portEXIT_CRITICAL(&g_mux);
    portENTER_CRITICAL(&g_parserMux);
    g_parser.reset();
    portEXIT_CRITICAL(&g_parserMux);
    LOGLN("[ANT] disconnected");
  }
};
static AntClientCallbacks g_clientCb;

static void centralTask(void *) {
  BLEClient *client = BLEDevice::createClient();
  client->setClientCallbacks(&g_clientCb);

  BLEScan *scan = BLEDevice::getScan();
  scan->setAdvertisedDeviceCallbacks(&g_scanCb, true, true);
  scan->setActiveScan(true);
  scan->setInterval(100);
  scan->setWindow(80);

  bool connected = false;
  BLERemoteCharacteristic *chr = nullptr;
  uint8_t connId[10] = {};
  uint32_t lastPoll = 0;

  while (true) {
    bool enabled;
    uint8_t target[10];
    portENTER_CRITICAL(&g_mux);
    enabled = g_enabled;
    memcpy(target, g_target, 10);
    portEXIT_CRITICAL(&g_mux);

    if (!enabled) {
      if (connected || client->isConnected()) {
        client->disconnect();
      }
      if (connected) {
        connected = false;
        chr = nullptr;
        portENTER_CRITICAL(&g_mux);
        g_connected = false;
        portEXIT_CRITICAL(&g_mux);
      }
      portENTER_CRITICAL(&g_mux);
      if (g_peerCount) {
        g_peerCount = 0;
        for (auto &p : g_peers) p = PeerEntry();
      }
      portEXIT_CRITICAL(&g_mux);
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    if (connected) {
      if (!client->isConnected()) {
        connected = false;
        chr = nullptr;
        portENTER_CRITICAL(&g_mux);
        g_connected = false;
        portEXIT_CRITICAL(&g_mux);
        vTaskDelay(pdMS_TO_TICKS(50));
        continue;
      }
      if (target[0] != 3 || memcmp(target, connId, 10) != 0) {
        client->disconnect();
        connected = false;
        chr = nullptr;
        portENTER_CRITICAL(&g_mux);
        g_connected = false;
        portEXIT_CRITICAL(&g_mux);
        continue;
      }
      uint32_t now = millis();
      if (lastPoll == 0 || now - lastPoll >= 400) {
        uint8_t req[10];
        ant::buildRequest(req, 0x01, 0x0000, 0xBE);
        chr->writeValue(req, 10, false);
        lastPoll = now;
      }
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }

    if (target[0] == 0) {
      // Browsing: keep refreshing the scan list for the PD300 UI.
      scan->start(1, false);
      scan->clearResults();
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    if (target[0] != 3) {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    PeerEntry pe;
    bool found = lookupPeer(target, &pe);
    if (!found) {
      scan->start(1, false);
      scan->clearResults();
      found = lookupPeer(target, &pe);
    }

    // Re-check lease/target after the blocking scan.
    portENTER_CRITICAL(&g_mux);
    enabled = g_enabled;
    memcpy(target, g_target, 10);
    portEXIT_CRITICAL(&g_mux);
    if (!enabled || target[0] != 3) continue;

    if (!found || memcmp(pe.id, target, 10) != 0) {
      vTaskDelay(pdMS_TO_TICKS(60));
      continue;
    }

    LOGF("[ANT] connecting %s\n", pe.addr.toString().c_str());
    if (!client->connect(pe.addr, pe.type, 4000)) {
      LOGLN("[ANT] connect failed");
      vTaskDelay(pdMS_TO_TICKS(300));
      continue;
    }

    BLERemoteService *svc = client->getService(BLEUUID((uint16_t)0xFFE0));
    BLERemoteCharacteristic *ch = nullptr;
    if (svc) ch = svc->getCharacteristic(BLEUUID((uint16_t)0xFFE1));
    if (!ch || !ch->canNotify()) {
      LOGLN("[ANT] service/characteristic missing");
      client->disconnect();
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }

    portENTER_CRITICAL(&g_parserMux);
    g_parser.reset();
    portEXIT_CRITICAL(&g_parserMux);

    portENTER_CRITICAL(&g_mux);
    memcpy(connId, target, 10);
    memcpy(g_connId, target, 10);
    g_ant.valid = false;
    g_ant.updated_ms = 0;
    g_connected = true;
    portEXIT_CRITICAL(&g_mux);

    ch->registerForNotify(antNotify, true);
    chr = ch;
    connected = true;
    lastPoll = 0;

    uint8_t di[10];
    ant::buildRequest(di, 0x02, 0x026C, 0x20);
    ch->writeValue(di, 10, false);
    LOGLN("[ANT] connected, subscribed");
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// ---------------------------------------------------------------------------
// Phone sharing peripheral side
// ---------------------------------------------------------------------------
class SolisServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *pServer) override {
    portENTER_CRITICAL(&g_mux);
    g_phoneConnected = true;
    g_advActive = false;
    portEXIT_CRITICAL(&g_mux);
    LOGLN("[PHONE] connected");
  }
  void onDisconnect(BLEServer *pServer) override {
    if (g_ota.state == 1) {
      Update.abort();
      g_ota.state = 0;
      g_ota.reason = 0;
      g_ota.offset = 0;
      g_ota.total = 0;
    }
    portENTER_CRITICAL(&g_mux);
    g_phoneConnected = false;
    g_phoneSubscribed = false;
    g_advActive = false;
    g_phonePart = 5;
    g_phoneConn = 0xFFFF;
    portEXIT_CRITICAL(&g_mux);
    LOGLN("[PHONE] disconnected");
  }
#if defined(CONFIG_NIMBLE_ENABLED)
  void onConnect(BLEServer *pServer, ble_gap_conn_desc *desc) override {
    portENTER_CRITICAL(&g_mux);
    g_phoneConn = desc ? desc->conn_handle : 0xFFFF;
    portEXIT_CRITICAL(&g_mux);
  }
#endif
};
static SolisServerCallbacks g_serverCb;

class SolisCharCallbacks : public BLECharacteristicCallbacks {
#if defined(CONFIG_NIMBLE_ENABLED)
  void onSubscribe(BLECharacteristic *, ble_gap_conn_desc *, uint16_t subValue) override {
    portENTER_CRITICAL(&g_mux);
    g_phoneSubscribed = (subValue & 0x0001) != 0;
    g_phonePart = 5;
    g_phoneDirty = true;
    portEXIT_CRITICAL(&g_mux);
    LOGF("[PHONE] notify %s\n", g_phoneSubscribed ? "on" : "off");
  }
#endif
  void onStatus(BLECharacteristic *, Status s, uint32_t) override {
    if (s == SUCCESS_NOTIFY || s == SUCCESS_INDICATE) {
      portENTER_CRITICAL(&g_mux);
      g_phoneSubscribed = true;
      portEXIT_CRITICAL(&g_mux);
    } else if (s == ERROR_NOTIFY_DISABLED || s == ERROR_NO_SUBSCRIBER || s == ERROR_NO_CLIENT) {
      portENTER_CRITICAL(&g_mux);
      g_phoneSubscribed = false;
      portEXIT_CRITICAL(&g_mux);
    }
  }
};
static SolisCharCallbacks g_charCb;

// Phone time sync attribute: accepted and ignored (PD300 clock not bridged).
class ClockCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {}
};
static ClockCallbacks g_clockCb;

// --- BLE OTA character (service 0x3041, char 0x3043) ------------------------
class OtaCallbacks : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic *c) override {
    uint8_t out[16] = {};
    out[0] = 'C';
    out[1] = '3';
    out[2] = 1;
    out[3] = g_ota.state;
    out[4] = g_ota.reason;
    out[5] = (g_phoneConnected && g_ota.state != 2) ? 1 : 0;
    out[6] = 0;
    out[7] = 0;
    put32le(out + 8, C3_FW_VERSION);
    put32le(out + 12, g_ota.offset);
    c->setValue(out, sizeof(out));
  }

  void onWrite(BLECharacteristic *c) override {
    String v = c->getValue();
    if (v.length() < 4) return;
    const uint8_t *p = (const uint8_t *)v.c_str();
    uint32_t pos = le32(p);
    const uint8_t *payload = p + 4;
    size_t n = v.length() - 4;

    if (pos == 0xFFFFFFFFu && n == 0) {  // abort
      if (g_ota.state == 1) Update.abort();
      g_ota.state = 0;
      g_ota.reason = 0;
      g_ota.offset = 0;
      g_ota.total = 0;
      return;
    }
    if (pos == 0xFFFFFFFEu && n == 0) {  // finish
      if (g_ota.state != 1) return;
      if (g_ota.offset != g_ota.total || (g_ota.crc ^ 0xFFFFFFFFu) != g_ota.expectedCrc) {
        Update.abort();
        g_ota.state = 3;
        g_ota.reason = 5;
        return;
      }
      if (!Update.end(true)) {
        g_ota.state = 3;
        g_ota.reason = 6;
        return;
      }
      g_ota.state = 2;  // reboot pending
      g_ota.reason = 0;
      g_ota.lastMs = millis();
      return;
    }
    if (pos == 0xFFFFFFFDu) {  // start: payload = size u32 LE, crc32 u32 LE
      if (n < 8) return;
      uint32_t total = le32(payload);
      uint32_t expected = le32(payload + 4);
      if (g_ota.state == 1) Update.abort();
      g_ota.state = 0;
      g_ota.reason = 0;
      g_ota.total = 0;
      g_ota.offset = 0;
      if (total < 0x800 || total > 0x1E0000u) {
        g_ota.state = 3;
        g_ota.reason = 3;
        return;
      }
      if (!Update.begin(total, U_FLASH)) {
        g_ota.state = 3;
        g_ota.reason = 4;
        return;
      }
      g_ota.state = 1;
      g_ota.total = total;
      g_ota.offset = 0;
      g_ota.expectedCrc = expected;
      g_ota.crc = 0xFFFFFFFFu;
      g_ota.lastMs = millis();
      return;
    }
    // Data: exact offset, sequential
    if (g_ota.state != 1 || n == 0 || pos != g_ota.offset || pos + n > g_ota.total) return;
    if (Update.write(const_cast<uint8_t *>(payload), n) != n) {
      Update.abort();
      g_ota.state = 3;
      g_ota.reason = 4;
      return;
    }
    g_ota.crc = crc32Update(g_ota.crc, payload, n);
    g_ota.offset += (uint32_t)n;
    g_ota.lastMs = millis();
  }
};
static OtaCallbacks g_otaCb;

// --- WiFi / cloud provisioning service (0x3050) -----------------------------
class CfgWriteCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String v = c->getValue();
    if (v.length() < 2) return;
    const uint8_t *p = (const uint8_t *)v.c_str();
    uint8_t type = p[0];
    uint8_t seq = p[1];
    const char *data = (const char *)(p + 2);
    size_t n = v.length() - 2;
    static String cur;
    static uint8_t expectSeq = 0;

    if (type >= 1 && type <= 4) {
      uint8_t idx = seq & 0x7F;
      if (idx == 0) {
        cur = "";
        expectSeq = 0;
      }
      if (idx != expectSeq) return;
      for (size_t i = 0; i < n && cur.length() < 220; i++) cur += data[i];
      expectSeq = idx + 1;
      if (seq & 0x80) {
        String *slot = nullptr;
        if (type == 1) slot = &g_cfgTmp[0];
        else if (type == 2) slot = &g_cfgTmp[1];
        else if (type == 3) slot = &g_cfgTmp[2];
        else slot = &g_cfgTmp[3];
        *slot = cur;
        g_cfgAck |= (uint8_t)(1u << (type - 1));
        expectSeq = 0;
      }
    } else if (type == 5 && (seq & 0x7F) == 0) {  // commit pending values
      if (g_cfgMux) xSemaphoreTake(g_cfgMux, portMAX_DELAY);
      g_cfg.ssid = g_cfgTmp[0];
      g_cfg.pass = g_cfgTmp[1];
      g_cfg.url = g_cfgTmp[2];
      g_cfg.key = g_cfgTmp[3];
      if (g_cfg.key.length() == 0) g_cfg.key = "pd300-ant-c3";
      g_prefs.putString("ssid", g_cfg.ssid);
      g_prefs.putString("pass", g_cfg.pass);
      g_prefs.putString("url", g_cfg.url);
      g_prefs.putString("key", g_cfg.key);
      if (g_cfgMux) xSemaphoreGive(g_cfgMux);
      g_wifiReconfig = true;
      g_cfgAck = 0xF0;
    } else if (type == 6 && (seq & 0x7F) == 0) {  // clear WiFi/cloud
      if (g_cfgMux) xSemaphoreTake(g_cfgMux, portMAX_DELAY);
      g_cfg = CloudCfg();
      g_prefs.remove("ssid");
      g_prefs.remove("pass");
      g_prefs.remove("url");
      g_prefs.remove("key");
      if (g_cfgMux) xSemaphoreGive(g_cfgMux);
      g_wifiReconfig = true;
      g_cfgAck = 0xF1;
    }
  }
};
static CfgWriteCallbacks g_cfgWriteCb;

class CfgStatusCallbacks : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic *c) override {
    uint8_t out[32] = {};
    out[0] = 1;
    out[1] = g_wifiStatus;
    out[2] = g_cfgAck;
    out[3] = g_cloudStatus;
    out[4] = g_ip[0];
    out[5] = g_ip[1];
    out[6] = g_ip[2];
    out[7] = g_ip[3];
    out[8] = (uint8_t)g_rssi;
    uint16_t hc = g_lastHttpCode;
    out[9] = (uint8_t)(hc > 255 ? 255 : hc);
    put32le(out + 10, g_uploadOk);
    put32le(out + 14, g_uploadErr);
    put32le(out + 18, C3_FW_VERSION);
    out[22] = g_ota.state;
    c->setValue(out, sizeof(out));
  }
};
static CfgStatusCallbacks g_cfgStatusCb;

static char g_devName[11] = "Solis-0000";

static void setupBle() {
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_BT);
  snprintf(g_devName, sizeof(g_devName), "Solis-%02X%02X", mac[4], mac[5]);

  BLEDevice::init(g_devName);
  g_server = BLEDevice::createServer();
  g_server->setCallbacks(&g_serverCb);

  BLEService *service = g_server->createService(BLEUUID(SOLIS_SVC_UUID));
  g_streamChar = service->createCharacteristic(
      BLEUUID(SOLIS_CHR_UUID), BLECharacteristic::PROPERTY_NOTIFY);
  g_streamChar->setCallbacks(&g_charCb);

  BLECharacteristic *otaChar = service->createCharacteristic(
      BLEUUID(OTA_CHR_UUID),
      BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE |
          BLECharacteristic::PROPERTY_WRITE_NR);
  otaChar->setCallbacks(&g_otaCb);

  BLECharacteristic *clockChar = service->createCharacteristic(
      BLEUUID(CLOCK_UUID), BLECharacteristic::PROPERTY_WRITE);
  clockChar->setCallbacks(&g_clockCb);
  service->start();

  BLEService *cfgService = g_server->createService(BLEUUID(CFG_SVC_UUID));
  BLECharacteristic *cfgWr = cfgService->createCharacteristic(
      BLEUUID(CFG_WR_UUID),
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  cfgWr->setCallbacks(&g_cfgWriteCb);
  BLECharacteristic *cfgSt = cfgService->createCharacteristic(
      BLEUUID(CFG_ST_UUID), BLECharacteristic::PROPERTY_READ);
  cfgSt->setCallbacks(&g_cfgStatusCb);
  cfgService->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  BLEAdvertisementData advData;
  advData.setFlags(0x06);
  advData.setCompleteServices(BLEUUID(SOLIS_SVC_UUID));
  adv->setAdvertisementData(advData);

  BLEAdvertisementData scanData;
  scanData.setName(g_devName);
  adv->setScanResponseData(scanData);
  adv->setScanResponse(true);
  adv->setMinInterval(80);
  adv->setMaxInterval(112);
}

static void phoneTick(uint32_t now) {
  // Drain the inbox written by the I2C slave task.
  uint8_t copy[76];
  unsigned len = 0;
  portENTER_CRITICAL(&g_mux);
  if (g_pdPending) {
    len = g_pdPending;
    memcpy(copy, g_pdInbox, len);
    g_pdPending = 0;
  }
  portEXIT_CRITICAL(&g_mux);

  if (len) {
    bool accepted = false;
    bool sharingNow = false;
    portENTER_CRITICAL(&g_mux);
    bool valid = pp::valid(copy, len);
    bool accept = valid && ((uint8_t)len != g_pdLen || memcmp(g_pd, copy, len) != 0 ||
                            ((copy[4] & 1) && copy[3] != g_pd[3]));
    if (accept) {
      g_sharing = (copy[4] & 1) != 0;
      g_phoneReceivedMs = now;
      g_pdMs = now;
      g_phoneDirty = true;
      g_phonePart = 5;
      memcpy(g_pd, copy, len);
      g_pdLen = (uint8_t)len;
      accepted = true;
      sharingNow = g_sharing;
    }
    portEXIT_CRITICAL(&g_mux);
    if (accepted) LOGF("[PHONE] pd len=%u sharing=%u\n", len, sharingNow ? 1u : 0u);
  }

  bool sharing = g_sharing;
  if (now - g_phoneReceivedMs > PHONE_TIMEOUT_MS) {
    sharing = false;
    portENTER_CRITICAL(&g_mux);
    g_sharing = false;
    portEXIT_CRITICAL(&g_mux);
  }
  (void)sharing;

  bool phoneConnected, subscribed, advActive;
  portENTER_CRITICAL(&g_mux);
  phoneConnected = g_phoneConnected;
  subscribed = g_phoneSubscribed;
  advActive = g_advActive;
  portEXIT_CRITICAL(&g_mux);

  // Always advertise when no phone is connected so panel viewing, WiFi
  // provisioning and BLE OTA work independently of PD300's sharing switch.
  bool wantAdv = !phoneConnected;
  if (wantAdv != advActive) {
    if (wantAdv) BLEDevice::startAdvertising();
    else BLEDevice::stopAdvertising();
    portENTER_CRITICAL(&g_mux);
    g_advActive = wantAdv;
    portEXIT_CRITICAL(&g_mux);
  }

  if (!phoneConnected || !subscribed || otaBusy()) return;

  static uint32_t lastPartMs = 0;
  if (now - lastPartMs < PHONE_PART_MS) return;

  bool dirty;
  uint8_t part;
  portENTER_CRITICAL(&g_mux);
  dirty = g_phoneDirty;
  part = g_phonePart;
  portEXIT_CRITICAL(&g_mux);

  if (part == 5 && dirty) {
    if (!buildPanelBody(g_phoneBody)) {
      portENTER_CRITICAL(&g_mux);
      g_phoneDirty = false;
      portEXIT_CRITICAL(&g_mux);
      return;
    }
    portENTER_CRITICAL(&g_mux);
    g_phonePart = 0;
    g_phoneDirty = false;
    portEXIT_CRITICAL(&g_mux);
    part = 0;
  }
  if (part >= 5) return;

  uint8_t frag[20];
  pp::fragment(frag, g_phoneBody, part);
  g_streamChar->setValue(frag, sizeof(frag));
  g_streamChar->notify();
  portENTER_CRITICAL(&g_mux);
  if (g_phonePart == part) g_phonePart = part + 1;
  portEXIT_CRITICAL(&g_mux);
  lastPartMs = now;
}

// ---------------------------------------------------------------------------
// WiFi + cloud upload task
// ---------------------------------------------------------------------------
static void cloudTask(void *) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
  uint32_t lastBegin = 0;
  uint32_t lastUpload = 0;
  String curSsid, curPass;

  for (;;) {
    String ssid, pass, url, key;
    if (g_cfgMux) xSemaphoreTake(g_cfgMux, portMAX_DELAY);
    ssid = g_cfg.ssid;
    pass = g_cfg.pass;
    url = g_cfg.url;
    key = g_cfg.key;
    if (g_cfgMux) xSemaphoreGive(g_cfgMux);

    if (g_wifiReconfig) {
      g_wifiReconfig = false;
      WiFi.disconnect(true);
      WiFi.mode(WIFI_STA);
      curSsid = "";
      curPass = "";
      lastBegin = 0;
      g_uploadOk = 0;
      g_uploadErr = 0;
      g_lastHttpCode = 0;
    }

    if (ssid.length() == 0) {
      g_wifiStatus = 0;
      g_cloudStatus = 0;
      if (WiFi.status() == WL_CONNECTED) WiFi.disconnect();
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }

    wl_status_t st = WiFi.status();
    if (st != WL_CONNECTED) {
      g_wifiStatus = 1;
      if (ssid != curSsid || pass != curPass || millis() - lastBegin > 8000) {
        curSsid = ssid;
        curPass = pass;
        WiFi.begin(ssid.c_str(), pass.c_str());
        lastBegin = millis();
      }
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }

    g_wifiStatus = 2;
    IPAddress ip = WiFi.localIP();
    g_ip[0] = ip[0]; g_ip[1] = ip[1]; g_ip[2] = ip[2]; g_ip[3] = ip[3];
    g_rssi = (int8_t)WiFi.RSSI();

    uint32_t pdMs;
    portENTER_CRITICAL(&g_mux);
    pdMs = g_pdMs;
    portEXIT_CRITICAL(&g_mux);
    bool pdFresh = pdMs != 0 && (millis() - pdMs) < 5000;
    if (url.length() == 0 || otaBusy() || !pdFresh || millis() - lastUpload < 4000) {
      if (url.length() == 0 || !pdFresh) g_cloudStatus = 0;
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    lastUpload = millis();

    uint8_t body[80];
    if (!buildPanelBody(body)) {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    char hex[161];
    static const char *hexd = "0123456789ABCDEF";
    for (int i = 0; i < 80; i++) {
      hex[i * 2] = hexd[body[i] >> 4];
      hex[i * 2 + 1] = hexd[body[i] & 15];
    }
    hex[160] = 0;
    char payload[384];
    snprintf(payload, sizeof(payload),
             "{\"k\":\"%s\",\"v\":%u,\"seq\":%u,\"buf\":\"%s\"}",
             key.c_str(), (unsigned)C3_FW_VERSION, (unsigned)body[3], hex);

    int code = -1;
    if (url.startsWith("https")) {
      WiFiClientSecure tls;
      tls.setInsecure();
      HTTPClient http;
      http.setTimeout(6000);
      if (http.begin(tls, url)) {
        http.addHeader("Content-Type", "application/json");
        code = http.POST((uint8_t *)payload, strlen(payload));
        http.end();
      }
    } else {
      WiFiClient cli;
      HTTPClient http;
      http.setTimeout(6000);
      if (http.begin(cli, url)) {
        http.addHeader("Content-Type", "application/json");
        code = http.POST((uint8_t *)payload, strlen(payload));
        http.end();
      }
    }
    g_lastHttpCode = (uint16_t)(code < 0 ? 0 : code);
    if (code >= 200 && code < 300) {
      uint32_t c = g_uploadOk;
      g_uploadOk = c + 1;
      g_cloudStatus = 1;
    } else {
      uint32_t c = g_uploadErr;
      g_uploadErr = c + 1;
      g_cloudStatus = 2;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
#if BRIDGE_LOG
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println("PD300 ANT-C3 bridge booting");
#endif

  // Bring up the raw I2C slave first: PD300 probes the module as soon as it
  // powers on, and its repeated-START register+read needs an ISR-level answer.
  {
    portENTER_CRITICAL(&g_mux);
    memset(g_target, 0, sizeof(g_target));
    g_enabled = false;
    portEXIT_CRITICAL(&g_mux);
  }
  pdBusInit();

  g_cfgMux = xSemaphoreCreateMutex();
  g_prefs.begin("pd300cfg", false);
  g_cfg.ssid = g_prefs.getString("ssid", "");
  g_cfg.pass = g_prefs.getString("pass", "");
  g_cfg.url = g_prefs.getString("url", "");
  g_cfg.key = g_prefs.getString("key", "");
  if (g_cfg.key.length() == 0) g_cfg.key = "pd300-ant-c3";

  setupBle();

  xTaskCreatePinnedToCore(centralTask, "antCentral", 8192, nullptr, 2, &g_centralTask, 0);
  xTaskCreatePinnedToCore(cloudTask, "cloud", 10240, nullptr, 1, nullptr, 0);
  LOGF("Ready: BLE '%s', I2C 0x%02X SDA=%d SCL=%d\n", g_devName, I2C_ADDR, I2C_SDA, I2C_SCL);
}

void loop() {
  uint32_t now = millis();

#ifdef BENCH_MODE
  // Bench mode: no PD300 needed. Browse for ANT devices and auto-connect
  // to the first one found so real BMS data can be verified over USB serial.
  {
    static uint32_t lastBench = 0;
    if (now - lastBench >= 500) {
      lastBench = now;
      bool picked = false;
      char pickedName[24] = {};
      portENTER_CRITICAL(&g_mux);
      g_enabled = true;
      g_leaseMs = now;
      if (g_target[0] != 3 && g_peerCount > 0 && g_peers[0].used) {
        memcpy(g_target, g_peers[0].id, 10);
        picked = true;
        snprintf(pickedName, sizeof(pickedName), "%s", g_peers[0].name);
      }
      portEXIT_CRITICAL(&g_mux);
      if (picked) Serial.printf("[BENCH] selecting peer %s\n", pickedName);
    }
    if (g_dbgBadPending) {
      g_dbgBadPending = false;
      hexDump("ANT 0x11 bad", g_dbgBadRaw, g_dbgBadLen);
    }
    static uint32_t lastAntPrint = 0;
    if (now - lastAntPrint >= 1000) {
      lastAntPrint = now;
      ant::Status a;
      bool valid;
      portENTER_CRITICAL(&g_mux);
      a = g_ant;
      valid = g_ant.valid;
      portEXIT_CRITICAL(&g_mux);
      if (valid) {
        Serial.printf("[BENCH] ANT cells=%u soc=%u soh=%u mV=%u mA=%d full=%lu mAh rem=%lu mAh T0=%dC mos=%d bal=%d vmax=%u vmin=%u d=%u\n",
                      (unsigned)a.cells, (unsigned)a.soc, (unsigned)a.soh,
                      (unsigned)a.total_mv, (int)a.current_ma,
                      (unsigned long)(a.full_uah / 1000u), (unsigned long)(a.remain_uah / 1000u),
                      (int)(a.temp_count ? a.temps_c[0] : a.mos_temp_c),
                      (int)a.mos_temp_c, (int)a.bal_temp_c,
                      (unsigned)a.max_mv, (unsigned)a.min_mv, (unsigned)a.delta_mv);
        Serial.print("[BENCH] cells:");
        for (uint8_t i = 0; i < a.cells && i < 16; i++) Serial.printf(" %u", a.cell_mv[i]);
        Serial.printf(" | temps:");
        for (uint8_t i = 0; i < a.temp_count && i < 8; i++) Serial.printf(" %d", a.temps_c[i]);
        Serial.printf(" | mos C/D/B=%u/%u/%u\n", a.charge_mos, a.discharge_mos, a.balancer);
      }
    }
  }
#endif

  // Keep the ANT BMS link alive while a device stays selected. PD300 pauses
  // its 0xA3 refreshes whenever the display sleeps or the page is redrawn;
  // expiring the lease here used to drop the BMS link and leave PD300 waiting
  // on wake. Switching the selection (brand 0 or another peer) still tears
  // the link down from centralTask.
  if (g_ota.state == 1 && millis() - g_ota.lastMs > 20000) {
    Update.abort();
    g_ota.state = 0;
    g_ota.offset = 0;
    g_ota.total = 0;
  }
  if (g_ota.state == 2 && millis() - g_ota.lastMs > 1200) {
    ESP.restart();
  }
  phoneTick(now);
  pollPd300Bus();

#ifdef BRIDGE_DEBUG
  {
    static uint32_t lastStat = 0;
    if (now - lastStat >= 1000) {
      lastStat = now;
      uint32_t seq;
      uint32_t updated;
      bool valid, conn, en;
      portENTER_CRITICAL(&g_mux);
      seq = g_antSeq;
      updated = g_ant.updated_ms;
      valid = g_ant.valid;
      conn = g_connected;
      en = g_enabled;
      portEXIT_CRITICAL(&g_mux);
      uint8_t frame[49];
      buildBmsFrame(frame);
      PdBusCounts bc = pdBusCounts();
      LOGF("[STAT] seq=%lu updAge=%ld valid=%d conn=%d en=%d state=%u sel=%lu rd=%u wr=%u dr=%u r1=%u r2=%u r8=%u ro=%u r0=%u ol=%02X irq=%u rxb=%u ft=%u fr=%u fs=%u fx=%u cs=%u sda=%d scl=%d\n",
           (unsigned long)seq, valid ? (long)(now - updated) : -1L, valid ? 1 : 0,
           conn ? 1 : 0, en ? 1 : 0, (unsigned)frame[3],
           (unsigned long)g_dbgSelections, bc.reads, bc.writes, bc.drops,
           bc.rA1, bc.rA2, bc.rA8, bc.rOther, bc.r0, bc.lastOther,
           bc.irqs, bc.rxbytes, bc.fTrans, bc.fRxWm, bc.fStretch, bc.fTxWm, bc.lastCause,
           gpio_get_level((gpio_num_t)I2C_SDA), gpio_get_level((gpio_num_t)I2C_SCL));
    }
  }
#endif

  static uint32_t lastDiag = 0;
  if (now - lastDiag >= 2000) {
    lastDiag = now;
    bool enabled, connected, sharing, adv;
    uint8_t cells = 0, soc = 0, peers = 0;
    int temp_c = 0;
    uint16_t mv = 0;
    int32_t ma = 0;
    uint8_t targetBytes[10] = {};
    portENTER_CRITICAL(&g_mux);
    enabled = g_enabled;
    connected = g_connected;
    sharing = g_sharing;
    adv = g_advActive;
    peers = g_peerCount;
    memcpy(targetBytes, g_target, 10);
    cells = g_ant.valid ? g_ant.cells : 0;
    soc = g_ant.valid ? g_ant.soc : 0;
    mv = g_ant.valid ? g_ant.total_mv : 0;
    ma = g_ant.valid ? g_ant.current_ma : 0;
    temp_c = g_ant.valid ? (g_ant.temp_count ? g_ant.temps_c[0] : g_ant.mos_temp_c) : 0;
    portEXIT_CRITICAL(&g_mux);
    LOGF("[DIAG] en=%d tgt=", enabled ? 1 : 0);
    for (int i = 0; i < 10; i++) LOGF("%02X", targetBytes[i]);
    LOGF(" peers=%u conn=%d cells=%u soc=%u mV=%u mA=%d T=%dC share=%d adv=%d phone=%d sub=%d\n",
         peers, connected ? 1 : 0, cells, soc, mv, (int)ma, temp_c,
         sharing ? 1 : 0, adv ? 1 : 0,
         g_phoneConnected ? 1 : 0, g_phoneSubscribed ? 1 : 0);
  }

  delay(5);
}
