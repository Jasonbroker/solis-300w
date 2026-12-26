// Host-side integration fixture, no hardware. First snapshot uses the existing
// LABMS test_lian.cpp capture. The port values exercise the production encoder.
#include <cstdio>
#include <cassert>
#include "phone_report.h"
#include "phone_packet.h"
#include "../sim/ant_frame.h"

int main(){
    // Signed, scaled wire current, with no firmware configuration dependency.
    acq_snapshot gauge{};
    gauge.valid=BQ_AMPS|BQ_VOLTS|BQ_SOC|BQ_LEFT|BQ_CELLS_MV;
    auto &g=gauge.value.gauge;
    g.cells[0]=g.cells[1]=4000;g.mv=8000;g.ma=-1123;g.percent=50;g.remaining=3000;
    uint8_t wired[76]={};
    phone_wired(wired,&gauge,100,101);
    assert(!wired[38]);
    phone_wired(wired,&gauge,100,10);
    assert(wired[38] && la::be(wired+46)==65535 && la::be(wired+48)==65536-11230);
    assert(la::be(wired+52)==3000);
    uint8_t pd[40]={'S','P',1,255,3,0,0,75};
    acq_snapshot sample{};
    sample.valid=PORT_DIRECTION|PORT_PROTOCOL|PORT_VI;
    auto &p=sample.value.port;
    p.direction=0;p.volts=20.04f;p.amps=2.13f;p.watts=42.69f;p.protocol=6;
    phone_port(pd,0,&sample,100);
    p.direction=1;p.watts=65.5f;p.amps=-3.275f;p.volts=20;p.protocol=7;
    phone_port(pd,1,&sample,100);
    p.direction=2;p.amps=0;p.volts=5;
    phone_port(pd,2,&sample,100);
    sample.valid=METER_VI;
    const int cases[]={-301,-300,-51,-50,-40,40,50,51,300,301};
    for(int ma:cases){
        uint8_t tmp[40]={};
        sample.value.meter={16000000,ma*1000,ma*16000};
        phone_port(tmp,3,&sample,100);
        assert((tmp[29]>>4)==(ma>300?0:ma< -300?1:2));
        assert(la::be(tmp+32)==(ma<0?-ma:ma));
    }
    sample.value.meter={15814000,1140000,18027960};
    phone_port(pd,3,&sample,100);
    assert(pd[5]==15);
    uint8_t expired[40]={};
    phone_port(expired,3,&sample,1201);
    assert(!expired[5]);
    phone_seal(pd);
    assert(phone::valid(pd));
    pd[5]^=1;assert(!phone::valid(pd));pd[5]^=1;
    const uint8_t captured[]={
        0x4c,0x41,1,3,3,1,2,3,4,5,6,0,0x94,0xb1,5,4,97,0x3d,0xc6,0,0,0,0,
        0,0,0x25,0x95,3,0xe8,0x0b,0xe1,0x0f,0x6e,0x0f,0x6d,0x0f,0x7e,0x0f,0x6d,0,0,0,0,
        0x0b,0xe0,0x0b,0xdd,0,0x2f};
    assert(sizeof captured==49 && la::crc(captured,47)==0x2f);
    uint8_t bms[49];memcpy(bms,captured,49);
    auto emit=[&](uint8_t status=0xbf){
        uint8_t body[80];
        phone::compose(body,pd,bms,4,status);
        assert(body[37]==(bms[3]==3 && bms[4]==3?status:0));
        for(int i=0;i<5;i++){
            uint8_t part[20];
            phone::fragment(part,body,i);
            assert(fwrite(part,1,sizeof part,stdout)==sizeof part);
        }
    };
    emit();
    pd[3]=0;pd[4]=1|16;pd[5]&=0xfe;phone_seal(pd);
    bms[3]=2;emit();
    pd[3]=1;phone_seal(pd);bms[3]=3;bms[4]=1;
    la::put(bms+19,0xffff);la::put(bms+21,65536-3780);
    emit();
    // Keep R15 and all voltages fixed during a replay of the 20/110/20 mV test.
    memcpy(bms,captured,49);
    uint8_t state[32]={};
    la::put(state+10,0x1103);la::put(state+28,0x0401);
    for(int i=0;i<3;i++){
        la::put(state+4,i==1?0x03:0x83);
        pd[3]++;phone_seal(pd);
        emit(la_status(state,4));
    }
    static_assert(sizeof ant_report==sizeof bms);
    memcpy(bms,ant_report,sizeof bms);
    pd[3]++;phone_seal(pd);emit();
    memcpy(bms,captured,sizeof bms);
    pd[3]++;phone_seal(pd);emit();
}
