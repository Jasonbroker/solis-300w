#pragma once
#include "host/ble_gatt.h"
namespace ota {
bool permitted(uint16_t conn);
void init(ble_gatt_chr_def &chr);
void stop();
void tick(bool sharing);
void synced();
bool busy();
}
