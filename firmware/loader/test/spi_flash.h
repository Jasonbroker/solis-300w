#pragma once
#include <stdint.h>
#define SPI_FLASH_SECTOR_SIZE 4096
#define SPI_FLASH_MSC_START_ADDR 0x400000
extern uint8_t g_spi_flash_ready;
extern uint32_t g_spi_flash_size;
uint8_t spi_flash_wait_busy(void);
uint32_t spi_flash_read_id(void);
void spi_flash_write(uint32_t addr,uint8_t *data,uint32_t len);
void spi_flash_read(uint32_t addr,uint8_t *data,uint32_t len);
void spi_flash_sector_erase(uint32_t addr);
