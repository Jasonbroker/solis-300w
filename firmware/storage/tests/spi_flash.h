#pragma once
#include <stdint.h>
#define SPI_FLASH_SECTOR_SIZE 4096
#define SPI_FLASH_PAGE_SIZE 256
extern uint8_t g_spi_flash_ready;
extern uint32_t g_spi_flash_size;
uint32_t spi_flash_read_id(void);
uint8_t spi_flash_wait_busy(void);
void spi_flash_sector_erase(uint32_t addr);
void spi_flash_read(uint32_t addr,uint8_t *buf,uint32_t size);
void spi_flash_write(uint32_t addr,uint8_t *buf,uint32_t size);
