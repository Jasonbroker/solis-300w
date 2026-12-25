// Raw ESP32-C3 I2C slave byte pump, ported from the official C3 bridge bus.c.
// PD300 uses a repeated START with no task-scheduling interval after the
// register byte, so live frames are copied and the TX FIFO is fed directly
// from the I2C interrupt (with SCL stretching while the FIFO is refilled).
#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"
#include "pd300_bus.h"
#include "driver/gpio.h"
#include "hal/i2c_ll.h"
#include "hal/i2c_types.h"
#include "soc/i2c_reg.h"
#include "soc/periph_defs.h"
#include "hal/clk_gate_ll.h"
#include "esp_private/periph_ctrl.h"
#include "esp_intr_alloc.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t live[49], list[50], result[50], calendar[12], tx[50], rx[77], selector;
static unsigned used, offset, count, head, tail;
static PdBusCounts stats;
// PD300 bursts writes while the C3 is still initializing BLE; keep enough
// room that no select / phone-share frame is lost during boot.
static PdBusMessage inbox[64];

void pdBusPublish(uint8_t reg, const uint8_t *data) {
  taskENTER_CRITICAL(&lock);
  if (reg == 0xa1) memcpy(live, data, sizeof live);
  else if (reg == 0xa2) memcpy(list, data, sizeof list);
  else if (reg == 0xa8) memcpy(result, data, sizeof result);
  else if (reg == 0xa9) memcpy(calendar, data, sizeof calendar);
  taskEXIT_CRITICAL(&lock);
}

PdBusCounts pdBusCounts(void) {
  taskENTER_CRITICAL(&lock);
  PdBusCounts value = stats;
  taskEXIT_CRITICAL(&lock);
  return value;
}

bool pdBusPop(PdBusMessage *m) {
  taskENTER_CRITICAL(&lock);
  bool any = head != tail;
  if (any) {
    *m = inbox[tail];
    memset(&inbox[tail], 0, sizeof *m);
    tail = (tail + 1) % 64;
  }
  taskEXIT_CRITICAL(&lock);
  return any;
}

static void IRAM_ATTR accept(void) {
  if (!used) return;
  selector = used == 1 ? rx[0] : 0;
  if (used > 1) {
    unsigned next = (head + 1) % 64;
    if (used <= sizeof rx && next != tail) {
      PdBusMessage *m = &inbox[head];
      m->reg = rx[0];
      m->len = used - 1;
      memcpy(m->data, rx + 1, m->len);
      head = next;
      stats.writes++;
    } else {
      stats.drops++;
    }
    memset(rx, 0, sizeof rx);
  }
  used = 0;
}

static void IRAM_ATTR interrupt(void *arg) {
  i2c_dev_t *hw = I2C_LL_GET_HW(0);
  uint32_t flags = hw->int_status.val;
  stats.irqs++;
  const bool stretch = flags & I2C_SLAVE_STRETCH_INT_ENA;
  if (stretch) {
    stats.fStretch++;
    stats.lastCause = hw->sr.stretch_cause;
  }
  if (flags & I2C_TRANS_COMPLETE_INT_ENA) stats.fTrans++;
  if (flags & I2C_RXFIFO_WM_INT_ENA) stats.fRxWm++;
  if (flags & I2C_TXFIFO_WM_INT_ENA) stats.fTxWm++;
  const bool read = stretch && hw->sr.stretch_cause == 0;
  hw->int_clr.val = flags;
  unsigned n = hw->sr.rx_fifo_cnt;
  while (n--) {
    uint8_t byte = hw->fifo_data.val;
    stats.rxbytes++;
    if (used < sizeof rx) rx[used++] = byte;
    else used = sizeof rx + 1;
  }
  if ((flags & I2C_TRANS_COMPLETE_INT_ENA) || read) {
    accept();
    hw->int_ena.tx_fifo_wm = 0;
    i2c_ll_txfifo_rst(hw);
    offset = count = 0;
  }
  if (read) {
    stats.reads++;
    if (selector == 0xa1) stats.rA1++;
    else if (selector == 0xa2) stats.rA2++;
    else if (selector == 0xa8) stats.rA8++;
    else {
      stats.rOther++;
      stats.lastOther = selector;
      if (selector == 0) stats.r0++;
    }
    if (selector == 0xa1) {
      count = 49;
      memcpy(tx, live, 49);
    } else if (selector == 0xa2) {
      count = 50;
      memcpy(tx, list, 50);
    } else if (selector == 0xa8) {
      count = 50;
      memcpy(tx, result, 50);
    } else if (selector == 0xa9) {
      count = 12;
      memcpy(tx, calendar, 12);
    } else {
      count = 50;
      memset(tx, 0xff, 50);
    }
    selector = 0;
  }
  if (offset < count) {
    unsigned slots = SOC_I2C_FIFO_LEN - hw->sr.tx_fifo_cnt;
    while (slots-- && offset < count) hw->fifo_data.val = tx[offset++];
    hw->int_ena.tx_fifo_wm = offset < count;
  }
  if (stretch) hw->scl_stretch_conf.slave_scl_stretch_clr = 1;
}

