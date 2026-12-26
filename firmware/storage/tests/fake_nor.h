#pragma once
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "spi_flash.h"
#include "../journal.h"
uint8_t g_spi_flash_ready=1;
uint32_t g_spi_flash_size=8u<<20;
static uint8_t chip[16u<<20];
static int remaining=-1,erase_fail,foreign_id,read_bad,writes;
uint8_t spi_flash_wait_busy(void){return 0;}
uint32_t spi_flash_read_id(void){return foreign_id?0xaa4017:(g_spi_flash_size==8u<<20?0xef4017:0xef6018);}
static uint32_t start(void){return g_spi_flash_size-RESERVED_SECTORS*SEGMENT;}
static void bounds(uint32_t at,uint32_t n){
    assert(at>=start() && at+n<=g_spi_flash_size-4*SEGMENT);
}
void spi_flash_sector_erase(uint32_t at){
    assert(!(at%SEGMENT));bounds(at,SEGMENT);writes++;
    if(!erase_fail)memset(chip+at,255,SEGMENT);
}
void spi_flash_read(uint32_t at,uint8_t *p,uint32_t n){
    assert(at>=4u<<20 && at+n<=g_spi_flash_size);
    memcpy(p,chip+at,n);
    if(read_bad){read_bad=0;p[0]^=1;}
}
void spi_flash_write(uint32_t at,uint8_t *p,uint32_t n){
    bounds(at,n);assert(at%PAGE+n<=PAGE);writes++;
    if(!remaining)return;
    if(remaining>0)remaining--;
    for(unsigned i=0;i<n;i++){assert(chip[at+i]==255);chip[at+i]&=p[i];}
}
