#pragma once
#include "bridge.h"
#include "lian.h"

// Read-only ANT BLE status protocol (PR #1, Fynn-Shih). Shared by both radios.
// Do not confuse this central driver with the BQ peripheral in ant/AntProtocol.h.
namespace ant_rx {
constexpr uint8_t brand=BMS_ANT;
constexpr uint16_t service=0xffe0, characteristic=0xffe1;
constexpr uint8_t query[]={0x7e,0xa1,1,0,0,0xbe,0x18,0x55,0xaa,0x55};

inline bool candidate(const uint8_t *p,unsigned n){
    while(n && !p[n-1])--n;
    if(n>=6 && (!memcmp(p,"蚂蚁",6) || !memcmp(p,"螞蟻",6)))return true;
    if(n<3 || (p[0]|32)!='a' || (p[1]|32)!='n' || (p[2]|32)!='t')return false;
    return n==3 || p[3]=='-' || p[3]=='_' || p[3]==' ' || (p[3]>='0' && p[3]<='9') ||
           (n>=6 && (p[3]|32)=='b' && (p[4]|32)=='m' && (p[5]|32)=='s');
}
// FFE0 alone is also used by our BQ and by generic serial adapters.
// Match the name in an advertisement or scan response. Confirm by GATT + CRC.
inline bool identify(const uint8_t *ad,unsigned n,const uint8_t *addr,uint8_t *id){
    while(n && *ad && *ad<n){
        unsigned len=1+*ad;
        if((ad[1]==8 || ad[1]==9) && candidate(ad+2,len-2)){
            id[0]=brand;memcpy(id+1,addr,6);
            unsigned suffix=(addr[0]+256u*addr[1]+65536u*addr[2])%100000;
            id[7]=suffix>>16;la::put(id+8,suffix);
            return true;
        }
        ad+=len;n-=len;
    }
    return false;
}
inline uint8_t sensor(int16_t t){return t>=-90 && t<=127?uint8_t(t):0x80;}
inline uint8_t mos(uint8_t v){return v==15?0:v<=1?v:2;}

// A1 carries the same 32-byte body as LiAn/BQ. Only the final four bytes
// depend on the selected driver. Parse the variable-length 0x11 response.
inline bool decode(const uint8_t *p,unsigned len,uint8_t *data){
    if(len<38 || p[0]!=0x7e || p[1]!=0xa1 || p[2]!=0x11 || len!=10u+p[5] ||
       p[len-2]!=0xaa || p[len-1]!=0x55 || sim::crc(p+1,len-5)!=sim::u16(p+len-4))return false;
    unsigned probes=p[8],cells=p[9],end=34+cells*2,base=end+probes*2;
    if(cells<2 || cells>6 || probes>8 || base+24>len-4)return false;
    auto *v=p+base;
    unsigned mv=sim::u16(v+4)*10u,soc=sim::u16(v+8),soh=sim::u16(v+10);
    int ma=int16_t(sim::u16(v+6))*100;
    unsigned full=sim::u32(v+16)/10000,left=sim::u32(v+20)/1000;
    if(!mv || soc>100 || ma< -500000 || ma>500000 || full>65535 || left>1000000)return false;
    unsigned sum=0;
    for(unsigned i=0;i<cells;i++){
        unsigned cell=sim::u16(p+34+2*i);
        if(!cell || cell>5500)return false;
        sum+=cell;
    }
    if(mv>sum+300 || sum>mv+300)return false;
    memset(data,0,la::size);
    data[10]=cells;data[11]=soc;la::put(data+12,mv);
    la::put(data+14,uint32_t(ma)>>16);la::put(data+16,ma);
    la::put(data+18,left>>16);la::put(data+20,left);la::put(data+22,full);
    if(probes){
        int t=int16_t(sim::u16(p+end));
        if(sensor(t)!=0x80)la::put(data+24,2731+t*10);
    }
    for(unsigned i=0;i<cells;i++)la::put(data+26+2*i,sim::u16(p+34+2*i));
    // ANT: SOH, raw balance code and charge/discharge MOS states, signed °C.
    // As in VirtualPack, the discharge byte precedes the charge byte.
    data[38]=soh<=100?soh:255;
    data[39]=((v[14]<15?v[14]:15)<<4)|(mos(v[12])<<2)|mos(v[13]);
    data[40]=sensor(int16_t(sim::u16(v)));data[41]=sensor(int16_t(sim::u16(v+2)));
    return true;
}
struct Parser {
    uint8_t buf[sim::maxFrame]{};
    unsigned used=0;
    void reset(){used=0;}
    bool append(const uint8_t *p,unsigned n,uint8_t *data){
        while(n--){
            uint8_t b=*p++;
            if(!used && b!=0x7e)continue;
            if(used==1 && b!=0xa1){used=b==0x7e;continue;}
            buf[used++]=b;
            if(used>=6 && used==10u+buf[5]){
                unsigned len=used;reset();
                if(decode(buf,len,data))return true;
            }
        }
        return false;
    }
};
}
