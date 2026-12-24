#pragma once
#include <stdint.h>
// Fixed blocks, shared by the two MCUs. The bus never accepts an arbitrary
// BLE address, length or payload. All multibyte values are big endian.
enum { LA_SYSTEM, LA_LIMIT, LA_TEMP, LA_ID, LA_CLIENT, LA_DATE, LA_PACK, LA_CODE,
       LA_NAME, LA_TRIM, LA_TIME, LA_TIME2, LA_TIME3, LA_EVENT, LA_EVENT2,
       LA_EVENT3, LA_STATE, LA_ACTIVE_DATE, LA_PAGES };
enum { LA_READ=255, LA_SHORT=30, LA_TOKEN=16, LA_CMD=42, LA_REPLY=50, LA_PENDING=1, LA_OK, LA_FAILED,
       LA_CHANGED, LA_LOCKED, LA_UNCERTAIN, LA_UNSUPPORTED, LA_BAD_PIN, LA_WAIT };
typedef struct { uint16_t start; uint8_t words; } la_block;
static const la_block la_blocks[LA_PAGES]={
    {512,16},{528,16},{544,12},{560,14},{582,12},{598,3},{1024,8},{1032,12},
    {2052,9},{1543,2},{1048,16},{1064,16},{1080,16},{1096,16},{1112,16},
    {1128,16},{10,16},{2049,1}
};

// Only the B103 subset verified with a separate simulated pack. Protection
// edits can tighten the present trip point, never remove a protection.
static inline int la_width(unsigned page,unsigned word){
    switch(page){
    case LA_PACK:return word==4?2:0;
    case LA_TRIM:return word==0?2:0;
    case LA_SYSTEM:return word==14?2:word<2||word==6||word==7||word==8||(word>=10&&word<=13);
    case LA_LIMIT:return word==0||word==1||(word>=4&&word<=8)||(word>=10&&word<=15);
    case LA_TEMP:return word<12;
    default:return 0;
    }
}
static inline unsigned la_word(const uint8_t *p,unsigned i){return p[i*2]*256u+p[i*2+1];}
// B103 R10..25. R12 bit 7 followed the balance threshold test 20/110/20 mV
// (0083/0003/0083) with R15 unchanged. Keep the legacy bit 4 = off encoding.
enum { LA_BALANCE_OFF=0x10, LA_STATUS_VALID=0x80 };
static inline uint8_t la_status(const uint8_t *p,unsigned cells){
    if(p[28]!=cells || p[29]>3)return 0;
    unsigned switches=la_word(p,2),paths=la_word(p,5);
    if(switches==0xffff || paths==0xffff)return 0;
    return LA_STATUS_VALID | (p[29]<<5) | (switches&0x80?0:LA_BALANCE_OFF) |
           ((paths&3)<<2) | (switches&3);
}
static inline int la_allowed(unsigned page,unsigned w,const uint8_t *p,uint32_t value){
    if(!la_width(page,w))return 0;
    if(page==LA_PACK)return value>=1000 && value<=1000000 && !(value%100);
    if(page==LA_TRIM || (page==LA_SYSTEM && w==14)){
        // Positive finite IEEE-754 values. Restrict calibration to small corrections.
        uint32_t old=(la_word(p,w)<<16)|la_word(p,w+1);
        uint32_t delta=page==LA_TRIM?180000u:65536u;
        return old>=0x3c23d70a && old<=0x41200000 && value>=old-delta && value<=old+delta;
    }
    if(value>65535)return 0;
    unsigned old=la_word(p,w);
    if(page==LA_SYSTEM){
        switch(w){
        case 0:return value>=2 && value<=6;
        case 1:return old<=3 && value<=1; // only LFP and NMC have matching PD300 profiles
        case 6:return value>=1 && value<la_word(p,7);
        case 7:return value>la_word(p,6);
        case 8:return value<=old && value>=la_word(p,0)*30u;
        case 10:return value>=3000 && value<=old;
        case 11:return value>la_word(p,13) && value<=10000;
        case 12:return value>0 && value<=3600;
        case 13:return value<=100 && value<la_word(p,11);
        default:return 0;
        }
    }
    if(page==LA_LIMIT){
        switch(w){
        case 0:return value<=old && value>la_word(p,1) && value>la_word(p,4);
        case 1:return value<=old && value<la_word(p,0) && value>la_word(p,8);
        case 4:return value>la_word(p,8) && value<la_word(p,0);
        case 5:return value>=5 && value<=200;
        case 6:return value>0 && value<=10000;
        case 7:return value>=old && value<la_word(p,8);
        case 8:return value>=old && value>la_word(p,7) && value<la_word(p,1);
        case 12:return value>=la_word(p,10) && value<=old;
        case 14:return value>=la_word(p,12) && value<=old;
        case 11:return value>=la_word(p,13) && value<=old;
        default:return value>0 && value<=old;
        }
    }
    if(w<2)return value>0 && value<=old;
    int t=(int16_t)value,prev=(int16_t)old;
    if(t< -40 || t>100)return 0;
    int other=(int16_t)la_word(p,w^1);
    if(w==4||w==8)return t>=prev && t<other;
    if(w==5||w==9)return t>=prev && t>other && t<(int16_t)la_word(p,w-2);
    if(w&1)return t<=prev && t<other && (w==11?t>0:t>(int16_t)la_word(p,w+2));
    return t<=prev && t>other;
}
