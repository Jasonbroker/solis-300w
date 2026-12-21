#pragma once
#include <stdint.h>
#include <stdbool.h>

// Shared by a bridge and a future PD300 reader. IDs belong to this project.
// A phone-facing emulation does not identify the underlying battery.
enum {
    BMS_PROFILE_CMD=0xe0, BMS_PROFILE_SIZE=13,
    BMS_UNKNOWN=0, BMS_BQ40Z80=1, BMS_ANT=2, BMS_LIAN=3,
    BMS_LINK_SOLIS_V1=1,
    BMS_PACK=1u<<0, BMS_CELLS=1u<<1, BMS_CURRENT=1u<<2,
    BMS_SOC=1u<<3, BMS_HEALTH=1u<<4, BMS_CAPACITY=1u<<5,
    BMS_CYCLES=1u<<6, BMS_TEMPERATURE=1u<<7, BMS_STATUS=1u<<8,
    BMS_SETTINGS_READ=1u<<9, BMS_SETTINGS_WRITE=1u<<10
};
typedef struct {
    uint8_t board, link, revision, cells, scale;
    uint16_t capabilities, session;
} bms_profile;

static inline uint8_t bms_profile_pec(const uint8_t *p) {
    uint8_t crc=0;
    const uint8_t prefix[]={0x16,BMS_PROFILE_CMD,0x17};
    for(unsigned i=0;i<3+BMS_PROFILE_SIZE-1;i++) {
        crc^=i<3?prefix[i]:p[i-3];
        for(unsigned j=0;j<8;j++) crc=(uint8_t)((crc<<1)^((crc&128)?7:0));
    }
    return crc;
}
static inline void bms_profile_encode(uint8_t *p,bms_profile v) {
    p[0]='S'; p[1]='B'; p[2]=1;
    p[3]=v.board; p[4]=v.link; p[5]=v.revision;
    p[6]=v.cells; p[7]=v.scale;
    p[8]=(uint8_t)v.capabilities; p[9]=(uint8_t)(v.capabilities>>8);
    p[10]=(uint8_t)v.session; p[11]=(uint8_t)(v.session>>8);
    p[12]=bms_profile_pec(p);
}
// A parse failure always removes the previous device. No default BQ settings.
static inline bool bms_profile_decode(bms_profile *out,const uint8_t *p,unsigned n) {
    const bms_profile empty={0,0,0,0,0,0,0};
    *out=empty;
    if(!p || n!=BMS_PROFILE_SIZE || p[0]!='S' || p[1]!='B' || p[2]!=1 ||
       p[12]!=bms_profile_pec(p) || !p[3] || !p[4] || !p[5]) return false;
    out->board=p[3]; out->link=p[4]; out->revision=p[5];
    out->cells=p[6]; out->scale=p[7];
    out->capabilities=(uint16_t)(p[8]|(p[9]<<8));
    out->session=(uint16_t)(p[10]|(p[11]<<8));
    return true;
}

typedef enum { BMS_OVERVIEW_ONLY, BMS_BQ_DETAILS } bms_page;
static inline bms_page bms_details_page(bms_profile v) {
    if(v.board==BMS_BQ40Z80 && v.link==BMS_LINK_SOLIS_V1 && v.revision==1 &&
       v.cells>=2 && v.cells<=6 && v.scale>=1 && v.scale<=100 &&
       (v.capabilities&BMS_STATUS)) return BMS_BQ_DETAILS;
    return BMS_OVERVIEW_ONLY;
}
// Settings require an implemented local editor and an authenticated write
// protocol. Neither exists in v1, even if a peer advertises write capability.
static inline bool bms_settings_available(bms_profile v) {
    (void)v;
    return false;
}