void pdBusInit(void) {
  // Explicit IDF 5.x slave init (mirrors esp32-hal-i2c-slave.c) so we do not
  // depend on the legacy driver having enabled the controller clock/FIFO mode.
  periph_ll_enable_clk_clear_rst(PERIPH_I2C0_MODULE);
  i2c_dev_t *hw = I2C_LL_GET_HW(0);
  hw->int_ena.val = 0;
  i2c_ll_set_mode(hw, I2C_BUS_MODE_SLAVE);
  i2c_ll_enable_pins_open_drain(hw, true);
  i2c_ll_enable_fifo_mode(hw, true);
  i2c_ll_slave_enable_auto_start(hw, false);
  i2c_ll_set_slave_addr(hw, 0x2c, false);
  i2c_ll_set_tout(hw, I2C_LL_MAX_TIMEOUT);

  i2c_hal_clk_config_t timing;
  i2c_ll_master_cal_bus_clk(APB_CLK_FREQ, 400000, &timing);
  i2c_ll_set_source_clk(hw, SOC_MOD_CLK_APB);
  i2c_ll_set_txfifo_empty_thr(hw, 12);
  i2c_ll_set_rxfifo_full_thr(hw, 16);
  i2c_ll_master_set_bus_timing(hw, &timing);
  i2c_ll_master_set_filter(hw, 3);

  gpio_config_t io = {};
  io.pin_bit_mask = (1ULL << 6) | (1ULL << 7);
  io.mode = GPIO_MODE_INPUT_OUTPUT_OD;
  io.pull_up_en = GPIO_PULLUP_ENABLE;
  io.pull_down_en = GPIO_PULLDOWN_DISABLE;
  io.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&io);
  gpio_set_level(GPIO_NUM_7, 1);
  gpio_set_level(GPIO_NUM_6, 1);
  esp_rom_gpio_connect_out_signal(GPIO_NUM_7, I2CEXT0_SCL_OUT_IDX, false, false);
  esp_rom_gpio_connect_in_signal(GPIO_NUM_7, I2CEXT0_SCL_IN_IDX, false);
  esp_rom_gpio_connect_out_signal(GPIO_NUM_6, I2CEXT0_SDA_OUT_IDX, false, false);
  esp_rom_gpio_connect_in_signal(GPIO_NUM_6, I2CEXT0_SDA_IN_IDX, false);

  i2c_ll_disable_intr_mask(hw, I2C_LL_INTR_MASK);
  i2c_ll_clear_intr_mask(hw, I2C_LL_INTR_MASK);
  i2c_ll_enable_fifo_mode(hw, true);
  i2c_ll_txfifo_rst(hw);
  i2c_ll_rxfifo_rst(hw);
  hw->scl_stretch_conf.val = 0;
  hw->scl_stretch_conf.slave_scl_stretch_en = 1;
  hw->scl_stretch_conf.stretch_protect_num = 0x3FF;
  hw->scl_stretch_conf.slave_scl_stretch_clr = 1;
  i2c_ll_update(hw);

  hw->int_clr.val = I2C_LL_INTR_MASK;
  ESP_ERROR_CHECK(esp_intr_alloc(ETS_I2C_EXT0_INTR_SOURCE,
                                 ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL1,
                                 interrupt, NULL, NULL));
  hw->int_ena.val = I2C_TRANS_COMPLETE_INT_ENA | I2C_RXFIFO_WM_INT_ENA | I2C_SLAVE_STRETCH_INT_ENA;
}
