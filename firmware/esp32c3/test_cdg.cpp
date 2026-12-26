#include <initializer_list>
#include <cassert>
#include <cstdio>
#include "main/cdg.h"
#include "phone_time.h"

using cdg::Command;
static Message seal(Message m) {
    la::put(m.data+m.len-2,la::crc(m.data,m.len-2));
    return m;
}

int main() {
    cdg::Stats bus;
    Message req{0xa7,LA_SHORT,{3}};
    req.data[14]=LA_SYSTEM;
    req.data[15]=LA_READ;
    req=seal(req);
    assert(bus.accept(req,1)==Command::Invalid);
    Message select{0xa3,12,{3}};
    assert(bus.accept(select,2)==Command::Invalid);
    select.data[0]=4;
    assert(bus.accept(seal(select),3)==Command::Invalid);
    select.data[0]=3;
    for(uint8_t reg:{0xa4,0xa5}) {
        Message loader=select;
        loader.reg=reg;
        assert(bus.accept(seal(loader),4)==Command::Invalid);
    }
    assert(!bus.owned && bus.invalid==5);
    for(uint8_t brand:{0,1,2,3}) {
        select.data[0]=brand;
        assert(bus.accept(seal(select),5)==Command::Select);
    }
    assert(bus.owned && bus.select==4);
    req.data[0]=BMS_ANT;
    assert(bus.accept(seal(req),6)==Command::Invalid);
    req.data[0]=BMS_LIAN;
    assert(bus.accept(req,6)==Command::Settings);
    req.data[15]=6;
    assert(bus.accept(seal(req),7)==Command::Invalid);
    req.len=LA_CMD;
    assert(bus.accept(seal(req),8)==Command::Settings);
    req=seal(req);
    req.data[19]^=1;
    assert(bus.accept(req,9)==Command::Invalid);
    req.data[14]=LA_PAGES;
    assert(bus.accept(seal(req),10)==Command::Invalid);
    assert(bus.settings==2 && bus.received==5);

    cdg::Stats wired;
    Message pd{0xa6,40,{'S','P',1,255,1|PHONE_TIME_CAP}};
    assert(wired.accept(pd,10)==Command::Invalid && !wired.owned);
    assert(bus.accept(seal(pd),11)==Command::Phone);
    pd.len=76;
    assert(wired.accept(seal(pd),12)==Command::Invalid && !wired.owned);
    pd.data[36]=1;
    pd.data[38]=1;
    assert(wired.accept(seal(pd),13)==Command::Phone);
    assert(wired.owned && wired.received==13 && wired.phone==1);
    uint8_t out[80],bms[49]={0,0,0,3,3},part[20];
    phone::compose(out,pd.data,bms,14,LA_STATUS_VALID);
    assert(out[38]==1 && !out[37] && !(out[4]&0x20));
    pd.data[36]=0;
    for(uint8_t state:{0,0x80,0x90}) {
        phone::compose(out,pd.data,bms,14,state);
        assert(bool(out[4]&0x20)==(state==LA_STATUS_VALID));
        assert(out[37]==state && la::wide(out+74)==14 && la::be(out+78)==la::crc(out,78));
        for(unsigned i=0;i<5;i++){
            phone::fragment(part,out,i);
            assert(part[2]==255 && part[3]==i && !memcmp(part+4,out+16*i,16));
        }
    }
    uint8_t clock[PHONE_TIME_SIZE]={'S','T',1,255,28,2,29,23,59,59};
    la::put(clock+10,la::crc(clock,10));
    assert(phone_time_valid(clock,sizeof clock,0));
    assert(!phone_time_valid(clock,sizeof clock,1));
    clock[4]=27;
    la::put(clock+10,la::crc(clock,10));
    assert(!phone_time_valid(clock,sizeof clock,0));
    puts("PASS C3 CDG ownership, CRC, settings, wired/dual telemetry, balance and clock");
}
