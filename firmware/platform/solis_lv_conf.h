#pragma once

#include "lv_conf.h"

/* Solis uses compiled LVGL assets. Registering the SDK's unused S: drive
 * retains FatFs and both CP936 tables. SPI journals and the bootloader's
 * FAT12 upgrade volume use their own drivers, independent of LVGL. */
#undef LV_USE_FS_FATFS
#undef LV_FS_FATFS_LETTER
#undef LV_FS_FATFS_CACHE_SIZE
#define LV_USE_FS_FATFS 0
